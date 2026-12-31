/*
 * regulator.h
 *
 * Ties controller.h (the PI + feedforward control law) to the actual hardware
 * for the synchronous buck power supply: reads the DC link voltage (ADC0) and
 * the regulated output voltage (ADC1), runs the buck_controller_t voltage loop,
 * and applies the resulting duty cycle to PWM1 (pwm.h, HRTIM Timer A).
 *
 * PWM_Init()/PWM_Start() (pwm.h) and init_SPI() (ADC.h) must already have run
 * before Regulator_Update() is called.
 *
 * SETPOINT SOURCE:
 *   Two things can drive the output-voltage setpoint, and exactly one of them
 *   owns it at a time:
 *     - the static setpoint CM4 publishes in SHARED.vout_setpoint, applied by
 *       Regulator_ApplyConfig() at 100 Hz. This is the default.
 *     - the setpoint function generator (waveform.h), evaluated by
 *       Regulator_OnAdcSample() once per control-loop iteration. It takes over as
 *       soon as CM4 selects a non-zero SHARED.waveform_mode, and while it runs
 *       Regulator_ApplyConfig() stops writing the setpoint. Each point is
 *       generated at the END of the previous iteration, once the duty cycle has
 *       been applied, so the generator stays out of the ADC-to-PWM path; the
 *       first point is primed by Regulator_Enable().
 *   Either way the reference in force is published in SHARED.vout_setpoint_active.
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#ifndef REGULATOR_H_
#define REGULATOR_H_

#include "adc_store.h"

/* Configures the controller gains/limits/setpoint. Call once, after PWM_Init(). */
void Regulator_Init(void);

/* Changes the regulated output voltage setpoint, in Volts. Has no lasting effect
 * while the function generator is running - it owns the setpoint then. */
void Regulator_SetSetpoint(float vout_setpoint);

/* Changes the gains at runtime (e.g. from a tuning/CLI interface), instead of
 * only the REGULATOR_KP/REGULATOR_KI/REGULATOR_FEEDFORWARD_GAIN values
 * Regulator_Init() starts with. feedforward_gain scales the feedforward duty
 * term, duty_ff = gain * Vout_ref / Vin: 1.0 applies the full ideal buck duty
 * open-loop, 0.0 disables the feedforward and leaves a pure PI loop. It is the
 * one value sanitized here - NaN and negatives are treated as 0 and it is capped
 * at REGULATOR_FEEDFORWARD_GAIN_MAX. */
void Regulator_SetGains(float kp, float ki, float feedforward_gain);

/* Sets the control-loop sample period ts (seconds) used by the PI integrator.
 * Normally managed automatically by Regulator_ApplyConfig() from the ADC/PWM
 * divider and the CM4-set regulation multiplier M. */
void Regulator_SetPeriod(float ts);

/* Housekeeping: pull the CM4-commanded configuration (setpoint, PI gains, the
 * feedforward gain, the regulation multiplier M and the waveform parameters)
 * from shared memory and apply it to the controller, recompute the loop sample
 * period Ts = M*N/F_PWM,
 * and publish it back (SHARED.regulator_ts). Call periodically from a slow task
 * (~100 Hz) - it does all the floating-point/shared-memory work so the fast ADC
 * ISR does not, including converting the waveform frequency and starting phase
 * into the fixed-point increments the control loop consumes. */
void Regulator_ApplyConfig(void);

/* Enables/disables the closed voltage loop AND the buck outputs with it.
 * Enabling clears the controller's integrator state, restarts the waveform
 * generator from its configured starting phase, commands the narrowest legal
 * pulse, and only then lets the power stage switch. Disabling stops the loop and
 * turns the outputs off, so the power stage stops rather than freezing at its
 * last commanded duty. The ADC keeps sampling either way - it is started by
 * PWM_Start() and never gated on the regulator. Thread context only - enabling
 * evaluates the generator once to prime the first reference, which is only safe
 * while the loop is still stopped. */
void Regulator_Enable(void);
void Regulator_Disable(void);
/* Non-zero while the closed loop is running. */
int  Regulator_IsEnabled(void);
/* Enable or disable the loop to match SHARED.regulator_enable, and publish the
 * result in SHARED.regulator_status. Thread context, housekeeping poll. A stop
 * normally comes earlier, from the stop interrupt (HSEM1_IRQHandler). */
void Regulator_FollowEnable(void);

/* Call at 1 kHz from the HAL tick interrupt. Checks that the ADC readings
 * continue. If they stop while the loop runs, it stops the loop, turns the
 * outputs off and sets SHARED.adc_readings_lost. The loop starts again only
 * after CM4 set regulator_enable to 0 and to 1 again.
 * It does the same (SHARED.cm4_lost) if SHARED.cm4_heartbeat stops for
 * SHARED_HEARTBEAT_TIMEOUT_MS, and (SHARED.signal_mismatch) if V_PS does not
 * agree with duty * V_DC_LINK (signal_check.h). */
void Regulator_OnTick(void);

/* Runs one iteration of the voltage loop on the vin and vout that
 * Regulator_OnAdcSample() measured, and updates PWM1's duty cycle. Called only by
 * Regulator_OnAdcSample(); a no-op while disabled. */
void Regulator_Update(void);

/* Call once per completed ADC sample (from the ADC DMA-complete ISR). Measures
 * vin and vout, runs Regulator_Update() every M samples (M is maintained by
 * Regulator_ApplyConfig()), then publishes the values. vin and vout go to CM4 for
 * each sample, also while disabled; the loop values only on a regulation sample.
 * Writes the loop values to *out (the ADC store row of this sample). */
void Regulator_OnAdcSample(volatile loop_values_t *out);

#endif /* REGULATOR_H_ */
