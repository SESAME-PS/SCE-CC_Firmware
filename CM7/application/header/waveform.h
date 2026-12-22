/*
 * waveform.h
 *
 * Function generator for the regulation setpoint: turns a shape / amplitude /
 * offset / frequency / starting-phase parameter set into one reference sample
 * per control-loop iteration.
 *
 * The generated reference is
 *     ref = offset + amplitude * shape(theta)
 * where shape() is in [-1, +1], so `amplitude` is the PEAK amplitude for every
 * shape (peak-to-peak is twice it) and shapes are interchangeable at a fixed
 * amplitude.
 *
 * PHASE ACCUMULATOR:
 *   theta is a Q32 unsigned phase (a full 2*pi cycle spans the whole uint32_t
 *   range), advanced by a precomputed increment once per call. It wraps for
 *   free on overflow - no fmodf, no float drift over long runs, and the wrap is
 *   exact regardless of how long the generator has been running.
 *
 * WHERE THE WORK HAPPENS:
 *   waveform_next() is called from the control-loop ISR, so it does no division,
 *   no library math and no shared-memory access - only a table lookup and a few
 *   multiplies. All parameter conversion (Hz -> phase increment, degrees ->
 *   phase) is done in waveform_publish() from thread context.
 *
 * CONFIG HANDOFF (thread -> ISR):
 *   A parameter set is five words, so it cannot be handed to the ISR one field
 *   at a time: the ISR could preempt a partial update and evaluate a new
 *   amplitude against an old offset, which on a power-supply setpoint is a real
 *   one-sample step. Instead the configs are double-buffered and published with
 *   a single 32-bit store to `active` (see waveform_publish), which keeps the
 *   project's single-store atomicity rule (shared_data.h) intact for a
 *   multi-word payload.
 *
 * This module is pure math: it knows nothing about the ADC, the PWM or the
 * cross-core shared block (see regulator.h for that).
 *
 * Created: 26/7/2026
 *  Author: Sofian.jafar
 */

#ifndef WAVEFORM_H_
#define WAVEFORM_H_

#include <stdint.h>

/* Shape selector. Mirrors the WAVEFORM_MODE datastream register - keep the
 * numeric values stable, the operator sets them by number. */
typedef enum
{
    WAVEFORM_MODE_OFF           = 0,   // generator disabled; the caller's own setpoint is used
    WAVEFORM_MODE_SINE          = 1,   // sin(theta)
    WAVEFORM_MODE_SQUARE        = 2,   // 50% duty, +/-1, no ramp
    WAVEFORM_MODE_TRIANGLE      = 3,   // symmetric ramp up / ramp down
    WAVEFORM_MODE_SAWTOOTH_UP   = 4,   // -1 -> +1 ramp, then snaps back to -1
    WAVEFORM_MODE_SAWTOOTH_DOWN = 5,   // +1 -> -1 ramp, then snaps back to +1
    WAVEFORM_MODE_TRAPEZOID     = 6,   // ramp / flat top / ramp / flat bottom
    WAVEFORM_MODE_COUNT
} waveform_mode_t;

/* Fraction of the period spent on each of the trapezoid's two ramps, in [0, 0.5].
 * The remainder is split evenly between the flat top and the flat bottom, so the
 * default 0.25 gives 25% rise / 25% top / 25% fall / 25% bottom. At 0.5 the flats
 * vanish and the trapezoid degenerates into the triangle.
 *
 * Overridable at build time (the host test harness rebuilds at 0.5 to check that
 * degeneracy); the firmware build always takes the default. */
#ifndef WAVEFORM_TRAPEZOID_RAMP_FRACTION
    #define WAVEFORM_TRAPEZOID_RAMP_FRACTION  (float)0.25
#endif

/* Sine lookup table size, in entries per full cycle. Must be a power of two.
 * The table is indexed by the top log2(SIZE) bits of theta and interpolated
 * linearly with the remaining bits.
 *
 * Linear interpolation of sin() over a step h has a worst-case error of h^2/8.
 * At 512 entries h = 2*pi/512, giving ~1.9e-5 of full scale (~15.4 effective
 * bits): about a quarter of an ADC LSB at 1 V amplitude, roughly one LSB at 5 V
 * (the AD7606 resolves 20 V / 2^18 = 76 uV). Doubling the table quarters the
 * error if a larger amplitude ever needs it.
 *
 * Overridable at build time (the host test harness rebuilds at 256 and 1024 to
 * confirm the error really does scale as 1/N^2); the firmware build always takes
 * the defaults. Keep SIZE = 2^BITS. */
#ifndef WAVEFORM_SIN_TABLE_SIZE
    #define WAVEFORM_SIN_TABLE_SIZE     512u
    #define WAVEFORM_SIN_TABLE_BITS     9u     // log2(WAVEFORM_SIN_TABLE_SIZE)
#endif

/* One immutable parameter set. Built by the caller (thread context) and handed
 * to the generator with waveform_publish(); never written in place once live. */
typedef struct
{
    uint32_t mode;          // waveform_mode_t
    float    amplitude;     // peak amplitude, in the caller's units (Volts here)
    float    offset;        // DC level the shape is centred on, same units
    uint32_t phase_inc;     // Q32 phase advance per waveform_next() call
    uint32_t phase_start;   // Q32 phase loaded on start (the "starting phase")
} waveform_cfg_t;

typedef struct
{
    waveform_cfg_t    cfg[2];   // double buffer; the inactive one is the scratch
    volatile uint32_t active;   // index of the live cfg - the single publish point
    uint32_t          phase;    // ISR-owned Q32 accumulator
    uint32_t          running;  // ISR-owned; 0 => reload phase_start on the next call
} waveform_t;

/* Clears the generator (mode OFF, phase 0) and builds the shared sine table on
 * the first call. Thread context only - the table fill uses sinf(). */
void waveform_init(waveform_t *wf);

/* Installs a new parameter set. Thread context only (it writes the scratch
 * buffer). Publishing is a single 32-bit store, so a concurrent waveform_next()
 * sees either the whole old set or the whole new one. A change of mode restarts
 * the waveform, which is what re-latches the starting phase. */
void waveform_publish(waveform_t *wf, const waveform_cfg_t *cfg);

/* Restarts the waveform: the next waveform_next() call resumes from the
 * configured starting phase. Call when regulation is (re-)enabled. */
void waveform_restart(waveform_t *wf);

/* Produces the next reference sample and advances the phase. Returns the shape
 * (waveform_mode_t). Returns 0 and leaves *ref_out untouched while the mode is
 * OFF, so the caller keeps using its own setpoint. ISR-safe: no division, no library math, no shared memory. */
uint32_t waveform_next(waveform_t *wf, float *ref_out);

/* Current phase in degrees, [0, 360). For telemetry/debug only. */
float waveform_phase_degrees(const waveform_t *wf);

/* Parameter conversion helpers, for building a waveform_cfg_t. Thread context
 * (they divide and convert). Both saturate rather than wrap on absurd inputs. */
uint32_t waveform_phase_inc_from_hz(float freq_hz, float rate_hz);
uint32_t waveform_phase_from_degrees(float deg);

#endif /* WAVEFORM_H_ */
