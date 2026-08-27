/*
 * model.c
 *
 * See model.h for what this is and the two rules it follows.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "model.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* --------------------------------------------------------------------------
 * Complex arithmetic
 * --------------------------------------------------------------------------*/
cplx_t cplx_mul(cplx_t a, cplx_t b)
{
    cplx_t r;
    r.re = a.re * b.re - a.im * b.im;
    r.im = a.re * b.im + a.im * b.re;
    return r;
}

cplx_t cplx_div(cplx_t a, cplx_t b)
{
    double d = b.re * b.re + b.im * b.im;
    cplx_t r;
    r.re = (a.re * b.re + a.im * b.im) / d;
    r.im = (a.im * b.re - a.re * b.im) / d;
    return r;
}

double cplx_abs(cplx_t a) { return sqrt(a.re * a.re + a.im * a.im); }
double cplx_arg(cplx_t a) { return atan2(a.im, a.re); }

/* e^(-j*2*pi*r), the unit-delay operator z^-1 at normalised frequency r. */
static cplx_t unit_delay(double r)
{
    double w = 2.0 * M_PI * r;
    cplx_t z;
    z.re =  cos(w);
    z.im = -sin(w);
    return z;
}

/* --------------------------------------------------------------------------
 * The three candidates
 * --------------------------------------------------------------------------*/
cplx_t resp_biquad_coeffs(const biquad_coeffs_t *c, double r)
{
    cplx_t z1 = unit_delay(r);
    cplx_t z2 = cplx_mul(z1, z1);
    cplx_t num, den;

    num.re = (double)c->b0 + (double)c->b1 * z1.re + (double)c->b2 * z2.re;
    num.im =                 (double)c->b1 * z1.im + (double)c->b2 * z2.im;

    /* The denominator is 1 - a1*z^-1 - a2*z^-2. The minus signs are the whole
     * sign convention, written out once, here. */
    den.re = 1.0 - (double)c->a1 * z1.re - (double)c->a2 * z2.re;
    den.im =     - (double)c->a1 * z1.im - (double)c->a2 * z2.im;

    return cplx_div(num, den);
}

cplx_t resp_boxcar(int taps, double r)
{
    /* Summed term by term rather than through the closed-form sinc ratio: the
     * closed form is singular at every multiple of fs and the sum is not, and
     * the sum is also the definition rather than a rearrangement of it. */
    cplx_t h = { 0.0, 0.0 };
    double w = 2.0 * M_PI * r;

    for (int k = 0; k < taps; k++)
    {
        h.re += cos(w * (double)k);
        h.im -= sin(w * (double)k);
    }

    h.re /= (double)taps;
    h.im /= (double)taps;
    return h;
}

cplx_t resp_onepole(double alpha, double r)
{
    cplx_t z1 = unit_delay(r);
    cplx_t num, den;

    num.re = alpha;
    num.im = 0.0;

    den.re = 1.0 - (1.0 - alpha) * z1.re;
    den.im =     - (1.0 - alpha) * z1.im;

    return cplx_div(num, den);
}

double onepole_alpha(double corner_ratio)
{
    /* The pole placed so the -3 dB point lands on corner_ratio, which is the
     * mapping that makes "a 126 Hz one-pole" mean what a control engineer
     * expects it to mean. */
    return 1.0 - exp(-2.0 * M_PI * corner_ratio);
}

cplx_t resp_of(const resp_ctx_t *ctx, double r)
{
    switch (ctx->kind)
    {
        case RESP_BIQUAD:  return resp_biquad_coeffs(&ctx->coeffs, r);
        case RESP_BOXCAR:  return resp_boxcar(ctx->taps, r);
        default:           return resp_onepole(ctx->alpha, r);
    }
}

resp_ctx_t resp_ctx_biquad(biquad_corner_t corner)
{
    resp_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.kind   = RESP_BIQUAD;
    ctx.coeffs = biquad_corner_table[corner].coeffs;
    ctx.corner = corner;
    ctx.label  = "biquad";
    return ctx;
}

resp_ctx_t resp_ctx_boxcar(int taps)
{
    resp_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.kind  = RESP_BOXCAR;
    ctx.taps  = taps;
    ctx.label = "boxcar";
    return ctx;
}

resp_ctx_t resp_ctx_onepole(double corner_ratio)
{
    resp_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.kind  = RESP_ONEPOLE;
    ctx.alpha = onepole_alpha(corner_ratio);
    ctx.label = "one-pole";
    return ctx;
}

/* --------------------------------------------------------------------------
 * The independent design
 * --------------------------------------------------------------------------*/
void design_butterworth2(double ratio, double coeffs_out[5])
{
    /* Bilinear transform of the second-order Butterworth prototype
     * 1 / (s^2 + sqrt(2)s + 1), with the frequency pre-warp folded into K so
     * the digital -3 dB point lands exactly on ratio*fs. */
    double k    = tan(M_PI * ratio);
    double k2   = k * k;
    double norm = 1.0 + sqrt(2.0) * k + k2;

    coeffs_out[0] = k2 / norm;                                  /* b0 */
    coeffs_out[1] = 2.0 * k2 / norm;                            /* b1 */
    coeffs_out[2] = k2 / norm;                                  /* b2 */
    coeffs_out[3] = 2.0 * (1.0 - k2) / norm;                    /* a1 */
    coeffs_out[4] = -(1.0 - sqrt(2.0) * k + k2) / norm;         /* a2 */
}

/* --------------------------------------------------------------------------
 * Running the real module
 * --------------------------------------------------------------------------*/
void module_impulse(biquad_corner_t corner, double *taps_out, int count)
{
    biquad_t filter;
    biquad_init(&filter, corner);

    for (int n = 0; n < count; n++)
    {
        float x = (n == 0) ? 1.0f : 0.0f;
        taps_out[n] = (double)biquad_step(&filter, x);
    }
}

void reference_step(double ratio, double *out, int count)
{
    /* The same transposed direct form II the module runs, written out here
     * against the independently designed coefficients and stepped in double.
     * Writing the recurrence a second time is deliberate: agreeing with the
     * module is then evidence that the module implements this recurrence, not a
     * tautology about one piece of code agreeing with itself. */
    double c[5];
    double d1 = 0.0, d2 = 0.0;

    design_butterworth2(ratio, c);

    for (int n = 0; n < count; n++)
    {
        double x = 1.0;
        double y = c[0] * x + d1;

        d1 = c[1] * x + c[3] * y + d2;
        d2 = c[2] * x + c[4] * y;

        out[n] = y;
    }
}

cplx_t dtft(const double *taps, int count, double r)
{
    cplx_t h = { 0.0, 0.0 };
    double w = 2.0 * M_PI * r;

    for (int k = 0; k < count; k++)
    {
        h.re += taps[k] * cos(w * (double)k);
        h.im -= taps[k] * sin(w * (double)k);
    }
    return h;
}

/* --------------------------------------------------------------------------
 * The figures
 * --------------------------------------------------------------------------*/
double fig_gain_db(const resp_ctx_t *ctx, double r)
{
    return 20.0 * log10(cplx_abs(resp_of(ctx, r)));
}

double fig_lag_deg(const resp_ctx_t *ctx, double r)
{
    return -cplx_arg(resp_of(ctx, r)) * 180.0 / M_PI;
}

/* Resolution of every band search below. 4001 points across a band 8% of fs
 * wide is a step of 1.6e-05 of fs - 0.12 Hz at 7.5 kHz - which is fine enough
 * that the interior maxima these searches exist to find are not stepped over.
 * The boxcar is why the resolution has to be stated: its worst fold-in sits on a
 * sinc lobe peak between two nulls, not at a band edge, and a coarse grid that
 * happened to sample near the nulls would report it 3 dB better than it is. */
#define BAND_POINTS   4001

double fig_worst_foldin_db(const resp_ctx_t *ctx, int m, double band_ratio,
                           double *at_r)
{
    double worst    = -INFINITY;
    double worst_at = 0.0;

    if (at_r != NULL) { *at_r = 0.0; }

    if (m <= 1)
    {
        return -INFINITY;   /* nothing is decimated, so nothing folds */
    }

    /* The loop rate is fs/m, so its images sit at k/m and the control band is
     * band_ratio/m wide on either side. */
    double half = band_ratio / (double)m;

    for (int k = 1; k <= m / 2; k++)
    {
        double centre = (double)k / (double)m;
        double lo     = centre - half;
        double hi     = centre + half;

        if (lo < half)  { lo = half; }      /* never count the baseband itself */
        if (hi > 0.5)   { hi = 0.5;  }      /* above Nyquist the ADC has already
                                             * folded it; H is symmetric there */
        if (hi <= lo)   { continue; }

        for (int i = 0; i < BAND_POINTS; i++)
        {
            double r  = lo + (hi - lo) * (double)i / (double)(BAND_POINTS - 1);
            double db = fig_gain_db(ctx, r);
            if (db > worst) { worst = db; worst_at = r; }
        }
    }

    if (at_r != NULL) { *at_r = worst_at; }

    return worst;
}

double fig_noise_db(const resp_ctx_t *ctx)
{
    /* Simpson over [0, 0.5]. The integrand is smooth and the panel count is
     * large, so this lands on 1/N for a boxcar to eleven digits - which is how
     * the integrator itself is checked. */
    const int panels = 20000;      /* even, as Simpson requires */
    double    h      = 0.5 / (double)panels;
    double    sum    = 0.0;

    for (int i = 0; i <= panels; i++)
    {
        double r = h * (double)i;
        double a = cplx_abs(resp_of(ctx, r));
        double w = (i == 0 || i == panels) ? 1.0 : ((i % 2) ? 4.0 : 2.0);
        sum += w * a * a;
    }

    return 10.0 * log10(2.0 * sum * h / 3.0);
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

double fig_median_db(const resp_ctx_t *ctx, double r_lo, double r_hi)
{
    const int count = 2001;
    double   *db    = malloc((size_t)count * sizeof(double));
    double    result;

    for (int i = 0; i < count; i++)
    {
        double r = r_lo + (r_hi - r_lo) * (double)i / (double)(count - 1);
        db[i] = fig_gain_db(ctx, r);
    }

    qsort(db, (size_t)count, sizeof(double), cmp_double);
    result = db[count / 2];
    free(db);
    return result;
}

double fig_worst_over_band_db(const resp_ctx_t *ctx, double r_lo, double r_hi,
                              double *at_r)
{
    /* Same grid as the median, so the two figures describe the same sweep. */
    const int count = 2001;
    double    worst = -INFINITY;
    double    at    = r_lo;

    for (int i = 0; i < count; i++)
    {
        double r  = r_lo + (r_hi - r_lo) * (double)i / (double)(count - 1);
        double db = fig_gain_db(ctx, r);
        if (db > worst) { worst = db; at = r; }
    }

    if (at_r != NULL) { *at_r = at; }
    return worst;
}

double fig_blindspot_width(const resp_ctx_t *ctx, double threshold_db)
{
    /* H is periodic in r with period 1, so the band around an exact multiple of
     * fs is the band around DC: walk out from r = 0 until rejection first
     * reaches the threshold, and double it. */
    const int steps = 200000;
    double    limit = 0.5;

    for (int i = 1; i <= steps; i++)
    {
        double r = limit * (double)i / (double)steps;
        if (fig_gain_db(ctx, r) <= threshold_db)
        {
            /* Refine by bisection between the last point above and this one. */
            double lo = limit * (double)(i - 1) / (double)steps;
            double hi = r;
            for (int j = 0; j < 60; j++)
            {
                double mid = 0.5 * (lo + hi);
                if (fig_gain_db(ctx, mid) > threshold_db) { lo = mid; } else { hi = mid; }
            }
            return 2.0 * 0.5 * (lo + hi);
        }
    }

    return 2.0 * limit;   /* never got there: the whole band is inside it */
}

double fig_equivalent_boxcar(const resp_ctx_t *ctx, double r)
{
    /* An N-tap boxcar's phase is exactly linear: lag = w*(N-1)/2 radians. Invert
     * it. Reported as a real number so the reader does the rounding and can see
     * how close the fit actually was. */
    double lag_rad = fig_lag_deg(ctx, r) * M_PI / 180.0;
    double w       = 2.0 * M_PI * r;
    return 1.0 + 2.0 * lag_rad / w;
}

/* --------------------------------------------------------------------------
 * The measurement chain
 * --------------------------------------------------------------------------*/

/* Steps whichever candidate ctx names, one sample at a time, in the time
 * domain. The biquad case is the REAL module; the boxcar case is a ring, which
 * is what read_ADC() used to do on every call. */
typedef struct
{
    const resp_ctx_t *ctx;
    biquad_t          section;
    float             ring[512];
    int               ring_pos;
    double            onepole_y;
} chain_t;

static void chain_start(chain_t *c, const resp_ctx_t *ctx)
{
    memset(c, 0, sizeof(*c));
    c->ctx = ctx;
    if (ctx->kind == RESP_BIQUAD)
    {
        biquad_init(&c->section, ctx->corner);
    }
}

static double chain_sample(chain_t *c, double x)
{
    if (c->ctx->kind == RESP_BIQUAD)
    {
        return (double)biquad_step(&c->section, (float)x);
    }

    if (c->ctx->kind == RESP_BOXCAR)
    {
        double sum = 0.0;
        c->ring[c->ring_pos] = (float)x;
        c->ring_pos = (c->ring_pos + 1) % c->ctx->taps;
        for (int i = 0; i < c->ctx->taps; i++) { sum += (double)c->ring[i]; }
        return sum / (double)c->ctx->taps;
    }

    c->onepole_y += c->ctx->alpha * (x - c->onepole_y);
    return c->onepole_y;
}

double chain_tone_db(const resp_ctx_t *ctx, double r, int m, double *folded_out)
{
    /* Sample a unit tone at fs, filter it one sample at a time with the real
     * module, and keep every m-th output. Twice: once driven by a cosine and
     * once by a sine, so the two decimated outputs are in quadrature and the
     * amplitude is sqrt of their squares - exact, from one sample, at any
     * folded frequency. */
    const int settle = 4000;      /* the narrowest entry's pole is 0.9659; this
                                   * is e^-138 of the initial transient left */
    const int kept   = 64;

    chain_t cos_chain, sin_chain;
    double  w_in = 2.0 * M_PI * r;
    double  amplitude = 0.0;
    double  phase_prev = 0.0, advance = 0.0;

    chain_start(&cos_chain, ctx);
    chain_start(&sin_chain, ctx);

    for (int n = 0; n < settle; n++)
    {
        (void)chain_sample(&cos_chain, cos(w_in * (double)n));
        (void)chain_sample(&sin_chain, sin(w_in * (double)n));
    }

    for (int k = 0; k < kept; k++)
    {
        double yc = 0.0, ys = 0.0;

        for (int i = 0; i < m; i++)
        {
            double n = (double)(settle + k * m + i);
            yc = chain_sample(&cos_chain, cos(w_in * n));
            ys = chain_sample(&sin_chain, sin(w_in * n));
        }

        amplitude += sqrt(yc * yc + ys * ys);

        /* How far the phase moves per LOOP iteration is the frequency the loop
         * sees. Unwrapped into [-pi, pi] so a fold past Nyquist reads as the
         * alias it is rather than as a frequency above Nyquist. */
        double phase = atan2(ys, yc);
        if (k > 0)
        {
            double step = phase - phase_prev;
            while (step >  M_PI) { step -= 2.0 * M_PI; }
            while (step < -M_PI) { step += 2.0 * M_PI; }
            advance += fabs(step);
        }
        phase_prev = phase;
    }

    amplitude /= (double)kept;

    if (folded_out != NULL)
    {
        *folded_out = (advance / (double)(kept - 1)) / (2.0 * M_PI);
    }

    return 20.0 * log10(amplitude);
}

double chain_first_iteration(biquad_corner_t corner, double constant, int m, int primed)
{
    biquad_t filter;
    double   y = 0.0;

    biquad_init(&filter, corner);
    if (primed)
    {
        biquad_prime(&filter, (float)constant);
    }

    for (int n = 0; n < m; n++)
    {
        y = (double)biquad_step(&filter, (float)constant);
    }

    return y;
}

double chain_first_iteration_boxcar(int taps, double constant)
{
    /* The boxcar's own starting condition: read_ADC() averaged the newest `taps`
     * rows of a ring the ADC interrupt had been filling since PWM_Start(), so on
     * enable it saw a full window of the constant. */
    double sum = 0.0;
    for (int i = 0; i < taps; i++) { sum += constant; }
    return sum / (double)taps;
}
