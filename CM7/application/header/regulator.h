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

/* Enables/disables the closed voltage loop. Disabling leaves PWM1 at its last
 * commanded duty cycle; enabling clears the controller's integrator state. */
void Regulator_Enable(void);
void Regulator_Disable(void);

/* Runs one iteration of the voltage loop and updates PWM1's duty cycle. Must be
 * called periodically at REGULATOR_UPDATE_PERIOD_S; a no-op while disabled. */
void Regulator_Update(void);

#endif /* REGULATOR_H_ */
