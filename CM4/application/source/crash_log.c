/*
 * crash_log.c
 *
 * CM4 side of the crash records: the boot report, the QSPI crash log, the
 * console command FW:CRASH and the malloc failure counter.
 * Spec: Documents_Tools/specs/Done/failure_hooks/failure_hooks.md (F2, F3).
 */

#include "crash_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "FreeRTOS_CLI.h"

#include "application_config.h"
#include "apptypes.h"
#include "dsRegisters.h"
#include "registers.h"
#include "mx25l.h"
#include "fw_image.h"
#include "flash_store.h"
#include "event_history.h"
#include "TCPDebugLog.h"
#include "rtc_time.h"

#define LOG_RECORD_BYTES        ((uint32_t)sizeof(crash_record_t))
#define LOG_PER_SECTOR          (CRASH_LOG_SECTOR_SIZE / LOG_RECORD_BYTES)

_Static_assert(CRASH_LOG_SECTOR_SIZE == MX25L_SECTOR_SIZE, "the crash log sector is the erase unit");
_Static_assert((LOG_RECORD_BYTES <= MX25L_PAGE_SIZE) && ((MX25L_PAGE_SIZE % LOG_RECORD_BYTES) == 0u),
               "a log record must not cross a program page");
_Static_assert((CRASH_LOG_QSPI_BASE >= FW_QSPI_RECORD_B + MX25L_SECTOR_SIZE) &&
               (CRASH_LOG_QSPI_BASE + (CRASH_LOG_SECTORS * CRASH_LOG_SECTOR_SIZE) <= FLASH_STORE_QSPI_BASE),
               "the crash log overlaps the firmware update area or the parameter store");

/* ------------------------------------------------------------------------ *
 * Malloc failures (FH4): count and continue.
 * ------------------------------------------------------------------------ */

volatile uint32_t g_malloc_failed_size;
static volatile uint32_t m_malloc_count;
static uint32_t          m_malloc_size;
static char              m_malloc_task[configMAX_TASK_NAME_LEN];

void crash_log_malloc_failed(void)
{
    const char *name = (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED) ? "boot" : pcTaskGetName(NULL);

    // Task context or boot: a critical section protects the counter.
    taskENTER_CRITICAL();
    m_malloc_count++;
    m_malloc_size = g_malloc_failed_size;
    strncpy(m_malloc_task, name, sizeof(m_malloc_task) - 1u);
    m_malloc_task[sizeof(m_malloc_task) - 1u] = '\0';
    taskEXIT_CRITICAL();
    setAlarm(event_WARNING, MALLOC_FAILED_WARNING_BIT);
}

uint32_t crash_log_malloc_count(void)
{
    return m_malloc_count;
}

uint32_t crash_log_malloc_size(void)
{
    return m_malloc_size;
}

const char *crash_log_malloc_task(void)
{
    return m_malloc_task;
}

/* ------------------------------------------------------------------------ *
 * Boot report (before the scheduler).
 * ------------------------------------------------------------------------ */

/* The queue copies DEBUG_MAX_MESSAGE_SIZE bytes: the buffer has that size. */
static char m_boot_line[2][DEBUG_MAX_MESSAGE_SIZE];   /* one line for each core slot */
static char m_send_line[DEBUG_MAX_MESSAGE_SIZE];      /* time prefix + one boot line */

/* True if the slot holds a record that is not yet in the QSPI log. */
static bool slot_is_new(const crash_record_t *rec)
{
    return (rec->magic == CRASH_MAGIC_NEW) && (rec->crc == crash_record_crc(rec));
}

uint32_t crash_log_boot_warnings(void)
{
    uint32_t bits = 0u;

    for (uint32_t k = 0u; k < 2u; k++)
    {
        if (slot_is_new(&g_crash_sram.slot[k]))
        {
            bits |= CRASH_RECORD_WARNING_BIT;
        }
    }
    // A malloc failure at boot came before the registers were set.
    if (m_malloc_count != 0u)
    {
        bits |= MALLOC_FAILED_WARNING_BIT;
    }
    return bits;
}

uint32_t crash_log_boot_cause(void)
{
    // CM7 first: a CM7 crash resets CM4 too, so CM4 has no crash of its own then.
    for (int32_t k = 1; k >= 0; k--)
    {
        if (slot_is_new(&g_crash_sram.slot[k]))
        {
            return g_crash_sram.slot[k].cause;
        }
    }
    return 0u;
}

/* The crash time of a record (spec rtc_timestamps, TS5): ISO UTC, or "time
 * not known" (version 0 from an earlier firmware, or the RTC was not set). */
static void record_time(char *out, size_t max, const crash_record_t *r)
{
    (void)rtc_time_format_iso(out, max, (r->version >= 1u) ? r->unix_s : 0u);
}

/* One line for a record; returns the number of characters written. */
static int format_line(char *out, size_t max, const char *prefix, const crash_record_t *r)
{
    char when[24];
    record_time(when, sizeof(when), r);
    return snprintf(out, max, "%sCM%lu %s at %s up=%lu.%03lus pc=0x%08lX lr=0x%08lX cfsr=0x%08lX hfsr=0x%08lX "
                    "bfar=0x%08lX task=%s %s:%lu n=%lu\r\n",
                    prefix, (unsigned long)r->core, crash_cause_name(r->cause), when,
                    (unsigned long)(r->uptime_ms / 1000u), (unsigned long)(r->uptime_ms % 1000u),
                    (unsigned long)r->pc, (unsigned long)r->lr, (unsigned long)r->cfsr, (unsigned long)r->hfsr,
                    (unsigned long)r->bfar, r->task, r->file, (unsigned long)r->line, (unsigned long)r->count);
}

void crash_log_boot_report(void)
{
    for (uint32_t k = 0u; k < 2u; k++)
    {
        m_boot_line[k][0] = '\0';
        if (slot_is_new(&g_crash_sram.slot[k]))
        {
            (void)format_line(m_boot_line[k], sizeof(m_boot_line[k]), "CRASH at the last run: ",
                              &g_crash_sram.slot[k]);
        }
    }
}

void crash_log_send_boot_line(void)
{
    // One debug log message for each core, with the time prefix of print_debug()
    for (uint32_t k = 0u; k < 2u; k++)
    {
        if ((m_boot_line[k][0] != '\0') && (TCPDebugQueueHandle != NULL))
        {
            int n = rtc_time_stamp(m_send_line, sizeof(m_send_line));
            n = ((n > 0) && ((size_t)n < sizeof(m_send_line))) ? n : 0;
            (void)snprintf(&m_send_line[n], sizeof(m_send_line) - (size_t)n, "%s", m_boot_line[k]);
            (void)xQueueSendToBack(TCPDebugQueueHandle, m_send_line, 0);
            m_boot_line[k][0] = '\0';
        }
    }
}

/* ------------------------------------------------------------------------ *
 * QSPI log. Flash store task only.
 * ------------------------------------------------------------------------ */

static crash_record_t m_io;         /* read and write buffer */
static crash_record_t m_check;      /* read-back */

typedef struct
{
    bool     any;           /* at least one valid record */
    uint32_t newest_seq;
    uint32_t newest_index;
    uint32_t newest_cause;
} log_scan_t;

static uint32_t index_addr(uint32_t index)
{
    return CRASH_LOG_QSPI_BASE + (index * LOG_RECORD_BYTES);
}

bool crash_log_read_index(uint32_t index, crash_record_t *rec)
{
    if ((index >= CRASH_LOG_RECORDS) || (mx25l_read(index_addr(index), rec, LOG_RECORD_BYTES) != MX25L_OK))
    {
        return false;
    }
    return (rec->magic == CRASH_MAGIC_LOG) && (rec->crc == crash_record_crc(rec));
}

static bool log_scan(log_scan_t *scan)
{
    memset(scan, 0, sizeof(*scan));
    for (uint32_t i = 0u; i < CRASH_LOG_RECORDS; i++)
    {
        if (mx25l_read(index_addr(i), &m_io, LOG_RECORD_BYTES) != MX25L_OK)
        {
            return false;
        }
        // The newest valid record has the largest sequence number.
        if ((m_io.magic == CRASH_MAGIC_LOG) && (m_io.crc == crash_record_crc(&m_io)) &&
            (!scan->any || (m_io.seq > scan->newest_seq)))
        {
            scan->any          = true;
            scan->newest_seq   = m_io.seq;
            scan->newest_index = i;
            scan->newest_cause = m_io.cause;
        }
    }
    return true;
}

static bool is_blank(const crash_record_t *rec)
{
    const uint8_t *p = (const uint8_t *)rec;

    for (uint32_t i = 0u; i < LOG_RECORD_BYTES; i++)
    {
        if (p[i] != 0xFFu)
        {
            return false;
        }
    }
    return true;
}

/* Add one record after the newest one. A sector start erases that sector
 * first (it holds the oldest records, or nothing). Elsewhere the place must be
 * blank; if it is not (a write cut by a power loss), the record goes to the
 * start of the next sector. */
static bool log_append(const crash_record_t *slot, log_scan_t *scan)
{
    uint32_t i = scan->any ? ((scan->newest_index + 1u) % CRASH_LOG_RECORDS) : 0u;

    if ((i % LOG_PER_SECTOR) != 0u)
    {
        if (mx25l_read(index_addr(i), &m_io, LOG_RECORD_BYTES) != MX25L_OK)
        {
            return false;
        }
        if (!is_blank(&m_io))
        {
            i = (((i / LOG_PER_SECTOR) + 1u) % CRASH_LOG_SECTORS) * LOG_PER_SECTOR;
        }
    }
    if (((i % LOG_PER_SECTOR) == 0u) &&
        (mx25l_erase_sector(CRASH_LOG_QSPI_BASE + ((i / LOG_PER_SECTOR) * CRASH_LOG_SECTOR_SIZE)) != MX25L_OK))
    {
        return false;
    }

    memcpy(&m_io, slot, sizeof(m_io));
    m_io.magic = CRASH_MAGIC_LOG;
    m_io.seq   = scan->newest_seq + 1u;
    m_io.crc   = crash_record_crc(&m_io);
    if ((mx25l_program(index_addr(i), &m_io, LOG_RECORD_BYTES) != MX25L_OK) ||
        (mx25l_read(index_addr(i), &m_check, LOG_RECORD_BYTES) != MX25L_OK) ||
        (memcmp(&m_io, &m_check, LOG_RECORD_BYTES) != 0))
    {
        return false;
    }

    scan->any          = true;
    scan->newest_seq   = m_io.seq;
    scan->newest_index = i;
    scan->newest_cause = m_io.cause;
    return true;
}

void crash_log_boot_copy(void)
{
    log_scan_t scan;

    // QSPI not available: the records stay in SRAM4 (not copied).
    if ((mx25l_status() != MX25L_OK) || !log_scan(&scan))
    {
        return;
    }
    for (uint32_t k = 0u; k < 2u; k++)
    {
        crash_record_t *rec = &g_crash_sram.slot[k];

        // Copy, then mark the slot: the next crash writes a new record.
        if (slot_is_new(rec) && log_append(rec, &scan))
        {
            rec->magic = CRASH_MAGIC_COPIED;
            rec->crc   = crash_record_crc(rec);
        }
    }
    REGS.byName.CRASH_COUNT = scan.newest_seq;
    REGS.byName.CRASH_CAUSE = scan.any ? scan.newest_cause : 0u;
}

bool crash_log_erase(void)
{
    for (uint32_t s = 0u; s < CRASH_LOG_SECTORS; s++)
    {
        if (mx25l_erase_sector(CRASH_LOG_QSPI_BASE + (s * CRASH_LOG_SECTOR_SIZE)) != MX25L_OK)
        {
            return false;
        }
    }
    return true;
}

/* ------------------------------------------------------------------------ *
 * FW:CRASH            the records, oldest first (SRAM4 records not yet copied first)
 * FW:CRASH <seq>      all fields of one record
 * FW:CRASH CLR        erase the log and the SRAM4 slots (WARNINGS do not change)
 * The command runs in a CLI task; the QSPI reads go through the store task.
 * ------------------------------------------------------------------------ */

static struct
{
    bool     active;            /* a listing is in progress */
    uint32_t step;              /* next line */
    uint32_t count;             /* valid log records */
    uint32_t seq[CRASH_LOG_RECORDS];
    uint8_t  index[CRASH_LOG_RECORDS];
} m_cli;

static crash_record_t m_cli_rec;

/* Read the log headers and sort them by sequence number (insertion sort). */
static fw_store_result_t cli_read_log(void)
{
    m_cli.count = 0u;
    for (uint32_t i = 0u; i < CRASH_LOG_RECORDS; i++)
    {
        const fw_store_result_t r = flash_store_crash_read(i, &m_cli_rec);
        if ((r == fw_store_OFFLINE) || (r == fw_store_FLASH_ERROR))
        {
            return r;
        }
        if (r != fw_store_OK)
        {
            continue;
        }
        uint32_t j = m_cli.count++;
        while ((j > 0u) && (m_cli.seq[j - 1u] > m_cli_rec.seq))
        {
            m_cli.seq[j]   = m_cli.seq[j - 1u];
            m_cli.index[j] = m_cli.index[j - 1u];
            j--;
        }
        m_cli.seq[j]   = m_cli_rec.seq;
        m_cli.index[j] = (uint8_t)i;
    }
    return fw_store_OK;
}

static BaseType_t cli_detail(char *out, size_t max, uint32_t seq)
{
    // Find the record with this sequence number.
    for (uint32_t i = 0u; i < CRASH_LOG_RECORDS; i++)
    {
        if ((flash_store_crash_read(i, &m_cli_rec) == fw_store_OK) && (m_cli_rec.seq == seq))
        {
            const crash_record_t *r = &m_cli_rec;
            char when[24];
            record_time(when, sizeof(when), r);
            snprintf(out, max, "#%lu CM%lu %s\r\n at %s, up %lu ms, task \"%s\", file %s line %lu\r\n"
                     " pc 0x%08lX lr 0x%08lX xpsr 0x%08lX sp 0x%08lX\r\n"
                     " cfsr 0x%08lX hfsr 0x%08lX mmfar 0x%08lX bfar 0x%08lX\r\n"
                     " crashes before the copy %lu, last %s at pc 0x%08lX\r\n",
                     (unsigned long)r->seq, (unsigned long)r->core, crash_cause_name(r->cause), when,
                     (unsigned long)r->uptime_ms, r->task, r->file, (unsigned long)r->line,
                     (unsigned long)r->pc, (unsigned long)r->lr, (unsigned long)r->xpsr, (unsigned long)r->sp,
                     (unsigned long)r->cfsr, (unsigned long)r->hfsr, (unsigned long)r->mmfar, (unsigned long)r->bfar,
                     (unsigned long)r->count, crash_cause_name(r->last_cause), (unsigned long)r->last_pc);
            return pdFALSE;
        }
    }
    snprintf(out, max, "no record #%lu\r\n", (unsigned long)seq);
    return pdFALSE;
}

static BaseType_t prvCrashCommand(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(cmd, 1, &len);

    out[0] = '\0';

    // First call: an argument, or the start of a listing.
    if (!m_cli.active)
    {
        if ((arg != NULL) && (strncmp(arg, "CLR", 3) == 0))
        {
            const fw_store_result_t r = flash_store_crash_clear();
            memset(&g_crash_sram.slot[0], 0, sizeof(g_crash_sram.slot));
            REGS.byName.CRASH_COUNT = 0u;
            REGS.byName.CRASH_CAUSE = 0u;
            snprintf(out, max, (r == fw_store_OK) ? "crash log erased\r\n" : "crash log: QSPI error %lu\r\n",
                     (unsigned long)r);
            return pdFALSE;
        }
        if (arg != NULL)
        {
            return cli_detail(out, max, (uint32_t)strtoul(arg, NULL, 10));
        }

        const fw_store_result_t r = cli_read_log();
        size_t used = (size_t)snprintf(out, max, "crash log: %lu records%s\r\n", (unsigned long)m_cli.count,
                                       (r == fw_store_OK) ? "" : " (QSPI not available)");
        // Records in SRAM4 that are not yet in the log.
        for (uint32_t k = 0u; (k < 2u) && (used < max); k++)
        {
            if (slot_is_new(&g_crash_sram.slot[k]))
            {
                const int n = format_line(&out[used], max - used, "SRAM4 (not in the log): ", &g_crash_sram.slot[k]);
                used += (n > 0) ? (size_t)n : 0u;
            }
        }
        m_cli.step   = 0u;
        m_cli.active = (m_cli.count > 0u);
        return m_cli.active ? pdTRUE : pdFALSE;
    }

    // One log record for each call, oldest first.
    if ((flash_store_crash_read(m_cli.index[m_cli.step], &m_cli_rec) == fw_store_OK) &&
        (m_cli_rec.seq == m_cli.seq[m_cli.step]))
    {
        char prefix[16];
        snprintf(prefix, sizeof(prefix), "#%lu ", (unsigned long)m_cli_rec.seq);
        (void)format_line(out, max, prefix, &m_cli_rec);
    }
    m_cli.step++;
    m_cli.active = (m_cli.step < m_cli.count);
    return m_cli.active ? pdTRUE : pdFALSE;
}

static const CLI_Command_Definition_t CrashCommand =
{
    "FW:CRASH",
    "\r\nFW:CRASH [seq|CLR] :\r\n Crash records, oldest first. seq: all fields of one record. CLR: erase the log.\r\n",
    prvCrashCommand,
    -1
};

void crash_log_register_cli(void)
{
    FreeRTOS_CLIRegisterCommand(&CrashCommand);
}
