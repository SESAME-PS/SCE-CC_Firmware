/*
 * model.h
 *
 * The measurement machinery both check files share: complex arithmetic, the
 * three candidate filters as frequency responses, an independent Butterworth
 * design, and the four figures every candidate is judged on.
 *
 * TWO RULES, and everything here follows from them.
 *
 * ONE CODE PATH, MANY CONFIGURATIONS. The boxcar, the one-pole and the biquad
 * are all reached through the same resp_fn pointer, and every figure below takes
 * that pointer. A comparison between them is therefore one piece of arithmetic
 * run three times, not three pieces of arithmetic that have to be trusted to
 * agree. This is what makes ADR 0003's tables a measurement rather than three
 * independent claims.
 *
 * EXPECTED VALUES ARE DERIVED, NEVER TRANSCRIBED. The reference response of the
 * section is computed in double from the bilinear Butterworth definition, and
 * the module's own response is obtained by RUNNING the module. Nothing in this
 * file reads a number out of the firmware's coefficient table and calls it the
 * expected value - that is precisely the mistake that let a 10 kHz design ship
 * on a 7.5 kHz stream.
 *
 * FREQUENCIES ARE RATIOS. Every frequency here is r = f/fs. The filters are all
 * digital and their responses are periodic in r with period 1, which is not an
 * approximation to be apologised for - it is exactly why evaluating at
 * r = 12700/7500 automatically gives the response at the 2300 Hz image the ADC
 * actually produces.
 */

#ifndef MODEL_H_
#define MODEL_H_

#include "biquad.h"

/* --------------------------------------------------------------------------
 * Complex arithmetic, in double
 * --------------------------------------------------------------------------*/
typedef struct
{
    double re;
    double im;
} cplx_t;

cplx_t cplx_mul(cplx_t a, cplx_t b);
cplx_t cplx_div(cplx_t a, cplx_t b);
double cplx_abs(cplx_t a);
double cplx_arg(cplx_t a);

/* --------------------------------------------------------------------------
 * The three candidates, all as H(e^jw) at w = 2*pi*r
 * --------------------------------------------------------------------------*/

/* One second-order section from a coefficient set, in the module's own sign
 * convention. Written out here a second time, from the transfer function rather
 * than from the recurrence, so that agreeing with the module is evidence and not
 * a tautology. */
cplx_t resp_biquad_coeffs(const biquad_coeffs_t *c, double r);

/* An N-sample boxcar - the filter this work replaces. */
cplx_t resp_boxcar(int taps, double r);

/* A one-pole exponential average, y += alpha*(x - y): the cheap answer ADR 0003
 * tested hardest against. */
cplx_t resp_onepole(double alpha, double r);

/* The alpha whose -3 dB corner sits at corner_ratio = fc/fs. */
double onepole_alpha(double corner_ratio);

/* Generic entry point. ctx is a resp_ctx_t. */
typedef struct
{
    enum { RESP_BIQUAD, RESP_BOXCAR, RESP_ONEPOLE } kind;
    biquad_coeffs_t coeffs;     /* RESP_BIQUAD  */
    biquad_corner_t corner;     /* RESP_BIQUAD, for the time-domain chain */
    int             taps;       /* RESP_BOXCAR  */
    double          alpha;      /* RESP_ONEPOLE */
    const char     *label;
} resp_ctx_t;

cplx_t resp_of(const resp_ctx_t *ctx, double r);

resp_ctx_t resp_ctx_biquad(biquad_corner_t corner);
resp_ctx_t resp_ctx_boxcar(int taps);
resp_ctx_t resp_ctx_onepole(double corner_ratio);

/* --------------------------------------------------------------------------
 * The independent design
 * --------------------------------------------------------------------------*/

/* A second-order Butterworth low-pass at fc/fs = ratio, bilinear-transformed
 * with the pre-warp folded in, computed here from the definition. This is what
 * the firmware's table is checked against. */
void design_butterworth2(double ratio, double coeffs_out[5]);

/* --------------------------------------------------------------------------
 * Running the real module
 * --------------------------------------------------------------------------*/

/* The module's impulse response, obtained by stepping the real biquad_step()
 * over an impulse. Not a formula - this is the thing under test. */
void module_impulse(biquad_corner_t corner, double *taps_out, int count);

/* The DTFT of a tap sequence, evaluated at r. Used to turn the measured impulse
 * response into a measured frequency response. */
cplx_t dtft(const double *taps, int count, double r);

/* The step response of an independently designed section at fc/fs = ratio, run
 * in double. The reference the module's own step response is judged against -
 * the analog prototype is NOT that reference, because the bilinear transform
 * preserves the frequency response and not the step response, and at the wide
 * end of the table the difference is visible. */
void reference_step(double ratio, double *out, int count);

/* --------------------------------------------------------------------------
 * The figures
 *
 * Frequencies in, dB and degrees out. Every one of them takes a resp_ctx_t, so
 * every candidate is measured by the same code.
 * --------------------------------------------------------------------------*/

/* 20*log10|H| at r. */
double fig_gain_db(const resp_ctx_t *ctx, double r);

/* Phase LAG in degrees at r - positive is delay, which is how a control
 * engineer reads it. */
double fig_lag_deg(const resp_ctx_t *ctx, double r);

/* The largest gain, in dB, over any band that folds into the control band when
 * the stream is decimated by m, and - through at_r, when it is not NULL - the
 * frequency at which that worst case occurs, as a ratio of fs.
 *
 * This is the honest anti-alias figure. A single tone at the nominal resonance
 * is not: it can land in a sinc null and flatter a filter that has no such
 * rejection a hundred hertz either side.
 *
 * Reporting WHERE matters as much as reporting how much, because the two
 * candidates fail in different places. The boxcar's worst case sits on a sinc
 * lobe peak BETWEEN two nulls, well inside the band rather than at its edge, so
 * a reader who assumes the edge will look at the wrong frequency and a coarse
 * grid that happened to sample near the nulls would report it several dB better
 * than it is. The biquad's sits at the low edge, because its response only
 * falls.
 *
 * The control band is band_ratio (of the DECIMATED rate) wide, so the bands
 * searched are k/m +- band_ratio/m for every k that stays at or below Nyquist.
 * Returns -INFINITY when m is 1, where nothing folds, and leaves at_r at zero. */
double fig_worst_foldin_db(const resp_ctx_t *ctx, int m, double band_ratio,
                           double *at_r);

/* White-noise power gain in dB: 2 * integral over [0, 0.5] of |H|^2. Exactly
 * 1/N for an N-tap boxcar, which is the check on the integrator. */
double fig_noise_db(const resp_ctx_t *ctx);

/* The median of 20*log10|H| over r in [lo, hi]. Used for the component
 * tolerance sweep, where the question is what rejection holds across the band a
 * real L and a real C can actually resonate in - not what it does at nominal. */
double fig_median_db(const resp_ctx_t *ctx, double r_lo, double r_hi);

/* The WORST (least attenuated) 20*log10|H| over the same range, and where it
 * occurs. The median says what rejection typically holds across the band; this
 * says what the band's worst corner does, which for a range that straddles a
 * multiple of fs is a different and much less comfortable number. */
double fig_worst_over_band_db(const resp_ctx_t *ctx, double r_lo, double r_hi,
                              double *at_r);

/* The width, as a ratio of fs, of the band around an exact multiple of fs in
 * which rejection is worse than threshold_db. This is where no digital filter on
 * this stream can help: content there aliases to DC and is indistinguishable
 * from a real offset. */
double fig_blindspot_width(const resp_ctx_t *ctx, double threshold_db);

/* The boxcar length whose phase lag at r matches this candidate's, as a real
 * number so the rounding is the reader's to do. */
double fig_equivalent_boxcar(const resp_ctx_t *ctx, double r);

/* --------------------------------------------------------------------------
 * The measurement chain
 *
 * ADC sampling at fs -> the section, stepped once per sample -> decimation by m.
 * Driven in the TIME domain with the real module, so it exercises the wiring
 * rather than the algebra.
 * --------------------------------------------------------------------------*/

/* Drives the chain with a unit-amplitude tone at r = f/fs and returns the
 * amplitude that survives to the loop, in dB. When folded_out is not NULL it
 * also reports the frequency the loop actually sees, as a ratio of the loop
 * rate - which is how the 12.7 kHz -> 2300 Hz -> 425 Hz arithmetic gets checked
 * by measurement rather than by long division.
 *
 * The chain is driven twice, with a cosine and with a sine, and the amplitude
 * read off as sqrt(y_cos^2 + y_sin^2). For a linear filter those two outputs are
 * in exact quadrature, so this is an exact amplitude from a single decimated
 * sample - no correlation window, and no degeneracy when the tone folds close to
 * DC, which is exactly the region the interesting cases live in. */
double chain_tone_db(const resp_ctx_t *ctx, double r, int m, double *folded_out);

/* One loop iteration's worth of the chain from a steady input: primes (or
 * resets) the section, feeds `m` samples of a constant, and returns what the
 * loop would read. With priming that is the constant; from reset it is not, and
 * the difference is the transient the integrator would wind against. */
double chain_first_iteration(biquad_corner_t corner, double constant, int m, int primed);

/* The same for the boxcar, from a ring already full of the constant - the
 * behaviour the biquad has to match on enable. */
double chain_first_iteration_boxcar(int taps, double constant);

#endif /* MODEL_H_ */
