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
 * settings, and starts and stops the loop. It is the only task that does this
 * (spec task_messages). The other tasks send it START_LOOP, STOP_LOOP and RESET. A fault
 * stops the loop in the same poll. The Supervisor sets the interlock for each
 * fault (PT9), and sends STOP_LOOP for its own interlocks.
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
#include "ana18b.h"
#include "crash_record.h"
#include "dsParameters.h"
#include "dsRegisters.h"
#include "event_history.h"
#include "shared_data.h"
#include "stm32h7xx_hal.h"
#include "supervisor.h"
#include "task_message.h"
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
/* The loop is started: START_LOOP sets it, a STOP_LOOP or a fault clears it. */
static bool     m_run           = false;
/* Finished polls, for the heartbeat of the Supervisor. */
static volatile uint32_t m_poll_count = 0u;
/* PS_START_REFUSED had no place: the next poll sends it again. */
static bool     m_send_refused  = false;
// A COPY_SETTINGS message had no place: the next poll copies the settings. Each task can set it.
static volatile bool m_settings_refused = false;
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
           (!ana18b_is_working() && ((REGS.byName.ADC_INPUT_SETTLING & (1uL << ch)) == 0u));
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

/* Copies the settings for CM7: from the registers and the parameters to the shared
 * memory. CM7 reads them at 100 Hz. It has no access to PARS and REGS.
 * CM7 makes the waveform itself, at the rate of the loop. While WAVEFORM_MODE is
 * not 0, it does not use vout_setpoint. main() writes regulation_divider at the
 * boot, and nothing writes it after that. */
static void write_cm7_settings(void)
{
    SHARED.vout_setpoint = REGS.byName.V_PS_SETPOINT;
    SHARED.kp = PARS.byName.KP;
    SHARED.ki = PARS.byName.KI;
    // Scales CM7's feedforward duty term (1 = full Vout_ref/Vin, 0 = pure PI).
    // CM7 clamps it to [0, 2].
    SHARED.feedforward_gain = PARS.byName.FEEDFORWARD_GAIN;

    SHARED.waveform_mode = REGS.byName.WAVEFORM_MODE;
    SHARED.waveform_amplitude = REGS.byName.WAVEFORM_AMPLITUDE;
    SHARED.waveform_offset = REGS.byName.WAVEFORM_OFFSET;
    SHARED.waveform_frequency = REGS.byName.WAVEFORM_FREQUENCY;
    SHARED.waveform_phase = REGS.byName.WAVEFORM_PHASE;

    // The range that CM7 applies to each reference, the setpoint and the
    // waveform (spec ps_task, PT14).
    SHARED.vout_setpoint_max = PARS.byName.V_PS_SETPOINT_MAX;
    SHARED.vout_setpoint_min = PARS.byName.V_PS_SETPOINT_MIN;

    // The check for a lost V_PS or DC link signal on CM7. Off if the operator
    // disabled its interlock, because CM7 must not stop with no reason shown.
    SHARED.signal_tolerance = ((PARS.byName.INTERLOCKS_MASK & SIGNAL_INTERLOCK_BIT) != 0u) ? PARS.byName.V_PS_SIGNAL_TOLERANCE : 0.0f;

    // Feedback anti-alias filter corner, as a divisor of the ADC sample rate.
    // Zero means automatic; anything else is the operator overriding it. CM7
    // validates and snaps it, applies it only at points where the ADC
    // interrupt is not mid-sample, and reports the result in
    // FEEDBACK_FILTER_FREQUENCY.
    SHARED.feedback_filter_divisor = PARS.byName.FEEDBACK_FILTER_DIVIDER;

    // Firmware ADC offset and gain for the measurements of the control loop, from
    // the parameters: there are no registers for them. main() writes them at the
    // boot before CM7 starts (see shared_data.h for the reason).
    for (uint32_t i = 0; i < SHARED_ADC_CHANNELS; i++)
    {
        SHARED.adc_offset[i] = PARS.byName.ADC_OFFSET[i];
        SHARED.adc_gain[i] = PARS.byName.ADC_GAIN[i];
    }
}

void ps_settings_changed(void)
{
    // It has no place only if the PS task is late. Then the next poll copies the
    // settings. If the PS task hangs, the heartbeat stops the loop.
    if (!task_send_once(task_id_PS, ps_message_COPY_SETTINGS))
    {
        m_settings_refused = true;
    }
}

/* Stops the loop: the command, then an interrupt on CM7. If CM7 does not get the
 * interrupt, it finds the command at its 100 Hz housekeeping. */
static void stop_loop(void)
{
    const bool was_on = (SHARED.regulator_enable != 0u);

    m_run = false;
    SHARED.regulator_enable = 0u;
    if (was_on)
    {
        __DMB();    // CM7 must see the command when it gets the interrupt
        (void)HAL_HSEM_FastTake(HSEM_ID_STOP);
        HAL_HSEM_Release(HSEM_ID_STOP, 0u);
    }
}

/* The conditions of the loop, for a start and at each poll: never while a
 * calibration has the inputs on the calibration source, and never with a fault or
 * an interlock. */
static bool loop_permitted(void)
{
    return !ana18b_is_working() && (m_faults == 0u) && supervisor_permits_loop();
}

/* START_LOOP from the Machine, which is in ON already. CM7 follows a start at its 100 Hz
 * housekeeping and reports what it did in regulator_status. */
static void start_loop(const task_message_t *message)
{
    // A STOP_LOOP or a RESET is always done, but a START_LOOP only if no newer STOP_LOOP waits.
    if (task_message_is_old(task_id_PS, message) || !loop_permitted() ||
        (REGS.byName.MACHINE_STATE != machine_state_ON))
    {
        m_send_refused = !task_send_once(task_id_MACHINE, machine_message_PS_START_REFUSED);
        return;
    }
    m_run                   = true;
    m_send_refused          = false;
    SHARED.regulator_enable = 1u;
}

/* At each poll: stop the loop if it must not run any more. */
static void check_loop(void)
{
    if (m_run && !loop_permitted())
    {
        stop_loop();
    }
}

/* Adds the faults of the newest values. */
static void add_faults(void)
{
    m_faults |= find_faults(REGS.byName.V_PS_MEAS, REGS.byName.V_DC_LINK, REGS.byName.I_PS_MEAS);
}

uint32_t ps_faults(void)
{
    return m_faults;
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

    // First the faults and the stop: nothing must delay a stop. The poll of the Supervisor
    // comes directly after this one. It reads ps_faults() and sets the interlock.
    add_faults();
    check_loop();
    check_warnings(dc_link);

    if (m_send_refused)
    {
        m_send_refused = !task_send_once(task_id_MACHINE, machine_message_PS_START_REFUSED);
    }

    // A COPY_SETTINGS message had no place. Clear the mark first: a write during the
    // copy sets it again.
    if (m_settings_refused)
    {
        m_settings_refused = false;
        write_cm7_settings();
    }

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
        state = ps_state_RUNNING;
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
    task_queue_create(task_id_PS);
    /* Create the task that handles the PS. */
    if (xTaskCreate(prvPSTask, PS_TASK_NAME, PS_TASK_STACK_SIZE, NULL, PS_TASK_PRIORITY, &xCreatedPsTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

static void prvPSTask( void *pvParameters )
{
    task_message_t message;

    ( void ) pvParameters;

    // The settings of the boot. From here, each change sends COPY_SETTINGS.
    write_cm7_settings();

    for( ;; )
    {
        if (!task_receive(task_id_PS, &message, portMAX_DELAY))
        {
            continue;
        }

        switch (message.type)
        {
            case ps_message_POLL:
                ps_poll();
                break;
            case ps_message_START_LOOP:
                start_loop(&message);
                break;
            case ps_message_STOP_LOOP:
                stop_loop();
                break;
            case ps_message_COPY_SETTINGS:
                write_cm7_settings();
                break;
            case ps_message_RESET:
                // Forget the faults, and find each one that is still there.
                m_faults = 0u;
                read_cm7_values();
                REGS.byName.I_PS_MEAS = read_I_ps();
                add_faults();
                check_loop();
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
        case ps_state_RUNNING:
            return "RUNNING";
        case ps_state_FAULT:
            return "FAULT";
        default:
            return "";
    }
}
