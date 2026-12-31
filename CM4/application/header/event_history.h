/*
 * event_history.h
 *
 * The interlocks, the warnings, and the history of them (spec fault_history).
 *
 * setAlarm() is the only function that sets a bit of INTERLOCKS or WARNINGS,
 * and clearAlarms() is the only one that clears them. Both also write the
 * event into a list in RAM. The Flash store task copies the list into a ring in
 * the QSPI flash in the background, so the history stays after a power loss.
 */

#ifndef EVENT_HISTORY_H_
#define EVENT_HISTORY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The numbers are in the flash records: do not change them. */
typedef enum
{
    event_INTERLOCK = 1,
    event_WARNING   = 2,
    event_RESET     = 3,        /* the operator Reset */
    event_START     = 4         /* a start of the board */
} event_type_t;

/* One event, and its record in the flash. */
typedef struct
{
    uint32_t magic;
    uint32_t seq;               /* 1, 2, 3 ... over the full life of the ring */
    uint32_t unix_s;            /* UTC, 0 = the clock was not set */
    uint32_t uptime_ms;         /* time since the start of the board */
    uint8_t  type;              /* event_type_t */
    uint8_t  machine_state;     /* when the event came */
    uint8_t  ps_state;
    uint8_t  reserved;
    uint16_t detail;            /* the bit number, or the firmware version of a start */
    uint16_t reserved2;
    uint32_t reserved3;
    uint32_t crc;               /* CRC-32 of the bytes before it */
} event_t;

/* Set interlocks or warnings (event_INTERLOCK or event_WARNING). Each bit that
 * was not set gives one event. INTERLOCKS_MASK can disable an interlock: then it
 * gives no bit and no event. It never waits. Task context, or boot. */
void setAlarm(event_type_t type, uint32_t bits);

/* The operator Reset: clear the warnings, and with `interlocks` also the
 * interlocks. Only the Supervisor calls it. */
void clearAlarms(bool interlocks);

/* How many times new interlock bits came since the boot. */
uint32_t event_interlock_count(void);

/* Boot, before the first setAlarm(): the event "start of the board". */
void event_history_boot(void);

/* The oldest and the newest event number. Gaps are possible. */
void event_history_range(uint32_t *oldest, uint32_t *newest);

/* Read one event from RAM or from the flash. False: there is no such event.
 * It can wait for the Flash store task. Never call it from that task. */
bool event_history_read(uint32_t seq, event_t *event);

/* One line of text for an event, at most EVENT_LINE_WIDTH characters, with no
 * line end. The first EVENT_LINE_SHORT characters are the line with no PS state. */
#define EVENT_LINE_SHORT    74u
#define EVENT_LINE_WIDTH    85u
void event_history_line(char *out, size_t max, const event_t *event);

/* "flash OK", or why the events are only in RAM. */
const char *event_history_flash_text(void);

/* STATE:HISTORY: the events from number `from` back (0 = from the newest), one
 * reply with no state between two calls. */
void event_history_write(char *out, size_t max, uint32_t from);

/* Only for the Flash store task: find the newest event in the flash, then copy
 * the new events into it, and read one event from it. */
void event_history_flash_start(void);
void event_history_flash_save(void);
bool event_history_flash_read(uint32_t seq, event_t *event);

#endif /* EVENT_HISTORY_H_ */
