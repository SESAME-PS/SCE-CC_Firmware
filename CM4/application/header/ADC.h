/*
 * ADC.h
 *
 * Reading ADC readings from shared memory
 * 
 * Created: 29/8/2021 2:47:36 PM
 *  Author: Sofian.jafar
 */ 


#ifndef ADC_H_
#define ADC_H_

#include <stdbool.h>

#include "main.h"
#include "tim.h"

// Scaling factors for various measurements
extern volatile float    ADC_I_PS_scale, ADC_V_PS_scale;
extern volatile float    ADC_I_GUN_scale;

void  init_ADC(void);

void  copy_ADC_sample(uint16_t * address);

float read_ADC(uint32_t channel, uint32_t average_samples);

/* Volts per count of a decoded ADC_buff sample on `channel`, for the range the
 * chip is actually running that channel at. A table lookup; the table is
 * rebuilt by ADC_RefreshScaling(). */
float ADC_volts_per_lsb(uint32_t channel);

/* Rebuild the scale table if CM7 has finished a configuration pass since the
 * last call (adc_config_count changed). Cheap when nothing changed - one
 * compare. Called from the supervisor's 100 Hz poll. */
void  ADC_RefreshScaling(void);

/* Mean raw decoded count per channel over `windows` passes of the sample ring,
 * one ring time apart (ADC_ring_ms()); the first pass is taken at once. Before
 * the firmware calibration. Blocking; task context. */
void  ADC_mean_counts(float *out, uint32_t windows);   /* out: ADC_CHANNELS floats */

/* Milliseconds for CM7 to refill the whole sample ring at the achieved ADC
 * rate - how long to wait for the ring to hold only fresh samples. Only
 * meaningful when ADC_rate_ok(). */
uint32_t ADC_ring_ms(void);

/* True when the achieved ADC rate is high enough to calibrate at
 * (ADC_CAL_MIN_RATE_HZ). */
bool  ADC_rate_ok(void);

float read_I_FIL(void);
float read_V_FIL(void);
float read_I_HV(void);
float read_V_HV(void);
float read_I_GUN(void);


#endif /* ADC_H_ */
