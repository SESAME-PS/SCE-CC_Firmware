/*
 * timebase.c
 *
 * Created: 20/8/2026
 *  Author: Sofian.jafar
 */

#include "timebase.h"

/* ---------------------------------------------------------------------------
 * Register limits
 *
 * RM0433 states the smallest legal compare and period value as a number of
 * KERNEL clock periods: 3 at CKPSC = 5, 2 at CKPSC = 6, 1 at CKPSC = 7. A
 * register count is worth 2^(CKPSC-5) kernel periods, so read literally those
 * numbers are register values, and read as a real-time bound they are looser
 * than that at CKPSC 6 and 7. The literal reading is returned here because it is
 * the tighter of the two and the difference costs nothing - it moves the
 * shortest legal period by a few dozen counts at divider settings this
 * converter does not use.
 *
 * The previous configuration used 0x60, which is the value the reference manual
 * gives for CKPSC 0..4 - the DLL-multiplied settings, where one register count
 * is 1/32 of a kernel period. Those settings do not exist on this part.
 * ---------------------------------------------------------------------------*/
uint32_t timebase_compare_min(uint32_t clock_divider_power)
{
    static const uint32_t minimum[PWM_CLOCK_DIVIDER_POWER_MAX + 1u] = { 3u, 2u, 1u };

    if (clock_divider_power > PWM_CLOCK_DIVIDER_POWER_MAX)
    {
        clock_divider_power = PWM_CLOCK_DIVIDER_POWER_MAX;
    }
    return minimum[clock_divider_power];
}

/* ---------------------------------------------------------------------------
 * Shortest usable period
 *
 * The duty command splits the on-time about the counter midpoint, so the
 * smallest leading compare it can emit at period P is
 *
 *     floor(P/2) - floor(floor(P * duty_max) / 2)
 *
 * Both floors give away at most half a count, so that expression is at least
 * (P * (1 - duty_max) - 1) / 2, and requiring THAT to reach the compare minimum
 * gives the bound below. It is a sufficient condition rather than the exact
 * turning point - at the defaults it lands on 140 where the measured turning
 * point is 100 - which is the right way round for a bound protecting a power
 * stage. The harness measures the exact point and checks this stays above it.
 *
 * The bound also covers the trailing compare, which the duty modulator can push
 * up to its excursion past the commanded on-time: the widest trailing compare is
 * below P * (1 + duty_max) / 2 + excursion, and at any period this bound allows
 * that is comfortably inside the period.
 * ---------------------------------------------------------------------------*/
uint32_t timebase_period_counts_min(uint32_t clock_divider_power)
{
    float    span  = (float)1.0 - PWM_DUTY_MAX;
    float    bound = (float)(2u * timebase_compare_min(clock_divider_power) + 1u) / span;
    uint32_t whole = (uint32_t)bound;

    if ((float)whole < bound)
    {
        whole++;            /* round up: the bound is a floor on the period */
    }
    return whole;
}

/* CONVST high time in Timer B counts. The pulse is specified in nanoseconds
 * because Timer B's count clock varies with the divider steps the search below
 * picks for it, so the count that expresses one microsecond is not fixed. */
static uint32_t timebase_convst_pulse_counts(uint32_t clock_divider_power)
{
    uint64_t scale     = 1000000000ull << clock_divider_power;   /* ns per second, scaled */
    uint64_t numerator = (uint64_t)CONVST_PULSE_NS * (uint64_t)HRTIM_KERNEL_CLOCK_HZ;

    return (uint32_t)((numerator + (scale / 2ull)) / scale);     /* round to nearest */
}

/* Smallest number of clock divider steps beyond Timer A's that lets Timer B
 * carry a period of N x Timer A's. Returns 0 if no number of steps works.
 *
 * The shift has to be EXACT. A remainder would leave Timer B's period end a
 * fraction of a PWM period away from Timer A's, and the two would walk apart -
 * which is precisely the property that putting the ADC divider on the period
 * register rather than on the clock divider was meant to buy. */
static int timebase_convst_steps(uint32_t clock_divider_power,
                                 uint32_t period_counts,
                                 uint32_t adc_divider,
                                 uint32_t *steps_out)
{
    uint64_t product = (uint64_t)adc_divider * (uint64_t)period_counts;

    for (uint32_t steps = 0u;
         steps + clock_divider_power <= PWM_CLOCK_DIVIDER_POWER_MAX;
         steps++)
    {
        if ((product & (uint64_t)((1u << steps) - 1u)) != 0u)
        {
            continue;                       /* the division would not be exact */
        }

        uint64_t convst_period = product >> steps;
        if (convst_period > (uint64_t)TIMEBASE_PERIOD_COUNTS_MAX)
        {
            continue;                       /* still past the 16-bit register */
        }
        if (convst_period < (uint64_t)timebase_compare_min(clock_divider_power + steps))
        {
            continue;                       /* below the period register's minimum */
        }

        *steps_out = steps;
        return 1;
    }
    return 0;
}

/* Fills `out` from a set of inputs already known to be individually in range.
 * Returns 0 if the COMBINATION cannot be realised - the only such case is the
 * CONVST timer, whose period and pulse depend on all of them at once. */
static int timebase_apply(uint32_t clock_divider_power,
                          uint32_t period_counts,
                          uint32_t adc_divider,
                          uint32_t regulation_divider,
                          timebase_t *out)
{
    uint32_t steps = 0u;

    if (!timebase_convst_steps(clock_divider_power, period_counts, adc_divider, &steps))
    {
        return 0;
    }

    uint32_t convst_period = (uint32_t)(((uint64_t)adc_divider * (uint64_t)period_counts)
                                        >> steps);
    uint32_t convst_pulse  = timebase_convst_pulse_counts(clock_divider_power + steps);

    /* The pulse has to be a legal compare and has to end inside the period, or
     * the CONVST output would never be reset and the AD7606C would see one long
     * level instead of a convert-start edge per conversion. */
    if (convst_pulse < timebase_compare_min(clock_divider_power + steps))
    {
        return 0;
    }
    if (convst_pulse >= convst_period)
    {
        return 0;
    }

    out->clock_divider_power  = clock_divider_power;
    out->period_counts        = period_counts;
    out->adc_divider          = adc_divider;
    out->regulation_divider   = regulation_divider;

    out->pwm_ckpsc            = HRTIM_CKPSC_DIV1 + clock_divider_power;
    out->pwm_period           = period_counts;
    out->convst_ckpsc         = HRTIM_CKPSC_DIV1 + clock_divider_power + steps;
    out->convst_period        = convst_period;
    out->convst_compare       = convst_pulse;
    out->convst_divider_steps = steps;

    out->compare_min          = timebase_compare_min(clock_divider_power);

    float count_clock         = (float)HRTIM_KERNEL_CLOCK_HZ
                                / (float)(1u << clock_divider_power);
    out->pwm_frequency        = count_clock / (float)period_counts;
    out->adc_frequency        = out->pwm_frequency / (float)adc_divider;
    out->regulation_frequency = out->adc_frequency / (float)regulation_divider;

    return 1;
}

void timebase_derive(const timebase_request_t *request, timebase_t *out)
{
    uint32_t rejected = TIMEBASE_REJECT_NONE;

    /* Each input is checked and, if it cannot be honoured, replaced by its
     * compile-time default. Falling back rather than refusing is deliberate:
     * these values originate in operator-set parameters, and a bad one must not
     * be able to leave the controller unable to start. What actually took is
     * visible afterwards in the achieved frequencies. */

    uint32_t clock_divider_power = request->clock_divider_power;
    if (clock_divider_power > PWM_CLOCK_DIVIDER_POWER_MAX)
    {
        clock_divider_power = PWM_CLOCK_DIVIDER_POWER_DEFAULT;
        rejected |= TIMEBASE_REJECT_CLOCK_DIVIDER_POWER;
    }

    /* Checked against the clock divider power that was ACCEPTED, not the one
     * that was asked for - the period minimum is derived from it. */
    uint32_t period_counts = request->period_counts;
    if ((period_counts < timebase_period_counts_min(clock_divider_power)) ||
        (period_counts > TIMEBASE_PERIOD_COUNTS_MAX))
    {
        period_counts = PWM_PERIOD_COUNTS_DEFAULT;
        rejected |= TIMEBASE_REJECT_PERIOD_COUNTS;
    }

    uint32_t adc_divider = request->adc_divider;
    if ((adc_divider < 1u) || (adc_divider > ADC_FREQ_DIVIDER_MAX))
    {
        adc_divider = ADC_FREQ_DIVIDER_DEFAULT;
        rejected |= TIMEBASE_REJECT_ADC_DIVIDER;
    }

    uint32_t regulation_divider = request->regulation_divider;
    if ((regulation_divider < 1u) || (regulation_divider > REGULATION_DIVIDER_MAX))
    {
        regulation_divider = REGULATION_DIVIDER_DEFAULT;
        rejected |= TIMEBASE_REJECT_REGULATION_DIVIDER;
    }

    if (!timebase_apply(clock_divider_power, period_counts,
                        adc_divider, regulation_divider, out))
    {
        /* The CONVST timer is the one constraint that no single field owns, so
         * there is no single field to replace - the whole set goes back to the
         * defaults, which fit by construction. */
        rejected |= TIMEBASE_REJECT_CONVST_FIT;
        (void)timebase_apply(PWM_CLOCK_DIVIDER_POWER_DEFAULT,
                             PWM_PERIOD_COUNTS_DEFAULT,
                             ADC_FREQ_DIVIDER_DEFAULT,
                             REGULATION_DIVIDER_DEFAULT,
                             out);
    }

    out->rejected = rejected;
}
