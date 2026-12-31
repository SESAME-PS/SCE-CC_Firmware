/*
 * shared_data.h
 *
 * Lock-free block of 32-bit registers shared between the CM7 and CM4 cores,
 * in D1 AXI SRAM at SHARED_DATA_BASE. Use it
 * for passing individual values between the cores (commands, status words,
 * setpoints, measurements, ...).
 *
 * WHY NO SEMAPHORE:
 *   Every field is a naturally-aligned 32-bit register, and each access is a
 *   single load or single store. On ARMv7-M an aligned 32-bit access is
 *   single-copy atomic and completes in one bus transaction, which the AXI
 *   bus matrix serializes between the two cores - so a reader can never observe
 *   a half-written value. The M7 D-cache is disabled and the M4 has no cache,
 *   so neither core can hold a stale copy. That makes a hardware semaphore
 *   unnecessary here (multi-word data such as the ADC store rows is published
 *   with an index instead, see adc_store.h).
 *
 * RULES - the above only holds while these are respected:
 *   - Every field is exactly 32 bits and 4-byte aligned. NEVER add a 64-bit
 *     type (uint64_t/double): it is two transactions and will tear.
 *   - Every field is `volatile`.
 *   - Single writer per register: one core writes a given field, the other
 *     reads it. Do NOT read-modify-write (|=, ++, etc.) the same register from
 *     both cores - RMW is not atomic and updates can be lost.
 *   - Keep D-cache disabled. If it is ever enabled, the whole AXI_SHARED block
 *     (SHARED and the ADC store) must be non-cacheable in the CM7 MPU.
 *
 * PLACEMENT:
 *   The instance is defined once, in Common/Src/shared_data.c (compiled by both
 *   projects), in the ".shared_data" linker section: an extern + single
 *   definition, so every file in each project sees the same instance.
 *   Both linker scripts place ".shared_data" at SHARED_DATA_BASE, the start of
 *   the AXI_SHARED region, and ASSERT that address. Both cores use the same
 *   address. CM7 reaches it in D1 directly; CM4 through the D2-to-D1 bridge.
 *   The ADC store follows at ADC_STORE_AXI_BASE (adc_store.h).
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#ifndef SHARED_DATA_H_
#define SHARED_DATA_H_

#include <stdint.h>

#include "ad7606c_settings.h"

/* Sentinel the initializer core publishes in SHARED.init_status once it has
 * zeroed the whole block. The other core spins on shared_data_is_ready() until
 * it observes this value, so it never touches a half-written or stale block.
 * Value is arbitrary but distinctive (unlikely to be left in undefined SRAM). */
#define SHARED_DATA_READY_MAGIC  0x5EEDBEEFu

/* Fixed address and maximum size of the block (start of AXI_SHARED). The linker
 * scripts ASSERT the address; the size is checked below. */
#define SHARED_DATA_BASE         0x2405F000u   /* D16 (spec udp_streaming): was 0x24077000 */
#define SHARED_DATA_MAX_SIZE     0x00001000u /* 4 KB, up to ADC_STORE_AXI_BASE */

/* Hardware semaphore that CM4 releases after a stop command: it makes the stop
 * interrupt on CM7. 0 is the boot semaphore, 2 is HSEM_ID_ADC_BLOCK. */
#define HSEM_ID_STOP             1u

/* Number of ADC channels the calibration arrays below cover. Kept as a literal
 * rather than including application_config.h, which drags in main.h and (on CM4)
 * FreeRTOSConfig.h - far too much for a header both cores include everywhere.
 * The two are tied together by a _Static_assert in each core's ADC-facing file,
 * where ADC_CHANNELS is genuinely in scope. */
#define SHARED_ADC_CHANNELS      8u

/* Block of cross-core 32-bit registers. Group fields by their single writer.
 * Add new registers here - 32-bit, 4-byte-aligned types only. */
typedef struct
{
    /* ================================================================
     * Initialization handshake (single writer: the INITIALIZER core).
     * shared_data_init() zeroes the whole block and then writes
     * SHARED_DATA_READY_MAGIC here LAST. The peer core reads this via
     * shared_data_is_ready() and must not touch any field below until it
     * observes the magic. Keep this the first field so its offset is fixed.
     * ================================================================ */
    volatile uint32_t init_status;        // SHARED_DATA_READY_MAGIC once initialized

    /* ================================================================
     * CM4 -> CM7 : regulator commands, setpoints and gains
     * (written by CM4 from the operator/parameter interface, read by
     * CM7's control loop). Field names/types mirror the regulator and
     * controller APIs on CM7.
     * ================================================================ */
    volatile uint32_t regulator_enable;   // 0 = loop off, non-zero = closed-loop on.
                                          // For a stop, CM4 also releases HSEM_ID_STOP.
    volatile float    vout_setpoint;      // output voltage setpoint, Volts
    volatile float    kp;                 // PI proportional gain, duty per Volt
    volatile float    ki;                 // PI integral gain, duty per (Volt*second)
    volatile float    feedforward_gain;   // scales the feedforward duty term:
                                          // duty_ff = this * Vout_ref / Vin.
                                          // 1 = full ideal duty, 0 = pure PI.
                                          // CM7 clamps it to [0, 2].
    volatile float    duty_min;           // minimum duty-cycle limit, [0, 1]
    volatile float    duty_max;           // maximum duty-cycle limit, [0, 1]
    volatile uint32_t regulation_divider; // M: run the voltage loop every M ADC
                                          // samples (regulation rate = F_PWM/(N*M)).
                                          // 0 => CM7 uses REGULATION_DIVIDER_DEFAULT.
                                          // Seeded at boot from REGULATION_FREQ_DIVIDER.

    /* Boot-time timing configuration. Written ONCE by CM4 before it releases CM7
     * (from the datastream parameters); CM7 applies it to the HRTIM at startup
     * and never re-reads it. See HRTIM_ApplyBootConfig() and timebase.h.
     * The full chain is documented in timebase_config.h:
     *   count clock = 480 MHz / 2^p  ;  F_PWM = count clock / period counts
     *   F_ADC       = F_PWM / N      ;  F_REG = F_ADC / M                     */
    volatile uint32_t pwm_clock_divider_power; // p: count clock = kernel / 2^p,
                                               // 0..2. Sets how coarse a count-clock
                                               // tick is - NOT the frequency. Zero is
                                               // the undivided clock, so an
                                               // unconfigured block is already right.
    volatile uint32_t pwm_period_counts;       // HRTIM Timer A period, in count-clock
                                               // ticks. This is what sets F_PWM, and
                                               // it is also the number of duty steps.
    volatile uint32_t adc_freq_divider;        // N: the ADC converts once every N PWM
                                               // periods, so F_ADC = F_PWM / N. A
                                               // plain count, 1..128 - it lives on
                                               // Timer B's period register, not on a
                                               // clock divider, so it is not confined
                                               // to powers of two.

    /* Setpoint function generator. While waveform_mode is non-zero CM7 synthesises
     * the output-voltage reference from these instead of using vout_setpoint:
     *     ref = waveform_offset + waveform_amplitude * shape(theta)
     * The waveform is generated on CM7 because the reference must be updated at
     * the control-loop rate (~1-4 kHz) and this block is only refreshed at the
     * 100 Hz poll of the PS task on CM4. See CM7/application/header/waveform.h. */
    volatile uint32_t waveform_mode;      // waveform_mode_t: 0=off, 1=sine, 2=square,
                                          // 3=triangle, 4=saw up, 5=saw down, 6=trapezoid
    volatile float    waveform_amplitude; // peak amplitude (peak-to-peak is twice this), Volts
    volatile float    waveform_offset;    // DC level the shape is centred on, Volts
    volatile float    waveform_frequency; // waveform frequency, Hz
    volatile float    waveform_phase;     // starting phase, degrees; latched when the
                                          // generator starts, not applied while running
    volatile float    vout_setpoint_max;  // highest reference CM7 may use, Volts: the
                                          // setpoint and the waveform (V_PS_SETPOINT_MAX).
                                          // Its partner vout_setpoint_min is at the end.

    /* Feedback anti-alias filter corner, as the DIVISOR of the ADC sample rate:
     * the corner sits at F_ADC / this. CM7 snaps it to the nearest entry of the
     * biquad coefficient table, which runs fs/4 to fs/512 in roughly half-octave
     * steps (see CM7/application/header/biquad.h).
     *
     *   0 => AUTO: CM7 applies the F_ADC/(8M) rule, which holds the crossover
     *        phase lag near 36 degrees whatever the regulation divider is. This
     *        is the behaviour to leave in place unless there is a measured
     *        reason not to - ADR 0003 sized the loop's phase budget around it.
     *
     * A wider corner (smaller divisor) costs less phase and rejects less; a
     * narrower one costs more phase and rejects more, and enough of it will
     * destabilise the loop. CM7 reports what it actually applied in
     * feedback_filter_frequency below.
     *
     * Only applied when the regulator starts a run and at the 100 Hz
     * housekeeping poll, never underneath the ADC interrupt - see
     * ADC_SetFilterCorner(). A change while running is bump-free: CM7 re-primes
     * each section from its current output. */
    volatile uint32_t feedback_filter_divisor;

    /* Firmware ADC offset/gain calibration, mirrored from CM4's ADC_OFFSET /
     * ADC_GAIN parameters (no registers; produced by system command 11 on top of
     * the AD7606C's own trims, or edited by hand). CM7's read_ADC() applies them
     * as:
     *     volts = (raw_volts - adc_offset[ch]) * adc_gain[ch]
     * With the chip trimmed, what is left is at most half a trim step - 2 LSB of
     * offset and ~0.05% of gain - and this is what corrects it.
     *
     * MUST be seeded before shared_data_publish_ready(), not only from the 100 Hz
     * poll of the PS task: the block is zeroed at boot, and a gain of 0 would make CM7
     * read every channel as 0 V - Vout included - which winds the integrator
     * straight to the duty limit. CM7 additionally treats a non-positive gain as
     * uncalibrated and falls back to unity. */
    volatile float    adc_offset[SHARED_ADC_CHANNELS];  // Volts, subtracted first
    volatile float    adc_gain[SHARED_ADC_CHANNELS];    // dimensionless multiplier

    /* AD7606C chip configuration, from CM4's AD7606_* parameters. Seeded before
     * shared_data_publish_ready(); CM7 programs the chip from it at boot. CM7
     * validates every field and falls back to AD7606C_SETTINGS_DEFAULT if any is
     * out of range - this block is never trusted as-is. A zeroed block is NOT a
     * valid configuration (range code 0 is +/-2.5 V), which is one more reason
     * it must be seeded before the ready flag. */
    volatile ad7606c_settings_t adc_settings;

    /* Runtime reconfiguration request. CM4 writes adc_settings, then a barrier,
     * then increments this; CM7 sees it differ from adc_config_handled, programs
     * the chip from adc_settings and copies the value into adc_config_handled.
     * While the two differ a request is in flight: CM4 must not touch
     * adc_settings, and reports the ADC as BUSY. */
    volatile uint32_t adc_config_request;

    /* ================================================================
     * CM7 -> CM4 : regulator measurements and status (telemetry)
     * (written by CM7's control loop, read by CM4 for monitoring)
     * ================================================================ */
    volatile uint32_t regulator_status;   // regulator status word
    volatile float    vin_measured;       // measured DC link voltage, Volts
    volatile float    vout_measured;      // measured output voltage, Volts
    volatile float    duty_applied;       // last commanded duty cycle, [0, 1]

    /* PI control-loop internals, published each iteration for monitoring/tuning */
    volatile float    error;              // output-voltage error, vout_setpoint - vout_measured, Volts
    volatile float    feedforward;        // feedforward duty term as applied,
                                          // feedforward_gain * Vout_ref / Vin
    volatile float    proportional;       // proportional duty term, kp * error
    volatile float    integrator;         // integrator duty term
    volatile float    regulator_ts;       // actual control-loop sample period, seconds
    volatile float    vout_setpoint_active; // reference the loop is actually tracking:
                                          // the waveform output, or vout_setpoint when
                                          // the generator is off. Volts.

    /* PWM periods in which the duty modulator did not get to run, so the hardware
     * repeated the previous applied duty. Counted since the regulator was last
     * enabled, not since boot. A missed period costs a fraction of a duty quantum
     * and does not accumulate, so this staying at zero is the only evidence that
     * the modulator is keeping up - and a non-zero value that grows is the only
     * warning that something has started starving it. See pwm.h. */
    volatile uint32_t modulator_underruns;

    /* Actual achieved frequencies, computed by CM7 from the boot config above and
     * published once at startup (HRTIM_ApplyBootConfig). CM4 mirrors these into
     * the PWM_FREQUENCY / ADC_FREQUENCY / REGULATION_FREQUENCY datastream
     * registers for the operator. */
    volatile float    pwm_frequency;        // buck PWM switching frequency, Hz
    volatile float    adc_frequency;        // AD7606 sample rate, Hz
    volatile float    regulation_frequency; // control-loop rate, Hz

    /* Feedback anti-alias filter corner CM7 actually applied, Hz. The request in
     * feedback_filter_divisor is snapped to a table entry, so this is the only
     * way to see what came of it - and it moves with F_ADC, because the corner
     * is stored as a ratio of the sample rate rather than as a frequency. */
    volatile float    feedback_filter_frequency;

    /* AD7606C configuration result, published by CM7 each time it programs the
     * chip (at boot, before CONVST starts). Raw values; decode with
     * ad7606c_settings.h and the datasheet.
     *   adc_config_status : ad7606c_status_t. Zero = never attempted.
     *   adc_config_detail : register address a VERIFY_FAILED / INVALID_SETTINGS
     *                       refers to, else 0.
     *   adc_id            : ID register - device ID [7:4] (3 = AD7606C-18),
     *                       silicon revision [3:0].
     *   the rest          : the chip's STATUS and error registers as read right
     *                       after configuring. They are not refreshed while
     *                       converting - reading registers stops the conversion
     *                       output - so they describe the configuration pass. */
    volatile uint32_t adc_config_status;
    volatile uint32_t adc_config_detail;
    volatile uint32_t adc_id;
    volatile uint32_t adc_status_reg;
    volatile uint32_t adc_digital_diag_err;
    volatile uint32_t adc_open_detected;
    volatile uint32_t adc_ov_err;
    volatile uint32_t adc_uv_err;

    /* Range code each channel is actually converting at: the configured range
     * after a successful pass (parameters, or defaults after INVALID_SETTINGS),
     * AD7606C_RANGE_RESET after any other outcome. CM4 scales its readings by
     * this rather than by its own parameters, so it stays right when the chip is
     * not running what the parameters say. Meaningful only once
     * adc_config_status is non-zero; before that, assume AD7606C_RANGE_RESET. */
    volatile uint32_t adc_range_applied[SHARED_ADC_CHANNELS];

    /* Incremented by CM7 as the LAST step of every configuration pass, after a
     * barrier, so a reader that sees a new count is guaranteed to see that pass's
     * status and adc_range_applied. CM4 caches its per-channel scale table and
     * rebuilds it only when this changes (ADC_RefreshScaling()). Zero = no pass
     * has finished yet. */
    volatile uint32_t adc_config_count;

    /* The adc_config_request value CM7 has finished acting on (see above).
     * Written after adc_config_count for that pass. */
    volatile uint32_t adc_config_handled;

    /* RTC time (UTC, UNIX seconds) for the fatal path of both cores (spec
     * rtc_timestamps, TS5). Single writer: CM4, at 100 Hz (rtc_time.c). 0 = the
     * RTC time is not valid. The fatal path cannot call rtc_time_get() (mutex),
     * and CM7 does not use the RTC: it copies this word. */
    volatile uint32_t rtc_unix_s;

    /* ADC readings lost while the voltage loop ran (spec interlock_review, IR4).
     * CM7 sets 1 when it turned its outputs off by itself, or when it refused a
     * start with no readings. CM7 clears it only while regulator_enable is 0. */
    volatile uint32_t adc_readings_lost;

    /* CM7 -> CM4, once at boot: the PWM and ADC timing values that CM7 refused
     * and replaced by their defaults (TIMEBASE_REJECT_* in timebase.h). 0 = all
     * accepted. */
    volatile uint32_t timebase_rejected;

    /* Heartbeat of each core (spec interlock_review, IR8). A core adds 1 at
     * 100 Hz: CM4 when the PS task and the Supervisor both finished their polls,
     * CM7 in its main loop. The other core only looks if the value changes. A
     * value that stays means "stopped". */
    volatile uint32_t cm4_heartbeat;    // writer: CM4
    volatile uint32_t cm7_heartbeat;    // writer: CM7

    /* CM7 sets 1 when it turned its outputs off, or refused a start, because
     * cm4_heartbeat stopped. CM7 clears it only while regulator_enable is 0. */
    volatile uint32_t cm4_lost;

    /* CM4 -> CM7: lowest reference CM7 may use, Volts (V_PS_SETPOINT_MIN). Until
     * CM4 writes the range, both ends are 0, so the reference is 0 V. */
    volatile float    vout_setpoint_min;

    /* The check of the V_PS and DC link signals (spec ps_task, PT3, PT5).
     * CM4 -> CM7: largest permitted difference between V_PS and duty * V_DC_LINK,
     * Volts. 0 = check off (also when its interlock is disabled).
     * CM7 -> CM4: 1 when CM7 turned its outputs off because of it. CM7 clears it
     * only while regulator_enable is 0. */
    volatile float    signal_tolerance; // writer: CM4
    volatile uint32_t signal_mismatch;  // writer: CM7

    /* ---- add more 32-bit registers here ---- */
} shared_data_t;

/* A heartbeat with no change for this time means that the core stopped: 10
 * periods of 10 ms. */
#define SHARED_HEARTBEAT_TIMEOUT_MS     100u

/* Compile-time guard: catches a stray non-32-bit / misaligned field that would
 * break the single-copy-atomicity assumption above. */
_Static_assert(AD7606C_CHANNELS == SHARED_ADC_CHANNELS,
               "the AD7606C settings and the shared ADC arrays must agree on channels");
_Static_assert((sizeof(shared_data_t) % 4u) == 0u,
               "shared_data_t must contain only 4-byte-aligned 32-bit fields");
_Static_assert(sizeof(shared_data_t) <= SHARED_DATA_MAX_SIZE,
               "shared_data_t is larger than its AXI_SHARED slot");

/* The shared register block. Access fields directly, e.g.
 *   SHARED.vout_setpoint = 2.5f;      // writer core
 *   float v = SHARED.vout_measured;   // reader core
 */
extern volatile shared_data_t SHARED;

/* Zeroes the whole block. Call FIRST, from exactly ONE core - the INITIALIZER -
 * at startup (the .shared_data section is NOLOAD, so power-on content is
 * undefined). After this the block reads as all-zero and NOT ready. The
 * initializer then writes any boot-time initial values (e.g. the PWM/ADC
 * frequency config) and finally calls shared_data_publish_ready().
 *
 * In this project CM4 boots first and is the initializer; CM7 is the waiter. */
void shared_data_init(void);

/* Publishes the ready flag (init_status = SHARED_DATA_READY_MAGIC) as the LAST
 * initialization step - after shared_data_init() and after writing all boot-time
 * values. An internal memory barrier guarantees the peer observes every one of
 * those writes before it sees "ready". Call once, from the initializer, just
 * before it releases the peer core. */
void shared_data_publish_ready(void);

/* Non-blocking readiness check for the NON-initializing core. Returns non-zero
 * once the initializer has published SHARED_DATA_READY_MAGIC - i.e. the block
 * has been zeroed and is safe to read/write. Spin on this before the first
 * SHARED access, e.g.:
 *   while (!shared_data_is_ready()) { ...bounded-timeout / WFE... }
 */
uint32_t shared_data_is_ready(void);

#endif /* SHARED_DATA_H_ */
