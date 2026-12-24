/*
 * adc_stream.c
 *
 * The ADC store as source 1 of the datastream stream: each row of the store
 * is one frame of 16 channels (decision D12).
 * Spec: Documents_Tools/specs/Pending/udp_streaming/udp_streaming.md, section 6.
 *
 *   channels 0..7    ADC0..ADC7   I32 raw counts; scale and offset give the volts of read_ADC()
 *   channels 8..14   VIN, VOUT, VOUT_REF, P, I, FF, DUTY   F32 loop values
 *   channel  15      FLAGS        U32 ROW_FLAG_* and the setpoint source
 *
 * - Data: the stream task reads the rows from the live ring of the store in
 *   AXI SRAM (adc_store.h, 8 blocks, 41.7 ms), never from the SDRAM ring. CM4
 *   reads of the SDRAM delayed the ADC interrupt by up to about 1.3 us (spec,
 *   T16, F-S4); AXI SRAM has no FMC wait states. The task may be up to about
 *   36 ms late before it loses rows (D16); lost rows are a gap for the host.
 *   The library keeps no copy. A row is a frame.
 * - Wake: CM7 releases HSEM 2 after each block copy (every 5.2 ms at 48 kHz). The
 *   CM4 HSEM interrupt then wakes the stream task, but only while a host
 *   subscribes.
 * - Descriptor: the ADC scale and offset are checked at each read and before
 *   each DESCRIBE; a change (range, calibration, parameter Load) is marked in
 *   the data packets.
 *
 * This file only reads the store. It does not change adc_store.h.
 */

#include "adc_stream.h"

#include <stdint.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "main.h"

#include "ADC.h"
#include "adc_store.h"
#include "application_config.h"
#include "dsStream.h"
#include "parameters.h"
#include "shared_data.h"

#if (DS_STREAM_ENABLE == 1)

/* The project builds with -O0; this file is on the stream path (decision D13). */
#if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC optimize ("O2")
#endif

#define HSEM_ADC_MASK       (1u << HSEM_ID_ADC_BLOCK)
#define STREAM_CHANNELS     16u

/* HSEM 2 interrupt: below the FreeRTOS syscall limit, so it can notify a task. */
#define ADC_STREAM_HSEM_IRQ_PRIORITY    (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY + 1)

_Static_assert(sizeof(adc_row_t) == STREAM_CHANNELS * 4u, "one row is one frame of 16 words");

static ds_stream_channel_t m_channel[STREAM_CHANNELS] = {
    { "ADC0", "V", DS_ST_I32, 0.0f, 0.0f }, { "ADC1", "V", DS_ST_I32, 0.0f, 0.0f },
    { "ADC2", "V", DS_ST_I32, 0.0f, 0.0f }, { "ADC3", "V", DS_ST_I32, 0.0f, 0.0f },
    { "ADC4", "V", DS_ST_I32, 0.0f, 0.0f }, { "ADC5", "V", DS_ST_I32, 0.0f, 0.0f },
    { "ADC6", "V", DS_ST_I32, 0.0f, 0.0f }, { "ADC7", "V", DS_ST_I32, 0.0f, 0.0f },
    { "VIN",      "V", DS_ST_F32, 1.0f, 0.0f },     /* filtered DC link voltage */
    { "VOUT",     "V", DS_ST_F32, 1.0f, 0.0f },     /* filtered output voltage */
    { "VOUT_REF", "V", DS_ST_F32, 1.0f, 0.0f },     /* setpoint */
    { "P",        "",  DS_ST_F32, 1.0f, 0.0f },     /* duty terms */
    { "I",        "",  DS_ST_F32, 1.0f, 0.0f },
    { "FF",       "",  DS_ST_F32, 1.0f, 0.0f },
    { "DUTY",     "",  DS_ST_F32, 1.0f, 0.0f },
    { "FLAGS",    "",  DS_ST_U32, 1.0f, 0.0f },     /* ROW_FLAG_*, setpoint source in bits 8..11 */
};

static int m_handle = -1;

/* Diagnostics (read over SWD): rows given to the stream. */
volatile uint32_t adc_stream_rows;

/* ADC scale and offset from the live values of read_ADC():
 * volts = (counts * volts_per_lsb - ADC_OFFSET) * ADC_GAIN. Also the rate and
 * the state of the store. A change is marked in the next data packet. */
static void update_descriptor(ds_stream_source_t *src)
{
    bool changed = false;
    uint32_t ch;

    for (ch = 0; ch < ADC_STORE_CHANNELS; ch++)
    {
        const float gain = PARS.byName.ADC_GAIN[ch];
        const float scale = ADC_volts_per_lsb(ch) * gain;
        const float offset = -PARS.byName.ADC_OFFSET[ch] * gain;
        if ((scale != m_channel[ch].scale) || (offset != m_channel[ch].offset))
        {
            m_channel[ch].scale = scale;
            m_channel[ch].offset = offset;
            changed = true;
        }
    }
    if ((SHARED.adc_frequency > 0.0f) && (SHARED.adc_frequency != src->rate_hz))
    {
        src->rate_hz = SHARED.adc_frequency;
        changed = true;
    }
    if (changed)
    {
        dsStreamDescriptorChanged(m_handle);
    }
    // The live ring is written also while the store is frozen (D16): the
    // stream source is RUNNING once the store has started.
    dsStreamSetState(m_handle, (ADC_STORE.ctrl.state == adc_store_state_STOPPED) ? DS_SRC_STOPPED : DS_SRC_RUNNING);
}

/* Readings since boot as a 64-bit count (ctrl.live_count wraps after 2^32
 * readings, 24.8 hours at 48 kHz). Called only from the stream task, at each
 * read and DESCRIBE; a pause of more than 24.8 hours between two calls only
 * shifts the index of a new stream. */
static uint64_t live_count64(void)
{
    static uint64_t high;
    static uint32_t last;
    const uint32_t count = ADC_STORE.ctrl.live_count;

    if (count < last)
    {
        high += 1ull << 32;
    }
    last = count;
    return high | count;
}

/* Oldest reading that the stream may read when `count` readings are published:
 * one block before the oldest row of the live ring, because CM7 writes the next
 * block meanwhile. */
static uint64_t oldest_readable(uint64_t count)
{
    const uint64_t span = ADC_STORE_LIVE_ROWS - ADC_STORE_READINGS;   /* 1750 rows, 36 ms at 48 kHz */
    return (count > span) ? (count - span) : 0u;
}

/* Read callback (stream task). Reading n is in the live ring at
 * live[(n / 250) % ADC_STORE_LIVE_BLOCKS].row[n % 250] (adc_store.h, CM7 ADC.c).
 * The stream never reads the SDRAM ring (D15). It reads from oldest_readable()
 * up to the reading before the newest one (the loop values of the newest row
 * can still be old). After the copy it checks again that CM7 has not come
 * near the copied rows; if it has, the rows are not used, and the next read
 * starts later (the library counts the rows between as gap_frames). The read
 * does not depend on the store state: the stream continues during a store
 * freeze (D16). */
static uint32_t adc_read(void *ctx, uint64_t index, void *dst, uint32_t max_frames, uint64_t *first)
{
    adc_row_t *out = (adc_row_t *)dst;
    const uint64_t count = live_count64();
    const uint64_t end = (count > 0u) ? (count - 1u) : 0u;     /* exclude the newest reading */
    uint64_t start, pos;
    uint32_t n, done = 0u;

    update_descriptor((ds_stream_source_t *)ctx);
    start = oldest_readable(count);
    if (index > start)
    {
        start = index;
    }
    if (start >= end)
    {
        return 0u;                          /* no new reading yet */
    }
    n = (end - start > max_frames) ? max_frames : (uint32_t)(end - start);

    // Copy, one part for each block of the live ring (each block has a header).
    for (pos = start; done < n; )
    {
        const uint32_t blk = (uint32_t)((pos / ADC_STORE_READINGS) % ADC_STORE_LIVE_BLOCKS);
        const uint32_t row = (uint32_t)(pos % ADC_STORE_READINGS);
        uint32_t take = ADC_STORE_READINGS - row;
        if (take > n - done)
        {
            take = n - done;
        }
        memcpy(&out[done], (const void *)&ADC_STORE.live[blk].row[row], take * sizeof(adc_row_t));
        done += take;
        pos += take;
    }

    // CM7 writes reading k into the row of reading k - ADC_STORE_LIVE_ROWS. The
    // copy is valid if the oldest copied reading is still readable now.
    if (start < oldest_readable(live_count64()))
    {
        return 0u;
    }
    adc_stream_rows += n;
    *first = start;
    return n;
}

/* Index after the newest readable reading: a new stream starts there. The
 * library also calls it before a DESCRIBE reply: the descriptor is updated here too. */
static uint64_t adc_newest(void *ctx)
{
    const uint64_t count = live_count64();
    update_descriptor((ds_stream_source_t *)ctx);
    return (count > 0u) ? (count - 1u) : 0u;
}

static ds_stream_source_t m_source = {
    ADC_STREAM_SOURCE_ID, "ADC", STREAM_CHANNELS, 48000.0f, m_channel, adc_read, adc_newest, &m_source
};

/* CM7 released HSEM 2: a block is complete. Wake the stream task while a host subscribes. */
void HSEM2_IRQHandler(void)
{
    const uint32_t mask = HSEM->C2MISR;
    BaseType_t woken = pdFALSE;

    HSEM->C2ICR = mask;
    if (((mask & HSEM_ADC_MASK) != 0u) && dsStreamIsActive(m_handle))
    {
        dsStreamDataReadyFromISR(&woken);
    }
    portYIELD_FROM_ISR(woken);
}

void adc_stream_init(void)
{
    m_handle = dsStreamRegisterSource(&m_source);

    // HSEM 2 free event on the CM4 interrupt line (C2). The clock is on since boot.
    HSEM->C2ICR = HSEM_ADC_MASK;
    HSEM->C2IER |= HSEM_ADC_MASK;
    HAL_NVIC_SetPriority(HSEM2_IRQn, ADC_STREAM_HSEM_IRQ_PRIORITY, 0);
    HAL_NVIC_EnableIRQ(HSEM2_IRQn);
}

#else /* DS_STREAM_ENABLE */

void adc_stream_init(void)
{
}

#endif /* DS_STREAM_ENABLE */
