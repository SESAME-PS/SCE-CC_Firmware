/*
 * signal_check.h
 *
 * Does the measured output voltage agree with the duty? (spec ps_task, PT3, PT5)
 *
 * If the V_PS signal is lost, the loop makes the output wrong, and each limit
 * check on V_PS uses the same wrong value. A lost DC link signal makes the
 * feedforward wrong. In both cases the measured V_PS does not agree with
 * duty * V_DC_LINK, which is the output of a buck converter.
 *
 * A direct comparison gives false trips, because V_PS comes through the
 * feedback filter. So duty * V_DC_LINK goes through the same filter. The check
 * then compares the means of 1 ms, and needs two means in sequence that are
 * outside the tolerance in the same direction.
 *
 * Two contexts: signal_check_sample() runs in the ADC interrupt, and
 * signal_check_tick() in the 1 kHz tick, which the ADC interrupt can interrupt.
 * The interrupt only writes two totals and never sets them back, so no lock is
 * necessary.
 *
 * No HAL: Documents_Tools/specs/Done/ps_task/sim/replay_check.c tests this file on a
 * computer with recorded faults.
 */

#ifndef SIGNAL_CHECK_H_
#define SIGNAL_CHECK_H_

#include <stdbool.h>
#include <stdint.h>

#include "biquad.h"

/* The totals are integers, so the difference of two totals is exact, also after
 * a wrap. 1 count = 10 uV: the largest sum of 1 ms (20 V, 192 samples) is
 * 384 000 000, below 2^31. */
#define SIGNAL_CHECK_COUNTS_PER_V   100000.0f

typedef struct
{
    /* ADC interrupt only */
    biquad_t          model;        /* the feedback filter, for duty * V_DC_LINK */
    biquad_corner_t   corner;
    bool              running;
    bool              held;         /* one sample waits in held_model_in and held_vout */
    float             held_model_in;
    float             held_vout;

    /* Written by the ADC interrupt, read by the tick */
    volatile uint32_t total;        /* sum of (model - V_PS), in counts; it wraps */
    volatile uint32_t samples;      /* number of samples in the total; it wraps */

    /* Tick only */
    uint32_t          last_total;
    uint32_t          last_samples;
    int32_t           last_side;    /* the last mean: +1 or -1 = outside the tolerance, 0 = inside */
} signal_check_t;

/* Keeps one sample for the next signal_check_sample(). The interrupts that also run
 * the loop are the longest ones, so the work for their sample moves to the next
 * interrupt. Only while the loop is on, and never two times in sequence. */
static inline void signal_check_hold(signal_check_t *check, float model_in, float vout)
{
    check->held_model_in = model_in;
    check->held_vout     = vout;
    check->held          = true;
}

/* The work for one sample. */
static inline void signal_check_add(signal_check_t *check, biquad_corner_t corner, float model_in, float vout)
{
    // A start, or a new filter corner: continue from the measured output, as
    // the feedback filter does.
    if (!check->running || (corner != check->corner))
    {
        biquad_init(&check->model, corner);
        biquad_prime(&check->model, vout);
        check->corner  = corner;
        check->running = true;
    }

    // Not a number gives 0 here. The interlock "Measurement invalid" finds it.
    const float difference = biquad_step(&check->model, model_in) - vout;
    check->total   += (uint32_t)(int32_t)(difference * SIGNAL_CHECK_COUNTS_PER_V);
    check->samples += 1u;
}

/* One ADC sample, and before it the sample that waits. loop_on: the duty is valid. corner: the feedback filter in
 * force. model_in: duty * V_DC_LINK, V. vout: the filtered V_PS, V. */
static inline void signal_check_sample(signal_check_t *check, bool loop_on, biquad_corner_t corner,
                                       float model_in, float vout)
{
    if (!loop_on)
    {
        check->running = false;
        check->held    = false;
        return;
    }
    if (check->held)
    {
        check->held = false;
        signal_check_add(check, corner, check->held_model_in, check->held_vout);
    }
    signal_check_add(check, corner, model_in, vout);
}

/* Each 1 ms. tolerance in V, 0 or below = check off. True: the signal does not
 * agree, stop the outputs. */
static inline bool signal_check_tick(signal_check_t *check, bool loop_on, float tolerance)
{
    uint32_t total, samples;

    // The interrupt can come between the two reads: then read again.
    do
    {
        samples = check->samples;
        total   = check->total;
    } while (samples != check->samples);

    const int32_t  sum = (int32_t)(total - check->last_total);
    const uint32_t n   = samples - check->last_samples;

    if (!loop_on || !(tolerance > 0.0f))
    {
        check->last_total   = total;
        check->last_samples = samples;
        check->last_side    = 0;
        return false;
    }
    if (n == 0u)
    {
        return false;       // a low ADC rate: wait for the next sample
    }
    check->last_total   = total;
    check->last_samples = samples;

    const float   limit = tolerance * SIGNAL_CHECK_COUNTS_PER_V * (float)n;
    const int32_t side  = ((float)sum > limit) ? 1 : (((float)sum < -limit) ? -1 : 0);
    const bool    trip  = (side != 0) && (side == check->last_side);

    check->last_side = side;
    return trip;
}

#endif /* SIGNAL_CHECK_H_ */
