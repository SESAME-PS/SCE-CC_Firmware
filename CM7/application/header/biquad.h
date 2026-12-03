/*
 * biquad.h
 *
 * One second-order IIR section, stepped a single sample at a time.
 *
 * WHAT IT IS FOR
 *   Anti-aliasing a stream before something downstream takes one sample in M
 *   from it. The
 *   feedback path is the case it was written for: the ADC samples at F_ADC, the
 *   voltage loop consumes one sample in M, and anything the section leaves above
 *   the loop's Nyquist folds into the band the loop regulates and is chased as
 *   if it were real. See
 *   docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md for why a
 *   biquad rather than the boxcar it replaced, and what it buys at equal phase.
 *
 * THE CORNER IS A FRACTION OF THE SAMPLE RATE, NOT A FREQUENCY IN HZ
 *   A digital filter's corner is a ratio. Writing it in Hz is what let the table
 *   this module replaces be designed at 10 kHz and shipped on a 7.5 kHz stream,
 *   every label 33% optimistic and nobody the wiser. Here the corner is fc/fs,
 *   so the coefficients are compile-time constants that are correct at every
 *   sample rate the timing chain can produce - and selecting one is an integer
 *   table index, not a five-float handoff into an interrupt.
 *
 *   What moves when the sample rate moves is the corner in Hz. That is not a
 *   regression: the boxcar's sixteen SAMPLES of memory was rate-relative in
 *   exactly the same way.
 *
 * SIGN CONVENTION
 *   The denominator is  1 - a1*z^-1 - a2*z^-2,  so a1 and a2 are stored NEGATED
 *   relative to the textbook form. This is CMSIS's convention, and it is the
 *   single most common way to get a biquad wrong - which is why the host harness
 *   checks it by MEASURING the module's impulse response against an
 *   independently evaluated H(e^jw) rather than by reading this comment.
 *
 * STABILITY AND GAIN
 *   Every table entry is a bilinear-transformed second-order Butterworth, so its
 *   poles are strictly inside the unit circle and its DC gain is exactly unity in
 *   the design. Both are checked over the whole table by the harness; there is no
 *   selectable configuration in which the section can run away or introduce a
 *   calibration error.
 *
 * NO HAL, NO RTOS, NO VOLATILE
 *   Nothing here includes anything but <stdint.h> and <math.h> - the latter only
 *   for fmaf(), which biquad_prime() explains at length - so the module compiles
 *   on a host and its behaviour can be measured rather than argued about - see
 *   Documents_Tools/feedback_filter_test/. Where an instance is shared across
 *   contexts, that is the caller's problem and the caller solves it the way
 *   Common/header/adc_store.h describes. A `volatile` instance would only force
 *   every coefficient back through memory on each access and defeat keeping them
 *   in FPU registers, while providing none of the ordering that actually matters.
 *
 * ---------------------------------------------------------------------------
 * The transposed direct-form II arrangement below was adapted from the CMSIS DSP
 * library provided by ARM for the M0, M3, M4 and M7 microcontrollers. The symbol
 * names are deliberately NOT CMSIS's: the previous version of this file defined
 * arm_biquad_cascade_df2T_f32() and its instance struct with a different
 * signature and a different layout, which made linking the real CMSIS-DSP a
 * duplicate-symbol collision at best and a silent layout mismatch at worst.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *   - Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *   - Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in
 *     the documentation and/or other materials provided with the
 *     distribution.
 *   - Neither the name of ARM LIMITED nor the names of its contributors
 *     may be used to endorse or promote products derived from this
 *     software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 * COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
 * ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 * ---------------------------------------------------------------------------
 *
 * Created: 25/8/2026
 *  Author: Sofian.jafar
 */

#ifndef BIQUAD_H_
#define BIQUAD_H_

#include <math.h>
#include <stdint.h>

/* Filter order and stage count.
 *
 * These exist to be ASSERTED, not to be configured. The predecessor of this file
 * carried an IIR_ORDER macro, an IIR_NUMSTAGES derived from it and a
 * [5*IIR_NUMSTAGES] coefficient array, all describing a cascade - while the code
 * implemented exactly one section and ignored the rest. Setting IIR_ORDER to 4
 * compiled cleanly and was silently wrong. Here, asking for anything this file
 * does not actually implement is a compile error. */
#ifndef BIQUAD_ORDER
#define BIQUAD_ORDER        2u
#endif
#ifndef BIQUAD_STAGES
#define BIQUAD_STAGES       1u
#endif

_Static_assert((BIQUAD_ORDER) == 2u,
               "biquad implements one SECOND-order section; BIQUAD_ORDER must be 2");
_Static_assert((BIQUAD_STAGES) == 1u,
               "biquad implements ONE section, not a cascade; BIQUAD_STAGES must be 1");

/* The five coefficients of one section, in the sign convention above:
 *
 *              b0 + b1*z^-1 + b2*z^-2
 *     H(z) = --------------------------
 *              1  - a1*z^-1 - a2*z^-2
 */
typedef struct
{
    float b0;
    float b1;
    float b2;
    float a1;
    float a2;
} biquad_coeffs_t;

/* One section: its coefficients and the two state words of the transposed
 * direct form II. Small enough to sit in the interrupt's cache line, and cheap
 * enough that there are eight of them.
 *
 * The coefficients live IN the instance rather than behind a pointer, so the
 * step below is self-contained - one object in, one sample out, and no second
 * indirection for the compiler to reason about. */
typedef struct
{
    biquad_coeffs_t coeffs;
    float           d1;
    float           d2;
} biquad_t;

/* The selectable corners: fifteen entries from fs/4 down to fs/512, each named
 * for its divisor. An entry's corner is fs/divisor, so at the default 7.5 kHz
 * sample rate the table spans 1875 Hz down to 14.6 Hz.
 *
 * The spacing is roughly half an octave, alternating x1.5 and x1.333 the way the
 * reachable ADC divider range already does. Half an octave is about 3 dB of
 * rejection and a few degrees of crossover lag per step at the settings this
 * loop uses - fine enough that choosing an entry is choosing a behaviour rather
 * than hunting between two coarse ones.
 *
 * WHY IT STOPS AT fs/512
 *   Not because narrower filters are useless - because float32 stops being able
 *   to describe them. The DC gain is (b0+b1+b2)/(1-a1-a2), and that denominator
 *   is a cancellation of coefficients approaching 2: it is 1.17 at fs/4 and
 *   1.5e-04 at fs/512. A last-bit rounding of a1 is divided by it on the way to
 *   the gain, so the table's DC gain error grows from nothing at fs/4 to 6e-05
 *   at fs/512. That is still eighty times better than the AD7606C's own 0.5%
 *   gain error; one step further, at fs/768, it reaches 4e-04 and the worst case
 *   the rounding allows exceeds the ADC's error outright.
 *
 *   Going below fs/512 honestly would mean storing the section differently - the
 *   denominator as a coefficient in its own right, or a coupled form - which is
 *   a different piece of work with its own arithmetic to prove. The harness
 *   measures the DC gain error of every entry and gates it, so this limit is a
 *   measurement rather than a guess.
 *
 * CHOOSING ONE
 *   The fs/(8M) rule - biquad_corner_for_regulation_divider() - is what the loop
 *   uses when nobody has chosen otherwise, and it holds the crossover lag near
 *   36 degrees for every regulation divider M. Wider entries cost less phase and
 *   reject less; narrower ones cost more phase and reject more. An operator
 *   picks one by divisor, through biquad_corner_for_divisor(). */
typedef enum
{
    BIQUAD_CORNER_FS_DIV_4   = 0,
    BIQUAD_CORNER_FS_DIV_6   = 1,
    BIQUAD_CORNER_FS_DIV_8   = 2,
    BIQUAD_CORNER_FS_DIV_12  = 3,
    BIQUAD_CORNER_FS_DIV_16  = 4,
    BIQUAD_CORNER_FS_DIV_24  = 5,
    BIQUAD_CORNER_FS_DIV_32  = 6,
    BIQUAD_CORNER_FS_DIV_48  = 7,
    BIQUAD_CORNER_FS_DIV_64  = 8,
    BIQUAD_CORNER_FS_DIV_96  = 9,
    BIQUAD_CORNER_FS_DIV_128 = 10,
    BIQUAD_CORNER_FS_DIV_192 = 11,
    BIQUAD_CORNER_FS_DIV_256 = 12,
    BIQUAD_CORNER_FS_DIV_384 = 13,
    BIQUAD_CORNER_FS_DIV_512 = 14,
    BIQUAD_CORNER_COUNT      = 15
} biquad_corner_t;

/* The entry that pairs with the default regulation divider of 4 under the
 * fs/(8M) rule. At the default dividers - 7.5 kHz sampling, a loop running on
 * one sample in four - that is a 234.4 Hz corner, which reproduces the phase of
 * the 16-sample boxcar it replaced almost exactly. */
#ifndef BIQUAD_CORNER_DEFAULT
#define BIQUAD_CORNER_DEFAULT   BIQUAD_CORNER_FS_DIV_32
#endif

/* One row of the table: a divisor and the coefficients designed for it.
 *
 * They share a row deliberately. The divisor is no longer derivable from the
 * enumerator - the series is not a power of two - so in a second array the two
 * could drift, and a filter labelled fs/32 that is really fs/24 is precisely the
 * failure this module was written to end. Here they cannot be separated, and the
 * harness checks every row by recomputing the design from that row's divisor. */
typedef struct
{
    uint32_t        divisor;    /* the corner is fs / divisor */
    biquad_coeffs_t coeffs;
} biquad_entry_t;

/* The table. Defined in biquad.c, one row per entry. */
extern const biquad_entry_t biquad_corner_table[BIQUAD_CORNER_COUNT];

/* The divisor of an entry: its corner is fs/divisor. An unknown corner reports
 * the default entry's divisor rather than zero, which a caller computing
 * fs/divisor would divide by. */
uint32_t biquad_corner_divisor(biquad_corner_t corner);

/* The design ratio fc/fs of an entry, for callers that need to report or check
 * it. The reciprocal of the divisor the coefficients were designed from. */
static inline float biquad_corner_ratio(biquad_corner_t corner)
{
    return 1.0f / (float)biquad_corner_divisor(corner);
}

/* The entry whose corner is fs/(8M), where M is the regulation divider - one
 * eighth of the loop rate left after the loop takes one sample in M.
 *
 * M is rounded DOWN to a power of two, because a wider corner rejects less
 * rather than delaying more, and phase is the scarcer resource in the loop this
 * serves. An 8M outside the table clamps to its ends.
 *
 * Out of line rather than a macro because it is a policy the host harness has to
 * be able to exercise - ADR 0003 tabulates the lag this rule is supposed to hold
 * constant, and the harness is what keeps that table honest. */
biquad_corner_t biquad_corner_for_regulation_divider(uint32_t regulation_divider);

/* The entry closest to a requested divisor, for an operator choosing a corner
 * directly rather than taking the fs/(8M) rule.
 *
 * "Closest" is GEOMETRIC, not arithmetic: the table is a geometric series, so
 * the midpoint between fs/32 and fs/48 is fs/39.2, not fs/40. Rounding
 * arithmetically would bias requests towards the narrower entry all the way up
 * the table, by most of a step at the wide end where the absolute gaps are
 * largest.
 *
 * A request outside the table clamps to its ends, zero included. Callers that
 * want "no request" to mean the fs/(8M) rule have to say so themselves - this
 * only ever answers with a real entry. */
biquad_corner_t biquad_corner_for_divisor(uint32_t divisor);

/* Loads a corner's coefficients into an instance and zeroes its state. An
 * unknown corner falls back to BIQUAD_CORNER_DEFAULT rather than leaving the
 * instance holding zeros, which would silently output nothing at all. */
void biquad_init(biquad_t *filter, biquad_corner_t corner);

/* Zeroes the state, leaving the coefficients alone. "Start from nothing" -
 * deliberately a different function from biquad_prime(), because silently
 * conflating the two is how a startup transient gets hidden. */
static inline void biquad_reset(biquad_t *filter)
{
    filter->d1 = 0.0f;
    filter->d2 = 0.0f;
}

/* Sets the state so the NEXT step returns x, as though the section had been
 * sitting at x forever. "Start from here".
 *
 * The steady state of the recurrence below at a constant input x is
 *
 *     d1 = (b1 + b2 + a1 + a2) * x        d2 = (b2 + a2) * x
 *
 * and unity DC gain makes b0 + b1 + b2 + a1 + a2 = 1, so the first is (1 - b0)*x.
 * The two forms are equal in exact arithmetic; this one is written as `x - b0*x`
 * on purpose. The step computes y = b0*x + d1, so with d1 = x - b0*x the two
 * products cancel EXACTLY in float32 no matter how the five coefficients
 * rounded - the first output is x by construction rather than by the coefficient
 * sum happening to land on one. (It lands on one to within 3.4e-08, so the
 * primed steady state drifts by that much per sample. That is not the point; the
 * first sample being exact is.)
 *
 * WHY fmaf() AND NOT `x - filter->coeffs.b0 * x`
 *   Because the cancellation depends on how the product is rounded, and writing
 *   it as an ordinary expression hands that decision to the optimiser. A
 *   compiler may contract `a*b + c` into a single fused operation with one
 *   rounding, or leave it as two with two, and it may make that choice
 *   differently here than in biquad_step() below - different translation unit,
 *   different optimisation level, different compiler.
 *
 *   Three of the four combinations are exact. The fourth - this function NOT
 *   fused while the step IS - is not, and returns the input off by one ulp for
 *   about one raw count in sixty. Cortex-M7 at -O3 happens to fuse both, and an
 *   x86-64 host without FMA fuses neither, so the trap is invisible from either
 *   end and would have been left standing.
 *
 *   fmaf() is the fused operation named explicitly, so there is no choice left
 *   to make. On this target it is the single vfms.f32 the compiler was emitting
 *   anyway, so it costs nothing. Family B17 of the harness checks all four
 *   combinations rather than trusting any of this. */
static inline void biquad_prime(biquad_t *filter, float x)
{
    filter->d1 = fmaf(-filter->coeffs.b0, x, x);
    filter->d2 = (filter->coeffs.b2 + filter->coeffs.a2) * x;
}

/* Advances the section by one sample and returns the filtered value.
 *
 * Transposed direct form II. Five multiply-accumulates and two state words; the
 * project's own toolchain at the project's own flags compiles it to four
 * vfma.f32 and one vmul.f32, which is optimal. It is inline so that using it in
 * an interrupt costs the arithmetic and nothing else - no call, no frame, no
 * round trip through memory. The version this replaced was wrapped in
 * #pragma GCC optimize("O0") and cost 55 instructions, 23 of them spills, for
 * the same five operations.
 *
 * The first line is an explicit fmaf() for the reason biquad_prime() gives at
 * length: it is the half of the cancellation that lives here, and the two halves
 * have to round the same way. The remaining four products are left as ordinary
 * expressions - nothing depends on how they round, and the compiler contracts
 * them well. */
static inline float biquad_step(biquad_t *filter, float x)
{
    float y = fmaf(filter->coeffs.b0, x, filter->d1);

    filter->d1 = filter->coeffs.b1 * x + filter->coeffs.a1 * y + filter->d2;
    filter->d2 = filter->coeffs.b2 * x + filter->coeffs.a2 * y;

    return y;
}

#endif /* BIQUAD_H_ */
