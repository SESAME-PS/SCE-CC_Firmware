/*
 * controller.c
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "controller.h"

#include <math.h>

void controller_init(buck_controller_t *controller, float kp, float ki, float feedforward_gain,
                     float ts, float duty_min, float duty_max)
{
    *controller = (buck_controller_t){0};

    controller->kp               = kp;
    controller->ki               = ki;
    controller->feedforward_gain = feedforward_gain;
    controller->ts               = ts;
    controller->duty_min         = duty_min;
    controller->duty_max         = duty_max;
}

void controller_set_gains(buck_controller_t *controller, float kp, float ki, float feedforward_gain)
{
    controller->kp               = kp;
    controller->ki               = ki;
    controller->feedforward_gain = feedforward_gain;
}

void controller_set_ts(buck_controller_t *controller, float ts)
{
    controller->ts = ts;
}

void controller_set_setpoint(buck_controller_t *controller, float vout_ref)
{
    controller->vout_ref = vout_ref;
}

void controller_reset(buck_controller_t *controller)
{
    controller->integrator   = 0.0f;
    controller->error_prev   = 0.0f;
    controller->error        = 0.0f;
    controller->feedforward  = 0.0f;
    controller->proportional = 0.0f;
    controller->duty         = 0.0f;
}

float controller_update(buck_controller_t *controller, float vin, float vout)
{
    // Feedforward: the ideal steady-state duty cycle of a synchronous buck is
    // Vout/Vin, scaled by feedforward_gain to set how much of it is applied
    // open-loop (0 = none, 1 = all of it). Guard against a missing/zero DC-link
    // measurement. What is stored is the term actually applied - the anti-windup
    // headroom below and the telemetry both need the scaled value.
    controller->feedforward = (vin > 0.0f)
                            ? (controller->feedforward_gain * controller->vout_ref / vin)
                            : 0.0f;

    // Proportional term on the output-voltage error
    controller->error = controller->vout_ref - vout;
    controller->proportional = controller->kp * controller->error;

    // Integral term, trapezoidal (Tustin) integration of the error
    controller->integrator += 0.5f * controller->ki * controller->ts * (controller->error + controller->error_prev);
    controller->error_prev  = controller->error;

    // Anti-windup: clamp the integrator to the duty headroom that is left after
    // the feedforward and proportional terms, so their sum can never exceed the
    // duty limits and the integrator cannot wind up while the output saturates.
    // The bounds are constrained to straddle zero so a large feedforward or
    // proportional term alone cannot force a non-zero integral contribution.
    float feed_p    = controller->feedforward + controller->proportional;
    float int_max   = fmaxf(controller->duty_max - feed_p, 0.0f);
    float int_min   = fminf(controller->duty_min - feed_p, 0.0f);
    controller->integrator = fmaxf(int_min, fminf(controller->integrator, int_max));

    // Sum the terms and clamp to the duty limits
    controller->duty = fmaxf(controller->duty_min,
                             fminf(feed_p + controller->integrator, controller->duty_max));

    return controller->duty;
}
