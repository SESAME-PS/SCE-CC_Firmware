/*
 * event_history.c
 *
 * The interlocks, the warnings, and the history of them. See event_history.h.
 * Spec: fault_history
 *
 * RAM:   a ring of the newest events since the start.
 * Flash: a ring of 4 KB sectors. The place of an event comes from its number, so
 *        no index is necessary. The first event of a sector erases the sector.
 *        A start continues after the newest good record. If the place after it is
 *        not empty (a power loss during a write), it continues in the next sector:
 *        then the event numbers have a gap.
 */

#include "event_history.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "application_config.h"
#include "apptypes.h"
#include "crash_record.h"
#include "dsParameters.h"
#include "dsRegisters.h"
#include "flash_store.h"
#include "fw_image.h"
#include "fw_version.h"
#include "interlock_text.h"
#include "machine.h"
#include "task_message.h"
#include "mx25l.h"
#include "printf.h"
#include "ps.h"
#include "rtc_time.h"
#include "shared_data.h"

#define EVENT_MAGIC             0x31545645u     /* "EVT1" */
#define EVENTS_PER_SECTOR       (MX25L_SECTOR_SIZE / (uint32_t)sizeof(event_t))
#define FLASH_EVENTS            (HISTORY_QSPI_SECTORS * EVENTS_PER_SECTOR)
#define NO_SECTOR               0xFFFFFFFFu
// Lines in one reply of STATE:HISTORY. The buffers of both consoles have 2048 bytes.
#define REPLY_LINES             20u

_Static_assert((sizeof(event_t) == 32u) && ((MX25L_PAGE_SIZE % sizeof(event_t)) == 0u),
               "a record must not cross a program page");
_Static_assert((HISTORY_QSPI_BASE % MX25L_SECTOR_SIZE) == 0u, "the history must start at a sector");
_Static_assert((HISTORY_QSPI_BASE >= CRASH_LOG_QSPI_BASE + (CRASH_LOG_SECTORS * CRASH_LOG_SECTOR_SIZE)) &&
               (HISTORY_QSPI_BASE + (HISTORY_QSPI_SECTORS * MX25L_SECTOR_SIZE) <= FLASH_STORE_QSPI_BASE),
               "the history overlaps the crash log or the parameter store");

typedef enum { FLASH_WAIT = 0, FLASH_OK, FLASH_FAULT } flash_state_t;

static event_t  m_ring[HISTORY_RAM_EVENTS];
static uint32_t m_count;                    /* events since the start of the board */
static uint32_t m_saved;                    /* the first of them that is not in the flash */
static uint32_t m_current;                  /* the first of them after the last Reset */
static uint32_t m_base = 1u;                /* number of the first event since the start */
static volatile flash_state_t m_flash;

/* ------------------------------------------------------------------------ *
 * The bits and the list in RAM
 * ------------------------------------------------------------------------ */

/* The caller is in a critical section. */
static void add_event(event_type_t type, uint32_t detail)
{
    event_t *e = &m_ring[m_count % HISTORY_RAM_EVENTS];

    memset(e, 0, sizeof(*e));
    e->type          = (uint8_t)type;
    e->detail        = (uint16_t)detail;
    // SHARED.rtc_unix_s needs no lock and is at most about 10 ms old.
    e->unix_s        = SHARED.rtc_unix_s;
    e->uptime_ms     = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    e->machine_state = (uint8_t)REGS.byName.MACHINE_STATE;
    e->ps_state      = (uint8_t)REGS.byName.PS_STATE;
    m_count++;
}

static void wake_flash_task(void)
{
    // At boot the task does not exist yet. It saves these events when it starts.
    (void)task_send_once(task_id_FLASH_STORE, flash_store_message_SAVE_HISTORY);
}

/* The first and the second interlock since the Reset, with their times. */
static void store_order(uint32_t interlock)
{
    if (REGS.byName.FIRST_INTERLOCK == NO_INTERLOCKS)
    {
        REGS.byName.FIRST_INTERLOCK       = interlock;
        REGS.byName.FIRST_INTERLOCK_TIME  = SHARED.rtc_unix_s;
    }
    else if (REGS.byName.SECOND_INTERLOCK == NO_INTERLOCKS)
    {
        REGS.byName.SECOND_INTERLOCK      = interlock;
        REGS.byName.SECOND_INTERLOCK_TIME = SHARED.rtc_unix_s;
    }
}

/* How many times new interlock bits came since the boot */
static volatile uint32_t m_interlock_count = 0u;

uint32_t event_interlock_count(void)
{
    return m_interlock_count;
}

void setAlarm(event_type_t type, uint32_t bits)
{
    // Many tasks set alarms. The bit and its event come together, so a Reset at
    // the same time cannot lose one of them.
    taskENTER_CRITICAL();
    if (type == event_INTERLOCK)
    {
        bits &= PARS.byName.INTERLOCKS_MASK & ~REGS.byName.INTERLOCKS;
        REGS.byName.INTERLOCKS |= bits;
    }
    else
    {
        bits &= ~REGS.byName.WARNINGS;
        REGS.byName.WARNINGS |= bits;
    }
    // Only the bits that are new
    for (uint32_t i = 0u; (i < 32u) && ((bits >> i) != 0u); i++)
    {
        if (((bits >> i) & 1u) != 0u)
        {
            add_event(type, i);
        }
    }
    if ((type == event_INTERLOCK) && (bits != 0u))
    {
        m_interlock_count++;
        store_order(bits);
    }
    taskEXIT_CRITICAL();

    if (bits != 0u)
    {
        wake_flash_task();
    }
}

void clearAlarms(bool interlocks)
{
    taskENTER_CRITICAL();
    if (interlocks)
    {
        REGS.byName.INTERLOCKS            = NO_INTERLOCKS;
        REGS.byName.FIRST_INTERLOCK       = NO_INTERLOCKS;
        REGS.byName.SECOND_INTERLOCK      = NO_INTERLOCKS;
        REGS.byName.FIRST_INTERLOCK_TIME  = 0u;
        REGS.byName.SECOND_INTERLOCK_TIME = 0u;
    }
    REGS.byName.WARNINGS = NO_WARNINGS;
    add_event(event_RESET, 0u);
    m_current = m_count;
    taskEXIT_CRITICAL();

    wake_flash_task();
}

void event_history_boot(void)
{
    taskENTER_CRITICAL();
    add_event(event_START, FW_VERSION_CODE);
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------------------ *
 * The ring in the flash. Only the Flash store task calls these functions.
 * ------------------------------------------------------------------------ */

static event_t  m_check;                    /* read-back */
static uint32_t m_sector = NO_SECTOR;       /* sector of the newest record, counted from event 1 */

static uint32_t sector_of(uint32_t seq)
{
    return (seq - 1u) / EVENTS_PER_SECTOR;
}

static uint32_t address_of(uint32_t seq)
{
    return HISTORY_QSPI_BASE + (((seq - 1u) % FLASH_EVENTS) * (uint32_t)sizeof(event_t));
}

static uint32_t event_crc(const event_t *event)
{
    const uint8_t *p = (const uint8_t *)event;
    uint32_t crc = 0xFFFFFFFFu;

    // CRC-32 (IEEE 802.3), bit by bit: no table
    for (size_t i = 0u; i < offsetof(event_t, crc); i++)
    {
        crc ^= p[i];
        for (uint32_t b = 0u; b < 8u; b++)
        {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static bool is_good(const event_t *event)
{
    return (event->magic == EVENT_MAGIC) && (event->crc == event_crc(event));
}

static bool is_blank(const event_t *event)
{
    const uint8_t *p = (const uint8_t *)event;

    for (size_t i = 0u; i < sizeof(*event); i++)
    {
        if (p[i] != 0xFFu)
        {
            return false;
        }
    }
    return true;
}

bool event_history_flash_read(uint32_t seq, event_t *event)
{
    return (seq != 0u) && (mx25l_read(address_of(seq), event, sizeof(*event)) == MX25L_OK) &&
           is_good(event) && (event->seq == seq);
}

/* Write one record. The first one in a sector erases the sector. */
static bool write_event(event_t *event, uint32_t seq)
{
    if (sector_of(seq) != m_sector)
    {
        const uint32_t address = address_of(seq);

        if (mx25l_erase_sector(address - (address % MX25L_SECTOR_SIZE)) != MX25L_OK)
        {
            return false;
        }
        m_sector = sector_of(seq);
    }
    event->magic = EVENT_MAGIC;
    event->seq   = seq;
    event->crc   = event_crc(event);
    return (mx25l_program(address_of(seq), event, sizeof(*event)) == MX25L_OK) &&
           (mx25l_read(address_of(seq), &m_check, sizeof(m_check)) == MX25L_OK) &&
           (memcmp(event, &m_check, sizeof(m_check)) == 0);
}

void event_history_flash_start(void)
{
    uint32_t newest = 0u;

    if (mx25l_status() != MX25L_OK)
    {
        m_flash = FLASH_FAULT;
        return;
    }
    // The newest good record has the largest number.
    for (uint32_t i = 1u; i <= FLASH_EVENTS; i++)
    {
        if (mx25l_read(address_of(i), &m_check, sizeof(m_check)) != MX25L_OK)
        {
            m_flash = FLASH_FAULT;
            return;
        }
        if ((m_check.seq > newest) && is_good(&m_check) && (address_of(m_check.seq) == address_of(i)))
        {
            newest = m_check.seq;
        }
    }

    uint32_t next = newest + 1u;
    if (newest != 0u)
    {
        m_sector = sector_of(newest);
        if (sector_of(next) == m_sector)
        {
            if (mx25l_read(address_of(next), &m_check, sizeof(m_check)) != MX25L_OK)
            {
                m_flash = FLASH_FAULT;
                return;
            }
            // A write that a power loss cut: continue in the next sector.
            if (!is_blank(&m_check))
            {
                next = ((m_sector + 1u) * EVENTS_PER_SECTOR) + 1u;
            }
        }
    }
    m_base  = next;
    m_flash = FLASH_OK;
    event_history_flash_save();
}

void event_history_flash_save(void)
{
    static event_t event;

    while (m_flash == FLASH_OK)
    {
        taskENTER_CRITICAL();
        // The RAM ring can pass this task only after a very long flash work.
        if ((m_count - m_saved) > HISTORY_RAM_EVENTS)
        {
            m_saved = m_count - HISTORY_RAM_EVENTS;
        }
        const bool     work = (m_saved != m_count);
        const uint32_t seq  = m_base + m_saved;
        event = m_ring[m_saved % HISTORY_RAM_EVENTS];
        taskEXIT_CRITICAL();

        if (!work)
        {
            return;
        }
        if (!write_event(&event, seq))
        {
            // The events stay in RAM until the next start.
            m_flash = FLASH_FAULT;
            return;
        }
        m_saved++;
    }
}

/* ------------------------------------------------------------------------ *
 * Read and show
 * ------------------------------------------------------------------------ */

void event_history_range(uint32_t *oldest, uint32_t *newest)
{
    taskENTER_CRITICAL();
    const uint32_t base = m_base, count = m_count;
    taskEXIT_CRITICAL();

    *newest = base + count - 1u;
    if (m_flash == FLASH_OK)
    {
        // The ring holds the sector of the newest event and the sectors before it.
        const uint32_t sector = sector_of(*newest);
        *oldest = (sector < HISTORY_QSPI_SECTORS) ? 1u : (((sector + 1u - HISTORY_QSPI_SECTORS) * EVENTS_PER_SECTOR) + 1u);
    }
    else
    {
        *oldest = base + ((count > HISTORY_RAM_EVENTS) ? (count - HISTORY_RAM_EVENTS) : 0u);
    }
}

bool event_history_read(uint32_t seq, event_t *event)
{
    taskENTER_CRITICAL();
    const uint32_t i = seq - m_base;        /* large for an event before this start */
    const bool in_ram = (i < m_count) && ((m_count - i) <= HISTORY_RAM_EVENTS);
    if (in_ram)
    {
        *event = m_ring[i % HISTORY_RAM_EVENTS];
        event->seq = seq;
    }
    taskEXIT_CRITICAL();

    return in_ram || ((m_flash == FLASH_OK) && (flash_store_history_read(seq, event) == fw_store_OK));
}

const char *event_history_flash_text(void)
{
    return (m_flash == FLASH_OK) ? "flash OK" : (m_flash == FLASH_WAIT) ? "flash not ready" : "FLASH FAULT, only RAM";
}

void event_history_line(char *out, size_t max, const event_t *event)
{
    const uint32_t bit = 1uL << (event->detail & 31u);
    const char *type = "?", *name = NULL;
    char when[24], text[16];

    // R4: with no valid clock, the time since the start of the board
    if (event->unix_s != 0u)
    {
        (void)rtc_time_format_iso(when, sizeof(when), event->unix_s);
    }
    else
    {
        (void)snprintf(when, sizeof(when), "up %lu.%03lu s", (unsigned long)(event->uptime_ms / 1000u),
                       (unsigned long)(event->uptime_ms % 1000u));
    }

    switch ((event_type_t)event->type)
    {
        case event_INTERLOCK: type = "INTERLOCK"; name = interlock_name(bit); break;
        case event_WARNING:   type = "WARNING";   name = warning_name(bit);   break;
        case event_RESET:     type = "RESET";     name = "operator";          break;
        case event_START:
            type = "START";
            (void)snprintf(text, sizeof(text), "version %u.%02u", (unsigned)(event->detail >> 8), (unsigned)(event->detail & 0xFFu));
            name = text;
            break;
        default: break;
    }
    if (name == NULL)
    {
        (void)snprintf(text, sizeof(text), "bit %u", (unsigned)event->detail);
        name = text;
    }
    // * = after the last Reset (or start)
    const bool current = (event->seq >= m_base) && ((event->seq - m_base) >= m_current);
    (void)snprintf(out, max, "%5lu%c %-20s  %-9s  %-23s  %-9s  %s", (unsigned long)event->seq, current ? '*' : ' ',
                   when, type, name, machine_state_name(event->machine_state), ps_state_name(event->ps_state));
}

void event_history_write(char *out, size_t max, uint32_t from)
{
    uint32_t oldest, newest, seq;
    event_t event;
    size_t used;

    event_history_range(&oldest, &newest);
    seq  = ((from == 0u) || (from > newest)) ? newest : from;
    used = (size_t)snprintf(out, max, "Events %lu to %lu, %s, newest first. * = after the last Reset or start\r\n",
                            (unsigned long)oldest, (unsigned long)newest, event_history_flash_text());

    // Stop before a line that does not fit: a line, its end, and the last line.
    for (uint32_t lines = 0u; (seq >= oldest) && (lines < REPLY_LINES) && ((max - used) > (EVENT_LINE_WIDTH + 40u)); seq--)
    {
        if (event_history_read(seq, &event))
        {
            event_history_line(&out[used], max - used, &event);
            used += strlen(&out[used]);
            used += (size_t)snprintf(&out[used], max - used, "\r\n");
            lines++;
        }
    }
    if (seq >= oldest)
    {
        (void)snprintf(&out[used], max - used, "Older: STATE:HISTORY %lu\r\n", (unsigned long)seq);
    }
}
