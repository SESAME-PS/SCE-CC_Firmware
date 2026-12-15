/*
 * crash_log.h
 *
 * CM4 side of the crash records (crash_record.h): the report at boot, the
 * crash log in the QSPI flash, the console command FW:CRASH and the malloc
 * failure counter. Spec: Documents_Tools/specs/Done/failure_hooks/failure_hooks.md
 *
 * QSPI log: CRASH_LOG_RECORDS records of 128 B in CRASH_LOG_SECTORS sectors at
 * CRASH_LOG_QSPI_BASE, used as a ring. Each record has a sequence number and a
 * CRC. Only the Flash store task drives the QSPI: it calls crash_log_boot_copy()
 * when it starts, and it runs the read and erase requests of FW:CRASH
 * (flash_store_crash_read(), flash_store_crash_clear()).
 */

#ifndef CRASH_LOG_H_
#define CRASH_LOG_H_

#include <stdint.h>
#include <stdbool.h>

#include "crash_record.h"

/* Size of the newest failed pvPortMalloc() request; traceMALLOC writes it. */
extern volatile uint32_t g_malloc_failed_size;

/* Body of vApplicationMallocFailedHook(): count, keep the task and the size,
 * set MALLOC_FAILED_WARNING_BIT. The caller handles the NULL (FH4). */
void crash_log_malloc_failed(void);

/* Malloc failures since boot, with the task and the size of the newest one. */
uint32_t    crash_log_malloc_count(void);
uint32_t    crash_log_malloc_size(void);
const char *crash_log_malloc_task(void);

/* Boot, before the scheduler. WARNINGS bits: CRASH_RECORD_WARNING_BIT if a
 * slot in SRAM4 holds a record that is not yet in the QSPI log. */
uint32_t crash_log_boot_warnings(void);

/* Boot, before the scheduler: cause of a record not yet copied (CRASH_CAUSE
 * until the copy), else 0. */
uint32_t crash_log_boot_cause(void);

/* Boot, before the scheduler: write the debug log line of each record not
 * yet copied into a static buffer. crash_log_send_boot_line() sends it when
 * the debug log queue exists (after the network is up). */
void crash_log_boot_report(void);
void crash_log_send_boot_line(void);

/* Flash store task only, when it starts: add each record not yet copied to the
 * QSPI log, mark it as copied, and set CRASH_COUNT and CRASH_CAUSE. */
void crash_log_boot_copy(void);

/* Flash store task only (requests of FW:CRASH). Read the record at ring index
 * 0..CRASH_LOG_RECORDS-1: true if it is a valid log record. */
bool crash_log_read_index(uint32_t index, crash_record_t *rec);

/* Flash store task only: erase the QSPI log. True if done. */
bool crash_log_erase(void);

/* Register FW:CRASH. */
void crash_log_register_cli(void);

#endif /* CRASH_LOG_H_ */
