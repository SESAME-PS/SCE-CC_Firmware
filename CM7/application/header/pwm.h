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
/* The same, from an interrupt: one register write, with no HAL lock. */
void PWM_DisableOutputsFromIsr(void);
/* Stop / restart the ADC CONVST output (TB2). Timer B keeps counting, so the
 * pulse stays phase-locked to the PWM when it resumes. Used to halt conversions
 * while the AD7606C is reconfigured. */
void PWM_StopConvst(void);
void PWM_StartConvst(void);

/* Sets the center-aligned duty cycle (0.0-1.0) on Timer A outputs TA1/TA2.
 *
 * The duty is a REAL number, not a whole number of counter ticks: the duty
 * modulator varies the applied duty from one PWM period to the next so that
 * their average is what was asked for, which is what lets the voltage loop
 * settle instead of hunting between two adjacent tick values. See
 * duty_modulator.h.
 *
 * Clamped internally to [PWM_DUTY_MIN, PWM_DUTY_MAX], with the modulator's
 * excursion reserved at each end, so the limits bound every individual pulse and
 * not merely their average.
 *
 * May be called at any point in the PWM period, from any context. */
void PWM1_SetDutyCycle(float dutyCycle);

/* Clears the modulator's residues, so a restart does not inherit the previous
 * run's state, and restarts the underrun accounting. Call alongside the
 * controller reset when the regulator is enabled. */
void PWM_ResetModulator(void);

/* Underrun accounting. Call once per control-loop iteration, passing the
 * regulation divider M in force; returns the running count of PWM periods the
 * modulator did not get to service since the last PWM_ResetModulator().
 *
 * A missed period costs a fraction of a duty quantum and does not accumulate, so
 * nothing observable happens until many are missed - which is exactly why it is
 * counted. Without this, a future change that lengthens a critical section or
 * adds interrupt work would erode the resolution the modulator provides with no
 * symptom to trace it by. */
uint32_t PWM_CheckModulatorProgress(uint32_t regulation_divider);

#endif /* PWM_H_ */
