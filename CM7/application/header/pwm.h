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

/* Starts both counters and the ADC CONVST output (TB2/PA8) - but NOT the buck
 * outputs, which stay inactive until PWM_EnableOutputs(). Sampling therefore
 * runs before the power stage does, so the control loop has fresh measurements
 * the moment it starts. */
void PWM_Start(void);

/* Enables and disables the buck outputs (TA1/TA2). The regulator owns these:
 * enabling the loop enables the outputs, disabling it turns them off, so "off"
 * means the power stage has stopped rather than frozen at its last duty.
 * Disabled, both outputs sit at their inactive level - both switches off - while
 * the counters and the ADC keep running. */
void PWM_EnableOutputs(void);
void PWM_DisableOutputs(void);

/* Sets the center-aligned duty cycle (0.0-1.0) on Timer A outputs TA1/TA2.
 * Clamped internally to [PWM_DUTY_MIN, PWM_DUTY_MAX]. */
void PWM1_SetDutyCycle(float dutyCycle);

#endif /* PWM_H_ */
