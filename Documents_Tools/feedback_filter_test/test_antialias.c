/*
 * test_antialias.c
 *
 * What the filter is actually for, and the tables ADR 0003 rests on.
 *
 * The decision to replace the boxcar was argued in numbers. These families
 * recompute every one of those numbers - from the same code path, with the
 * boxcar and the biquad reached through one function pointer - and fail if the
 * ADR's tables do not come back. If somebody changes the table, the crossover
 * assumption or the control-band width, the ADR stops being true and this stops
 * passing on the same afternoon.
 *
 * The last three families are the measurement CHAIN rather than the filter:
 * sampling at F_ADC, one section per sample, decimation by M, driven in the time
 * domain with the real module. They are what makes the fold arithmetic
 * (12.7 kHz -> 2300 Hz at F_ADC -> 425 Hz at F_LOOP) a measurement instead of a
 * long division nobody checked - the previous one in regulator.c was wrong for
 * as long as it stood.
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

/* ===========================================================================
 * The plant, and the loop that regulates it
 *
 * The output LC and its Q are ESTIMATES - the same estimates ADR 0002 flagged as
 * the least well known figures in this design - so everything below that depends
 * on them is swept rather than evaluated at nominal.
 * ===========================================================================*/
#define PLANT_L_H            4.7e-6
#define PLANT_C_F            33.5e-6
#define PLANT_TOLERANCE      0.20        /* +-20% on each part */

/* The nominal resonance ADR 0003 sizes everything against, and does its fold
 * arithmetic with: 12700 Hz -> 2300 Hz at F_ADC -> 425 Hz at F_LOOP.
 *
 * The stated L and C actually resonate at 12684 Hz. The ADR rounds that to
 * 12.7 kHz and then uses the rounded figure, which is the right call - the Q is
 * an estimate and the parts carry +-20%, so a 0.13% difference in the centre
 * frequency is noise - but the two must not be silently interchanged. Sixteen
 * hertz at F_ADC moves the fold by sixteen hertz at F_LOOP, and at the ADC
 * dividers where the image lands near DC it moves the rejection by several dB.
 * Family A0 pins the rounding down so it stays a rounding rather than becoming a
 * disagreement. */
#define PLANT_RESONANCE_HZ   12700.0

/* The default timing chain, from the REAL configuration header. */
#define F_PWM_DEFAULT        ((double)PWM_FREQUENCY_HZ_DEFAULT)
#define F_ADC_DEFAULT        (F_PWM_DEFAULT / (double)ADC_FREQ_DIVIDER_DEFAULT)
#define M_DEFAULT            ((int)REGULATION_DIVIDER_DEFAULT)
#define F_LOOP_DEFAULT       (F_ADC_DEFAULT / (double)M_DEFAULT)

/* The loop's crossover, as a fraction of its own rate. 100 Hz at the default
 * 1875 Hz loop - the frequency the current PI gains were chosen around - and
 * expressed as a ratio so that the "does the phase budget hold as M moves"
 * question has a well posed answer. */
#define CROSSOVER_RATIO      (100.0 / 1875.0)

/* The control band, as a fraction of the loop rate: three times the crossover,
 * i.e. DC-300 Hz at the default. Anything that folds into this band is a
 * disturbance the loop will chase. */
#define CONTROL_BAND_RATIO   (3.0 * CROSSOVER_RATIO)

/* The boxcar this work replaces. */
#define BOXCAR_TAPS          16

/* The one-pole corner ADR 0003 matched to the boxcar's phase. */
#define ONEPOLE_MATCHED_HZ   126.0

/* How close a reproduced figure has to be to the ADR's, which quotes one
 * decimal place. */
#define DB_TOL               0.15
#define DEG_TOL              0.15

static double plant_resonance_hz(void)
{
    return PLANT_RESONANCE_HZ;
}

/* What the stated L and C actually resonate at, before the ADR rounds it. */
static double plant_resonance_from_lc(void)
{
    return 1.0 / (2.0 * M_PI * sqrt(PLANT_L_H * PLANT_C_F));
}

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

/* Where a frequency lands after being sampled at fs and then decimated by m.
 * Written once, used by the checks and by the report, so the table and the gate
 * cannot disagree about what folding means. */
static double fold_to(double f_hz, double rate_hz)
{
    double g = fmod(fabs(f_hz), rate_hz);
    if (g > rate_hz / 2.0) { g = rate_hz - g; }
    return g;
}

/* ===========================================================================
 * A0 - the nominal resonance is a rounding of the stated L and C
 * ===========================================================================*/
static void check_plant(void)
{
    double exact = plant_resonance_from_lc();

    printf("\n");
    printf("===========================================================================\n");
    printf(" The plant every figure below is sized against\n");
    printf("===========================================================================\n");
    printf("\n");
    printf("   L = %.2f uH, C = %.1f uF  ->  resonance %.0f Hz\n",
           PLANT_L_H * 1e6, PLANT_C_F * 1e6, exact);
    printf("   ADR 0003 rounds that to %.0f Hz and does its fold arithmetic there.\n",
           PLANT_RESONANCE_HZ);
    printf("   Both numbers are estimates: the Q is not measured and each part carries\n");
    printf("   +-%.0f%%, which moves the resonance over %.0f-%.0f Hz.\n",
           PLANT_TOLERANCE * 100.0,
           PLANT_RESONANCE_HZ / (1.0 + PLANT_TOLERANCE),
           PLANT_RESONANCE_HZ / (1.0 - PLANT_TOLERANCE));

    CHECK("A0", "the nominal resonance is the stated L and C, rounded",
          fabs(exact - PLANT_RESONANCE_HZ) < 50.0,
          "L and C resonate at %.1f Hz, ADR 0003 uses %.0f", exact, PLANT_RESONANCE_HZ);
}

/* ===========================================================================
 * A1 - ADR 0003's matched-phase table
 * ===========================================================================*/
static void check_matched_phase_table(void)
{
    double fs   = F_ADC_DEFAULT;
    double fres = plant_resonance_hz();
    double r_x  = CROSSOVER_RATIO / (double)M_DEFAULT;   /* crossover, as f/fs */

    struct row
    {
        const char *label;
        resp_ctx_t  ctx;
        double      corner_hz;
        double      want_droop, want_res, want_fold, want_noise, want_lag;
    } rows[3];

    rows[0].label     = "boxcar N=16 (today)";
    rows[0].ctx       = resp_ctx_boxcar(BOXCAR_TAPS);
    rows[0].corner_hz = 0.0;
    rows[0].want_droop = -0.66; rows[0].want_res = -33.2;
    rows[0].want_fold  = -20.1; rows[0].want_noise = -12.0; rows[0].want_lag = 36.0;

    rows[1].label     = "biquad, fs/32";
    rows[1].ctx       = resp_ctx_biquad(BIQUAD_CORNER_FS_DIV_32);
    rows[1].corner_hz = fs / 32.0;
    rows[1].want_droop = -0.14; rows[1].want_res = -46.6;
    rows[1].want_fold  = -35.9; rows[1].want_noise = -11.6; rows[1].want_lag = 36.3;

    rows[2].label     = "one-pole";
    rows[2].ctx       = resp_ctx_onepole(ONEPOLE_MATCHED_HZ / fs);
    rows[2].corner_hz = ONEPOLE_MATCHED_HZ;
    rows[2].want_droop = -2.11; rows[2].want_res = -23.8;
    rows[2].want_fold  = -21.3; rows[2].want_noise = -12.8; rows[2].want_lag = 36.0;

    printf("\n");
    printf("===========================================================================\n");
    printf(" ADR 0003, matched phase: what each filter buys for the same 36 deg of lag\n");
    printf("===========================================================================\n");
    printf("\n");
    printf(" Sampling %.0f Hz, decimation by %d, crossover %.1f Hz, control band DC-%.0f Hz,\n",
           fs, M_DEFAULT, r_x * fs, CONTROL_BAND_RATIO * F_LOOP_DEFAULT);
    printf(" nominal resonance %.0f Hz -> %.0f Hz at F_ADC -> %.0f Hz at F_LOOP.\n",
           fres, fold_to(fres, fs), fold_to(fold_to(fres, fs), F_LOOP_DEFAULT));
    printf("\n");
    printf("  %-22s %9s %7s %9s %11s %13s %11s %8s\n",
           "filter", "corner", "lag", "droop", "at 12.7kHz", "worst fold-in",
           "worst at", "noise");
    printf("  --------------------------------------------------------------------------------------------------\n");

    for (int i = 0; i < 3; i++)
    {
        struct row *w = &rows[i];

        double lag   = fig_lag_deg(&w->ctx, r_x);
        double droop = fig_gain_db(&w->ctx, r_x);
        double res   = fig_gain_db(&w->ctx, fres / fs);
        double fold_at = 0.0;
        double fold  = fig_worst_foldin_db(&w->ctx, M_DEFAULT, CONTROL_BAND_RATIO,
                                           &fold_at);
        double noise = fig_noise_db(&w->ctx);

        if (w->corner_hz > 0.0)
        {
            printf("  %-22s %8.1f %7.1f %9.2f %10.1f %12.1f %10.0f %8.1f\n",
                   w->label, w->corner_hz, lag, droop, res, fold,
                   fold_at * fs, noise);
        }
        else
        {
            printf("  %-22s %8s %7.1f %9.2f %10.1f %12.1f %10.0f %8.1f\n",
                   w->label, "-", lag, droop, res, fold, fold_at * fs, noise);
        }

        CHECK("A1", "ADR 0003 matched-phase table reproduces",
              fabs(lag - w->want_lag) < DEG_TOL,
              "%s lag %.2f deg, ADR says %.1f", w->label, lag, w->want_lag);
        CHECK("A1", "ADR 0003 matched-phase table reproduces",
              fabs(droop - w->want_droop) < DB_TOL,
              "%s droop %.3f dB, ADR says %.2f", w->label, droop, w->want_droop);
        CHECK("A1", "ADR 0003 matched-phase table reproduces",
              fabs(res - w->want_res) < DB_TOL,
              "%s at resonance %.2f dB, ADR says %.1f", w->label, res, w->want_res);
        CHECK("A1", "ADR 0003 matched-phase table reproduces",
              fabs(fold - w->want_fold) < DB_TOL,
              "%s worst fold-in %.2f dB, ADR says %.1f", w->label, fold, w->want_fold);
        CHECK("A1", "ADR 0003 matched-phase table reproduces",
              fabs(noise - w->want_noise) < DB_TOL,
              "%s noise %.2f dB, ADR says %.1f", w->label, noise, w->want_noise);
    }

    /* The headline claim: 15.8 dB more rejection for the same phase. Checked as
     * a difference rather than as two absolutes, because that is the claim. */
    double box_at = 0.0, biq_at = 0.0;
    double gain_boxcar = fig_worst_foldin_db(&rows[0].ctx, M_DEFAULT,
                                             CONTROL_BAND_RATIO, &box_at);
    double gain_biquad = fig_worst_foldin_db(&rows[1].ctx, M_DEFAULT,
                                             CONTROL_BAND_RATIO, &biq_at);
    double improvement = gain_boxcar - gain_biquad;

    printf("\n   biquad buys %.1f dB of worst-case fold-in rejection over the boxcar,\n",
           improvement);
    printf("   for %.1f deg of extra lag at the crossover.\n",
           fig_lag_deg(&rows[1].ctx, r_x) - fig_lag_deg(&rows[0].ctx, r_x));
    printf("\n   The two fail in different places, which is why the 'worst at' column\n");
    printf("   is there. The boxcar's worst case is at %.0f Hz - a sinc lobe PEAK\n",
           box_at * fs);
    printf("   between the nulls at %.0f and %.0f Hz, not the %.0f Hz band edge, so\n",
           floor(box_at * fs / (fs / BOXCAR_TAPS)) * (fs / BOXCAR_TAPS),
           ceil(box_at * fs / (fs / BOXCAR_TAPS)) * (fs / BOXCAR_TAPS),
           (1.0 / M_DEFAULT - CONTROL_BAND_RATIO / M_DEFAULT) * fs);
    printf("   a grid that sampled near the nulls would flatter it. The biquad's is\n");
    printf("   at %.0f Hz, the low edge, because its response only falls.\n",
           biq_at * fs);

    CHECK("A2", "the biquad's advantage at matched phase is what was claimed",
          fabs(improvement - 15.8) < 0.2,
          "improvement %.2f dB, ADR says 15.8", improvement);

    /* And the other reading of the same trade: held at the boxcar's rejection
     * instead, the biquad needs 14.0 deg against the boxcar's 36.0. */
    double target = gain_boxcar;
    double lo = 1e-4, hi = 0.25;    /* corner as a fraction of fs */
    for (int i = 0; i < 40; i++)
    {
        double      mid = 0.5 * (lo + hi);
        double      c5[5];
        biquad_coeffs_t bc;
        resp_ctx_t  ctx;

        design_butterworth2(mid, c5);
        bc.b0 = (float)c5[0]; bc.b1 = (float)c5[1]; bc.b2 = (float)c5[2];
        bc.a1 = (float)c5[3]; bc.a2 = (float)c5[4];
        memset(&ctx, 0, sizeof(ctx));
        ctx.kind = RESP_BIQUAD; ctx.coeffs = bc; ctx.label = "biquad";

        /* Fold-in gain rises with the corner, so a mid that rejects WORSE than
         * the boxcar means the corner is too wide and the upper bound moves
         * down. Getting this the wrong way round finds the narrowest corner in
         * the search interval rather than the matching one, and reports a
         * flatteringly small lag. */
        if (fig_worst_foldin_db(&ctx, M_DEFAULT, CONTROL_BAND_RATIO, NULL) > target)
        { hi = mid; } else { lo = mid; }
    }
    {
        double c5[5];
        biquad_coeffs_t bc;
        resp_ctx_t ctx;
        double mid = 0.5 * (lo + hi);

        design_butterworth2(mid, c5);
        bc.b0 = (float)c5[0]; bc.b1 = (float)c5[1]; bc.b2 = (float)c5[2];
        bc.a1 = (float)c5[3]; bc.a2 = (float)c5[4];
        memset(&ctx, 0, sizeof(ctx));
        ctx.kind = RESP_BIQUAD; ctx.coeffs = bc; ctx.label = "biquad";

        double lag = fig_lag_deg(&ctx, r_x);
        printf("   at the boxcar's rejection instead, a biquad needs %.1f deg against\n", lag);
        printf("   the boxcar's %.1f - %.0f deg of margin this change deliberately leaves unspent.\n",
               fig_lag_deg(&rows[0].ctx, r_x), fig_lag_deg(&rows[0].ctx, r_x) - lag);

        CHECK("A2", "the biquad's advantage at matched phase is what was claimed",
              fabs(lag - 14.0) < 0.3,
              "at matched rejection the biquad lags %.2f deg, ADR says 14.0", lag);
    }
}

/* ===========================================================================
 * A3 - the fs/(8M) pairing rule
 * ===========================================================================*/
static void check_pairing_rule(void)
{
    static const struct
    {
        int    m;
        double want_lag, want_droop, want_fold, want_boxcar;
        int    has_fold;
    } expect[] = {
        {  1, 34.7, -0.12,   0.0, 5.0,  0 },
        {  2, 36.0, -0.14, -51.7, 9.0,  1 },
        {  4, 36.3, -0.14, -35.9, 16.0, 1 },
        {  8, 36.4, -0.14, -33.7, 31.0, 1 },
        { 16, 36.4, -0.14, -33.3, 62.0, 1 },
    };

    printf("\n");
    printf("===========================================================================\n");
    printf(" ADR 0003, the fs/(8M) rule: the phase budget as the loop rate moves\n");
    printf("===========================================================================\n");
    printf("\n");
    printf("  %-8s %4s %10s %8s %9s %14s %12s\n",
           "entry", "M", "F_LOOP", "lag", "droop", "worst fold-in", "equal boxcar");
    printf("  ------------------------------------------------------------------------------\n");

    for (size_t i = 0; i < sizeof(expect) / sizeof(expect[0]); i++)
    {
        int             m      = expect[i].m;
        biquad_corner_t corner = biquad_corner_for_regulation_divider((uint32_t)m);
        resp_ctx_t      ctx    = resp_ctx_biquad(corner);
        double          r_x    = CROSSOVER_RATIO / (double)m;

        double lag    = fig_lag_deg(&ctx, r_x);
        double droop  = fig_gain_db(&ctx, r_x);
        double fold   = fig_worst_foldin_db(&ctx, m, CONTROL_BAND_RATIO, NULL);
        double boxcar = fig_equivalent_boxcar(&ctx, r_x);

        if (expect[i].has_fold)
        {
            printf("  %-8s %4d %9.1f %8.1f %9.2f %13.1f %12.1f\n",
                   corner_name(corner), m, F_ADC_DEFAULT / m, lag, droop, fold, boxcar);
        }
        else
        {
            printf("  %-8s %4d %9.1f %8.1f %9.2f %13s %12.1f\n",
                   corner_name(corner), m, F_ADC_DEFAULT / m, lag, droop,
                   "n/a", boxcar);
        }

        CHECK("A3", "the fs/(8M) rule holds the phase budget as M moves",
              fabs(lag - expect[i].want_lag) < DEG_TOL,
              "M=%d lag %.2f deg, ADR says %.1f", m, lag, expect[i].want_lag);
        CHECK("A3", "the fs/(8M) rule holds the phase budget as M moves",
              fabs(droop - expect[i].want_droop) < DB_TOL,
              "M=%d droop %.3f dB, ADR says %.2f", m, droop, expect[i].want_droop);
        CHECK("A3", "the fs/(8M) rule holds the phase budget as M moves",
              fabs(boxcar - expect[i].want_boxcar) < 0.6,
              "M=%d equal-lag boxcar N=%.2f, ADR says ~%.0f",
              m, boxcar, expect[i].want_boxcar);

        if (expect[i].has_fold)
        {
            CHECK("A3", "the fs/(8M) rule holds the phase budget as M moves",
                  fabs(fold - expect[i].want_fold) < DB_TOL,
                  "M=%d worst fold-in %.2f dB, ADR says %.1f",
                  m, fold, expect[i].want_fold);
        }
    }
}

/* ===========================================================================
 * A4 - across the reachable ADC dividers
 * ===========================================================================*/
static void check_divider_sweep(void)
{
    static const struct { unsigned n; double want_box, want_biq; } expect[] = {
        {  16, -17.5, -29.0 },
        {  32, -33.2, -46.6 },
        {  48, -24.9, -76.2 },
        {  64, -28.7, -57.4 },
        {  96, -14.3, -16.7 },
        { 128, -21.1, -37.7 },
    };

    double fres = plant_resonance_hz();

    printf("\n");
    printf("===========================================================================\n");
    printf(" ADR 0003, across the reachable ADC dividers\n");
    printf("===========================================================================\n");
    printf("\n");
    printf(" The physical rejection of a fixed %.0f Hz resonance varies with the sample\n", fres);
    printf(" rate, as it does for any digital filter on a variable-rate stream, and as it\n");
    printf(" already did. The point is the ORDERING: the biquad is ahead at every setting.\n");
    printf("\n");
    printf("  %-8s %10s %14s %14s %14s\n",
           "divider", "F_ADC", "image", "boxcar N=16", "biquad fs/32");
    printf("  ----------------------------------------------------------------------\n");

    for (size_t i = 0; i < sizeof(expect) / sizeof(expect[0]); i++)
    {
        double     fs    = F_PWM_DEFAULT / (double)expect[i].n;
        double     image = fold_to(fres, fs);
        resp_ctx_t box   = resp_ctx_boxcar(BOXCAR_TAPS);
        resp_ctx_t biq   = resp_ctx_biquad(BIQUAD_CORNER_FS_DIV_32);

        double db_box = fig_gain_db(&box, fres / fs);
        double db_biq = fig_gain_db(&biq, fres / fs);

        printf("  %-8u %9.0f %13.0f %13.1f %13.1f\n",
               expect[i].n, fs, image, db_box, db_biq);

        CHECK("A4", "rejection across the ADC divider range reproduces",
              fabs(db_box - expect[i].want_box) < DB_TOL,
              "divider %u boxcar %.2f dB, ADR says %.1f",
              expect[i].n, db_box, expect[i].want_box);
        CHECK("A4", "rejection across the ADC divider range reproduces",
              fabs(db_biq - expect[i].want_biq) < DB_TOL,
              "divider %u biquad %.2f dB, ADR says %.1f",
              expect[i].n, db_biq, expect[i].want_biq);
        CHECK("A5", "the biquad is ahead at every reachable setting",
              db_biq < db_box,
              "divider %u: biquad %.1f dB is not better than boxcar %.1f dB",
              expect[i].n, db_biq, db_box);
    }
}

/* ===========================================================================
 * A6 - the component tolerance sweep, and the blind spots
 * ===========================================================================*/
static void check_tolerance_and_blindspots(void)
{
    double fs    = F_ADC_DEFAULT;
    double fres  = plant_resonance_hz();
    /* L and C each +-20%, so the resonance moves as 1/sqrt(LC): down by 1/1.2
     * and up by 1/0.8. */
    double lo_hz = fres / (1.0 + PLANT_TOLERANCE);
    double hi_hz = fres / (1.0 - PLANT_TOLERANCE);

    resp_ctx_t box = resp_ctx_boxcar(BOXCAR_TAPS);
    resp_ctx_t biq = resp_ctx_biquad(BIQUAD_CORNER_FS_DIV_32);
    resp_ctx_t one = resp_ctx_onepole(ONEPOLE_MATCHED_HZ / fs);

    double med_box = fig_median_db(&box, lo_hz / fs, hi_hz / fs);
    double med_biq = fig_median_db(&biq, lo_hz / fs, hi_hz / fs);

    double wst_box_at = 0.0, wst_biq_at = 0.0;
    double wst_box = fig_worst_over_band_db(&box, lo_hz / fs, hi_hz / fs, &wst_box_at);
    double wst_biq = fig_worst_over_band_db(&biq, lo_hz / fs, hi_hz / fs, &wst_biq_at);

    printf("\n");
    printf("===========================================================================\n");
    printf(" What survives a real capacitor, and where nothing helps\n");
    printf("===========================================================================\n");
    printf("\n");
    printf(" Resonance swept UNIFORMLY IN FREQUENCY over %.0f-%.0f Hz (+-%.0f%% on each\n",
           lo_hz, hi_hz, PLANT_TOLERANCE * 100.0);
    printf(" of L and C, so the resonance moves as 1/sqrt(LC)):\n");
    printf("   %-14s %10s %10s %12s\n", "", "median", "worst", "worst at");
    printf("   ---------------------------------------------------\n");
    printf("   %-14s %9.2f %9.2f %10.0f Hz\n",
           "boxcar N=16", med_box, wst_box, wst_box_at * fs);
    printf("   %-14s %9.2f %9.2f %10.0f Hz\n",
           "biquad fs/32", med_biq, wst_biq, wst_biq_at * fs);
    printf("\n");
    printf(" The MEDIAN is the comparison: the biquad is %.1f dB ahead across the whole\n",
           med_box - med_biq);
    printf(" band, and the boxcar's headline -33 dB turns out to be a sinc null it is\n");
    printf(" sitting in rather than a property it holds.\n");
    printf("\n");
    printf(" The WORST is not a comparison at all - both candidates reach about 0 dB,\n");
    printf(" and they reach it at the same place, %.0f Hz, which is 2 x F_ADC. Content\n",
           wst_box_at * fs);
    printf(" there aliases to DC and NO digital filter on this stream can touch it. That\n");
    printf(" the tolerance band reaches the fold at all is why measuring the assembled\n");
    printf(" filter's real resonance is part 1 of the hardware procedure and not an\n");
    printf(" afterthought.\n");

    CHECK("A6", "median rejection across the component tolerance band",
          fabs(med_box - (-24.0)) < DB_TOL,
          "boxcar median %.2f dB, ADR says -24.0", med_box);

    /* The biquad's median is the one figure in ADR 0003 that is sensitive to how
     * the sweep is set up: its response is steep across this band, so rounding
     * the endpoints from 10583/15875 to 10.6k/15.9k alone moves it 0.3 dB. The
     * boxcar's is flat there and reproduces to the digit. The ADR carries the
     * value this definition produces; what is gated tightly is the DIFFERENCE,
     * because that is the claim the decision rests on and it is not sensitive to
     * any of this. */
    CHECK("A6", "median rejection across the component tolerance band",
          fabs(med_biq - (-38.8)) < 0.15,
          "biquad median %.2f dB, ADR says -38.8", med_biq);
    CHECK("A6", "median rejection across the component tolerance band",
          (med_box - med_biq) > 14.0,
          "biquad only %.2f dB ahead of the boxcar across the tolerance band",
          med_box - med_biq);

    /* The worst case over the band is gated as the uncomfortable fact it is:
     * both candidates lose completely somewhere inside the component tolerance,
     * at the same frequency, and neither has any advantage there. If this ever
     * started passing as "one of them is better", the blind-spot reasoning in
     * ADR 0003 would have quietly stopped being true. */
    CHECK("A6", "median rejection across the component tolerance band",
          wst_box > -1.0 && wst_biq > -1.0,
          "worst-over-band is %.2f dB boxcar / %.2f dB biquad; both should reach ~0 dB "
          "at the 2 x F_ADC fold inside the tolerance range", wst_box, wst_biq);
    CHECK("A6", "median rejection across the component tolerance band",
          fabs(wst_box_at - wst_biq_at) * fs < 20.0,
          "the two candidates' worst cases are at %.0f Hz and %.0f Hz; both should be "
          "at the fold", wst_box_at * fs, wst_biq_at * fs);

    double blind_box = fig_blindspot_width(&box, -20.0) * fs;
    double blind_biq = fig_blindspot_width(&biq, -20.0) * fs;
    double blind_one = fig_blindspot_width(&one, -20.0) * fs;

    printf("\n");
    printf(" Blind spots. %.0f Hz is exactly 2 x F_ADC, so a resonance there aliases to\n",
           2.0 * fs);
    printf(" DC and is indistinguishable from a real offset. Width of the band around any\n");
    printf(" multiple of F_ADC where rejection is worse than 20 dB:\n");
    printf("   boxcar N=16   %6.0f Hz\n", blind_box);
    printf("   biquad fs/32  %6.0f Hz   <- the one thing the biquad is worse at\n", blind_biq);
    printf("   one-pole      %6.0f Hz\n", blind_one);

    CHECK("A7", "the blind-spot widths are the ones documented",
          fabs(blind_box - 860.0) < 25.0,
          "boxcar blind spot %.0f Hz, ADR says 860", blind_box);
    CHECK("A7", "the blind-spot widths are the ones documented",
          fabs(blind_biq - 1460.0) < 25.0,
          "biquad blind spot %.0f Hz, ADR says 1460", blind_biq);
    CHECK("A7", "the blind-spot widths are the ones documented",
          fabs(blind_one - 2660.0) < 25.0,
          "one-pole blind spot %.0f Hz, ADR says 2660", blind_one);
}

/* ===========================================================================
 * A8 - the measurement chain, in the time domain, with the real module
 * ===========================================================================*/
static void check_chain(void)
{
    double fs   = F_ADC_DEFAULT;
    double fres = plant_resonance_hz();

    printf("\n");
    printf("===========================================================================\n");
    printf(" The measurement chain: sample at F_ADC, filter, decimate by M\n");
    printf("===========================================================================\n");
    printf("\n");
    printf(" Driven in the time domain with the REAL module, so this exercises the\n");
    printf(" wiring rather than the algebra. The frequency-domain figures above are the\n");
    printf(" prediction; these are what a tone actually does to the loop.\n");
    printf("\n");
    printf("  %10s %10s %10s %12s %12s %12s\n",
           "tone", "at F_ADC", "at F_LOOP", "biquad", "boxcar", "predicted");
    printf("  ----------------------------------------------------------------------------\n");

    static const double tones[] = { 100.0, 425.0, 1000.0, 2300.0, 3000.0,
                                    10583.0, 12700.0, 14000.0, 15875.0 };

    resp_ctx_t biq = resp_ctx_biquad(biquad_corner_for_regulation_divider((uint32_t)M_DEFAULT));
    resp_ctx_t box = resp_ctx_boxcar(BOXCAR_TAPS);

    FILE *csv = fopen("chain_foldin.csv", "w");
    if (csv != NULL)
    {
        fprintf(csv, "tone_hz,image_at_fadc_hz,image_at_floop_hz,biquad_db,boxcar_db\n");
    }

    for (size_t i = 0; i < sizeof(tones) / sizeof(tones[0]); i++)
    {
        double f       = tones[i];
        double r       = f / fs;
        double image   = fold_to(f, fs);
        double at_loop = fold_to(image, F_LOOP_DEFAULT);

        double folded_biq = 0.0;
        double db_biq  = chain_tone_db(&biq, r, M_DEFAULT, &folded_biq);
        double db_box  = chain_tone_db(&box, r, M_DEFAULT, NULL);
        double predict = fig_gain_db(&biq, r);

        printf("  %9.0f %10.0f %10.0f %11.1f %11.1f %11.1f\n",
               f, image, at_loop, db_biq, db_box, predict);

        if (csv != NULL)
        {
            fprintf(csv, "%.1f,%.1f,%.1f,%.4f,%.4f\n", f, image, at_loop, db_biq, db_box);
        }

        /* The chain must agree with the frequency response. If it does not, the
         * module and the analysis are describing different filters. */
        CHECK("A8", "the time-domain chain agrees with the frequency response",
              fabs(db_biq - predict) < 0.05,
              "%.0f Hz: chain %.3f dB, response %.3f dB", f, db_biq, predict);

        /* And the frequency the loop SEES is the fold of the fold. This is the
         * arithmetic regulator.c got wrong. */
        CHECK("A9", "a tone reaches the loop at the frequency the fold predicts",
              fabs(folded_biq * F_LOOP_DEFAULT - at_loop) < 1.0,
              "%.0f Hz: loop sees %.1f Hz, fold arithmetic says %.1f",
              f, folded_biq * F_LOOP_DEFAULT, at_loop);
    }

    if (csv != NULL)
    {
        fclose(csv);
        printf("\n   wrote chain_foldin.csv\n");
    }

    printf("\n");
    printf("   The %.0f Hz resonance reaches the loop at %.0f Hz, not the 1450 Hz the\n",
           fres, fold_to(fold_to(fres, fs), F_LOOP_DEFAULT));
    printf("   comment in regulator.c claimed - 1450 Hz is above the %.1f Hz loop Nyquist\n",
           F_LOOP_DEFAULT / 2.0);
    printf("   and cannot be an alias frequency at all. The conclusion was right and\n");
    printf("   understated: the disturbance lands NEARER the crossover than was thought.\n");

    /* The nominal resonance's fold, gated, because it is the number the whole
     * decision is about. */
    CHECK("A9", "a tone reaches the loop at the frequency the fold predicts",
          fabs(fold_to(fres, fs) - 2300.0) < 5.0,
          "%.0f Hz folds to %.1f Hz at F_ADC, expected 2300", fres, fold_to(fres, fs));
    CHECK("A9", "a tone reaches the loop at the frequency the fold predicts",
          fabs(fold_to(fold_to(fres, fs), F_LOOP_DEFAULT) - 425.0) < 5.0,
          "and to %.1f Hz at F_LOOP, expected 425",
          fold_to(fold_to(fres, fs), F_LOOP_DEFAULT));
}

/* ===========================================================================
 * A10 - the chain across every reachable divider combination
 * ===========================================================================*/
static void check_chain_sweep(void)
{
    static const unsigned adc_dividers[] = { 16u, 32u, 48u, 64u, 96u, 128u };
    static const unsigned reg_dividers[] = { 1u, 2u, 4u, 8u, 16u };

    printf("\n");
    printf("===========================================================================\n");
    printf(" Every reachable divider combination\n");
    printf("===========================================================================\n");
    printf("\n");
    printf(" The fs/(8M) rule has to hold the crossover phase near 36 deg for every one of\n");
    printf(" them, and the fold-in rejection must never fall below the boxcar's.\n");
    printf("\n");
    printf("  %8s %5s %10s %10s %9s %11s %11s\n",
           "N (ADC)", "M", "F_ADC", "F_LOOP", "lag", "biquad", "boxcar N=16");
    printf("  --------------------------------------------------------------------------\n");

    for (size_t a = 0; a < sizeof(adc_dividers) / sizeof(adc_dividers[0]); a++)
    {
        for (size_t g = 0; g < sizeof(reg_dividers) / sizeof(reg_dividers[0]); g++)
        {
            unsigned n = adc_dividers[a];
            unsigned m = reg_dividers[g];

            double          fs     = F_PWM_DEFAULT / (double)n;
            double          floop  = fs / (double)m;
            biquad_corner_t corner = biquad_corner_for_regulation_divider(m);
            resp_ctx_t      biq    = resp_ctx_biquad(corner);
            resp_ctx_t      box    = resp_ctx_boxcar(BOXCAR_TAPS);
            double          r_x    = CROSSOVER_RATIO / (double)m;

            double lag      = fig_lag_deg(&biq, r_x);
            double fold_biq = fig_worst_foldin_db(&biq, (int)m, CONTROL_BAND_RATIO, NULL);
            double fold_box = fig_worst_foldin_db(&box, (int)m, CONTROL_BAND_RATIO, NULL);

            if (m > 1u)
            {
                printf("  %8u %5u %9.0f %9.1f %8.1f %10.1f %10.1f\n",
                       n, m, fs, floop, lag, fold_biq, fold_box);
            }
            else
            {
                printf("  %8u %5u %9.0f %9.1f %8.1f %10s %10s\n",
                       n, m, fs, floop, lag, "n/a", "n/a");
            }

            /* The lag depends only on M, because the corner is a ratio - so this
             * is 30 checks that the whole point of a ratio-valued corner holds. */
            CHECK("A10", "the crossover lag stays near 36 deg for every N and M",
                  lag > 34.0 && lag < 37.0,
                  "N=%u M=%u: lag %.2f deg", n, m, lag);

            if (m > 1u)
            {
                CHECK("A11", "fold-in rejection never falls below the boxcar's",
                      fold_biq < fold_box,
                      "N=%u M=%u: biquad %.1f dB, boxcar %.1f dB",
                      n, m, fold_biq, fold_box);
            }
        }
    }
}

/* ===========================================================================
 * A12 - priming, at the chain level
 * ===========================================================================*/
static void check_chain_priming(void)
{
    printf("\n");
    printf("===========================================================================\n");
    printf(" Enabling the regulator: what the first loop iteration reads\n");
    printf("===========================================================================\n");
    printf("\n");
    printf(" The boxcar started from a ring the ADC interrupt had been filling since\n");
    printf(" PWM_Start(), so on enable it read the truth immediately. A section started\n");
    printf(" from zero does not, and the anti-windup clamp lets the integrator chase the\n");
    printf(" difference. Priming is what makes the two behave the same.\n");
    printf("\n");
    printf("  %-8s %12s %14s %14s %14s\n",
           "entry", "steady count", "boxcar reads", "primed reads", "from reset");
    printf("  ------------------------------------------------------------------------\n");

    const double constant = 32768.0;      /* a plausible mid-scale Vout reading */

    for (int i = 0; i < BIQUAD_CORNER_COUNT; i++)
    {
        biquad_corner_t corner  = (biquad_corner_t)i;
        double          boxcar  = chain_first_iteration_boxcar(BOXCAR_TAPS, constant);
        double          primed  = chain_first_iteration(corner, constant, M_DEFAULT, 1);
        double          fromnil = chain_first_iteration(corner, constant, M_DEFAULT, 0);

        printf("  %-8s %12.0f %14.1f %14.1f %14.1f\n",
               corner_name(corner), constant, boxcar, primed, fromnil);

        /* Primed, the first iteration's error is the boxcar's - which is zero.
         * The tolerance is one part in a million of full scale, i.e. below the
         * ADC's own resolution, so this is "the same measurement" in any sense
         * the hardware can distinguish. */
        CHECK("A12", "primed, the first loop iteration reads what the boxcar would",
              fabs(primed - boxcar) < constant * 1e-6,
              "%s: primed %.4f, boxcar %.4f", corner_name(corner), primed, boxcar);

        /* And from reset it does not, by a margin nobody could mistake for
         * noise. This is the transient priming exists to avoid; it is checked
         * rather than asserted so that removing the prime fails a test instead
         * of quietly costing a startup transient. */
        /* 100 raw counts is twenty-five times the ADC's own resolution, so a
         * deviation above it cannot be mistaken for measurement noise. */
        CHECK("A13", "from reset the first iteration is wrong, by a lot",
              fabs(fromnil - boxcar) > 100.0,
              "%s: from reset %.1f is suspiciously close to %.1f",
              corner_name(corner), fromnil, boxcar);
    }
}

void test_antialias_run(void)
{
    check_plant();
    check_matched_phase_table();
    check_pairing_rule();
    check_divider_sweep();
    check_tolerance_and_blindspots();
    check_chain();
    check_chain_sweep();
    check_chain_priming();
}
