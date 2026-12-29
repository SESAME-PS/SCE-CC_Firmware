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
#include <math.h>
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
#include "ps.h"
#include "LED.h"
#include "ni_test.h"
#include "crash_record.h"
#include "flash_store.h"
#include "stm32h7xx_hal.h"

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
#include "ana_board.h"

/* shared_data.h keeps its own channel count so it does not have to pull in
 * application_config.h. This is where the two are actually tied together. */
_Static_assert(ADC_CHANNELS == SHARED_ADC_CHANNELS,
               "SHARED_ADC_CHANNELS must match ADC_CHANNELS");

// Task handle
TaskHandle_t        xCreatedSupervisorTask;

// Longest time from the boot of CM4 to the first heartbeat of CM7
#define CM7_FIRST_BEAT_MS       2000u
// Polls that CM7 has to turn its outputs off after the stop command (50 ms)
#define CM7_OBEY_POLLS          5u
// The two outputs of the power stage, for the direct stop (IR8)
#define BUCK_OUTPUTS_ON         (HRTIM_OENR_TA1OEN | HRTIM_OENR_TA2OEN)
#define BUCK_OUTPUTS_STOP       (HRTIM_ODISR_TA1ODIS | HRTIM_ODISR_TA2ODIS)

/* Result of the last check of the CM7 heartbeat, and a lost heartbeat in ON:
 * the loop then stays off until the machine leaves ON. */
static bool m_cm7_ok           = true;
static bool m_cm7_lost_in_on   = false;

/*
 * The task handling the ADC supervisor
 */
static void prvSupervisorTask( void *pvParameters );

static void supervisorResetAction(void)
{
    // The PS task forgets its faults. Its next poll finds each one that is
    // still there.
    ps_reset_faults();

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

/* Heartbeat of CM7 (IR8). False if its main loop, which follows the commands of
 * CM4, stopped. */
static bool check_cm7_heartbeat(void)
{
    static uint32_t   seen  = 0u;       /* the last value */
    static TickType_t since = 0u;       /* tick of the last change (boot: 0) */
    const uint32_t    beat  = SHARED.cm7_heartbeat;
    const TickType_t  now   = xTaskGetTickCount();

    if (beat != seen)
    {
        seen  = beat;
        since = now;
        return true;
    }
    // Before the first beat, CM7 sets up its peripherals and the ADC.
    return (now - since) < pdMS_TO_TICKS((seen == 0u) ? CM7_FIRST_BEAT_MS : SHARED_HEARTBEAT_TIMEOUT_MS);
}

bool supervisor_permits_loop(void)
{
    // Also not after CM7 stopped in ON: with that interlock disabled, the loop
    // must not start again by itself.
    return (REGS.byName.INTERLOCKS == NO_INTERLOCKS) && !m_cm7_lost_in_on;
}

/* Turns the power stage off directly if CM7 cannot do it or does not do it
 * (IR8). Runs after the stop command, so CM7 has it. INTERLOCKS_MASK
 * does not disable this stop, only the interlock bit. */
static void check_outputs_obey(void)
{
    static uint32_t polls = 0u;         /* polls with the outputs on against the command */

    if ((SHARED.regulator_enable != 0u) || ((HRTIM1->sCommonRegs.OENR & BUCK_OUTPUTS_ON) == 0u))
    {
        polls = 0u;
        return;
    }

    if (!m_cm7_ok || (++polls >= CM7_OBEY_POLLS))
    {
        // A write of 1 stops an output, a write of 0 does nothing: no lock.
        HRTIM1->sCommonRegs.ODISR = BUCK_OUTPUTS_STOP;
        setInterlock(CM7_STOPPED_INTERLOCK_BIT);
        polls = 0u;
    }
}

/* A limit of 0 (or below) is off. A comparison with NaN is false. */
static bool above(float value, float limit)
{
    return (limit > 0.0f) && (value > limit);
}

/* True if the last ADC setup did not give a good result. NOT_CONFIGURED (CM7
 * did not run it yet) and BUSY are not faults: the check of the readings has
 * a time limit for them. */
static bool adc_setup_bad(void)
{
    switch ((ad7606c_status_t)REGS.byName.ADC_CONFIG_STATUS)
    {
        case ad7606c_status_NOT_CONFIGURED:
        case ad7606c_status_OK:
        case ad7606c_status_BUSY:
            return adc_cal_setup_failed();
        default:
            return true;
    }
}

void setWarning(uint32_t warnings)
{
    if (warnings != NO_WARNINGS)
    {
        // Two tasks set warnings.
        taskENTER_CRITICAL();
        REGS.byName.WARNINGS |= warnings;
        taskEXIT_CRITICAL();
    }
}

/* Warnings that the Supervisor finds. The PS task finds the electrical ones. */
static void checkWarnings(void)
{
    uint32_t warnings = NO_WARNINGS;

    // CM7 uses a default in place of a PWM or ADC timing parameter.
    if (SHARED.timebase_rejected != 0u)
    {
        warnings |= TIMING_REFUSED_WARNING_BIT;
    }
    // An interlock that cannot trip: the operator must see it (IR11).
    if ((PARS.byName.INTERLOCKS_MASK & CHECKED_INTERLOCKS) != CHECKED_INTERLOCKS)
    {
        warnings |= INTERLOCK_OFF_WARNING_BIT;
    }
    if (above(REGS.byName.ANA_TEMPERATURE, PARS.byName.ANA_TEMP_WARNING_VAL))
    {
        warnings |= ANA_TEMP_HIGH_WARNING_BIT;
    }

    // Set only, never clear: only the operator Reset clears them.
    setWarning(warnings);
}

static void checkInterlocks(void)
{
    // The PS task judges the electrical values; only this task sets the
    // interlocks (spec ps_task, PT9). The PS task ran before this one in this
    // period, so there is no delay. The sequence of the checks gives the order
    // of the first and the second interlock.
    const uint32_t ps = ps_faults();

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

        // ps current interlock
        if ((ps & PS_STATUS_FAULT_I_PS_BIT) != 0u)
        {
            setInterlock(I_PS_INTERLOCK_BIT);
        }
        // ps voltage interlock
        if ((ps & PS_STATUS_FAULT_V_PS_BIT) != 0u)
        {
            setInterlock(V_PS_INTERLOCK_BIT);
        }
        // ANA board absent, I2C fault with no recovery, or board power loss
        if (ana_board_interlock())
        {
            setInterlock(ANA_BOARD_INTERLOCK_BIT);
        }
        // ADC readings stopped. CM7 stops its outputs by itself (IR4); this is
        // the second check, in all states.
        if (!ADC_CheckReadings() || (SHARED.adc_readings_lost != 0u))
        {
            setInterlock(ADC_STOPPED_INTERLOCK_BIT);
        }
        // ADC setup failed, or its settings are not valid
        if (adc_setup_bad())
        {
            setInterlock(ADC_SETUP_INTERLOCK_BIT);
        }
        // a measured value is not a number
        if ((ps & PS_STATUS_FAULT_INVALID_BIT) != 0u)
        {
            setInterlock(MEAS_INVALID_INTERLOCK_BIT);
        }
        if ((ps & PS_STATUS_FAULT_DC_LOW_BIT) != 0u)
        {
            setInterlock(DC_LINK_LOW_INTERLOCK_BIT);
        }
        if ((ps & PS_STATUS_FAULT_DC_HIGH_BIT) != 0u)
        {
            setInterlock(DC_LINK_HIGH_INTERLOCK_BIT);
        }
        // The temperature is NaN while the sensor does not answer: no interlock,
        // that fault has its own warning.
        if (above(REGS.byName.ANA_TEMPERATURE, PARS.byName.ANA_TEMP_INTERLOCK_VAL))
        {
            setInterlock(ANA_TEMP_INTERLOCK_BIT);
        }
        // Heartbeat of both cores (IR8)
        if (!m_cm7_ok)
        {
            setInterlock(CM7_STOPPED_INTERLOCK_BIT);
        }
        if (SHARED.cm4_lost != 0u)
        {
            setInterlock(CM4_STOPPED_INTERLOCK_BIT);
        }
        // CM7 stopped its outputs: V_PS does not agree with the duty
        if ((ps & PS_STATUS_FAULT_SIGNAL_BIT) != 0u)
        {
            setInterlock(SIGNAL_INTERLOCK_BIT);
        }
        // processing interlocks
        if ( (REGS.byName.INTERLOCKS) && (REGS.byName.SUPERVISOR_STATE == supervisor_state_ON) )
        {
            REGS.byName.SUPERVISOR_STATE = supervisor_state_INTERLOCK;
            // The Machine goes to INTERLOCK. The stop of the CM7 loop does not
            // wait for it (MT6).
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

    // Polls of the PS task at the last heartbeat
    uint32_t ps_polls_seen = 0u;

    // ON from boot, so the interlocks are checked at once (spec machine_task,
    // MT5). WARNINGS are not cleared: only the operator Reset clears them.
    REGS.byName.SUPERVISOR_STATE    = supervisor_state_ON;
    REGS.byName.INTERLOCKS          = NO_INTERLOCKS;

    // Limits and gains of the defaults can be wrong for the hardware: one Reset
    // of the operator accepts them (IR9).
    if (flash_store_boot_on_defaults())
    {
        setInterlock(DEFAULT_PARAMS_INTERLOCK_BIT);
    }

    // The direct stop of the power stage needs the HRTIM clock on this core.
    __HAL_RCC_HRTIM1_CLK_ENABLE();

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
                #if (TESTING == 1)
                    supervisorTestingAction();
                #endif
                
                readInputs();

                m_cm7_ok = check_cm7_heartbeat();
                if (REGS.byName.MACHINE_STATE != machine_state_ON)
                {
                    m_cm7_lost_in_on = false;
                }
                else if (!m_cm7_ok)
                {
                    m_cm7_lost_in_on = true;
                }

                checkInterlocks();

                // The PS task commands the loop, but it ran before the interlock
                // check: a new interlock stops the loop now, not 10 ms later.
                if (!supervisor_permits_loop())
                {
                    ps_stop_loop();
                }
                check_outputs_obey();

                checkWarnings();

                // Last: one heartbeat for the checks of both tasks (PT11). If one
                // of them stops, CM7 turns its outputs off.
                if (ps_poll_count() != ps_polls_seen)
                {
                    ps_polls_seen = ps_poll_count();
                    SHARED.cm4_heartbeat++;
                }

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
