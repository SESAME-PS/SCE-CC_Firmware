/*
 * duty_modulator.c
 *
 * Created: 21/8/2026
 *  Author: Sofian.jafar
 */

#include "duty_modulator.h"

/* Dither generator. A plain 32-bit LCG (Numerical Recipes' constants): cheap
 * enough for an interrupt that runs every PWM period, and deterministic, which
 * is what makes a run repeatable.
 *
 * The raw LCG output IS the dither, read as a Q32 fraction. Taken as a signed
 * 32-bit value it spans exactly [-1/2, 1/2) in the units the recurrence works
 * in, so there is no scaling step and no rounding. */
#if (DUTY_MODULATOR_DITHER != 0u)
static int32_t duty_modulator_dither(duty_modulator_t *modulator)
{
    modulator->dither_state = modulator->dither_state * 1664525u + 1013904223u;

    /* Reinterpret the top half of the range as negative, without relying on
     * implementation-defined conversion of an out-of-range unsigned value. */
    return (int32_t)(modulator->dither_state ^ 0x80000000u) - (int32_t)0x7FFFFFFF - 1;
}
#endif

void duty_modulator_reset(duty_modulator_t *modulator)
{
    modulator->e1 = 0u;
    modulator->e2 = 0u;

    /* Any non-zero seed will do; the LCG's period does not depend on it. Fixed
     * rather than time-derived so two runs of the same commanded duty produce
     * the same sequence, which is what makes the behaviour testable. */
    modulator->dither_state = 1u;
}

void duty_command_from_duty(uint32_t period_counts, float duty, duty_command_t *out)
{
    float period = (float)period_counts;
    float margin = (float)DUTY_MODULATOR_EXCURSION;

    /* The clamp margin. Holding back the modulator's excursion at each end is
     * what turns the duty limits from a statement about the average into a
     * promise about every individual pulse: the applied width can sit up to
     * `margin` ticks either side of the commanded width, and the commanded width
     * is now at least that far inside the limits.
     *
     * Done here, at command time, rather than in the interrupt - so it costs
     * nothing per PWM period. This function runs in the control loop, which is
     * also why it is the one that may use floating point. */
    float lowest  = period * PWM_DUTY_MIN + margin;
    float highest = period * PWM_DUTY_MAX - margin;

    float width = period * duty;

    /* Written as a rejection of "not above the floor" rather than as "below the
     * floor" so that a NaN duty lands on the floor instead of propagating. */
    if (!(width > lowest))  { width = lowest; }
    if (width > highest)    { width = highest; }

    /* The integer part becomes the base compare values; the fraction becomes the
     * modulator's input. This remainder is the whole mechanism - it is what the
     * previous implementation rounded away.
     *
     * `width` is positive here, so the cast's truncation is a floor. The
     * subtraction is exact: both operands are floats of the same magnitude. What
     * the fraction cannot recover is precision `width` never had - at the
     * default 2000 counts a float32 resolves the width to about 1/8000 of a
     * tick, which is far finer than the modulator needs, but at the longest
     * legal periods it is closer to 1/250 of a tick. */
    uint32_t whole = (uint32_t)width;
    float    frac  = width - (float)whole;

    /* Convert to the Q32 fraction the recurrence runs in. frac is in [0,1), so
     * scaling by 2^32 and truncating lands in [0, 2^32) - the whole unsigned
     * range, one representation per Q32 value, no clamping needed. */
    out->frac_q32 = (uint32_t)(frac * 4294967296.0f);

    /* Split the on-time about the counter midpoint, as the unmodulated path
     * does. Only the trailing compare will move afterwards.
     *
     * The trailing compare is the leading one plus the whole on-time, which is
     * worth writing that way rather than as centre + (whole - before): it says
     * the width is exactly `whole` instead of leaving the reader to work out
     * that the two halves add back up. That the split is (floor, ceil) rather
     * than even is what makes odd widths reachable, and it costs half a tick of
     * centre offset. */
    uint32_t centre = period_counts / 2u;
    uint32_t before = whole / 2u;

    out->cmp_lead       = centre - before;
    out->cmp_trail_base = out->cmp_lead + whole;
}

uint32_t duty_modulator_step(duty_modulator_t *modulator, const duty_command_t *command)
{
    /* Error feedback, in Q32 fixed point. The residues carry forward the part of
     * the commanded width the previous periods could not express, and the
     * coefficients are what shape the resulting error away from DC - see the
     * order and dither notes in duty_modulator.h.
     *
     * 64-bit because u spans roughly (-3/2, 7/2) in Q32 units, which needs three
     * bits above the fraction. No floating point anywhere: this runs 240,000
     * times a second, and on this core every floating-point instruction in an
     * interrupt drags in the lazy FPU context save as well as the arithmetic. */
    int64_t u = (int64_t)(uint64_t)command->frac_q32;

#if (DUTY_MODULATOR_ORDER >= 2u)
    u += 2 * (int64_t)(uint64_t)modulator->e1 - (int64_t)(uint64_t)modulator->e2;
#else
    u += (int64_t)(uint64_t)modulator->e1;
#endif

#if (DUTY_MODULATOR_DITHER != 0u)
    u += (int64_t)duty_modulator_dither(modulator);
#endif

    /* This is the part fixed point gets exactly right and floating point only
     * approximately: an arithmetic right shift by 32 IS floor(u) for negative u
     * as well as positive, and the low 32 bits ARE u - floor(u). The residue is
     * therefore exact and provably in the half-open [0,1), with no rounding step
     * that could push it to one. */
    int32_t applied = (int32_t)(u >> 32);

    modulator->e2 = modulator->e1;
    modulator->e1 = (uint32_t)((uint64_t)u & 0xFFFFFFFFu);

    /* The trailing compare carries the modulation; the leading one does not
     * move. `applied` is small and negative values are reachable, so the
     * arithmetic is signed - cmp_trail_base is at least the counter midpoint,
     * which is far larger than the excursion, so the result cannot go negative. */
    return (uint32_t)((int32_t)command->cmp_trail_base + applied);
}
