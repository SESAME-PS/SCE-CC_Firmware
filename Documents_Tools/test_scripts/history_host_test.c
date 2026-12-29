/*
 * history_host_test.c
 *
 * Host test of event_history.c (the history of the interlocks and warnings) with a simulated flash.
 * No board is necessary. Run it with history_host_test.sh. Spec: fault_history (T4, T7, T9).
 *
 * The simulated flash can cut the power after each step of an erase or a program (4 bytes for each step).
 * After each cut, the test starts the module again as a boot does. The .c file is included, so that a
 * "boot" can clear its static variables.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host_stubs.h"
#include "event_history.c"

#define STEP 4u
static uint8_t m_chip[MX25L_SIZE];
static long    m_steps = -1;            /* steps until the cut; -1 = no cut */
static bool    m_dead, m_broken;
static int     m_fails, m_erases;

regs_t REGS; pars_t PARS; shared_t SHARED; uint32_t m_tick; int m_critical, m_wakes;
TaskHandle_t xCreatedFlashStoreTask = NULL;

static bool step(void)
{
    if (m_steps == 0) { m_dead = true; }
    if (m_steps > 0)  { m_steps--; }
    return !m_dead;
}
mx25l_result_t mx25l_status(void) { return m_broken ? MX25L_ERR_TIMEOUT : MX25L_OK; }
mx25l_result_t mx25l_read(uint32_t a, void *d, uint32_t n)
{
    if (m_dead || m_broken) return MX25L_ERR_TIMEOUT;
    memcpy(d, &m_chip[a], n); return MX25L_OK;
}
mx25l_result_t mx25l_erase_sector(uint32_t a)
{
    m_erases++;
    if (m_critical) { printf("FAIL flash work in a critical section\n"); m_fails++; }
    for (uint32_t i = 0; i < MX25L_SECTOR_SIZE; i += 256u) { if (m_broken || !step()) return MX25L_ERR_TIMEOUT; memset(&m_chip[a + i], 0xFF, 256u); }
    return MX25L_OK;
}
mx25l_result_t mx25l_program(uint32_t a, const void *s, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
    {
        if (((i % STEP) == 0u) && (m_broken || !step())) return MX25L_ERR_TIMEOUT;
        m_chip[a + i] &= ((const uint8_t *)s)[i];       /* a program only clears bits */
    }
    return MX25L_OK;
}
fw_store_result_t flash_store_history_read(uint32_t seq, event_t *e) { return event_history_flash_read(seq, e) ? fw_store_OK : fw_store_EMPTY; }
int rtc_time_format_iso(char *o, size_t m, uint32_t s) { return snprintf(o, m, "2026-12-29T%02u:%02u:%02uZ", s / 3600u % 24u, s / 60u % 60u, s % 60u); }
const char *interlock_name(uint32_t b) { return (b == 4u) ? "V_PS over-voltage" : "ANA board temperature...."; }
const char *warning_name(uint32_t b) { return (b == 1u) ? NULL : "Setpoint limited"; }
const char *machine_state_name(uint32_t s) { return s ? "INTERLOCK" : "OFF"; }
const char *ps_state_name(uint32_t s) { return s ? "NOT READY" : "FAULT"; }

static void check(bool ok, const char *f, ...)
{
    va_list v; va_start(v, f);
    printf(ok ? "PASS " : "FAIL "); vprintf(f, v); printf("\n"); va_end(v);
    m_fails += ok ? 0 : 1;
}
/* A start of the board: RAM is 0. */
static void boot(void)
{
    memset(m_ring, 0, sizeof(m_ring)); memset(&REGS, 0, sizeof(REGS));
    m_count = m_saved = m_current = 0u; m_base = 1u; m_flash = FLASH_WAIT; m_sector = NO_SECTOR;
    m_dead = false; m_steps = -1; PARS.byName.INTERLOCKS_MASK = 0xFFFFFFFFu;
    event_history_boot();
    event_history_flash_start();
}
/* Number of events that can be read, and the largest gap between them. */
static uint32_t readable(uint32_t *gap)
{
    uint32_t oldest, newest, n = 0u, missing = 0u; event_t e;
    *gap = 0u;
    event_history_range(&oldest, &newest);
    for (uint32_t s = newest; s >= oldest; s--)
    {
        if (event_history_read(s, &e) && (e.seq == s)) { n++; missing = 0u; } else if (++missing > *gap) { *gap = missing; }
    }
    return n;
}

int main(void)
{
    uint32_t gap, oldest, newest; event_t e; char text[2048];

    /* Old data in the area, as on the board: another program used it. */
    srand(1); for (uint32_t i = 0; i < sizeof(m_chip); i++) { m_chip[i] = (uint8_t)rand(); }
    static uint8_t before[MX25L_SIZE]; memcpy(before, m_chip, sizeof(before));

    boot();
    check(m_flash == FLASH_OK && m_base == 1u && readable(&gap) == 1u, "start with old data in the area: event 1 is the start");

    /* One event for each new bit, and the order of the interlocks */
    SHARED.rtc_unix_s = 50000u;
    setAlarm(event_INTERLOCK, 4u); setAlarm(event_INTERLOCK, 4u); setAlarm(event_INTERLOCK, 8u); setAlarm(event_INTERLOCK, 16u); setAlarm(event_WARNING, 3u);
    check(m_count == 6u && REGS.byName.INTERLOCKS == 28u && REGS.byName.WARNINGS == 3u && REGS.byName.FIRST_INTERLOCK == 4u &&
          REGS.byName.SECOND_INTERLOCK == 8u && REGS.byName.SECOND_INTERLOCK_TIME == 50000u, "one event for each new bit, first and second interlock");
    PARS.byName.INTERLOCKS_MASK = ~32u; setAlarm(event_INTERLOCK, 32u);
    check(m_count == 6u && !(REGS.byName.INTERLOCKS & 32u), "a disabled interlock gives no bit and no event");
    clearAlarms(false);
    check(REGS.byName.INTERLOCKS == 28u && REGS.byName.WARNINGS == 0u && m_count == 7u, "a Reset with no INTERLOCK state clears only the warnings");
    clearAlarms(true); setAlarm(event_INTERLOCK, 4u);
    check(REGS.byName.INTERLOCKS == 4u && REGS.byName.FIRST_INTERLOCK == 4u && m_count == 9u, "after the Reset, the same bit gives a new event");
    event_history_flash_save();
    uint32_t n = readable(&gap);
    event_history_write(text, sizeof(text), 0u); printf("%s", text);
    boot();
    check(readable(&gap) == n + 1u && gap == 0u, "after a restart all %u events and the new start are there", n);

    /* The ring past its end */
    for (int i = 0; i < 6000; i++) { clearAlarms(true); if ((i % 100) == 0) { event_history_flash_save(); } }
    event_history_flash_save();
    event_history_range(&oldest, &newest); n = readable(&gap);
    check(gap == 0u && n == newest - oldest + 1u && n > FLASH_EVENTS - EVENTS_PER_SECTOR && n <= FLASH_EVENTS, "after 6000 events more: %u to %u, all %u readable", oldest, newest, n);
    boot(); check(readable(&gap) >= n - EVENTS_PER_SECTOR && gap == 0u && m_base == newest + 1u, "the numbers continue after a restart (%u)", m_base);
    event_history_write(text, sizeof(text), 0u);
    check(strstr(text, "Older: STATE:HISTORY ") != NULL && strlen(text) < 2000u, "a full reply has %zu characters and the number of the older events", strlen(text));

    /* More events than the RAM ring holds while the flash is busy */
    const uint32_t first = m_base + m_count;
    for (int i = 0; i < 300; i++) { clearAlarms(true); }
    event_history_flash_save();
    (void)readable(&gap);
    check(gap == 300u - HISTORY_RAM_EVENTS && !event_history_read(first, &e), "300 events with a busy flash: the newest %u stay, %u are lost", HISTORY_RAM_EVENTS, gap);
    boot(); check(m_flash == FLASH_OK, "the next start is good");

    /* A power cut at each step of the next 300 events, with a sector change */
    static uint8_t keep[HISTORY_QSPI_SECTORS * MX25L_SECTOR_SIZE]; uint32_t cuts = 0u, bad = 0u, most = 0u;
    event_history_range(&oldest, &newest); (void)readable(&gap); const uint32_t gap0 = gap, start = newest;
    memcpy(keep, &m_chip[HISTORY_QSPI_BASE], sizeof(keep));
    for (long cut = 0; ; cut += (cut < 200 || (cut % 1200) > 1000) ? 1 : 3)
    {
        memcpy(&m_chip[HISTORY_QSPI_BASE], keep, sizeof(keep)); boot(); m_steps = cut;
        uint32_t good = start;
        for (int i = 0; i < 300 && !m_dead; i++) { clearAlarms(true); event_history_flash_save(); if (!m_dead) { good = m_base + m_count - 1u; } }
        const bool cut_done = m_dead;
        const uint32_t next = m_base + m_saved;
        boot(); cuts++;
        /* Each event before the cut must be there with its number. */
        for (uint32_t s = start + 1u; s <= good; s++) { if (!event_history_read(s, &e) || e.seq != s) { bad++; } }
        (void)good; if (m_base < next) { bad++; }
        const uint32_t jump = m_base - good; most = jump > most ? jump : most;
        clearAlarms(true); event_history_flash_save(); boot();
        if (m_flash != FLASH_OK) { bad++; }
        if (!cut_done) { break; }
    }
    check(bad == 0u && cuts > 1000u, "%u power cuts: no event before the cut is lost, largest jump of the number %u (old gap %u)", cuts, most, gap0);

    /* A flash fault */
    memcpy(&m_chip[HISTORY_QSPI_BASE], keep, sizeof(keep)); boot(); m_broken = true;
    setAlarm(event_WARNING, 4u); clearAlarms(true); event_history_flash_save();
    event_history_range(&oldest, &newest); event_history_write(text, sizeof(text), 0u);
    check(REGS.byName.WARNINGS == 0u && newest - oldest == 2u && strstr(text, "FLASH FAULT"), "flash fault: the Reset works, 3 events from RAM, the text shows the fault");
    m_broken = false;

    /* The outside of the area did not change */
    const uint32_t end = HISTORY_QSPI_BASE + HISTORY_QSPI_SECTORS * MX25L_SECTOR_SIZE;
    check(!memcmp(m_chip, before, HISTORY_QSPI_BASE) && !memcmp(&m_chip[end], &before[end], sizeof(m_chip) - end), "no write outside the area");
    for (int i = 0; i < 20; i++) { setAlarm(event_INTERLOCK, 1u << i); }
    SHARED.rtc_unix_s = 0u; m_tick = 4294967295u; clearAlarms(true); event_history_write(text, sizeof(text), 0u);
    size_t longest = 0; for (char *p = strtok(text, "\r\n"); p; p = strtok(NULL, "\r\n")) { if (p != text && strlen(p) > longest) longest = strlen(p); }
    check(longest <= EVENT_LINE_WIDTH && m_critical == 0, "the longest line has %zu characters (maximum %u)", longest, EVENT_LINE_WIDTH);
    printf("%d checks failed\n", m_fails);
    return m_fails ? 1 : 0;
}
