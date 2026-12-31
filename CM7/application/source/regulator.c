/*
 * regulator.c
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "regulator.h"

#include <stdint.h>
#include <math.h>
#include <stdbool.h>

#include "controller.h"
#include "waveform.h"
#include "signal_check.h"
#include "ADC.h"
#include "pwm.h"
#include "shared_data.h"
#include "application_config.h"
#include "isr_profile.h"

/* ---------------------------------------------------------------------------
 * Power stage configuration. These are placeholders and MUST be reviewed
 * against the real SCE2-CC buck hardware (sense-divider ratios, tuning, target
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
// ratio to get the actual DC link / output voltage. The DC link is about
// 6 V and Vout is lower, both within the AD7606's +-10V input range, so this
// assumes a direct connection (no external sense divider). TODO: set to the real ratio if one exists.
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

// Setpoint until CM4 gives one: about 40% duty at the normal DC link of about
// 6 V. Override at runtime with Regulator_SetSetpoint().
#define REGULATOR_DEFAULT_VOUT_SETPOINT (float)2.5

// Highest waveform frequency allowed, as a fraction of the control-loop rate.
// The loop samples the waveform, so anything above half the loop rate aliases;
// a quarter leaves margin and still resolves the shape. For a recognisable
// square/trapezoid edge, stay near or below a tenth of the loop rate.
#define REGULATOR_WAVEFORM_MAX_FREQ_RATIO (float)0.25

// The stop interrupt from CM4 (spec task_messages, TM4). Priority 0 and 1 are the
// PWM modulator and the ADC.
#define HSEM_STOP_MASK                 (1u << HSEM_ID_STOP)
#define STOP_IRQ_PRIORITY              2u

static buck_controller_t m_controller;
static volatile uint8_t  m_enabled = 0;

// Setpoint function generator. Its parameters are refreshed from shared memory
// by the 100 Hz housekeeping task (Regulator_ApplyConfig) and it is evaluated
// once per control-loop iteration by Regulator_AdvanceSetpoint(). While it
// is running it owns the controller setpoint; while it is off, Regulator_ApplyConfig() does.
static waveform_t m_waveform;

// Range of each reference, the setpoint and the waveform (spec ps_task, PT14).
// Written by the housekeeping task, read by the control loop - single 32-bit
// fields, same lock-free handoff as m_active_divider below. 0 until CM4 gives
// the range.
static volatile float m_ref_min = 0.0f;
static volatile float m_ref_max = 0.0f;

// ADC-sample divider state. m_active_divider (= M) is written by the 100 Hz
// housekeeping task (Regulator_ApplyConfig, thread context) and read by
// Regulator_OnAdcSample (ADC ISR) to decide when to run the loop. It is a single
// 32-bit field so the cross-context access is atomic - no lock needed. The ISR
// itself does NO floating point or shared-memory work; all of that is done in
// the housekeeping task.
static volatile uint32_t m_active_divider = REGULATION_DIVIDER_DEFAULT;
static uint32_t          m_sample_count   = 0;

// Check of the ADC readings (spec interlock_review, IR4). Regulator_OnTick()
// (tick interrupt) writes these; the main loop reads them.
// Shortest time with no new reading that means "stopped", in ticks (ms). At
// the default 7.5 kHz it is 15 readings.
#define REGULATOR_ADC_TIMEOUT_MIN_MS   2u
// At a low ADC rate: this number of sample periods.
#define REGULATOR_ADC_TIMEOUT_PERIODS  4u
static uint32_t          m_seen_count;                      // live_count at the last change
static uint32_t          m_idle_ticks;                      // ticks since the last change
static volatile uint8_t  m_readings_ok = 0;                 // readings arrive
static volatile uint32_t m_adc_timeout_ms = REGULATOR_ADC_TIMEOUT_MIN_MS;

// Check of the CM4 heartbeat (spec interlock_review, IR8), as above.
static uint32_t          m_cm4_beat;                        // cm4_heartbeat at the last change
static uint32_t          m_cm4_idle_ticks;                  // ticks since the last change
static volatile uint8_t  m_cm4_ok = 0;                      // the Supervisor of CM4 runs

// Check of the V_PS and DC link signals (spec ps_task, PT3): the ADC interrupt
// adds the samples, the tick interrupt compares.
static signal_check_t    m_signal_check;

// The newest loop values, for the ADC store. Used only in the ADC ISR.
static loop_values_t     m_loop;

// Source of the reference in force (ROW_REF_SOURCE_*): 0 = the static setpoint,
// else the waveform shape. Set together with the reference.
static uint32_t          m_ref_source;

/* Turns on the stop interrupt. The 100 Hz check in Regulator_FollowEnable() stays
 * as the backup. */
static void Regulator_InitStopInterrupt(void)
{
    __HAL_RCC_HSEM_CLK_ENABLE();
    HSEM->C1ICR = HSEM_STOP_MASK;
    HSEM->C1IER |= HSEM_STOP_MASK;
    // Below the ADC interrupts: it must not delay a control loop iteration.
    HAL_NVIC_SetPriority(HSEM1_IRQn, STOP_IRQ_PRIORITY, 0u);
    HAL_NVIC_EnableIRQ(HSEM1_IRQn);
}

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
    m_ref_min = 0.0f;
    m_ref_max = 0.0f;

    m_active_divider = REGULATION_DIVIDER_DEFAULT;
    m_sample_count   = 0;
    m_enabled        = 0;
    Regulator_InitStopInterrupt();
}

/* The reference in its permitted range. A value that is not a number gives the
 * minimum. The maximum is last: it wins if the range is wrong (min > max). */
static float Regulator_LimitReference(float vout_ref)
{
    return fminf(m_ref_max, fmaxf(vout_ref, m_ref_min));
}

void Regulator_SetSetpoint(float vout_setpoint)
{
    controller_set_setpoint(&m_controller, Regulator_LimitReference(vout_setpoint));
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
 * a reference outside the permitted range. */
static void Regulator_AdvanceSetpoint(void)
{
    float wave_ref;
    m_ref_source = waveform_next(&m_waveform, &wave_ref);
    if (m_ref_source != 0u)
    {
        Regulator_SetSetpoint(wave_ref);
    }
}

/* Stops the loop and the outputs from the tick interrupt, and tells CM4 why. */
static void Regulator_StopFromTick(volatile uint32_t *reason)
{
    if (m_enabled)
    {
        m_enabled = 0u;
        PWM_DisableOutputsFromIsr();
        *reason = 1u;
        SHARED.regulator_status = 0u;
    }
}

/* CM4 checks all limits and gives the stop command. If its Supervisor stops,
 * nothing protects the output: stop it here. */
static void Regulator_CheckCm4(void)
{
    const uint32_t beat = SHARED.cm4_heartbeat;

    if (beat != m_cm4_beat)
    {
        m_cm4_beat       = beat;
        m_cm4_idle_ticks = 0u;
        m_cm4_ok         = 1u;
    }
    else if (m_cm4_idle_ticks < SHARED_HEARTBEAT_TIMEOUT_MS)
    {
        m_cm4_idle_ticks++;
    }
    else
    {
        m_cm4_ok = 0u;
        Regulator_StopFromTick(&SHARED.cm4_lost);
    }
}

/* A lost V_PS or DC link signal (spec ps_task, PT3). CM4 gives the tolerance; it
 * gives 0 if the operator disabled the interlock. */
static void Regulator_CheckSignals(void)
{
    // CM4 can turn the outputs off directly (IR8). V_PS then falls, but no signal
    // is lost.
    const bool outputs_on = (HRTIM1->sCommonRegs.OENR & (HRTIM_OENR_TA1OEN | HRTIM_OENR_TA2OEN)) != 0u;

    if (signal_check_tick(&m_signal_check, (m_enabled != 0u) && outputs_on, SHARED.signal_tolerance))
    {
        Regulator_StopFromTick(&SHARED.signal_mismatch);
    }
}

void Regulator_OnTick(void)
{
    Regulator_CheckCm4();
    Regulator_CheckSignals();

    // CM7 writes live_count in the ADC interrupt, for each complete reading.
    const uint32_t count = ADC_STORE.ctrl.live_count;

    if (count != m_seen_count)
    {
        m_seen_count  = count;
        m_idle_ticks  = 0u;
        m_readings_ok = 1u;
        return;
    }

    // The first tick after a reading can come just after it: count one more.
    if (m_idle_ticks <= m_adc_timeout_ms)
    {
        m_idle_ticks++;
        return;
    }

    // No readings: the duty would stay at its last value with no feedback.
    m_readings_ok = 0u;
    Regulator_StopFromTick(&SHARED.adc_readings_lost);
}

void Regulator_Enable(void)
{
    // Never switch the outputs without feedback. CM4 sees the reason and sets
    // the interlock.
    if (!m_readings_ok)
    {
        SHARED.adc_readings_lost = 1u;
        return;
    }
    // Never start without the Supervisor of CM4.
    if (!m_cm4_ok)
    {
        SHARED.cm4_lost = 1u;
        return;
    }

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

    // An interrupt can stop the loop between the two steps above. The stop
    // interrupt does nothing before the first step, so read the command again: a
    // stop that came during this start wins.
    if (!m_enabled || (SHARED.regulator_enable == 0u))
    {
        m_enabled = 0;
        PWM_DisableOutputsFromIsr();
    }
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

/* CM4 released HSEM_ID_STOP. A start is not done here: it resets the controller
 * and the filters, and that is work for the main loop. */
void HSEM1_IRQHandler(void)
{
    // Clear first: the next stop makes a new interrupt.
    HSEM->C1ICR = HSEM_STOP_MASK;
    __DSB();

    // Do not read the command here. CM4 can already have a new start after this
    // stop: the loop stops now, and the main loop starts it again.
    if (m_enabled)
    {
        m_enabled = 0u;
        PWM_DisableOutputsFromIsr();
        SHARED.regulator_status = 0u;
    }
}

void Regulator_FollowEnable(void)
{
    const int wanted = (SHARED.regulator_enable != 0u);

    if (!wanted)
    {
        // CM4 took the request back: the next request is a new start.
        SHARED.adc_readings_lost = 0u;
        SHARED.cm4_lost          = 0u;
        SHARED.signal_mismatch   = 0u;
    }

    // After lost readings, a stop of CM4 or a lost signal the loop stays off,
    // also when the cause is gone.
    if (wanted && !Regulator_IsEnabled() &&
        (SHARED.adc_readings_lost == 0u) && (SHARED.cm4_lost == 0u) &&
        (SHARED.signal_mismatch == 0u))
    {
        Regulator_Enable();
    }
    else if (!wanted && Regulator_IsEnabled())
    {
        Regulator_Disable();
    }

    SHARED.regulator_status = Regulator_IsEnabled() ? 1u : 0u;
    // An interrupt can stop the loop between the read and the write above.
    if (!Regulator_IsEnabled())
    {
        SHARED.regulator_status = 0u;
    }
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

    // Regulator_OnAdcSample() measured vin and vout for this ADC sample.
    const float duty = controller_update(&m_controller, m_loop.vin, m_loop.vout);

    PWM1_SetDutyCycle(duty);

    // Regulator_ValuesUpdate() publishes it, together with the other loop values.
    m_loop.duty = duty;

    ISR_PROFILE_SCOPE_END(profile, g_prof_regulator);
}

/* Publishes the values of this ADC sample: to CM4 (SHARED, each field is one
 * 32-bit store, so no lock is necessary) and to m_loop for the ADC store row.
 * Runs for each sample, after the loop. regulation_sample: this is the M-th
 * sample, on which the loop runs when it is on. */
static void Regulator_ValuesUpdate(bool regulation_sample)
{
    // Each sample, loop on or off: the operator and the interlocks of CM4 use
    // these measurements in all states (spec interlock_review, IR5).
    SHARED.vin_measured  = m_loop.vin;
    SHARED.vout_measured = m_loop.vout;
    m_loop.flags &= ~ROW_FLAG_REGULATION;

    // The loop values change only on a regulation sample.
    if (!regulation_sample)
    {
        return;
    }

    if (!m_enabled)
    {
        // Loop off: the loop terms and the flags are 0.
        m_loop = (loop_values_t){ .vin = m_loop.vin, .vout = m_loop.vout };
        return;
    }

    // vout_ref: the reference of this iteration, the waveform output while the
    // generator runs, else the static setpoint of CM4.
    m_loop.vout_ref     = m_controller.vout_ref;
    m_loop.proportional = m_controller.proportional;
    m_loop.integrator   = m_controller.integrator;
    m_loop.feedforward  = m_controller.feedforward;
    m_loop.flags        = ROW_FLAG_REGULATION | ROW_FLAG_LOOP_ON
                        | ((m_loop.duty <= m_controller.duty_min) ? ROW_FLAG_DUTY_MIN : 0u)
                        | ((m_loop.duty >= m_controller.duty_max) ? ROW_FLAG_DUTY_MAX : 0u)
                        | (m_ref_source << ROW_REF_SOURCE_SHIFT);

    SHARED.duty_applied         = m_loop.duty;
    SHARED.error                = m_controller.error;
    SHARED.feedforward          = m_loop.feedforward;
    SHARED.proportional         = m_loop.proportional;
    SHARED.integrator           = m_loop.integrator;
    SHARED.vout_setpoint_active = m_loop.vout_ref;

    // How many PWM periods the modulator missed since the loop was enabled. Zero
    // is the expected value and the only reassuring one - see pwm.h.
    SHARED.modulator_underruns = PWM_CheckModulatorProgress(m_active_divider);
}

void Regulator_OnAdcSample(volatile loop_values_t *out)
{
    // The filtered measurements of this sample. The only place that reads them:
    // the loop and Regulator_ValuesUpdate() use m_loop.
    m_loop.vin  = read_ADC(REGULATOR_ADC_CHANNEL_VIN)  * REGULATOR_VIN_SCALE;
    m_loop.vout = read_ADC(REGULATOR_ADC_CHANNEL_VOUT) * REGULATOR_VOUT_SCALE;

    // One control-loop iteration every M ADC samples. M (m_active_divider) is
    // maintained by Regulator_ApplyConfig() at 100 Hz.
    const bool regulation_sample = (++m_sample_count >= m_active_divider);
    if (regulation_sample)
    {
        m_sample_count = 0;
        Regulator_Update();     // does nothing while the loop is off
    }

    Regulator_ValuesUpdate(regulation_sample);

    // Compare V_PS with the duty of this sample. ROW_FLAG_LOOP_ON: the duty is
    // valid from the first iteration of the loop. The interrupt of a regulation
    // sample is the longest one: keep its values for the next interrupt. With
    // M = 1 each sample is a regulation sample, so there is no later one.
    const bool loop_on = (m_enabled != 0u) && ((m_loop.flags & ROW_FLAG_LOOP_ON) != 0u);
    if (loop_on && regulation_sample && (m_active_divider > 1u))
    {
        signal_check_hold(&m_signal_check, m_loop.duty * m_loop.vin, m_loop.vout);
    }
    else
    {
        signal_check_sample(&m_signal_check, loop_on, ADC_FilterCorner(),
                            m_loop.duty * m_loop.vin, m_loop.vout);
    }

    // LAST: the reference for the NEXT iteration. It must stay after
    // Regulator_ValuesUpdate(), because it overwrites vout_ref and its source,
    // and the published reference must be the one of this iteration. It is also
    // out of the ADC-to-duty path here (Regulator_Enable primes the first point).
    if (regulation_sample && m_enabled)
    {
        Regulator_AdvanceSetpoint();
    }

    *out = m_loop;
}

void Regulator_ApplyConfig(void)
{
    // ADC gain and offset from CM4 into the DTCM copy that read_ADC() uses.
    ADC_RefreshCalibration();

    // The range of the reference. Before the setpoint, so that a new range is
    // in force for it in this pass.
    m_ref_min = SHARED.vout_setpoint_min;
    m_ref_max = SHARED.vout_setpoint_max;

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
        Regulator_SetSetpoint(SHARED.vout_setpoint);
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

    // How long the ADC readings can stop before the loop stops: the minimum,
    // or some sample periods at a low ADC rate.
    uint32_t timeout_ms = REGULATOR_ADC_TIMEOUT_MIN_MS;
    if (adc_rate > 0.0f)
    {
        const uint32_t periods_ms =
            (uint32_t)((float)REGULATOR_ADC_TIMEOUT_PERIODS * 1000.0f / adc_rate) + 1u;
        if (periods_ms > timeout_ms)
        {
            timeout_ms = periods_ms;
        }
    }
    m_adc_timeout_ms = timeout_ms;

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
