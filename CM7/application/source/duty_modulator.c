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
 * Taking bits 31..8 and scaling by 2^-24 gives a value in [0,1) exactly - 2^24
 * distinct values, which is precisely what a float32 mantissa holds, so no
 * rounding happens here. Subtracting a half centres it on [-1/2, 1/2). */
#if (DUTY_MODULATOR_DITHER != 0u)
static float duty_modulator_dither(duty_modulator_t *modulator)
{
    modulator->dither_state = modulator->dither_state * 1664525u + 1013904223u;
    return ((float)(modulator->dither_state >> 8) * (1.0f / 16777216.0f)) - 0.5f;
}
#endif

/* floor(), without pulling in libm. A cast truncates toward zero, which is the
 * wrong direction for the negative values u takes. */
static int32_t duty_modulator_floor(float u)
{
    int32_t whole = (int32_t)u;

    if (u < (float)whole)
    {
        whole--;
    }
    return whole;
}

void duty_modulator_reset(duty_modulator_t *modulator)
{
    modulator->e1 = 0.0f;
    modulator->e2 = 0.0f;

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
     * nothing per PWM period. */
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

    /* Split the on-time about the counter midpoint, as the unmodulated path
     * does. Only the trailing compare will move afterwards. */
    uint32_t centre = period_counts / 2u;
    uint32_t before = whole / 2u;

    out->cmp_lead       = centre - before;
    out->cmp_trail_base = centre + (whole - before);
    out->frac           = frac;
}

uint32_t duty_modulator_step(duty_modulator_t *modulator, const duty_command_t *command)
{
    /* Error feedback. The residues carry forward the part of the commanded width
     * that the previous periods could not express, and the coefficients are what
     * shape the resulting error away from DC - see the order and dither notes in
     * duty_modulator.h. */
    float u = command->frac;

#if (DUTY_MODULATOR_ORDER >= 2u)
    u += 2.0f * modulator->e1 - modulator->e2;
#else
    u += modulator->e1;
#endif

#if (DUTY_MODULATOR_DITHER != 0u)
    u += duty_modulator_dither(modulator);
#endif

    int32_t applied = duty_modulator_floor(u);

    modulator->e2 = modulator->e1;
    modulator->e1 = u - (float)applied;

    /* The trailing compare carries the modulation; the leading one does not
     * move. `applied` is small and negative values are reachable, so the
     * arithmetic is signed - cmp_trail_base is at least the counter midpoint,
     * which is far larger than the excursion, so the result cannot go negative. */
    return (uint32_t)((int32_t)command->cmp_trail_base + applied);
}
