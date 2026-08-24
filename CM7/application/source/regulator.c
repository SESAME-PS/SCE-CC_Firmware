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

/* Boxcar length for the feedback measurement, in ADC samples. This is an
 * ANTI-ALIAS filter, not just a noise filter, and that is what sets its length.
 *
 * The output LC (4.7 uH / 33.5 uF) resonates at 12.7 kHz and is only lightly
 * damped - Q ~ 12 once real DCR and ESR are counted, and far higher on paper at
 * light load. Sampled at the 1875 Hz loop rate that resonance folds to ~1450 Hz,
 * i.e. straight into the DC-1 kHz band the loop is supposed to regulate. Whatever
 * the boxcar does not attenuate at 12.7 kHz, the loop will chase as if it were a
 * real in-band disturbance.
 *
 * Boxcar attenuation at 12.7 kHz, sampling at 7.5 kHz (sinc, so it is lumpy -
 * these are not monotonic in N):
 *     N =  4  -> -14.1 dB, group delay 0.20 ms
 *     N =  8  -> -16.5 dB, group delay 0.47 ms
 *     N = 16  -> -33.6 dB, group delay 1.00 ms
 *     N = 40  -> -32.6 dB, group delay 2.60 ms   (the previous value)
 *
 * N = 16 gets essentially all of N = 40's rejection for 40% of the delay. The
 * 1.0 ms of group delay costs ~36 degrees of phase at a 100 Hz crossover, which
 * is budgeted for in the KP/KI choice. If the assembled filter measures better
 * damped than Q ~ 12, N = 8 buys back 19 degrees. */
#define REGULATOR_ADC_AVERAGE_SAMPLES  16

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

/* Evaluates the setpoint function generator for the NEXT control-loop iteration
 * and installs the result as the controller reference. A no-op while the
 * generator is off, so CM4's static setpoint (applied by Regulator_ApplyConfig)
 * stands. The result is clamped so a mis-set amplitude or offset cannot command
 * a reference past the over-voltage interlock threshold. */
static void Regulator_AdvanceSetpoint(void)
{
    float wave_ref;
    if (waveform_next(&m_waveform, &wave_ref))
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
    // Resume the waveform from its configured starting phase rather than from
    // wherever it happened to be when regulation was last stopped.
    waveform_restart(&m_waveform);

    // Prime the first reference. The loop generates each point at the END of the
    // previous iteration, so without this its first iteration would run on a
    // leftover setpoint and the whole waveform would shift one Ts late.
    // Calling the generator from thread context is safe only here: m_enabled is
    // still 0, so Regulator_OnAdcSample() bails out and the ADC ISR cannot be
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

    float vin  = read_ADC(REGULATOR_ADC_CHANNEL_VIN,  REGULATOR_ADC_AVERAGE_SAMPLES) * REGULATOR_VIN_SCALE;
    float vout = read_ADC(REGULATOR_ADC_CHANNEL_VOUT, REGULATOR_ADC_AVERAGE_SAMPLES) * REGULATOR_VOUT_SCALE;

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

    // LAST: generate the reference for the NEXT iteration, now that the actuator
    // has been updated and the telemetry is out. Keeping the generator here rather
    // than at the top of the loop takes it out of the ADC-to-duty path; the applied
    // reference sequence is identical either way (Regulator_Enable primes the first
    // point). It MUST stay after the telemetry block above: it overwrites vout_ref,
    // and the published setpoint has to be the one that produced this iteration's
    // duty and error, not the one the next iteration will use.
    Regulator_AdvanceSetpoint();

    ISR_PROFILE_SCOPE_END(profile, ISR_PROFILE_REGULATOR);
}

void Regulator_OnAdcSample(void)
{
    if (!m_enabled)
    {
        m_sample_count = 0;
        return;
    }

    // Run one control-loop iteration every M ADC samples. M (m_active_divider) is
    // maintained by Regulator_ApplyConfig() at 100 Hz - this ISR does no FP or
    // shared-memory work, it only counts and dispatches.
    if (++m_sample_count >= m_active_divider)
    {
        m_sample_count = 0;
        Regulator_Update();
    }
}

void Regulator_ApplyConfig(void)
{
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
    // host that leaves the register at 0 gets no feedforward; CM4 seeds the
    // register to 1.0 in dsInitializeRegisters() for that reason.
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
