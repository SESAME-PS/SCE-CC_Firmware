/*
 * adc_cal.c
 *
 * AD7606C calibration. See adc_cal.h. Two modes, one task:
 *   chip (command 10)     - the AD7606C's own OFFSET_TRIM / GAIN_TRIM;
 *   firmware (command 11) - the fine ADC_OFFSET / ADC_GAIN parameters on top,
 *                           for what the trims' step size leaves behind.
 *
 * THE TRIMS
 *   OFFSET_TRIM adds 4 LSB per step - LSB of the 18-bit code at the channel's
 *   currently selected range - to every conversion (datasheet, CHx_OFFSET:
 *   "a resolution of 4 LSB"). +1 raises the reading by 4 LSB. A residual of r
 *   counts on GND is therefore removed directly with trim -= round(r / 4),
 *   leaving at most half a step, 2 LSB.
 *
 *   GAIN_TRIM compensates N x 1024 ohm of series resistance in front of the
 *   chip's 1 Mohm input (AD7606C_INPUT_OHMS / AD7606C_GAIN_TRIM_OHMS). The
 *   board fits 8.1 kohm per channel, so a channel needs N ~ 8 for that alone.
 *   Gain also carries the chip's, the reference's and the front end's own
 *   errors, which the resistor model does not describe, so the model only gives
 *   the first step and a short closed loop (N-1, N, N+1) picks the best.
 *
 * THE SOURCE
 *   ANA_GPIO_ADC_CAL routes all eight ADCx+ legs to the calibration source and
 *   ANA_GPIO_ADC_CAL_2V5_GND picks GND (set) or the reference (clear), whose
 *   value is the ADC_CAL_REFERENCE parameter. The run asks the ANA board task
 *   for them (ana_board_set_calibration()); with the source on, the task also
 *   puts every ADCx- leg on AGND (spec adc_input_range, IR4), so a channel
 *   with a differential code is calibrated in its own range. Before that
 *   spec, the ADCx- leg of a differential channel stayed on its input and
 *   its trims went to their limits (F8). The run waits until the expander has
 *   applied the request. If it does not (I2C fault), the run stops with
 *   FAILED_I2C. At the end the source is off: the inputs and the switches
 *   follow the range codes again, and the idle line is at 0 V.
 *
 * THE FIRMWARE CORRECTION
 *   CM4 and CM7 both read  volts = (raw_volts - ADC_OFFSET) * ADC_GAIN,  from
 *   the parameters. With the chip trimmed, the residual is at most half an
 *   offset step (2 LSB) and half a gain step (~0.05%). The firmware mode
 *   measures it two-point - GND and the reference - without touching the chip:
 *     ADC_OFFSET = raw_volts(GND)
 *     ADC_GAIN   = ADC_CAL_REFERENCE / (raw_volts(ref) - raw_volts(GND))
 *   A chip calibration invalidates that residual, so the chip mode resets the
 *   firmware correction to 0/1; run the firmware mode after it.
 *
 * MEASURING
 *   Raw decoded counts from the shared sample ring (ADC_mean_counts), before
 *   the firmware ADC_OFFSET/ADC_GAIN - the chip trims act on raw counts, and the
 *   firmware correction is worked out from them, so its current value never
 *   enters a measurement.
 *   After a configure pass, wait for the ring to hold only fresh samples. After
 *   switching the source, also wait for the inputs to stop moving
 *   (wait_settled): the inputs were on their own signals (or on the 2.5 V
 *   source in the step before), and a remnant still decaying when GND is
 *   measured would read as an offset.
 */

#include "adc_cal.h"

#include <math.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "task.h"

#include "application_config.h"
#include "dsRegisters.h"
#include "dsParameters.h"
#include "shared_data.h"
#include "ad7606c_settings.h"
#include "ad7606c_params.h"
#include "ana_board.h"
#include "ADC.h"
#include "crash_record.h"

#define CAL_WINDOWS             16u     /* ring passes averaged per measurement (16 x 500 rows) */
#define CAL_SWITCH_MS           300u    /* ADC board task apply (100 ms) + first settling */
#define CAL_CONFIG_TIMEOUT_MS   1000u   /* for CM7 to handle one configure pass */
#define CAL_APPLY_TIMEOUT_MS    500u    /* for the expander to accept a source switch */
#define SETTLE_PERIOD_MS        50u     /* settling checks no closer than this */
#define SETTLE_COUNTS           0.25f   /* a check agrees: no channel moved more than this */
#define SETTLE_AGREEMENTS       2u      /* consecutive agreeing checks that mean settled */
#define SETTLE_CHECKS_MAX       60u     /* give up and flag the run as limited */
#define FW_OFFSET_MAX_V         0.005f  /* firmware residuals beyond these mean trouble, */
#define FW_GAIN_MIN             0.99f   /*   not something to correct in firmware */
#define FW_GAIN_MAX             1.01f
#define GAIN_PASSES_MAX         12u     /* gain trim passes after the model step, at most */

TaskHandle_t xCreatedAdcCalTask;

static volatile bool m_running = false;

/* The ADC setup after an ANA board power loss failed (spec interlock_review,
 * N6). The count of CM7's passes at the failure shows if a later pass is OK. */
static volatile bool     m_setup_failed = false;
static volatile uint32_t m_setup_failed_count;

/* Per-run state. Only the calibration task touches these. */
static float    m_counts[AD7606C_CHANNELS];
static int32_t  m_saved_offset[AD7606C_CHANNELS];
static uint32_t m_saved_gain[AD7606C_CHANNELS];
static bool     m_limited;

/* ------------------------------------------------------------------------ */

static void set_status(adc_cal_status_t status)
{
    REGS.byName.ADC_CAL_STATUS = (uint32_t)status;
}

/*
 * Wait until the inputs stop moving. A fixed delay is not enough: the input
 * path decays slowly enough after a source switch that a fixed 300 ms left a
 * fraction of a millivolt of the previous source on every channel.
 *
 * Compares one-ring means taken at least one ring and SETTLE_PERIOD_MS apart,
 * so the windows never overlap and at high ADC rates the task checks a few
 * times a second rather than back to back. Settled is SETTLE_AGREEMENTS
 * consecutive checks in which no channel moved more than SETTLE_COUNTS - one
 * lucky match is not enough. The limit is a number of checks, not a time, so
 * whether it gives up does not depend on the ADC rate (at 48 kHz it is ~3 s).
 * Giving up still lets the run measure, but flags it as limited.
 */
static void wait_settled(void)
{
    float previous[AD7606C_CHANNELS];
    // Check no faster than SETTLE_PERIOD_MS, and never inside one ring time,
    // so two checks never share samples.
    uint32_t period_ms = ADC_ring_ms();
    if (period_ms < SETTLE_PERIOD_MS)
    {
        period_ms = SETTLE_PERIOD_MS;
    }
    uint32_t agreed = 0u;

    // One check per pass: a fresh one-ring mean against the previous one,
    // until enough agree in a row or the checks run out.
    ADC_mean_counts(previous, 1u);
    for (uint32_t check = 0u; check < SETTLE_CHECKS_MAX; check++)
    {
        vTaskDelay(pdMS_TO_TICKS(period_ms));
        ADC_mean_counts(m_counts, 1u);

        // Still only if every channel stayed within SETTLE_COUNTS.
        bool still = true;
        for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
        {
            if (fabsf(m_counts[ch] - previous[ch]) > SETTLE_COUNTS)
            {
                still = false;
            }
            previous[ch] = m_counts[ch];
        }

        // Any movement restarts the count of agreeing checks.
        agreed = still ? (agreed + 1u) : 0u;
        if (agreed >= SETTLE_AGREEMENTS)
        {
            return;
        }
    }
    m_limited = true;   // measured anyway, but say it was still moving
}

/*
 * Calibration source on or off, and which input. Waits until the expander has
 * accepted it (R4), then for the inputs to settle. Returns false if the
 * expander did not accept it within CAL_APPLY_TIMEOUT_MS.
 */
static bool select_source(bool on, bool gnd)
{
    // The ANA board task owns the lines; until the expander has the request,
    // the inputs are not switched.
    ana_board_set_calibration(on, gnd);
    if (!ana_board_wait_applied(CAL_APPLY_TIMEOUT_MS))
    {
        return false;
    }

    vTaskDelay(pdMS_TO_TICKS(CAL_SWITCH_MS));
    if (on)
    {
        wait_settled();
    }
    return true;
}

/* Measure all channels, from a ring that holds only samples taken after the
 * last change. */
static void measure(void)
{
    vTaskDelay(pdMS_TO_TICKS(ADC_ring_ms()));
    ADC_mean_counts(m_counts, CAL_WINDOWS);
}

/* Program the current AD7606_* parameters into the chip and wait for CM7. */
static adc_cal_status_t apply(void)
{
    uint32_t request;

    if (!ad7606c_request_configure(&request))
    {
        return adc_cal_status_FAILED_CONFIG;
    }

    uint32_t result = ad7606c_wait_configured(request, CAL_CONFIG_TIMEOUT_MS);
    if (result == (uint32_t)ad7606c_status_BUSY)
    {
        return adc_cal_status_FAILED_TIMEOUT;
    }
    if (result != (uint32_t)ad7606c_status_OK)
    {
        return adc_cal_status_FAILED_CONFIG;
    }
    return adc_cal_status_DONE;
}

static uint32_t range_of(uint32_t ch)
{
    return SHARED.adc_range_applied[ch];
}

static bool is_unipolar(uint32_t ch)
{
    return ad7606c_sign_bit(range_of(ch)) == 0u;
}

/* Largest positive count the channel can report at its range. */
static float full_scale_counts(uint32_t ch)
{
    return is_unipolar(ch) ? (float)((1u << AD7606C_CODE_BITS) - 1u)
                           : (float)((1u << (AD7606C_CODE_BITS - 1u)) - 1u);
}

/* ------------------------------------------------------------------------ */

static bool offset_unmeasurable(uint32_t ch)
{
    // A unipolar range starts at 0 V, so a negative offset clips at code 0 and
    // cannot be measured on GND: the clipped noise even averages slightly
    // positive. Such channels are left alone and reported as limited.
    return is_unipolar(ch);
}

/*
 * Offset, with the inputs on GND and settled: one direct correction,
 *   trim -= round(residual / AD7606C_OFFSET_LSB_PER_STEP)
 * then one confirming measurement. A channel left more than half a step
 * (2 LSB) off is reported.
 */
static adc_cal_status_t correct_offsets(void)
{
    bool changed = false;

    // Work out every channel's new trim from one measurement; program them
    // all in a single configure pass below.
    measure();
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (offset_unmeasurable(ch))
        {
            m_limited = true;
            continue;
        }

        int32_t trim = PARS.byName.AD7606_OFFSET_TRIM[ch]
                     - (int32_t)lroundf(m_counts[ch] / AD7606C_OFFSET_LSB_PER_STEP);
        if (trim < AD7606C_OFFSET_MIN) { trim = AD7606C_OFFSET_MIN; m_limited = true; }
        if (trim > AD7606C_OFFSET_MAX) { trim = AD7606C_OFFSET_MAX; m_limited = true; }

        if (trim != PARS.byName.AD7606_OFFSET_TRIM[ch])
        {
            PARS.byName.AD7606_OFFSET_TRIM[ch] = trim;
            changed = true;
        }
    }

    if (changed)
    {
        adc_cal_status_t result = apply();
        if (result != adc_cal_status_DONE)
        {
            return result;
        }
    }

    // Confirm: flag any measurable channel still more than half a step off.
    measure();
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (!offset_unmeasurable(ch) &&
            (fabsf(m_counts[ch]) > 0.5f * AD7606C_OFFSET_LSB_PER_STEP + 0.5f))
        {
            m_limited = true;
        }
    }
    return adc_cal_status_DONE;
}

/* Where a channel is in its gain search. */
typedef enum
{
    GAIN_TRY_UP,        /* model's N measured; try N+1 */
    GAIN_TRY_DOWN,      /* N+1 was no better; try N-1 */
    GAIN_CLIMB_UP,      /* going up improved; keep going */
    GAIN_CLIMB_DOWN,    /* going down improved; keep going */
    GAIN_DONE
} gain_phase_t;

/* The next trim to try for a channel, advancing past any that are out of range.
 * Returns -1 once the channel is done. */
static int32_t gain_next_candidate(gain_phase_t *phase, uint32_t best)
{
    // Loops only to skip a direction that has run into the end of the trim
    // range (0 or AD7606C_GAIN_MAX); every pass either returns or moves the
    // phase towards GAIN_DONE, so it ends.
    for (;;)
    {
        switch (*phase)
        {
            case GAIN_TRY_UP:
            case GAIN_CLIMB_UP:
                if (best < AD7606C_GAIN_MAX)
                {
                    return (int32_t)best + 1;
                }
                *phase = (*phase == GAIN_TRY_UP) ? GAIN_TRY_DOWN : GAIN_DONE;
                break;
            case GAIN_TRY_DOWN:
            case GAIN_CLIMB_DOWN:
                if (best > 0u)
                {
                    return (int32_t)best - 1;
                }
                *phase = GAIN_DONE;
                break;
            default:
                return -1;
        }
    }
}

/* Program the AD7606_* parameters, wait for the analog input to settle at the
 * new trims, and measure. Changing GAIN_TRIM changes the compensation current
 * into the input, which the 8.1 kohm front end takes time to follow. */
static adc_cal_status_t apply_and_measure(void)
{
    adc_cal_status_t result = apply();
    if (result != adc_cal_status_DONE)
    {
        return result;
    }
    wait_settled();
    measure();
    return adc_cal_status_DONE;
}

/*
 * Gain, with the inputs on the reference. A model step from the series
 * resistance gives a starting trim N; then each channel searches from there,
 * one step at a time in whichever direction lowers |reading - target|, until
 * the error stops falling. All channels search in parallel, one configure pass
 * per step. Channels whose target is out of reach are left alone.
 */
static adc_cal_status_t correct_gains(void)
{
    float    target[AD7606C_CHANNELS];
    bool     skip[AD7606C_CHANNELS];
    uint32_t centre[AD7606C_CHANNELS];
    uint32_t best[AD7606C_CHANNELS];
    float    best_error[AD7606C_CHANNELS];
    adc_cal_status_t result;

    // Per channel: the count the reference should read, whether it can be
    // calibrated at all, and the model's starting trim.
    measure();
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        target[ch] = PARS.byName.ADC_CAL_REFERENCE / ad7606c_volts_per_lsb(range_of(ch));

        // The reference at or past positive full scale (e.g. the +/-2.5 V
        // range), or a channel reading nothing, cannot be calibrated here.
        skip[ch] = (target[ch] >= full_scale_counts(ch)) || (m_counts[ch] <= 0.0f);
        if (skip[ch])
        {
            m_limited = true;
            centre[ch] = PARS.byName.AD7606_GAIN_TRIM[ch];
            continue;
        }

        // Model: the reading is the target attenuated by an effective series
        // resistance R_eff that the trim has not yet compensated.
        const uint32_t n0    = PARS.byName.AD7606_GAIN_TRIM[ch];
        const float    ratio = m_counts[ch] / target[ch];
        const float    r_eff = AD7606C_INPUT_OHMS * (1.0f / ratio - 1.0f);
        int32_t n = (int32_t)n0 + (int32_t)lroundf(r_eff / AD7606C_GAIN_TRIM_OHMS);
        if (n < 0)                         { n = 0; }
        if (n > (int32_t)AD7606C_GAIN_MAX) { n = (int32_t)AD7606C_GAIN_MAX; }
        centre[ch] = (uint32_t)n;

        // Sanity check against the fitted resistor: a total far from 8.1 kohm
        // points at the wiring or the reference rather than at the resistor.
        const float r_total = (float)n0 * AD7606C_GAIN_TRIM_OHMS + r_eff;
        if ((r_total < 0.0f) || (r_total > 3.0f * AD7606C_BOARD_SERIES_OHMS))
        {
            m_limited = true;
        }

        best[ch] = centre[ch];
    }

    // Measure the model's N on every channel (skipped ones keep their trim).
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (!skip[ch])
        {
            PARS.byName.AD7606_GAIN_TRIM[ch] = centre[ch];
        }
    }
    if ((result = apply_and_measure()) != adc_cal_status_DONE)
    {
        return result;
    }

    // Start each channel's search from the model's N and its error there.
    gain_phase_t phase[AD7606C_CHANNELS];
    int32_t candidate[AD7606C_CHANNELS];
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        phase[ch] = skip[ch] ? GAIN_DONE : GAIN_TRY_UP;
        if (!skip[ch])
        {
            best_error[ch] = fabsf(m_counts[ch] - target[ch]);
        }
    }

    // Search: each pass tries one step for every channel still searching.
    for (uint32_t pass = 0; pass < GAIN_PASSES_MAX; pass++)
    {
        bool searching = false;

        // Load each channel's next candidate; a channel that is done holds
        // its best so the shared configure pass does not disturb it.
        for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
        {
            candidate[ch] = gain_next_candidate(&phase[ch], best[ch]);
            if (candidate[ch] >= 0)
            {
                PARS.byName.AD7606_GAIN_TRIM[ch] = (uint32_t)candidate[ch];
                searching = true;
            }
            else if (!skip[ch])
            {
                PARS.byName.AD7606_GAIN_TRIM[ch] = best[ch];
            }
        }
        if (!searching)
        {
            break;
        }

        if ((result = apply_and_measure()) != adc_cal_status_DONE)
        {
            return result;
        }

        // Score each candidate tried: keep it if it beat the best so far, and
        // move the channel's search on (keep climbing, turn round, or stop).
        for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
        {
            if (candidate[ch] < 0)
            {
                continue;
            }
            const float error = fabsf(m_counts[ch] - target[ch]);
            const bool improved = error < best_error[ch];
            if (improved)
            {
                best_error[ch] = error;
                best[ch] = (uint32_t)candidate[ch];
            }

            switch (phase[ch])
            {
                case GAIN_TRY_UP:     phase[ch] = improved ? GAIN_CLIMB_UP   : GAIN_TRY_DOWN; break;
                case GAIN_TRY_DOWN:   phase[ch] = improved ? GAIN_CLIMB_DOWN : GAIN_DONE;     break;
                case GAIN_CLIMB_UP:
                case GAIN_CLIMB_DOWN: if (!improved) { phase[ch] = GAIN_DONE; }               break;
                default:                                                                      break;
            }
        }
    }

    // Keep each channel's best. A best at either end of the trim while still
    // off by more than half a step means the target was out of reach.
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (skip[ch])
        {
            continue;
        }
        PARS.byName.AD7606_GAIN_TRIM[ch] = best[ch];
        // Half a gain step, in counts at this channel's target.

        const float half_step = 0.5f * target[ch] * AD7606C_GAIN_TRIM_OHMS / AD7606C_INPUT_OHMS;
        if (((best[ch] == 0u) || (best[ch] == AD7606C_GAIN_MAX)) && (best_error[ch] > half_step))
        {
            m_limited = true;
        }
    }
    return apply();
}

/* ------------------------------------------------------------------------ */

static adc_cal_status_t run_chip(void)
{
    adc_cal_status_t result;

    // 1. Offset on GND. A switch that does not reach the board stops the run
    // before anything is changed (R4).
    if (!select_source(true, true))
    {
        return adc_cal_status_FAILED_I2C;
    }

    // New trims invalidate the firmware residual: back to 0/1 until the
    // firmware mode measures it again. The supervisor pushes these to CM7 at
    // its next poll. (Measurements here are raw and do not see them.)
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        PARS.byName.ADC_OFFSET[ch] = 0.0f;
        PARS.byName.ADC_GAIN[ch]   = 1.0f;
    }
    if ((result = correct_offsets()) != adc_cal_status_DONE)
    {
        return result;
    }

    // 2. Gain on the reference.
    if (!select_source(true, false))
    {
        return adc_cal_status_FAILED_I2C;
    }
    if ((result = correct_gains()) != adc_cal_status_DONE)
    {
        return result;
    }

    // 3. A gain-trim change can move the offset: correct it once more.
    if (!select_source(true, true))
    {
        return adc_cal_status_FAILED_I2C;
    }
    if ((result = correct_offsets()) != adc_cal_status_DONE)
    {
        return result;
    }

    return adc_cal_status_DONE;
}

/*
 * Firmware fine calibration: measure GND and the reference with the chip as it
 * is, and work out ADC_OFFSET / ADC_GAIN per channel. No trim, range or
 * configure pass is touched. Each channel's pair is written together, at the
 * end; a channel that cannot be measured or comes out implausible keeps what
 * it had and flags the run.
 */
static adc_cal_status_t run_firmware(void)
{
    float v_gnd[AD7606C_CHANNELS];
    float v_ref[AD7606C_CHANNELS];
    const float reference = PARS.byName.ADC_CAL_REFERENCE;

    // Raw volts on GND, then on the reference, at each channel's range.
    // No switch, no measurement: nothing is written.
    if (!select_source(true, true))
    {
        return adc_cal_status_FAILED_I2C;
    }
    measure();
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        v_gnd[ch] = m_counts[ch] * ad7606c_volts_per_lsb(range_of(ch));
    }

    if (!select_source(true, false))
    {
        return adc_cal_status_FAILED_I2C;
    }
    measure();
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        v_ref[ch] = m_counts[ch] * ad7606c_volts_per_lsb(range_of(ch));
    }

    // Per channel: offset first, then gain, each only if it can be trusted.
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        // GND clips at code 0 on a unipolar range, so its offset is unknown.
        if (offset_unmeasurable(ch) || (fabsf(v_gnd[ch]) > FW_OFFSET_MAX_V))
        {
            m_limited = true;
            continue;
        }

        // The offset is good on its own; the gain also needs the reference
        // inside the range. Keep the old gain when it cannot be measured.
        const float target = reference / ad7606c_volts_per_lsb(range_of(ch));
        const float span   = v_ref[ch] - v_gnd[ch];
        const float gain   = (span > 0.0f) ? (reference / span) : 0.0f;
        if ((target >= full_scale_counts(ch)) || (gain < FW_GAIN_MIN) || (gain > FW_GAIN_MAX))
        {
            m_limited = true;
            PARS.byName.ADC_OFFSET[ch] = v_gnd[ch];
            continue;
        }

        PARS.byName.ADC_OFFSET[ch] = v_gnd[ch];
        PARS.byName.ADC_GAIN[ch]   = gain;
    }
    return adc_cal_status_DONE;
}

static void prvAdcCalTask(void *pvParameters)
{
    (void)pvParameters;

    /* this is to get around compiler complaining about improper type of variable
     * complain from xTaskNotifyWait */
    union {
        uint32_t            xReceived_message;
        adc_cal_message_t   Received_message;
    } message;

    for (;;)
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        // R8: program the chip again after an ANA board power loss. Not a
        // calibration: ADC_CAL_STATUS, the trims and the inputs stay as they are.
        if (message.Received_message == adc_cal_message_ADC_SETUP)
        {
            if (apply() == adc_cal_status_DONE)
            {
                m_setup_failed = false;
            }
            else
            {
                // The Supervisor sets the interlock (adc_cal_setup_failed()).
                m_setup_failed_count = SHARED.adc_config_count;
                m_setup_failed       = true;
            }
            m_running = false;
            continue;
        }

        // Save what the run may change, so it can be put back afterwards.
        m_limited   = false;
        for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
        {
            m_saved_offset[ch] = PARS.byName.AD7606_OFFSET_TRIM[ch];
            m_saved_gain[ch]   = PARS.byName.AD7606_GAIN_TRIM[ch];
        }

        adc_cal_status_t result;
        bool chip_touched = false;
        switch (message.Received_message)
        {
            case adc_cal_message_CHIP:
                result       = run_chip();
                chip_touched = true;
                break;
            case adc_cal_message_FIRMWARE:
                result = run_firmware();
                break;
            default:
                // Unknown message: nothing was run. Report it as a failure so
                // ADC_CAL_STATUS does not stay RUNNING.
                result = adc_cal_status_FAILED_CONFIG;
                break;
        }

        // A finished run that had to skip or clip something says so.
        if ((result == adc_cal_status_DONE) && m_limited)
        {
            result = adc_cal_status_DONE_LIMITS;
        }

        // Only a failed chip run needs undoing: it may have left half-searched
        // trims in the chip. The firmware run writes nothing until it succeeds.
        if (chip_touched &&
            (result != adc_cal_status_DONE) && (result != adc_cal_status_DONE_LIMITS))
        {
            // Put the chip back as it was. Best effort: the failure is already
            // what gets reported.
            for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
            {
                PARS.byName.AD7606_OFFSET_TRIM[ch] = m_saved_offset[ch];
                PARS.byName.AD7606_GAIN_TRIM[ch]   = m_saved_gain[ch];
            }
            (void)apply();
        }

        // Calibration source off, idle line at 0 V: the inputs and the
        // switches follow the range codes again (IR4). The task applies it
        // even if this run failed on I2C; it does not wait here.
        ana_board_set_calibration(false, true);

        set_status(result);
        m_running = false;
    }
}

bool adc_cal_start(adc_cal_message_t message)
{
    // One run at a time, and only at a rate the measurements are sized for.
    if (m_running || !ADC_rate_ok())
    {
        return false;
    }
    m_running = true;
    set_status(adc_cal_status_RUNNING);
    // notify functions with overwrite, this way this notification has superiority over others
    (void)xTaskNotify(xCreatedAdcCalTask, message, eSetValueWithOverwrite);
    return true;
}

bool adc_cal_request_setup(void)
{
    // Refused while a calibration runs; the caller tries again later.
    bool claimed;
    taskENTER_CRITICAL();
    claimed   = !m_running;
    m_running = true;
    taskEXIT_CRITICAL();
    if (!claimed)
    {
        return false;
    }
    (void)xTaskNotify(xCreatedAdcCalTask, adc_cal_message_ADC_SETUP, eSetValueWithOverwrite);
    return true;
}

bool adc_cal_setup_failed(void)
{
    // A later good pass (for example command 8) also repairs it.
    return m_setup_failed &&
           !((SHARED.adc_config_count != m_setup_failed_count) &&
             (SHARED.adc_config_status == (uint32_t)ad7606c_status_OK));
}

bool adc_cal_is_running(void)
{
    return m_running;
}

void task_app_adc_cal_create(void)
{
    if (xTaskCreate(prvAdcCalTask, ADC_CAL_TASK_NAME, ADC_CAL_TASK_STACK_SIZE, NULL,
                    ADC_CAL_TASK_PRIORITY, &xCreatedAdcCalTask) != pdPASS)
    {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}
