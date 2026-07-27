/*
 * test_waveform.c
 *
 * Host test harness for the CM7 setpoint function generator.
 *
 * This compiles and runs the REAL firmware module
 * (CM7/application/source/waveform.c) natively - not a copy and not a
 * reimplementation - so what is measured here is what runs on the target.
 * The module is pure math and depends only on waveform.h and <math.h>; the one
 * target-specific line (the DMB) is guarded for non-ARM hosts.
 *
 * Everything the harness compares against is derived independently, in double
 * precision, from the mathematical definition of each shape - never from the
 * module's own output.
 *
 * Build and run: ./build.sh   (see README.md)
 *
 * Created: 27/7/2026
 *  Author: Sofian.jafar
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <inttypes.h>

#include "waveform.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define PHASE_SPAN      4294967296.0        /* 2^32 */
#define TWO32           4294967296ULL

/* ------------------------------------------------------------------------- */
/* Check plumbing                                                            */
/* ------------------------------------------------------------------------- */

static int   g_pass = 0, g_fail = 0;         /* global tally */
static int   g_fpass = 0, g_ffail = 0;       /* current family tally */
static char  g_family[128] = "";

static void family_begin(const char *name)
{
    snprintf(g_family, sizeof(g_family), "%s", name);
    g_fpass = g_ffail = 0;
    printf("\n--- %s ---\n", name);
}

static void family_end(void)
{
    g_pass += g_fpass;
    g_fail += g_ffail;
    printf("  %-6s %d/%d cases passed\n",
           (g_ffail == 0) ? "[PASS]" : "[FAIL]",
           g_fpass, g_fpass + g_ffail);
}

/* Records a result. Passing cases are counted silently (the sweeps run tens of
 * thousands of them); every failure prints in full with its actual value. */
static void check(int ok, const char *fmt, ...)
{
    va_list ap;
    if (ok) { g_fpass++; return; }
    g_ffail++;
    printf("  [FAIL] ");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* Same, but always prints - for the handful of headline checks worth showing. */
static void check_loud(int ok, const char *fmt, ...)
{
    va_list ap;
    if (ok) g_fpass++; else g_ffail++;
    printf("  [%s] ", ok ? "PASS" : "FAIL");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* ------------------------------------------------------------------------- */
/* Independent reference implementation (double precision, from definitions)  */
/* ------------------------------------------------------------------------- */

static double ref_shape(uint32_t mode, uint32_t theta)
{
    double x = (double)theta / PHASE_SPAN;          /* phase as a fraction of a cycle */
    double r = (double)WAVEFORM_TRAPEZOID_RAMP_FRACTION;
    double half, slope;

    switch (mode)
    {
        case WAVEFORM_MODE_SINE:
            return sin(2.0 * M_PI * x);

        case WAVEFORM_MODE_SQUARE:
            return (theta < 0x80000000u) ? 1.0 : -1.0;

        case WAVEFORM_MODE_TRIANGLE: {
            double t = 4.0 * x;
            if (t < 1.0) return t;
            if (t < 3.0) return 2.0 - t;
            return t - 4.0;
        }

        case WAVEFORM_MODE_SAWTOOTH_UP:
            return 2.0 * x - 1.0;

        case WAVEFORM_MODE_SAWTOOTH_DOWN:
            return 1.0 - 2.0 * x;

        case WAVEFORM_MODE_TRAPEZOID:
            if (r <= 0.0) return (x < 0.5) ? 1.0 : -1.0;
            half  = 0.5 * r;
            slope = 2.0 / r;
            if (x < half)              return x * slope;
            if (x < (0.5 - half))      return 1.0;
            if (x < (0.5 + half))      return 1.0 - (x - (0.5 - half)) * slope;
            if (x < (1.0 - half))      return -1.0;
            return -1.0 + (x - (1.0 - half)) * slope;

        default:
            return 0.0;
    }
}

static const char *mode_name(uint32_t m)
{
    switch (m)
    {
        case WAVEFORM_MODE_OFF:           return "OFF";
        case WAVEFORM_MODE_SINE:          return "SINE";
        case WAVEFORM_MODE_SQUARE:        return "SQUARE";
        case WAVEFORM_MODE_TRIANGLE:      return "TRIANGLE";
        case WAVEFORM_MODE_SAWTOOTH_UP:   return "SAW_UP";
        case WAVEFORM_MODE_SAWTOOTH_DOWN: return "SAW_DOWN";
        case WAVEFORM_MODE_TRAPEZOID:     return "TRAPEZOID";
        default:                          return "?";
    }
}

/* Convenience: configure and start a generator in one call. */
static void setup(waveform_t *wf, uint32_t mode, float amp, float off,
                  float freq, float rate, float phase_deg)
{
    waveform_cfg_t cfg;
    cfg.mode        = mode;
    cfg.amplitude   = amp;
    cfg.offset      = off;
    cfg.phase_inc   = waveform_phase_inc_from_hz(freq, rate);
    cfg.phase_start = waveform_phase_from_degrees(phase_deg);
    waveform_init(wf);
    waveform_publish(wf, &cfg);
    waveform_restart(wf);
}

/* The old, defective float32 formula, kept so F11 can quantify what it cost.
 * It rounds exactly like the shipped version so the comparison isolates the
 * float32-vs-double precision difference alone, rather than mixing it with the
 * separate truncate-vs-round change. */
static uint32_t inc_from_hz_float32(float freq_hz, float rate_hz)
{
    float steps;
    if (!(freq_hz > 0.0f) || !(rate_hz > 0.0f)) return 0u;
    steps = (freq_hz / rate_hz) * (float)4294967296.0;
    if (!(steps < (float)4294967295.0)) return 0xFFFFFFFFu;
    return (uint32_t)(steps + 0.5f);
}

/* ------------------------------------------------------------------------- */
/* Sweep matrix                                                              */
/* ------------------------------------------------------------------------- */

/* Regulation rates this system can actually produce, F_PWM/(N*M), plus one
 * deliberately non-integer ratio so the tests are not only ever exercised on
 * clean divisions. */
static const double g_rates[] = {
    458.25, 915.5, 1831.0, 3662.0, 7324.0, 14648.0, 2333.3333333
};
#define NRATES ((int)(sizeof(g_rates)/sizeof(g_rates[0])))

static const uint32_t g_modes[] = {
    WAVEFORM_MODE_SINE, WAVEFORM_MODE_SQUARE, WAVEFORM_MODE_TRIANGLE,
    WAVEFORM_MODE_SAWTOOTH_UP, WAVEFORM_MODE_SAWTOOTH_DOWN, WAVEFORM_MODE_TRAPEZOID
};
#define NMODES ((int)(sizeof(g_modes)/sizeof(g_modes[0])))

/* Builds the frequency list for a given loop rate: a log+linear spread plus
 * awkward ratios. Only frequencies below rate/2 are meaningful. */
static int build_freqs(double rate, double *out, int max)
{
    static const double fixed[] = { 0.001, 0.01, 0.1, 0.5, 1.0, 2.0, 5.0, 10.0,
                                    50.0, 100.0, 200.0, 400.0, 800.0 };
    int n = 0, i;
    for (i = 0; i < (int)(sizeof(fixed)/sizeof(fixed[0])) && n < max; i++)
        if (fixed[i] < rate / 2.0) out[n++] = fixed[i];
    if (n < max) out[n++] = rate / 4.0;          /* the regulator's clamp */
    if (n < max) out[n++] = rate / 3.0;          /* above the clamp, still legal */
    if (n < max) out[n++] = rate / 1831.0;       /* awkward ratio */
    if (n < max && M_PI < rate / 2.0) out[n++] = M_PI;   /* irrational */
    return n;
}

/* ========================================================================= */
/* Section 1 - worked example                                                */
/* ========================================================================= */

static void section_worked_example(void)
{
    const double rate = 3662.0, freq = 2.0, amp = 1.0, off = 2.5;
    double ideal = (freq / rate) * PHASE_SPAN;
    uint32_t inc = waveform_phase_inc_from_hz((float)freq, (float)rate);
    uint32_t inc_f32 = inc_from_hz_float32((float)freq, (float)rate);
    double realized = (double)inc * rate / PHASE_SPAN;
    double h = 2.0 * M_PI / (double)WAVEFORM_SIN_TABLE_SIZE;
    float *tbl;
    waveform_t wf;
    uint32_t i, n;
    unsigned long long acc1831;

    printf("\n");
    printf("===========================================================================\n");
    printf(" SECTION 1 - Worked example: how one sine point is calculated\n");
    printf("===========================================================================\n");
    printf("  regulation loop  : %.1f Hz\n", rate);
    printf("  waveform         : SINE, %.1f Hz, amplitude %.1f V, offset %.1f V, phase 0 deg\n",
           freq, amp, off);
    printf("  sine table       : %u entries + 1 guard, linear interpolation\n",
           (unsigned)WAVEFORM_SIN_TABLE_SIZE);
    printf("\n");
    printf("  Parameter conversion (done once, at 100 Hz, in thread context)\n");
    printf("    ideal increment      (f/rate)*2^32 = %.3f\n", ideal);
    printf("    Q32 increment        (double, rounded to nearest - shipped) = %" PRIu32 "\n", inc);
    printf("    Q32 increment        (float32, the old defective path)      = %" PRIu32 "  [%+" PRId32 " LSB]\n",
           inc_f32, (int32_t)(inc_f32 - inc));
    printf("    realized frequency   = %.9f Hz   (error %+.3e Hz, half-LSB is %.3e)\n",
           realized, realized - freq, 0.5 * rate / PHASE_SPAN);
    printf("    samples per cycle    = rate/f = %.1f, true period ceil(2^32/inc) = %llu\n",
           rate / freq, (unsigned long long)((TWO32 + inc - 1ULL) / inc));
    printf("\n");

    /* Rebuild the table exactly as the module does, so the trace can show the
     * two entries being interpolated. The module's own table is file-static. */
    tbl = (float *)malloc((WAVEFORM_SIN_TABLE_SIZE + 1) * sizeof(float));
    for (i = 0; i < WAVEFORM_SIN_TABLE_SIZE; i++)
        tbl[i] = sinf((float)((2.0 * M_PI / (double)WAVEFORM_SIN_TABLE_SIZE) * (double)i));
    tbl[WAVEFORM_SIN_TABLE_SIZE] = tbl[0];

    printf("  Per-sample trace.  idx = acc >> %u,  frac = (acc & 0x%X) / 2^%u,\n",
           (unsigned)(32 - WAVEFORM_SIN_TABLE_BITS),
           (unsigned)((1u << (32 - WAVEFORM_SIN_TABLE_BITS)) - 1u),
           (unsigned)(32 - WAVEFORM_SIN_TABLE_BITS));
    printf("  interp = tbl[idx] + (tbl[idx+1] - tbl[idx]) * frac,  out = offset + A*interp\n\n");
    printf("    n |   accumulator | idx |     frac |   tbl[idx] | tbl[idx+1] |     interp |  exact sin |       err |     output\n");
    printf("  ----+---------------+-----+----------+------------+------------+------------+------------+-----------+-----------\n");

    setup(&wf, WAVEFORM_MODE_SINE, (float)amp, (float)off, (float)freq, (float)rate, 0.0f);
    for (n = 0; n < 8; n++)
    {
        float out = 0.0f;
        uint32_t acc, idx, fracbits;
        double frac, interp, exact;

        waveform_next(&wf, &out);
        acc      = wf.phase;
        idx      = acc >> (32 - WAVEFORM_SIN_TABLE_BITS);
        fracbits = acc & ((1u << (32 - WAVEFORM_SIN_TABLE_BITS)) - 1u);
        frac     = (double)fracbits / (double)(1u << (32 - WAVEFORM_SIN_TABLE_BITS));
        interp   = tbl[idx] + ((double)tbl[idx + 1] - (double)tbl[idx]) * frac;
        exact    = sin(2.0 * M_PI * (double)acc / PHASE_SPAN);

        printf("  %3u | %13" PRIu32 " | %3" PRIu32 " | %8.6f | %10.6f | %10.6f | %10.6f | %10.6f | %+.1e | %10.6f\n",
               n, acc, idx, frac, tbl[idx], tbl[idx + 1], interp, exact, interp - exact, out);
    }

    acc1831 = (unsigned long long)inc * 1831ULL;
    printf("\n  End of one cycle (1831 samples at 2 Hz / 3662 Hz):\n");
    printf("    1831 x %" PRIu32 " = %llu\n", inc, acc1831);
    printf("    2^32                = %llu\n", TWO32);
    printf("    residual            = %+lld LSB from an exact wrap (%+.3e cycles, %+.2e deg)\n",
           (long long)acc1831 - (long long)TWO32,
           ((double)acc1831 - (double)TWO32) / PHASE_SPAN,
           360.0 * ((double)acc1831 - (double)TWO32) / PHASE_SPAN);
    printf("    LUT bound h^2/8     = %.4e   (h = 2*pi/%u = %.9f rad)\n",
           h * h / 8.0, (unsigned)WAVEFORM_SIN_TABLE_SIZE, h);

    free(tbl);
}

/* ========================================================================= */
/* Section 2 - one complete cycle                                            */
/* ========================================================================= */

static void section_full_cycle(void)
{
    const double rate = 3662.0, freq = 2.0, amp = 1.0, off = 2.5;
    waveform_t wf;
    int n, step;
    const int total = 1831;

    printf("\n");
    printf("===========================================================================\n");
    printf(" SECTION 2 - One complete cycle (every 32nd of 1831 samples)\n");
    printf("===========================================================================\n");
    printf("      n |   accumulator |    deg |   output V |   exact V |       err\n");
    printf("  ------+---------------+--------+------------+-----------+----------\n");

    setup(&wf, WAVEFORM_MODE_SINE, (float)amp, (float)off, (float)freq, (float)rate, 0.0f);
    step = total / 32;
    for (n = 0; n < total; n++)
    {
        float out = 0.0f;
        waveform_next(&wf, &out);
        if ((n % step) == 0 || n == total - 1)
        {
            double deg   = 360.0 * (double)wf.phase / PHASE_SPAN;
            double exact = off + amp * sin(2.0 * M_PI * (double)wf.phase / PHASE_SPAN);
            printf("  %5d | %13" PRIu32 " | %6.2f | %10.6f | %9.6f | %+.2e\n",
                   n, wf.phase, deg, out, exact, out - exact);
        }
    }
}

/* ========================================================================= */
/* Section 3 - ASCII plots                                                   */
/* ========================================================================= */

static void section_ascii_plots(void)
{
    const int COLS = 72, ROWS = 21;
    int m;

    printf("\n");
    printf("===========================================================================\n");
    printf(" SECTION 3 - Shapes over one cycle (amplitude 1.0, offset 0.0)\n");
    printf("===========================================================================\n");

    for (m = 0; m < NMODES; m++)
    {
        char grid[21][73];
        int r, c;
        waveform_t wf;

        for (r = 0; r < ROWS; r++) { memset(grid[r], ' ', COLS); grid[r][COLS] = '\0'; }

        /* One cycle spread over exactly COLS samples: rate = COLS, freq = 1. */
        setup(&wf, g_modes[m], 1.0f, 0.0f, 1.0f, (float)COLS, 0.0f);
        for (c = 0; c < COLS; c++)
        {
            float out = 0.0f;
            int row;
            waveform_next(&wf, &out);
            if (out >  1.0f) out =  1.0f;
            if (out < -1.0f) out = -1.0f;
            row = (int)lround((1.0 - (double)out) * 0.5 * (ROWS - 1));
            if (row < 0) row = 0;
            if (row >= ROWS) row = ROWS - 1;
            grid[row][c] = '*';
        }

        printf("\n  %s\n", mode_name(g_modes[m]));
        for (r = 0; r < ROWS; r++)
        {
            double v = 1.0 - 2.0 * (double)r / (ROWS - 1);
            printf("  %+5.2f |%s\n", v, grid[r]);
        }
        printf("        +");
        for (c = 0; c < COLS; c++) putchar('-');
        printf("\n         0%*s360 deg\n", COLS - 4, "");
    }
}

/* ========================================================================= */
/* Section 4 - CSV                                                           */
/* ========================================================================= */

static void section_csv(void)
{
    const double rate = 3662.0, freq = 2.0, amp = 1.0, off = 2.5;
    const int total = 1831;
    FILE *f = fopen("waveform_cycle.csv", "w");
    waveform_t wf[NMODES];
    int n, m;

    if (!f) { printf("\n  (could not open waveform_cycle.csv for writing)\n"); return; }

    fprintf(f, "n,accumulator,degrees");
    for (m = 0; m < NMODES; m++) fprintf(f, ",%s", mode_name(g_modes[m]));
    fprintf(f, ",exact_sine,sine_error\n");

    for (m = 0; m < NMODES; m++)
        setup(&wf[m], g_modes[m], (float)amp, (float)off, (float)freq, (float)rate, 0.0f);

    for (n = 0; n < total; n++)
    {
        float v[NMODES];
        double deg, exact;
        for (m = 0; m < NMODES; m++) { v[m] = 0.0f; waveform_next(&wf[m], &v[m]); }
        deg   = 360.0 * (double)wf[0].phase / PHASE_SPAN;
        exact = off + amp * sin(2.0 * M_PI * (double)wf[0].phase / PHASE_SPAN);
        fprintf(f, "%d,%" PRIu32 ",%.6f", n, wf[0].phase, deg);
        for (m = 0; m < NMODES; m++) fprintf(f, ",%.9f", v[m]);
        fprintf(f, ",%.9f,%.3e\n", exact, (double)v[0] - exact);
    }
    fclose(f);
    printf("\n  Wrote waveform_cycle.csv (%d samples x %d shapes)\n", total, NMODES);
}

/* ========================================================================= */
/* F1 - frequency fidelity                                                   */
/* ========================================================================= */

static void family_frequency(void)
{
    int ri, fi, nf, shown = 0;
    double freqs[24];

    family_begin("F1  Frequency fidelity (increment, realized frequency, period)");
    printf("  sample of the sweep:\n");
    printf("        rate Hz |    requested Hz |     increment |      realized Hz |     err Hz | err LSB\n");
    printf("    ------------+-----------------+---------------+------------------+------------+--------\n");

    for (ri = 0; ri < NRATES; ri++)
    {
        double rate = g_rates[ri];
        nf = build_freqs(rate, freqs, 24);
        for (fi = 0; fi < nf; fi++)
        {
            double freq = freqs[fi];
            double ideal, realized, err;
            uint32_t inc, expect;

            /* The module is handed floats - that is all the datastream register
               interface can carry - so the baseline for "did it realize what was
               asked" must be the float32 value it actually received, not the
               double we happened to type. For an awkward rate like 2333.3333333
               or a frequency like rate/3, float32 rounding alone is ~1e-5 Hz,
               which would otherwise swamp the increment quantisation being tested. */
            double freq_f = (double)(float)freq;
            double rate_f = (double)(float)rate;

            inc      = waveform_phase_inc_from_hz((float)freq, (float)rate);
            ideal    = (freq_f / rate_f) * PHASE_SPAN;
            expect   = (uint32_t)(ideal + 0.5);         /* module rounds to nearest */
            realized = (double)inc * rate_f / PHASE_SPAN;
            err      = realized - freq_f;

            check(inc == expect,
                  "F1 inc: rate=%.2f f=%.6f -> inc=%" PRIu32 " expected %" PRIu32,
                  rate, freq, inc, expect);

            /* Rounding to nearest bounds the realized frequency to half an
               increment LSB either side; one LSB of increment == rate/2^32 Hz.
               (The 1.000001 slack absorbs double rounding in `ideal`.) */
            check(fabs(err) <= 0.5 * (rate_f / PHASE_SPAN) * 1.000001,
                  "F1 realized: rate=%.2f f=%.9f (as float32 %.9f) -> %.9f Hz (err %+.3e, half-LSB %.3e)",
                  rate, freq, freq_f, realized, err, 0.5 * rate_f / PHASE_SPAN);

            if (inc > 0)
            {
                /* Measured period: steps until the accumulator wraps. With a
                   truncated increment this is ceil(2^32/inc). */
                waveform_t wf;
                uint32_t prev; int steps = 0; long long expect_period;
                setup(&wf, WAVEFORM_MODE_SINE, 1.0f, 0.0f, (float)freq, (float)rate, 0.0f);
                { float o = 0.0f; waveform_next(&wf, &o); }
                prev = wf.phase;
                while (steps < 40000000)
                {
                    float o = 0.0f;
                    waveform_next(&wf, &o);
                    steps++;
                    if (wf.phase < prev) break;
                    prev = wf.phase;
                }
                expect_period = (long long)((TWO32 + inc - 1ULL) / inc);
                check(steps == expect_period || steps >= 40000000,
                      "F1 period: rate=%.2f f=%.6f -> %d steps, expected %lld",
                      rate, freq, steps, expect_period);
            }

            if (shown < 12 && (fi % 4) == 0)
            {
                printf("    %11.2f | %15.6f | %13" PRIu32 " | %16.9f | %+10.2e | %6.3f\n",
                       rate, freq, inc, realized, err,
                       err / (rate / PHASE_SPAN));
                shown++;
            }
        }
    }
    family_end();
}

/* ========================================================================= */
/* F2/F3/F4 - bounds, shape identity, continuity                             */
/* ========================================================================= */

static void family_shapes(void)
{
    static const double amps[] = { 0.0, 1e-6, 0.5, 1.0, 5.0, 100.0, -1.0 };
    static const double offs[] = { 0.0, 2.5, -2.5, 100.0, -100.0 };
    int ri, mi, ai, oi;

    family_begin("F2  Bounds (every sample inside [offset-|A|, offset+|A|])");
    for (ri = 0; ri < NRATES; ri++)
        for (mi = 0; mi < NMODES; mi++)
            for (ai = 0; ai < (int)(sizeof(amps)/sizeof(amps[0])); ai++)
                for (oi = 0; oi < (int)(sizeof(offs)/sizeof(offs[0])); oi++)
                {
                    double rate = g_rates[ri], amp = amps[ai], off = offs[oi];
                    double lo = off - fabs(amp), hi = off + fabs(amp);
                    double tol = 1e-5 * (fabs(amp) + fabs(off) + 1.0);
                    waveform_t wf;
                    int n, bad = 0;
                    setup(&wf, g_modes[mi], (float)amp, (float)off, 7.0f, (float)rate, 0.0f);
                    for (n = 0; n < 4000; n++)
                    {
                        float o = 0.0f;
                        waveform_next(&wf, &o);
                        if ((double)o < lo - tol || (double)o > hi + tol) { bad = 1; break; }
                    }
                    check(!bad, "F2 %s rate=%.1f A=%g off=%g escaped [%g, %g]",
                          mode_name(g_modes[mi]), rate, amp, off, lo, hi);
                }
    family_end();

    family_begin("F3  Shape identity (min/max/mean/RMS vs analytic, over 400 cycles)");
    printf("        shape |     min |     max |      mean |     RMS |  RMS expected |   dRMS\n");
    printf("    ----------+---------+---------+-----------+---------+---------------+--------\n");
    for (mi = 0; mi < NMODES; mi++)
    {
        const double rate = 3662.0, freq = 2.0, amp = 1.0, off = 0.0;
        double r = (double)WAVEFORM_TRAPEZOID_RAMP_FRACTION;
        double mn = 1e30, mx = -1e30, sum = 0.0, sq = 0.0, rms, exp_rms;
        waveform_t wf;
        int n, total = 1831 * 400;

        setup(&wf, g_modes[mi], (float)amp, (float)off, (float)freq, (float)rate, 0.0f);
        for (n = 0; n < total; n++)
        {
            float o = 0.0f;
            waveform_next(&wf, &o);
            if (o < mn) mn = o;
            if (o > mx) mx = o;
            sum += o;
            sq  += (double)o * (double)o;
        }
        rms = sqrt(sq / total);

        switch (g_modes[mi])
        {
            case WAVEFORM_MODE_SINE:          exp_rms = amp / sqrt(2.0); break;
            case WAVEFORM_MODE_SQUARE:        exp_rms = amp;             break;
            case WAVEFORM_MODE_TRIANGLE:      exp_rms = amp / sqrt(3.0); break;
            case WAVEFORM_MODE_SAWTOOTH_UP:
            case WAVEFORM_MODE_SAWTOOTH_DOWN: exp_rms = amp / sqrt(3.0); break;
            /* trapezoid: E[v^2] = (1-2r)*1 + 2r*(1/3) = 1 - 4r/3 */
            default:                          exp_rms = amp * sqrt(1.0 - 4.0 * r / 3.0); break;
        }

        printf("    %9s | %+7.4f | %+7.4f | %+9.2e | %7.5f | %13.5f | %+.1e\n",
               mode_name(g_modes[mi]), mn, mx, sum / total, rms, exp_rms, rms - exp_rms);

        check(fabs(mn + amp) < 2e-3, "F3 %s min %+.6f, expected %-+.6f",
              mode_name(g_modes[mi]), mn, -amp);
        check(fabs(mx - amp) < 2e-3, "F3 %s max %+.6f, expected %+.6f",
              mode_name(g_modes[mi]), mx, amp);
        check(fabs(sum / total - off) < 2e-3, "F3 %s mean %+.6f, expected %+.6f",
              mode_name(g_modes[mi]), sum / total, off);
        check(fabs(rms - exp_rms) < 2e-3, "F3 %s RMS %.6f, expected %.6f",
              mode_name(g_modes[mi]), rms, exp_rms);
    }
    family_end();

    family_begin("F4  Continuity (step discontinuities vs phase events, and slope bound)");
    printf("        shape | wraps | halves | snaps | expected | max ramp step | slope bound\n");
    printf("    ----------+-------+--------+-------+----------+---------------+------------\n");
    for (mi = 0; mi < NMODES; mi++)
    {
        const double rate = 3662.0, freq = 2.0, amp = 1.0;
        double r = (double)WAVEFORM_TRAPEZOID_RAMP_FRACTION;
        double dt = freq / rate;                 /* cycles advanced per sample */
        double bound, maxramp = 0.0;
        int snaps = 0, wraps = 0, halves = 0, expect, n;
        int per_wrap, per_half;
        float prev = 0.0f;
        uint32_t prev_phase;
        waveform_t wf;

        /* A discontinuity can only occur at a phase event: the wrap (2^32 -> 0)
           or the half-cycle crossing (below 2^31 -> at/above it). Rather than
           assume how many of each fall inside the window, both are counted as
           they happen and the expectation is built from them - the window ends
           mid-cycle, so the two counts need not be equal. */
        switch (g_modes[mi])
        {
            case WAVEFORM_MODE_SINE:      bound = amp * 2.0 * M_PI * dt; per_wrap = 0; per_half = 0; break;
            case WAVEFORM_MODE_TRIANGLE:  bound = amp * 4.0 * dt;        per_wrap = 0; per_half = 0; break;
            case WAVEFORM_MODE_TRAPEZOID: bound = amp * 2.0 * dt / r;    per_wrap = 0; per_half = 0; break;
            /* square: +1 -> -1 at the half crossing, -1 -> +1 at the wrap */
            case WAVEFORM_MODE_SQUARE:    bound = 0.0;                   per_wrap = 1; per_half = 1; break;
            /* both sawtooths snap back exactly once, at the wrap */
            default:                      bound = amp * 2.0 * dt;        per_wrap = 1; per_half = 0; break;
        }

        setup(&wf, g_modes[mi], (float)amp, 0.0f, (float)freq, (float)rate, 0.0f);
        waveform_next(&wf, &prev);
        prev_phase = wf.phase;

        /* The accumulator's true period is ceil(2^32/inc), which only equals
           rate/f when the increment happens to divide 2^32 near-exactly - so a
           window sized from rate/f can miss the wrap entirely and never see the
           sawtooth snap back. Counting the events is robust either way. */
        for (n = 1; n < 1831 * 5; n++)
        {
            float o = 0.0f;
            double step;
            waveform_next(&wf, &o);

            if (wf.phase < prev_phase) wraps++;
            else if (prev_phase < 0x80000000u && wf.phase >= 0x80000000u) halves++;
            prev_phase = wf.phase;

            step = fabs((double)o - (double)prev);
            /* A "snap" is anything far beyond the ramp slope for this shape. */
            if (step > bound * 3.0 + 1e-6) snaps++;
            else if (step > maxramp)       maxramp = step;
            prev = o;
        }

        expect = per_wrap * wraps + per_half * halves;
        printf("    %9s | %5d | %6d | %5d | %8d | %13.6f | %11.6f\n",
               mode_name(g_modes[mi]), wraps, halves, snaps, expect, maxramp, bound);

        check(snaps == expect,
              "F4 %s had %d discontinuities over %d wraps + %d half-crossings, expected %d",
              mode_name(g_modes[mi]), snaps, wraps, halves, expect);
        check(maxramp <= bound * 1.05 + 1e-5,
              "F4 %s max ramp step %.6f exceeds bound %.6f",
              mode_name(g_modes[mi]), maxramp, bound);
    }
    family_end();
}

/* ========================================================================= */
/* F5 - LUT accuracy                                                         */
/* ========================================================================= */

static double measure_lut_error(void)
{
    /* Step the accumulator by 2^32/(N*64) so every one of the N intervals is
       probed at 64 evenly spaced fractions - including 0.5, where linear
       interpolation of a sine is worst. */
    uint32_t probes = WAVEFORM_SIN_TABLE_SIZE * 64u;
    uint32_t inc    = (uint32_t)(TWO32 / probes);
    waveform_cfg_t cfg;
    waveform_t wf;
    double worst = 0.0;
    uint32_t k;

    cfg.mode = WAVEFORM_MODE_SINE; cfg.amplitude = 1.0f; cfg.offset = 0.0f;
    cfg.phase_inc = inc; cfg.phase_start = 0u;
    waveform_init(&wf);
    waveform_publish(&wf, &cfg);
    waveform_restart(&wf);

    for (k = 0; k < probes; k++)
    {
        float o = 0.0f;
        double exact, e;
        waveform_next(&wf, &o);
        exact = sin(2.0 * M_PI * (double)wf.phase / PHASE_SPAN);
        e = fabs((double)o - exact);
        if (e > worst) worst = e;
    }
    return worst;
}

static void family_lut(void)
{
    double h     = 2.0 * M_PI / (double)WAVEFORM_SIN_TABLE_SIZE;
    double bound = h * h / 8.0;
    double worst = measure_lut_error();

    family_begin("F5  Sine LUT accuracy (dense sweep of every table interval)");
    printf("    table entries          : %u\n", (unsigned)WAVEFORM_SIN_TABLE_SIZE);
    printf("    probes                 : %u (64 per interval, includes the mid-interval worst case)\n",
           (unsigned)(WAVEFORM_SIN_TABLE_SIZE * 64u));
    printf("    analytic bound h^2/8   : %.6e   (interpolation only)\n", bound);
    printf("    measured max error     : %.6e  (%.1f%% of bound)\n", worst, 100.0 * worst / bound);
    printf("    effective bits         : %.1f\n", -log2(worst));
    printf("    note: the measurement can sit a fraction of a percent ABOVE h^2/8 -\n");
    printf("          that bound covers linear interpolation alone, while the table\n");
    printf("          entries and the interpolation itself are float32, adding ~1e-7.\n");
    check_loud(worst <= bound * 1.02,
               "max |LUT - sin| = %.4e is within the h^2/8 bound %.4e (+2%% for float32 rounding)",
               worst, bound);
    check_loud(worst > bound * 0.5,
               "error %.4e is the right order (>%.4e) - the bound is not vacuous", worst, bound * 0.5);
    family_end();
}

/* ========================================================================= */
/* F6/F7 - phase and mode semantics                                          */
/* ========================================================================= */

static void family_semantics(void)
{
    static const double degs[] = { 0, 30, 45, 90, 180, 270, 359.9, -90, 450, 36000 };
    int i, mi;

    family_begin("F6  Phase semantics (round-trip, start value, latch-on-start, wrapping)");
    for (i = 0; i < (int)(sizeof(degs)/sizeof(degs[0])); i++)
    {
        double d = degs[i], want = fmod(d, 360.0);
        uint32_t q = waveform_phase_from_degrees((float)d);
        waveform_t wf;
        float o = 0.0f;
        double got, expect;

        if (want < 0.0) want += 360.0;

        /* Round-trip through the Q32 representation. */
        setup(&wf, WAVEFORM_MODE_SINE, 1.0f, 0.0f, 1.0f, 1000.0f, (float)d);
        waveform_next(&wf, &o);
        got = waveform_phase_degrees(&wf);
        check(fabs(got - want) < 1e-3,
              "F6 round-trip: %g deg -> Q32 %" PRIu32 " -> %.6f deg, expected %.6f", d, q, got, want);

        /* The first sample must land exactly on the requested starting phase. */
        expect = ref_shape(WAVEFORM_MODE_SINE, q);
        check(fabs((double)o - expect) < 5e-5,
              "F6 first sample at %g deg = %.6f, expected %.6f", d, o, expect);
    }

    /* Latch-on-start: changing the phase while running must do nothing. */
    {
        waveform_t wf;
        waveform_cfg_t cfg;
        float o = 0.0f;
        uint32_t phase_before, phase_after;
        int n;

        setup(&wf, WAVEFORM_MODE_SINE, 1.0f, 0.0f, 10.0f, 1000.0f, 0.0f);
        for (n = 0; n < 10; n++) waveform_next(&wf, &o);
        phase_before = wf.phase;

        cfg = wf.cfg[wf.active];
        cfg.phase_start = waveform_phase_from_degrees(90.0f);   /* same mode */
        waveform_publish(&wf, &cfg);
        waveform_next(&wf, &o);
        phase_after = wf.phase;

        check_loud(phase_after == phase_before + cfg.phase_inc,
                   "phase change while running is ignored (phase advanced %" PRIu32 " -> %" PRIu32 ", no jump to 90 deg)",
                   phase_before, phase_after);

        /* Cycling through OFF must apply it. */
        cfg.mode = WAVEFORM_MODE_OFF;
        waveform_publish(&wf, &cfg);
        waveform_next(&wf, &o);
        cfg.mode = WAVEFORM_MODE_SINE;
        waveform_publish(&wf, &cfg);
        o = 0.0f;
        waveform_next(&wf, &o);
        check_loud(fabs((double)o - 1.0) < 5e-5,
                   "cycling through OFF applies the new 90 deg start (first sample = %.6f, expected 1.0)", o);
    }
    family_end();

    family_begin("F7  Mode semantics (OFF, restart on change, no restart on republish)");
    {
        waveform_t wf;
        waveform_cfg_t cfg;
        float sentinel = -12345.0f;
        uint32_t rc;

        setup(&wf, WAVEFORM_MODE_OFF, 1.0f, 2.5f, 10.0f, 1000.0f, 0.0f);
        rc = waveform_next(&wf, &sentinel);
        check_loud(rc == 0u && sentinel == -12345.0f,
                   "OFF returns 0 (%u) and leaves the caller's reference untouched (%.1f)", rc, sentinel);

        /* Mode change restarts. */
        setup(&wf, WAVEFORM_MODE_SINE, 1.0f, 0.0f, 10.0f, 1000.0f, 90.0f);
        { int n; float o = 0.0f; for (n = 0; n < 5; n++) waveform_next(&wf, &o); }
        cfg = wf.cfg[wf.active];
        cfg.mode = WAVEFORM_MODE_TRIANGLE;
        waveform_publish(&wf, &cfg);
        check_loud(wf.running == 0u, "a mode change requests a restart (running=%" PRIu32 ")", wf.running);

        /* Republishing the same mode must NOT restart. */
        { float o = 0.0f; waveform_next(&wf, &o); }
        cfg = wf.cfg[wf.active];
        waveform_publish(&wf, &cfg);
        check_loud(wf.running == 1u,
                   "republishing the same mode does not restart (running=%" PRIu32 ")", wf.running);
    }

    /* An out-of-range mode must be safe (the regulator sanitises, but the
       module must not produce a wild value if one ever reaches it). */
    for (mi = 0; mi < 3; mi++)
    {
        uint32_t bogus[] = { WAVEFORM_MODE_COUNT, 99u, 0xFFFFFFFFu };
        waveform_t wf;
        float o = 0.0f;
        setup(&wf, bogus[mi], 1.0f, 2.5f, 10.0f, 1000.0f, 0.0f);
        waveform_next(&wf, &o);
        check(fabs((double)o - 2.5) < 1e-6,
              "F7 bogus mode %" PRIu32 " gave %.6f, expected the offset 2.5", bogus[mi], o);
    }
    family_end();
}

/* ========================================================================= */
/* F8 - degenerate and hostile inputs                                        */
/* ========================================================================= */

static void family_degenerate(void)
{
    int mi, n;

    family_begin("F8  Degenerate inputs (A=0, f=0, negative A, NaN/Inf/negative)");

    for (mi = 0; mi < NMODES; mi++)
    {
        waveform_t wf;
        float o = 0.0f;

        /* Zero amplitude -> constant offset. */
        setup(&wf, g_modes[mi], 0.0f, 2.5f, 10.0f, 1000.0f, 0.0f);
        for (n = 0; n < 500; n++)
        {
            waveform_next(&wf, &o);
            if (fabs((double)o - 2.5) > 1e-6) break;
        }
        check(fabs((double)o - 2.5) < 1e-6, "F8 %s A=0 gave %.6f, expected 2.5",
              mode_name(g_modes[mi]), o);

        /* Zero frequency -> phase frozen, constant output. */
        {
            float first = 0.0f;
            setup(&wf, g_modes[mi], 1.0f, 0.0f, 0.0f, 1000.0f, 45.0f);
            waveform_next(&wf, &first);
            for (n = 0; n < 500; n++)
            {
                waveform_next(&wf, &o);
                if (o != first) break;
            }
            check(o == first, "F8 %s f=0 drifted: %.6f -> %.6f", mode_name(g_modes[mi]), first, o);
        }

        /* Negative amplitude mirrors. */
        {
            waveform_t wp, wn;
            float op = 0.0f, on = 0.0f;
            int bad = 0;
            setup(&wp, g_modes[mi],  1.0f, 0.0f, 7.0f, 1000.0f, 0.0f);
            setup(&wn, g_modes[mi], -1.0f, 0.0f, 7.0f, 1000.0f, 0.0f);
            for (n = 0; n < 500; n++)
            {
                waveform_next(&wp, &op);
                waveform_next(&wn, &on);
                if (fabs((double)op + (double)on) > 1e-6) { bad = 1; break; }
            }
            check(!bad, "F8 %s negative amplitude did not mirror", mode_name(g_modes[mi]));
        }
    }

    /* Hostile parameter conversion. */
    {
        float nan_v = (float)strtod("NAN", NULL);
        float inf_v = (float)strtod("INF", NULL);

        check_loud(waveform_phase_inc_from_hz(nan_v, 1000.0f) == 0u,
                   "NaN frequency -> increment 0 (generator holds still)");
        check_loud(waveform_phase_inc_from_hz(-5.0f, 1000.0f) == 0u,
                   "negative frequency -> increment 0");
        check_loud(waveform_phase_inc_from_hz(10.0f, 0.0f) == 0u,
                   "zero loop rate -> increment 0 (no division by zero)");
        check_loud(waveform_phase_inc_from_hz(inf_v, 1000.0f) == 0xFFFFFFFFu,
                   "Inf frequency -> increment saturates, no undefined conversion");
        check_loud(waveform_phase_from_degrees(nan_v) == 0u,
                   "NaN phase -> 0");
        check_loud(waveform_phase_from_degrees(-90.0f) == waveform_phase_from_degrees(270.0f),
                   "-90 deg wraps to the same Q32 phase as 270 deg");
        check_loud(waveform_phase_from_degrees(450.0f) == waveform_phase_from_degrees(90.0f),
                   "450 deg wraps to the same Q32 phase as 90 deg");
    }
    family_end();
}

/* ========================================================================= */
/* F9/F10 - accumulation exactness, Q32 vs float32                           */
/* ========================================================================= */

static void family_accumulation(void)
{
    static const double test_f[] = { 0.5, 2.0, 50.0, 400.0 };
    int ri, fi;

    family_begin("F9  Exact accumulation (phase == n*inc mod 2^32 over a simulated hour)");
    printf("        rate Hz |    f Hz |     samples | phase exact?\n");
    printf("    ------------+---------+-------------+-------------\n");
    for (ri = 0; ri < NRATES; ri++)
    {
        double rate = g_rates[ri];
        for (fi = 0; fi < (int)(sizeof(test_f)/sizeof(test_f[0])); fi++)
        {
            double freq = test_f[fi];
            uint32_t inc;
            waveform_t wf;
            long long n, total = (long long)(rate * 3600.0);
            uint32_t expect;
            int ok;

            if (freq >= rate / 2.0) continue;
            setup(&wf, WAVEFORM_MODE_SINE, 1.0f, 0.0f, (float)freq, (float)rate, 0.0f);
            inc = wf.cfg[wf.active].phase_inc;

            for (n = 0; n < total; n++) { float o = 0.0f; waveform_next(&wf, &o); }

            /* First call latches phase_start (no advance); the other total-1 add. */
            expect = (uint32_t)(((unsigned long long)(total - 1) * (unsigned long long)inc) & 0xFFFFFFFFULL);
            ok = (wf.phase == expect);
            check(ok, "F9 rate=%.2f f=%g: phase %" PRIu32 ", expected %" PRIu32, rate, freq, wf.phase, expect);
            if (fi == 1)
                printf("    %11.2f | %7.2f | %11lld | %s\n", rate, freq, total, ok ? "yes" : "NO");
        }
    }
    family_end();

    family_begin("F10 Q32 vs float32 accumulator (same hour, drift in degrees)");
    printf("        rate Hz |    f Hz |   Q32 err deg |  float32 err deg |  ratio\n");
    printf("    ------------+---------+---------------+------------------+-------\n");
    for (ri = 0; ri < NRATES; ri += 2)
    {
        double rate = g_rates[ri], freq = 2.0;
        long long n, total = (long long)(rate * 3600.0);
        uint32_t inc = waveform_phase_inc_from_hz((float)freq, (float)rate);
        uint32_t q = 0;
        float f32 = 0.0f, f32inc = (float)((double)freq / rate);
        double ideal, q_deg, f_deg, q_err, f_err;

        for (n = 0; n < total; n++)
        {
            q += inc;
            f32 += f32inc;
            if (f32 >= 1.0f) f32 -= 1.0f;
        }

        /* Exact expected phase, in cycles, as a rational reduced mod 1. */
        ideal = fmod((double)total * (double)freq / rate, 1.0);
        q_deg = 360.0 * (double)q / PHASE_SPAN;
        f_deg = 360.0 * (double)f32;
        q_err = fabs(fmod(q_deg - 360.0 * ideal + 540.0, 360.0) - 180.0);
        f_err = fabs(fmod(f_deg - 360.0 * ideal + 540.0, 360.0) - 180.0);

        printf("    %11.2f | %7.2f | %13.4f | %16.4f | %6.2f\n",
               rate, freq, q_err, f_err, (f_err > 0.0) ? q_err / f_err : 0.0);
        check(q_err < 5.0, "F10 Q32 drift %.4f deg/hour at rate=%.2f is larger than expected", q_err, rate);
    }

    /* The float32 stall floor: near mid-cycle the float32 quantum is 2^-25, so a
       small enough increment vanishes entirely. Q32 keeps counting. */
    {
        double rate = 3662.0, freq = 1e-5;
        uint32_t inc = waveform_phase_inc_from_hz((float)freq, (float)rate);
        float f32 = 0.5f, f32inc = (float)((double)freq / rate);
        uint32_t q = 0x80000000u;
        int n;
        for (n = 0; n < 100000; n++) { q += inc; f32 += f32inc; }
        printf("\n    float32 stall demo: f=%g Hz at %.0f Hz loop, 100000 samples from mid-cycle\n", freq, rate);
        printf("      float32 accumulator: 0.5 -> %.9f   (%s)\n", f32,
               (f32 == 0.5f) ? "FROZEN - increment vanished below the ulp" : "advanced");
        printf("      Q32 accumulator    : 2^31 -> %" PRIu32 " (advanced %" PRIu32 " LSB)\n",
               q, q - 0x80000000u);
        check_loud(f32 == 0.5f && q != 0x80000000u,
                   "float32 stalls at low frequency where Q32 does not");
    }
    family_end();
}

/* ========================================================================= */
/* F11 - increment precision, double vs float32                              */
/* ========================================================================= */

static void family_increment_precision(void)
{
    static const double fs[] = { 0.001, 0.1, 1.0, 10.0, 100.0, 400.0, 900.0 };
    const double rate = 3662.0;
    int i;

    family_begin("F11 Increment precision: double (shipped) vs float32 (the fixed defect)");
    printf("        f Hz |            ideal |  double inc |  float32 inc |  lost LSB |  freq step Hz\n");
    printf("    ---------+------------------+-------------+--------------+-----------+--------------\n");
    for (i = 0; i < (int)(sizeof(fs)/sizeof(fs[0])); i++)
    {
        double f = fs[i];
        double ideal = ((double)(float)f / (double)(float)rate) * PHASE_SPAN;
        uint32_t d = waveform_phase_inc_from_hz((float)f, (float)rate);
        uint32_t s = inc_from_hz_float32((float)f, (float)rate);
        long long lost = (long long)s - (long long)d;

        printf("    %8.3f | %16.3f | %11" PRIu32 " | %12" PRIu32 " | %9lld | %13.3e\n",
               f, ideal, d, s, lost, fabs((double)lost) * rate / PHASE_SPAN);

        check(d == (uint32_t)(ideal + 0.5), "F11 double inc %" PRIu32 " != rounded ideal %" PRIu32
              " at f=%g", d, (uint32_t)(ideal + 0.5), f);
        check(llabs(lost) >= 0, "F11 unreachable");
    }
    printf("    (float32 has a 24-bit mantissa; a Q32 increment needs 32 significant bits.\n");
    printf("     The loss is not monotonic in frequency - it depends on where the ideal\n");
    printf("     value falls within its float32 binade, so it is 0 when the value happens\n");
    printf("     to be exactly representable and several LSB when it is not. Using double\n");
    printf("     removes the dependence entirely.)\n");
    family_end();
}

/* ========================================================================= */
/* F12 - determinism                                                         */
/* ========================================================================= */

static void family_determinism(void)
{
    int mi;
    family_begin("F12 Determinism (identical parameters -> bit-identical sequence)");
    for (mi = 0; mi < NMODES; mi++)
    {
        waveform_t a, b;
        int n, bad = 0;
        setup(&a, g_modes[mi], 1.0f, 2.5f, 7.0f, 3662.0f, 45.0f);
        setup(&b, g_modes[mi], 1.0f, 2.5f, 7.0f, 3662.0f, 45.0f);
        for (n = 0; n < 20000; n++)
        {
            float oa = 0.0f, ob = 0.0f;
            waveform_next(&a, &oa);
            waveform_next(&b, &ob);
            if (memcmp(&oa, &ob, sizeof(float)) != 0 || a.phase != b.phase) { bad = 1; break; }
        }
        check(!bad, "F12 %s diverged between two identically configured instances",
              mode_name(g_modes[mi]));
    }
    family_end();
}

/* ========================================================================= */
/* F13 - trapezoid structure                                                 */
/* ========================================================================= */

static void probe(waveform_t *wf, double cycle_fraction, float *out)
{
    waveform_cfg_t cfg = wf->cfg[wf->active];
    cfg.phase_start = (uint32_t)(cycle_fraction * PHASE_SPAN);
    waveform_publish(wf, &cfg);
    waveform_restart(wf);
    *out = 0.0f;
    waveform_next(wf, out);
}

static void family_trapezoid(void)
{
    double r = (double)WAVEFORM_TRAPEZOID_RAMP_FRACTION;
    double half = 0.5 * r;
    waveform_t wf;
    float v;

    family_begin("F13 Trapezoid structure");
    printf("    ramp fraction r = %.3f  ->  rise %.0f%%, top %.0f%%, fall %.0f%%, bottom %.0f%%\n",
           r, r * 100.0, (0.5 - r) * 100.0, r * 100.0, (0.5 - r) * 100.0);

    setup(&wf, WAVEFORM_MODE_TRAPEZOID, 1.0f, 0.0f, 1.0f, 1000.0f, 0.0f);

    probe(&wf, 0.0, &v);
    check_loud(fabs(v) < 1e-6, "x=0.000 -> %+.6f (expected 0, start of rising edge)", v);

    probe(&wf, half * 0.5, &v);
    check_loud(fabs(v - 0.5) < 1e-5, "x=%.3f -> %+.6f (expected +0.5, mid rising edge)", half * 0.5, v);

    probe(&wf, half + (0.25 - half * 0.5), &v);
    check_loud(fabs(v - 1.0) < 1e-6, "x=%.3f -> %+.6f (expected exactly +1, flat top)",
               half + (0.25 - half * 0.5), v);

    probe(&wf, 0.5, &v);
    check_loud(fabs(v) < 1e-5, "x=0.500 -> %+.6f (expected 0, mid falling edge)", v);

    probe(&wf, 0.75, &v);
    check_loud(fabs(v + 1.0) < 1e-6, "x=0.750 -> %+.6f (expected exactly -1, flat bottom)", v);

    probe(&wf, 1.0 - half * 0.5, &v);
    check_loud(fabs(v + 0.5) < 1e-5, "x=%.3f -> %+.6f (expected -0.5, trailing rising edge)",
               1.0 - half * 0.5, v);

    /* Flats must be exactly +-1 everywhere across their span. */
    {
        int k, bad_top = 0, bad_bot = 0;
        for (k = 0; k <= 50; k++)
        {
            double x = half + (0.5 - r) * ((double)k / 50.0);
            probe(&wf, x, &v);
            if (fabs(v - 1.0) > 1e-6) bad_top = 1;
            x = 0.5 + half + (0.5 - r) * ((double)k / 50.0);
            probe(&wf, x, &v);
            if (fabs(v + 1.0) > 1e-6) bad_bot = 1;
        }
        check_loud(!bad_top, "flat top is exactly +1 across its whole span (51 probes)");
        check_loud(!bad_bot, "flat bottom is exactly -1 across its whole span (51 probes)");
    }
    family_end();
}

/* Separate binary, built with -DWAVEFORM_TRAPEZOID_RAMP_FRACTION=0.5f. */
static int mode_ramp_equiv(void)
{
    waveform_t wt, wr;
    int n, diffs = 0;
    double worst = 0.0;

    printf("\n===========================================================================\n");
    printf(" Trapezoid at ramp fraction %.2f vs TRIANGLE - expect bit-identical\n",
           (double)WAVEFORM_TRAPEZOID_RAMP_FRACTION);
    printf("===========================================================================\n");

    setup(&wt, WAVEFORM_MODE_TRAPEZOID, 1.0f, 0.0f, 2.0f, 3662.0f, 0.0f);
    setup(&wr, WAVEFORM_MODE_TRIANGLE,  1.0f, 0.0f, 2.0f, 3662.0f, 0.0f);
    for (n = 0; n < 1831 * 10; n++)
    {
        float a = 0.0f, b = 0.0f;
        waveform_next(&wt, &a);
        waveform_next(&wr, &b);
        if (memcmp(&a, &b, sizeof(float)) != 0) diffs++;
        if (fabs((double)a - (double)b) > worst) worst = fabs((double)a - (double)b);
    }
    printf("  samples compared      : %d\n", 1831 * 10);
    printf("  bit-identical mismatch: %d\n", diffs);
    printf("  max abs difference    : %.3e\n", worst);
    printf("  [%s] trapezoid(r=0.5) is identical to the triangle\n\n",
           (diffs == 0) ? "PASS" : "FAIL");
    return (diffs == 0) ? 0 : 1;
}

/* Separate binaries, built at other table sizes. */
static int mode_lut_only(void)
{
    double h = 2.0 * M_PI / (double)WAVEFORM_SIN_TABLE_SIZE;
    double bound = h * h / 8.0;
    double worst = measure_lut_error();
    int ok = (worst <= bound * 1.02) && (worst > bound * 0.5);

    printf("  table %4u entries: measured max error %.6e, bound h^2/8 = %.6e  [%s]\n",
           (unsigned)WAVEFORM_SIN_TABLE_SIZE, worst, bound, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

/* ========================================================================= */

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--ramp-equiv") == 0) return mode_ramp_equiv();
    if (argc > 1 && strcmp(argv[1], "--lut-only")   == 0) return mode_lut_only();

    printf("===========================================================================\n");
    printf(" CM7 setpoint waveform generator - host test harness\n");
    printf(" Testing the real firmware module: CM7/application/source/waveform.c\n");
    printf(" sine table %u entries | trapezoid ramp fraction %.2f\n",
           (unsigned)WAVEFORM_SIN_TABLE_SIZE, (double)WAVEFORM_TRAPEZOID_RAMP_FRACTION);
    printf("===========================================================================\n");

    section_worked_example();
    section_full_cycle();
    section_ascii_plots();
    section_csv();

    printf("\n");
    printf("===========================================================================\n");
    printf(" SECTION 5 - Check families\n");
    printf("===========================================================================\n");

    family_frequency();
    family_shapes();
    family_lut();
    family_semantics();
    family_degenerate();
    family_accumulation();
    family_increment_precision();
    family_determinism();
    family_trapezoid();

    printf("\n===========================================================================\n");
    printf(" TOTAL: %d passed, %d failed\n", g_pass, g_fail);
    printf(" %s\n", (g_fail == 0) ? "ALL CHECKS PASSED" : "*** THERE ARE FAILURES ***");
    printf("===========================================================================\n");
    return (g_fail == 0) ? 0 : 1;
}
