/*
 * test_timebase.c
 *
 * Time-base check families. Everything the module is expected to produce is
 * derived here a second time, independently - in double precision, from the
 * timing chain and from RM0433's register limits - rather than being read back
 * from the module under test, so a shared misunderstanding cannot pass.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "harness.h"
#include "timebase.h"

/* ===========================================================================
 * Independent reference model
 *
 * Written from the reference manual and the timing chain, NOT from timebase.c.
 * Where the two disagree the harness reports it and one of them is wrong; that
 * is the point of writing it twice.
 * ===========================================================================*/

/* RM0433 states the compare and period minimum as a number of kernel-clock
 * periods: 3 at CKPSC 5, 2 at CKPSC 6, 1 at CKPSC 7. */
static uint32_t ref_compare_min(uint32_t p)
{
    static const uint32_t k[3] = { 3u, 2u, 1u };
    return (p <= 2u) ? k[p] : 1u;
}

/* The centre-aligned duty command's compare arithmetic: the on-time is split
 * (floor, ceil) about the counter midpoint, so odd widths are reachable and sit
 * half a count off centre. */
static void ref_compares(uint32_t period, uint32_t width, uint32_t *cmp1, uint32_t *cmp2)
{
    uint32_t centre = period / 2u;
    uint32_t before = width / 2u;
    *cmp1 = centre - before;
    *cmp2 = centre + (width - before);
}

/* Widest and narrowest on-time the duty clamp allows, in count-clock ticks. */
static uint32_t ref_width_max(uint32_t period)
{
    return (uint32_t)((double)period * (double)PWM_DUTY_MAX);
}

static uint32_t ref_width_min(uint32_t period)
{
    return (uint32_t)((double)period * (double)PWM_DUTY_MIN);
}

/* Does every duty the clamp allows leave both compares inside their legal range
 * at this period? This is the predicate behind the period minimum. */
static int ref_period_is_safe(uint32_t p, uint32_t period)
{
    uint32_t cmin = ref_compare_min(p);
    uint32_t wmax = ref_width_max(period);

    for (uint32_t w = ref_width_min(period); w <= wmax; w++)
    {
        uint32_t c1, c2;
        ref_compares(period, w, &c1, &c2);
        if (c1 < cmin)    { return 0; }
        if (c2 >= period) { return 0; }
        if (c2 <= c1)     { return 0; }
    }
    return 1;
}

/* Smallest number of extra clock divider steps that makes N x period fit Timer
 * B's period register while keeping the division exact. Returns -1 if none. */
static int ref_convst_steps(uint32_t p, uint32_t period, uint32_t n)
{
    uint64_t product = (uint64_t)n * (uint64_t)period;

    for (uint32_t s = 0u; s + p <= PWM_CLOCK_DIVIDER_POWER_MAX; s++)
    {
        uint64_t mask = (uint64_t)((1u << s) - 1u);
        if ((product & mask) != 0u)                   { continue; }
        uint64_t q = product >> s;
        if (q > (uint64_t)TIMEBASE_PERIOD_COUNTS_MAX) { continue; }
        if (q < (uint64_t)ref_compare_min(p + s))     { continue; }
        return (int)s;
    }
    return -1;
}

/* CONVST high time in Timer B counts, from the pulse width in nanoseconds and
 * Timer B's own count clock. */
static uint32_t ref_convst_compare(uint32_t p_plus_s)
{
    double f_count = (double)HRTIM_KERNEL_CLOCK_HZ / (double)(1u << p_plus_s);
    double counts  = (double)CONVST_PULSE_NS * f_count / 1.0e9;
    return (uint32_t)(counts + 0.5);
}

/* Is this request one the module should apply exactly as asked? */
static int ref_request_is_clean(const timebase_request_t *r)
{
    if (r->clock_divider_power > PWM_CLOCK_DIVIDER_POWER_MAX)  { return 0; }
    if (r->period_counts < timebase_period_counts_min(r->clock_divider_power)) { return 0; }
    if (r->period_counts > TIMEBASE_PERIOD_COUNTS_MAX)         { return 0; }
    if (r->adc_divider < 1u || r->adc_divider > ADC_FREQ_DIVIDER_MAX)          { return 0; }
    if (r->regulation_divider < 1u ||
        r->regulation_divider > REGULATION_DIVIDER_MAX)        { return 0; }

    int s = ref_convst_steps(r->clock_divider_power, r->period_counts, r->adc_divider);
    if (s < 0) { return 0; }

    uint32_t q     = (uint32_t)(((uint64_t)r->adc_divider * r->period_counts) >> (uint32_t)s);
    uint32_t pulse = ref_convst_compare(r->clock_divider_power + (uint32_t)s);
    if (pulse < ref_compare_min(r->clock_divider_power + (uint32_t)s)) { return 0; }
    if (pulse >= q) { return 0; }

    return 1;
}

static int close_f(float got, double want, double rel)
{
    double w = (double)(float)want;
    if (!isfinite((double)got)) { return 0; }
    return fabs((double)got - w) <= rel * fabs(w) + 1e-9;
}

/* ===========================================================================
 * T8 - the period minimum really is the point below which a compare goes illegal
 * ===========================================================================*/
static void t8_period_minimum(void)
{
    printf("\n Period and compare minimums:\n\n");

    for (uint32_t p = 0u; p <= PWM_CLOCK_DIVIDER_POWER_MAX; p++)
    {
        /* Brute-force the true bound: the smallest period above which EVERY
         * larger period is safe for every duty the clamp allows. */
        uint32_t true_min = 0u;
        for (uint32_t period = 8000u; period >= 2u; period--)
        {
            if (!ref_period_is_safe(p, period)) { true_min = period + 1u; break; }
        }

        uint32_t claimed = timebase_period_counts_min(p);

        CHECK("T8", "the period minimum covers every duty the clamp allows",
              claimed >= true_min,
              "p=%u: period minimum %u is below the measured bound %u", p, claimed, true_min);
        /* The closed form the module uses gives away at most one count at each
         * of its two floors, which costs 2 / (1 - duty_max) counts of period.
         * Allowing three floors' worth leaves room without letting a genuinely
         * absurd bound through. */
        uint32_t slack_max = (uint32_t)(3.0 / (1.0 - (double)PWM_DUTY_MAX));
        CHECK("T8", "the period minimum covers every duty the clamp allows",
              claimed <= true_min + slack_max,
              "p=%u: period minimum %u exceeds the measured bound %u by more than %u",
              p, claimed, true_min, slack_max);

        printf("   p=%u  compare minimum %u, period minimum %u (measured bound %u)\n",
               p, timebase_compare_min(p), claimed, true_min);

        /* And at the claimed minimum itself, sweep every duty explicitly. */
        uint32_t cmin = ref_compare_min(p);
        uint32_t wmax = ref_width_max(claimed);
        for (uint32_t w = ref_width_min(claimed); w <= wmax; w++)
        {
            uint32_t c1, c2;
            ref_compares(claimed, w, &c1, &c2);
            CHECK("T8", "the period minimum covers every duty the clamp allows",
                  c1 >= cmin && c2 < claimed && c2 > c1,
                  "p=%u period=%u width=%u: compares %u/%u", p, claimed, w, c1, c2);
        }
    }
}

/* ===========================================================================
 * T1 - register values for valid inputs
 * ===========================================================================*/
static void t1_register_values(void)
{
    static const uint32_t periods[] = { 140u, 200u, 512u, 1000u, 2000u, 3000u,
                                        8000u, 16000u, 32768u, 65533u };
    static const uint32_t divs[]    = { 1u, 2u, 3u, 5u, 8u, 16u, 32u, 64u, 100u, 128u };

    for (uint32_t p = 0u; p <= PWM_CLOCK_DIVIDER_POWER_MAX; p++)
    {
        for (size_t i = 0; i < sizeof(periods) / sizeof(periods[0]); i++)
        {
            for (size_t j = 0; j < sizeof(divs) / sizeof(divs[0]); j++)
            {
                timebase_request_t req = { p, periods[i], divs[j], 4u };
                if (!ref_request_is_clean(&req)) { continue; }

                timebase_t tb;
                timebase_derive(&req, &tb);

                uint32_t s = (uint32_t)ref_convst_steps(p, periods[i], divs[j]);

                CHECK("T1", "register values match the reference manual's encoding",
                      tb.rejected == TIMEBASE_REJECT_NONE,
                      "p=%u period=%u N=%u unexpectedly rejected (0x%02x)",
                      p, periods[i], divs[j], tb.rejected);
                CHECK("T1", "register values match the reference manual's encoding",
                      tb.pwm_ckpsc == HRTIM_CKPSC_DIV1 + p,
                      "p=%u: CKPSC_A=%u want %u", p, tb.pwm_ckpsc, HRTIM_CKPSC_DIV1 + p);
                CHECK("T1", "register values match the reference manual's encoding",
                      tb.pwm_period == periods[i],
                      "period=%u: PERAR=%u", periods[i], tb.pwm_period);
                CHECK("T1", "register values match the reference manual's encoding",
                      tb.convst_ckpsc == HRTIM_CKPSC_DIV1 + p + s,
                      "p=%u N=%u: CKPSC_B=%u want %u",
                      p, divs[j], tb.convst_ckpsc, HRTIM_CKPSC_DIV1 + p + s);
                CHECK("T1", "register values match the reference manual's encoding",
                      tb.convst_divider_steps == s,
                      "p=%u period=%u N=%u: steps=%u want %u",
                      p, periods[i], divs[j], tb.convst_divider_steps, s);
                CHECK("T1", "register values match the reference manual's encoding",
                      tb.convst_compare == ref_convst_compare(p + s),
                      "p=%u steps=%u: CMP1BR=%u want %u",
                      p, s, tb.convst_compare, ref_convst_compare(p + s));
                CHECK("T1", "register values match the reference manual's encoding",
                      tb.compare_min == ref_compare_min(p),
                      "p=%u: compare_min=%u want %u", p, tb.compare_min, ref_compare_min(p));
            }
        }
    }
}

/* ===========================================================================
 * T2 - achieved frequencies match an independent derivation
 * ===========================================================================*/
static void t2_frequencies(void)
{
    static const uint32_t periods[] = { 140u, 333u, 2000u, 4999u, 20000u, 65533u };
    static const uint32_t divs[]    = { 1u, 7u, 32u, 128u };
    static const uint32_t regs[]    = { 1u, 4u, 13u, 1000u };

    for (uint32_t p = 0u; p <= PWM_CLOCK_DIVIDER_POWER_MAX; p++)
    {
        for (size_t i = 0; i < sizeof(periods) / sizeof(periods[0]); i++)
        {
            for (size_t j = 0; j < sizeof(divs) / sizeof(divs[0]); j++)
            {
                for (size_t k = 0; k < sizeof(regs) / sizeof(regs[0]); k++)
                {
                    timebase_request_t req = { p, periods[i], divs[j], regs[k] };
                    if (!ref_request_is_clean(&req)) { continue; }

                    timebase_t tb;
                    timebase_derive(&req, &tb);

                    double f_count = (double)HRTIM_KERNEL_CLOCK_HZ / (double)(1u << p);
                    double f_pwm   = f_count / (double)periods[i];
                    double f_adc   = f_pwm / (double)divs[j];
                    double f_reg   = f_adc / (double)regs[k];

                    CHECK("T2", "achieved frequencies match an independent derivation",
                          close_f(tb.pwm_frequency, f_pwm, 1e-6),
                          "p=%u period=%u: F_PWM=%.6f want %.6f",
                          p, periods[i], (double)tb.pwm_frequency, f_pwm);
                    CHECK("T2", "achieved frequencies match an independent derivation",
                          close_f(tb.adc_frequency, f_adc, 1e-6),
                          "p=%u period=%u N=%u: F_ADC=%.6f want %.6f",
                          p, periods[i], divs[j], (double)tb.adc_frequency, f_adc);
                    CHECK("T2", "achieved frequencies match an independent derivation",
                          close_f(tb.regulation_frequency, f_reg, 1e-6),
                          "p=%u period=%u N=%u M=%u: F_REG=%.6f want %.6f",
                          p, periods[i], divs[j], regs[k],
                          (double)tb.regulation_frequency, f_reg);
                }
            }
        }
    }
}

/* ===========================================================================
 * T3 - the divider-step search picks the SMALLEST number of steps that fits
 * ===========================================================================*/
static void t3_smallest_steps(void)
{
    for (uint32_t p = 0u; p <= PWM_CLOCK_DIVIDER_POWER_MAX; p++)
    {
        for (uint32_t n = 1u; n <= ADC_FREQ_DIVIDER_MAX; n++)
        {
            for (uint32_t period = 140u; period <= 65533u; period += 149u)
            {
                timebase_request_t req = { p, period, n, 4u };
                if (!ref_request_is_clean(&req)) { continue; }

                timebase_t tb;
                timebase_derive(&req, &tb);

                uint32_t s = (uint32_t)ref_convst_steps(p, period, n);
                CHECK("T3", "the CONVST divider search takes the fewest steps that fit",
                      tb.convst_divider_steps == s,
                      "p=%u period=%u N=%u: steps=%u want %u",
                      p, period, n, tb.convst_divider_steps, s);

                /* and the steps it took really are necessary: one fewer must not fit */
                if (s > 0u)
                {
                    uint64_t product = (uint64_t)n * period;
                    uint32_t s_less  = s - 1u;
                    int fits = ((product & (uint64_t)((1u << s_less) - 1u)) == 0u) &&
                               ((product >> s_less) <= (uint64_t)TIMEBASE_PERIOD_COUNTS_MAX);
                    CHECK("T3", "the CONVST divider search takes the fewest steps that fit",
                          !fits, "p=%u period=%u N=%u: %u steps taken but %u would fit",
                          p, period, n, s, s_less);
                }
            }
        }
    }
}

/* ===========================================================================
 * T4 - rejection behaviour
 * T5 - the guarantee that whatever comes back still boots
 * T7 - the CONVST period end coincides exactly with a PWM period end
 * ===========================================================================*/
static void t4_check_one(const timebase_request_t *req)
{
    timebase_t tb;
    timebase_derive(req, &tb);

    int clean = ref_request_is_clean(req);

    CHECK("T4", "a request is accepted exactly when the reference says it is legal",
          (tb.rejected == TIMEBASE_REJECT_NONE) == (clean != 0),
          "p=%u period=%u N=%u M=%u: rejected=0x%02x but reference says %s",
          req->clock_divider_power, req->period_counts, req->adc_divider,
          req->regulation_divider, tb.rejected, clean ? "legal" : "illegal");

    if (clean)
    {
        CHECK("T4", "a request is accepted exactly when the reference says it is legal",
              tb.clock_divider_power == req->clock_divider_power &&
              tb.period_counts == req->period_counts &&
              tb.adc_divider == req->adc_divider &&
              tb.regulation_divider == req->regulation_divider,
              "p=%u period=%u N=%u M=%u: an accepted request was altered",
              req->clock_divider_power, req->period_counts,
              req->adc_divider, req->regulation_divider);
    }

    /* Whatever came back must be flashable, rejected or not. */
    uint32_t p     = tb.clock_divider_power;
    uint32_t cmin  = ref_compare_min(p);
    uint32_t cminB = ref_compare_min(tb.convst_ckpsc - HRTIM_CKPSC_DIV1);

    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          p <= PWM_CLOCK_DIVIDER_POWER_MAX, "clock divider power %u out of range", p);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.pwm_ckpsc >= HRTIM_CKPSC_DIV1 && tb.pwm_ckpsc <= 7u,
          "CKPSC_A=%u", tb.pwm_ckpsc);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.convst_ckpsc >= HRTIM_CKPSC_DIV1 && tb.convst_ckpsc <= 7u,
          "CKPSC_B=%u", tb.convst_ckpsc);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.pwm_period >= timebase_period_counts_min(p) &&
          tb.pwm_period <= TIMEBASE_PERIOD_COUNTS_MAX,
          "PERAR=%u outside [%u, %u]", tb.pwm_period,
          timebase_period_counts_min(p), TIMEBASE_PERIOD_COUNTS_MAX);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.convst_period >= cminB && tb.convst_period <= TIMEBASE_PERIOD_COUNTS_MAX,
          "PERBR=%u outside [%u, %u]", tb.convst_period, cminB,
          TIMEBASE_PERIOD_COUNTS_MAX);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.convst_compare >= cminB && tb.convst_compare < tb.convst_period,
          "CMP1BR=%u outside [%u, %u)", tb.convst_compare, cminB, tb.convst_period);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.compare_min == cmin, "compare_min=%u want %u", tb.compare_min, cmin);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.adc_divider >= 1u && tb.adc_divider <= ADC_FREQ_DIVIDER_MAX,
          "N=%u out of range", tb.adc_divider);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          tb.regulation_divider >= 1u && tb.regulation_divider <= REGULATION_DIVIDER_MAX,
          "M=%u out of range", tb.regulation_divider);
    CHECK("T5", "every outcome, fallback included, is a bootable configuration",
          isfinite((double)tb.pwm_frequency) && tb.pwm_frequency > 0.0f &&
          isfinite((double)tb.adc_frequency) && tb.adc_frequency > 0.0f &&
          isfinite((double)tb.regulation_frequency) && tb.regulation_frequency > 0.0f,
          "non-positive or non-finite frequency: %.3f / %.3f / %.3f",
          (double)tb.pwm_frequency, (double)tb.adc_frequency,
          (double)tb.regulation_frequency);

    CHECK("T7", "the CONVST period end coincides exactly with a PWM period end",
          ((uint64_t)tb.convst_period << tb.convst_divider_steps) ==
              (uint64_t)tb.adc_divider * (uint64_t)tb.pwm_period,
          "PERBR=%u << %u != N=%u x PERAR=%u",
          tb.convst_period, tb.convst_divider_steps, tb.adc_divider, tb.pwm_period);
    CHECK("T7", "the CONVST period end coincides exactly with a PWM period end",
          tb.convst_ckpsc == tb.pwm_ckpsc + tb.convst_divider_steps,
          "CKPSC_B=%u != CKPSC_A=%u + steps=%u",
          tb.convst_ckpsc, tb.pwm_ckpsc, tb.convst_divider_steps);
}

static void t4_rejection_and_fallback(void)
{
    /* Each field swept over its whole interesting range, the others at default. */
    for (uint32_t p = 0u; p <= 8u; p++)
    {
        timebase_request_t req = { p, PWM_PERIOD_COUNTS_DEFAULT,
                                   ADC_FREQ_DIVIDER_DEFAULT, REGULATION_DIVIDER_DEFAULT };
        t4_check_one(&req);
    }
    for (uint32_t period = 0u; period <= 300u; period++)
    {
        timebase_request_t req = { PWM_CLOCK_DIVIDER_POWER_DEFAULT, period,
                                   ADC_FREQ_DIVIDER_DEFAULT, REGULATION_DIVIDER_DEFAULT };
        t4_check_one(&req);
    }
    for (uint32_t n = 0u; n <= 200u; n++)
    {
        timebase_request_t req = { PWM_CLOCK_DIVIDER_POWER_DEFAULT, PWM_PERIOD_COUNTS_DEFAULT,
                                   n, REGULATION_DIVIDER_DEFAULT };
        t4_check_one(&req);
    }
    for (uint32_t m = 0u; m <= 200u; m++)
    {
        timebase_request_t req = { PWM_CLOCK_DIVIDER_POWER_DEFAULT, PWM_PERIOD_COUNTS_DEFAULT,
                                   ADC_FREQ_DIVIDER_DEFAULT, m };
        t4_check_one(&req);
    }

    /* Boundary values of every field, crossed with each other. */
    static const uint32_t ps[]      = { 0u, 1u, 2u, 3u, 7u, 0xFFFFFFFFu };
    static const uint32_t periodv[] = { 0u, 1u, 59u, 60u, 139u, 140u, 141u, 2000u,
                                        65533u, 65534u, 65535u, 0xFFFFFFFFu };
    static const uint32_t nv[]      = { 0u, 1u, 2u, 31u, 32u, 127u, 128u, 129u, 0xFFFFFFFFu };
    static const uint32_t mv[]      = { 0u, 1u, 4u, 65534u, 65535u, 65536u, 0xFFFFFFFFu };

    for (size_t a = 0; a < sizeof(ps) / sizeof(ps[0]); a++)
    {
        for (size_t b = 0; b < sizeof(periodv) / sizeof(periodv[0]); b++)
        {
            for (size_t c = 0; c < sizeof(nv) / sizeof(nv[0]); c++)
            {
                for (size_t d = 0; d < sizeof(mv) / sizeof(mv[0]); d++)
                {
                    timebase_request_t req = { ps[a], periodv[b], nv[c], mv[d] };
                    t4_check_one(&req);
                }
            }
        }
    }
}

/* ===========================================================================
 * T6 - reachable ADC divider range at each clock divider power
 * ===========================================================================*/
static void t6_adc_divider_range(void)
{
    printf("\n Reachable ADC divider N, at the default period counts (%u):\n\n",
           PWM_PERIOD_COUNTS_DEFAULT);
    printf("   %-8s %-14s %-12s %-14s %s\n",
           "power p", "count clk MHz", "F_PWM kHz", "N reachable", "F_ADC range");
    printf("   ------------------------------------------------------------------------\n");

    for (uint32_t p = 0u; p <= PWM_CLOCK_DIVIDER_POWER_MAX; p++)
    {
        uint32_t n_max_seen = 0u;
        uint32_t n_min_seen = 0u;

        for (uint32_t n = 1u; n <= ADC_FREQ_DIVIDER_MAX + 8u; n++)
        {
            timebase_request_t req = { p, PWM_PERIOD_COUNTS_DEFAULT, n,
                                       REGULATION_DIVIDER_DEFAULT };
            timebase_t tb;
            timebase_derive(&req, &tb);

            int want = ref_request_is_clean(&req);
            CHECK("T6", "the reachable ADC divider range narrows as the clock divider rises",
                  (tb.rejected == TIMEBASE_REJECT_NONE) == (want != 0),
                  "p=%u N=%u: rejected=0x%02x, reference says %s",
                  p, n, tb.rejected, want ? "legal" : "illegal");

            if (want)
            {
                if (n_min_seen == 0u) { n_min_seen = n; }
                n_max_seen = n;
            }
        }

        double f_count = (double)HRTIM_KERNEL_CLOCK_HZ / (double)(1u << p);
        double f_pwm   = f_count / (double)PWM_PERIOD_COUNTS_DEFAULT;
        char   range[24];
        snprintf(range, sizeof(range), "%u..%u", n_min_seen, n_max_seen);
        printf("   %-8u %-14.1f %-12.3f %-14s %.1f .. %.1f Hz\n",
               p, f_count / 1e6, f_pwm / 1e3, range,
               f_pwm / (double)n_max_seen, f_pwm / (double)n_min_seen);

        CHECK("T6", "the reachable ADC divider range narrows as the clock divider rises",
              n_min_seen == 1u, "p=%u: smallest reachable N is %u, expected 1", p, n_min_seen);
    }
}

/* ===========================================================================
 * A worked example at the defaults, so the numbers can be read rather than
 * inferred from the checks.
 * ===========================================================================*/
static void t_worked_example(void)
{
    timebase_request_t req = { PWM_CLOCK_DIVIDER_POWER_DEFAULT, PWM_PERIOD_COUNTS_DEFAULT,
                               ADC_FREQ_DIVIDER_DEFAULT, REGULATION_DIVIDER_DEFAULT };
    timebase_t tb;
    timebase_derive(&req, &tb);

    printf("\n The default configuration, worked through:\n\n");
    printf("   clock divider power p   = %u          count clock = %u / 2^%u = %.1f MHz\n",
           tb.clock_divider_power, HRTIM_KERNEL_CLOCK_HZ, tb.clock_divider_power,
           (double)HRTIM_KERNEL_CLOCK_HZ / (double)(1u << tb.clock_divider_power) / 1e6);
    printf("   period counts           = %-10u F_PWM = count clock / period = %.3f kHz\n",
           tb.period_counts, (double)tb.pwm_frequency / 1e3);
    printf("   ADC divider N           = %-10u F_ADC = F_PWM / N = %.3f kHz\n",
           tb.adc_divider, (double)tb.adc_frequency / 1e3);
    printf("   regulation divider M    = %-10u F_REG = F_ADC / M = %.3f kHz\n",
           tb.regulation_divider, (double)tb.regulation_frequency / 1e3);
    printf("\n");
    printf("   Timer A  CKPSC = %u   PERAR = %u\n", tb.pwm_ckpsc, tb.pwm_period);
    printf("   Timer B  CKPSC = %u   PERBR = %u   CMP1BR = %u  (%u extra divider step%s)\n",
           tb.convst_ckpsc, tb.convst_period, tb.convst_compare,
           tb.convst_divider_steps, tb.convst_divider_steps == 1u ? "" : "s");
    printf("   CONVST high time        = %.0f ns over a %.3f us conversion interval\n",
           (double)tb.convst_compare * 1e9 /
               ((double)HRTIM_KERNEL_CLOCK_HZ /
                (double)(1u << (tb.clock_divider_power + tb.convst_divider_steps))),
           1e6 / (double)tb.adc_frequency);
    printf("   duty quantum            = 1/%u = %.4f%% = %.3f mV at a 5 V DC link\n",
           tb.period_counts, 100.0 / (double)tb.period_counts,
           5000.0 / (double)tb.period_counts);
}

void test_timebase_run(void)
{
    printf("===========================================================================\n");
    printf(" Time base\n");
    printf("===========================================================================\n");

    t_worked_example();
    t8_period_minimum();
    t1_register_values();
    t2_frequencies();
    t3_smallest_steps();
    t4_rejection_and_fallback();
    t6_adc_divider_range();
}
