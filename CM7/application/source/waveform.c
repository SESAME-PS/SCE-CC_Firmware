/*
 * waveform.c
 *
 * Created: 26/7/2026
 *  Author: Sofian.jafar
 */

#include "waveform.h"

#include <math.h>

/* Compiler + memory barrier, used to order the parameter-set writes before the
 * single store that publishes them. Written inline (rather than via CMSIS
 * __DMB()) to match Common/Src/shared_data.c and keep the include set light.
 * The "memory" clobber is the part that actually matters here: the scratch
 * buffer is written non-volatile and `active` is volatile, and the C standard
 * does not order those two against each other.
 *
 * The non-ARM branch keeps that compiler barrier but drops the `dmb` mnemonic,
 * so this module - which is pure math and otherwise target-independent - can be
 * compiled and run natively by the host test harness in
 * Documents_Tools/waveform_test. Publisher and consumer are on the same core, so
 * the compiler barrier alone is sufficient there. */
#if defined(__ARM_ARCH)
    #define WAVEFORM_DMB()  __asm volatile ("dmb 0xF" ::: "memory")
#else
    #define WAVEFORM_DMB()  __asm volatile ("" ::: "memory")
#endif

/* Q32 phase <-> real scaling. 2^32 and its reciprocal are both exact in binary
 * floating point, so these conversions add no scaling error of their own.
 *
 * The two Q32-producing conversions below are done in DOUBLE on purpose. A Q32
 * increment carries 32 significant bits, but binary32 only has a 24-bit
 * mantissa: computing (f/rate)*2^32 in float would quantise the increment to
 * 24 bits and silently throw away the bottom 8 bits of the accumulator's
 * resolution - the frequency granularity would degrade with frequency (~10 LSB
 * of increment error at 400 Hz), which is precisely the drift the Q32
 * accumulator exists to avoid. These run once per housekeeping pass in thread
 * context, so double costs nothing where it matters; the ISR still only ever
 * does a 32-bit integer add. */
#define WAVEFORM_PHASE_SPAN     4294967296.0
#define WAVEFORM_PHASE_MAX      4294967295.0     // largest representable increment
#define WAVEFORM_PHASE_TO_UNIT  ((float)(1.0 / 4294967296.0))

/* Sine table indexing: the top WAVEFORM_SIN_TABLE_BITS of theta select the
 * entry, the rest is the interpolation fraction. */
#define WAVEFORM_SIN_FRAC_BITS  (32u - WAVEFORM_SIN_TABLE_BITS)
#define WAVEFORM_SIN_FRAC_MASK  ((1u << WAVEFORM_SIN_FRAC_BITS) - 1u)
#define WAVEFORM_SIN_FRAC_SCALE ((float)1.0 / (float)(1u << WAVEFORM_SIN_FRAC_BITS))

/* One cycle of sin(), plus a guard entry equal to the first so the interpolation
 * of the last segment needs no index wrap. Shared by every waveform_t: it is
 * constant data, just built at runtime because sinf() cannot be folded into a
 * const initializer. Filled once, from thread context, by waveform_init(). */
static float    m_sin_table[WAVEFORM_SIN_TABLE_SIZE + 1u];
static uint32_t m_sin_table_ready = 0u;

static void waveform_build_sin_table(void)
{
    if (m_sin_table_ready)
    {
        return;
    }

    const float step = (float)(2.0 * 3.14159265358979) / (float)WAVEFORM_SIN_TABLE_SIZE;

    for (uint32_t i = 0u; i < WAVEFORM_SIN_TABLE_SIZE; i++)
    {
        m_sin_table[i] = sinf(step * (float)i);
    }
    m_sin_table[WAVEFORM_SIN_TABLE_SIZE] = m_sin_table[0];

    m_sin_table_ready = 1u;
}

/* sin(theta) from the table with linear interpolation between entries. */
static float waveform_sin(uint32_t theta)
{
    uint32_t index = theta >> WAVEFORM_SIN_FRAC_BITS;
    float    frac  = (float)(theta & WAVEFORM_SIN_FRAC_MASK) * WAVEFORM_SIN_FRAC_SCALE;

    float a = m_sin_table[index];
    float b = m_sin_table[index + 1u];

    return a + (b - a) * frac;
}

/* Trapezoid, parameterised by the ramp fraction r (share of the period spent on
 * each edge). Laid out so that the rising edge is centred on phase 0, exactly
 * like the triangle and the sine - which makes r = 0.5 reproduce the triangle
 * and keeps the starting phase meaning the same thing across all shapes:
 *
 *      x:   0        r/2      1/2-r/2   1/2+r/2    1-r/2      1
 *      v:   0   /->  +1  ---   +1   \    -1   ---   -1   /->  0
 */
static float waveform_trapezoid(float x)
{
    const float r = WAVEFORM_TRAPEZOID_RAMP_FRACTION;

    if (r <= 0.0f)
    {
        return (x < 0.5f) ? 1.0f : -1.0f;   // degenerate: no ramp at all, a square
    }

    const float half_ramp = 0.5f * r;
    const float slope     = 2.0f / r;       // amplitude change per unit of x

    if (x < half_ramp)                      // leading half of the rising edge
    {
        return x * slope;
    }
    if (x < (0.5f - half_ramp))             // flat top
    {
        return 1.0f;
    }
    if (x < (0.5f + half_ramp))             // falling edge
    {
        return 1.0f - (x - (0.5f - half_ramp)) * slope;
    }
    if (x < (1.0f - half_ramp))             // flat bottom
    {
        return -1.0f;
    }

    return -1.0f + (x - (1.0f - half_ramp)) * slope;   // trailing half of the rising edge
}

/* Evaluates the selected shape at phase theta. Returns a value in [-1, +1]; the
 * caller scales it by the amplitude and adds the offset.
 *
 * Phase convention: sine, triangle and trapezoid all start at 0 and rise, so
 * they share a common meaning for the starting phase. The two sawtooths are the
 * exception - a ramp generator is expected to start at its extreme, so
 * SAWTOOTH_UP starts at -1 and SAWTOOTH_DOWN at +1. */
static float waveform_shape(uint32_t mode, uint32_t theta)
{
    if (mode == WAVEFORM_MODE_SINE)
    {
        return waveform_sin(theta);
    }
    if (mode == WAVEFORM_MODE_SQUARE)
    {
        return (theta < 0x80000000u) ? 1.0f : -1.0f;
    }

    float x = (float)theta * WAVEFORM_PHASE_TO_UNIT;   // phase as a fraction of a cycle, [0, 1)

    switch (mode)
    {
        case WAVEFORM_MODE_TRIANGLE:
        {
            float t = 4.0f * x;
            if (t < 1.0f) { return t; }          // 0 -> +1
            if (t < 3.0f) { return 2.0f - t; }   // +1 -> -1
            return t - 4.0f;                     // -1 -> 0
        }

        case WAVEFORM_MODE_SAWTOOTH_UP:
            return (2.0f * x) - 1.0f;

        case WAVEFORM_MODE_SAWTOOTH_DOWN:
            return 1.0f - (2.0f * x);

        case WAVEFORM_MODE_TRAPEZOID:
            return waveform_trapezoid(x);

        default:
            return 0.0f;
    }
}

void waveform_init(waveform_t *wf)
{
    waveform_build_sin_table();

    *wf = (waveform_t){0};   // mode OFF in both buffers, phase 0, not running
}

void waveform_publish(waveform_t *wf, const waveform_cfg_t *cfg)
{
    uint32_t live    = wf->active;
    uint32_t scratch = live ^ 1u;

    uint32_t mode_changed = (cfg->mode != wf->cfg[live].mode);

    wf->cfg[scratch] = *cfg;

    // Order the parameter writes above before the store that makes them live, so
    // a waveform_next() that preempts us sees either the whole old set or the
    // whole new one - never a mix.
    WAVEFORM_DMB();
    wf->active = scratch;

    // A shape change restarts the waveform, which is what re-latches the
    // starting phase. Done AFTER publishing: the other order would let the ISR
    // restart on the outgoing parameter set and then clear the request.
    if (mode_changed)
    {
        waveform_restart(wf);
    }
}

void waveform_restart(waveform_t *wf)
{
    wf->running = 0u;
}

uint32_t waveform_next(waveform_t *wf, float *ref_out)
{
    // Single read of the publish point; everything below comes from that one set.
    const waveform_cfg_t *cfg = &wf->cfg[wf->active];

    if (cfg->mode == WAVEFORM_MODE_OFF)
    {
        wf->running = 0u;   // so the next start re-latches the starting phase
        return 0u;
    }

    if (!wf->running)
    {
        wf->phase   = cfg->phase_start;   // first sample lands exactly on the starting phase
        wf->running = 1u;
    }
    else
    {
        wf->phase += cfg->phase_inc;      // wraps for free at the end of the cycle
    }

    *ref_out = cfg->offset + cfg->amplitude * waveform_shape(cfg->mode, wf->phase);

    return cfg->mode;
}

float waveform_phase_degrees(const waveform_t *wf)
{
    return (float)wf->phase * (360.0f * WAVEFORM_PHASE_TO_UNIT);
}

uint32_t waveform_phase_inc_from_hz(float freq_hz, float rate_hz)
{
    // Rejects NaN as well (every comparison against NaN is false).
    if (!(freq_hz > 0.0f) || !(rate_hz > 0.0f))
    {
        return 0u;
    }

    double steps = ((double)freq_hz / (double)rate_hz) * WAVEFORM_PHASE_SPAN;

    if (!(steps < WAVEFORM_PHASE_MAX))
    {
        return 0xFFFFFFFFu;   // one cycle per call or faster; the caller should have clamped
    }

    /* Round to nearest rather than truncate. Truncation biased every frequency
     * low by up to a full increment LSB and never high; rounding halves the
     * worst-case error and centres it on zero. It also lets frequencies whose
     * ideal increment falls in [0.5, 1) run at 1 LSB instead of stalling at 0,
     * extending the usable low-frequency range by an octave.
     *
     * steps is strictly positive and below WAVEFORM_PHASE_MAX here, so
     * steps + 0.5 cannot exceed the range of a uint32_t. */
    return (uint32_t)(steps + 0.5);
}

uint32_t waveform_phase_from_degrees(float deg)
{
    if (!(deg > -1.0e9f) || !(deg < 1.0e9f))
    {
        return 0u;   // NaN or absurd - treat as no phase shift
    }

    float wrapped = fmodf(deg, 360.0f);
    if (wrapped < 0.0f)
    {
        wrapped += 360.0f;
    }

    double phase = ((double)wrapped / 360.0) * WAVEFORM_PHASE_SPAN;

    if (!(phase < WAVEFORM_PHASE_MAX))
    {
        return 0xFFFFFFFFu;
    }

    return (uint32_t)phase;
}
