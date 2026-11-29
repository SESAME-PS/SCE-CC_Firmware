/*
 * ADC.h
 *
 * Reading ADC readings from shared memory
 * 
 * Created: 29/8/2021 2:47:36 PM
 *  Author: Sofian.jafar
 */ 

#include "ADC.h"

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

    // compensate offset and gain
    validValue = (validValue - REGS.byName.ADC_OFFSET[channel]) * REGS.byName.ADC_GAIN[channel];
	
    return validValue;
}

float read_I_ps(void)   {return (read_ADC(PARS.byName.I_PS_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_I_PS_scale);}
float read_V_ps(void)   {return (read_ADC(PARS.byName.V_PS_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_V_PS_scale);}
float read_I_GUN(void)   {return (read_ADC(PARS.byName.I_GUN_ADC_CH,   PARS.byName.ADC_AVERAGE_SAMPLES) * ADC_I_GUN_scale);}

//void calibrate_ADC(void)
//{
//    float measureSum;
//    float measurement;
//
//    // reset calibration factors
//    memset(REGS.byName.ADC_OFFSET, 0, sizeof(REGS.byName.ADC_OFFSET));
//
//    for (uint32_t i = 0; i < ADC_CHANNELS; i++)
//    {
//        REGS.byName.ADC_GAIN[i] = 1;
//    }
//
//    // switch ADC inputs to calibration inputs
//    set_pin(LED_G_GPIO_Port, ADC_CAL, true);
//
//    /*** calibrate offset ***/
//    // set ADC to GND
//    set_pin(LED_G_GPIO_Port, ADC_3V_GND, false);
//
//    vTaskDelay(portTICK_PERIOD_MS * 100);
//
//    for (uint32_t i = 0; i < ADC_CHANNELS; i++)
//    {
//        measureSum = 0;
//		for (uint32_t j = 0; j < ADC_CALIBRATION_READINGS; j++)
//        {
//            measureSum += read_ADC(i, 400);
//        }
//        measurement = measureSum / ADC_CALIBRATION_READINGS;
//
//        REGS.byName.ADC_OFFSET[i] = measurement;
//    }
//
//    /*** calibrate gain ***/
//    // set ADC to 3.0V
//    set_pin(LED_G_GPIO_Port, ADC_3V_GND, true);
//
//    vTaskDelay(portTICK_PERIOD_MS * 100);
//
//    for (uint32_t i = 0; i < ADC_CHANNELS; i++)
//    {
//        measureSum = 0;
//		for (uint32_t j = 0; j < ADC_CALIBRATION_READINGS; j++)
//        {
//            measureSum += read_ADC(i, 400);
//        }
//        measurement = measureSum / ADC_CALIBRATION_READINGS;
//
//        REGS.byName.ADC_GAIN[i] = ADC_CALIBRATION_REFERENCE / measurement;
//    }
//
//    // switch ADC inputs back to normal
//    // set ADC to GND
//    set_pin(LED_G_GPIO_Port, ADC_3V_GND, false);
//    set_pin(LED_G_GPIO_Port, ADC_CAL, false);
//}

// copy the calibration registers to parameters
void copy_calibration(void)
{
    memcpy(PARS.byName.ADC_OFFSET, REGS.byName.ADC_OFFSET, sizeof(PARS.byName.ADC_OFFSET));
    memcpy(PARS.byName.ADC_GAIN, REGS.byName.ADC_GAIN, sizeof(PARS.byName.ADC_GAIN));
}
