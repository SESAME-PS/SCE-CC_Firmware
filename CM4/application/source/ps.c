/*
 * ps.c
 *
 * The PS task: what does the power supply do, and is it safe? (spec ps_task)
 * At 100 Hz it reads the values of CM7, compares them with the limits of the
 * operator, and gives the result to the other tasks:
 *
 *   PS_STATE    NOT_READY  the loop is off, and a start is not permitted
 *               READY      the loop is off, and the power supply can start
 *               ON         the voltage loop runs
 *               FAULT      a measured value was outside a limit; it stays
 *                          until the operator Reset
 *   PS_STATUS   the details, as bits (PS_STATUS_* in apptypes.h)
 *
 * It also is the link to CM7: it copies the values to the registers, gives the
 * settings, and starts and stops the loop. A fault stops the loop in the same
 * poll. The Supervisor sets the interlock for each fault (PT9), and stops the
 * loop for its own interlocks.
 *
 * The timer task sends the poll to this task before the poll to the Supervisor.
 * Both have the same priority, so the PS task runs first in each period. CM7
 * gets a heartbeat only if both polls finished (PT11).
 *
 * Created: 6/13/2021 10:25:44 AM
 *  Author: Sofian.jafar
 */

#include "ps.h"

#include <math.h>

/* app includes. */
#include "application_config.h"
#include "timebase_config.h"

#include "ADC.h"
#include "adc_cal.h"
#include "crash_record.h"
#include "dsParameters.h"
#include "dsRegisters.h"
#include "event_history.h"
#include "shared_data.h"
#include "stm32h7xx_hal.h"
#include "supervisor.h"
#include "value_check.h"

// Task handle
TaskHandle_t    xCreatedPsTask;

// ADC channels of the voltage loop (REGULATOR_ADC_CHANNEL_* on CM7)
#define PS_CHANNEL_DC_LINK      0u
#define PS_CHANNEL_V_PS         1u

// Polls in sequence before LIMITED: a setpoint step is not a limit
#define PS_LIMITED_POLLS        2u
#define PS_POLL_S               0.01f

/* Fault bits of PS_STATUS since the last operator Reset. */
static volatile uint32_t m_faults = 0u;
/* The operator Reset: the next poll clears m_faults. A flag, because a message can
 * be lost when the poll message comes at the same time. */
static volatile bool m_reset_request = false;
/* Finished polls, for the heartbeat of the Supervisor. */
static volatile uint32_t m_poll_count = 0u;
/* The loop started and did not reach the setpoint yet. */
static bool     m_starting      = false;
static bool     m_loop_was_on   = false;
/* Polls in sequence in which the loop did not follow the setpoint. */
static uint32_t m_not_following = 0u;

/*
 * The task handling the PS
 */
static void prvPSTask( void *pvParameters );

/* A limit of 0 (or below) is off. A comparison with NaN is false. */
static bool above(float value, float limit)
{
    return (limit > 0.0f) && (value > limit);
}

static bool below(float value, float limit)
{
    return (limit > 0.0f) && (value < limit);
}

bool ps_input_valid(uint32_t ch)
{
    return (REGS.byName.MACHINE_STATE == machine_state_ON) ||
           (!adc_cal_is_running() && ((REGS.byName.ADC_INPUT_SETTLING & (1uL << ch)) == 0u));
}

/* One fault: its bit if the condition is true and the operator did not disable
 * the interlock. */
static uint32_t fault_if(bool condition, uint32_t interlock, uint32_t bit)
{
    return (condition && ((PARS.byName.INTERLOCKS_MASK & interlock) != 0u)) ? bit : 0u;
}

/* The limits. The over-voltage and the over-current checks are for both directions
 * (PT18). The low limit of the DC link counts only in ON, because the supply can be
 * off in the other states (IR7). A comparison with a value that is not a number is
 * always false, so it has its own check. */
static uint32_t find_faults(float v_ps, float dc_link, float i_ps)
{
    const bool dc_valid = ps_input_valid(PS_CHANNEL_DC_LINK);
    uint32_t faults = 0u;

    faults |= fault_if(ps_input_valid(PS_CHANNEL_V_PS) && (fabsf(v_ps) > PARS.byName.V_PS_INTERLOCK_VAL),
                       V_PS_INTERLOCK_BIT, PS_STATUS_FAULT_V_PS_BIT);
    faults |= fault_if(ps_input_valid(PARS.byName.I_PS_ADC_CH) && (fabsf(i_ps) > PARS.byName.I_PS_INTERLOCK_VAL),
                       I_PS_INTERLOCK_BIT, PS_STATUS_FAULT_I_PS_BIT);
    faults |= fault_if(!isfinite(v_ps) || !isfinite(dc_link) || !isfinite(i_ps),
                       MEAS_INVALID_INTERLOCK_BIT, PS_STATUS_FAULT_INVALID_BIT);
    faults |= fault_if((REGS.byName.MACHINE_STATE == machine_state_ON) &&
                       below(dc_link, PARS.byName.DC_LINK_LOW_INTERLOCK_VAL),
                       DC_LINK_LOW_INTERLOCK_BIT, PS_STATUS_FAULT_DC_LOW_BIT);
    faults |= fault_if(dc_valid && above(dc_link, PARS.byName.DC_LINK_HIGH_INTERLOCK_VAL),
                       DC_LINK_HIGH_INTERLOCK_BIT, PS_STATUS_FAULT_DC_HIGH_BIT);
    // CM7 finds a lost signal itself, because CM4 is too slow for it.
    faults |= fault_if(SHARED.signal_mismatch != 0u, SIGNAL_INTERLOCK_BIT, PS_STATUS_FAULT_SIGNAL_BIT);
    return faults;
}

/*
 * Copy the CM7 regulator telemetry from shared memory into the datastream
 * registers for monitoring. Each field is a single 32-bit read from shared
 * SRAM - no lock needed (see shared_data.h).
 */
static void read_cm7_values(void)
{
    REGS.byName.V_PS_MEAS       = SHARED.vout_measured;
    REGS.byName.V_DC_LINK       = SHARED.vin_measured;
    REGS.byName.PWM_DUTY        = SHARED.duty_applied;
    REGS.byName.ERROR           = SHARED.error;
    REGS.byName.PI_FEEDFORWARD  = SHARED.feedforward;
    REGS.byName.PI_PROPORTIONAL = SHARED.proportional;
    REGS.byName.PI_INTEGRAL     = SHARED.integrator;

    // Reference the loop is actually tracking: the waveform generator output
    // while a waveform is selected, otherwise V_PS_SETPOINT.
    REGS.byName.ACTIVE_SETPOINT = SHARED.vout_setpoint_active;

    // Actual HRTIM frequencies CM7 computed from the boot config (constant after
    // startup - CM7 publishes them once in HRTIM_ApplyBootConfig).
    REGS.byName.PWM_FREQUENCY        = SHARED.pwm_frequency;
    REGS.byName.ADC_FREQUENCY        = SHARED.adc_frequency;
    REGS.byName.REGULATION_FREQUENCY = SHARED.regulation_frequency;

    // PWM periods the duty modulator did not get to service since the regulator
    // was enabled. Expected to sit at zero; a value that grows means something on
    // CM7 is starving the modulator, which shows up as lost duty resolution and
    // nothing else. See CM7/application/header/pwm.h.
    REGS.byName.MODULATOR_UNDERRUNS = SHARED.modulator_underruns;

    // The feedback anti-alias filter corner CM7 actually applied, in Hz. The
    // operator's request in FEEDBACK_FILTER_DIVIDER is snapped to a table entry,
    // so this is the only place the result of that snap is visible.
    REGS.byName.FEEDBACK_FILTER_FREQUENCY = SHARED.feedback_filter_frequency;

    // AD7606C configuration result. BUSY while a reconfigure CM4 requested has
    // not been acted on yet; otherwise whatever CM7 last published.
    REGS.byName.ADC_CONFIG_STATUS = (SHARED.adc_config_request != SHARED.adc_config_handled)
                                    ? (uint32_t)ad7606c_status_BUSY
                                    : SHARED.adc_config_status;
    REGS.byName.ADC_CONFIG_DETAIL = SHARED.adc_config_detail;
    REGS.byName.ADC_ID            = SHARED.adc_id;
    REGS.byName.ADC_CHIP_STATUS   = SHARED.adc_status_reg;
    REGS.byName.ADC_DIAG_ERR      = SHARED.adc_digital_diag_err;
    REGS.byName.ADC_OPEN_DETECTED = SHARED.adc_open_detected;
    REGS.byName.ADC_OV_ERR        = SHARED.adc_ov_err;
    REGS.byName.ADC_UV_ERR        = SHARED.adc_uv_err;
    for (uint32_t ch = 0; ch < SHARED_ADC_CHANNELS; ch++)
    {
        REGS.byName.ADC_RANGE_APPLIED[ch] = SHARED.adc_range_applied[ch];
    }
    REGS.byName.ADC_CONFIG_COUNT  = SHARED.adc_config_count;
}

/*
 * Push the operator-set output-voltage setpoint, PI/feedforward gains and
 * setpoint-waveform parameters from the datastream registers out to CM7's
 * regulator via shared memory. Single 32-bit stores; CM4 is the only writer of
 * these shared fields (KD is a placeholder, not used yet).
 *
 * The waveform itself is generated on CM7, at the control-loop rate - this poll
 * only runs at 100 Hz, so it carries parameters, never samples. While
 * WAVEFORM_MODE is non-zero CM7 ignores vout_setpoint and follows the waveform.
 *
 * Note: regulation_divider is initialized at boot from PARS.byName.REGULATION_FREQ_DIVIDER
 * in CM4/Core/Src/main.c and is not re-written after that.
 */
static void write_cm7_settings(void)
{
    SHARED.vout_setpoint      = REGS.byName.V_PS_SETPOINT;
    SHARED.kp                 = PARS.byName.KP;
    SHARED.ki                 = PARS.byName.KI;

    // Gains, interlock limits and the filter divider come straight from the
    // parameters, so a parameter write or a Load is in force within 10 ms.
    // Scales CM7's feedforward duty term (1 = full Vout_ref/Vin, 0 = pure PI).
    // CM7 clamps it to [0, 2].
    SHARED.feedforward_gain   = PARS.byName.FEEDFORWARD_GAIN;

    SHARED.waveform_mode      = REGS.byName.WAVEFORM_MODE;
    SHARED.waveform_amplitude = REGS.byName.WAVEFORM_AMPLITUDE;
    SHARED.waveform_offset    = REGS.byName.WAVEFORM_OFFSET;
    SHARED.waveform_frequency = REGS.byName.WAVEFORM_FREQUENCY;
    SHARED.waveform_phase     = REGS.byName.WAVEFORM_PHASE;

    // The range that CM7 applies to each reference, the setpoint and the
    // waveform (spec ps_task, PT14).
    SHARED.vout_setpoint_max  = PARS.byName.V_PS_SETPOINT_MAX;
    SHARED.vout_setpoint_min  = PARS.byName.V_PS_SETPOINT_MIN;

    // The check for a lost V_PS or DC link signal on CM7. Off if the operator
    // disabled its interlock, because CM7 must not stop with no reason shown.
    SHARED.signal_tolerance   = ((PARS.byName.INTERLOCKS_MASK & SIGNAL_INTERLOCK_BIT) != 0u)
                                    ? PARS.byName.V_PS_SIGNAL_TOLERANCE : 0.0f;

    // Feedback anti-alias filter corner, as a divisor of the ADC sample rate.
    // Zero means automatic; anything else is the operator overriding it. CM7
    // validates and snaps it, applies it only at points where the ADC
    // interrupt is not mid-sample, and reports the result in
    // FEEDBACK_FILTER_FREQUENCY.
    SHARED.feedback_filter_divisor = PARS.byName.FEEDBACK_FILTER_DIVIDER;

    // Firmware ADC offset/gain calibration for CM7's control-loop measurements,
    // straight from the ADC_OFFSET / ADC_GAIN parameters - there are no
    // registers for them. Seeded at boot in main() before the cores handshake -
    // see shared_data.h for why that matters - and refreshed here so an edit or
    // a firmware calibration (command 11) takes effect without a reboot. CM7
    // has no access to PARS, which is the whole reason these travel through
    // shared memory.
    for (uint32_t i = 0; i < SHARED_ADC_CHANNELS; i++)
    {
        SHARED.adc_offset[i] = PARS.byName.ADC_OFFSET[i];
        SHARED.adc_gain[i]   = PARS.byName.ADC_GAIN[i];
    }
}

/* Starts and stops the voltage loop. CM7 follows this at its 100 Hz housekeeping and
 * reports what it did in regulator_status. The loop runs only in the machine state
 * ON (spec machine_task, MT3), never while a calibration has the inputs on the
 * calibration source, and never with a fault or an interlock. */
static void command_loop(void)
{
    // The Supervisor can stop the loop too. With no lock, this task can write an
    // old "on" over its stop.
    taskENTER_CRITICAL();
    SHARED.regulator_enable = ((REGS.byName.MACHINE_STATE == machine_state_ON) && !adc_cal_is_running() &&
                               (m_faults == 0u) && supervisor_permits_loop()) ? 1u : 0u;
    taskEXIT_CRITICAL();
}

void ps_stop_loop(void)
{
    SHARED.regulator_enable = 0u;
}

uint32_t ps_faults(void)
{
    return m_faults;
}

void ps_reset_faults(void)
{
    m_reset_request = true;
}

uint32_t ps_poll_count(void)
{
    return m_poll_count;
}

/* The electrical warnings (IR7). A low DC link is normal while the supply is off.
 * Set only: the operator Reset clears them. */
static void check_warnings(float dc_link)
{
    // The range was changed and the live setpoint is now outside it: CM7 uses
    // the limit (PT15).
    if (!value_check_setpoint(REGS.byName.V_PS_SETPOINT))
    {
        setAlarm(event_WARNING, SETPOINT_LIMITED_WARNING_BIT);
    }
    if ((REGS.byName.MACHINE_STATE == machine_state_ON) && below(dc_link, PARS.byName.DC_LINK_LOW_WARNING_VAL))
    {
        setAlarm(event_WARNING, DC_LINK_LOW_WARNING_BIT);
    }
    if (ps_input_valid(PS_CHANNEL_DC_LINK) && above(dc_link, PARS.byName.DC_LINK_HIGH_WARNING_VAL))
    {
        setAlarm(event_WARNING, DC_LINK_HIGH_WARNING_BIT);
    }
}

/* Does the loop follow its setpoint? Returns the bits of PS_STATUS, and sets the
 * warning when the loop cannot follow for the time V_PS_LIMITED_TIME (PT7). */
static uint32_t judge_regulation(void)
{
    // What the loop of CM7 does. It can be one housekeeping pass behind the
    // machine state, and it pauses during a change of the ADC setup.
    if (SHARED.regulator_status == 0u)
    {
        // CM7 keeps the last loop values: do not use them.
        m_loop_was_on   = false;
        m_starting      = false;
        m_not_following = 0u;
        return 0u;
    }
    if (!m_loop_was_on)
    {
        m_loop_was_on   = true;
        m_starting      = true;
        m_not_following = 0u;
    }

    const float duty   = SHARED.duty_applied;
    uint32_t    status = PS_STATUS_LOOP_ON_BIT;

    if (duty <= PWM_DUTY_MIN)
    {
        status |= PS_STATUS_DUTY_MIN_BIT;
    }
    if (duty >= PWM_DUTY_MAX)
    {
        status |= PS_STATUS_DUTY_MAX_BIT;
    }

    if (SHARED.waveform_mode != 0u)
    {
        // One sample in 10 ms of a quick waveform does not show if the loop
        // follows it: no judgement.
        m_starting      = false;
        m_not_following = 0u;
        return status | PS_STATUS_WAVEFORM_BIT;
    }

    // An error that is not a number is not "at the setpoint". An error limit of
    // 0 is off: then only the duty limits count.
    const float limit = PARS.byName.V_PS_ERROR_LIMIT;
    const bool  near  = !(limit > 0.0f) || (fabsf(SHARED.error) <= limit);
    const bool  follows = near && ((status & (PS_STATUS_DUTY_MIN_BIT | PS_STATUS_DUTY_MAX_BIT)) == 0u);

    if (follows)
    {
        m_starting      = false;
        m_not_following = 0u;
        return status | PS_STATUS_AT_SETPOINT_BIT;
    }

    if (m_not_following < UINT32_MAX)
    {
        m_not_following++;
    }

    const float time = PARS.byName.V_PS_LIMITED_TIME;
    if (above((float)m_not_following * PS_POLL_S, time))
    {
        // Too long, also for a start. Set only: the operator Reset clears it.
        m_starting = false;
        setAlarm(event_WARNING, PS_LIMITED_WARNING_BIT);
    }
    if (m_starting)
    {
        status |= PS_STATUS_STARTING_BIT;
    }
    else if (m_not_following >= PS_LIMITED_POLLS)
    {
        status |= PS_STATUS_LIMITED_BIT;
    }
    return status;
}

static void ps_poll(void)
{
    // Pick up a new per-channel scale if CM7 reconfigured the ADC.
    ADC_RefreshScaling();
    for (uint32_t i = 0; i < ADC_CHANNELS; i++)
    {
        REGS.byName.ADC[i] = read_ADC(i, 1);
    }
    read_cm7_values();
    // The current comes from the channel that the user selected (IR6).
    REGS.byName.I_PS_MEAS = read_I_ps();

    const float v_ps    = REGS.byName.V_PS_MEAS;
    const float dc_link = REGS.byName.V_DC_LINK;
    const float i_ps    = REGS.byName.I_PS_MEAS;

    // First the faults and the command to CM7: nothing must delay a stop.
    if (m_reset_request)
    {
        m_reset_request = false;
        m_faults        = 0u;
    }
    m_faults |= find_faults(v_ps, dc_link, i_ps);
    command_loop();
    write_cm7_settings();
    check_warnings(dc_link);

    uint32_t status = judge_regulation();

    // The Supervisor enabled the HRTIM clock of this core before the first poll.
    if ((HRTIM1->sCommonRegs.OENR & (HRTIM_OENR_TA1OEN | HRTIM_OENR_TA2OEN)) != 0u)
    {
        status |= PS_STATUS_OUTPUTS_ON_BIT;
    }

    // Can the measurements be used for a start?
    const bool valid = ADC_readings_ok() && isfinite(v_ps) && isfinite(dc_link) && isfinite(i_ps) &&
                       ps_input_valid(PS_CHANNEL_V_PS) && ps_input_valid(PS_CHANNEL_DC_LINK);
    if (valid)
    {
        status |= PS_STATUS_MEAS_VALID_BIT;
    }

    // The low limit is off if the operator disabled its interlock.
    const bool dc_low = below(dc_link, PARS.byName.DC_LINK_LOW_INTERLOCK_VAL) &&
                        ((PARS.byName.INTERLOCKS_MASK & DC_LINK_LOW_INTERLOCK_BIT) != 0u);
    if (dc_low)
    {
        status |= PS_STATUS_DC_LINK_LOW_BIT;
    }

    ps_state_t state;
    if (m_faults != 0u)
    {
        state = ps_state_FAULT;
    }
    else if ((status & PS_STATUS_LOOP_ON_BIT) != 0u)
    {
        state = ps_state_ON;
    }
    else
    {
        state = (valid && !dc_low) ? ps_state_READY : ps_state_NOT_READY;
    }

    // The details first, so a client that sees a new state finds its reason.
    REGS.byName.PS_STATUS = status | m_faults;
    REGS.byName.PS_STATE  = state;
    m_poll_count++;
}

void task_app_ps_create(void)
{
    /* Create the task that handles the PS. */
    if (xTaskCreate(prvPSTask, PS_TASK_NAME, PS_TASK_STACK_SIZE, NULL, PS_TASK_PRIORITY, &xCreatedPsTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

static void prvPSTask( void *pvParameters )
{
    /* this is to get around compiler complaining about improper type of variable
     * complain from xTaskNotifyWait */
    union {
    uint32_t        xReceived_message;
    ps_message_t    Received_message;
    } message;

    ( void ) pvParameters;

    for( ;; )
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        switch (message.Received_message)
        {
            case ps_message_POLL:
                ps_poll();
                break;
            default:
                break;
        }
    }
}
/*-----------------------------------------------------------*/

ps_state_t get_ps_state(void)
{
    return REGS.byName.PS_STATE;
}

const char * get_ps_state_string(void)
{
    return ps_state_name(REGS.byName.PS_STATE);
}

const char * ps_state_name(uint32_t state)
{
    switch (state)
    {
        case ps_state_NOT_READY:
            return "NOT READY";
        case ps_state_READY:
            return "READY";
        case ps_state_ON:
            return "ON";
        case ps_state_FAULT:
            return "FAULT";
        default:
            return "";
    }
}
