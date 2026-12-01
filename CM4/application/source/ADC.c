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

/* HSEM 1 used to guard buff_index here and on CM7. Removed - see ADC_data.h for
 * why it excluded nothing. HSEM 0 is still used for the CM4/CM7 boot handshake
 * in main.c and is unaffected. */

// Scaling factors for various measurements
volatile float    ADC_I_PS_scale, ADC_V_PS_scale;
volatile float    ADC_I_GUN_scale;

/* buff_index and ADC_buff (the CM4<->CM7 shared ADC buffer) are defined in the
   common header so both cores use one identical definition, see ADC_data.h. */
#include "ADC_data.h"

void init_ADC(void)
{
    // calculate final value for scaling each defined ADC channel 
    ADC_I_PS_scale = PARS.byName.I_PS_MAX / ADC_SCALE_REFERENCE_10V;
    ADC_V_PS_scale = PARS.byName.V_PS_MAX / ADC_SCALE_REFERENCE_10V;
}

void copy_ADC_sample(uint16_t * address)
{
    // No lock. buff_index is written only by CM7 and is a naturally aligned
    // 16-bit object, so this read is single-copy atomic - see ADC_data.h. The
    // semaphore that used to be here cost CM7's ADC interrupt up to 60 us of
    // spinning and excluded nothing.
    int32_t buff_end = buff_index - 1;

	if (buff_end < 0 )
    {
        buff_end = ADC_BUFFER_LENGTH - 1;
    }
    
    memcpy(address, (void *)ADC_buff[buff_end], ADC_TOTAL_SAMPLE_LENGTH);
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
    
    // No lock - see copy_ADC_sample() above and ADC_data.h. Note this only ever
    // made the index read consistent; the ADC_buff reads below were always
    // outside it, so nothing about the sample data changes here.
    int32_t     buff_end        = buff_index - 1;

    if (buff_end < 0 )
    {
        buff_end = ADC_BUFFER_LENGTH - 1;
    }

    for(int i = 0; i < average_samples; i++)
    {
        if ((buff_end - i) < 0)
        {
            buff_end = ADC_BUFFER_LENGTH - 1 + i;
        }
        sum += (float) ADC_buff[buff_end - i][channel];
    }
    
    average = sum / ((float) average_samples);

    validValue = average * ADC_volts_per_lsb(channel);

    // compensate offset and gain (firmware fine calibration, from parameters)
    validValue = (validValue - PARS.byName.ADC_OFFSET[channel]) * PARS.byName.ADC_GAIN[channel];
	
    return validValue;
}

float read_I_ps(void)   {return (read_ADC(PARS.byName.I_PS_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_I_PS_scale);}
float read_V_ps(void)   {return (read_ADC(PARS.byName.V_PS_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_V_PS_scale);}
float read_I_GUN(void)   {return (read_ADC(PARS.byName.I_GUN_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_I_GUN_scale);}
/*
 * Measurement helpers for the calibration (adc_cal.c). They read the shared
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
    // Time for CM7 to refill the whole ring at the achieved sample rate. No
    // clamp: a wait shorter than the real refill would mix stale samples into
    // the next measurement. Callers check ADC_rate_ok() first; this only guards
    // the divide.
    float f_adc = SHARED.adc_frequency;
    if (f_adc < 1.0f)
    {
        f_adc = 1.0f;
    }
    return (uint32_t)ceilf(1000.0f * (float)ADC_BUFFER_LENGTH / f_adc) + 2u;
}

/*
 * Mean decoded count per channel over `windows` passes of the whole ring, one
 * ring time apart so no sample is counted twice. Sums in int64_t: exact, and
 * cheap on the CM4 - a 64-bit add is two instructions (ADDS/ADC) - whereas the
 * FPU is single precision only, and summing in double made every pass a burst
 * of software-emulated arithmetic. A decoded sample is at most 2^17 in
 * magnitude, so the sum cannot overflow before 2^46 samples, about 46 years of
 * windows at 48 kHz: no limit on ADC_BUFFER_LENGTH or `windows` in practice.
 * CM7 keeps writing while the ring is read; a row from either side of the
 * write index is still a valid sample of the same input, which is all a mean
 * needs. Blocking: call from a task.
 */
void ADC_mean_counts(float *out, uint32_t windows)
{
    int64_t total[ADC_CHANNELS] = { 0 };
    const TickType_t gap = pdMS_TO_TICKS(ADC_ring_ms());

    // One pass of the whole ring per window, a ring time apart (none before
    // the first: the caller has already waited for fresh samples).
    for (uint32_t w = 0; w < windows; w++)
    {
        if (w > 0u)
        {
            vTaskDelay(gap);
        }

        for (uint32_t row = 0; row < ADC_BUFFER_LENGTH; row++)
        {
            for (uint32_t ch = 0; ch < ADC_CHANNELS; ch++)
            {
                total[ch] += ADC_buff[row][ch];
            }
        }
    }

    // Divide in double: a total past 2^24 does not fit a float's mantissa.
    // Eight divides, so the software emulation costs nothing here.
    const double n = (double)windows * (double)ADC_BUFFER_LENGTH;
    for (uint32_t ch = 0; ch < ADC_CHANNELS; ch++)
    {
        out[ch] = (float)((double)total[ch] / n);
    }
}
