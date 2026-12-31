/*
 * ADC.h
 *
 * Reading ADC readings from shared memory
 * 
 * Created: 29/8/2021 2:47:36 PM
 *  Author: Sofian.jafar
 */ 

#include "ADC.h"

#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <string.h>

#include "ADC.h"

#include "application_config.h"
#include "parameters.h"
#include "registers.h"

#include "dsRegisters.h"
#include "dsParameters.h"
#include "shared_data.h"
#include "ad7606c_settings.h"
#include "adc_store.h"

_Static_assert(ADC_CHANNELS == ADC_STORE_CHANNELS, "ADC_STORE_CHANNELS must match ADC_CHANNELS");

// Scaling factors for various measurements
volatile float    ADC_I_PS_scale, ADC_V_PS_scale;
volatile float    ADC_I_GUN_scale;

/* Live ADC history: the live ring of the ADC store (adc_store.h), ADC_STORE_LIVE_ROWS
 * readings, read with adc_live_row(). CM7 writes the counts of each row, then
 * publishes live_pos. These readers use only the newest ADC_STORE_READER_ROWS
 * (500) readings, as before the ring had 8 blocks (spec udp_streaming, D16).
 * Newest complete row. Clamped: CM4 may read before CM7 has started the store
 * (the area is cleared at boot, so that reads as row 0, all zeros). */
static uint32_t newest_row(void)
{
    const uint32_t pos = ADC_STORE.ctrl.live_pos;
    return (pos < ADC_STORE_LIVE_ROWS) ? pos : 0u;
}

void init_ADC(void)
{
    // calculate final value for scaling each defined ADC channel 
    ADC_I_PS_scale = PARS.byName.I_PS_MAX / ADC_SCALE_REFERENCE_10V;
    ADC_V_PS_scale = PARS.byName.V_PS_MAX / ADC_SCALE_REFERENCE_10V;
}

/* Orders the adc_config_count read before the reads of the data it publishes.
 * Same reasoning as ADC_PUBLISH_DMB on CM7, from the reader's side. */
#define ADC_CONSUME_DMB()  __asm volatile ("dmb 0xF" ::: "memory")

/*
 * Volts per count for each channel, for the range the chip is actually
 * converting that channel at. Computed once per CM7 configuration pass by
 * ADC_RefreshScaling(), not on every read. Starts at the chip's reset range,
 * which is what it runs until CM7 finishes its first pass.
 */
static float    m_volts_per_lsb[SHARED_ADC_CHANNELS] = {
    20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f,
    20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f, 20.0f / 262144.0f };
static uint32_t m_config_count_used = 0u;

void ADC_RefreshScaling(void)
{
    uint32_t count = SHARED.adc_config_count;

    if (count == m_config_count_used)
    {
        return;
    }

    ADC_CONSUME_DMB();

    for (uint32_t ch = 0; ch < SHARED_ADC_CHANNELS; ch++)
    {
        m_volts_per_lsb[ch] = ad7606c_volts_per_lsb(SHARED.adc_range_applied[ch]);
    }

    // If CM7 started another pass while the table was being read, the count has
    // moved on again and the next call rebuilds it from the newer ranges.
    m_config_count_used = count;
}

float ADC_volts_per_lsb(uint32_t channel)
{
    return (channel < SHARED_ADC_CHANNELS) ? m_volts_per_lsb[channel]
                                           : ad7606c_volts_per_lsb(AD7606C_RANGE_RESET);
}

float read_ADC(uint32_t channel, uint32_t average_samples)
{
    float       validValue      = 0;
    float       sum             = 0;
    float       average         = 0;
    uint32_t    row             = newest_row();

    // The newest `average_samples` readings, walking back round the ring
    // (value_check.c keeps the count within 1..ADC_STORE_READER_ROWS).
    for (uint32_t i = 0; i < average_samples; i++)
    {
        sum += (float)adc_live_row(row)->ch[channel];
        row = (row == 0u) ? (ADC_STORE_LIVE_ROWS - 1u) : (row - 1u);
    }
    
    average = sum / ((float) average_samples);

    validValue = average * ADC_volts_per_lsb(channel);

    // compensate offset and gain (firmware fine calibration, from parameters)
    validValue = (validValue - PARS.byName.ADC_OFFSET[channel]) * PARS.byName.ADC_GAIN[channel];
	
    return validValue;
}

float read_I_ps(void)
{
    // The scale from the live parameter, so a change is in force at once.
    return read_ADC(PARS.byName.I_PS_ADC_CH, PARS.byName.ADC_AVERAGE_SAMPLES) *
           (PARS.byName.I_PS_MAX / (float)ADC_SCALE_REFERENCE_10V);
}

/* Written only by the Supervisor (ADC_CheckReadings()). */
static volatile bool m_readings_ok = false;

bool ADC_readings_ok(void)
{
    return m_readings_ok;
}

bool ADC_CheckReadings(void)
{
    static uint32_t   seen  = 0u;       /* live_count at the last change */
    static TickType_t since = 0u;       /* tick of the last change (boot: 0) */
    const uint32_t    count = ADC_STORE.ctrl.live_count;
    const TickType_t  now   = xTaskGetTickCount();

    if (count != seen)
    {
        seen          = count;
        since         = now;
        m_readings_ok = true;
        return true;
    }

    // The permitted time: long before the first reading and while CM7 programs
    // the chip (it stops the conversions), else short. At a low ADC rate it is
    // at least four sample periods.
    uint32_t limit_ms = ADC_STOPPED_MS;
    if ((seen == 0u) || (SHARED.adc_config_request != SHARED.adc_config_handled))
    {
        limit_ms = ADC_FIRST_READING_MS;
    }
    else if (SHARED.adc_frequency > 0.0f)
    {
        const uint32_t periods_ms = (uint32_t)(4000.0f / SHARED.adc_frequency) + 10u;
        limit_ms = (periods_ms > limit_ms) ? periods_ms : limit_ms;
    }

    if ((now - since) >= pdMS_TO_TICKS(limit_ms))
    {
        m_readings_ok = false;
        return false;
    }
    return true;    // not stopped (yet)
}
float read_V_ps(void)   {return (read_ADC(PARS.byName.V_PS_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_V_PS_scale);}
float read_I_GUN(void)   {return (read_ADC(PARS.byName.I_GUN_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_I_GUN_scale);}
/*
 * Measurement helpers for the calibration (ana18b_cal.c). They read the shared
 * sample ring raw from the chip - before the firmware ADC_OFFSET/ADC_GAIN -
 * which is what both the AD7606C's own trims and the firmware fine calibration
 * are worked out from.
 */

bool ADC_rate_ok(void)
{
    return SHARED.adc_frequency >= ADC_CAL_MIN_RATE_HZ;
}

uint32_t ADC_ring_ms(void)
{
    // Time for CM7 to write a new reader window (ADC_STORE_READER_ROWS readings)
    // at the achieved sample rate. No clamp: a wait shorter than that would mix
    // stale samples into the next measurement. Callers check ADC_rate_ok() first; this only guards
    // the divide.
    float f_adc = SHARED.adc_frequency;
    if (f_adc < 1.0f)
    {
        f_adc = 1.0f;
    }
    return (uint32_t)ceilf(1000.0f * (float)ADC_STORE_READER_ROWS / f_adc) + 2u;
}

/*
 * Mean decoded count per channel over `windows` passes of the reader window
 * (the newest ADC_STORE_READER_ROWS readings), one window time apart so no
 * sample is counted twice. Sums in int64_t: exact, and
 * cheap on the CM4 - a 64-bit add is two instructions (ADDS/ADC) - whereas the
 * FPU is single precision only, and summing in double made every pass a burst
 * of software-emulated arithmetic. A decoded sample is at most 2^17 in
 * magnitude, so the sum cannot overflow before 2^46 samples, about 46 years of
 * windows at 48 kHz: no limit on the window or `windows` in practice.
 * CM7 keeps writing while the window is read, but the window stays far from
 * the oldest rows of the live ring, which CM7 writes next. Blocking: call
 * from a task.
 */
void ADC_mean_counts(float *out, uint32_t windows)
{
    int64_t total[ADC_CHANNELS] = { 0 };
    const TickType_t gap = pdMS_TO_TICKS(ADC_ring_ms());

    // One pass of the reader window per window, a window time apart (none
    // before the first: the caller has already waited for fresh samples).
    for (uint32_t w = 0; w < windows; w++)
    {
        if (w > 0u)
        {
            vTaskDelay(gap);
        }

        // The newest ADC_STORE_READER_ROWS readings, walking back from the newest.
        uint32_t row = newest_row();
        for (uint32_t i = 0; i < ADC_STORE_READER_ROWS; i++)
        {
            volatile const adc_row_t *live = adc_live_row(row);
            for (uint32_t ch = 0; ch < ADC_CHANNELS; ch++)
            {
                total[ch] += live->ch[ch];
            }
            row = (row == 0u) ? (ADC_STORE_LIVE_ROWS - 1u) : (row - 1u);
        }
    }

    // Divide in double: a total past 2^24 does not fit a float's mantissa.
    // Eight divides, so the software emulation costs nothing here.
    const double n = (double)windows * (double)ADC_STORE_READER_ROWS;
    for (uint32_t ch = 0; ch < ADC_CHANNELS; ch++)
    {
        out[ch] = (float)((double)total[ch] / n);
    }
}
