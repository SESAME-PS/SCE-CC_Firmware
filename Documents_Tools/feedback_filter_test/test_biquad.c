/*
 * test_biquad.c
 *
 * The module's own check families: is the table the filter it says it is, does
 * the code implement the transfer function it documents, does priming do what it
 * promises, and does the section stay well behaved for as long as anyone cares
 * to run it.
 *
 * Every expected value here is derived in double precision from the
 * mathematical definition - a bilinear Butterworth design, or H(z) evaluated on
 * the unit circle - and never read back out of the module under test. The one
 * place that distinction earns its keep is family B1: the table this module
 * replaces was a correct Butterworth designed at the wrong sample rate, and only
 * a check that recomputes the design catches that. Comparing the table to
 * itself would have passed for years, as it did.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "biquad.h"
#include "harness.h"
#include "model.h"
#include "timebase_config.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* The sample rate the default timing chain produces, derived from the REAL
 * configuration header rather than restated. Used only to report corners in Hz;
 * nothing the module does depends on it. */
#define F_ADC_DEFAULT   (PWM_FREQUENCY_HZ_DEFAULT / (double)ADC_FREQ_DIVIDER_DEFAULT)

/* The ADC is 18-bit bipolar, so a raw count is an integer in this range. */
#define ADC_COUNT_MIN   (-131072)
#define ADC_COUNT_MAX   ( 131071)

/* Impulse response length. The narrowest entry's poles have radius 0.9659, so
 * 4096 samples leaves 0.9659^4096 = e^-142 of the response untruncated, i.e.
 * nothing that a double can represent. */
#define IMPULSE_TAPS    4096

/* "fs/N" from the row's own divisor, so a table change cannot leave a stale
 * label behind. Rotating buffers because printf may call this twice in one
 * statement. */
static const char *corner_name(biquad_corner_t c)
{
    static char slot[4][16];
    static int  next = 0;
    char       *out  = slot[next];

    next = (next + 1) & 3;
    snprintf(out, sizeof(slot[0]), "fs/%u", (unsigned)biquad_corner_divisor(c));
    return out;
}

/* --------------------------------------------------------------------------
 * Helpers
 * --------------------------------------------------------------------------*/

/* The -3 dB frequency of a coefficient set, found by bisection on |H|. */
static double measured_corner_ratio(const biquad_coeffs_t *c)
{
    double lo = 1e-6, hi = 0.5;
    double target = 1.0 / sqrt(2.0);

    for (int i = 0; i < 80; i++)
    {
        double mid = 0.5 * (lo + hi);
        if (cplx_abs(resp_biquad_coeffs(c, mid)) > target) { lo = mid; } else { hi = mid; }
    }
    return 0.5 * (lo + hi);
}

/* Sum of the five coefficients. Unity DC gain makes this exactly one in the
 * design; how far the float32 table is from one is the rounding residual. */
static double coeff_sum(const biquad_coeffs_t *c)
{
    return (double)c->b0 + (double)c->b1 + (double)c->b2 + (double)c->a1 + (double)c->a2;
}

/* How far a coefficient set's DC gain is from unity.
 *
 * This is NOT the coefficient-sum residual, and the difference matters. The DC
 * gain is (b0+b1+b2) / (1-a1-a2), and for the narrow entries the denominator is
 * a small difference of numbers near two - 0.0023 for fs/128 - so a rounding of
 * a1 in the last float32 bit is divided by 0.0023 on its way to the gain. The
 * sum residual is 2.7e-08 there and the gain error is 1.2e-05, four hundred
 * times larger. Every bound below that involves DC behaviour uses this. */
static double dc_gain_error(const biquad_coeffs_t *c)
{
    return fabs(cplx_abs(resp_biquad_coeffs(c, 0.0)) - 1.0);
}

/* The bound that rounding of THIS coefficient set puts on its DC gain: one
 * float32 ulp on each denominator coefficient, amplified by the same small
 * denominator. Derived per entry rather than picked, so a table entry whose
 * conditioning is genuinely worse fails instead of forcing the tolerance up. */
static double dc_gain_bound(const biquad_coeffs_t *c)
{
    double flt_eps = 1.1920928955078125e-07;
    double denom   = 1.0 - (double)c->a1 - (double)c->a2;
    double coeffs  = 1.0 + fabs((double)c->a1) + fabs((double)c->a2);
    return 4.0 * flt_eps * coeffs / fabs(denom);
}

/* --------------------------------------------------------------------------
 * B1 - the coefficient table against an independent design
 * --------------------------------------------------------------------------*/
static void check_table(void)
{
    static const char *coeff_name[5] = { "b0", "b1", "b2", "a1", "a2" };

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        biquad_corner_t        corner = (biquad_corner_t)i;
        const biquad_coeffs_t *c      = &biquad_corner_table[i].coeffs;
        double                 ratio  = 1.0 / (double)biquad_corner_divisor(corner);
        double                 want[5];
        double                 got[5]  = { (double)c->b0, (double)c->b1, (double)c->b2,
                                           (double)c->a1, (double)c->a2 };

        design_butterworth2(ratio, want);

        /* The table holds float32, so it can only be as close to the design as
         * float32 allows. 1e-6 relative is about eight times float32's epsilon -
         * tight enough that a transcription error, a wrong sample rate or a
         * literal written to too few significant digits cannot hide, and loose
         * enough that rounding cannot fail it. (It caught all three: the wrong
         * sample rate is what this module was written to end, and the short
         * literal is what the first draft of the fifteen-row table shipped.)
         *
         * The absolute floor matters for exactly one coefficient: a1 is
         * identically zero at fs/4, where K = tan(pi/4) = 1 makes 1 - K^2
         * vanish, and the design computes it as 1e-16 of double rounding. A
         * purely relative test on a value whose true magnitude is zero always
         * fails. */
        for (int k = 0; k < 5; k++)
        {
            double diff = fabs(got[k] - want[k]);
            double tol  = 1e-6 * fabs(want[k]) + 1e-12;
            CHECK("B1", "table is a bilinear Butterworth at the stated ratio",
                  diff <= tol,
                  "%s %s: table %.9g, independent design %.9g (off by %.3g, tol %.3g)",
                  corner_name(corner), coeff_name[k], got[k], want[k], diff, tol);
        }

        /* And the ratio it was designed at is the one the enumerator names. The
         * predecessor table failed exactly here: every entry was a correct
         * Butterworth, designed at 10 kHz and run at 7.5 kHz. */
        double measured = measured_corner_ratio(c);
        CHECK("B2", "the -3 dB point lands on the entry's design ratio",
              fabs(measured - ratio) / ratio < 1e-5,
              "%s: -3 dB at fs*%.8f, entry claims fs*%.8f",
              corner_name(corner), measured, ratio);

        /* Unity DC gain, so inserting the filter cannot introduce a calibration
         * error. Checked twice over: as |H(1)| against the bound float32
         * rounding puts on THIS entry, and as the coefficient sum, which is
         * unity in exact arithmetic and is what priming leans on. */
        CHECK("B3", "DC gain is unity to what float32 coefficients allow",
              dc_gain_error(c) <= dc_gain_bound(c),
              "%s: DC gain error %.3g, rounding bound %.3g",
              corner_name(corner), dc_gain_error(c), dc_gain_bound(c));
        CHECK("B3", "DC gain is unity to what float32 coefficients allow",
              fabs(coeff_sum(c) - 1.0) < 1e-6,
              "%s: coefficient sum = %.9f", corner_name(corner), coeff_sum(c));

        /* Stable by construction: both poles strictly inside the unit circle.
         * The pole radius of  1 - a1 z^-1 - a2 z^-2  is sqrt(-a2) whenever the
         * poles are complex, which for a Butterworth they always are. */
        double radius = sqrt(-(double)c->a2);
        CHECK("B4", "poles are strictly inside the unit circle",
              radius < 0.999 && radius > 0.0,
              "%s: pole radius %.9f", corner_name(corner), radius);
    }
}

/* --------------------------------------------------------------------------
 * B5 - the module's measured response against its own transfer function
 *
 * This is the check that catches a sign-convention error, and it catches it by
 * MEASURING: the response comes out of running biquad_step() over an impulse,
 * and is compared against H(e^jw) evaluated independently from the same
 * coefficients. Reading the header cannot do this.
 * --------------------------------------------------------------------------*/
static void check_response(void)
{
    double *taps = malloc(IMPULSE_TAPS * sizeof(double));

    printf("\n");
    printf(" Measured response against H(e^jw)\n");
    printf(" ---------------------------------\n");
    printf("  %-8s %14s %14s %12s\n", "entry", "worst |dH|", "bound", "worst phase");
    printf("  --------------------------------------------------------\n");

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        biquad_corner_t        corner = (biquad_corner_t)i;
        const biquad_coeffs_t *c      = &biquad_corner_table[i].coeffs;

        /* How far the module's float32 run may sit from its own transfer
         * function. The impulse response is accumulated by the recurrence, so
         * its error is float32 rounding amplified by the section's conditioning,
         * 1/(1-r)^2 - the same mechanism and the same bound as the step response
         * in B10, which is the running sum of this. A flat tolerance here would
         * really be a test of which entry it was applied to: 1/(1-r)^2 is 3 at
         * fs/4 and 13,500 at fs/512.
         *
         * The measured figures are printed beside it, so the real margin is
         * visible rather than hidden behind the bound. The tight gate on the
         * structure is B6 below - a sign error moves the phase by tens of
         * degrees, and no conditioning argument covers that. */
        double flt_eps = 1.1920928955078125e-07;
        double radius  = sqrt(-(double)c->a2);
        double bound   = 8.0 * flt_eps / ((1.0 - radius) * (1.0 - radius));
        double worst_h = 0.0, worst_p = 0.0;

        if (bound < 1e-6) { bound = 1e-6; }

        module_impulse(corner, taps, IMPULSE_TAPS);

        for (int k = 0; k <= 500; k++)
        {
            double r    = 0.5 * (double)k / 500.0;
            cplx_t meas = dtft(taps, IMPULSE_TAPS, r);
            cplx_t want = resp_biquad_coeffs(c, r);

            double dre = meas.re - want.re;
            double dim = meas.im - want.im;
            double err = sqrt(dre * dre + dim * dim);

            if (err > worst_h) { worst_h = err; }

            CHECK("B5", "measured impulse response matches H(e^jw)",
                  err < bound,
                  "%s at r=%.4f: |dH| %.3g exceeds %.3g - measured (%.9f,%.9f), H (%.9f,%.9f)",
                  corner_name(corner), r, err, bound,
                  meas.re, meas.im, want.re, want.im);

            /* Phase, where there is enough signal for a phase to mean anything.
             * A wrong sign on a1 or a2 shows up here as tens of degrees. */
            if (cplx_abs(want) > 1e-2)
            {
                double dphase = (cplx_arg(meas) - cplx_arg(want)) * 180.0 / M_PI;
                while (dphase >  180.0) { dphase -= 360.0; }
                while (dphase < -180.0) { dphase += 360.0; }
                if (fabs(dphase) > worst_p) { worst_p = fabs(dphase); }
                CHECK("B6", "measured phase matches arg H(e^jw)",
                      fabs(dphase) < 0.05,
                      "%s at r=%.4f: phase error %.4f deg",
                      corner_name(corner), r, dphase);
            }
        }

        printf("  %-8s %14.3g %14.3g %11.4f deg\n",
               corner_name(corner), worst_h, bound, worst_p);
    }

    free(taps);
}

/* --------------------------------------------------------------------------
 * B7/B8 - priming
 * --------------------------------------------------------------------------*/
static void check_priming(void)
{
    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        biquad_corner_t corner = (biquad_corner_t)i;
        biquad_t        filter;
        long            inexact = 0;

        /* Every raw count the ADC can produce. Priming has to be exact for all
         * of them, not for a representative sample: enabling the regulator picks
         * whatever the output happens to be sitting at. */
        for (int32_t count = ADC_COUNT_MIN; count <= ADC_COUNT_MAX; count++)
        {
            float x = (float)count;

            biquad_init(&filter, corner);
            biquad_prime(&filter, x);

            float y = biquad_step(&filter, x);

            if (y != x) { inexact++; }
        }

        CHECK("B7", "primed, the first output is the input BIT FOR BIT",
              inexact == 0,
              "%s: %ld of %d raw counts came back changed",
              corner_name(corner), inexact, ADC_COUNT_MAX - ADC_COUNT_MIN + 1);

        /* And the primed state is a steady state, not merely a starting point:
         * held at a constant, the output must not walk.
         *
         * Two things bound the walk and both are derived rather than picked.
         * The first is the DC gain error: the section settles on H(DC)*x, not on
         * x. The second is the arithmetic's own noise floor, which for a section
         * whose poles sit at radius r is amplified by roughly 1/(1-r)^2 - and at
         * the narrowest entry r is 0.9659, so that factor is 860. Bounding this
         * by the coefficient-sum residual instead would be wrong by two orders
         * of magnitude and would be measuring the wrong thing. */
        const biquad_coeffs_t *cf      = &biquad_corner_table[i].coeffs;
        double                 flt_eps = 1.1920928955078125e-07;
        double                 radius  = sqrt(-(double)cf->a2);
        double                 floor_  = 4.0 * flt_eps / ((1.0 - radius) * (1.0 - radius));
        double                 bound   = dc_gain_error(cf) + floor_;

        for (int s = 0; s < 4; s++)
        {
            const float samples[4] = { 1.0f, -1.0f, 65536.0f, -131072.0f };
            float       x          = samples[s];
            float       y          = x;

            biquad_init(&filter, corner);
            biquad_prime(&filter, x);

            for (int n = 0; n < 200000; n++)
            {
                y = biquad_step(&filter, x);
            }

            double drift = fabs((double)y - (double)x) / fabs((double)x);
            CHECK("B8", "the primed state is a steady state over a long run",
                  drift <= bound,
                  "%s at x=%.0f: drifted %.3g, derived bound %.3g "
                  "(DC gain error %.3g, noise floor %.3g)",
                  corner_name(corner), (double)x, drift, bound,
                  dc_gain_error(cf), floor_);
        }
    }
}

/* --------------------------------------------------------------------------
 * B17 - priming does not depend on what the compiler does about FMA
 *
 * Family B7 checks the module as this compiler built it, and that is not the
 * whole claim. Priming works because  b0*x  and  x - b0*x  cancel, and how
 * exactly they cancel depends on whether each product is fused with the add or
 * subtract next to it - one rounding, or two.
 *
 * Written as ordinary expressions, that choice belongs to the optimiser, and it
 * may make it differently in the two places: they sit in different translation
 * units and are only ever compiled together by inlining. Three of the four
 * combinations are exact. The fourth - prime NOT fused while the step IS -
 * returns the input off by one ulp for about one raw count in sixty.
 *
 * Neither end of the toolchain can see that. Cortex-M7 at -O3 fuses both, and an
 * x86-64 host without FMA fuses neither, so the harness would have passed and
 * the target would have been correct, on an agreement nothing enforced.
 *
 * The module therefore names the fused operation explicitly with fmaf() in both
 * places, which costs nothing on a target whose compiler was emitting exactly
 * that. This family holds the reasoning up: the two models the module can
 * actually produce are gated exact, and the mixed cases are measured and printed
 * so the fmaf() is visibly load-bearing rather than decorative.
 * --------------------------------------------------------------------------*/

/* Forces a float rounding and blocks the compiler from fusing across it, so the
 * "not fused" models really are not fused. */
static float rounded(float v)
{
    volatile float t = v;
    return t;
}

static int prime_step_exact(const biquad_coeffs_t *c, float x,
                            int prime_fused, int step_fused)
{
    float d1 = prime_fused ? fmaf(-c->b0, x, x)
                           : rounded(x - rounded(c->b0 * x));

    float y  = step_fused  ? fmaf(c->b0, x, d1)
                           : rounded(rounded(c->b0 * x) + d1);

    return y == x;
}

static void check_priming_contraction(void)
{
    /* Index by (step_fused << 1) | prime_fused. The module produces only the
     * two where both halves agree, because it names fmaf() in both. */
    static const char *model[4] =
        { "neither fused", "prime fused only", "step fused only", "both fused" };
    static const int   reachable[4] = { 1, 0, 0, 1 };

    printf("\n");
    printf(" Priming against the four ways a compiler may contract it\n");
    printf(" --------------------------------------------------------\n");
    printf("  %-8s %16s %18s %18s %14s\n",
           "entry", model[0], model[1], model[2], model[3]);
    printf("  ------------------------------------------------------------------------------------\n");

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        const biquad_coeffs_t *c = &biquad_corner_table[i].coeffs;
        long                   inexact[4];

        for (int m = 0; m < 4; m++)
        {
            inexact[m] = 0;

            for (int32_t count = ADC_COUNT_MIN; count <= ADC_COUNT_MAX; count += 3)
            {
                if (!prime_step_exact(c, (float)count, m & 1, (m >> 1) & 1))
                {
                    inexact[m]++;
                }
            }

            /* Only the two the module can produce are gated. The mixed cases are
             * measured; that they are NOT zero is the point of the fmaf(). */
            if (reachable[m])
            {
                CHECK("B17", "priming is exact under both contractions the module allows",
                      inexact[m] == 0,
                      "%s, %s: %ld raw counts came back changed",
                      corner_name((biquad_corner_t)i), model[m], inexact[m]);
            }
        }

        printf("  %-8s %16ld %18ld %18ld %14ld\n",
               corner_name((biquad_corner_t)i),
               inexact[0], inexact[1], inexact[2], inexact[3]);
    }

    printf("\n");
    printf("   Counts are raw ADC codes (of 87382 swept) whose primed first output came\n");
    printf("   back off by one ulp. The two outer columns are what the module produces -\n");
    printf("   it names fmaf() in both halves - and are gated at zero. The inner two are\n");
    printf("   what an ordinary `x - b0*x` would leave to the optimiser, and one of them\n");
    printf("   is wrong. Neither the target nor this host would have shown it.\n");
}

/* --------------------------------------------------------------------------
 * B9/B10 - reset, settling and overshoot
 * --------------------------------------------------------------------------*/
static void check_reset_and_settling(void)
{
    double overshoot[BIQUAD_CORNER_COUNT];

    printf("\n");
    printf(" Step response from reset\n");
    printf(" ------------------------\n");
    printf("  %-8s %11s %11s %12s %13s %12s %12s\n",
           "entry", "overshoot", "design", "1% settle", "prototype",
           "vs design", "bound");
    printf("  --------------------------------------------------------------------------------------\n");

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        biquad_corner_t corner = (biquad_corner_t)i;
        double          ratio  = 1.0 / (double)biquad_corner_divisor(corner);
        biquad_t        filter;

        /* Reset is not prime: from nothing, the first output is b0*x, which for
         * the default entry is 0.8% of the input. This is the transient the
         * regulator must not start a run on, and it is checked here so that
         * "reset and prime are different" is a tested property rather than a
         * naming convention. */
        biquad_init(&filter, corner);
        biquad_reset(&filter);
        float first = biquad_step(&filter, 1.0f);
        CHECK("B9", "reset starts from nothing, and is not a prime",
              fabs((double)first - (double)biquad_corner_table[i].coeffs.b0) < 1e-12,
              "%s: first output after reset %.9g, expected b0 = %.9g",
              corner_name(corner), (double)first, (double)biquad_corner_table[i].coeffs.b0);

        /* The analog prototype - damping ratio 1/sqrt(2) - overshoots exp(-pi)
         * and settles to 1% in 4.6/(zeta*wn). Both derived here, not looked up.
         *
         * But the prototype is NOT what the module is judged against, and over a
         * table reaching fs/4 that distinction stops being a footnote. The
         * bilinear transform preserves the FREQUENCY response, not the step
         * response, and the pre-warp that buys it stretches K = tan(pi*r)
         * against the prototype's pi*r - by 27% at fs/4. So the design's step
         * overshoot runs from 12.1% at fs/4 down to the prototype's 4.32% once
         * the corner is narrow enough for the warp to vanish. Every one of those
         * is a correct Butterworth in the domain the transform preserves, which
         * is what families B1 to B4 establish.
         *
         * The module is checked against the INDEPENDENTLY DESIGNED section run
         * in double, which is the thing it is supposed to be. What the prototype
         * is good for is checking that the family CONVERGES on it, which is done
         * across the whole table after this loop. */
        double zeta    = 1.0 / sqrt(2.0);
        double wn      = 2.0 * M_PI * ratio;                 /* rad per sample  */
        double predict = 4.6 / (zeta * wn);                  /* samples         */
        int    run     = (int)(20.0 * predict) + 200;

        double *want = malloc((size_t)run * sizeof(double));
        reference_step(ratio, want, run);

        double peak_want = 0.0, peak_got = 0.0;
        int    set_want  = -1,  set_got  = -1;
        double worst_dev = 0.0;

        biquad_init(&filter, corner);

        for (int n = 0; n < run; n++)
        {
            double got = (double)biquad_step(&filter, 1.0f);
            double dev = fabs(got - want[n]);

            if (got     > peak_got)  { peak_got  = got;     }
            if (want[n] > peak_want) { peak_want = want[n]; }
            if (dev     > worst_dev) { worst_dev = dev;     }
            if (fabs(got     - 1.0) > 0.01) { set_got  = n + 1; }
            if (fabs(want[n] - 1.0) > 0.01) { set_want = n + 1; }
        }

        free(want);

        /* How far float32 is allowed to be from the double reference. Two things
         * separate them and both scale the same way: the module's coefficients
         * are float32 roundings of the design, and its arithmetic rounds too.
         * A section whose poles sit at radius r amplifies either by about
         * 1/(1-r)^2 - 860 at the narrowest entry, 3 at the widest - so the bound
         * has to carry that factor or it is really a test of which entry it is
         * being applied to. */
        double flt_eps = 1.1920928955078125e-07;
        double radius  = sqrt(-(double)biquad_corner_table[i].coeffs.a2);
        double dev_max = 8.0 * flt_eps / ((1.0 - radius) * (1.0 - radius));

        overshoot[i] = (peak_want - 1.0) * 100.0;

        printf("  %-8s %10.2f%% %10.2f%% %11d %13.0f %12.2g %12.2g\n",
               corner_name(corner), (peak_got - 1.0) * 100.0,
               overshoot[i], set_got, predict, worst_dev, dev_max);

        CHECK("B10", "step response matches the independently designed section",
              worst_dev < dev_max,
              "%s: worst sample deviation %.3g from the double reference, bound %.3g",
              corner_name(corner), worst_dev, dev_max);

        /* The crossing of the 1% band is where the step response is flattest, so
         * a float32-vs-double difference of a few parts per million moves it by
         * several samples at the narrow entries without meaning anything. One
         * percent of the settling time, floored at one sample, is the tolerance
         * - i.e. the two agree about the settling time to within a percent. */
        int settle_slack = (set_want / 100) + 1;
        CHECK("B10", "step response matches the independently designed section",
              abs(set_got - set_want) <= settle_slack,
              "%s: settled to 1%% in %d samples, reference took %d (slack %d)",
              corner_name(corner), set_got, set_want, settle_slack);

        /* Whatever the pre-warp does to the overshoot, the design must still
         * settle in the time its own corner predicts. */
        CHECK("B11", "the design converges on the Butterworth it came from",
              set_want >= 0 && (double)set_want <= 2.5 * predict,
              "%s: settled to 1%% in %d samples, prototype predicts %.1f",
              corner_name(corner), set_want, predict);
    }

    /* Across the table: the overshoot must fall monotonically as the corner
     * narrows and the pre-warp shrinks, and must have reached the prototype's
     * exp(-pi) by the time the warp is negligible. This is the property that
     * makes the 12.1% at fs/4 a consequence of the transform rather than a
     * defect - a table with a genuinely wrong row would break the monotone run
     * rather than sit on it. */
    for (int i = 1; i < BIQUAD_CORNER_COUNT; i++)
    {
        CHECK("B11", "the design converges on the Butterworth it came from",
              overshoot[i] <= overshoot[i - 1] + 1e-6,
              "%s overshoots %.3f%%, more than the wider %s at %.3f%%",
              corner_name((biquad_corner_t)i), overshoot[i],
              corner_name((biquad_corner_t)(i - 1)), overshoot[i - 1]);
    }

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        /* Once the corner is at or below fs/16 the pre-warp is under 2%, and the
         * overshoot has to be the prototype's to within half a point. */
        if (biquad_corner_divisor((biquad_corner_t)i) >= 16u)
        {
            CHECK("B11", "the design converges on the Butterworth it came from",
                  overshoot[i] <= exp(-M_PI) * 100.0 + 0.5,
                  "%s overshoots %.3f%%, prototype %.3f%% and the pre-warp is small here",
                  corner_name((biquad_corner_t)i), overshoot[i], exp(-M_PI) * 100.0);
        }
    }
}

/* --------------------------------------------------------------------------
 * B11 - stability and conditioning
 * --------------------------------------------------------------------------*/
static void check_stability(void)
{
    printf("\n");
    printf(" Conditioning\n");
    printf(" ------------\n");

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        biquad_corner_t corner = (biquad_corner_t)i;
        biquad_t        filter;
        uint32_t        rng    = 12345u;

        /* A stable filter cannot amplify a bounded input by more than the L1
         * norm of its impulse response, so that is the bound - derived, and
         * derived per entry. */
        double  *taps = malloc(IMPULSE_TAPS * sizeof(double));
        double   l1   = 0.0;
        module_impulse(corner, taps, IMPULSE_TAPS);
        for (int k = 0; k < IMPULSE_TAPS; k++) { l1 += fabs(taps[k]); }
        free(taps);

        /* White input, full ADC scale. */
        biquad_init(&filter, corner);
        double worst = 0.0;
        for (int n = 0; n < 400000; n++)
        {
            rng = rng * 1664525u + 1013904223u;
            float x = ((float)(int32_t)(rng >> 8) / 8388608.0f - 1.0f) * 131072.0f;
            double y = fabs((double)biquad_step(&filter, x));
            if (y > worst) { worst = y; }
        }
        CHECK("B12", "bounded input gives bounded output, at the derived bound",
              worst <= l1 * 131072.0 * 1.001,
              "%s white: worst |y| %.3f, L1 bound %.3f",
              corner_name(corner), worst, l1 * 131072.0);

        /* A square wave at the worst rate for a lightly damped section - one
         * transition per settling time, so every edge lands on the ringing of
         * the last. */
        biquad_init(&filter, corner);
        int half = (int)(1.0 / (2.0 * (1.0 / (double)biquad_corner_divisor(corner))));
        worst = 0.0;
        for (int n = 0; n < 400000; n++)
        {
            float x = ((n / half) % 2) ? 131072.0f : -131072.0f;
            double y = fabs((double)biquad_step(&filter, x));
            if (y > worst) { worst = y; }
        }
        CHECK("B12", "bounded input gives bounded output, at the derived bound",
              worst <= l1 * 131072.0 * 1.001,
              "%s square: worst |y| %.3f, L1 bound %.3f",
              corner_name(corner), worst, l1 * 131072.0);

        /* No limit cycle. Drive the section hard, then take the input to zero
         * and leave it there: a section carrying a limit cycle keeps oscillating
         * forever, and a clean one decays away. This is the check the narrowest
         * entry, with its 0.9659 poles, exists to pass.
         *
         * The bound is the smallest NORMAL float32, 1.18e-38. Three of the five
         * entries do not reach a hard zero: they settle into a two-ulp cycle
         * among the denormals, around 1e-45, because at that scale the products
         * quantise and the recurrence stops shrinking. That is 41 decades below
         * one ADC count and 45 below full scale - it cannot be observed, it
         * cannot be integrated into anything, and the Cortex-M7 FPU handles
         * denormals in hardware so it cannot cost time either. Gating on
         * "exactly zero" would be gating on a property nobody needs; gating on
         * "no normal float survives" is the property that matters. The residue
         * is printed rather than hidden. */
        biquad_init(&filter, corner);
        for (int n = 0; n < 1000; n++)
        {
            (void)biquad_step(&filter, (n % 2) ? 131072.0f : -131072.0f);
        }
        float y = 0.0f;
        for (int n = 0; n < 400000; n++)
        {
            y = biquad_step(&filter, 0.0f);
        }
        printf("   %-8s zero-input residue after 400000 samples: %.3g%s\n",
               corner_name(corner), (double)y,
               (y == 0.0f) ? "" : "   (denormal)");
        CHECK("B13", "zero input decays below the smallest normal float",
              fabs((double)y) < 1.17549435e-38,
              "%s: still ringing at %.3g after 400000 zero samples",
              corner_name(corner), (double)y);
    }
}

/* --------------------------------------------------------------------------
 * B14/B15/B16 - the two selection rules and the init fallback
 * --------------------------------------------------------------------------*/
static void check_selection(void)
{
    /* --- the table itself is a strictly increasing geometric series --------
     * Everything below leans on that: the geometric-nearest search is only
     * meaningful if the divisors are ordered, and the fs/(8M) rule is only
     * meaningful if 8M lands on a real entry. */
    for (uint32_t i = 1u; i < (uint32_t)BIQUAD_CORNER_COUNT; i++)
    {
        CHECK("B14", "the divisor table is strictly increasing",
              biquad_corner_table[i].divisor > biquad_corner_table[i - 1u].divisor,
              "entry %u divisor %u is not above entry %u's %u",
              i, (unsigned)biquad_corner_table[i].divisor,
              i - 1u, (unsigned)biquad_corner_table[i - 1u].divisor);

        /* Half an octave, give or take: every step is between 1.3x and 1.6x, so
         * no gap in the table is a surprise to somebody reading the ends of it. */
        double step = (double)biquad_corner_table[i].divisor
                    / (double)biquad_corner_table[i - 1u].divisor;
        CHECK("B14", "the divisor table is strictly increasing",
              step > 1.3 && step < 1.6,
              "entry %u is %.3fx the previous, outside the half-octave grid",
              i, step);
    }

    /* --- selection by requested divisor: geometric nearest ---------------- */
    for (uint32_t request = 0u; request <= 4096u; request++)
    {
        biquad_corner_t got  = biquad_corner_for_divisor(request);
        uint32_t        best = 0u;

        /* Independently: minimise the absolute log-ratio, which is what
         * "geometrically nearest" means, computed a different way from the
         * module's integer midpoint comparison. */
        if (request == 0u)
        {
            best = 0u;
        }
        else
        {
            double bestdist = 1e30;
            for (uint32_t i = 0u; i < (uint32_t)BIQUAD_CORNER_COUNT; i++)
            {
                double dist = fabs(log((double)request
                                       / (double)biquad_corner_table[i].divisor));
                if (dist < bestdist - 1e-12) { bestdist = dist; best = i; }
            }
        }

        CHECK("B15", "a requested divisor picks the geometrically nearest entry",
              (uint32_t)got == best,
              "request %u gave %s, geometrically nearest is %s",
              request, corner_name(got), corner_name((biquad_corner_t)best));
    }

    /* The exact divisors must of course map to themselves - the property an
     * operator typing "32" is relying on. */
    for (uint32_t i = 0u; i < (uint32_t)BIQUAD_CORNER_COUNT; i++)
    {
        biquad_corner_t got = biquad_corner_for_divisor(biquad_corner_table[i].divisor);
        CHECK("B15", "a requested divisor picks the geometrically nearest entry",
              (uint32_t)got == i,
              "exact request %u gave %s",
              (unsigned)biquad_corner_table[i].divisor, corner_name(got));
    }

    /* --- selection by regulation divider: the fs/(8M) rule ---------------- */
    static const struct { uint32_t m; uint32_t want_divisor; } exact[] = {
        {   1u,   8u },
        {   2u,  16u },
        {   4u,  32u },
        {   8u,  64u },
        {  16u, 128u },
        {  32u, 256u },
        {  64u, 512u },
    };

    for (size_t i = 0; i < sizeof(exact) / sizeof(exact[0]); i++)
    {
        biquad_corner_t got = biquad_corner_for_regulation_divider(exact[i].m);
        CHECK("B16", "fs/(8M) maps the regulation divider to the paired entry",
              biquad_corner_divisor(got) == exact[i].want_divisor,
              "M=%u gave %s, expected fs/%u",
              exact[i].m, corner_name(got), exact[i].want_divisor);
    }

    /* Everything else rounds M DOWN to a power of two, and the whole reachable
     * range clamps into the table rather than off the end of it. */
    for (uint32_t m = 0u; m <= 4096u; m++)
    {
        biquad_corner_t got   = biquad_corner_for_regulation_divider(m);
        uint32_t        floor = 1u;
        while ((floor * 2u) <= m && floor < 64u) { floor *= 2u; }

        CHECK("B16", "fs/(8M) maps the regulation divider to the paired entry",
              got == biquad_corner_for_divisor(8u * floor),
              "M=%u gave %s, expected the entry for fs/%u",
              m, corner_name(got), 8u * floor);
        CHECK("B15", "a requested divisor picks the geometrically nearest entry",
              (unsigned)got < (unsigned)BIQUAD_CORNER_COUNT,
              "M=%u gave %d", m, (int)got);
    }

    /* An out-of-range corner falls back to the default rather than leaving the
     * instance holding zeros, which would output silence and look like a dead
     * measurement chain. */
    biquad_t filter;
    biquad_init(&filter, (biquad_corner_t)BIQUAD_CORNER_COUNT);
    CHECK("B18", "an out-of-range corner falls back to the default",
          filter.coeffs.b0 == biquad_corner_table[BIQUAD_CORNER_DEFAULT].coeffs.b0,
          "out-of-range corner did not fall back to the default");

    biquad_init(&filter, (biquad_corner_t)-1);
    CHECK("B18", "an out-of-range corner falls back to the default",
          filter.coeffs.b0 == biquad_corner_table[BIQUAD_CORNER_DEFAULT].coeffs.b0,
          "negative corner did not fall back to the default");
}

/* --------------------------------------------------------------------------
 * Reporting
 * --------------------------------------------------------------------------*/
static void print_table(void)
{
    printf("\n");
    printf("===========================================================================\n");
    printf(" The coefficient table\n");
    printf("===========================================================================\n");
    printf("\n");
    printf(" Corners are ratios. The Hz column is what the default timing chain -\n");
    printf(" %.0f Hz sampling - happens to make of them, and it moves when the ADC\n",
           F_ADC_DEFAULT);
    printf(" divider does, exactly as the boxcar's sixteen SAMPLES of memory did.\n");
    printf("\n");
    printf("  %-7s %10s %9s %12s %12s %12s %12s %9s %9s %9s\n",
           "entry", "fc/fs", "Hz", "b0 = b2", "b1", "a1", "a2",
           "pole r", "sum-1", "DCgain-1");
    printf("  ---------------------------------------------------------------------------------------------------------------\n");

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        const biquad_coeffs_t *c     = &biquad_corner_table[i].coeffs;
        double                 ratio = 1.0 / (double)biquad_corner_divisor((biquad_corner_t)i);
        printf("  %-7s %10.7f %9.2f %12.9f %12.9f %12.9f %12.9f %9.6f %9.1e %9.1e%s\n",
               corner_name((biquad_corner_t)i), ratio, ratio * F_ADC_DEFAULT,
               (double)c->b0, (double)c->b1, (double)c->a1, (double)c->a2,
               sqrt(-(double)c->a2), coeff_sum(c) - 1.0, dc_gain_error(c),
               (i == BIQUAD_CORNER_DEFAULT) ? "  <- default" : "");
    }
    printf("\n");
    printf("   DCgain-1 is the sum residual divided by (1 - a1 - a2), which is 0.0023 at\n");
    printf("   the narrowest entry - so a last-bit rounding of a1 becomes 1.2e-05 of gain\n");
    printf("   error there. 12 ppm, against the AD7606C's own 0.5%% gain error.\n");
}

static void print_priming_note(void)
{
    /* Priming exactness holds for raw counts, which are integers, and family B7
     * gates every one of them. Whether it also holds for arbitrary reals is a
     * different question with a different answer, and the honest place to say so
     * is next to the measurement. */
    biquad_t filter;
    long     real_tried = 0, real_inexact = 0;
    long     int_tried  = 0, int_inexact  = 0;

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        for (long k = -200000; k <= 200000; k++)
        {
            float x = (float)k * 0.3701f;      /* nothing special, just not an integer */
            biquad_init(&filter, (biquad_corner_t)i);
            biquad_prime(&filter, x);
            if (biquad_step(&filter, x) != x) { real_inexact++; }
            real_tried++;

            x = (float)k;
            biquad_init(&filter, (biquad_corner_t)i);
            biquad_prime(&filter, x);
            if (biquad_step(&filter, x) != x) { int_inexact++; }
            int_tried++;
        }
    }

    printf("\n");
    printf(" Priming exactness\n");
    printf(" -----------------\n");
    printf("   integer inputs, all five entries: %ld of %ld came back changed\n",
           int_inexact, int_tried);
    printf("   arbitrary non-integer inputs:     %ld of %ld came back off by an ulp\n",
           real_inexact, real_tried);
    printf("\n");
    printf("   The first is what the firmware needs and family B7 gates it over every\n");
    printf("   raw count the 18-bit ADC can produce. The second is reported, not gated:\n");
    printf("   the cancellation is exact whenever the tie in x - b0*x rounds back to x,\n");
    printf("   which it does for every x with an even mantissa - that is every integer\n");
    printf("   below 2^23, and the ADC produces nothing else.\n");
}

static void write_response_csv(void)
{
    FILE *f = fopen("filter_response.csv", "w");
    if (f == NULL) { return; }

    fprintf(f, "f_over_fs,hz_at_default_fadc");
    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        fprintf(f, ",%s_db,%s_lag_deg", corner_name((biquad_corner_t)i),
                corner_name((biquad_corner_t)i));
    }
    fprintf(f, ",boxcar16_db,boxcar16_lag_deg\n");

    resp_ctx_t box = resp_ctx_boxcar(16);

    for (int k = 0; k <= 2000; k++)
    {
        double r = 0.5 * (double)k / 2000.0;
        fprintf(f, "%.8f,%.4f", r, r * F_ADC_DEFAULT);
        for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
        {
            resp_ctx_t ctx = resp_ctx_biquad((biquad_corner_t)i);
            fprintf(f, ",%.6f,%.6f", fig_gain_db(&ctx, r), fig_lag_deg(&ctx, r));
        }
        fprintf(f, ",%.6f,%.6f\n", fig_gain_db(&box, r), fig_lag_deg(&box, r));
    }

    fclose(f);
    printf("\n   wrote filter_response.csv (2001 points, all five entries + the boxcar)\n");
}

void test_biquad_run(void)
{
    print_table();
    check_table();
    check_response();
    check_priming();
    check_priming_contraction();
    check_reset_and_settling();
    check_stability();
    check_selection();
    print_priming_note();
    write_response_csv();
}
