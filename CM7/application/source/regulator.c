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

// rate Regulator_Update() is expected to be called at.
// TODO: currently matches the ~5ms HAL_Delay() main-loop example in main.c;
// replace with real timer/ISR-driven timing (and update this to match) before
// using this for production closed-loop regulation.
#define REGULATOR_UPDATE_FREQUENCY_HZ  (float)200.0
#define REGULATOR_UPDATE_PERIOD_S      (1.0f / REGULATOR_UPDATE_FREQUENCY_HZ)

// PI tuning, used as the initial gains on Regulator_Init(); override at
// runtime with Regulator_SetGains(). TODO: tune against the real power stage
#define REGULATOR_KP                   (float)0.01
#define REGULATOR_KI                   (float)0.5

// 5V DC link -> 2.5V output, i.e. a nominal 50% duty cycle. Override at
// runtime with Regulator_SetSetpoint().
#define REGULATOR_DEFAULT_VOUT_SETPOINT (float)2.5

static buck_controller_t m_controller;
static volatile uint8_t  m_enabled = 0;

void Regulator_Init(void)
{
    controller_init(&m_controller,
                     REGULATOR_KP,
                     REGULATOR_KI,
                     REGULATOR_UPDATE_PERIOD_S,
                     REGULATOR_DUTY_MIN,
                     REGULATOR_DUTY_MAX);

    controller_set_setpoint(&m_controller, REGULATOR_DEFAULT_VOUT_SETPOINT);

    m_enabled = 0;
}

void Regulator_SetSetpoint(float vout_setpoint)
{
    controller_set_setpoint(&m_controller, vout_setpoint);
}

void Regulator_SetGains(float kp, float ki)
{
    controller_set_gains(&m_controller, kp, ki);
}

void Regulator_Enable(void)
{
    controller_reset(&m_controller);
    m_enabled = 1;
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
