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
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#ifndef REGULATOR_H_
#define REGULATOR_H_

/* Configures the controller gains/limits/setpoint. Call once, after PWM_Init(). */
void Regulator_Init(void);

/* Changes the regulated output voltage setpoint, in Volts */
void Regulator_SetSetpoint(float vout_setpoint);

/* Changes the PI gains at runtime (e.g. from a tuning/CLI interface), instead
 * of only the REGULATOR_KP/REGULATOR_KI values Regulator_Init() starts with */
void Regulator_SetGains(float kp, float ki);

/* Sets the control-loop sample period ts (seconds) used by the PI integrator.
 * Normally managed automatically by Regulator_ApplyConfig() from the ADC/PWM
 * divider and the CM4-set regulation multiplier M. */
void Regulator_SetPeriod(float ts);

/* Housekeeping: pull the CM4-commanded configuration (setpoint, PI gains and the
 * regulation multiplier M) from shared memory and apply it to the controller,
 * recompute the loop sample period Ts = M*N/F_PWM, and publish it back
 * (SHARED.regulator_ts). Call periodically from a slow task (~100 Hz) - it does
 * all the floating-point/shared-memory work so the fast ADC ISR does not. */
void Regulator_ApplyConfig(void);

/* Enables/disables the closed voltage loop. Disabling leaves PWM1 at its last
 * commanded duty cycle; enabling clears the controller's integrator state. */
void Regulator_Enable(void);
void Regulator_Disable(void);

/* Runs one iteration of the voltage loop and updates PWM1's duty cycle. Normally
 * driven by Regulator_OnAdcSample(); a no-op while disabled. */
void Regulator_Update(void);

/* Call once per completed ADC sample (from the ADC DMA-complete ISR). Counts
 * samples and runs Regulator_Update() every M samples, where M is maintained by
 * Regulator_ApplyConfig(). Does no floating-point or shared-memory work itself.
 * A no-op while disabled. */
void Regulator_OnAdcSample(void);

#endif /* REGULATOR_H_ */
