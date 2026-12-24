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


float read_ADC(uint32_t channel, uint32_t average_samples);

/* Volts per count of a decoded ADC store sample on `channel`, for the range the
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

/* True if the ADC readings arrive (live_count of the ADC store moves). The
 * Supervisor calls ADC_CheckReadings() at each poll; the other tasks only read
 * the result. At the boot, the first reading has ADC_FIRST_READING_MS. */
#define ADC_FIRST_READING_MS    1000u   /* boot, or while CM7 programs the chip */
#define ADC_STOPPED_MS          50u     /* longest time with no reading */
bool  ADC_CheckReadings(void);
bool  ADC_readings_ok(void);

/* The power supply current from the channel I_PS_ADC_CH, in A: 10 V at the
 * input is I_PS_MAX. The user sets the channel, as for V_PS_ADC_CH. */
float read_I_ps(void);

float read_I_FIL(void);
float read_V_FIL(void);
float read_I_HV(void);
float read_V_HV(void);
float read_I_GUN(void);


#endif /* ADC_H_ */
