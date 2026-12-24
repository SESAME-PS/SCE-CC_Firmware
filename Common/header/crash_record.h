/*
 * crash_record.h
 *
 * Crash record of both cores. Spec: Documents_Tools/specs/Done/failure_hooks/failure_hooks.md
 *
 * A fatal failure (assert, stack overflow, CPU fault, Error_Handler, a failed
 * create call) runs crash_fatal(): the HRTIM outputs TA1 and TA2 go off first,
 * then the core writes a record into its own slot in SRAM4, then it halts (a
 * debugger is connected) or resets the system. A reset does not clear SRAM4.
 * At the next boot, the CM4 Flash store task adds the record to the crash log
 * in the QSPI flash (crash_log.h), so that it also stays after a power loss.
 *
 * SRAM4 (D3, 0x38000000), section .crash_record (NOLOAD) in all linker scripts:
 *   0x000  record slot of CM4 (128 B)
 *   0x080  record slot of CM7 (128 B)
 *   0x100  fault stack of CM4 (512 B), used by the fault handlers
 *   0x300  fault stack of CM7 (512 B)
 * Each core writes only its own slot and its own stack. CM4 also marks a slot
 * as copied after the QSPI copy; at that time the other core is not in a fault.
 *
 * The fault code uses no heap, no RTOS call that can block, and no HAL call.
 */

#ifndef CRASH_RECORD_H_
#define CRASH_RECORD_H_

#include <stdint.h>

#define CRASH_SRAM_BASE             0x38000000u
#define CRASH_SRAM_SIZE             0x00000500u
#define CRASH_FAULT_STACK_WORDS     128u
#define CRASH_FAULT_STACK_TOP_CM4   0x38000300u     /* top (end) of the CM4 fault stack */
#define CRASH_FAULT_STACK_TOP_CM7   0x38000500u     /* top (end) of the CM7 fault stack */

#define CRASH_MAGIC_NEW             0xC4A5E001u     /* a record not yet in the QSPI log */
#define CRASH_MAGIC_COPIED          0xC4A5E0C0u     /* the record is in the QSPI log */
#define CRASH_MAGIC_LOG             0xC4A5E106u     /* a record in the QSPI log */

/* After this many crashes with no QSPI copy, the core halts and does not reset
 * again (a crash loop, for example a failed create call at each boot). */
#define CRASH_LOOP_LIMIT            3u

/* QSPI crash log (chip offsets): a ring of 128 B records in 2 sectors of its
 * own, outside the firmware update area (fw_image.h) and the parameter store
 * (FLASH_STORE_QSPI_BASE). It keeps the newest 32 to 64 records. */
#define CRASH_LOG_QSPI_BASE         0x00310000u
#define CRASH_LOG_SECTORS           2u
#define CRASH_LOG_SECTOR_SIZE       0x1000u
#define CRASH_LOG_RECORDS           ((CRASH_LOG_SECTORS * CRASH_LOG_SECTOR_SIZE) / 128u)   /* 64 */

/* Cause of a crash (CRASH_CAUSE register, crash_record_t.cause). Keep the
 * values: the fault handler code uses the numbers, and the log stores them. */
typedef enum
{
    crash_cause_NONE            = 0,
    crash_cause_ASSERT          = 1,    /* configASSERT failed (vAssertCalled) */
    crash_cause_STACK_OVERFLOW  = 2,    /* vApplicationStackOverflowHook */
    crash_cause_HARDFAULT       = 3,
    crash_cause_MEMMANAGE       = 4,
    crash_cause_BUSFAULT        = 5,
    crash_cause_USAGEFAULT      = 6,
    crash_cause_ERROR_HANDLER   = 7,    /* Error_Handler (a HAL init failed) */
    crash_cause_CREATE          = 8,    /* a task, queue, semaphore or timer create call failed */
    crash_cause_COUNT,
    crash_cause_dummy           = 0x7FFFFFFF    /* 32-bit enum */
} crash_cause_t;

/* Record version (spec rtc_timestamps, TS5). Version 1 has unix_s. Earlier
 * records have 0 in these words (they were reserved), so they read as version
 * 0 with the time not known. The size and the CRC rule do not change. */
#define CRASH_RECORD_VERSION    1u

/* One record: 128 B, the same layout in SRAM4 and in the QSPI log. */
typedef struct
{
    uint32_t magic;         /* CRASH_MAGIC_NEW, _COPIED (SRAM4) or _LOG (QSPI) */
    uint32_t seq;           /* sequence number in the QSPI log, 1 = first; 0 in SRAM4 */
    uint32_t cause;         /* crash_cause_t of the first crash */
    uint32_t core;          /* 4 = CM4, 7 = CM7 */
    uint32_t uptime_ms;     /* HAL tick of the core at the crash */
    uint32_t line;          /* source line (assert, create), else 0 */
    char     file[24];      /* source file name without the path, else "" */
    char     task[16];      /* CM4 task name, "IRQn" in an interrupt, else "" */
    uint32_t pc;            /* stacked PC (fault), or the caller address */
    uint32_t lr;            /* stacked LR (fault), or the return address */
    uint32_t xpsr;          /* stacked xPSR (fault), else the live xPSR */
    uint32_t sp;            /* stack pointer at the failure */
    uint32_t cfsr;          /* SCB->CFSR */
    uint32_t hfsr;          /* SCB->HFSR */
    uint32_t mmfar;         /* SCB->MMFAR */
    uint32_t bfar;          /* SCB->BFAR */
    uint32_t count;         /* crashes of this core since the last QSPI copy (1 = this one) */
    uint32_t last_cause;    /* cause of the newest of these crashes */
    uint32_t last_pc;       /* PC of the newest of these crashes */
    uint32_t unix_s;        /* UTC time of the crash, UNIX seconds; 0 = not known (version 0, or the RTC not set) */
    uint32_t version;       /* CRASH_RECORD_VERSION; 0 in records of earlier firmware */
    uint32_t reserved[2];   /* 0 */
    uint32_t crc;           /* CRC-32 of the bytes before this field */
} crash_record_t;

_Static_assert(sizeof(crash_record_t) == 128u, "crash_record_t must be 128 bytes");

/* The SRAM4 area. */
typedef struct
{
    crash_record_t slot[2];                             /* [0] CM4, [1] CM7 */
    uint32_t       stack_cm4[CRASH_FAULT_STACK_WORDS];
    uint32_t       stack_cm7[CRASH_FAULT_STACK_WORDS];
} crash_sram_t;

_Static_assert(sizeof(crash_sram_t) == CRASH_SRAM_SIZE, "crash_sram_t size");
_Static_assert(CRASH_SRAM_BASE + 0x100u + (4u * CRASH_FAULT_STACK_WORDS) == CRASH_FAULT_STACK_TOP_CM4, "CM4 fault stack");
_Static_assert(CRASH_FAULT_STACK_TOP_CM4 + (4u * CRASH_FAULT_STACK_WORDS) == CRASH_FAULT_STACK_TOP_CM7, "CM7 fault stack");

extern crash_sram_t g_crash_sram;

/* CRC-32 (IEEE 802.3) of a record, without its crc field. */
uint32_t crash_record_crc(const crash_record_t *rec);

/* True if the record has a known magic and a good CRC. */
int crash_record_valid(const crash_record_t *rec);

/* Fatal failure: outputs off, record, then halt or reset. Never returns.
 * file, line, task: NULL or 0 if not known (task NULL: the current task).
 * pc: the address to record (for example the caller of Error_Handler);
 * 0 = the return address of this call. */
void crash_fatal(crash_cause_t cause, const char *file, uint32_t line, const char *task, uint32_t pc)
    __attribute__((noreturn));

/* C part of the fault handlers (crash_fault_entry), called by CRASH_FAULT_ENTRY
 * on the fault stack, with the stacked frame and the EXC_RETURN value. */
void crash_fault_entry(const uint32_t *frame, uint32_t exc_return, uint32_t cause)
    __attribute__((noreturn));

/* A failed create call (task, queue, semaphore, timer) at boot: a fatal
 * failure with the file and the line (FH6). */
#define CREATE_FAILED()     crash_fatal(crash_cause_CREATE, __FILE__, __LINE__, NULL, 0u)

/* Name of a cause, for the console and the log. */
const char *crash_cause_name(uint32_t cause);

/* Body of a fault handler declared with __attribute__((naked)). It finds the
 * stacked frame (MSP or PSP, bit 2 of EXC_RETURN), moves to the fault stack of
 * this core (the old stack can be the damaged memory) and jumps to
 * crash_fault_entry(frame, EXC_RETURN, cause). cause: a number literal. */
#define CRASH_STR_(x)   #x
#define CRASH_STR(x)    CRASH_STR_(x)
#if defined(CORE_CM7)
#define CRASH_FAULT_STACK_TOP   0x38000500
#else
#define CRASH_FAULT_STACK_TOP   0x38000300
#endif
#define CRASH_FAULT_ENTRY(cause)                                \
    __asm volatile(                                             \
        "tst   lr, #4                                   \n"     \
        "ite   eq                                       \n"     \
        "mrseq r0, msp                                  \n"     \
        "mrsne r0, psp                                  \n"     \
        "mov   r1, lr                                   \n"     \
        "movs  r2, #" CRASH_STR(cause) "                \n"     \
        "ldr   r3, =" CRASH_STR(CRASH_FAULT_STACK_TOP) "\n"     \
        "mov   sp, r3                                   \n"     \
        "b     crash_fault_entry                        \n"     \
        ".ltorg                                         \n")

#endif /* CRASH_RECORD_H_ */
