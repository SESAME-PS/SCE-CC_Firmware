/*
 * adc_store_cli.c
 *
 * Console commands for the ADC store (Common/header/adc_store.h).
 *   ADC:STORE [FREEZE|REARM]   status and ring check; freeze or resume copying
 *   ADC:STORE REG [n]          the same, then the newest n regulation samples (1..20, default 10)
 *   SDRAM:TEST                 pattern test of the 7.5 MB ring (destructive)
 */

#include "adc_store_cli.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_CLI.h"

#include "adc_store.h"

#define FREEZE_TIMEOUT_MS   100u    /* CM7 follows the freeze field within one block (5 ms) */
#define CM7_CYCLES_PER_US   480u    /* CM7 core clock, MHz (copy times are CM7 cycles) */
#define REG_MAX             20u     /* most samples that ADC:STORE REG prints */
#define REG_DEFAULT         10u
#define REG_LINES           3u      /* lines in one output part (the CLI buffer has 400 characters) */

/* Samples to print, newest first: a copy, because CM7 writes the rows again
 * within 10 ms and the output takes several parts. */
static struct { uint32_t sample; loop_values_t loop; } m_reg[REG_MAX];
static uint32_t m_reg_count;        /* samples in m_reg */
static uint32_t m_reg_next;         /* next one to print */

/* Freeze or resume the store, and wait until CM7 follows. */
static bool set_freeze(bool freeze)
{
    const uint32_t wanted = freeze ? adc_store_state_FROZEN : adc_store_state_RUNNING;

    ADC_STORE.ctrl.freeze = freeze ? 1u : 0u;
    for (uint32_t ms = 0u; (ms < FREEZE_TIMEOUT_MS) && (ADC_STORE.ctrl.state != wanted); ms++)
    {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return ADC_STORE.ctrl.state == wanted;
}

/* Walk the written slots back from the newest: every header valid and older than
 * the one after it. Gaps (dropped or frozen blocks) are counted, not failures.
 * The slot at write_slot may be mid-copy, so it is not checked. */
static void check_ring(uint32_t *checked, uint32_t *bad, uint32_t *gaps)
{
    const uint32_t written = ADC_STORE.ctrl.blocks_written;
    uint32_t slot          = ADC_STORE.ctrl.write_slot;
    uint32_t previous      = 0u;

    *checked = (written < ADC_STORE_SLOTS) ? written : (ADC_STORE_SLOTS - 1u);
    *bad     = 0u;
    *gaps    = 0u;

    for (uint32_t i = 0u; i < *checked; i++)
    {
        slot = (slot == 0u) ? (ADC_STORE_SLOTS - 1u) : (slot - 1u);
        volatile const adc_block_header_t *h = &adc_store_slot(slot)->header;
        const uint32_t seq = h->sequence;

        if ((h->magic != ADC_STORE_BLOCK_MAGIC) ||
            (h->first_sample != (uint64_t)seq * ADC_STORE_READINGS) ||
            ((i > 0u) && (seq >= previous)))
        {
            (*bad)++;
        }
        else if ((i > 0u) && (seq != previous - 1u))
        {
            (*gaps)++;
        }
        previous = seq;
    }
}

/* Copy the newest n regulation samples into m_reg, or the newest n rows while the
 * loop is off. The search starts one row back: the loop values of the newest row
 * can be old. */
static void copy_samples(uint32_t n)
{
    const uint32_t newest = ADC_STORE.ctrl.live_count - 1u;
    const uint32_t pos    = ADC_STORE.ctrl.live_pos;

    m_reg_count = 0u;
    m_reg_next  = 0u;
    for (uint32_t back = 1u; (back < ADC_STORE_READINGS) && (m_reg_count < n); back++)
    {
        volatile const adc_row_t *row = adc_live_row((pos + ADC_STORE_LIVE_ROWS - back) % ADC_STORE_LIVE_ROWS);
        if ((row->loop.flags & (ROW_FLAG_REGULATION | ROW_FLAG_LOOP_ON)) != ROW_FLAG_LOOP_ON)
        {
            m_reg[m_reg_count].sample = newest - back;
            m_reg[m_reg_count].loop   = row->loop;
            m_reg_count++;
        }
    }
}

/* Volts to uV, duty to millionths. Integers, because float printf needs much stack. */
static long micro(float x)
{
    return (long)((x * 1.0e6f) + ((x < 0.0f) ? -0.5f : 0.5f));
}

/* The next lines of the sample list. */
static BaseType_t print_samples(char *out, size_t size)
{
    int used = (m_reg_next == 0u)
        ? snprintf(out, size, "sample flags vin_uV vout_uV ref_uV err_uV p_ppm i_ppm ff_ppm duty_ppm\r\n") : 0;

    for (uint32_t k = 0u; (k < REG_LINES) && (m_reg_next < m_reg_count); k++, m_reg_next++)
    {
        const loop_values_t *l = &m_reg[m_reg_next].loop;
        used += snprintf(&out[used], size - (size_t)used, "%lu 0x%03lX %ld %ld %ld %ld %ld %ld %ld %ld\r\n",
                         (unsigned long)m_reg[m_reg_next].sample, (unsigned long)l->flags, micro(l->vin), micro(l->vout),
                         micro(l->vout_ref), micro(l->vout_ref - l->vout), micro(l->proportional),
                         micro(l->integrator), micro(l->feedforward), micro(l->duty));
    }
    return (m_reg_next < m_reg_count) ? pdTRUE : pdFALSE;
}

static BaseType_t prvAdcStoreCommand(char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString)
{
    static const char *const state_names[] = { "STOPPED", "RUNNING", "FROZEN" };
    BaseType_t  len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(pcCommandString, 1, &len);
    uint32_t    checked, bad, gaps;

    // The CLI calls again while the list is not complete.
    if (m_reg_next < m_reg_count)
    {
        return print_samples(pcWriteBuffer, xWriteBufferLen);
    }

    if ((arg != NULL) && (len == 6) && (strncmp(arg, "FREEZE", 6) == 0))
    {
        (void)set_freeze(true);
    }
    else if ((arg != NULL) && (len == 5) && (strncmp(arg, "REARM", 5) == 0))
    {
        (void)set_freeze(false);
    }
    else if ((arg != NULL) && (len == 3) && (strncmp(arg, "REG", 3) == 0))
    {
        const char *count = FreeRTOS_CLIGetParameter(pcCommandString, 2, &len);
        const uint32_t n  = (count != NULL) ? strtoul(count, NULL, 10) : REG_DEFAULT;
        copy_samples((n < REG_MAX) ? n : REG_MAX);
    }
    else if (arg != NULL)
    {
        snprintf(pcWriteBuffer, xWriteBufferLen, "Usage: ADC:STORE [FREEZE|REARM|REG [n]]\r\n");
        return pdFALSE;
    }

    check_ring(&checked, &bad, &gaps);
    snprintf(pcWriteBuffer, xWriteBufferLen,
             "state %s  live_count %lu  live_pos %lu\r\n"
             "blocks written %lu  dropped %lu  mdma errors %lu  write_slot %lu\r\n"
             "ring: %lu headers checked, %lu bad, %lu gaps\r\n"
             "block copy: last %lu us, max %lu us\r\n",
             state_names[ADC_STORE.ctrl.state % 3u],
             (unsigned long)ADC_STORE.ctrl.live_count, (unsigned long)ADC_STORE.ctrl.live_pos,
             (unsigned long)ADC_STORE.ctrl.blocks_written, (unsigned long)ADC_STORE.ctrl.blocks_dropped,
             (unsigned long)ADC_STORE.ctrl.mdma_errors, (unsigned long)ADC_STORE.ctrl.write_slot,
             (unsigned long)checked, (unsigned long)bad, (unsigned long)gaps,
             (unsigned long)(ADC_STORE.ctrl.copy_cycles_last / CM7_CYCLES_PER_US),
             (unsigned long)(ADC_STORE.ctrl.copy_cycles_max / CM7_CYCLES_PER_US));
    return (m_reg_next < m_reg_count) ? pdTRUE : pdFALSE;
}

/* ------------------------------------------------------------------------ */

/* A value that differs for every word and depends on a seed, so stuck bits,
 * shorted address lines and stale data all show up as mismatches. */
static uint32_t pattern(uint32_t word, uint32_t seed)
{
    return (word * 2654435761u) ^ seed;
}

/* Write and verify the whole ring area twice (the second pass with inverted
 * bits), copy unaligned bytes out of it, then clear it. A running store is
 * frozen for the test and re-armed after; its history is lost. */
static BaseType_t prvSdramTestCommand(char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString)
{
    (void)pcCommandString;

    volatile uint32_t *ring  = (volatile uint32_t *)ADC_STORE_RING_BASE;
    const uint32_t     words = ADC_STORE_RING_SIZE / sizeof(uint32_t);
    uint32_t           errors = 0u;
    static uint8_t     copy[1024];

    // Stop CM7 copying into the ring for the duration (and let a copy in flight finish).
    const bool rearm = (ADC_STORE.ctrl.state == adc_store_state_RUNNING);
    if (rearm)
    {
        if (!set_freeze(true))
        {
            snprintf(pcWriteBuffer, xWriteBufferLen, "Refused: the ADC store did not freeze\r\n");
            return pdFALSE;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }

    const TickType_t start = xTaskGetTickCount();

    // Two passes: a pattern and its inverse, so every bit is seen as 0 and 1.
    const uint32_t seeds[2] = { 0x5A5AA5A5u, ~0x5A5AA5A5u };
    for (uint32_t pass = 0u; pass < 2u; pass++)
    {
        for (uint32_t i = 0u; i < words; i++)
        {
            ring[i] = pattern(i, seeds[pass]);
        }
        for (uint32_t i = 0u; i < words; i++)
        {
            if (ring[i] != pattern(i, seeds[pass]))
            {
                errors++;
            }
        }
    }

    // Unaligned memcpy from SDRAM: faults if the MPU region is missing (Device memory).
    memcpy(&copy[1], (const void *)(ADC_STORE_RING_BASE + 3u), sizeof(copy) - 1u);
    for (uint32_t b = 0u; b < sizeof(copy) - 1u; b++)
    {
        const uint32_t byte_addr = 3u + b;
        const uint32_t word = pattern(byte_addr / 4u, seeds[1]);
        if (copy[1u + b] != (uint8_t)(word >> (8u * (byte_addr % 4u))))
        {
            errors++;
        }
    }

    // Leave the ring zeroed.
    for (uint32_t i = 0u; i < words; i++)
    {
        ring[i] = 0u;
    }

    const uint32_t ms = (uint32_t)((xTaskGetTickCount() - start) * portTICK_PERIOD_MS);

    if (rearm)
    {
        (void)set_freeze(false);
    }

    snprintf(pcWriteBuffer, xWriteBufferLen,
             "SDRAM ring 0x%08lX..0x%08lX: %s, %lu mismatches, %lu ms\r\n",
             (unsigned long)ADC_STORE_RING_BASE,
             (unsigned long)(ADC_STORE_RING_BASE + ADC_STORE_RING_SIZE - 1u),
             (errors == 0u) ? "PASS" : "FAIL", (unsigned long)errors, (unsigned long)ms);
    return pdFALSE;
}

static const CLI_Command_Definition_t AdcStoreCommand =
{
    "ADC:STORE",
    "\r\nADC:STORE [FREEZE|REARM|REG [n]] :\r\n ADC store status and ring check; freeze or resume copying; REG prints the newest n regulation samples.\r\n",
    prvAdcStoreCommand,
    -1
};

static const CLI_Command_Definition_t SdramTestCommand =
{
    "SDRAM:TEST",
    "\r\nSDRAM:TEST :\r\n Pattern-test the 7.5 MB ADC store ring of the SDRAM (destroys the stored history).\r\n",
    prvSdramTestCommand,
    0
};

void vRegisterAdcStore_CLICommands(void)
{
    FreeRTOS_CLIRegisterCommand(&AdcStoreCommand);
    FreeRTOS_CLIRegisterCommand(&SdramTestCommand);
}
