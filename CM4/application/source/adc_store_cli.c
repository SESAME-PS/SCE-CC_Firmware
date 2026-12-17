/*
 * adc_store_cli.c
 *
 * Console commands for the ADC sample store (Common/header/adc_store.h).
 *   ADC:STORE [FREEZE|REARM]   status and ring check; freeze or resume copying
 *   ADC:STORE OVERRUN          test only (ADC_STORE_TEST_OVERRUN): force one dropped block
 *   SDRAM:TEST                 pattern test of the 6 MB ring area (destructive)
 */

#include "adc_store_cli.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_CLI.h"

#include "adc_store.h"
#include "application_config.h"

#define COMMAND_TIMEOUT_MS  100u    /* CM7 applies a command within one block (5 ms) */
#define CM7_CYCLES_PER_US   480u    /* CM7 core clock, MHz (copy times are CM7 cycles) */

static const char *state_name(uint32_t state)
{
    switch (state)
    {
        case adc_store_state_STOPPED:   return "STOPPED";
        case adc_store_state_RUNNING:   return "RUNNING";
        case adc_store_state_FROZEN:    return "FROZEN";
        case adc_store_state_ARMED:     return "ARMED";
        case adc_store_state_TRIGGERED: return "TRIGGERED";
        default:                        return "?";
    }
}

static bool store_started(void)
{
    return ADC_STORE.ctrl.magic == ADC_STORE_CTRL_MAGIC;
}

/* Send a command to CM7 and wait until it has taken it (it clears the field). */
static bool send_command(adc_store_command_t command)
{
    ADC_STORE.ctrl.command = command;
    for (uint32_t ms = 0u; ms < COMMAND_TIMEOUT_MS; ms++)
    {
        if (ADC_STORE.ctrl.command == adc_store_command_NONE)
        {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return false;
}

/* Walk the written slots back from the newest: every header valid, sequences
 * strictly falling, first_sample = sequence x readings. Gaps (dropped or frozen
 * blocks) are counted, not failures. The slot at write_slot is being refilled,
 * so a full ring has ADC_STORE_SLOTS - 1 readable slots. */
static void check_ring(uint32_t *checked, uint32_t *bad, uint32_t *gaps,
                       uint32_t *flagged, uint32_t *overrun_newest)
{
    const uint32_t written = ADC_STORE.ctrl.blocks_written;
    const uint32_t count   = (written < ADC_STORE_SLOTS) ? written : (ADC_STORE_SLOTS - 1u);
    uint32_t slot          = ADC_STORE.ctrl.write_slot;
    uint32_t previous      = 0u;

    *checked = 0u;
    *bad     = 0u;
    *gaps    = 0u;
    *flagged = 0u;
    *overrun_newest = 0u;

    for (uint32_t i = 0u; i < count; i++)
    {
        slot = (slot == 0u) ? (ADC_STORE_SLOTS - 1u) : (slot - 1u);
        volatile const adc_block_header_t *h = &ADC_STORE_RING[slot].header;
        const uint32_t seq = h->sequence;

        const bool valid = (h->magic == ADC_STORE_BLOCK_MAGIC) && (h->version == ADC_STORE_VERSION) &&
                           (h->readings == ADC_STORE_READINGS) && (h->channels == ADC_STORE_CHANNELS) &&
                           (h->first_sample == (uint64_t)seq * ADC_STORE_READINGS) &&
                           ((i == 0u) || (seq < previous));
        if (!valid)
        {
            (*bad)++;
        }
        else
        {
            if ((i > 0u) && (seq != previous - 1u))
            {
                (*gaps)++;
            }
            // Headers that say blocks were dropped before them; the newest
            // valid header gives the drop total CM7 saw at that block.
            if (h->flags & ADC_BLOCK_FLAG_OVERRUN)
            {
                (*flagged)++;
            }
            if (i == 0u)
            {
                *overrun_newest = h->overrun_total;
            }
        }
        previous = seq;
        (*checked)++;
    }
}

/* Newest slot against the ping-pong half it was copied from (half = sequence
 * parity). Valid only while running and while CM7 is filling the other half,
 * checked around it. Returns 1 match, 0 mismatch, -1 not comparable now,
 * -2 frozen (the ping-pong has moved on; nothing to compare). */
static int compare_newest(void)
{
    if (ADC_STORE.ctrl.state == adc_store_state_FROZEN)
    {
        return -2;
    }
    if (ADC_STORE.ctrl.blocks_written == 0u)
    {
        return -1;
    }
    const uint32_t slot = (ADC_STORE.ctrl.write_slot == 0u) ? (ADC_STORE_SLOTS - 1u) : (ADC_STORE.ctrl.write_slot - 1u);
    volatile const adc_slot_t *s = &ADC_STORE_RING[slot];
    const uint32_t half = s->header.sequence & 1u;

    const uint32_t before = ADC_STORE.ctrl.live_count;
    if ((ADC_STORE.ctrl.live_pos / ADC_STORE_READINGS) == half)
    {
        return -1;
    }
    bool same = true;
    for (uint32_t r = 0u; same && (r < ADC_STORE_READINGS); r++)
    {
        for (uint32_t c = 0u; c < ADC_STORE_CHANNELS; c++)
        {
            if (s->data[r].ch[c] != ADC_STORE.pingpong[half][r].ch[c])
            {
                same = false;
                break;
            }
        }
    }
    // CM7 may have come back round to this half while comparing.
    if (((ADC_STORE.ctrl.live_count - before) >= ADC_STORE_READINGS) ||
        ((ADC_STORE.ctrl.live_pos / ADC_STORE_READINGS) == half))
    {
        return -1;
    }
    return same ? 1 : 0;
}

static BaseType_t prvAdcStoreCommand(char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(pcCommandString, 1, &len);

    if (!store_started())
    {
        snprintf(pcWriteBuffer, xWriteBufferLen, "ADC store not started\r\n");
        return pdFALSE;
    }

    // Optional FREEZE / REARM first, then the status below.
    if ((arg != NULL) && (strncmp(arg, "FREEZE", (size_t)len) == 0) && (len == 6))
    {
        (void)send_command(adc_store_command_FREEZE);
    }
    else if ((arg != NULL) && (strncmp(arg, "REARM", (size_t)len) == 0) && (len == 5))
    {
        (void)send_command(adc_store_command_REARM);
    }
#if ADC_STORE_TEST_OVERRUN
    else if ((arg != NULL) && (strncmp(arg, "OVERRUN", (size_t)len) == 0) && (len == 7))
    {
        // Make the next copy long, then wait for the dropped block and the
        // flagged header after it (about 15 ms).
        (void)send_command(adc_store_command_TEST_OVERRUN);
        vTaskDelay(pdMS_TO_TICKS(30));
    }
#endif
    else if (arg != NULL)
    {
        snprintf(pcWriteBuffer, xWriteBufferLen, "Usage: ADC:STORE [FREEZE|REARM]\r\n");
        return pdFALSE;
    }

    uint32_t checked, bad, gaps, flagged, overrun_newest;
    check_ring(&checked, &bad, &gaps, &flagged, &overrun_newest);
    const int newest = compare_newest();

    snprintf(pcWriteBuffer, xWriteBufferLen,
             "state %s  live_count %lu  live_pos %lu\r\n"
             "blocks written %lu  dropped %lu  mdma errors %lu  write_slot %lu\r\n"
             "ring: %lu headers checked, %lu bad, %lu gaps; newest slot vs ping-pong: %s\r\n"
             "overrun: %lu flagged headers, newest overrun_total %lu\r\n"
             "block copy: last %lu us, max %lu us\r\n",
             state_name(ADC_STORE.ctrl.state),
             (unsigned long)ADC_STORE.ctrl.live_count, (unsigned long)ADC_STORE.ctrl.live_pos,
             (unsigned long)ADC_STORE.ctrl.blocks_written, (unsigned long)ADC_STORE.ctrl.blocks_dropped,
             (unsigned long)ADC_STORE.ctrl.mdma_errors, (unsigned long)ADC_STORE.ctrl.write_slot,
             (unsigned long)checked, (unsigned long)bad, (unsigned long)gaps,
             (newest == 1) ? "match" : (newest == 0) ? "MISMATCH" : (newest == -2) ? "frozen" : "busy, retry",
             (unsigned long)flagged, (unsigned long)overrun_newest,
             (unsigned long)(ADC_STORE.ctrl.copy_cycles_last / CM7_CYCLES_PER_US),
             (unsigned long)(ADC_STORE.ctrl.copy_cycles_max / CM7_CYCLES_PER_US));
    return pdFALSE;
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
    const bool rearm = store_started() && (ADC_STORE.ctrl.state == adc_store_state_RUNNING);
    if (rearm)
    {
        if (!send_command(adc_store_command_FREEZE))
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
        (void)send_command(adc_store_command_REARM);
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
    "\r\nADC:STORE [FREEZE|REARM] :\r\n ADC sample store status and ring check; optionally freeze or resume copying.\r\n",
    prvAdcStoreCommand,
    -1
};

static const CLI_Command_Definition_t SdramTestCommand =
{
    "SDRAM:TEST",
    "\r\nSDRAM:TEST :\r\n Pattern-test the 6 MB ADC ring area of the SDRAM (destroys the stored history).\r\n",
    prvSdramTestCommand,
    0
};

void vRegisterAdcStore_CLICommands(void)
{
    FreeRTOS_CLIRegisterCommand(&AdcStoreCommand);
    FreeRTOS_CLIRegisterCommand(&SdramTestCommand);
}
