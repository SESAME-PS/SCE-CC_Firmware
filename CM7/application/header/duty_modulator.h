/*
 * duty_modulator.h
 *
 * Makes the buck's duty cycle finer than one count-clock tick.
 *
 * THE PROBLEM
 *   A single PWM period can only express a whole number of ticks, so the
 *   smallest change the converter can make to its output is one duty quantum -
 *   2.5 mV at the 5 V DC link. The ADC that measures the output resolves
 *   76.3 uV. With the actuator 33 times coarser than the measurement there is no
 *   reachable duty that zeroes the error, so the integrator cannot settle: it
 *   hunts between two adjacent applied duties at control-loop speed, which puts
 *   the resulting wander inside the band the loop is supposed to regulate.
 *
 * WHAT THIS DOES
 *   The commanded duty stays a real number. Rather than rounding it and
 *   discarding the remainder, the modulator carries the remainder forward and
 *   varies the applied duty from one PWM period to the next so that their
 *   average equals the commanded duty. The rounding error does not disappear -
 *   it is moved, deliberately, to frequencies far above the output filter's
 *   corner, where the filter removes it.
 *
 *   It sits OUTSIDE the control loop, behind the duty-setting interface: the
 *   regulator, its gains and its tuning are untouched.
 *
 * STABILITY
 *   Unconditionally stable by construction. The residues start at zero and the
 *   recurrence keeps them in [0,1) by induction, so there is no overload case,
 *   no saturation logic, and no operating point at which it can misbehave.
 *
 *   The interval is exactly half-open, not approximately so. The recurrence runs
 *   in Q32 fixed point, where an arithmetic right shift by 32 IS floor and the
 *   low 32 bits ARE the remainder, so no rounding step exists that could push a
 *   residue up to one.
 *
 * EXCURSION AND THE CLAMP MARGIN
 *   A single applied duty may sit up to DUTY_MODULATOR_EXCURSION ticks either
 *   side of the commanded duty. That bound follows from the recurrence rather
 *   than from measurement, which is what lets duty_command_from_duty() reserve
 *   exactly that much at each end of the duty range - and therefore promise the
 *   duty limits for EVERY individual pulse, not merely for their average.
 *
 * Free of any hardware abstraction layer, so it compiles on a host and its
 * behaviour can be measured rather than argued about - see
 * Documents_Tools/duty_resolution_test/.
 *
 * Created: 21/8/2026
 *  Author: Sofian.jafar
 */

#ifndef DUTY_MODULATOR_H_
#define DUTY_MODULATOR_H_

#include <stdint.h>

#include "timebase_config.h"

/* Modulator order. Second order shapes the quantization error away from DC more
 * steeply than first, which is what keeps it out of the control band. */
#ifndef DUTY_MODULATOR_ORDER
#define DUTY_MODULATOR_ORDER    2u
#endif

/* Dither. A modulator with a constant input emits a strictly periodic pattern,
 * and at certain commanded duties that pattern's fundamental lands on the output
 * filter's lightly damped resonance and is amplified by its Q. Dither disperses
 * those idle tones into a noise floor. */
#ifndef DUTY_MODULATOR_DITHER
#define DUTY_MODULATOR_DITHER   1u
#endif

/* How far a single applied duty may sit from the commanded duty, in count-clock
 * ticks. Derived from the recurrence, not guessed:
 *
 *   order 2 + dither:  u = frac + 2*e1 - e2 + d  in [-3/2, 7/2)  -> y in [-2, 3]
 *   order 2, no dither u = frac + 2*e1 - e2      in [-1,   3  )  -> y in [-1, 2]
 *   order 1 + dither:  u = frac + e1 + d         in [-1/2, 5/2)  -> y in [-1, 2]
 *   order 1, no dither u = frac + e1             in [ 0,   2  )  -> y in [ 0, 1]
 *
 * with frac in [0,1), the residues in [0,1] and d in [-1/2, 1/2). The applied
 * width is the integer part plus y, and the commanded width is the integer part
 * plus frac, so what matters is y - frac, which spans [-3, 3] in the first case
 * and correspondingly less in the others. */
#define DUTY_MODULATOR_EXCURSION                       \
    (1u + (((DUTY_MODULATOR_ORDER) >= 2u) ? 1u : 0u)   \
        + (((DUTY_MODULATOR_DITHER) != 0u) ? 1u : 0u))

/* One control period's worth of duty command, handed from the control loop to
 * the modulator. The leading compare is fixed for the whole control period; only
 * the trailing compare is modulated, which keeps the moving edge away from the
 * period boundary - and the period boundary is where CONVST fires, precisely
 * because it is the quiet zone between centre-aligned switching edges. */
typedef struct
{
    uint32_t cmp_lead;          /* leading compare, constant over the command */
    uint32_t cmp_trail_base;    /* trailing compare for the whole-tick on-time */
    uint32_t frac_q32;          /* leftover fraction of a tick, as a Q32 fraction:
                                 * the value divided by 2^32, so [0,1) exactly */
} duty_command_t;

/* The modulator's whole state. Small enough to live in the interrupt handler's
 * cache line and cheap enough to reset. */
typedef struct
{
    uint32_t e1;                /* residue from the previous period, Q32 */
    uint32_t e2;                /* residue from the one before that, Q32 */
    uint32_t dither_state;      /* LCG state; a fixed seed makes runs repeatable */
} duty_modulator_t;

/* Clears the residues and reseeds the dither, so a restart does not inherit the
 * previous run's state. Call alongside the controller reset. */
void duty_modulator_reset(duty_modulator_t *modulator);

/* Turns a commanded duty into the compare values and the fractional input the
 * modulator consumes.
 *
 * The commanded duty is clamped here, not in the interrupt, so the clamping
 * costs nothing per PWM period. The clamp holds back DUTY_MODULATOR_EXCURSION
 * ticks at each end of [PWM_DUTY_MIN, PWM_DUTY_MAX], which is what makes those
 * limits a promise about every individual pulse rather than about their average. */
void duty_command_from_duty(uint32_t period_counts, float duty, duty_command_t *out);

/* Advances the modulator by one PWM period and returns the trailing compare to
 * program for it. Called from the modulator interrupt, once per period.
 *
 * Integer arithmetic only. This runs 240,000 times a second, and a single
 * floating-point instruction here would cost the Cortex-M7's lazy FPU context
 * save - seventeen words stacked and unstacked per interrupt - on top of the
 * arithmetic itself. duty_command_from_duty() is where the floating point lives,
 * and it runs in the control loop. */
uint32_t duty_modulator_step(duty_modulator_t *modulator, const duty_command_t *command);

#endif /* DUTY_MODULATOR_H_ */
