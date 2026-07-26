/*
 * regulator.c
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "regulator.h"

#include <stdint.h>

#include "controller.h"
#include "ADC.h"
#include "pwm.h"
#include "shared_data.h"
#include "application_config.h"

/* ---------------------------------------------------------------------------
 * Power stage configuration. These are placeholders and MUST be reviewed
 * against the real SCE-CC buck hardware (sense-divider ratios, tuning, target
 * voltage, loop rate) before this is used to regulate a real power supply.
 * ---------------------------------------------------------------------------*/

// ADC channels (see ADC.h/application_config.h): DC link on ADC0, output on ADC1
#define REGULATOR_ADC_CHANNEL_VIN      0
#define REGULATOR_ADC_CHANNEL_VOUT     1
#define REGULATOR_ADC_AVERAGE_SAMPLES  4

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
    ((float)REGULATION_DIVIDER_DEFAULT * (float)ADC_PWM_DIVIDER_N_DEFAULT / PWM_FREQUENCY_HZ_DEFAULT)

// PI tuning, used as the initial gains on Regulator_Init(); override at
// runtime with Regulator_SetGains(). TODO: tune against the real power stage
#define REGULATOR_KP                   (float)0.01
#define REGULATOR_KI                   (float)0.5

// 5V DC link -> 2.5V output, i.e. a nominal 50% duty cycle. Override at
// runtime with Regulator_SetSetpoint().
#define REGULATOR_DEFAULT_VOUT_SETPOINT (float)2.5

static buck_controller_t m_controller;
static volatile uint8_t  m_enabled = 0;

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
                     REGULATOR_DEFAULT_TS_S,
                     REGULATOR_DUTY_MIN,
                     REGULATOR_DUTY_MAX);

    controller_set_setpoint(&m_controller, REGULATOR_DEFAULT_VOUT_SETPOINT);

    m_active_divider = REGULATION_DIVIDER_DEFAULT;
    m_sample_count   = 0;
    m_enabled        = 0;
}

void Regulator_SetSetpoint(float vout_setpoint)
{
    controller_set_setpoint(&m_controller, vout_setpoint);
}

void Regulator_SetGains(float kp, float ki)
{
    controller_set_gains(&m_controller, kp, ki);
}

void Regulator_SetPeriod(float ts)
{
    controller_set_ts(&m_controller, ts);
}

void Regulator_Enable(void)
{
    controller_reset(&m_controller);
    m_sample_count = 0;
    m_enabled      = 1;
}

void Regulator_Disable(void)
{
    m_enabled = 0;
}

void Regulator_Update(void)
{
    if (!m_enabled)
    {
        return;
    }

    float vin  = read_ADC(REGULATOR_ADC_CHANNEL_VIN,  REGULATOR_ADC_AVERAGE_SAMPLES*10) * REGULATOR_VIN_SCALE;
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
    // Setpoint and PI gains commanded by CM4 over shared memory.
    controller_set_setpoint(&m_controller, SHARED.vout_setpoint);
    controller_set_gains(&m_controller, SHARED.kp, SHARED.ki);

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
}
