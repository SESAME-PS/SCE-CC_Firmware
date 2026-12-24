/*
 * crash_record.c
 *
 * Fatal path of both cores: outputs off, record in SRAM4, then halt or reset.
 * Spec: Documents_Tools/specs/Done/failure_hooks/failure_hooks.md (F2-F4).
 *
 * Rules for this file: no heap, no HAL call, no RTOS call that can block or
 * assert. The stack and the heap can be damaged when this code runs, so a
 * pointer from the failed context is read only after a range check.
 */

#include "crash_record.h"

#include <stddef.h>
#include <string.h>

#include "stm32h7xx.h"
#include "shared_data.h"

#if defined(CORE_CM4)
#include "FreeRTOS.h"
#include "task.h"
#define CRASH_CORE      4u
#define CRASH_SLOT      0u
#else
#define CRASH_CORE      7u
#define CRASH_SLOT      1u
#endif

/* The fault handlers give these numbers to CRASH_FAULT_ENTRY (stm32h7xx_it.c). */
_Static_assert((crash_cause_HARDFAULT == 3) && (crash_cause_MEMMANAGE == 4) && (crash_cause_BUSFAULT == 5) &&
               (crash_cause_USAGEFAULT == 6), "fault handler cause numbers");
_Static_assert(CRASH_FAULT_STACK_TOP == ((CRASH_SLOT == 0u) ? CRASH_FAULT_STACK_TOP_CM4 : CRASH_FAULT_STACK_TOP_CM7),
               "CRASH_FAULT_STACK_TOP does not match the core");

/* HAL tick of this core (stm32h7xx_hal.c). Read directly: no HAL call. */
extern volatile uint32_t uwTick;

/* The SRAM4 area: NOLOAD, so that a reset does not clear it. The linker
 * scripts put .crash_record at CRASH_SRAM_BASE and check the address. */
crash_sram_t g_crash_sram __attribute__((section(".crash_record")));

/* Set while this core runs the fatal path. A second failure in the fatal
 * path itself then goes straight to the end (no second record). */
static volatile uint32_t m_in_fatal;

static const char *const m_cause_names[crash_cause_COUNT] =
{
    "NONE", "ASSERT", "STACK_OVERFLOW", "HARDFAULT", "MEMMANAGE",
    "BUSFAULT", "USAGEFAULT", "ERROR_HANDLER", "CREATE"
};

const char *crash_cause_name(uint32_t cause)
{
    return (cause < (uint32_t)crash_cause_COUNT) ? m_cause_names[cause] : "UNKNOWN";
}

uint32_t crash_record_crc(const crash_record_t *rec)
{
    const uint8_t *p = (const uint8_t *)rec;
    uint32_t crc = 0xFFFFFFFFu;

    // Bitwise CRC-32 (IEEE 802.3, reflected): no table, little code.
    for (size_t i = 0u; i < offsetof(crash_record_t, crc); i++)
    {
        crc ^= p[i];
        for (uint32_t b = 0u; b < 8u; b++)
        {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

int crash_record_valid(const crash_record_t *rec)
{
    const int magic_ok = (rec->magic == CRASH_MAGIC_NEW) || (rec->magic == CRASH_MAGIC_COPIED) ||
                         (rec->magic == CRASH_MAGIC_LOG);
    return magic_ok && (rec->crc == crash_record_crc(rec));
}

/* True if [addr, addr + len) is in RAM that this core can read. */
static int ram_ok(uint32_t addr, uint32_t len)
{
    static const uint32_t ranges[][2] =
    {
#if defined(CORE_CM7)
        { 0x20000000u, 0x20020000u },   /* DTCM */
#endif
        { 0x24000000u, 0x24080000u },   /* AXI SRAM */
        { 0x30000000u, 0x30048000u },   /* SRAM1-3 */
        { 0x38000000u, 0x38010000u },   /* SRAM4 */
        { 0xC0000000u, 0xC0800000u },   /* SDRAM */
    };

    if ((addr & 3u) != 0u)
    {
        return 0;
    }
    // The range must be inside one region (no wrap past the end).
    for (uint32_t i = 0u; i < (sizeof(ranges) / sizeof(ranges[0])); i++)
    {
        if ((addr >= ranges[i][0]) && (addr < ranges[i][1]) && (len <= (ranges[i][1] - addr)))
        {
            return 1;
        }
    }
    return 0;
}

/* Copy at most max-1 printable characters; always end with '\0'. */
static void copy_text(char *dst, const char *src, uint32_t max)
{
    uint32_t n = 0u;

    // In the program flash or in RAM only: a damaged pointer gives "".
    if ((src != NULL) && ((((uint32_t)src >= 0x08000000u) && ((uint32_t)src < 0x08200000u)) ||
                          ram_ok((uint32_t)src & ~3u, 4u)))
    {
        while ((n < (max - 1u)) && (src[n] >= 0x20) && (src[n] < 0x7F))
        {
            dst[n] = src[n];
            n++;
        }
    }
    while (n < max)
    {
        dst[n++] = '\0';
    }
}

/* File name without the path. */
static const char *base_name(const char *file)
{
    const char *base = file;

    if (file == NULL)
    {
        return NULL;
    }
    for (const char *p = file; *p != '\0'; p++)
    {
        if ((*p == '/') || (*p == '\\'))
        {
            base = p + 1;
        }
    }
    return base;
}

/* Task name for the record: "IRQn" in an interrupt, the CM4 task name, else "". */
static void context_name(char *dst, uint32_t ipsr, const char *task)
{
    if (task != NULL)
    {
        copy_text(dst, task, sizeof(((crash_record_t *)0)->task));
        return;
    }
    // In an exception: "IRQn" (n = IRQ number) or "EXCn" (system exception).
    if (ipsr != 0u)
    {
        const char *prefix = (ipsr >= 16u) ? "IRQ" : "EXC";
        const uint32_t n = (ipsr >= 16u) ? (ipsr - 16u) : ipsr;
        char text[8];
        text[0] = prefix[0];
        text[1] = prefix[1];
        text[2] = prefix[2];
        text[3] = (char)('0' + ((n / 100u) % 10u));
        text[4] = (char)('0' + ((n / 10u) % 10u));
        text[5] = (char)('0' + (n % 10u));
        text[6] = '\0';
        copy_text(dst, text, sizeof(((crash_record_t *)0)->task));
        return;
    }
#if defined(CORE_CM4)
    // Before the scheduler starts, the "current task" is only the last created one.
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
    {
        copy_text(dst, "boot", sizeof(((crash_record_t *)0)->task));
        return;
    }
    // The current task. Its TCB can be damaged: check the pointer first.
    TaskHandle_t current = xTaskGetCurrentTaskHandle();
    if ((current != NULL) && ram_ok((uint32_t)current, 4u))
    {
        copy_text(dst, pcTaskGetName(current), sizeof(((crash_record_t *)0)->task));
        return;
    }
#endif
    copy_text(dst, NULL, sizeof(((crash_record_t *)0)->task));
}

/* Step 1 of the fatal path: the power stage off, before anything else. Direct
 * register writes: TA1 and TA2 go to their inactive level (both switches off).
 * TB2 (ADC CONVST) stays on. */
static void outputs_off(void)
{
    HRTIM1_COMMON->ODISR = HRTIM_ODISR_TA1ODIS | HRTIM_ODISR_TA2ODIS;
#if defined(CORE_CM4)
    // CM4 is the single writer of this field: CM7 does not start the loop again.
    SHARED.regulator_enable = 0u;
#endif
    __DSB();
}

/* Write the record into the slot of this core. The slot keeps the first crash
 * that is not yet in the QSPI log; a later crash only counts and updates the
 * last cause and PC. Returns the count of crashes since the last copy. */
static uint32_t write_record(uint32_t cause, const char *file, uint32_t line, const char *task,
                             uint32_t pc, uint32_t lr, uint32_t xpsr, uint32_t sp)
{
    crash_record_t *rec = &g_crash_sram.slot[CRASH_SLOT];

    if ((rec->magic == CRASH_MAGIC_NEW) && (rec->crc == crash_record_crc(rec)))
    {
        // Not copied yet: keep the root cause.
        rec->count++;
        rec->last_cause = cause;
        rec->last_pc    = pc;
    }
    else
    {
        memset(rec, 0, sizeof(*rec));
        rec->magic     = CRASH_MAGIC_NEW;
        rec->cause     = cause;
        rec->core      = CRASH_CORE;
        rec->uptime_ms = uwTick;
        rec->unix_s    = SHARED.rtc_unix_s;     // CM4 writes it at 100 Hz: at most about 10 ms old
        rec->version   = CRASH_RECORD_VERSION;
        rec->line      = line;
        copy_text(rec->file, base_name(file), sizeof(rec->file));
        context_name(rec->task, xpsr & 0x1FFu, task);
        rec->pc         = pc;
        rec->lr         = lr;
        rec->xpsr       = xpsr;
        rec->sp         = sp;
        rec->cfsr       = SCB->CFSR;
        rec->hfsr       = SCB->HFSR;
        rec->mmfar      = SCB->MMFAR;
        rec->bfar       = SCB->BFAR;
        rec->count      = 1u;
        rec->last_cause = cause;
        rec->last_pc    = pc;
    }
    rec->crc = crash_record_crc(rec);
    __DSB();
    return rec->count;
}

/* Last step: halt with a debugger (FH2 c), halt in a crash loop, else reset. */
static void __attribute__((noreturn)) finish(uint32_t count)
{
    if (((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0u) || (count >= CRASH_LOOP_LIMIT))
    {
        // Halt here, interrupts off. A debugger reads the record in SRAM4.
        for (;;)
        {
        }
    }
    // A system reset resets both cores. The regulator starts in OFF.
    NVIC_SystemReset();
    for (;;)
    {
    }
}

void crash_fatal(crash_cause_t cause, const char *file, uint32_t line, const char *task, uint32_t pc)
{
    __disable_irq();
    outputs_off();

    // A failure in the fatal path itself: no second record.
    if (m_in_fatal != 0u)
    {
        finish(CRASH_LOOP_LIMIT);
    }
    m_in_fatal = 1u;

    const uint32_t caller = (pc != 0u) ? pc : (uint32_t)__builtin_return_address(0);
    // The stack in use: PSP in a task (CONTROL.SPSEL in thread mode), else MSP.
    const uint32_t sp = (((__get_CONTROL() & 2u) != 0u) && ((__get_IPSR() & 0x1FFu) == 0u)) ? __get_PSP() : __get_MSP();
    finish(write_record((uint32_t)cause, file, line, task, caller, 0u, __get_xPSR(), sp));
}

void crash_fault_entry(const uint32_t *frame, uint32_t exc_return, uint32_t cause)
{
    uint32_t pc = 0u, lr = 0u, xpsr = 0u, sp = (uint32_t)frame;

    __disable_irq();
    outputs_off();

    if (m_in_fatal != 0u)
    {
        finish(CRASH_LOOP_LIMIT);
    }
    m_in_fatal = 1u;

    // The stacked frame: r0-r3, r12, LR, PC, xPSR. Read it only if the
    // pointer is in RAM; a damaged stack pointer gives zeros.
    if (ram_ok((uint32_t)frame, 32u))
    {
        lr   = frame[5];
        pc   = frame[6];
        xpsr = frame[7];
        // SP before the exception: the basic frame (8 words) or the frame with
        // the FPU registers (26 words), and 1 word of alignment if bit 9 of xPSR.
        sp = (uint32_t)frame + (((exc_return & 0x10u) != 0u) ? 32u : 104u) + (((xpsr & 0x200u) != 0u) ? 4u : 0u);
    }
    finish(write_record(cause, NULL, 0u, NULL, pc, lr, xpsr, sp));
}
