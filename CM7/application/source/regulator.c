/*
 * regulator.c
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "regulator.h"

#include <stdint.h>
#include <math.h>

#include "controller.h"
#include "waveform.h"
#include "ADC.h"
#include "pwm.h"
#include "shared_data.h"
#include "application_config.h"
#include "isr_profile.h"

/* ---------------------------------------------------------------------------
 * Power stage configuration. These are placeholders and MUST be reviewed
 * against the real SCE-CC buck hardware (sense-divider ratios, tuning, target
 * voltage, loop rate) before this is used to regulate a real power supply.
 * ---------------------------------------------------------------------------*/

// ADC channels (see ADC.h/application_config.h): DC link on ADC0, output on ADC1
#define REGULATOR_ADC_CHANNEL_VIN      0
#define REGULATOR_ADC_CHANNEL_VOUT     1

/* THE FEEDBACK FILTER
 *
 * The filter on this loop's measurement is an ANTI-ALIAS filter, not a noise
 * filter, and that is what sizes it. It no longer lives here: read_ADC() returns
 * a value that a second-order Butterworth section has already filtered, once per
 * ADC sample, in the ADC DMA-complete interrupt. See ADC.c and biquad.h; the
 * decision is docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md.
 *
 * WHAT IS BEING REJECTED, AND WHERE IT LANDS
 *   The output LC (4.7 uH / 33.5 uF) resonates at 12.7 kHz and is only lightly
 *   damped - Q ~ 12 once real DCR and ESR are counted, and far higher on paper at
 *   light load. It reaches the loop through two folds, not one:
 *
 *       12700 Hz sampled at 7500 Hz    ->  |12700 - 2*7500|  =  2300 Hz
 *        2300 Hz decimated to 1875 Hz  ->  |2300  - 1875|    =   425 Hz
 *
 *   425 Hz, four times the crossover. The comment that stood here said ~1450 Hz,
 *   which is above the 937.5 Hz loop Nyquist and therefore cannot be an alias
 *   frequency at all. Its conclusion was right and understated: the disturbance
 *   lands NEARER the crossover than was thought. Whatever the filter does not
 *   attenuate at the resonance, the loop chases as if it were real.
 *
 * WHAT IT COSTS, AND WHY THAT NUMBER DID NOT MOVE
 *   The section's corner is F_ADC/32 - 234.4 Hz at the default dividers - and it
 *   lags 36.3 degrees at a 100 Hz crossover. The 16-sample boxcar it replaced
 *   lagged 36.0. That is deliberate: the entire improvement is banked as
 *   rejection, which goes from -20.1 dB to -35.9 dB worst-case fold-in, and the
 *   phase budget the KP/KI choice was made against is left exactly where it was.
 *   In-band droop at the crossover is -0.14 dB, against the boxcar's -0.66.
 *
 *   So the step response should look the same after this change as before it. If
 *   it does not, something is wrong with the change rather than with the tuning.
 *
 *   Those figures are for the default M of 4, but the phase claim is not. By
 *   default the corner is re-selected from the M in force under the rule "use
 *   the entry at F_ADC/(8M)", which holds the corner at one eighth of the LOOP
 *   rate whatever M is, and with it the lag at the crossover: 34.7 / 36.0 /
 *   36.3 / 36.4 / 36.4 degrees for M = 1 / 2 / 4 / 8 / 16. ADR 0003 tabulates it
 *   and the host harness gates the table.
 *
 * THE OPERATOR CAN OVERRIDE THE CORNER, AND THEN NONE OF THE ABOVE HOLDS
 *   SHARED.feedback_filter_divisor (the FEEDBACK_FILTER_DIVIDER parameter) asks
 *   for a corner at F_ADC/divisor, snapped to the nearest of the fifteen table
 *   entries; zero means the automatic rule above. Regulator_FilterCorner()
 *   resolves it and Regulator_ApplyConfig() installs any change at 100 Hz,
 *   bump-free - each section is re-primed from its own current output, so the
 *   feedback the loop reads is continuous and only its bandwidth moves.
 *
 *   Every phase and rejection figure in this comment describes the AUTOMATIC
 *   corner. A wider override costs less phase and rejects less; a narrower one
 *   costs more phase and rejects more, and enough of it will take the loop's
 *   margin away entirely. The register is there so commissioning can move the
 *   corner against measurements instead of against a rebuild - it is not a
 *   range that has been shown to be safe, and the gains here were not chosen
 *   for any of it. SHARED.feedback_filter_frequency reports what was applied.
 *
 * THE PHASE THIS MAKES AVAILABLE IS DELIBERATELY UNSPENT
 *   Held at the boxcar's rejection instead of its phase, the section would need
 *   only 14.0 degrees against the boxcar's 36.0 - about 22 degrees of margin that
 *   could be spent on crossover. Spending it means new gains on both cores and a
 *   fresh stability argument against a measured plant, and it should start from
 *   rig measurements rather than from this comment. See
 *   docs/procedures/feedback-anti-alias-hardware-verification.md.
 *
 * WHERE NOTHING HELPS
 *   15.0 kHz is exactly 2 x F_ADC, so a resonance there aliases to DC and no
 *   digital filter on this stream can tell it from a real offset. The +-20% band
 *   the output LC can actually occupy reaches 15.9 kHz, so this is not
 *   hypothetical - measure the assembled filter's resonance before believing any
 *   of the figures above. Likewise 240 kHz is exactly 32 x F_ADC, so the
 *   switching ripple aliases to DC by construction, and what that offset is
 *   depends on where CONVST falls in the switching period, not on any filter. */

// read_ADC() returns Volts at the ADC input; multiply by the sense-divider
// ratio to get the actual DC link / output voltage. DC link is 5V and Vout is
// 2.5V, both within the AD7606's +-10V input range, so this assumes a direct
// connection (no external sense divider). TODO: set to the real ratio if one exists.
#define REGULATOR_VIN_SCALE            (float)1.0
#define REGULATOR_VOUT_SCALE           (float)1.0

// duty cycle limits, on top of PWM1_SetDutyCycle()'s own [0.05, 0.95] clamp
#define REGULATOR_DUTY_MIN             (float)0.05
#define REGULATOR_DUTY_MAX             (float)0.95

// The loop is driven from the ADC DMA-complete ISR (see Regulator_OnAdcSample):
// Regulator_Update() runs once every M ADC samples, and the ADC samples once
// every N PWM periods, so the control-loop sample period is:
//     Ts = M * N / F_PWM
// M comes from CM4 (SHARED.regulation_divider); this is the Ts used at init,
// with the default M, and is kept in sync with M at runtime by controller_set_ts().
#define REGULATOR_DEFAULT_TS_S \
    ((float)REGULATION_DIVIDER_DEFAULT * (float)ADC_FREQ_DIVIDER_DEFAULT / PWM_FREQUENCY_HZ_DEFAULT)

// Tuning, used as the initial gains on Regulator_Init() and in force only for the
// ~10 ms until the first Regulator_ApplyConfig() pulls CM4's KP / KI /
// FEEDFORWARD_GAIN across. The values that actually run the loop are CM4's, set in
// dsInitializeParameters() (parameters.c) - these are kept in step with them so the
// handover is not a step change.
// The feedforward gain scales the Vout_ref/Vin duty term: 1.0 = the full ideal
// duty, 0 = pure PI.
#define REGULATOR_KP                   (float)0.3
#define REGULATOR_KI                   (float)123.0
#define REGULATOR_FEEDFORWARD_GAIN     (float)1.0

// Upper clamp on the CM4-commanded feedforward gain. Anything above 1 commands
// more than the ideal open-loop duty, which the PI then has to trim back out; a
// little headroom is useful for compensating conduction losses in the power
// stage, a lot of it is a mis-entered value. The duty limits bound the output
// regardless - this only keeps the feedforward from swamping the PI trim.
#define REGULATOR_FEEDFORWARD_GAIN_MAX (float)2.0

// 5V DC link -> 2.5V output, i.e. a nominal 50% duty cycle. Override at
// runtime with Regulator_SetSetpoint().
#define REGULATOR_DEFAULT_VOUT_SETPOINT (float)2.5

// Highest waveform frequency allowed, as a fraction of the control-loop rate.
// The loop samples the waveform, so anything above half the loop rate aliases;
// a quarter leaves margin and still resolves the shape. For a recognisable
// square/trapezoid edge, stay near or below a tenth of the loop rate.
#define REGULATOR_WAVEFORM_MAX_FREQ_RATIO (float)0.25

// Fallback upper clamp on the generated reference, used until CM4 publishes an
// over-voltage interlock threshold in SHARED.vout_setpoint_max. Sized for the
// 5V DC link this stage was designed around.
#define REGULATOR_WAVEFORM_REF_MAX_DEFAULT (float)5.0

static buck_controller_t m_controller;
static volatile uint8_t  m_enabled = 0;

// Setpoint function generator. Its parameters are refreshed from shared memory
// by the 100 Hz housekeeping task (Regulator_ApplyConfig) and it is evaluated
// once per control-loop iteration by Regulator_Update(). While it is running it
// owns the controller setpoint; while it is off, Regulator_ApplyConfig() does.
static waveform_t m_waveform;

// Upper clamp applied to the generated reference. Written by the housekeeping
// task, read by the control loop - a single 32-bit field, same lock-free
// handoff as m_active_divider below.
static volatile float m_ref_max = REGULATOR_WAVEFORM_REF_MAX_DEFAULT;

// ADC-sample divider state. m_active_divider (= M) is written by the 100 Hz
// housekeeping task (Regulator_ApplyConfig, thread context) and read by
// Regulator_OnAdcSample (ADC ISR) to decide when to run the loop. It is a single
// 32-bit field so the cross-context access is atomic - no lock needed. The ISR
// itself does NO floating point or shared-memory work; all of that is done in
// the housekeeping task.
static volatile uint32_t m_active_divider = REGULATION_DIVIDER_DEFAULT;
static uint32_t          m_sample_count   = 0;

// The newest loop values, for the ADC store. Used only in the ADC ISR.
static loop_values_t     m_loop;

// Source of the reference in force (ROW_REF_SOURCE_*): 0 = the static setpoint,
// else the waveform shape. Set together with the reference.
static uint32_t          m_ref_source;

void Regulator_Init(void)
{
    controller_init(&m_controller,
                     REGULATOR_KP,
                     REGULATOR_KI,
                     REGULATOR_FEEDFORWARD_GAIN,
                     REGULATOR_DEFAULT_TS_S,
                     REGULATOR_DUTY_MIN,
                     REGULATOR_DUTY_MAX);

    controller_set_setpoint(&m_controller, REGULATOR_DEFAULT_VOUT_SETPOINT);

    // Starts up with mode OFF, so the setpoint keeps coming from CM4 until an
    // operator selects a waveform. Also builds the generator's sine table, which
    // is why this must run from thread context (it calls sinf()).
    waveform_init(&m_waveform);
    m_ref_max = REGULATOR_WAVEFORM_REF_MAX_DEFAULT;

    m_active_divider = REGULATION_DIVIDER_DEFAULT;
    m_sample_count   = 0;
    m_enabled        = 0;
}

void Regulator_SetSetpoint(float vout_setpoint)
{
    controller_set_setpoint(&m_controller, vout_setpoint);
}

void Regulator_SetGains(float kp, float ki, float feedforward_gain)
{
    // Reject NaN and negative feedforward gains (the !(x >= 0) form catches NaN,
    // which would otherwise propagate straight through the control law into the
    // duty cycle) and cap the useful range - see REGULATOR_FEEDFORWARD_GAIN_MAX.
    if (!(feedforward_gain >= 0.0f))
    {
        feedforward_gain = 0.0f;
    }
    else if (feedforward_gain > REGULATOR_FEEDFORWARD_GAIN_MAX)
    {
        feedforward_gain = REGULATOR_FEEDFORWARD_GAIN_MAX;
    }

    controller_set_gains(&m_controller, kp, ki, feedforward_gain);
}

void Regulator_SetPeriod(float ts)
{
    controller_set_ts(&m_controller, ts);
}

/* Which entry of the feedback filter's coefficient table to run.
 *
 * SHARED.feedback_filter_divisor is the operator's request, expressed as the
 * divisor of the ADC sample rate that the corner should sit at - so 32 asks for
 * F_ADC/32, and CM7 snaps it to the nearest table entry. ZERO IS NOT
 * "unconfigured" here so much as a real choice: it selects the automatic
 * F_ADC/(8M) rule, which holds the crossover phase lag near 36 degrees whatever
 * the regulation divider is, and which is what ADR 0003 sized this loop's phase
 * budget around.
 *
 * Read in thread context only - the housekeeping poll and Regulator_Enable().
 * The ADC interrupt never looks at any of this; it is handed a corner that is
 * already installed. */
static biquad_corner_t Regulator_FilterCorner(void)
{
    uint32_t request = SHARED.feedback_filter_divisor;

    if (request == 0u)
    {
        return biquad_corner_for_regulation_divider(m_active_divider);
    }

    return biquad_corner_for_divisor(request);
}

/* Evaluates the setpoint function generator for the NEXT control-loop iteration
 * and installs the result as the controller reference. A no-op while the
 * generator is off, so CM4's static setpoint (applied by Regulator_ApplyConfig)
 * stands. The result is clamped so a mis-set amplitude or offset cannot command
 * a reference past the over-voltage interlock threshold. */
static void Regulator_AdvanceSetpoint(void)
{
    float wave_ref;
    m_ref_source = waveform_next(&m_waveform, &wave_ref);
    if (m_ref_source != 0u)
    {
        controller_set_setpoint(&m_controller, fmaxf(0.0f, fminf(wave_ref, m_ref_max)));
    }
}

void Regulator_Enable(void)
{
    controller_reset(&m_controller);
    // The duty modulator carries state between PWM periods just as the
    // integrator does, and for the same reason it must not inherit the previous
    // run's residues.
    PWM_ResetModulator();
    // And so does the feedback filter. PRIMED, not zeroed: the ADC has been
    // sampling since PWM_Start(), so the newest raw count is the truth, and
    // starting the section there makes its first output that count exactly. From
    // zero state it would instead present Vout climbing from 0 V over about
    // 10 ms while the anti-windup clamp let the integrator chase it - which is a
    // startup transient invented by the measurement rather than by the plant.
    //
    // Takes the corner because this is where the run's filter is installed:
    // whatever the operator asked for, or the fs/(8M) rule when they have not
    // asked. Safe here because the loop is stopped and the outputs are off.
    ADC_PrimeFilters(Regulator_FilterCorner());
    // Resume the waveform from its configured starting phase rather than from
    // wherever it happened to be when regulation was last stopped.
    waveform_restart(&m_waveform);

    // Prime the first reference. The loop generates each point at the END of the
    // previous iteration, so without this its first iteration would run on a
    // leftover setpoint and the whole waveform would shift one Ts late.
    // Calling the generator from thread context is safe only here: m_enabled is
    // still 0, so Regulator_OnAdcSample() does not run the loop and the ADC ISR cannot be
    // inside waveform_next() concurrently - which is why m_enabled is set below
    // this and not above it.
    Regulator_AdvanceSetpoint();

    m_sample_count = 0;

    // Command the narrowest legal pulse before the power stage goes live, so the
    // first switching period runs on a duty this function chose rather than on
    // whatever the compare registers were left holding by the previous run.
    PWM1_SetDutyCycle(PWM_DUTY_MIN);

    m_enabled = 1;

    // LAST: let the power stage switch. Everything the loop needs is in place by
    // now, and the ADC has been sampling since PWM_Start(), so the first loop
    // iteration acts on a fresh measurement rather than on a stale one.
    PWM_EnableOutputs();
}

void Regulator_Disable(void)
{
    // Stop the loop first, so no iteration can re-enable a duty behind us.
    m_enabled = 0;

    // Then stop the power stage. Without this, disabling the regulator left the
    // buck switching open-loop at its last commanded duty indefinitely - "off"
    // that kept delivering power.
    PWM_DisableOutputs();
}

int Regulator_IsEnabled(void)
{
    return m_enabled != 0u;
}

void Regulator_FollowEnable(void)
{
    const int wanted = (SHARED.regulator_enable != 0u);

    if (wanted && !Regulator_IsEnabled())
    {
        Regulator_Enable();
    }
    else if (!wanted && Regulator_IsEnabled())
    {
        Regulator_Disable();
    }

    SHARED.regulator_status = Regulator_IsEnabled() ? 1u : 0u;
}

void Regulator_Update(void)
{
    if (!m_enabled)
    {
        return;
    }

    // Profiled separately from the interrupt that dispatches it: this body runs
    // only every M-th ADC sample, so folding it into the DMA1_Stream0 figure
    // would average the expensive iteration together with the M-1 cheap ones
    // and hide what the PI loop actually costs. Placed after the enabled check
    // so a disabled loop records no invocations at all.
    ISR_PROFILE_SCOPE(profile);

    // Measured by Regulator_OnAdcSample() for this ADC sample.
    const float vin  = m_loop.vin;
    const float vout = m_loop.vout;

    float duty = controller_update(&m_controller, vin, vout);

    PWM1_SetDutyCycle(duty);

    // Publish the control-loop internals to CM4 for monitoring. Each field is a
    // single 32-bit store to shared memory (see shared_data.h) - no lock needed.
    SHARED.vin_measured  = vin;
    SHARED.vout_measured = vout;
    SHARED.duty_applied  = duty;
    SHARED.error         = m_controller.error;
    SHARED.feedforward   = m_controller.feedforward;
    SHARED.proportional  = m_controller.proportional;
    SHARED.integrator    = m_controller.integrator;

    // How many PWM periods the modulator missed since the loop was enabled. Zero
    // is the expected value and the only reassuring one - see pwm.h.
    SHARED.modulator_underruns = PWM_CheckModulatorProgress(m_active_divider);

    // The reference actually being tracked - the waveform output while the
    // generator runs, CM4's static setpoint otherwise.
    SHARED.vout_setpoint_active = m_controller.vout_ref;

    // The same values for the ADC store row (Regulator_OnAdcSample).
    m_loop.vout_ref     = m_controller.vout_ref;
    m_loop.proportional = m_controller.proportional;
    m_loop.integrator   = m_controller.integrator;
    m_loop.feedforward  = m_controller.feedforward;
    m_loop.duty         = duty;
    m_loop.flags        = ROW_FLAG_REGULATION | ROW_FLAG_LOOP_ON
                        | ((duty <= m_controller.duty_min) ? ROW_FLAG_DUTY_MIN : 0u)
                        | ((duty >= m_controller.duty_max) ? ROW_FLAG_DUTY_MAX : 0u)
                        | (m_ref_source << ROW_REF_SOURCE_SHIFT);

    // LAST: generate the reference for the NEXT iteration, now that the actuator
    // has been updated and the telemetry is out. Keeping the generator here rather
    // than at the top of the loop takes it out of the ADC-to-duty path; the applied
    // reference sequence is identical either way (Regulator_Enable primes the first
    // point). It MUST stay after the telemetry block above: it overwrites vout_ref,
    // and the published setpoint has to be the one that produced this iteration's
    // duty and error, not the one the next iteration will use.
    Regulator_AdvanceSetpoint();

    ISR_PROFILE_SCOPE_END(profile, g_prof_regulator);
}

void Regulator_OnAdcSample(volatile loop_values_t *out)
{
    // The filtered measurements of this sample, for the loop and for the ADC store.
    m_loop.vin  = read_ADC(REGULATOR_ADC_CHANNEL_VIN)  * REGULATOR_VIN_SCALE;
    m_loop.vout = read_ADC(REGULATOR_ADC_CHANNEL_VOUT) * REGULATOR_VOUT_SCALE;
    m_loop.flags &= ~ROW_FLAG_REGULATION;

    // One control-loop iteration every M ADC samples. M (m_active_divider) is
    // maintained by Regulator_ApplyConfig() at 100 Hz.
    if (++m_sample_count >= m_active_divider)
    {
        m_sample_count = 0;
        if (m_enabled)
        {
            Regulator_Update();
        }
        else
        {
            // Loop off: the loop terms and the flags are 0.
            m_loop = (loop_values_t){ .vin = m_loop.vin, .vout = m_loop.vout };
        }
    }

    *out = m_loop;
}

void Regulator_ApplyConfig(void)
{
    // ADC gain and offset from CM4 into the DTCM copy that read_ADC() uses.
    ADC_RefreshCalibration();

    uint32_t waveform_mode = SHARED.waveform_mode;
    if (waveform_mode >= (uint32_t)WAVEFORM_MODE_COUNT)
    {
        waveform_mode = (uint32_t)WAVEFORM_MODE_OFF;   // unknown shape: safest is no waveform
    }

    // Setpoint commanded by CM4 over shared memory. Only applied while the
    // function generator is off - otherwise the generator owns the setpoint and
    // writing it here would stomp the waveform every 10 ms.
    if (waveform_mode == (uint32_t)WAVEFORM_MODE_OFF)
    {
        controller_set_setpoint(&m_controller, SHARED.vout_setpoint);
    }

    // PI and feedforward gains commanded by CM4 over shared memory (the
    // feedforward gain is sanitized/clamped in Regulator_SetGains). Note 0 is a
    // legitimate feedforward gain - it means "run pure PI" - so an unconfigured
    // host that sets the FEEDFORWARD_GAIN parameter to 0 gets no feedforward;
    // the parameter default is 1.0 for that reason.
    Regulator_SetGains(SHARED.kp, SHARED.ki, SHARED.feedforward_gain);

    // Regulation multiplier M (0 on a fresh boot => firmware default).
    uint32_t divider = SHARED.regulation_divider;
    if (divider == 0u)
    {
        divider = REGULATION_DIVIDER_DEFAULT;
    }
    m_active_divider = divider;

    // Keep the PI integrator's timestep in sync with the actual loop rate. The
    // ADC samples at SHARED.adc_frequency (published once at boot by
    // HRTIM_ApplyBootConfig from the real prescaler settings) and the loop runs
    // every M samples, so:
    //   Ts = M / adc_frequency
    // Fall back to the compile-time default if the boot config has not populated
    // adc_frequency yet (e.g. a very early call).
    float adc_rate = SHARED.adc_frequency;
    float ts = (adc_rate > 0.0f) ? ((float)divider / adc_rate)
                                 : REGULATOR_DEFAULT_TS_S;
    controller_set_ts(&m_controller, ts);

    // Publish the actual control-loop sample period back to CM4 for monitoring.
    SHARED.regulator_ts = ts;

    // ---- Feedback anti-alias filter corner ------------------------------
    // The operator can move it while the supply runs, so this poll is where a
    // change is noticed and installed. ADC_SetFilterCorner() returns immediately
    // when nothing changed, and re-primes each section from its current output
    // when something did, so the feedback the loop reads is continuous across
    // the change - only its bandwidth moves.
    //
    // MUST come after m_active_divider is updated above: with no operator
    // request the corner is derived from M, and applying it against the previous
    // M would install the wrong entry for one poll.
    biquad_corner_t corner = Regulator_FilterCorner();
    ADC_SetFilterCorner(corner);

    // Report the corner actually in force, in Hz. The request is snapped to a
    // table entry, so this is the only way an operator can see what came of it -
    // and it moves with F_ADC, because the corner is a ratio of the sample rate.
    uint32_t divisor = biquad_corner_divisor(ADC_FilterCorner());
    SHARED.feedback_filter_frequency =
        (adc_rate > 0.0f) ? (adc_rate / (float)divisor) : 0.0f;

    // ---- Setpoint function generator -------------------------------------
    // All of the parameter conversion happens here, in thread context: the
    // control loop only gets a precomputed phase increment to add.

    // Upper clamp on the generated reference. CM4 mirrors the operator's
    // over-voltage interlock threshold here; 0 means it has not been configured.
    float ref_max = SHARED.vout_setpoint_max;
    m_ref_max = (ref_max > 0.0f) ? ref_max : REGULATOR_WAVEFORM_REF_MAX_DEFAULT;

    // The waveform is sampled once per control-loop iteration, so its frequency
    // is bounded by the loop rate. Prefer the rate CM7 published at boot; fall
    // back to the Ts just computed if it is not available yet.
    float loop_rate = SHARED.regulation_frequency;
    if (!(loop_rate > 0.0f))
    {
        loop_rate = (ts > 0.0f) ? (1.0f / ts) : 0.0f;
    }

    float frequency = SHARED.waveform_frequency;
    float freq_max  = loop_rate * REGULATOR_WAVEFORM_MAX_FREQ_RATIO;
    if (!(frequency > 0.0f))
    {
        frequency = 0.0f;                  // also catches NaN
    }
    else if (frequency > freq_max)
    {
        frequency = freq_max;              // clamp rather than alias
    }

    waveform_cfg_t cfg;
    cfg.mode        = waveform_mode;
    cfg.amplitude   = SHARED.waveform_amplitude;
    cfg.offset      = SHARED.waveform_offset;
    cfg.phase_inc   = waveform_phase_inc_from_hz(frequency, loop_rate);
    cfg.phase_start = waveform_phase_from_degrees(SHARED.waveform_phase);

    waveform_publish(&m_waveform, &cfg);
}
