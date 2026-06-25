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

#include "dsregisters.h"
#include "dsparameters.h"

/* set SEMAPHORE 1 as the semaphore for ADC readings 
   must match definition in CM4 */
#ifndef HSEM_ADC
#define HSEM_ADC (1U) /* HW semaphore 1*/
#endif

// Scaling factors for various measurements
volatile float    ADC_I_PS_scale, ADC_V_PS_scale;
volatile float    ADC_I_GUN_scale;

/* Shared memoey between CM4 and CM7 for ADC data, these must match */
static volatile uint16_t buff_index                                 __attribute__( ( section( ".adc_data" ), aligned( 16 ) ) ) = 0;
static volatile int32_t ADC_buff[ADC_BUFFER_LENGTH][ADC_CHANNELS]   __attribute__( ( section( ".adc_data" ), aligned( 32 ) ) );

void init_ADC(void)
{
    // calculate final value for scaling each defined ADC channel 
    ADC_I_PS_scale = PARS.byName.I_PS_MAX / ADC_SCALE_REFERENCE_10V;
    ADC_V_PS_scale = PARS.byName.V_PS_MAX / ADC_SCALE_REFERENCE_10V;
}

void copy_ADC_sample(uint16_t * address)
{
    // Take the semaphore for accessing buff_index
    while (HAL_HSEM_FastTake(HSEM_ADC) == 1){}
    int32_t buff_end = buff_index - 1;
    // Release the semaphore
    HAL_HSEM_Release(HSEM_ADC, 0);

	if (buff_end < 0 )
    {
        buff_end = ADC_BUFFER_LENGTH - 1;
    }
    
    memcpy(address, (void *)ADC_buff[buff_end], ADC_TOTAL_SAMPLE_LENGTH);
}

float read_ADC(uint32_t channel, uint32_t average_samples)
{
    float       validValue      = 0;
    float       sum             = 0;
    float       average         = 0;
    
    // Take the semaphore for accessing buff_index
    while (HAL_HSEM_FastTake(HSEM_ADC) == 1){}
    int32_t     buff_end        = buff_index - 1;
    
    // Release the semaphore
    HAL_HSEM_Release(HSEM_ADC, 0);
    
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

    validValue = (average * ADC_BIT_RESOLUTION) ;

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
