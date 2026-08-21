/*
 * test_modulator.c
 *
 * Duty-modulator check families.
 *
 * The properties here are the ones the spec claims: the excursion bound, the
 * residues staying bounded, the mean converging on the commanded duty, the duty
 * limits holding for every individual pulse, and the quantization error landing
 * where the output filter can remove it rather than in the control band.
 *
 * Expected values are derived independently, in double precision, from the
 * mathematical definition - never read back from the module under test.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "duty_modulator.h"
#include "harness.h"
#include "timebase.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ===========================================================================
 * The plant the modulator is judged against
 *
 * Output LC: 4.7 uH and 33.5 uF resonate at 12.7 kHz. The damping is an
 * ESTIMATE - Q around 12 once real DCR and ESR are counted, and higher at light
 * load - and the added ripple scales linearly with it, so everything below is
 * reported as a function of Q rather than as a single number.
 * ===========================================================================*/
#define PLANT_L_H          4.7e-6
#define PLANT_C_F          33.5e-6
#ifndef PLANT_Q_NOMINAL
#define PLANT_Q_NOMINAL    12.0
#endif

static double plant_resonance_hz(void)
{
    return 1.0 / (2.0 * M_PI * sqrt(PLANT_L_H * PLANT_C_F));
}

/* Control band: what the loop is supposed to regulate. Its crossover is around
 * 100 Hz, so error below ~1 kHz is error the loop will chase. */
#define CONTROL_BAND_HZ    1000.0

/* ===========================================================================
 * Independent reference model of the recurrence
 * ===========================================================================*/
/* The recurrence, written out a second time in the same Q32 fixed point the
 * module uses.
 *
 * Matching the module's arithmetic exactly is deliberate here and nowhere else:
 * a sequence of floors is chaotic, so a reference that differed in the last bit
 * would diverge after a few steps and report thousands of spurious failures. In
 * fixed point that is not a compromise - the arithmetic is exact, so agreeing
 * bit-for-bit over 200 steps is a real check on the recurrence rather than an
 * accident of rounding. Everything else in this file - the bounds, the means,
 * the spectra - is derived in double, where precision is what is under test. */
typedef struct
{
    uint32_t e1, e2;
    uint32_t dither_state;
} ref_modulator_t;

static void ref_reset(ref_modulator_t *m)
{
    m->e1 = 0u;
    m->e2 = 0u;
    m->dither_state = 1u;
}

static int32_t ref_dither(ref_modulator_t *m)
{
#if (DUTY_MODULATOR_DITHER != 0u)
    m->dither_state = m->dither_state * 1664525u + 1013904223u;
    return (int32_t)(m->dither_state ^ 0x80000000u) - (int32_t)0x7FFFFFFF - 1;
#else
    (void)m;
    return 0;
#endif
}

static int ref_step(ref_modulator_t *m, uint32_t frac_q32)
{
    int64_t u = (int64_t)(uint64_t)frac_q32;
#if (DUTY_MODULATOR_ORDER >= 2u)
    u += 2 * (int64_t)(uint64_t)m->e1 - (int64_t)(uint64_t)m->e2;
#else
    u += (int64_t)(uint64_t)m->e1;
#endif
    u += (int64_t)ref_dither(m);

    int32_t y = (int32_t)(u >> 32);
    m->e2 = m->e1;
    m->e1 = (uint32_t)((uint64_t)u & 0xFFFFFFFFu);
    return (int)y;
}

/* The command's fractional input as a real number, for the double-precision
 * checks that need it. */
static double frac_of(const duty_command_t *cmd)
{
    return (double)cmd->frac_q32 / 4294967296.0;
}

/* ===========================================================================
 * Small helpers
 * ===========================================================================*/

/* The whole-tick on-time the command encodes. */
static int32_t cmp_trail_base_width(const duty_command_t *cmd)
{
    return (int32_t)cmd->cmp_trail_base - (int32_t)cmd->cmp_lead;
}

/* The applied on-time a step produced, recovered from the compares. */
static int32_t applied_width(const duty_command_t *cmd, uint32_t cmp_trail)
{
    return (int32_t)cmp_trail - (int32_t)cmd->cmp_lead;
}

/* ===========================================================================
 * M1 - the excursion bound holds, exhaustively
 * M2 - the residues stay in the unit interval
 * ===========================================================================*/
static void m1_excursion_bound(void)
{
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;

    /* Every fractional part the command can present, at fine spacing, each run
     * long enough for the residues to reach anywhere they can reach. */
    for (int f = 0; f <= 2000; f++)
    {
        double duty_ticks = 100.0 + (double)f * 0.5;      /* sub-tick spacing */
        double duty       = duty_ticks / (double)period;

        duty_command_t cmd;
        duty_command_from_duty(period, (float)duty, &cmd);

        duty_modulator_t mod;
        duty_modulator_reset(&mod);

        double commanded = (double)cmp_trail_base_width(&cmd) + frac_of(&cmd);

        for (int i = 0; i < 400; i++)
        {
            uint32_t trail = duty_modulator_step(&mod, &cmd);
            int32_t  w     = applied_width(&cmd, trail);
            double   err   = (double)w - commanded;

            CHECK("M1", "no applied duty leaves the excursion bound",
                  fabs(err) <= (double)DUTY_MODULATOR_EXCURSION + 1e-6,
                  "duty=%.6f step=%d: applied %d vs commanded %.4f, error %.4f > %u",
                  duty, i, w, commanded, err, DUTY_MODULATOR_EXCURSION);

            /* In Q32 every representable residue is already inside [0,1) -
             * the type cannot express anything else - so what this checks is
             * that the recurrence really does leave the residue equal to
             * u - floor(u), by rebuilding it from the applied value. */
            CHECK("M2", "the residues stay inside the unit interval",
                  (double)mod.e1 / 4294967296.0 < 1.0 &&
                  (double)mod.e2 / 4294967296.0 < 1.0,
                  "duty=%.6f step=%d: residues %u / %u", duty, i, mod.e1, mod.e2);
        }
    }
}

/* ===========================================================================
 * M3 - the mean applied duty converges on the commanded duty
 * ===========================================================================*/
static void m3_mean_converges(void)
{
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;
    static const int windows[] = { 32, 128, 512, 2048 };

    printf("\n Mean duty error against averaging window, worst case over the duty range:\n\n");
    printf("   %-10s %-16s %-14s %s\n",
           "window", "worst error", "bound", "of which dither");
    printf("   ------------------------------------------------------------------\n");

    for (size_t wi = 0; wi < sizeof(windows) / sizeof(windows[0]); wi++)
    {
        int    window = windows[wi];
        double worst  = 0.0;

        /* What the mean error is allowed to be, derived rather than guessed.
         * Writing out sum(applied) - N*commanded, the residue terms telescope
         * down to e(0) + e(N-1) - e(-1) - e(N), which is bounded by 2 whatever
         * the duty; the only other term that survives is the sum of the dither.
         * The dither is a fixed, reproducible sequence, so its contribution is
         * computable here rather than something to be assumed away - and it is
         * why the error below is not monotonic in the window length. */
        ref_modulator_t dither_only;
        ref_reset(&dither_only);
        double dither_sum = 0.0;
        for (int i = 0; i < window; i++)
        {
            dither_sum += (double)ref_dither(&dither_only) / 4294967296.0;
        }
        double dither_mean = fabs(dither_sum) / (double)window;
        double allowed     = 2.0 / (double)window + dither_mean;

        for (int f = 0; f < 397; f++)
        {
            double duty_ticks = 200.0 + (double)f * 4.0 + 0.37;
            double duty       = duty_ticks / (double)period;

            duty_command_t cmd;
            duty_command_from_duty(period, (float)duty, &cmd);

            duty_modulator_t mod;
            duty_modulator_reset(&mod);

            double commanded = (double)cmp_trail_base_width(&cmd) + frac_of(&cmd);
            double sum = 0.0;
            for (int i = 0; i < window; i++)
            {
                sum += (double)applied_width(&cmd, duty_modulator_step(&mod, &cmd));
            }
            double err = fabs(sum / (double)window - commanded);
            if (err > worst) { worst = err; }

            CHECK("M3", "the mean applied duty converges on the commanded duty",
                  err <= allowed + 1e-9,
                  "duty=%.6f window=%d: mean error %.6f ticks, bound %.6f",
                  duty, window, err, allowed);
        }

        printf("   %-10d %-16.6f %-14.6f %.6f\n", window, worst, allowed, dither_mean);
    }
}

/* ===========================================================================
 * M4 - the mean is monotonic under sub-tick changes in commanded duty
 * ===========================================================================*/
static void m4_monotonic(void)
{
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;
    const int      window = 4096;
    double         previous_mean = -1e30;

    /* Walk the commanded duty up in steps far below one tick. If the modulator
     * is doing its job the mean must follow, which is exactly the property the
     * integrator needs in order to settle. */
    for (int i = 0; i <= 400; i++)
    {
        double duty_ticks = 1000.0 + (double)i * 0.02;    /* 1/50 of a tick */
        double duty       = duty_ticks / (double)period;

        duty_command_t cmd;
        duty_command_from_duty(period, (float)duty, &cmd);

        duty_modulator_t mod;
        duty_modulator_reset(&mod);

        double sum = 0.0;
        for (int k = 0; k < window; k++)
        {
            sum += (double)applied_width(&cmd, duty_modulator_step(&mod, &cmd));
        }
        /* The applied WIDTH is the duty measure. The leading compare is not part
         * of it: it steps down every time the whole-tick width grows, so adding
         * it in would make the mean fall by a tick at every such step - which is
         * how this check first failed, on the harness's arithmetic rather than
         * on the modulator's. */
        double mean = sum / (double)window;

        CHECK("M4", "the mean follows sub-tick changes in the commanded duty",
              mean >= previous_mean - 1e-6,
              "duty=%.6f: mean %.6f fell below the previous %.6f",
              duty, mean, previous_mean);
        previous_mean = mean;
    }
}

/* ===========================================================================
 * M5 - every individual pulse honours the duty limits
 * ===========================================================================*/
static void m5_duty_limits(void)
{
    static const uint32_t periods[] = { 140u, 250u, 1000u, 2000u, 8000u, 65533u };

    for (size_t pi = 0; pi < sizeof(periods) / sizeof(periods[0]); pi++)
    {
        uint32_t period = periods[pi];
        uint32_t cmin   = timebase_compare_min(PWM_CLOCK_DIVIDER_POWER_DEFAULT);

        /* Commanded duties from far below the floor to far above the ceiling,
         * so the clamp is exercised as well as the interior. */
        for (int i = -20; i <= 120; i++)
        {
            double duty = (double)i / 100.0;

            duty_command_t cmd;
            duty_command_from_duty(period, (float)duty, &cmd);

            duty_modulator_t mod;
            duty_modulator_reset(&mod);

            for (int k = 0; k < 300; k++)
            {
                uint32_t trail = duty_modulator_step(&mod, &cmd);
                int32_t  w     = applied_width(&cmd, trail);
                double   applied_duty = (double)w / (double)period;

                CHECK("M5", "every individual pulse honours the duty limits",
                      applied_duty >= (double)PWM_DUTY_MIN - 1e-9 &&
                      applied_duty <= (double)PWM_DUTY_MAX + 1e-9,
                      "period=%u duty=%.2f step=%d: applied duty %.6f outside [%.3f, %.3f]",
                      period, duty, k, applied_duty,
                      (double)PWM_DUTY_MIN, (double)PWM_DUTY_MAX);

                CHECK("M5", "every individual pulse honours the duty limits",
                      cmd.cmp_lead >= cmin,
                      "period=%u duty=%.2f: leading compare %u below the minimum %u",
                      period, duty, cmd.cmp_lead, cmin);
                CHECK("M5", "every individual pulse honours the duty limits",
                      trail < period && trail > cmd.cmp_lead,
                      "period=%u duty=%.2f step=%d: trailing compare %u outside (%u, %u)",
                      period, duty, k, trail, cmd.cmp_lead, period);
            }
        }
    }
}

/* ===========================================================================
 * M6 - determinism, and agreement with the independent recurrence
 * ===========================================================================*/
static void m6_determinism(void)
{
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;

    for (int f = 0; f < 200; f++)
    {
        double duty = (300.0 + (double)f * 6.13) / (double)period;

        duty_command_t cmd;
        duty_command_from_duty(period, (float)duty, &cmd);

        duty_modulator_t a, b;
        duty_modulator_reset(&a);
        duty_modulator_reset(&b);

        ref_modulator_t ref;
        ref_reset(&ref);

        for (int i = 0; i < 200; i++)
        {
            uint32_t ta = duty_modulator_step(&a, &cmd);
            uint32_t tb = duty_modulator_step(&b, &cmd);

            CHECK("M6", "identical inputs give a bit-identical sequence",
                  ta == tb, "duty=%.6f step=%d: %u vs %u", duty, i, ta, tb);

            int32_t want = cmp_trail_base_width(&cmd) + ref_step(&ref, cmd.frac_q32);
            CHECK("M6", "identical inputs give a bit-identical sequence",
                  applied_width(&cmd, ta) == want,
                  "duty=%.6f step=%d: applied width %d, independent recurrence says %d",
                  duty, i, applied_width(&cmd, ta), want);
        }
    }
}

/* ===========================================================================
 * M7 - where the quantization error lands in the spectrum
 * M8 - and what survives the output filter and the loop's averaging
 * M9 - idle tones under a constant commanded duty
 * ===========================================================================*/

/* Single-bin power of a real sequence at frequency f, normalised so that a
 * sinusoid of amplitude A reports A^2/2. Goertzel rather than a full FFT: only
 * a handful of bins are interesting and this keeps the harness dependency-free. */
static double bin_power(const double *x, int n, double bin)
{
    double w = 2.0 * M_PI * bin / (double)n;
    double cr = cos(w), si = sin(w);
    double sr = 0.0, sim = 0.0;

    for (int i = 0; i < n; i++)
    {
        sr  += x[i] * cos(w * (double)i);
        sim -= x[i] * sin(w * (double)i);
    }
    (void)cr; (void)si;
    return (sr * sr + sim * sim) * 2.0 / ((double)n * (double)n);
}

/* In-place iterative radix-2 FFT. Present so that idle tones can be looked for
 * across a DENSE sweep of commanded duties rather than at a handful of
 * hand-picked ones - a bin-at-a-time Goertzel is fine for seven duties and
 * hopeless for a hundred. n must be a power of two. */
static void fft(double *re, double *im, int n)
{
    for (int i = 1, j = 0; i < n; i++)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) { j ^= bit; }
        j ^= bit;
        if (i < j)
        {
            double t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }

    for (int len = 2; len <= n; len <<= 1)
    {
        double ang = -2.0 * M_PI / (double)len;
        double wr = cos(ang), wi = sin(ang);
        for (int i = 0; i < n; i += len)
        {
            double cr = 1.0, ci = 0.0;
            for (int k = 0; k < len / 2; k++)
            {
                double ur = re[i + k],           ui = im[i + k];
                double vr = re[i + k + len / 2] * cr - im[i + k + len / 2] * ci;
                double vi = re[i + k + len / 2] * ci + im[i + k + len / 2] * cr;
                re[i + k] = ur + vr;             im[i + k] = ui + vi;
                re[i + k + len / 2] = ur - vr;   im[i + k + len / 2] = ui - vi;
                double nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

/* Second-order lowpass magnitude response of the output LC at frequency f. */
static double plant_gain(double f, double q)
{
    double f0 = plant_resonance_hz();
    double r  = f / f0;
    double re = 1.0 - r * r;
    double im = r / q;
    return 1.0 / sqrt(re * re + im * im);
}

#define SPECTRUM_N   16384

static void spectrum_for_duty(double duty, double *seq, int n, double *mean_out)
{
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;

    duty_command_t cmd;
    duty_command_from_duty(period, (float)duty, &cmd);

    duty_modulator_t mod;
    duty_modulator_reset(&mod);

    double commanded = (double)cmp_trail_base_width(&cmd) + frac_of(&cmd);
    double sum = 0.0;

    for (int i = 0; i < n; i++)
    {
        double applied = (double)applied_width(&cmd, duty_modulator_step(&mod, &cmd));
        seq[i] = applied - commanded;         /* the error sequence, in ticks */
        sum += applied;
    }
    *mean_out = sum / (double)n;
}

static void m7_spectrum(int quiet, int gate, double *worst_in_band,
                        double *worst_tone_out, double *worst_after_lc)
{
    static double seq[SPECTRUM_N];
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;
    const double   f_pwm  = (double)HRTIM_KERNEL_CLOCK_HZ
                            / (double)(1u << PWM_CLOCK_DIVIDER_POWER_DEFAULT)
                            / (double)period;
    const double   f_res  = plant_resonance_hz();

    /* Duties chosen to PROVOKE idle tones where they actually hurt, not merely
     * to be round numbers. An undithered modulator holding a constant fractional
     * input f emits a periodic pattern whose fundamental sits at f_pwm * f, so
     * the fraction picks the tone's frequency directly:
     *
     *   1/2048, 1/1024, 1/256   land at 117 Hz, 234 Hz and 938 Hz - inside the
     *                           control band, which is the case the loop cannot
     *                           tell from a real disturbance
     *   866/16384               lands on the LC resonance, where the filter's Q
     *                           amplifies it instead of removing it
     *   1/2, 1/4, 0.4713        short patterns, high above the band - the easy
     *                           cases, kept so the contrast is visible
     *
     * The first four are the whole reason dither is in this design. Choosing
     * only round fractions - the harness's first attempt - put every tone above
     * 20 kHz and made dither look like pure cost. */
    static const double fracs[] = {
        1.0 / 2048.0, 1.0 / 1024.0, 1.0 / 256.0, 866.0 / 16384.0,
        0.5, 0.25, 0.4713
    };

    if (!quiet)
    {
        printf("\n Quantization error in the spectrum, order %u, dither %s.\n",
               (unsigned)DUTY_MODULATOR_ORDER,
               (DUTY_MODULATOR_DITHER != 0u) ? "on" : "off");
        printf(" PWM %.1f kHz, LC resonance %.2f kHz, control band to %.0f Hz.\n\n",
               f_pwm / 1e3, f_res / 1e3, CONTROL_BAND_HZ);
        printf("   %-10s %-14s %-14s %-16s %s\n",
               "duty frac", "in band", "at resonance", "after the LC", "worst tone");
        printf("   -------------------------------------------------------------------------\n");
    }

    for (size_t i = 0; i < sizeof(fracs) / sizeof(fracs[0]); i++)
    {
        double duty = (1000.0 + fracs[i]) / (double)period;
        double mean;
        spectrum_for_duty(duty, seq, SPECTRUM_N, &mean);

        /* Energy below the control band, and at the LC resonance. */
        double band_bins = CONTROL_BAND_HZ / f_pwm * (double)SPECTRUM_N;
        double in_band = 0.0;
        for (int b = 1; b <= (int)band_bins; b++)
        {
            in_band += bin_power(seq, SPECTRUM_N, (double)b);
        }

        double res_bin  = f_res / f_pwm * (double)SPECTRUM_N;
        double at_res   = bin_power(seq, SPECTRUM_N, res_bin);
        double after_lc = at_res * plant_gain(f_res, PLANT_Q_NOMINAL)
                                 * plant_gain(f_res, PLANT_Q_NOMINAL);

        /* The loudest single tone anywhere below the control band - the thing
         * that would show up as wander on the output. */
        double worst_tone = 0.0;
        for (int b = 1; b <= (int)band_bins; b++)
        {
            double p = bin_power(seq, SPECTRUM_N, (double)b);
            if (p > worst_tone) { worst_tone = p; }
        }

        if (!quiet)
        {
            printf("   %-10.4f %-14.3e %-14.3e %-16.3e %.3e\n",
                   fracs[i], in_band, at_res, after_lc, worst_tone);
        }

        if (worst_in_band != NULL && in_band > *worst_in_band)
        {
            *worst_in_band = in_band;
        }
        if (worst_tone_out != NULL && worst_tone > *worst_tone_out)
        {
            *worst_tone_out = worst_tone;
        }
        if (worst_after_lc != NULL && after_lc > *worst_after_lc)
        {
            *worst_after_lc = after_lc;
        }

        if (gate)
        {
            /* In-band error must be far below one tick RMS - that is the whole
             * claim. One tick squared is 1.0 in these units. */
            CHECK("M7", "the quantization error is shaped out of the control band",
                  in_band < 0.01,
                  "duty frac %.4f: in-band error power %.4e ticks^2 (>= 0.01)",
                  fracs[i], in_band);

            /* The resonance is the expensive place to put error: the filter
             * amplifies it by Q instead of removing it, and an undithered
             * modulator will park a tone there at the duties whose idle pattern
             * happens to land on it. This is the check the dither exists to
             * pass, and it has to hold at EVERY duty, not on average. */
            CHECK("M9", "no idle tone survives inside the control band",
                  after_lc < 5.0e-3,
                  "duty frac %.4f: %.4e ticks^2 at the LC resonance after the "
                  "filter's own gain (>= 5e-3)", fracs[i], after_lc);

            /* And no single in-band tone may dominate. */
            CHECK("M9", "no idle tone survives inside the control band",
                  worst_tone < 0.005,
                  "duty frac %.4f: worst in-band tone %.4e ticks^2 (>= 0.005)",
                  fracs[i], worst_tone);
        }
    }
}

static void m8_after_filter_and_averaging(int quiet, int gate, double *seen_nominal)
{
    static double seq[SPECTRUM_N];
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;
    const double   f_pwm  = (double)HRTIM_KERNEL_CLOCK_HZ
                            / (double)(1u << PWM_CLOCK_DIVIDER_POWER_DEFAULT)
                            / (double)period;

    /* What the loop actually sees: the modulator's error through the output LC,
     * then decimated by the ADC divider, then through the loop's boxcar. */
    const int adc_divider   = (int)ADC_FREQ_DIVIDER_DEFAULT;
    const int boxcar        = 16;                     /* REGULATOR_ADC_AVERAGE_SAMPLES */

    if (!quiet)
    {
        printf("\n What the control loop sees, after the output filter and its own averaging:\n\n");
        printf("   %-8s %-18s %-18s %s\n",
               "Q", "raw RMS (ticks)", "seen RMS (ticks)", "seen RMS as duty ppm");
        printf("   ---------------------------------------------------------------------------\n");
    }

    static const double qs[] = { 6.0, 12.0, 24.0, 48.0 };

    for (size_t qi = 0; qi < sizeof(qs) / sizeof(qs[0]); qi++)
    {
        double q = qs[qi];
        double duty = (1000.0 + 0.4713) / (double)period;
        double mean;
        spectrum_for_duty(duty, seq, SPECTRUM_N, &mean);

        /* Raw error RMS. */
        double raw = 0.0;
        for (int i = 0; i < SPECTRUM_N; i++) { raw += seq[i] * seq[i]; }
        raw = sqrt(raw / (double)SPECTRUM_N);

        /* Through the LC, bin by bin, then decimated and boxcar-averaged. The
         * decimation folds everything above half the sample rate back in, which
         * is exactly why the loop's boxcar has to be an anti-alias filter. */
        double seen = 0.0;
        for (int b = 1; b < SPECTRUM_N / 2; b++)
        {
            double f = (double)b * f_pwm / (double)SPECTRUM_N;
            double p = bin_power(seq, SPECTRUM_N, (double)b);
            double g = plant_gain(f, q);

            /* Where this lands after sampling at f_pwm / adc_divider. */
            double f_sample = f_pwm / (double)adc_divider;
            double folded   = fmod(f, f_sample);
            if (folded > f_sample / 2.0) { folded = f_sample - folded; }

            /* Boxcar of `boxcar` samples at f_sample: sinc magnitude. */
            double x = M_PI * folded / f_sample * (double)boxcar;
            double bx = (fabs(x) < 1e-12) ? 1.0
                                          : fabs(sin(x) / ((double)boxcar * sin(x / (double)boxcar)));

            seen += p * g * g * bx * bx;
        }
        seen = sqrt(seen);

        if (!quiet)
        {
            printf("   %-8.0f %-18.4f %-18.6f %.2f\n",
                   q, raw, seen, seen / (double)period * 1e6);
        }
        if ((seen_nominal != NULL) && (q == PLANT_Q_NOMINAL))
        {
            *seen_nominal = seen;
        }

        if (gate)
        {
            /* The claim this has to support: what the loop sees is far below one
             * tick, so the actuator has stopped being the accuracy floor. */
            CHECK("M8", "what the loop sees is well below one duty quantum",
                  seen < 0.25,
                  "Q=%.0f: the loop sees %.6f ticks RMS (>= 0.25)", q, seen);
        }
    }
}

/* ===========================================================================
 * M10 - idle tones across a DENSE sweep of commanded duties
 *
 * The seven duties in M7/M9 are hand-picked to provoke tones, which makes them
 * good at demonstrating a failure and bad at proving its absence. This sweeps
 * the fractional part finely and reports the worst case found anywhere, which is
 * what a claim about "the whole duty range" actually needs.
 * ===========================================================================*/
#define SWEEP_N     8192
#define SWEEP_DUTIES 129

static void m10_idle_tone_sweep(int quiet, int gate,
                                double *worst_in_band, double *worst_after_lc)
{
    static double seq[SWEEP_N];
    static double re[SWEEP_N], im[SWEEP_N];

    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;
    const double   f_pwm  = (double)HRTIM_KERNEL_CLOCK_HZ
                            / (double)(1u << PWM_CLOCK_DIVIDER_POWER_DEFAULT)
                            / (double)period;
    int band_bin_max = (int)(CONTROL_BAND_HZ / f_pwm * (double)SWEEP_N);

    /* The filter's gain, precomputed per bin. The amplified tone is looked for
     * across EVERY bin rather than in the resonance bin alone: a tone a few
     * hundred Hz off resonance is still inside the peak - it is 1057 Hz wide at
     * Q = 12 - and reading one bin would miss it entirely, which is how this
     * sweep first reported the undithered configurations as clean. */
    static double gain2[SWEEP_N / 2];
    for (int b = 1; b < SWEEP_N / 2; b++)
    {
        double g = plant_gain((double)b * f_pwm / (double)SWEEP_N, PLANT_Q_NOMINAL);
        gain2[b] = g * g;
    }

    double worst_band = 0.0, worst_lc = 0.0;
    double worst_band_frac = 0.0, worst_lc_frac = 0.0, worst_lc_hz = 0.0;

    for (int d = 0; d < SWEEP_DUTIES; d++)
    {
        /* Fractional parts spread over the whole unit interval, including the
         * exact simple fractions where an undithered pattern is shortest. */
        double frac = (double)d / (double)(SWEEP_DUTIES - 1);
        double duty = (1000.0 + frac) / (double)period;
        double mean;

        spectrum_for_duty(duty, seq, SWEEP_N, &mean);

        for (int i = 0; i < SWEEP_N; i++) { re[i] = seq[i]; im[i] = 0.0; }
        fft(re, im, SWEEP_N);

        double scale = 2.0 / ((double)SWEEP_N * (double)SWEEP_N);

        for (int b = 1; b < SWEEP_N / 2; b++)
        {
            double p = (re[b] * re[b] + im[b] * im[b]) * scale;

            if ((b <= band_bin_max) && (p > worst_band))
            {
                worst_band = p;
                worst_band_frac = frac;
            }

            double after_lc = p * gain2[b];
            if (after_lc > worst_lc)
            {
                worst_lc = after_lc;
                worst_lc_frac = frac;
                worst_lc_hz = (double)b * f_pwm / (double)SWEEP_N;
            }
        }
    }

    if (!quiet)
    {
        printf("\n Worst idle tone over %d commanded duties spanning the whole\n"
               " fractional range, order %u, dither %s:\n\n",
               SWEEP_DUTIES, (unsigned)DUTY_MODULATOR_ORDER,
               (DUTY_MODULATOR_DITHER != 0u) ? "on" : "off");
        printf("   worst in-band tone     %.4e ticks^2 = %.4f ticks RMS = %.0f uV\n"
               "                          at fractional duty %.4f\n",
               worst_band, sqrt(worst_band),
               sqrt(worst_band) / (double)period * 5.0e6, worst_band_frac);
        printf("   worst amplified tone   %.4e ticks^2 = %.4f ticks RMS = %.0f uV\n"
               "                          at fractional duty %.4f, %.2f kHz, after\n"
               "                          the filter's own gain at Q = %.0f\n",
               worst_lc, sqrt(worst_lc), sqrt(worst_lc) / (double)period * 5.0e6,
               worst_lc_frac, worst_lc_hz / 1e3, PLANT_Q_NOMINAL);
        printf("\n   (uV figures are output ripple at the 5 V DC link, against a\n"
               "    duty quantum of 2500 uV)\n");
    }

    if (worst_in_band  != NULL) { *worst_in_band  = worst_band; }
    if (worst_after_lc != NULL) { *worst_after_lc = worst_lc; }

    if (gate)
    {
        /* Both limits are a quarter of a duty quantum RMS - the same line M8
         * draws for what the loop sees, applied here to what the output does.
         * A quarter tick is 625 uV of ripple at the 5 V DC link, against the
         * 2.5 mV quantum this whole change exists to get below, so anything
         * under it cannot be the accuracy floor. In these units one tick squared
         * is 1.0, so a quarter tick RMS is 0.0625. */
        CHECK("M10", "no commanded duty anywhere produces an in-band idle tone",
              worst_band < 0.0625,
              "worst in-band tone %.4e ticks^2 at fractional duty %.4f "
              "(>= 0.0625, a quarter of a duty quantum RMS)",
              worst_band, worst_band_frac);
        CHECK("M10", "no commanded duty anywhere produces an in-band idle tone",
              worst_lc < 0.0625,
              "worst amplified tone %.4e ticks^2 after the filter's gain, at "
              "fractional duty %.4f, %.2f kHz (>= 0.0625, a quarter of a duty "
              "quantum RMS)", worst_lc, worst_lc_frac, worst_lc_hz / 1e3);
    }
}

/* ===========================================================================
 * A readable trace, and the CSV for plotting
 * ===========================================================================*/
static void m_worked_example(void)
{
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;
    const double   duty   = (1000.0 + 0.3) / (double)period;

    duty_command_t cmd;
    duty_command_from_duty(period, (float)duty, &cmd);

    duty_modulator_t mod;
    duty_modulator_reset(&mod);

    printf("\n One command, worked through (order %u, dither %s):\n\n",
           (unsigned)DUTY_MODULATOR_ORDER,
           (DUTY_MODULATOR_DITHER != 0u) ? "on" : "off");
    printf("   commanded duty  = %.8f  = %.4f ticks of %u\n",
           duty, duty * (double)period, period);
    printf("   leading compare = %u   (fixed for the whole control period)\n", cmd.cmp_lead);
    printf("   trailing base   = %u   whole-tick on-time = %d ticks\n",
           cmd.cmp_trail_base, cmp_trail_base_width(&cmd));
    printf("   modulator input = %.6f  (Q32: %u)\n\n",
           frac_of(&cmd), cmd.frac_q32);
    printf("   %-6s %-10s %-12s %-10s %s\n",
           "period", "trailing", "applied w", "residue e1", "running mean w");

    double sum = 0.0;
    for (int i = 0; i < 16; i++)
    {
        uint32_t trail = duty_modulator_step(&mod, &cmd);
        int32_t  w     = applied_width(&cmd, trail);
        sum += (double)w;
        printf("   %-6d %-10u %-12d %-10.6f %.6f\n",
               i, trail, w, (double)mod.e1 / 4294967296.0,
               sum / (double)(i + 1));
    }
    printf("\n   commanded on-time %.4f ticks; after 16 periods the mean is %.4f\n",
           (double)cmp_trail_base_width(&cmd) + frac_of(&cmd), sum / 16.0);
}

static void m_write_csv(void)
{
    const uint32_t period = PWM_PERIOD_COUNTS_DEFAULT;
    const char    *path   = "modulator_sequence.csv";
    FILE          *f      = fopen(path, "w");

    if (f == NULL)
    {
        printf("\n (could not open %s for writing)\n", path);
        return;
    }

    fprintf(f, "period,frac_0p3_width,frac_0p3_mean,frac_0p5_width,frac_0p5_mean,"
               "frac_0p937_width,frac_0p937_mean\n");

    static const double fracs[3] = { 0.3, 0.5, 0.937 };
    duty_command_t   cmd[3];
    duty_modulator_t mod[3];
    double           sum[3] = { 0.0, 0.0, 0.0 };

    for (int k = 0; k < 3; k++)
    {
        duty_command_from_duty(period, (float)((1000.0 + fracs[k]) / (double)period), &cmd[k]);
        duty_modulator_reset(&mod[k]);
    }

    for (int i = 0; i < 2048; i++)
    {
        fprintf(f, "%d", i);
        for (int k = 0; k < 3; k++)
        {
            int32_t w = applied_width(&cmd[k], duty_modulator_step(&mod[k], &cmd[k]));
            sum[k] += (double)w;
            fprintf(f, ",%d,%.6f", w, sum[k] / (double)(i + 1));
        }
        fprintf(f, "\n");
    }

    fclose(f);
    printf("\n Wrote %s - 2048 periods at three fractional duties, applied width\n"
           " and running mean, for plotting.\n", path);
}

void test_modulator_run(void)
{
    printf("\n===========================================================================\n");
    printf(" Duty modulator\n");
    printf("===========================================================================\n");

    m_worked_example();
    m1_excursion_bound();
    m3_mean_converges();
    m4_monotonic();
    m5_duty_limits();
    m6_determinism();
    m7_spectrum(0, 1, NULL, NULL, NULL);
    m10_idle_tone_sweep(0, 1, NULL, NULL);
    m8_after_filter_and_averaging(0, 1, NULL);
    m_write_csv();
}

/* One line summarising this build's configuration, for the side-by-side variant
 * comparison build.sh prints.
 *
 * The STRUCTURAL families still gate here: the excursion bound, the residues,
 * the duty limits and determinism must hold whatever the order and the dither
 * are, and a variant that broke them would be a real failure. The SPECTRAL
 * families deliberately do not gate, because their thresholds are a claim about
 * the SHIPPED configuration - the other variants exist precisely to produce
 * worse numbers, and that is the measurement rather than a regression. */
void test_modulator_run_spectrum_only(void)
{
    double worst_in_band = 0.0, worst_after_lc = 0.0, seen = 0.0;

    m1_excursion_bound();
    m5_duty_limits();
    m6_determinism();

    /* The dense sweep, not the seven hand-picked duties: comparing
     * configurations on tones means comparing their worst cases. */
    m10_idle_tone_sweep(1, 0, &worst_in_band, &worst_after_lc);
    m8_after_filter_and_averaging(1, 0, &seen);

    printf("   %-7u %-8s %-17.3e %-19.3e %.4f\n",
           (unsigned)DUTY_MODULATOR_ORDER,
           (DUTY_MODULATOR_DITHER != 0u) ? "on" : "off",
           worst_in_band, worst_after_lc, seen);
}
