/*
 * control_panel.c
 *
 * Control panel in a text terminal over TCP. See control_panel.h.
 *
 * Safety rules:
 * - A session starts without the control ("view only"). Only an action of the
 *   operator takes it (TP5).
 * - A key acts only when it is complete. Damaged sequences and telnet options
 *   are dropped.
 * - A session that is lost in ON with the control: the machine stays ON, the
 *   control is free, and a warning stays until the operator Reset (TP8).
 * - The task never waits for a client that does not read: a picture that does
 *   not fit in the send buffer continues in the next one.
 */

#include "control_panel.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <FreeRTOS.h>
#include <task.h>
#include <FreeRTOS_IP.h>
#include <FreeRTOS_Sockets.h>

#include "ADC.h"
#include "ana18b.h"
#include "application_config.h"
#include "apptypes.h"
#include "crash_record.h"
#include "datastream.h"
#include "dsParameters.h"
#include "dsRegisters.h"
#include "flash_store.h"
#include "event_history.h"
#include "fw_version.h"
#include "interlock_text.h"
#include "machine.h"
#include "ps.h"
#include "rtc_time.h"
#include "tcp_server.h"
#include "TCPDebugLog.h"
#include "printf.h"

/* The control type of this task (the user types start at 100; 101 and 102 are
 * the TCP CLI and the USB console). */
#define PANEL_CONTROL_TYPE  ((ds_control_interface_t)103)

static TaskHandle_t m_task;

/******************************** Keys *********************************/

/* A key is a printable character (0x20 to 0x7E) or one of these. */
typedef enum
{
    KEY_NONE = 0,
    KEY_ENTER = 0x100, KEY_ESC, KEY_TAB, KEY_BACK_TAB, KEY_BACKSPACE,
    KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
    KEY_WINDOW          /* not a key: the client sent its window size */
} panel_key_t;

typedef enum
{
    IN_TEXT = 0,
    IN_ESC,             /* after ESC */
    IN_CSI,             /* after ESC [ */
    IN_SS3,             /* after ESC O */
    IN_IAC,             /* after the telnet byte IAC */
    IN_OPTION,          /* after IAC WILL, WONT, DO or DONT */
    IN_SUB,             /* in a telnet subnegotiation */
    IN_SUB_IAC          /* after IAC in a subnegotiation */
} input_state_t;

#define TELNET_SE       240u
#define TELNET_SB       250u
#define TELNET_WILL     251u
#define TELNET_WONT     252u
#define TELNET_DO       253u
#define TELNET_DONT     254u
#define TELNET_IAC      255u
#define OPTION_ECHO     1u
#define OPTION_SGA      3u      /* suppress go-ahead: together with ECHO, the client sends each key at once */
#define OPTION_NAWS     31u     /* window size */

#define SEQUENCE_MAX    16u     /* bytes of a key sequence, or the kept bytes of a subnegotiation */
#define SUB_MAX         64u     /* a longer subnegotiation is damaged */

typedef struct
{
    input_state_t state;
    bool          after_cr;     /* the last byte was CR: the LF or NUL after it is the same Enter */
    uint8_t       command;      /* WILL, WONT, DO or DONT */
    uint8_t       len;
    uint8_t       sub[SEQUENCE_MAX];
    uint8_t       reply[3];     /* telnet answer to send, if reply_ready */
    bool          reply_ready;
    uint16_t      width, height;
} input_t;

/* The end of a key sequence that starts with ESC [ or ESC O. */
static panel_key_t sequence_key(uint8_t final, bool plain)
{
    if (!plain)
    {
        return KEY_NONE;        /* with parameters: an arrow key with Shift or Ctrl, a function key */
    }
    switch (final)
    {
        case 'A': return KEY_UP;
        case 'B': return KEY_DOWN;
        case 'C': return KEY_RIGHT;
        case 'D': return KEY_LEFT;
        case 'Z': return KEY_BACK_TAB;
        default:  return KEY_NONE;
    }
}

static panel_key_t text_key(input_t *in, uint8_t b)
{
    const bool after_cr = in->after_cr;

    in->after_cr = false;
    switch (b)
    {
        case '\r': in->after_cr = true; return KEY_ENTER;
        case '\n': return after_cr ? KEY_NONE : KEY_ENTER;
        case '\t': return KEY_TAB;
        case 0x08:
        case 0x7F: return KEY_BACKSPACE;
        case 0x1B: in->state = IN_ESC; in->len = 0; return KEY_NONE;
        case TELNET_IAC: in->state = IN_IAC; return KEY_NONE;
        default:   return ((b >= 0x20u) && (b < 0x7Fu)) ? (panel_key_t)b : KEY_NONE;
    }
}

/* An offer or a request of the client. Refuse all options that the panel did
 * not ask for. WONT and DONT need no answer, so there is no loop. */
static void telnet_option(input_t *in, uint8_t option)
{
    uint8_t answer;

    if ((in->command == TELNET_WILL) && (option != OPTION_NAWS))
    {
        answer = TELNET_DONT;
    }
    else if ((in->command == TELNET_DO) && (option != OPTION_ECHO) && (option != OPTION_SGA))
    {
        answer = TELNET_WONT;
    }
    else
    {
        return;
    }
    in->reply[0] = TELNET_IAC;
    in->reply[1] = answer;
    in->reply[2] = option;
    in->reply_ready = true;
}

/* One received byte. Returns a complete key, or KEY_NONE. */
static panel_key_t input_byte(input_t *in, uint8_t b)
{
    switch (in->state)
    {
        case IN_TEXT:
            return text_key(in, b);

        case IN_ESC:
            if ((b == '[') || (b == 'O'))
            {
                in->state = (b == '[') ? IN_CSI : IN_SS3;
                in->len = 0;
                return KEY_NONE;
            }
            if (b == 0x1Bu)
            {
                return KEY_ESC;         /* Esc two times: the second one waits for its rest */
            }
            in->state = IN_TEXT;        /* Alt with a key: not used */
            return KEY_NONE;

        case IN_CSI:
        case IN_SS3:
            if ((b >= 0x40u) && (b <= 0x7Eu))
            {
                in->state = IN_TEXT;
                return sequence_key(b, in->len == 0u);
            }
            /* Parameters continue the sequence. Each other byte is damage: drop it all. */
            if ((b < 0x20u) || (b > 0x7Eu) || (++in->len > SEQUENCE_MAX))
            {
                in->state = (b == TELNET_IAC) ? IN_IAC : IN_TEXT;
            }
            return KEY_NONE;

        case IN_IAC:
            if ((b >= TELNET_WILL) && (b <= TELNET_DONT))
            {
                in->command = b;
                in->state = IN_OPTION;
            }
            else if (b == TELNET_SB)
            {
                in->len = 0;
                in->state = IN_SUB;
            }
            else
            {
                in->state = IN_TEXT;    /* a command with no data, or the data byte 255 */
            }
            return KEY_NONE;

        case IN_OPTION:
            in->state = IN_TEXT;
            telnet_option(in, b);
            return KEY_NONE;

        case IN_SUB:
        case IN_SUB_IAC:
            if ((in->state == IN_SUB) && (b == TELNET_IAC))
            {
                in->state = IN_SUB_IAC;
                return KEY_NONE;
            }
            if ((in->state == IN_SUB_IAC) && (b != TELNET_IAC))
            {
                /* The end (IAC SE), or damage. Only a complete window size counts. */
                in->state = IN_TEXT;
                if ((b == TELNET_SE) && (in->len == 5u) && (in->sub[0] == OPTION_NAWS))
                {
                    in->width  = (uint16_t)((in->sub[1] << 8) | in->sub[2]);
                    in->height = (uint16_t)((in->sub[3] << 8) | in->sub[4]);
                    return KEY_WINDOW;
                }
                return KEY_NONE;
            }
            in->state = IN_SUB;
            if (in->len < SEQUENCE_MAX)
            {
                in->sub[in->len] = b;
            }
            if (++in->len > SUB_MAX)
            {
                in->state = IN_TEXT;
            }
            return KEY_NONE;

        default:
            in->state = IN_TEXT;
            return KEY_NONE;
    }
}

/* No byte came for `quiet` ticks. An ESC alone is the Esc key. Each other
 * sequence that did not end is damaged. */
static panel_key_t input_quiet(input_t *in, TickType_t quiet)
{
    if ((in->state == IN_ESC) && (quiet >= pdMS_TO_TICKS(CONTROL_PANEL_ESC_MS)))
    {
        in->state = IN_TEXT;
        return KEY_ESC;
    }
    if ((in->state != IN_TEXT) && (quiet >= pdMS_TO_TICKS(CONTROL_PANEL_SEQUENCE_MS)))
    {
        in->state = IN_TEXT;
    }
    return KEY_NONE;
}

/******************************* Screen ********************************/

#define SCREEN_W        80
#define SCREEN_H        24

/* Look of a cell. Colours are never the only sign: a word is always there too. */
#define LOOK_BOLD       0x01u
#define LOOK_DIM        0x02u
#define LOOK_REVERSE    0x04u
#define LOOK_COLOUR     0x38u
#define LOOK_RED        (1u << 3)
#define LOOK_GREEN      (2u << 3)
#define LOOK_YELLOW     (3u << 3)
#define LOOK_LINE       0x40u   /* a line character: out_line() gives its form */

typedef struct
{
    char    ch;
    uint8_t look;
} cell_t;

static cell_t m_new[SCREEN_H][SCREEN_W];    /* the picture to show */
static cell_t m_sent[SCREEN_H][SCREEN_W];   /* what the terminal shows */
static char   m_text[SCREEN_W + 1];         /* for snprintf(): only this task uses it */

static void clear_cells(cell_t cells[SCREEN_H][SCREEN_W])
{
    for (int r = 0; r < SCREEN_H; r++)
    {
        for (int c = 0; c < SCREEN_W; c++)
        {
            cells[r][c] = (cell_t){ ' ', 0 };
        }
    }
}

/* Write text into the picture. Text that is too long for the line is cut. */
static void put(int r, int c, const char *text, uint8_t look)
{
    for (; (*text != '\0') && (c < SCREEN_W); c++, text++)
    {
        m_new[r][c] = (cell_t){ ((*text >= 0x20) && (*text < 0x7F)) ? *text : '?', look };
    }
}

static void put_line(int r, int c, int width, char left, char middle, char right)
{
    for (int i = 0; i < width; i++)
    {
        const char ch = (i == 0) ? left : (i == (width - 1)) ? right : middle;

        m_new[r][c + i] = (cell_t){ ch, (ch == ' ') ? 0u : LOOK_LINE };
    }
}

static void box(int r, int c, int height, int width, const char *title)
{
    put_line(r, c, width, 'l', 'q', 'k');
    for (int i = 1; i < (height - 1); i++)
    {
        put_line(r + i, c, width, 'x', ' ', 'x');
    }
    put_line(r + height - 1, c, width, 'm', 'q', 'j');
    put(r, c + 2, " ", 0);
    put(r, c + 3, title, LOOK_BOLD);
    put(r, c + 3 + (int)strlen(title), " ", 0);
}

/* A control: [ name ] when it can act now, ( name ) when not, and >[ name ]<
 * with the focus. Returns the column for the next control. */
static int button(int r, int c, const char *name, bool can_act, bool focus)
{
    const char *form = focus ? (can_act ? ">[ %s ]<" : ">( %s )<") : (can_act ? " [ %s ] " : " ( %s ) ");

    snprintf(m_text, sizeof(m_text), form, name);
    put(r, c, m_text, focus ? LOOK_REVERSE : (can_act ? 0u : LOOK_DIM));
    return c + (int)strlen(m_text) + 1;
}

/******************************* Output ********************************/

static Socket_t m_socket;
static char     m_out[256];
static size_t   m_out_len;
static int32_t  m_budget;       /* bytes that fit in the send buffer now */

static void out_flush(void)
{
    if (m_out_len > 0u)
    {
        (void)FreeRTOS_send(m_socket, m_out, m_out_len, FREERTOS_MSG_DONTWAIT);
        m_out_len = 0;
    }
}

/* The caller makes sure that the budget is sufficient. */
static void out(const char *data, size_t len)
{
    if ((m_out_len + len) > sizeof(m_out))
    {
        out_flush();
    }
    memcpy(&m_out[m_out_len], data, len);
    m_out_len += len;
    m_budget  -= (int32_t)len;
}

static void out_text(const char *text)
{
    out(text, strlen(text));
}

static void out_look(uint8_t look)
{
    static const char colour[4] = { '0', '1', '2', '3' };
    char s[20] = "\x1b[0";
    size_t n = 3;

    if ((look & LOOK_BOLD) != 0u)    { s[n++] = ';'; s[n++] = '1'; }
    if ((look & LOOK_DIM) != 0u)     { s[n++] = ';'; s[n++] = '2'; }
    if ((look & LOOK_REVERSE) != 0u) { s[n++] = ';'; s[n++] = '7'; }
    if ((look & LOOK_COLOUR) != 0u)
    {
        s[n++] = ';';
        s[n++] = '3';
        s[n++] = colour[((look & LOOK_COLOUR) >> 3) & 3u];
    }
    s[n++] = 'm';
    out(s, n);
}

/* A line character in UTF-8. PuTTY ignores the line set of the terminal
 * (ESC ( 0) in its UTF-8 mode, so the panel does not use it. */
static void out_line(char ch)
{
    char s[3] = { '\xe2', '\x94', '\x80' };      /* 'q', the horizontal line */

    switch (ch)
    {
        case 'x': s[2] = '\x82'; break;            /* the vertical line */
        case 'l': s[2] = '\x8c'; break;            /* the corners: top left, top right, */
        case 'k': s[2] = '\x90'; break;
        case 'm': s[2] = '\x94'; break;            /* bottom left, bottom right */
        case 'j': s[2] = '\x98'; break;
        default:  break;
    }
    out(s, sizeof(s));
}

/* The most bytes for one cell (position, look, character), and
 * for the end of a picture. */
#define CELL_BYTES      32
#define END_BYTES       16

/* Send the cells that changed. If the send buffer has no more space, the rest
 * stays "changed" and goes out with the next picture. */
static void send_picture(bool *all)
{
    uint8_t look = 0;
    int at_r = -1, at_c = -1;
    char pos[12];

    m_budget = (int32_t)FreeRTOS_tx_space(m_socket);
    if (m_budget < (CELL_BYTES + END_BYTES))
    {
        return;
    }
    if (*all)
    {
        out_text("\x1b(B\x1b[0m\x1b[2J");
        clear_cells(m_sent);
        *all = false;
    }
    for (int r = 0; r < SCREEN_H; r++)
    {
        for (int c = 0; c < SCREEN_W; c++)
        {
            const cell_t cell = m_new[r][c];

            if ((cell.ch == m_sent[r][c].ch) && (cell.look == m_sent[r][c].look))
            {
                continue;
            }
            if (m_budget < (CELL_BYTES + END_BYTES))
            {
                r = SCREEN_H;       /* full: end both loops */
                break;
            }
            if ((r != at_r) || (c != at_c))
            {
                out(pos, (size_t)snprintf(pos, sizeof(pos), "\x1b[%d;%dH", r + 1, c + 1));
            }
            if ((cell.look & (uint8_t)~LOOK_LINE) != look)
            {
                look = cell.look & (uint8_t)~LOOK_LINE;
                out_look(look);
            }
            if ((cell.look & LOOK_LINE) != 0u)
            {
                out_line(cell.ch);
            }
            else
            {
                out(&cell.ch, 1);
            }
            m_sent[r][c] = cell;
            at_r = r;
            at_c = c + 1;
        }
    }
    /* Always end with normal characters: the session can stop at any time. */
    if (look != 0u)
    {
        out_text("\x1b[0m");
    }
    out_flush();
}

/* The terminal has the complete picture (or it is in the send buffer). */
static bool picture_sent(void)
{
    return memcmp(m_new, m_sent, sizeof(m_new)) == 0;
}

/******************************* Session *******************************/

typedef enum { FOCUS_OFF = 0, FOCUS_STANDBY, FOCUS_ON, FOCUS_RESET, FOCUS_SOFT, FOCUS_SETPOINT, FOCUS_CONTROL, FOCUS_COUNT } focus_t;
typedef enum { DIALOG_NONE = 0, DIALOG_TAKE, DIALOG_QUIT, DIALOG_ON, DIALOG_LOAD, DIALOG_SAVE, DIALOG_WAVE, DIALOG_LIMIT } dialog_t;
typedef enum { PAGE_MAIN = 0, PAGE_LIST, PAGE_SETS, PAGE_WAVE, PAGE_LIMITS, PAGE_HISTORY } page_t;    /* PAGE_LIST: all interlocks and warnings */

#define HISTORY_ROWS    16      /* events on one page of the history */

/* The entry fields. The waveform fields and the limits are in the sequence of their screens. */
typedef enum
{
    FIELD_NONE = 0,
    FIELD_SETPOINT,
    FIELD_SHAPE,                /* a choice of names, not a number */
    FIELD_AMPLITUDE, FIELD_OFFSET, FIELD_FREQUENCY, FIELD_PHASE,
    FIELD_I_LIMIT, FIELD_V_LIMIT,
    FIELD_DC_LOW_WARNING, FIELD_DC_LOW_INTERLOCK, FIELD_DC_HIGH_WARNING, FIELD_DC_HIGH_INTERLOCK,
    FIELD_TEMP_WARNING, FIELD_TEMP_INTERLOCK,
    FIELD_COUNT
} field_t;

#define WAVE_ROWS       6       /* the shape, four numbers, and the start and stop control */
#define LIMIT_ROWS      (FIELD_COUNT - FIELD_I_LIMIT)

typedef struct
{
    input_t    input;
    TickType_t last_byte;
    bool       in_control;      /* this session took the control, and still has it */
    bool       quit;            /* the operator leaves */
    bool       all;             /* draw the complete screen again */
    page_t     page;
    bool       interlock_seen;  /* the message of the present interlock was shown, or is not necessary */
    focus_t    focus;
    dialog_t   dialog;
    bool       dialog_shown;    /* the dialog was sent to the terminal: keys act only then */
    bool       yes;             /* the focus of the dialog; the default is "No" */
    bool       dialog_closed;   /* the panel closed a dialog or a field, not the operator */
    TickType_t closed_since;
    field_t    entry;           /* the open entry field */
    bool       typed;           /* the field shows entry_text, else entry_steps */
    bool       changed;         /* the operator changed the value */
    char       entry_text[8];
    int32_t    entry_steps;     /* the value, in steps of the last decimal place */
    int        place;           /* the selected digit: 0 = units, -1 = tenths */
    bool       pending;         /* a command was accepted, and its result is not known */
    focus_t    pending_command;
    TickType_t pending_since;
    int        row;             /* the selected line of a page */
    bool       save;            /* the selected control of the parameter sets: Save, else Load */
    uint32_t   shape;           /* the waveform that the next start uses, WAVEFORM_MODE 1 to 6 */
    field_t    limit;           /* the limit in the dialog; entry_steps has the new value */
    dialog_t   store;           /* DIALOG_LOAD or DIALOG_SAVE: accepted, and its result is not known */
    uint32_t   store_set;
    char       message[2][SCREEN_W];
    uint8_t    message_look;
    uint32_t   pictures;
    BaseType_t waiting;         /* bytes that the client did not confirm at the last check */
    TickType_t progress;        /* last time the client confirmed data */
} session_t;

static session_t m_s;

/* The last session that was lost in ON with the control, for the next operator. */
static struct
{
    bool     show;
    uint32_t time;              /* UNIX seconds, 0 = not known */
} m_lost;

/* A value in at most 7 characters, so that a box never moves. "---" = no
 * valid value (the firmware gives NaN). */
static const char *number(char text[12], float value, int decimals)
{
    static const float ten[] = { 1.0f, 10.0f, 100.0f, 1000.0f, 10000.0f, 100000.0f };
    const float size = fabsf(value);

    if (!isfinite(value))
    {
        return "---";
    }
    if (size >= 99999.0f)
    {
        return (value > 0.0f) ? "> 99999" : "<-99999";
    }
    /* A large value gets fewer decimals. */
    while ((decimals > 0) && (size >= ten[5 - decimals]))
    {
        decimals--;
    }
    if (size < (0.5f / ten[decimals]))
    {
        value = 0.0f;           /* no "-0.000" */
    }
    snprintf(text, 12, "%.*f", decimals, (double)value);
    return text;
}

/* An interlock limit, or "off" if it cannot trip: INTERLOCKS_MASK disables its
 * bit, or the limit is 0 and the Supervisor does not use it then. */
static const char *limit(char text[12], float value, int decimals, uint32_t bit, bool zero_is_off)
{
    if (((PARS.byName.INTERLOCKS_MASK & bit) == 0u) || (zero_is_off && !(value > 0.0f)))
    {
        return "off";
    }
    return number(text, value, decimals);
}

static void say(const char *line1, const char *line2, uint8_t look)
{
    snprintf(m_s.message[0], sizeof(m_s.message[0]), "%s", line1);
    snprintf(m_s.message[1], sizeof(m_s.message[1]), "%s", line2);
    m_s.message_look = look;
}

/* "22:41:07", or "a time that is not known". */
static const char *clock_text(char text[25], uint32_t unix_s)
{
    rtc_time_parts_t t;

    if (unix_s == 0u)
    {
        return "a time that is not known";
    }
    rtc_time_split(unix_s, &t);
    snprintf(text, 25, "%02u:%02u:%02u", (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second);
    return text;
}

/* " at 22:41:07", or nothing if the time is not known. */
static const char *at_time(char text[25], uint32_t unix_s)
{
    rtc_time_parts_t t;

    text[0] = '\0';
    if (unix_s != 0u)
    {
        rtc_time_split(unix_s, &t);
        snprintf(text, 25, " at %02u:%02u:%02u", (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second);
    }
    return text;
}

static uint32_t control_owner(void)
{
    return SYS_REGS.byName.CONTROL_INTERFACE;
}

static const char *owner_name(uint32_t owner)
{
    switch (owner)
    {
        case ds_control_UNDECIDED:      return "nobody";
        case ds_control_TCP_DATASTREAM: return "TCP datastream";
        case ds_control_UDP_DATASTREAM: return "UDP datastream";
        case ds_control_TCP_CLI:        return "TCP console";
        case ds_control_USB:            return "USB console";
        case PANEL_CONTROL_TYPE:        return "this panel";
        default:                        return "other interface";
    }
}

static void take_control(void)
{
    m_s.in_control = dsProcessControlInterfaceCommand();
    if (m_s.in_control)
    {
        say("This panel has the control.", "", LOOK_GREEN);
    }
    else
    {
        say("The panel did not get the control.", "The control task list of the firmware is full.", LOOK_RED);
    }
}

/* It changes nothing if another interface took the control in the meantime. */
static void release_control(void)
{
    m_s.in_control = false;
    (void)dsReleaseOwnControl();
}

/* The panel closes a dialog or an entry field. The operator can type the answer at this moment:
 * handle_key() drops the keys for some time, because Right and Enter would
 * then select a control of the main screen. */
static void close_dialog(void)
{
    if ((m_s.dialog != DIALOG_NONE) || (m_s.entry != FIELD_NONE))
    {
        m_s.dialog = DIALOG_NONE;
        m_s.entry = FIELD_NONE;
        m_s.dialog_closed = true;
        m_s.closed_since = xTaskGetTickCount();
    }
}

/* Another interface can take or release the control at any time, with no message. */
static void check_control(void)
{
    if (m_s.in_control && (control_owner() != PANEL_CONTROL_TYPE))
    {
        m_s.in_control = false;
        close_dialog();
        if (control_owner() == ds_control_UNDECIDED)
        {
            snprintf(m_text, sizeof(m_text), "Another interface released the control. This panel is view only now.");
        }
        else
        {
            snprintf(m_text, sizeof(m_text), "The %s took the control. This panel is view only now.", owner_name(control_owner()));
        }
        say(m_text, "", LOOK_YELLOW);
    }
}

/* The CM7 voltage loop runs. CM7 reports this, so it is not the state that the
 * machine asked for. */
static bool loop_runs(void)
{
    return (REGS.byName.PS_STATUS & PS_STATUS_LOOP_ON_BIT) != 0u;
}

/* The lowest bit of a value, or 0. */
static uint32_t lowest_bit(uint32_t value)
{
    return value & (0u - value);
}

static const char *first_interlock_name(void)
{
    const char *name = interlock_name(lowest_bit(REGS.byName.FIRST_INTERLOCK));

    return (name != NULL) ? name : "no name";
}

/* Tell a new interlock one time, when the output is off. */
static void check_interlock(void)
{
    char time[25];

    if (get_machine_state() != machine_state_INTERLOCK)
    {
        m_s.interlock_seen = false;
        return;
    }
    if (m_s.interlock_seen || m_s.pending || loop_runs())
    {
        return;                 /* check_pending() tells the result of a command first */
    }
    m_s.interlock_seen = true;
    snprintf(m_text, sizeof(m_text), "Interlock%s: %s. The output is off.",
             at_time(time, REGS.byName.FIRST_INTERLOCK_TIME), first_interlock_name());
    say(m_text, "Remove the cause, then select Reset.", LOOK_RED);
}

/* The client closed, was replaced, or does not answer (not the key Q). */
static void session_lost(void)
{
    check_control();
    if (m_s.in_control && (get_machine_state() == machine_state_ON))
    {
        m_lost.show = true;
        m_lost.time = rtc_time_now_s();
        print_debug("Control panel: connection lost with the control, the machine stays ON\n");
    }
    m_s.in_control = false;
    (void)dsControlClientLost();    /* in ON, dsControlLostCallback() sets the warning */
}

static void session_start(Socket_t socket)
{
    /* Key mode for a telnet client (a raw client shows these bytes, so erase
     * the line), then the second screen page and no cursor. */
    static const char start[] = "\xff\xfb\x01\xff\xfb\x03\xff\xfd\x1f\r\x1b[K\x1b[?1049h\x1b[?25l";
    char time[25];

    m_socket  = socket;
    m_out_len = 0;
    memset(&m_s, 0, sizeof(m_s));
    m_s.focus     = FOCUS_CONTROL;
    m_s.shape     = 1u;
    m_s.all       = true;
    m_s.interlock_seen = (get_machine_state() == machine_state_INTERLOCK);     /* the box shows an old one */
    m_s.last_byte = m_s.progress = xTaskGetTickCount();
    release_control();      /* the control of an old session never goes to a new one */

    if (m_lost.show)
    {
        snprintf(m_text, sizeof(m_text), "View only. The last session was lost at %s. It had the control.", clock_text(time, m_lost.time));
        say(m_text, "The machine stayed in ON at that time. Select \"Take control\" to operate it.", LOOK_YELLOW);
        m_lost.show = false;
    }
    else
    {
        say("View only. This panel changes nothing until you take the control.", "", 0);
    }
    m_budget = (int32_t)FreeRTOS_tx_space(m_socket);
    out(start, sizeof(start) - 1u);
    out_flush();
}

/* False when the client confirmed no data for CONTROL_PANEL_STALL_MS. The TCP
 * keep-alive does not find this, because the panel always has data to send. */
static bool client_reads(void)
{
    const BaseType_t waiting = FreeRTOS_tx_size(m_socket);
    const TickType_t now = xTaskGetTickCount();

    /* send_picture() only adds data. So less data than before means progress. */
    if ((waiting <= 0) || (waiting < m_s.waiting))
    {
        m_s.progress = now;
    }
    m_s.waiting = waiting;
    return (now - m_s.progress) < pdMS_TO_TICKS(CONTROL_PANEL_STALL_MS);
}

/* The last text of a session that the operator ends. */
static void say_goodbye(void)
{
    char time[25];

    m_budget = (int32_t)FreeRTOS_tx_space(m_socket);
    if (m_budget < 256)
    {
        return;
    }
    out_text("\x1b(B\x1b[0m\x1b[?25h\x1b[?1049l");
    const uint32_t now = rtc_time_now_s();

    if (now != 0u)
    {
        out(m_text, (size_t)snprintf(m_text, sizeof(m_text), "SCE2-CC control panel: the session ended at %s UTC.\r\n",
                                     clock_text(time, now)));
    }
    else
    {
        out_text("SCE2-CC control panel: the session ended.\r\n");
    }
    out(m_text, (size_t)snprintf(m_text, sizeof(m_text), "The machine is in %s. In control: %s.\r\n",
                                 get_machine_state_string(), owner_name(control_owner())));
    out_flush();
}

/******************************* Actions *******************************/

static void move_focus(panel_key_t key)
{
    /* The controls are in two lines: OFF to Soft interlock, then Setpoint and Control. */
    switch (key)
    {
        case KEY_TAB:       m_s.focus = (focus_t)((m_s.focus + 1) % FOCUS_COUNT); break;
        case KEY_BACK_TAB:  m_s.focus = (focus_t)((m_s.focus + FOCUS_COUNT - 1) % FOCUS_COUNT); break;
        case KEY_LEFT:
            if ((m_s.focus != FOCUS_OFF) && (m_s.focus != FOCUS_SETPOINT)) { m_s.focus--; }
            break;
        case KEY_RIGHT:
            if ((m_s.focus != FOCUS_SOFT) && (m_s.focus != FOCUS_CONTROL)) { m_s.focus++; }
            break;
        case KEY_UP:
            if (m_s.focus == FOCUS_SETPOINT)     { m_s.focus = FOCUS_OFF; }
            else if (m_s.focus == FOCUS_CONTROL) { m_s.focus = FOCUS_RESET; }
            break;
        case KEY_DOWN:
            if (m_s.focus <= FOCUS_ON)           { m_s.focus = FOCUS_SETPOINT; }
            else if (m_s.focus <= FOCUS_SOFT)    { m_s.focus = FOCUS_CONTROL; }
            break;
        default:
            break;
    }
}

/* True, with a message, if this session cannot change anything. */
static bool no_control(const char *name)
{
    if (!m_s.in_control)
    {
        snprintf(m_text, sizeof(m_text), "%s refused: this panel is not in control.", name);
        say(m_text, (m_s.page == PAGE_MAIN) ? "Select \"Take control\" first." : "On the main screen, select \"Take control\" first.", LOOK_RED);
    }
    return !m_s.in_control;
}

static void open_dialog(dialog_t dialog)
{
    m_s.dialog = dialog;
    m_s.dialog_shown = false;
    m_s.yes = false;
}

/* The state commands. The panel sends them as system commands, the same as the
 * other interfaces, so the rules and the control check are in one place. */
typedef struct
{
    const char       *name;
    sys_command_t     command;
    machine_message_t message;
    machine_state_t   result;   /* the state after it (OFF, STANDBY and ON only) */
} command_info_t;

static const command_info_t m_commands[] =      /* in the sequence of focus_t */
{
    { "OFF",            command_OFF,       machine_message_GO_TO_OFF,       machine_state_OFF       },
    { "STANDBY",        command_STANDBY,   machine_message_GO_TO_STANDBY,   machine_state_STANDBY   },
    { "ON",             command_ON,        machine_message_GO_TO_ON,        machine_state_ON        },
    { "Reset",          command_RESET,     machine_message_RESET,           machine_state_UNDEFINED },
    { "Soft interlock", command_INTERLOCK, machine_message_SET_SOFT_INTERLOCK, machine_state_INTERLOCK },
};

/* Tell why a command is refused, and the next step. */
static void say_refused(focus_t focus, refusal_t why)
{
    const command_info_t *info = &m_commands[focus];
    const machine_state_t state = get_machine_state();
    const char *reason = "the machine did not accept it.";
    const char *next = "Try again.";
    char value[12], low[12], text[56];

    switch (why)
    {
        case refusal_NO_ANSWER:     // not refused: the Machine can still do it
            snprintf(m_text, sizeof(m_text), "%s: no answer from the machine.", info->name);
            say(m_text, "Look at the state before you try again.", LOOK_RED);
            return;
        case refusal_STATE:
            next = "";
            if (state == machine_state_INTERLOCK)
            {
                reason = ((focus == FOCUS_OFF) && !loop_runs()) ? "the output is off now, with an active interlock."
                                                                : "an interlock is active.";
                next = "Remove the cause, then select Reset.";
                break;
            }
            snprintf(text, sizeof(text), "the machine is in %s%s.", get_machine_state_string(), (state == info->result) ? " now" : "");
            reason = text;
            if ((focus == FOCUS_ON) && (state == machine_state_OFF))
            {
                next = "Go to STANDBY first.";
            }
            break;
        case refusal_INTERLOCK:
            reason = "an interlock is active.";
            next = "Remove the cause, then select Reset.";
            break;
        case refusal_ANA_BOARD:
            reason = "the ANA board does not answer or is not set up.";
            next = "Examine the ANA board and its supply.";
            break;
        case refusal_ADC_WORK:
            reason = "an ADC calibration runs.";
            next = "Wait until it is finished.";
            break;
        case refusal_LOAD:
        case refusal_UPDATE:
            snprintf(text, sizeof(text), "%s.", machine_refusal_text(why));
            reason = text;
            next = "Wait until it is finished.";
            break;
        case refusal_PS:
            // The PS task gives the reason as bits.
            if (get_ps_state() == ps_state_FAULT)
            {
                reason = "the power supply has a fault.";
                next = "Remove the cause, then select Reset.";
                break;
            }
            if ((REGS.byName.PS_STATUS & PS_STATUS_MEAS_VALID_BIT) == 0u)
            {
                reason = "there are no valid ADC readings.";
                next = "Examine the ANA board and the ADC settings.";
                break;
            }
            if ((REGS.byName.PS_STATUS & PS_STATUS_DC_LINK_LOW_BIT) == 0u)
            {
                break;      // the reason is gone now
            }
            snprintf(text, sizeof(text), "the DC link is %s V. The minimum is %s V.", number(value, REGS.byName.V_DC_LINK, 2),
                     number(low, PARS.byName.DC_LINK_LOW_INTERLOCK_VAL, 2));
            reason = text;
            next = "Switch the supply of the DC link on.";
            break;
        default:
            break;
    }
    snprintf(m_text, sizeof(m_text), "%s refused: %s", info->name, reason);
    say(m_text, next, LOOK_RED);
}

static void send_command(focus_t focus)
{
    const command_info_t *info = &m_commands[focus];
    uint32_t value = 0;
    reply_t reply;

    if (no_control(info->name))
    {
        return;
    }
    (void)dsProcessSysCommand((ds_sys_command_t)info->command, 0, &value, &reply);
    if (reply.val != SYS_COMMAND_OK_REPLY_VAL)
    {
        say_refused(focus, (refusal_t)value);
        return;
    }
    m_s.pending = true;
    m_s.pending_command = focus;
    m_s.pending_since = xTaskGetTickCount();
    snprintf(m_text, sizeof(m_text), "%s sent.", info->name);
    say(m_text, "", 0);
}

/* The reply to a command means "accepted". Tell "done" only when the state
 * shows it, or tell that it does not come. */
static void check_pending(void)
{
    const command_info_t *info = &m_commands[m_s.pending_command];
    const machine_state_t state = get_machine_state();
    const TickType_t age = xTaskGetTickCount() - m_s.pending_since;
    const char *next = "";
    uint8_t look = LOOK_GREEN;
    char time[25];

    if (!m_s.pending)
    {
        return;
    }
    (void)at_time(time, rtc_time_now_s());
    if (m_s.pending_command == FOCUS_RESET)
    {
        /* An interlock with a cause that is still there comes back at once. */
        if (age < pdMS_TO_TICKS(CONTROL_PANEL_RESET_MS))
        {
            return;
        }
        if (state == machine_state_INTERLOCK)
        {
            snprintf(m_text, sizeof(m_text), "Reset sent. An interlock is active: %s.", first_interlock_name());
            next = "Remove the cause, then select Reset.";
            look = LOOK_RED;
            m_s.interlock_seen = true;
        }
        else
        {
            snprintf(m_text, sizeof(m_text), "Reset done%s. The machine is in %s.", time, get_machine_state_string());
            if (REGS.byName.WARNINGS != NO_WARNINGS)
            {
                next = "A warning is active: its cause is still there, or it is new.";
                look = LOOK_YELLOW;
            }
        }
    }
    else if (m_s.pending_command == FOCUS_SOFT)
    {
        if ((state == machine_state_INTERLOCK) && ((REGS.byName.INTERLOCKS & SOFT_INTERLOCK_BIT) != 0u) && !loop_runs())
        {
            snprintf(m_text, sizeof(m_text), "Soft interlock set%s. The output is off.", time);
            next = "Only Reset clears it.";
            m_s.interlock_seen = true;
        }
        else if (age < pdMS_TO_TICKS(CONTROL_PANEL_RESULT_MS))
        {
            return;
        }
        else
        {
            snprintf(m_text, sizeof(m_text), "Soft interlock NOT SET. The machine is in %s.", get_machine_state_string());
            next = ((PARS.byName.INTERLOCKS_MASK & SOFT_INTERLOCK_BIT) == 0u) ? "INTERLOCKS_MASK disables this interlock. Select OFF."
                                                                              : "Select OFF, or try again.";
        }
        look = LOOK_RED;
    }
    else if (state == info->result)
    {
        snprintf(m_text, sizeof(m_text), "%s done%s.", info->name, time);
    }
    else if (state == machine_state_INTERLOCK)
    {
        m_s.pending = false;    /* check_interlock() tells the interlock */
        return;
    }
    else if (age < pdMS_TO_TICKS(CONTROL_PANEL_RESULT_MS))
    {
        return;
    }
    else
    {
        snprintf(m_text, sizeof(m_text), "%s: the state did not change. The machine is in %s.", info->name, get_machine_state_string());
        next = "Try again.";
        look = LOOK_RED;
    }
    m_s.pending = false;
    say(m_text, next, look);
}

static const char * const m_shapes[] = { "off", "sine", "square", "triangle", "sawtooth up", "sawtooth down", "trapezoid" };

#define SHAPE_COUNT     (sizeof(m_shapes) / sizeof(m_shapes[0]))    /* with "off" */

/* The shape of the running waveform, or NULL for the fixed setpoint. CM7 uses
 * the setpoint too for a shape that it does not know. */
static const char *waveform_name(void)
{
    const uint32_t shape = REGS.byName.WAVEFORM_MODE;

    return ((shape == 0u) || (shape >= SHAPE_COUNT)) ? NULL : m_shapes[shape];
}

/* The range of the reference that a waveform makes. */
static float wave_low(void)
{
    return REGS.byName.WAVEFORM_OFFSET - fabsf(REGS.byName.WAVEFORM_AMPLITUDE);
}

static float wave_high(void)
{
    return REGS.byName.WAVEFORM_OFFSET + fabsf(REGS.byName.WAVEFORM_AMPLITUDE);
}

/* The lowest setpoint that the panel can write: its fields take no negative
 * number, also if V_PS_SETPOINT_MIN permits one. */
static float setpoint_low(void)
{
    return fmaxf(PARS.byName.V_PS_SETPOINT_MIN, 0.0f);
}

/* CM7 cuts a waveform that goes out of the setpoint range (V_PS_SETPOINT_MIN to
 * V_PS_SETPOINT_MAX), so the panel refuses it. The margin is less than one step of the fields. A value
 * that is not a number is not good. */
static bool wave_fits(float amplitude, float offset)
{
    const float size = fabsf(amplitude);

    return ((offset - size) >= (PARS.byName.V_PS_SETPOINT_MIN - 0.0001f)) &&
           ((offset + size) <= (PARS.byName.V_PS_SETPOINT_MAX + 0.0001f));
}

/***** Entry fields: the operator edits a copy, and only Enter writes it. *****/

typedef struct
{
    const char *name;
    const char *unit;
    int         decimals;
    float       value;          /* the value in the firmware now */
    float       low, high;      /* the permitted range now */
} field_info_t;

#define REG_WORD(name)  (offsetof(ds_register_names_t, name) / sizeof(uint32_t))
#define PAR_WORD(name)  (offsetof(ds_parameter_names_t, name) / sizeof(uint32_t))

/* The number fields. The ranges of the limits are a decision of the user (spec
 * tcp_control_panel): the panel cannot switch a limit off with the value 0. */
static const struct
{
    const char *name;
    const char *unit;
    uint8_t     decimals;
    uint8_t     address;        /* a register up to FIELD_PHASE, then a parameter */
    float       low;
    float       high;           /* 0 = the over-voltage interlock limit (TP12) */
} m_fields[FIELD_COUNT] =
{
    [FIELD_SETPOINT]          = { "Setpoint",                     "V",   3, REG_WORD(V_PS_SETPOINT),              0.0f, 0.0f },
    [FIELD_SHAPE]             = { "Shape",                        "",    0, REG_WORD(WAVEFORM_MODE),              1.0f, 6.0f },
    [FIELD_AMPLITUDE]         = { "Amplitude",                    "V",   3, REG_WORD(WAVEFORM_AMPLITUDE),         0.0f, 0.0f },
    [FIELD_OFFSET]            = { "Offset",                       "V",   3, REG_WORD(WAVEFORM_OFFSET),            0.0f, 0.0f },
    [FIELD_FREQUENCY]         = { "Frequency",                    "Hz",  1, REG_WORD(WAVEFORM_FREQUENCY),         0.0f, 1000.0f },
    [FIELD_PHASE]             = { "Phase",                        "deg", 1, REG_WORD(WAVEFORM_PHASE),             0.0f, 360.0f },
    [FIELD_I_LIMIT]           = { "Output current, interlock",    "A",   2, PAR_WORD(I_PS_INTERLOCK_VAL),         0.1f, 8.0f },
    [FIELD_V_LIMIT]           = { "Output voltage, interlock",    "V",   2, PAR_WORD(V_PS_INTERLOCK_VAL),         0.1f, 6.0f },
    [FIELD_DC_LOW_WARNING]    = { "DC link low, warning",         "V",   2, PAR_WORD(DC_LINK_LOW_WARNING_VAL),    0.1f, 10.0f },
    [FIELD_DC_LOW_INTERLOCK]  = { "DC link low, interlock",       "V",   2, PAR_WORD(DC_LINK_LOW_INTERLOCK_VAL),  0.1f, 10.0f },
    [FIELD_DC_HIGH_WARNING]   = { "DC link high, warning",        "V",   2, PAR_WORD(DC_LINK_HIGH_WARNING_VAL),   0.1f, 10.0f },
    [FIELD_DC_HIGH_INTERLOCK] = { "DC link high, interlock",      "V",   2, PAR_WORD(DC_LINK_HIGH_INTERLOCK_VAL), 0.1f, 10.0f },
    [FIELD_TEMP_WARNING]      = { "Board temperature, warning",   "C",   2, PAR_WORD(ANA_TEMP_WARNING_VAL),       1.0f, 85.0f },
    [FIELD_TEMP_INTERLOCK]    = { "Board temperature, interlock", "C",   2, PAR_WORD(ANA_TEMP_INTERLOCK_VAL),     1.0f, 85.0f },
};

_Static_assert((REG_WORD(WAVEFORM_PHASE) <= UINT8_MAX) && (REG_WORD(V_PS_SETPOINT) <= UINT8_MAX) &&
               (PAR_WORD(ANA_TEMP_INTERLOCK_VAL) <= UINT8_MAX), "m_fields[] holds the address in 8 bits");

/* CM7 uses a lower frequency in place of one above this part of the loop rate
 * (REGULATOR_WAVEFORM_MAX_FREQ_RATIO in regulator.c). */
#define WAVE_LOOP_RATIO     0.25f

static bool is_limit(field_t field)
{
    return field >= FIELD_I_LIMIT;
}

static float word_to_float(uint32_t word)
{
    float value;

    memcpy(&value, &word, sizeof(value));
    return value;
}

static field_info_t field_info(field_t field)
{
    const uint8_t address = m_fields[field].address;
    field_info_t info = { m_fields[field].name, m_fields[field].unit, m_fields[field].decimals,
                          word_to_float(is_limit(field) ? PARS.byAddress[address] : REGS.byAddress[address]),
                          m_fields[field].low, m_fields[field].high };

    if (info.high == 0.0f)
    {
        /* The setpoint range of the operator (tcp_control_panel TP12, ps_task PT14). */
        info.high = PARS.byName.V_PS_SETPOINT_MAX;
    }
    if (field == FIELD_SETPOINT)
    {
        info.low = setpoint_low();
    }
    if ((field == FIELD_FREQUENCY) && (REGS.byName.REGULATION_FREQUENCY > 0.0f))
    {
        info.high = fminf(info.high, REGS.byName.REGULATION_FREQUENCY * WAVE_LOOP_RATIO);
    }
    return info;
}

#define ENTRY_STEPS_MAX     999999      /* 7 characters: "999.999" */

static int32_t power_of_ten(int n)
{
    int32_t p = 1;

    while (n-- > 0)
    {
        p *= 10;
    }
    return p;
}

/* A limit in steps. A limit between two steps goes to the inner side, so no
 * step in the range is out of the limit. A bad limit gives an empty range. */
static int32_t low_steps(const field_info_t *info)
{
    const float x = ceilf(info->low * (float)power_of_ten(info->decimals) - 0.01f);

    return ((x >= 0.0f) && (x <= (float)ENTRY_STEPS_MAX)) ? (int32_t)x : ENTRY_STEPS_MAX;
}

static int32_t high_steps(const field_info_t *info)
{
    const float x = floorf(info->high * (float)power_of_ten(info->decimals) + 0.01f);

    return !(x >= 0.0f) ? -1 : (x > (float)ENTRY_STEPS_MAX) ? ENTRY_STEPS_MAX : (int32_t)x;
}

/* The steps as a number, with `digits` or more digits before the point. */
static const char *steps_text(char text[12], int32_t steps, int decimals, int digits)
{
    const int32_t one = power_of_ten(decimals);

    if (decimals == 0)
    {
        snprintf(text, 12, "%0*ld", digits, (long)steps);
    }
    else
    {
        snprintf(text, 12, "%0*ld.%0*ld", digits, (long)(steps / one), decimals, (long)(steps % one));
    }
    return text;
}

/* Read the typed text. False if it is not a number, or if it has more decimals
 * than the field. A negative number gives -1: no field permits it. */
static bool typed_steps(const char *text, int decimals, int32_t *steps)
{
    const bool negative = (*text == '-');
    bool point = false;
    int digits = 0, after = 0;
    int32_t n = 0;

    for (text += negative ? 1 : 0; *text != '\0'; text++)
    {
        if ((*text == '.') && !point)
        {
            point = true;
        }
        else if ((*text >= '0') && (*text <= '9'))
        {
            digits++;
            after += point ? 1 : 0;
            n = (n * 10) + (*text - '0');       /* at most 7 digits */
        }
        else
        {
            return false;
        }
    }
    if ((digits == 0) || (after > decimals))
    {
        return false;
    }
    /* Not more than 7 digits before the scale: compare first, so no overflow. */
    const int32_t scale = power_of_ten(decimals - after);

    n = (n > (INT32_MAX / scale)) ? INT32_MAX : (n * scale);
    *steps = (negative && (n != 0)) ? -1 : n;
    return true;
}

static void open_field(field_t field)
{
    const field_info_t info = field_info(field);
    const int32_t low = low_steps(&info), high = high_steps(&info);
    const float now = info.value * (float)power_of_ten(info.decimals);
    char a[12], b[12];

    if (no_control(info.name))
    {
        return;
    }
    if (high < low)
    {
        snprintf(m_text, sizeof(m_text), "%s refused: the limit is not valid.", info.name);
        say(m_text, "Correct V_PS_SETPOINT_MIN and V_PS_SETPOINT_MAX first.", LOOK_RED);
        return;
    }
    m_s.entry = field;
    m_s.typed = false;
    m_s.place = (info.decimals > 0) ? -1 : 0;
    /* A value out of the range starts at the limit. Enter then writes it. */
    if ((now >= ((float)low - 0.5f)) && (now <= ((float)high + 0.5f)))
    {
        m_s.entry_steps = (int32_t)lroundf(now);
        m_s.entry_steps = (m_s.entry_steps > high) ? high : m_s.entry_steps;
        m_s.changed = false;
    }
    else
    {
        m_s.entry_steps = (now > (float)high) ? high : low;
        m_s.changed = true;
    }
    snprintf(m_text, sizeof(m_text), "%s: %s %s now. Nothing changes before Enter.", info.name,
             number(a, info.value, info.decimals), info.unit);
    say(m_text, "", 0);
    snprintf(m_text, sizeof(m_text), "The range is %s to %s %s.", steps_text(a, low, info.decimals, 1),
             steps_text(b, high, info.decimals, 1), info.unit);
    snprintf(m_s.message[1], sizeof(m_s.message[1]), "%.79s", m_text);     /* say() cannot copy a line onto itself */
}

static void not_sent(const char *reason, const char *next)
{
    char text[SCREEN_W];

    snprintf(text, sizeof(text), "Not sent: %s", reason);
    say(text, next, LOOK_RED);
}

/* Read the open field. False: the value is not good, and the message tells why. */
static bool read_field(const field_info_t *info, int32_t *steps)
{
    const int32_t low = low_steps(info), high = high_steps(info);
    char a[12], b[12];

    *steps = m_s.entry_steps;
    if (m_s.typed && !typed_steps(m_s.entry_text, info->decimals, steps))
    {
        snprintf(m_text, sizeof(m_text), "Use digits and one point, with at most %d decimals. Correct it, or push Esc.", info->decimals);
        not_sent("the entry is not a good number.", m_text);
        return false;
    }
    if ((*steps < low) || (*steps > high))
    {
        char reason[40];

        snprintf(m_text, sizeof(m_text), "The range is %s to %s %s.", steps_text(a, low, info->decimals, 1),
                 (high < 0) ? "---" : steps_text(b, high, info->decimals, 1), info->unit);
        snprintf(reason, sizeof(reason), "%s %s is out of range.",
                 m_s.typed ? m_s.entry_text : steps_text(a, *steps, info->decimals, 1), info->unit);
        not_sent(reason, m_text);
        return false;
    }
    return true;
}

/* Write a value on the same path as the other interfaces: it checks the control and the value. */
static bool write_word(field_t field, uint32_t word)
{
    reply_t reply;

    if (is_limit(field))
    {
        dsSetParameter(m_fields[field].address, word, &reply);
        return reply.val == WRITE_PARAMETER_OK_REPLY_VAL;
    }
    dsSetRegister(m_fields[field].address, word, &reply);
    return reply.val == WRITE_REGISTER_OK_REPLY_VAL;
}

static float steps_value(field_t field, int32_t steps)
{
    return (float)steps / (float)power_of_ten(m_fields[field].decimals);
}

static void write_value(field_t field, int32_t steps)
{
    const field_info_t info = field_info(field);
    const float value = steps_value(field, steps);
    const char *next = "";
    uint8_t look = LOOK_GREEN;
    char time[25], text[12];
    uint32_t word;

    memcpy(&word, &value, sizeof(word));
    if (!write_word(field, word))
    {
        snprintf(m_text, sizeof(m_text), "%s did not change.", info.name);
        not_sent("the firmware refused the value.", m_text);
        return;
    }
    (void)steps_text(text, steps, info.decimals, 1);
    if (is_limit(field))
    {
        snprintf(m_text, sizeof(m_text), "%s: %s %s is in force.", info.name, text, info.unit);
        say(m_text, "To keep it after a restart: push P, then Save.", LOOK_GREEN);
        return;
    }
    if ((field == FIELD_SETPOINT) && (waveform_name() != NULL))
    {
        next = "It has no effect while the waveform runs.";
        look = LOOK_YELLOW;
    }
    else if ((field != FIELD_SETPOINT) && !wave_fits(REGS.byName.WAVEFORM_AMPLITUDE, REGS.byName.WAVEFORM_OFFSET))
    {
        next = "The waveform is still out of range: change the amplitude or the offset.";
        look = LOOK_YELLOW;
    }
    else if (field == FIELD_PHASE)
    {
        next = "The next start of the waveform uses it.";
    }
    snprintf(m_text, sizeof(m_text), "%s %s %s written%s.", info.name, text, info.unit, at_time(time, rtc_time_now_s()));
    say(m_text, next, look);
}

/* The DC link and the temperature limits must stay in this sequence, the lowest
 * first. A limit that is switched off (0) has no place in it. */
static bool limits_in_order(field_t field, float value)
{
    static const uint8_t dc_link[] = { FIELD_DC_LOW_INTERLOCK, FIELD_DC_LOW_WARNING, FIELD_DC_HIGH_WARNING, FIELD_DC_HIGH_INTERLOCK };
    static const uint8_t temperature[] = { FIELD_TEMP_WARNING, FIELD_TEMP_INTERLOCK };
    const bool is_dc = (field >= FIELD_DC_LOW_WARNING) && (field <= FIELD_DC_HIGH_INTERLOCK);
    const uint8_t *order = is_dc ? dc_link : temperature;
    const int count = is_dc ? 4 : 2;
    int place = 0;

    if (field < FIELD_DC_LOW_WARNING)
    {
        return true;
    }
    while (order[place] != field)
    {
        place++;
    }
    for (int i = 0; i < count; i++)
    {
        const float other = field_info((field_t)order[i]).value;

        if ((i == place) || !(other > 0.0f))
        {
            continue;
        }
        /* The two warning limits, or a low and a high limit, cannot be equal. */
        const bool can_be_equal = !is_dc || ((i < 2) == (place < 2));

        if ((i < place) ? (other > value) : (other < value))
        {
            return false;
        }
        if ((other == value) && !can_be_equal)
        {
            return false;
        }
    }
    return true;
}

/* The checks of a good number against the other values. False: the message tells why. */
static bool value_fits(field_t field, int32_t steps)
{
    const float value = steps_value(field, steps);
    char text[12], low[12], reason[60];

    if ((field == FIELD_AMPLITUDE) || (field == FIELD_OFFSET))
    {
        const float amplitude = REGS.byName.WAVEFORM_AMPLITUDE, offset = REGS.byName.WAVEFORM_OFFSET;

        /* If the values are already bad and no waveform runs, permit each
         * change: the operator must change both values, one after the other. */
        if (!wave_fits((field == FIELD_AMPLITUDE) ? value : amplitude, (field == FIELD_OFFSET) ? value : offset) &&
            ((waveform_name() != NULL) || wave_fits(amplitude, offset)))
        {
            snprintf(reason, sizeof(reason), "the waveform goes out of %s to %s V.",
                     number(low, PARS.byName.V_PS_SETPOINT_MIN, 3), number(text, PARS.byName.V_PS_SETPOINT_MAX, 3));
            not_sent(reason, "Change the amplitude or the offset.");
            return false;
        }
    }
    else if (field == FIELD_V_LIMIT)
    {
        if (!(REGS.byName.V_PS_SETPOINT <= value))
        {
            snprintf(reason, sizeof(reason), "the setpoint is %s V, above this limit.", number(text, REGS.byName.V_PS_SETPOINT, 3));
            not_sent(reason, "Decrease the setpoint first.");
            return false;
        }
        if ((waveform_name() != NULL) && !(wave_high() <= (value + 0.0001f)))
        {
            snprintf(reason, sizeof(reason), "the waveform goes to %s V, above this limit.", number(text, wave_high(), 3));
            not_sent(reason, "Change or stop the waveform first.");
            return false;
        }
    }
    else if (!limits_in_order(field, value))
    {
        not_sent("the limits are not in the correct order.", "An interlock limit must be outside the warning limits.");
        return false;
    }
    return true;
}

/* Enter in the open field: write the value, or keep the field open. A limit asks first. */
static void write_field(void)
{
    const field_t field = m_s.entry;
    const field_info_t info = field_info(field);
    int32_t steps;

    if (!read_field(&info, &steps))
    {
        return;
    }
    if (!m_s.changed)
    {
        /* For example Enter two times: do not write a rounded value. */
        m_s.entry = FIELD_NONE;
        snprintf(m_text, sizeof(m_text), "%s: no new value, so nothing is written.", info.name);
        say(m_text, "", 0);
        return;
    }
    if (!value_fits(field, steps))
    {
        return;
    }
    m_s.entry = FIELD_NONE;
    if (is_limit(field))
    {
        m_s.limit = field;
        m_s.entry_steps = steps;
        say("", "", 0);
        open_dialog(DIALOG_LIMIT);
    }
    else
    {
        write_value(field, steps);
    }
}

/* The shape is a choice. While a waveform runs, Enter changes it at once. */
static void shape_key(panel_key_t key)
{
    if (key == KEY_UP)
    {
        m_s.entry_steps = (m_s.entry_steps <= 1) ? ((int32_t)SHAPE_COUNT - 1) : (m_s.entry_steps - 1);
    }
    else if (key == KEY_DOWN)
    {
        m_s.entry_steps = (m_s.entry_steps >= ((int32_t)SHAPE_COUNT - 1)) ? 1 : (m_s.entry_steps + 1);
    }
    else if (key == KEY_ENTER)
    {
        const bool runs = waveform_name() != NULL;

        m_s.entry = FIELD_NONE;
        if (runs && !write_word(FIELD_SHAPE, (uint32_t)m_s.entry_steps))
        {
            not_sent("the firmware refused the shape.", "The waveform did not change.");
            return;
        }
        m_s.shape = (uint32_t)m_s.entry_steps;
        snprintf(m_text, sizeof(m_text), "Shape: %s.", m_shapes[m_s.shape]);
        say(m_text, runs ? "The waveform runs with it now." : "The waveform does not run yet.", LOOK_GREEN);
    }
}

/* An arrow key in the open field. Up and Down stop at the limits. */
static void step_field(panel_key_t key)
{
    const field_info_t info = field_info(m_s.entry);
    const int32_t low = low_steps(&info), high = high_steps(&info);
    const int32_t step = power_of_ten(info.decimals + m_s.place);
    const int top = (high >= (100 * power_of_ten(info.decimals))) ? 2 : (high >= (10 * power_of_ten(info.decimals))) ? 1 : 0;
    int32_t steps;

    if (m_s.typed)
    {
        /* The arrow keys continue with the typed value, if it is good. */
        if (!read_field(&info, &steps))
        {
            return;
        }
        m_s.entry_steps = steps;
        m_s.typed = false;
    }
    if ((key == KEY_LEFT) && (m_s.place < top))
    {
        m_s.place++;
    }
    else if ((key == KEY_RIGHT) && (m_s.place > -info.decimals))
    {
        m_s.place--;
    }
    else if ((key == KEY_UP) || (key == KEY_DOWN))
    {
        steps = m_s.entry_steps + ((key == KEY_UP) ? step : -step);
        if ((steps >= low) && (steps <= high))
        {
            m_s.entry_steps = steps;
            m_s.changed = true;
        }
    }
}

static void field_key(panel_key_t key)
{
    size_t n;

    if (key == KEY_ESC)
    {
        m_s.entry = FIELD_NONE;
        say("Entry cancelled. Nothing is changed.", "", 0);
        return;
    }
    if (m_s.entry == FIELD_SHAPE)
    {
        shape_key(key);
        return;
    }
    if (key == KEY_ENTER)
    {
        write_field();
        return;
    }
    if ((key == KEY_UP) || (key == KEY_DOWN) || (key == KEY_LEFT) || (key == KEY_RIGHT))
    {
        step_field(key);
        return;
    }
    if (key == KEY_BACKSPACE)
    {
        if (!m_s.typed)
        {
            char text[12];

            snprintf(m_s.entry_text, sizeof(m_s.entry_text), "%s",
                     steps_text(text, m_s.entry_steps, field_info(m_s.entry).decimals, 1));
        }
        n = strlen(m_s.entry_text);
        m_s.entry_text[(n > 0u) ? (n - 1u) : 0u] = '\0';
        m_s.typed = m_s.changed = true;
        return;
    }
    if (key < (panel_key_t)0x100)
    {
        /* Take each character, also a wrong one: the operator sees it, and Enter
         * refuses it. A dropped character could make "0,5" into "05". */
        n = m_s.typed ? strlen(m_s.entry_text) : 0u;
        if (n < (sizeof(m_s.entry_text) - 1u))
        {
            m_s.entry_text[n] = (char)key;
            m_s.entry_text[n + 1u] = '\0';
        }
        else
        {
            m_s.entry_text[n - 1u] = '#';       /* too long: not a number any more */
            say("The entry is too long.", "Correct it with Backspace, or push Esc.", LOOK_RED);
        }
        m_s.typed = m_s.changed = true;
    }
}

/***** Parameter sets *****/

static bool set_is_stored(uint32_t set)
{
    return (REGS.byName.PARAMS_SETS_VALID & (1uL << set)) != 0u;
}

/* The conditions of Load and Save. False: the message tells why. */
static bool store_allowed(bool save)
{
    char reason[64];
    const char *why = NULL, *next = "";
    const refusal_t refusal = save ? refusal_NONE : machine_check(machine_message_LOAD_PARAMETERS);

    if ((m_s.store != DIALOG_NONE) || (REGS.byName.PARAMS_STORE_STATUS == flash_store_status_BUSY))
    {
        why = "a Load or a Save is in progress.";
        next = "Wait until it is finished.";
    }
    else if (!save && !set_is_stored((uint32_t)m_s.row))
    {
        snprintf(reason, sizeof(reason), "set %d is empty.", m_s.row + 1);
        why = reason;
    }
    else if (refusal == refusal_STATE)
    {
        snprintf(reason, sizeof(reason), "the machine is in %s.", get_machine_state_string());
        why = reason;
        next = "Go to OFF first.";
    }
    else if (refusal != refusal_NONE)
    {
        snprintf(reason, sizeof(reason), "%s.", machine_refusal_text(refusal));
        why = reason;
        next = "Wait until it is finished.";
    }
    if (why != NULL)
    {
        snprintf(m_text, sizeof(m_text), "%s refused: %s", save ? "Save" : "Load", why);
        say(m_text, next, LOOK_RED);
    }
    return why == NULL;
}

/* Select the set, then give the system command, as the other interfaces do. */
static void start_store(bool save)
{
    const uint32_t old_set = REGS.byName.PARAMS_SET;
    const uint32_t set = (uint32_t)m_s.row;
    uint32_t value = 0;
    reply_t reply;
    bool ok;

    dsSetRegister((uint16_t)REG_WORD(PARAMS_SET), set, &reply);
    ok = (reply.val == WRITE_REGISTER_OK_REPLY_VAL) && (REGS.byName.PARAMS_SET == set);
    if (ok)
    {
        (void)dsProcessSysCommand((ds_sys_command_t)(save ? command_SAVE_PARAMETERS : command_LOAD_PARAMETERS), 0, &value, &reply);
        ok = (reply.val == SYS_COMMAND_OK_REPLY_VAL);
    }
    if (!ok)
    {
        dsSetRegister((uint16_t)REG_WORD(PARAMS_SET), old_set, &reply);
        snprintf(m_text, sizeof(m_text), "%s refused: %s.", save ? "Save" : "Load",
                 (value != refusal_NONE) ? machine_refusal_text((refusal_t)value) : "the firmware did not accept it");
        say(m_text, "Nothing is changed.", LOOK_RED);
        return;
    }
    m_s.store = save ? DIALOG_SAVE : DIALOG_LOAD;
    m_s.store_set = set;
    snprintf(m_text, sizeof(m_text), "%s of set %lu in progress.", save ? "Save" : "Load", (unsigned long)(set + 1u));
    say(m_text, "", 0);
}

/* The reply to Load and Save means "accepted". The store status gives the result. */
static void check_store(void)
{
    const uint32_t status = REGS.byName.PARAMS_STORE_STATUS;
    const bool save = m_s.store == DIALOG_SAVE;
    const unsigned long set = (unsigned long)(m_s.store_set + 1u);
    const char *next = "";
    uint8_t look = LOOK_GREEN;
    char time[25], text[12];

    if ((m_s.store == DIALOG_NONE) || (status == flash_store_status_BUSY))
    {
        return;
    }
    m_s.store = DIALOG_NONE;
    (void)at_time(time, rtc_time_now_s());
    if (save && (status == flash_store_status_SAVED))
    {
        snprintf(m_text, sizeof(m_text), "Set %lu saved%s.", set, time);
    }
    else if (save && (status == flash_store_status_UNCHANGED))
    {
        snprintf(m_text, sizeof(m_text), "Set %lu has these values already, so nothing is written.", set);
    }
    else if (!save && ((status == flash_store_status_LOADED) || (status == flash_store_status_RESTORED)))
    {
        snprintf(m_text, sizeof(m_text), "Set %lu loaded%s. The setpoint is %s V now.", set, time, number(text, REGS.byName.V_PS_SETPOINT, 3));
        if (status == flash_store_status_RESTORED)
        {
            next = "The newest copy of the set was damaged. These values are from the older copy.";
            look = LOOK_YELLOW;
        }
    }
    else if (status == flash_store_status_REFUSED)
    {
        snprintf(m_text, sizeof(m_text), "%s of set %lu refused%s.", save ? "Save" : "Load", set, save ? "" : ": the set is empty or damaged");
        next = "Nothing is changed.";
        look = LOOK_RED;
    }
    else
    {
        snprintf(m_text, sizeof(m_text), "%s of set %lu FAILED: an error of the parameter flash.", save ? "Save" : "Load", set);
        next = save ? "The older copy of the set is still good." : "Examine the setpoint and the limits before you go to ON.";
        look = LOOK_RED;
    }
    say(m_text, next, look);
}

/***** Waveform *****/

static bool wave_allowed(void)
{
    const field_info_t frequency = field_info(FIELD_FREQUENCY);
    const char *why = NULL, *next = "";
    char text[12], low[12], reason[48];

    if (!wave_fits(REGS.byName.WAVEFORM_AMPLITUDE, REGS.byName.WAVEFORM_OFFSET))
    {
        snprintf(reason, sizeof(reason), "it goes out of %s to %s V.",
                 number(low, PARS.byName.V_PS_SETPOINT_MIN, 3), number(text, PARS.byName.V_PS_SETPOINT_MAX, 3));
        why = reason;
        next = "Change the amplitude or the offset.";
    }
    else if (!((frequency.value >= frequency.low) && (frequency.value <= frequency.high)))
    {
        snprintf(reason, sizeof(reason), "the frequency is not in 0.0 to %s Hz.", steps_text(text, high_steps(&frequency), 1, 1));
        why = reason;
        next = "Change the frequency.";
    }
    if (why != NULL)
    {
        snprintf(m_text, sizeof(m_text), "Start of the waveform refused: %s", why);
        say(m_text, next, LOOK_RED);
    }
    return why == NULL;
}

/* `shape` 0 stops the waveform. */
static void set_waveform(uint32_t shape)
{
    char time[25], text[12];

    if (!write_word(FIELD_SHAPE, shape))
    {
        not_sent("the firmware refused the waveform.", "The waveform did not change.");
        return;
    }
    if (shape == 0u)
    {
        snprintf(m_text, sizeof(m_text), "Waveform stopped. The reference is the setpoint, %s V.", number(text, REGS.byName.V_PS_SETPOINT, 3));
    }
    else
    {
        snprintf(m_text, sizeof(m_text), "Waveform started%s: %s.", at_time(time, rtc_time_now_s()), m_shapes[shape]);
    }
    say(m_text, "", LOOK_GREEN);
}

/***** Dialogs *****/

/* The conditions changed while a dialog was open: do not let the operator confirm it. */
static void check_dialog(void)
{
    bool allowed = true;

    if (m_s.dialog == DIALOG_ON)
    {
        const refusal_t why = machine_check(machine_message_GO_TO_ON);

        allowed = why == refusal_NONE;
        if (!allowed)
        {
            say_refused(FOCUS_ON, why);
        }
    }
    else if ((m_s.dialog == DIALOG_LOAD) || (m_s.dialog == DIALOG_SAVE))
    {
        allowed = store_allowed(m_s.dialog == DIALOG_SAVE);
    }
    else if (m_s.dialog == DIALOG_WAVE)
    {
        allowed = wave_allowed();
    }
    else if (m_s.dialog == DIALOG_LIMIT)
    {
        allowed = value_fits(m_s.limit, m_s.entry_steps);
    }
    if (!allowed)
    {
        close_dialog();
    }
}

static void dialog_key(panel_key_t key)
{
    const dialog_t dialog = m_s.dialog;

    if ((key == KEY_LEFT) || (key == KEY_RIGHT) || (key == KEY_TAB) || (key == KEY_BACK_TAB))
    {
        m_s.yes = !m_s.yes;
        return;
    }
    if ((key != KEY_ENTER) && (key != KEY_ESC))
    {
        return;
    }
    m_s.dialog = DIALOG_NONE;
    if ((key == KEY_ESC) || !m_s.yes)
    {
        say("Cancelled. Nothing is changed.", "", 0);
        return;
    }
    switch (dialog)
    {
        case DIALOG_TAKE:  take_control(); break;
        case DIALOG_ON:    send_command(FOCUS_ON); break;
        case DIALOG_LOAD:
        case DIALOG_SAVE:  start_store(dialog == DIALOG_SAVE); break;
        case DIALOG_WAVE:  set_waveform(m_s.shape); break;
        case DIALOG_LIMIT: write_value(m_s.limit, m_s.entry_steps); break;
        case DIALOG_QUIT:  m_s.quit = true; break;
        default: break;
    }
}

/***** Pages *****/

static void open_page(page_t page)
{
    m_s.page = (m_s.page == page) ? PAGE_MAIN : page;   /* the same key goes back */
    m_s.row  = 0;
    m_s.save = false;
    if ((m_s.page == PAGE_SETS) && (REGS.byName.PARAMS_SET_ACTIVE < FLASH_STORE_SET_COUNT))
    {
        m_s.row = (int)REGS.byName.PARAMS_SET_ACTIVE;
    }
}

/* Enter on the page of the sets, the waveform or the limits. */
static void page_enter(void)
{
    if (m_s.page == PAGE_SETS)
    {
        if (!no_control(m_s.save ? "Save" : "Load") && store_allowed(m_s.save))
        {
            open_dialog(m_s.save ? DIALOG_SAVE : DIALOG_LOAD);
        }
    }
    else if (m_s.page == PAGE_LIMITS)
    {
        open_field((field_t)(FIELD_I_LIMIT + m_s.row));
    }
    else if ((m_s.page == PAGE_WAVE) && (m_s.row == 0))
    {
        if (!no_control("Shape"))
        {
            m_s.entry = FIELD_SHAPE;
            m_s.entry_steps = (int32_t)m_s.shape;
            say("Select the shape with Up and Down. Nothing changes before Enter.", "", 0);
        }
    }
    else if ((m_s.page == PAGE_WAVE) && (m_s.row < (WAVE_ROWS - 1)))
    {
        open_field((field_t)(FIELD_SHAPE + m_s.row));
    }
    else if ((m_s.page == PAGE_WAVE) && !no_control("Waveform"))
    {
        if (waveform_name() != NULL)
        {
            set_waveform(0u);
        }
        else if (wave_allowed())
        {
            open_dialog(DIALOG_WAVE);
        }
    }
}

/* Pages of the history: page 0 has the newest events. */
static int history_pages(void)
{
    uint32_t oldest, newest;

    event_history_range(&oldest, &newest);
    return (int)((newest - oldest) / HISTORY_ROWS) + 1;
}

static void page_key(panel_key_t key)
{
    const int rows = (m_s.page == PAGE_SETS) ? (int)FLASH_STORE_SET_COUNT : (m_s.page == PAGE_WAVE) ? WAVE_ROWS :
                     (m_s.page == PAGE_LIMITS) ? LIMIT_ROWS : (m_s.page == PAGE_HISTORY) ? history_pages() : 1;

    if (key == KEY_ENTER)
    {
        page_enter();
    }
    else if (((key == KEY_UP) || (key == KEY_BACK_TAB)) && (m_s.row > 0))
    {
        m_s.row--;
    }
    else if (((key == KEY_DOWN) || (key == KEY_TAB)) && (m_s.row < (rows - 1)))
    {
        m_s.row++;
    }
    else if ((key == KEY_LEFT) || (key == KEY_RIGHT))
    {
        m_s.save = key == KEY_RIGHT;
    }
}

static void enter_key(void)
{
    if ((m_s.focus == FOCUS_ON) && m_s.in_control)
    {
        /* Do not send ON here, also not to get its refusal: the conditions can
         * become good at this moment. Only the dialog sends it. */
        const refusal_t why = machine_check(machine_message_GO_TO_ON);

        if (why == refusal_NONE)
        {
            open_dialog(DIALOG_ON);
        }
        else
        {
            say_refused(FOCUS_ON, why);
        }
    }
    else if (m_s.focus <= FOCUS_SOFT)
    {
        send_command(m_s.focus);
    }
    else if (m_s.focus == FOCUS_SETPOINT)
    {
        open_field(FIELD_SETPOINT);
    }
    else if (m_s.in_control)
    {
        release_control();
        snprintf(m_text, sizeof(m_text), "The control is released. The machine stays in %s.", get_machine_state_string());
        say(m_text, "", 0);
    }
    else if (control_owner() != ds_control_UNDECIDED)
    {
        open_dialog(DIALOG_TAKE);
    }
    else
    {
        take_control();
    }
}

/* The client gave a window size that is too small for the screen. A client
 * that gives no size (0) must have a sufficient window. */
static bool window_too_small(void)
{
    const input_t *in = &m_s.input;

    return ((in->width != 0u) && (in->width < SCREEN_W)) || ((in->height != 0u) && (in->height < SCREEN_H));
}

static void handle_key(panel_key_t key)
{
    if (key == KEY_WINDOW)
    {
        m_s.all = true;
        return;
    }
    check_control();
    if (window_too_small())
    {
        return;                 /* the operator cannot see the controls: no action */
    }
    check_dialog();
    if (m_s.dialog_closed)
    {
        if ((xTaskGetTickCount() - m_s.closed_since) < pdMS_TO_TICKS(CONTROL_PANEL_CLOSED_MS))
        {
            return;
        }
        m_s.dialog_closed = false;
    }
    if (m_s.dialog != DIALOG_NONE)
    {
        if (m_s.dialog_shown)
        {
            dialog_key(key);
        }
    }
    else if (m_s.entry != FIELD_NONE)
    {
        field_key(key);
    }
    else if ((key == (panel_key_t)'i') || (key == (panel_key_t)'I'))
    {
        open_page(PAGE_LIST);
    }
    else if ((key == (panel_key_t)'p') || (key == (panel_key_t)'P'))
    {
        open_page(PAGE_SETS);
    }
    else if ((key == (panel_key_t)'w') || (key == (panel_key_t)'W'))
    {
        open_page(PAGE_WAVE);
    }
    else if ((key == (panel_key_t)'l') || (key == (panel_key_t)'L'))
    {
        open_page(PAGE_LIMITS);
    }
    else if ((key == (panel_key_t)'h') || (key == (panel_key_t)'H'))
    {
        open_page(PAGE_HISTORY);
    }
    else if ((m_s.page != PAGE_MAIN) && (key == KEY_ESC))
    {
        m_s.page = PAGE_MAIN;
    }
    else if ((key == KEY_ENTER) && (m_s.page == PAGE_MAIN))
    {
        enter_key();
    }
    else if ((key == (panel_key_t)'q') || (key == (panel_key_t)'Q'))
    {
        if (m_s.in_control && (get_machine_state() == machine_state_ON))
        {
            open_dialog(DIALOG_QUIT);
        }
        else
        {
            m_s.quit = true;
        }
    }
    else if (m_s.page == PAGE_MAIN)     /* a control that is not on the screen never acts */
    {
        move_focus(key);
    }
    else
    {
        page_key(key);
    }
}

/******************************* Drawing *******************************/

static void draw_header(void)
{
    static const char live[4] = { '|', '/', '-', '\\' };
    const uint32_t ip = FreeRTOS_GetIPAddress();
    const uint32_t now = rtc_time_now_s();
    rtc_time_parts_t t;

    snprintf(m_text, sizeof(m_text), "%80s", "");
    put(0, 0, m_text, LOOK_REVERSE);
    put(0, 1, "SCE2-CC control panel " FW_VERSION_TEXT, LOOK_REVERSE);
    FreeRTOS_inet_ntoa(ip, m_text);
    put(0, 28, m_text, LOOK_REVERSE);
    if (now != 0u)
    {
        rtc_time_split(now, &t);
        snprintf(m_text, sizeof(m_text), "UTC %04u-%02u-%02u %02u:%02u:%02u", (unsigned)t.year, (unsigned)t.month,
                 (unsigned)t.day, (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second);
        put(0, 45, m_text, LOOK_REVERSE);
    }
    else
    {
        put(0, 45, "UTC time not set", LOOK_REVERSE);
    }
    snprintf(m_text, sizeof(m_text), "LIVE %c", live[m_s.pictures % 4u]);
    put(0, 72, m_text, LOOK_REVERSE);
}

static void draw_state(void)
{
    const char *shape = waveform_name();
    const uint32_t up = (uint32_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
    const machine_state_t state = get_machine_state();
    const bool runs = loop_runs();
    char value[12];
    uint8_t look = LOOK_REVERSE;

    switch (state)
    {
        case machine_state_STANDBY:   look |= LOOK_YELLOW; break;
        case machine_state_ON:        look |= LOOK_GREEN; break;
        case machine_state_INTERLOCK: look |= LOOK_RED; break;
        default: break;
    }
    box(1, 0, 7, 40, "STATE");
    put(2, 2, "Machine", 0);
    snprintf(m_text, sizeof(m_text), " %s ", get_machine_state_string());
    put(2, 15, m_text, look);

    put(3, 2, "Output", 0);
    if (runs == (state == machine_state_ON))
    {
        put(3, 16, runs ? "on, the loop runs" : "off", runs ? LOOK_GREEN : 0u);
    }
    else
    {
        /* CM7 does not do what the state says (for some ms after each change, too). */
        put(3, 16, runs ? "ON, the loop still runs" : "off, the loop is off", LOOK_RED);
    }

    put(4, 2, "In control", 0);
    put(4, 16, owner_name(control_owner()), m_s.in_control ? LOOK_BOLD : LOOK_YELLOW);

    put(5, 2, "Reference", 0);
    if (shape == NULL)
    {
        put(5, 16, "fixed setpoint", 0);
    }
    else
    {
        snprintf(m_text, sizeof(m_text), "%s %s Hz", shape, number(value, REGS.byName.WAVEFORM_FREQUENCY, 1));
        put(5, 16, m_text, LOOK_YELLOW);
    }

    put(6, 2, "Up time", 0);
    snprintf(m_text, sizeof(m_text), "%lu d %02lu:%02lu:%02lu", (unsigned long)(up / 86400u),
             (unsigned long)((up / 3600u) % 24u), (unsigned long)((up / 60u) % 60u), (unsigned long)(up % 60u));
    put(6, 16, m_text, 0);
}

static void draw_value(int r, const char *name, float value, int decimals, const char *unit, uint8_t look)
{
    char text[12];

    put(r, 42, name, 0);
    snprintf(m_text, sizeof(m_text), "%7s %s", number(text, value, decimals), unit);
    put(r, 57, m_text, look);
}

static void draw_measured(void)
{
    const bool live = ADC_readings_ok();
    const uint8_t look = live ? LOOK_BOLD : LOOK_DIM;
    const float v_limit = PARS.byName.V_PS_INTERLOCK_VAL;
    char low[12], high[12];

    /* The registers keep the last values when the ADC stops. */
    box(1, 40, 7, 40, live ? "MEASURED" : "MEASURED: OLD, THE ADC STOPPED");
    draw_value(2, "Setpoint", REGS.byName.V_PS_SETPOINT, 3, "V", LOOK_BOLD);
    draw_value(3, "Output voltage", REGS.byName.V_PS_MEAS, 3, "V", look);
    draw_value(4, "Output current", REGS.byName.I_PS_MEAS, 3, "A", look);
    draw_value(5, "DC link", REGS.byName.V_DC_LINK, 2, "V", look);
    draw_value(6, "Board temp.", REGS.byName.ANA_TEMPERATURE, 1, "C", LOOK_BOLD);

    snprintf(m_text, sizeof(m_text), "max  %s", number(high, v_limit, 3));
    put(2, 67, m_text, LOOK_DIM);
    snprintf(m_text, sizeof(m_text), "trip %s", limit(high, v_limit, 3, V_PS_INTERLOCK_BIT, false));
    put(3, 67, m_text, LOOK_DIM);
    snprintf(m_text, sizeof(m_text), "trip %s", limit(high, PARS.byName.I_PS_INTERLOCK_VAL, 3, I_PS_INTERLOCK_BIT, false));
    put(4, 67, m_text, LOOK_DIM);
    snprintf(m_text, sizeof(m_text), "%s..%s", limit(low, PARS.byName.DC_LINK_LOW_INTERLOCK_VAL, 2, DC_LINK_LOW_INTERLOCK_BIT, true),
             limit(high, PARS.byName.DC_LINK_HIGH_INTERLOCK_VAL, 2, DC_LINK_HIGH_INTERLOCK_BIT, true));
    m_text[12] = '\0';          /* the space in the box */
    put(5, 67, m_text, LOOK_DIM);
    snprintf(m_text, sizeof(m_text), "trip %s", limit(high, PARS.byName.ANA_TEMP_INTERLOCK_VAL, 1, ANA_TEMP_INTERLOCK_BIT, true));
    put(6, 67, m_text, LOOK_DIM);
}

/* The lines of one box of the main screen. */
#define BITS_LINES      4

static uint32_t count_bits(uint32_t value)
{
    uint32_t n = 0;

    for (; value != 0u; value &= value - 1u)
    {
        n++;
    }
    return n;
}

/* The name of a bit for the screen. A bit with no name shows its number. */
static const char *shown_name(char text[28], const char *(*name_of)(uint32_t), uint32_t bit)
{
    const char *name = name_of(bit);

    if (name == NULL)
    {
        snprintf(text, 28, "bit %lu (no name)", (unsigned long)count_bits(bit - 1u));
        name = text;
    }
    return name;
}

/* The names of the set bits: first the bits in `first`, then in `second`, then
 * the others. Only the interlocks have an order and times. */
static void draw_bits(int c, uint32_t bits, const char *(*name_of)(uint32_t), uint32_t first, uint32_t second,
                      const uint32_t time[2], uint8_t look)
{
    const uint32_t total = count_bits(bits);
    const uint32_t lines = (total > BITS_LINES) ? (BITS_LINES - 1u) : total;
    char at[25], number_of[28];

    if (total == 0u)
    {
        put(9, c, "none", LOOK_DIM);
        return;
    }
    for (uint32_t i = 0; i < lines; i++)
    {
        const int order = ((bits & first) != 0u) ? 0 : ((bits & second) != 0u) ? 1 : 2;
        const uint32_t bit = lowest_bit((order == 0) ? (bits & first) : (order == 1) ? (bits & second) : bits);
        const char *name = shown_name(number_of, name_of, bit);

        bits &= ~bit;
        if (time == NULL)
        {
            put(9 + (int)i, c, name, look);
            continue;
        }
        snprintf(m_text, sizeof(m_text), "%s%-23s%s", (order == 0) ? "1st " : (order == 1) ? "2nd " : "    ", name,
                 (order == 2) ? "" : (time[order] == 0u) ? "no time" : clock_text(at, time[order]));
        put(9 + (int)i, c, m_text, look);
    }
    if (total > lines)
    {
        snprintf(m_text, sizeof(m_text), "+ %lu more: push I", (unsigned long)(total - lines));
        put(9 + (int)lines, c, m_text, look);
    }
}

static void draw_interlocks(void)
{
    const uint32_t time[2] = { REGS.byName.FIRST_INTERLOCK_TIME, REGS.byName.SECOND_INTERLOCK_TIME };

    box(8, 0, 6, 40, "INTERLOCKS");
    box(8, 40, 6, 40, "WARNINGS");
    draw_bits(2, REGS.byName.INTERLOCKS, interlock_name, REGS.byName.FIRST_INTERLOCK, REGS.byName.SECOND_INTERLOCK, time, LOOK_RED);
    draw_bits(42, REGS.byName.WARNINGS, warning_name, 0u, 0u, NULL, LOOK_YELLOW);
}

/* A field of 12 columns: the value, or the open entry. `value` is the live value. */
static void draw_field(int r, int c, field_t field, bool focus)
{
    const field_info_t info = field_info(field);
    const bool can = m_s.in_control;
    char value[12];

    if (m_s.entry != field)
    {
        snprintf(m_text, sizeof(m_text), focus ? (can ? ">[%7s ]<" : ">(%7s )<") : (can ? " [%7s ] " : " (%7s ) "),
                 number(value, info.value, info.decimals));
        put(r, c, m_text, focus ? LOOK_REVERSE : can ? 0 : LOOK_DIM);
        return;
    }
    put(r, c + 1, "[        ]", LOOK_BOLD);
    if (m_s.typed)
    {
        put(r, c + 2, m_s.entry_text, LOOK_BOLD);
        put(r, c + 2 + (int)strlen(m_s.entry_text), "_", LOOK_REVERSE);
        return;
    }
    /* Show the selected digit also when it is a zero at the left. */
    snprintf(m_text, sizeof(m_text), "%7s", steps_text(value, m_s.entry_steps, info.decimals, (m_s.place > 0) ? (m_s.place + 1) : 1));
    put(r, c + 2, m_text, LOOK_BOLD);
    const int digit = c + 8 - ((m_s.place >= 0) ? (m_s.place + ((info.decimals > 0) ? (info.decimals + 1) : 0)) : (info.decimals + m_s.place));

    m_new[r][digit].look = LOOK_REVERSE;
}

/* The step or "typed value" of the open field. */
static const char *step_text(char text[24])
{
    const field_info_t info = field_info(m_s.entry);
    char value[12];

    if (m_s.typed)
    {
        return "typed value";
    }
    snprintf(text, 24, "step %s %s", steps_text(value, power_of_ten(info.decimals + m_s.place), info.decimals, 1), info.unit);
    return text;
}

static void draw_controls(void)
{
    const bool focus = (m_s.dialog == DIALOG_NONE) && (m_s.entry == FIELD_NONE);
    char value[12], low[12];
    int c = 2;

    box(14, 0, 7, 80, "CONTROLS");
    for (int i = FOCUS_OFF; i <= FOCUS_SOFT; i++)
    {
        c += (i == FOCUS_RESET) ? 5 : 0;
        const bool can = m_s.in_control && (machine_check(m_commands[i].message) == refusal_NONE);

        c = button(16, c, m_commands[i].name, can, focus && (m_s.focus == (focus_t)i));
    }
    put(18, 3, "Setpoint", 0);
    draw_field(18, 11, FIELD_SETPOINT, focus && (m_s.focus == FOCUS_SETPOINT));
    if (m_s.entry == FIELD_NONE)
    {
        snprintf(m_text, sizeof(m_text), "V   %s to %s", number(low, setpoint_low(), 3), number(value, PARS.byName.V_PS_SETPOINT_MAX, 3));
    }
    else
    {
        char step[24];

        snprintf(m_text, sizeof(m_text), "V   %s", step_text(step));
    }
    put(18, 24, m_text, 0);
    (void)button(18, 47, m_s.in_control ? "Release control" : "Take control", true, focus && (m_s.focus == FOCUS_CONTROL));
}

/* All names of one type, with the state of each. `off` = the bits that
 * INTERLOCKS_MASK disables. */
static void draw_all_bits(int c, const char *title, uint32_t bits, uint32_t off, const char *(*name_of)(uint32_t),
                          const char *set, uint8_t look)
{
    char number_of[28];
    int r = 3;

    box(1, c, 20, 40, title);
    for (uint32_t i = 0; i < 32u; i++)
    {
        const uint32_t bit = 1uL << i;
        const bool on = (bits & bit) != 0u;

        if ((name_of(bit) == NULL) && !on)
        {
            continue;
        }
        if (r > 19)
        {
            put(20, c + 11, " more: use STATE:GENERAL:S ", look);
            return;
        }
        put(r, c + 2, on ? set : ((off & bit) != 0u) ? "DISABLED" : "-", on ? (LOOK_REVERSE | look) : ((off & bit) != 0u) ? LOOK_YELLOW : LOOK_DIM);
        put(r, c + 11, shown_name(number_of, name_of, bit), on ? look : 0u);
        r++;
    }
}

static void draw_list(void)
{
    draw_all_bits(0, "ALL INTERLOCKS", REGS.byName.INTERLOCKS, ~PARS.byName.INTERLOCKS_MASK, interlock_name, "ACTIVE  ", LOOK_RED);
    draw_all_bits(40, "ALL WARNINGS", REGS.byName.WARNINGS, 0u, warning_name, "LATCHED ", LOOK_YELLOW);
}

/* Something of a page can have the focus. */
static bool page_focus(void)
{
    return (m_s.dialog == DIALOG_NONE) && (m_s.entry == FIELD_NONE);
}

static void draw_sets(void)
{
    char name[FLASH_STORE_NAME_BYTES];

    box(1, 0, 20, 80, "PARAMETER SETS");
    put(3, 4, "Set   Name                              Stored    Use", LOOK_DIM);
    for (uint32_t k = 0; k < FLASH_STORE_SET_COUNT; k++)
    {
        const bool stored = set_is_stored(k), selected = (int)k == m_s.row;

        flash_store_set_name(k, name);
        snprintf(m_text, sizeof(m_text), "%c %lu    %-34s%-10s%-7s%c", selected ? '>' : ' ', (unsigned long)(k + 1u),
                 !stored ? "-" : (name[0] != '\0') ? name : "(no name)", stored ? "yes" : "empty",
                 (k == REGS.byName.PARAMS_SET_ACTIVE) ? "active" : "", selected ? '<' : ' ');
        put(4 + (int)k, 3, m_text, selected ? LOOK_REVERSE : stored ? 0u : LOOK_DIM);
    }
    const bool can = m_s.in_control && (m_s.store == DIALOG_NONE);
    const int c = button(14, 3, "Load", can && machine_allows_config() && set_is_stored((uint32_t)m_s.row), page_focus() && !m_s.save);

    (void)button(14, c, "Save here", can, page_focus() && m_s.save);
    put(16, 4, "Load:  only in OFF or INTERLOCK. The setpoint then comes from the set.", LOOK_DIM);
    put(17, 4, "Save:  writes the present parameters and limits into the selected set.", LOOK_DIM);
    put(18, 4, "       The live setpoint and the waveform are not stored.", LOOK_DIM);
}

static void draw_wave(void)
{
    const bool can = m_s.in_control, focus = page_focus();
    const char *runs = waveform_name();
    char a[12], b[12], step[24];

    if (runs != NULL)
    {
        m_s.shape = REGS.byName.WAVEFORM_MODE;      /* the screen shows the shape that runs */
    }
    box(1, 0, 20, 80, "WAVEFORM");
    put(3, 4, "Now", 0);
    if (runs != NULL)
    {
        snprintf(m_text, sizeof(m_text), "runs: %s %s Hz", runs, number(a, REGS.byName.WAVEFORM_FREQUENCY, 1));
        put(3, 18, m_text, LOOK_GREEN);
    }
    else
    {
        put(3, 18, "off, the reference is the setpoint", 0);
    }

    put(5, 4, "Shape", 0);
    const bool open = m_s.entry == FIELD_SHAPE, selected = focus && (m_s.row == 0);

    snprintf(m_text, sizeof(m_text), selected ? (can ? ">[%-15s]<" : ">(%-15s)<") : (can ? " [%-15s] " : " (%-15s) "),
             m_shapes[open ? (uint32_t)m_s.entry_steps : m_s.shape]);
    put(5, 17, m_text, (selected || open) ? LOOK_REVERSE : can ? 0u : LOOK_DIM);

    for (int i = 0; i < 4; i++)
    {
        const field_t field = (field_t)(FIELD_AMPLITUDE + i);

        put(7 + i, 4, m_fields[field].name, 0);
        draw_field(7 + i, 17, field, focus && (m_s.row == (i + 1)));
        put(7 + i, 30, m_fields[field].unit, 0);
        if (m_s.entry == field)
        {
            put(7 + i, 36, step_text(step), LOOK_BOLD);
        }
        else if (field == FIELD_PHASE)
        {
            put(7 + i, 36, "used at the next start", LOOK_DIM);
        }
    }

    put(12, 4, "Reference", 0);
    snprintf(m_text, sizeof(m_text), "%s to %s V", number(a, wave_low(), 3), number(b, wave_high(), 3));
    put(12, 18, m_text, LOOK_BOLD | (wave_fits(REGS.byName.WAVEFORM_AMPLITUDE, REGS.byName.WAVEFORM_OFFSET) ? 0u : LOOK_RED));
    snprintf(m_text, sizeof(m_text), "permitted %s to %s V", number(a, PARS.byName.V_PS_SETPOINT_MIN, 3), number(b, PARS.byName.V_PS_SETPOINT_MAX, 3));
    put(12, 42, m_text, LOOK_DIM);
    (void)button(14, 17, (runs != NULL) ? "Stop the waveform" : "Start the waveform", can, focus && (m_s.row == (WAVE_ROWS - 1)));

    put(16, 4, "Machine", 0);
    put(16, 18, get_machine_state_string(), LOOK_BOLD);
    put(17, 4, "Output", 0);
    snprintf(m_text, sizeof(m_text), "%s V", number(a, REGS.byName.V_PS_MEAS, 3));
    put(17, 18, m_text, ADC_readings_ok() ? LOOK_BOLD : LOOK_DIM);
    if (!ADC_readings_ok())
    {
        put(17, 30, "OLD, THE ADC STOPPED", LOOK_RED);
    }
}

static void draw_limits(void)
{
    /* The interlock bit of each limit; 0 = a warning, which has no mask. */
    static const uint32_t bits[LIMIT_ROWS] = { I_PS_INTERLOCK_BIT, V_PS_INTERLOCK_BIT, 0u, DC_LINK_LOW_INTERLOCK_BIT,
                                               0u, DC_LINK_HIGH_INTERLOCK_BIT, 0u, ANA_TEMP_INTERLOCK_BIT };
    const bool live = ADC_readings_ok();
    char a[12], step[24];

    box(1, 0, 20, 80, "LIMITS");
    put(3, 4, "Limit                            Value            Permitted      Now", LOOK_DIM);
    for (int i = 0; i < LIMIT_ROWS; i++)
    {
        const field_t field = (field_t)(FIELD_I_LIMIT + i);
        const field_info_t info = field_info(field);
        const bool temperature = field >= FIELD_TEMP_WARNING;
        const float now = temperature ? REGS.byName.ANA_TEMPERATURE : (field == FIELD_I_LIMIT) ? REGS.byName.I_PS_MEAS :
                          (field == FIELD_V_LIMIT) ? REGS.byName.V_PS_MEAS : REGS.byName.V_DC_LINK;

        put(5 + i, 4, info.name, 0);
        draw_field(5 + i, 35, field, page_focus() && (m_s.row == i));
        put(5 + i, 48, info.unit, 0);
        if (m_s.entry == field)
        {
            put(5 + i, 54, step_text(step), LOOK_BOLD);
        }
        else if ((bits[i] != 0u) && ((PARS.byName.INTERLOCKS_MASK & bits[i]) == 0u))
        {
            put(5 + i, 54, "DISABLED", LOOK_YELLOW);        /* INTERLOCKS_MASK */
        }
        else if ((field >= FIELD_DC_LOW_WARNING) && !(info.value > 0.0f))
        {
            put(5 + i, 54, "0 = OFF", LOOK_YELLOW);
        }
        else
        {
            snprintf(m_text, sizeof(m_text), "%.1f to %.1f", (double)info.low, (double)info.high);
            put(5 + i, 54, m_text, LOOK_DIM);
        }
        snprintf(m_text, sizeof(m_text), "%s %s", number(a, now, temperature ? 1 : 2), info.unit);
        put(5 + i, 69, m_text, (live || temperature) ? 0u : LOOK_DIM);
    }
    if (!live)
    {
        put(14, 4, "THE ADC STOPPED: the voltages and the current in \"Now\" are old.", LOOK_RED);
    }
    put(15, 4, "A change is in force at once, also while the output is on.", LOOK_DIM);
    put(16, 4, "To keep it after a restart: push P, then Save.", LOOK_DIM);
    put(17, 4, "This panel cannot switch a limit off.", LOOK_DIM);
}

/* The history of the interlocks and warnings. m_s.row = the page. */
static void draw_history(void)
{
    uint32_t oldest, newest;
    event_t event;

    event_history_range(&oldest, &newest);
    box(1, 0, 20, 80, "HISTORY");
    put(2, 3, "  No. Time (UTC)            Event                               Machine", LOOK_DIM);
    for (uint32_t i = 0u; i < HISTORY_ROWS; i++)
    {
        const uint32_t back = ((uint32_t)m_s.row * HISTORY_ROWS) + i;

        if (back > (newest - oldest))
        {
            break;
        }
        // An event number with no record: a power loss cut its write.
        if (event_history_read(newest - back, &event))
        {
            event_history_line(m_text, EVENT_LINE_SHORT + 1u, &event);
            put(3 + (int)i, 3, m_text, (event.type == (uint8_t)event_INTERLOCK) ? LOOK_RED :
                                       (event.type == (uint8_t)event_WARNING) ? LOOK_YELLOW : 0u);
        }
    }
    snprintf(m_text, sizeof(m_text), "* = after the last Reset or start   page %d of %d, %s", m_s.row + 1, history_pages(),
             event_history_flash_text());
    put(19, 3, m_text, LOOK_DIM);
}

/* The dialogs of the pages. */
static void draw_store_dialog(bool save)
{
    const uint32_t set = (uint32_t)m_s.row;
    char name[FLASH_STORE_NAME_BYTES];

    flash_store_set_name(set, name);
    snprintf(m_text, sizeof(m_text), "\"%s\"", (name[0] != '\0') ? name : "no name");
    put(8, 14, set_is_stored(set) ? m_text : "(empty)", LOOK_BOLD);
    if (save)
    {
        put(9, 14, set_is_stored(set) ? "The present parameters replace the stored ones." : "The present parameters go into this set.", 0);
        put(10, 14, "You cannot undo this.", 0);
    }
    else
    {
        put(9, 14, "All parameters and limits change to this set.", 0);
        put(10, 14, "It is also the set that the next start uses.", 0);
    }
}

static void draw_wave_dialog(void)
{
    char a[12], b[12], c[12];

    snprintf(m_text, sizeof(m_text), "%s, %s Hz, %s to %s V", m_shapes[m_s.shape], number(a, REGS.byName.WAVEFORM_FREQUENCY, 1),
             number(b, wave_low(), 3), number(c, wave_high(), 3));
    put(8, 14, m_text, LOOK_BOLD);
    snprintf(m_text, sizeof(m_text), "It replaces the setpoint of %s V.", number(a, REGS.byName.V_PS_SETPOINT, 3));
    put(9, 14, m_text, 0);
    snprintf(m_text, sizeof(m_text), "The machine is in %s.", get_machine_state_string());
    put(10, 14, m_text, 0);
}

static void draw_limit_dialog(void)
{
    const field_info_t info = field_info(m_s.limit);
    char text[12];

    put(8, 14, info.name, LOOK_BOLD);
    snprintf(m_text, sizeof(m_text), "Now         %s %s", number(text, info.value, info.decimals), info.unit);
    put(9, 14, m_text, 0);
    snprintf(m_text, sizeof(m_text), "New         %s %s    The machine is in %s.", steps_text(text, m_s.entry_steps, info.decimals, 1),
             info.unit, get_machine_state_string());
    put(10, 14, m_text, 0);
}

/* The reference that ON starts with. */
static void draw_on_dialog(void)
{
    const float v_limit = PARS.byName.V_PS_INTERLOCK_VAL;
    const float setpoint = REGS.byName.V_PS_SETPOINT;
    const char *shape = waveform_name();
    char a[12], b[12];

    if (shape == NULL)
    {
        const bool high = !(setpoint <= v_limit);

        snprintf(m_text, sizeof(m_text), "Setpoint    %s V    %s", number(a, setpoint, 3),
                 high ? "ABOVE THE TRIP LIMIT." : "The output goes to this value.");
        put(8, 14, m_text, high ? (LOOK_BOLD | LOOK_RED) : LOOK_BOLD);
        put(10, 14, "Reference   fixed setpoint", 0);
    }
    else
    {
        snprintf(m_text, sizeof(m_text), "Waveform    %s %s Hz", shape, number(a, REGS.byName.WAVEFORM_FREQUENCY, 1));
        put(8, 14, m_text, LOOK_BOLD);
        snprintf(m_text, sizeof(m_text), "Reference   %s to %s V", number(a, wave_low(), 3), number(b, wave_high(), 3));
        put(10, 14, m_text, 0);
    }
    snprintf(m_text, sizeof(m_text), "DC link     %s V    ", number(a, REGS.byName.V_DC_LINK, 2));
    put(9, 14, m_text, 0);
    if (strcmp(limit(b, PARS.byName.DC_LINK_LOW_INTERLOCK_VAL, 2, DC_LINK_LOW_INTERLOCK_BIT, true), "off") == 0)
    {
        put(9, 14 + (int)strlen(m_text), "The minimum is switched off.", LOOK_YELLOW);
    }
    else
    {
        const int c = 14 + (int)strlen(m_text);

        snprintf(m_text, sizeof(m_text), "The minimum is %s V.", b);
        put(9, c, m_text, 0);
    }
}

static void draw_dialog(void)
{
    static const char * const titles[] = { "", "Take the control?", "Leave the panel?", "Switch the output ON?", "Load parameter set %d?",
                                           "Save into parameter set %d?", "Start the waveform?", "Change the limit?" };
    static const char * const yes[]    = { "", "Yes, take it", "Yes, leave", "Yes, ON", "Yes, load", "Yes, save", "Yes, start", "Yes, change" };

    snprintf(m_text, sizeof(m_text), titles[m_s.dialog], m_s.row + 1);
    box(7, 11, 7, 58, m_text);
    if (m_s.dialog == DIALOG_ON)
    {
        draw_on_dialog();
    }
    else if ((m_s.dialog == DIALOG_LOAD) || (m_s.dialog == DIALOG_SAVE))
    {
        draw_store_dialog(m_s.dialog == DIALOG_SAVE);
    }
    else if (m_s.dialog == DIALOG_WAVE)
    {
        draw_wave_dialog();
    }
    else if (m_s.dialog == DIALOG_LIMIT)
    {
        draw_limit_dialog();
    }
    else if (m_s.dialog == DIALOG_TAKE)
    {
        snprintf(m_text, sizeof(m_text), "The %s has the control now.", owner_name(control_owner()));
        put(8, 14, m_text, LOOK_BOLD);
        put(9, 14, "It cannot write after you take the control.", 0);
        snprintf(m_text, sizeof(m_text), "The machine stays in %s.", get_machine_state_string());
        put(10, 14, m_text, 0);
    }
    else
    {
        snprintf(m_text, sizeof(m_text), "The machine is in %s.", get_machine_state_string());
        put(8, 14, m_text, LOOK_BOLD);
        put(9, 14, "It stays in this state after you leave the panel.", 0);
        put(10, 14, "The control goes to nobody.", 0);
    }
    (void)button(12, 20, "No", true, !m_s.yes);
    (void)button(12, 38, yes[m_s.dialog], true, m_s.yes);
}

static const char *key_line(void)
{
    if (m_s.dialog != DIALOG_NONE)
    {
        return "Left/Right select   Enter confirm   Esc cancel";
    }
    if (m_s.entry != FIELD_NONE)
    {
        return (m_s.entry == FIELD_SHAPE) ? "Up/Down change   Enter write   Esc cancel"
                                          : "Up/Down change   Left/Right digit   0-9 . type   Enter write   Esc cancel";
    }
    switch (m_s.page)
    {
        case PAGE_MAIN: return "Enter select  I interlocks  H history  P sets  W waveform  L limits  Q leave";
        case PAGE_LIST: return "Esc back   H history   P sets   W waveform   L limits   Q leave";
        case PAGE_HISTORY: return "Up newer   Down older   Esc back   Q leave";
        case PAGE_SETS: return "Up/Down set   Left/Right Load or Save   Enter select   Esc back   Q leave";
        default:        return "Up/Down move   Enter select   Esc back   Q leave";
    }
}

static void draw(void)
{
    clear_cells(m_new);
    if (window_too_small())
    {
        snprintf(m_text, sizeof(m_text), "The window is %u x %u.", (unsigned)m_s.input.width, (unsigned)m_s.input.height);
        put(0, 0, m_text, 0);
        put(1, 0, "This panel needs 80 x 24.", 0);
        put(2, 0, "Make the window larger.", 0);
        return;
    }
    draw_header();
    if (m_s.page == PAGE_LIST)
    {
        draw_list();
    }
    else if (m_s.page == PAGE_SETS)
    {
        draw_sets();
    }
    else if (m_s.page == PAGE_WAVE)
    {
        draw_wave();
    }
    else if (m_s.page == PAGE_LIMITS)
    {
        draw_limits();
    }
    else if (m_s.page == PAGE_HISTORY)
    {
        draw_history();
    }
    else
    {
        draw_state();
        draw_measured();
        draw_interlocks();
        draw_controls();
    }
    if (m_s.dialog != DIALOG_NONE)
    {
        draw_dialog();
    }
    put(21, 1, m_s.message[0], m_s.message_look);
    put(22, 1, m_s.message[1], m_s.message_look);
    put(23, 1, key_line(), LOOK_DIM);
}

/******************************** Task *********************************/

/* Serve one connection. It returns when the session ends. */
static void serve(tcp_server_t *server)
{
    uint8_t data[32];
    TickType_t last_picture = 0;
    bool changed = true;

    for (;;)
    {
        /* This wait has the time-out of tcp_server (TCP_SERVER_ACCEPT_POLL_MS). */
        const BaseType_t n = FreeRTOS_recv(m_socket, data, sizeof(data), 0);

        if (n < 0)
        {
            session_lost();
            return;
        }
        for (BaseType_t i = 0; (i < n) && !m_s.quit; i++)
        {
            const panel_key_t key = input_byte(&m_s.input, data[i]);

            m_s.last_byte = xTaskGetTickCount();
            if (key != KEY_NONE)
            {
                handle_key(key);
                changed = true;
            }
            if (m_s.input.reply_ready)
            {
                m_s.input.reply_ready = false;
                (void)FreeRTOS_send(m_socket, m_s.input.reply, sizeof(m_s.input.reply), FREERTOS_MSG_DONTWAIT);
            }
        }
        if (n > 0)
        {
            vTaskDelay(pdMS_TO_TICKS(5));   /* a client that sends without end must not use all the CPU time */
        }
        else
        {
            const panel_key_t key = input_quiet(&m_s.input, xTaskGetTickCount() - m_s.last_byte);

            if (key != KEY_NONE)
            {
                handle_key(key);
                changed = true;
            }
        }
        if (m_s.quit)
        {
            release_control();
            say_goodbye();
            return;
        }

        /* Look for a waiting client. */
        switch (tcp_server_poll(server))
        {
            case tcp_server_CLIENT_LEFT:
                session_lost();
                return;
            case tcp_server_REPLACED:
                session_lost();
                session_start(server->xClient);
                changed = true;
                break;
            default:
                break;
        }
        if (!client_reads())
        {
            session_lost();
            return;
        }

        /* A picture each CONTROL_PANEL_PICTURE_MS, and soon after a key. */
        const TickType_t age = xTaskGetTickCount() - last_picture;

        if ((age >= pdMS_TO_TICKS(CONTROL_PANEL_PICTURE_MS)) || (changed && (age >= pdMS_TO_TICKS(CONTROL_PANEL_KEY_MS))))
        {
            last_picture = xTaskGetTickCount();
            changed = false;
            check_control();
            check_pending();
            check_store();
            check_interlock();
            check_dialog();
            draw();
            send_picture(&m_s.all);
            m_s.dialog_shown = (m_s.dialog != DIALOG_NONE) && picture_sent();
            m_s.pictures++;
        }
    }
}

static void control_panel_task(void *parameters)
{
    static tcp_server_t server;
    static const tcp_server_config_t config =
    {
        .lRxBufSize = CONTROL_PANEL_RX_BUFFER_SIZE,
        .lRxWinSize = CONTROL_PANEL_RX_WINDOW_MSS,
        .lTxBufSize = CONTROL_PANEL_TX_BUFFER_SIZE,
        .lTxWinSize = CONTROL_PANEL_TX_WINDOW_MSS
    };

    (void)parameters;
    tcp_server_open(&server, CONTROL_PANEL_PORT, &config);
    for (;;)
    {
        session_start(tcp_server_accept(&server));
        serve(&server);
        tcp_server_close(&server);
    }
}

void task_app_control_panel_create(void)
{
    if (xTaskCreate(control_panel_task, CONTROL_PANEL_TASK_NAME, CONTROL_PANEL_TASK_STACK_SIZE, NULL,
                    CONTROL_PANEL_TASK_PRIORITY, &m_task) != pdPASS)
    {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
    dsRegisterControlTask(m_task, PANEL_CONTROL_TYPE, CONTROL_PANEL_TASK_NAME);
}
