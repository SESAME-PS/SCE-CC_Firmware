/*
 * pwm.h
 *
 * Application-level control of the HRTIM PWM output (Timer A, channels TA1/TA2).
 * MX_HRTIM_Init() (hrtim.c) must have already configured the peripheral before
 * PWM_Init() is called.
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#ifndef PWM_H_
#define PWM_H_

#include "main.h"

/* Reads back the configured Timer A period and derives the center value used
 * by PWM1_SetDutyCycle(). Call once after MX_HRTIM_Init(). */
void PWM_Init(void);

/* Starts the Timer A waveform outputs (TA1/TA2) and the Timer A counter. */
void PWM_Start(void);

/* Sets the center-aligned duty cycle (0.0-1.0) on Timer A outputs TA1/TA2.
 * Clamped internally to [0.05, 0.95]. */
void PWM1_SetDutyCycle(float dutyCycle);

#endif /* PWM_H_ */
