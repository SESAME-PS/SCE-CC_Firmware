/*
 * supervisor.c
 * 
 * supervisor task for monitoring the different interlocks of the power supplies.
 * 
 * Created: 14/03/2021 02:00:58 PM
 *  Author: skjafar
 */ 


#include "supervisor.h"

/* Standard includes. */
#include <stdint.h>

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"

/* FreeRTOS+CLI includes. */
#include "FreeRTOS_CLI.h"

/* app includes. */
#include "application_config.h"
#include "application_pins.h"

#include "ADC.h"
#include "machine.h"
#include "LED.h"
#include "ni_test.h"
#include "crash_record.h"

#ifdef NI_TEST
/* Test build (spec network_interface, T15): the longest gap between two
 * 10 ms polls, and the number of gaps over 15 ms (a missed period). */
volatile uint32_t ulNiSupGapMaxMs = 0u;
volatile uint32_t ulNiSupLate = 0u;
#endif

#include "dsRegisters.h"
#include "dsParameters.h"
#include "shared_data.h"
#include "adc_cal.h"

/* shared_data.h keeps its own channel count so it does not have to pull in
 * application_config.h. This is where the two are actually tied together. */
_Static_assert(ADC_CHANNELS == SHARED_ADC_CHANNELS,
               "SHARED_ADC_CHANNELS must match ADC_CHANNELS");

// Task handle
TaskHandle_t        xCreatedSupervisorTask;

/*
 * The task handling the ADC supervisor
 */
static void prvSupervisorTask( void *pvParameters );

static void supervisorResetAction(void)
{
    if ( (REGS.byName.SUPERVISOR_STATE == supervisor_state_INTERLOCK) || 
         (REGS.byName.SUPERVISOR_STATE == supervisor_state_UNDEFINED) )
    {
        REGS.byName.INTERLOCKS         = NO_INTERLOCKS;
        REGS.byName.FIRST_INTERLOCK    = NO_INTERLOCKS;
        REGS.byName.SECOND_INTERLOCK   = NO_INTERLOCKS;
        REGS.byName.FIRST_INTERLOCK_TIME  = 0u;
        REGS.byName.SECOND_INTERLOCK_TIME = 0u;
        REGS.byName.WARNINGS           = NO_WARNINGS;

        // give time for the power supplies to reset
        vTaskDelay(portTICK_PERIOD_MS * 50);
        
        REGS.byName.SUPERVISOR_STATE   = supervisor_state_ON;

        // Remove Interlock on LED2
        task_app_led_set_delay(LED2_INDEX, LED_STARTUP_PERIOD_0_MS, LED_STARTUP_PERIOD_1_MS);
    }
    else
    {
        // reset command only resets warning when not interlocked
        REGS.byName.WARNINGS = NO_WARNINGS;
    }
}

/*
 * Set interlock order
 */
void storeInterlockOrder(uint32_t interlock )
{
    // The time of each stored interlock (spec rtc_timestamps): 0 when the RTC
    // time is not valid. Only the Reset action clears it, with the interlock.
    // Read SHARED.rtc_unix_s, not rtc_time_now_s(): this runs before
    // writeSharedData() stops the CM7 loop, and a wait for the RTC lock
    // (RTC:SET, command 22) would delay the stop (finding F5). The value
    // needs no lock and is at most about 10 ms old.
    if (REGS.byName.FIRST_INTERLOCK == NO_INTERLOCKS)
    {
        REGS.byName.FIRST_INTERLOCK = (interlock & PARS.byName.INTERLOCKS_MASK);
        if (REGS.byName.FIRST_INTERLOCK != NO_INTERLOCKS)
        {
            REGS.byName.FIRST_INTERLOCK_TIME = SHARED.rtc_unix_s;
        }
    }
    else if ( (REGS.byName.SECOND_INTERLOCK == NO_INTERLOCKS) && (REGS.byName.FIRST_INTERLOCK != interlock) )
    {
        REGS.byName.SECOND_INTERLOCK = (interlock & PARS.byName.INTERLOCKS_MASK);
        if (REGS.byName.SECOND_INTERLOCK != NO_INTERLOCKS)
        {
            REGS.byName.SECOND_INTERLOCK_TIME = SHARED.rtc_unix_s;
        }
    }
}

static void readInputs(void)
{    
#if (PS_PINS_ASSIGNED == 1)
    // read inputs to register

    if (get_pin(LED_G_GPIO_Port, PS_FLT_MON))
        set_bit(REGS.byName.DIG_INPUTS,    PS_FLT_MON_BIT);
    else
        unset_bit(REGS.byName.DIG_INPUTS,  PS_FLT_MON_BIT);
    if (get_pin(LED_G_GPIO_Port, PS_INTERLOCK_MON))
        set_bit(REGS.byName.DIG_INPUTS,    PS_INTERLOCK_MON_BIT);
    else
        unset_bit(REGS.byName.DIG_INPUTS,  PS_INTERLOCK_MON_BIT);
    if (get_pin(LED_G_GPIO_Port, PS_MAINS_MON))
        set_bit(REGS.byName.DIG_INPUTS,    PS_MAINS_MON_BIT);
    else
        unset_bit(REGS.byName.DIG_INPUTS,  PS_MAINS_MON_BIT);
    if (get_pin(LED_G_GPIO_Port, PS_CC_CV_MON))
        set_bit(REGS.byName.DIG_INPUTS,    PS_CC_CV_MON_BIT);
    else
        unset_bit(REGS.byName.DIG_INPUTS,  PS_CC_CV_MON_BIT);
    if (get_pin(LED_G_GPIO_Port, PS_ON_MON))
        set_bit(REGS.byName.DIG_INPUTS,    PS_ON_MON_BIT);
    else
        unset_bit(REGS.byName.DIG_INPUTS,  PS_ON_MON_BIT);

    if (get_pin(LED_G_GPIO_Port, VAC_INTERLOCK))
        set_bit(REGS.byName.DIG_INPUTS,    VAC_INTERLOCK_BIT);
    else
        unset_bit(REGS.byName.DIG_INPUTS,  VAC_INTERLOCK_BIT);
#endif
}

/*
 * Copy the CM7 regulator telemetry from shared memory into the datastream
 * registers for monitoring. Each field is a single 32-bit read from shared
 * SRAM - no lock needed (see shared_data.h).
 */
static void readSharedData(void)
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

    // What CM7's loop is actually doing, which can lag the machine state by one
    // housekeeping pass and is paused during an ADC reconfigure.
    REGS.byName.REGULATOR_STATE = (SHARED.regulator_status != 0u) ? regulator_state_STANDBY
                                                                   : regulator_state_OFF;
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
static void writeSharedData(void)
{
    // Voltage loop on/off. CM7 follows this at its 100 Hz housekeeping and
    // reports what it actually did in regulator_status.
    // The loop runs only in the machine state ON (spec machine_task, MT3).
    // Never while a calibration has the inputs on the calibration source, and
    // never with an interlock: this stop does not wait for the Machine task
    // (MT6).
    SHARED.regulator_enable   = ((REGS.byName.MACHINE_STATE == machine_state_ON) &&
                                 !adc_cal_is_running() &&
                                 (REGS.byName.INTERLOCKS == NO_INTERLOCKS)) ? 1u : 0u;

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

    // Upper clamp CM7 applies to the generated reference, so a mis-set waveform
    // amplitude/offset cannot command its way past the over-voltage interlock.
    SHARED.vout_setpoint_max  = PARS.byName.V_PS_INTERLOCK_VAL;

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

static void checkInterlocks(void)
{
    if ( (REGS.byName.SUPERVISOR_STATE == supervisor_state_ON) || 
         (REGS.byName.SUPERVISOR_STATE == supervisor_state_INTERLOCK) )
    {
#if (PS_PINS_ASSIGNED == 1)
        // external interlock
        if (!get_pin(LED_G_GPIO_Port, VAC_INTERLOCK))
        {
            setInterlock(EXTERNAL_INTERLOCK_BIT);
        }

        // PS Fault Monitor interlock
        if (!get_pin(LED_G_GPIO_Port, PS_FLT_MON))
        {    
            setInterlock(PS_PS_FAULT_INTERLOCK_BIT);
        }
#endif

        // PS current interloick
        if (REGS.byName.I_PS_MEAS > PARS.byName.I_PS_INTERLOCK_VAL)
        {
            setInterlock(I_PS_INTERLOCK_BIT);
        }
        // ps voltage interlock
        if (REGS.byName.V_PS_MEAS > PARS.byName.V_PS_INTERLOCK_VAL)
        {
            setInterlock(V_PS_INTERLOCK_BIT);
        }
        // resistance interlock only when filament PS is on
        if ( ( (REGS.byName.RESISTANCE > PARS.byName.RESISTANCE_HIGH_INTERLOCK_VAL) ||
                (REGS.byName.RESISTANCE < PARS.byName.RESISTANCE_LOW_INTERLOCK_VAL) ) && 
                (REGS.byName.PS_STATE == ps_state_ON) )
        {
            setInterlock(RESISTANCE_INTERLOCK_BIT);
        }

        // processing interlocks
        if ( (REGS.byName.INTERLOCKS) && (REGS.byName.SUPERVISOR_STATE == supervisor_state_ON) )
        {
            REGS.byName.SUPERVISOR_STATE = supervisor_state_INTERLOCK;
            // The Machine goes to INTERLOCK. writeSharedData() has already
            // stopped the CM7 loop in this poll (MT6).
            (void)app_notify(xCreatedMachineTask, machine_message_INTERLOCK, eSetValueWithOverwrite);

            // show Interlock on LED2
            task_app_led_set_delay(LED2_INDEX, LED_INTERLOCK_PERIOD_0_MS, LED_INTERLOCK_PERIOD_1_MS);
        }
    }
}

#if (TESTING == 1)
    static supervisorTestingAction(void)
    {
        // setting DAC values directly for testing purposes only
        for (uint32_t i = 0; i < (sizeof(REGS.byName.DAC_SETPOINT) / 4); i++)
        {
            if (REGS.byName.DAC_SETPOINT[i] != DAC_setpoint_previous[i])
            {
                write_DAC(i, REGS.byName.DAC_SETPOINT[i] * DAC_BIT_RESOLUTION);
                DAC_setpoint_previous[i] = REGS.byName.DAC_SETPOINT[i];
            }    
        }

        set_pin(LED_G_GPIO_Port, PS_OFF_CTRL, REGS.byName.DIG_OUTPUTS & (1 << 8));
        set_pin(LED_G_GPIO_Port, PS_ON_CTRL, REGS.byName.DIG_OUTPUTS & (1 << 9));
        set_pin(LED_G_GPIO_Port, PS_INHBT_CTRL, REGS.byName.DIG_OUTPUTS & (1 << 10));
        set_pin(LED_G_GPIO_Port, PS_REMOTE_CTRL, REGS.byName.DIG_OUTPUTS & (1 << 11));
        set_pin(LED_G_GPIO_Port, PS_INTERLOCK_CTRL, REGS.byName.DIG_OUTPUTS & (1 << 12));

        #if (ENABLE_CAL == 0)
            set_pin(LED_G_GPIO_Port, ADC_CAL, REGS.byName.DIG_OUTPUTS & (1 << 16));
            set_pin(LED_G_GPIO_Port, ADC_3V_GND, REGS.byName.DIG_OUTPUTS & (1 << 17));
        #endif
    }
#endif

void setInterlock( uint32_t interlock)
{
    set_bit(REGS.byName.INTERLOCKS, (interlock & PARS.byName.INTERLOCKS_MASK));
    storeInterlockOrder(interlock);
}

void task_app_supervisor_create(void)
{
    /* Create the task that handles the CLI. */
    if (xTaskCreate(prvSupervisorTask, SUPERVISOR_TASK_NAME, SUPERVISOR_TASK_STACK_SIZE, NULL, SUPERVISOR_TASK_PRIORITY, &xCreatedSupervisorTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

/*
 * The task handling the system supervisor
 */
static void prvSupervisorTask( void *pvParameters )
{
    /* this is to get around compiler complaining about improper type of variable 
     * complain from xTaskNotifyWait */
    union {
    uint32_t                xReceived_message;
    supervisor_message_t    Received_message;
    } message;
    
    #if (TESTING == 1)
    // storing praviously set DAC values;
    float   DAC_setpoint_previous[4];
    #endif

    // ON from boot, so the interlocks are checked at once (spec machine_task,
    // MT5). WARNINGS are not cleared: only the operator Reset clears them.
    REGS.byName.SUPERVISOR_STATE    = supervisor_state_ON;
    REGS.byName.INTERLOCKS          = NO_INTERLOCKS;

    for( ;; )
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        switch (message.Received_message)
        {
            case supervisor_message_RESET:
                supervisorResetAction();
                break;
            case supervisor_message_SOFT_INTERLOCK:
                setInterlock(SOFT_INTERLOCK_BIT);
                break;
            case supervisor_message_POLL:

#ifdef NI_TEST
            {
                /* T15: time since the previous poll. */
                static TickType_t xLastPoll = 0;
                const TickType_t xNow = xTaskGetTickCount();
                const uint32_t ulGap = (uint32_t)((xNow - xLastPoll) * portTICK_PERIOD_MS);

                if (xLastPoll != 0)
                {
                    if (ulGap > ulNiSupGapMaxMs)
                    {
                        ulNiSupGapMaxMs = ulGap;
                    }
                    if (ulGap > 15u)
                    {
                        ulNiSupLate++;
                    }
                }
                xLastPoll = xNow;
            }
#endif
                // Pick up a new per-channel scale if CM7 reconfigured the ADC.
                ADC_RefreshScaling();

                for (uint32_t i = 0; i < ADC_CHANNELS; i++)
                {
                    REGS.byName.ADC[i] = read_ADC(i, 1);
                }

                // sync with CM7 regulator over shared memory
                readSharedData();   // CM7 telemetry  -> datastream registers

//                REGS.byName.I_PS_MEAS    = read_I_ps();
//                REGS.byName.V_PS_MEAS    = read_V_ps();
                
                #if (TESTING == 1)
                    supervisorTestingAction();
                #endif
                
                readInputs();
                
                checkInterlocks();

                // After the interlock check, so a new interlock stops the CM7
                // loop in this poll, not 10 ms later.
                writeSharedData();  // setpoint/gains -> CM7 regulator

                break;
            default:
                break;
        }
    }
}
/*-----------------------------------------------------------*/

supervisor_state_t get_supervisor_state(void)
{
    return REGS.byName.SUPERVISOR_STATE;
}

const char * get_supervisor_state_string(void)
{
    switch (REGS.byName.SUPERVISOR_STATE)
    {
        case supervisor_state_ON:
            return "ON";
            break;
        case supervisor_state_INTERLOCK:
			return "INTERLOCK";
			break;
		case supervisor_state_UNDEFINED:
            return "UNDEFINED";
            break;
        default:
            // should not be reached
            return "";
            break;
    }
}
