/*
 * controller.h
 *
 * Voltage-mode PI controller with input-voltage feedforward for a synchronous
 * buck power stage.
 *
 * The commanded duty cycle is the sum of two terms:
 *   - a feedforward term, Kff * Vout_ref / Vin, which is the ideal steady-state
 *     duty cycle of a buck converter scaled by a tuning gain. This rejects
 *     DC-link disturbances directly, so the PI loop does not have to track them.
 *     Kff sets how much of that ideal duty is applied open-loop: 1 is the
 *     textbook value, 0 disables the feedforward entirely and leaves a pure PI
 *     loop, and values in between trade disturbance rejection against the effect
 *     of an inaccurate Vin measurement or power-stage model.
 *   - a PI trim on the output-voltage error, which corrects for load, model
 *     error and component tolerances.
 *
 * PI implementation notes (positional form):
 *   - the integral term is accumulated with trapezoidal (Tustin) integration;
 *   - anti-windup is done by dynamically clamping the integrator to the duty
 *     headroom left after the feedforward and proportional terms, so the
 *     integrator can never drive the output past [duty_min, duty_max] and never
 *     winds up while the output is saturated.
 *
 * This module is pure control math: it works only with Volts in and a duty
 * cycle out, and does not touch the ADC or the PWM (see regulator.h for that).
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#ifndef CONTROLLER_H_
#define CONTROLLER_H_

typedef struct
{
    /* Tuning -- set by controller_init(), gains changeable via controller_set_gains() */
    float kp;           // proportional gain, duty per Volt
    float ki;           // integral gain, duty per (Volt*second)
    float feedforward_gain; // feedforward scaling, dimensionless: 1 = full
                            // Vout_ref/Vin feedforward, 0 = none
    float ts;           // sample period, seconds (interval between controller_update() calls)

    /* Output duty-cycle limits -- set by controller_init() */
    float duty_min;     // [0, 1]
    float duty_max;     // [0, 1]

    /* Setpoint -- set by controller_set_setpoint() */
    float vout_ref;     // output voltage setpoint, in Volts

    /* State */
    float integrator;   // integral accumulator, in duty-cycle units
    float error_prev;   // previous error, for trapezoidal integration

    /* Last-computed terms, exposed for telemetry / debugging */
    float error;        // last error, vout_ref - vout, in Volts
    float feedforward;  // last feedforward duty term, gain already applied
    float proportional; // last proportional duty term (kp * error)
    float duty;         // last commanded duty cycle
} buck_controller_t;

/* Configures gains, sample period and duty limits, and clears all state.
 * ts is the interval, in seconds, at which controller_update() will be called. */
void controller_init(buck_controller_t *controller, float kp, float ki, float feedforward_gain,
                     float ts, float duty_min, float duty_max);

/* Changes the gains at runtime. Keeps the integrator/state intact, so the output
 * carries over smoothly (no bump) across a KP/KI change; a change in
 * feedforward_gain does step the output, and the integrator then absorbs it over
 * the next few iterations. Negative feedforward gains are meaningless here (they
 * would fight the loop) and the caller is expected to reject them. */
void controller_set_gains(buck_controller_t *controller, float kp, float ki, float feedforward_gain);

/* Changes the sample period ts (seconds) used by the trapezoidal integrator.
 * Call when the control-loop rate changes (e.g. the regulation multiplier M is
 * retuned), so the integral gain stays correct. State is kept intact. */
void controller_set_ts(buck_controller_t *controller, float ts);

/* Changes the regulated output voltage setpoint, in Volts. */
void controller_set_setpoint(buck_controller_t *controller, float vout_ref);

/* Clears the integrator and history (gains, limits and setpoint are kept).
 * Call before resuming regulation after it has been idle (e.g. leaving standby). */
void controller_reset(buck_controller_t *controller);

/* Runs one iteration of the voltage loop from a Vin/Vout measurement pair (Volts)
 * and returns the new commanded duty cycle, clamped to [duty_min, duty_max]. */
float controller_update(buck_controller_t *controller, float vin, float vout);

#endif /* CONTROLLER_H_ */
