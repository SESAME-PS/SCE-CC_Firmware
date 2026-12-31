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
#include "task_message.h"
#include "LED.h"
#include "ni_test.h"
#include "crash_record.h"
#include "event_history.h"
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
#include "ana18b_cal.h"
#include "ana18b.h"

/* shared_data.h keeps its own channel count so it does not have to pull in
 * application_config.h. This is where the two are actually tied together. */
_Static_assert(ADC_CHANNELS == SHARED_ADC_CHANNELS,
               "SHARED_ADC_CHANNELS must match ADC_CHANNELS");

// Task handle
TaskHandle_t        xCreatedSupervisorTask;

// Longest time from the boot of CM4 to the first heartbeat of CM7
#define CM7_FIRST_BEAT_MS       2000u
// The direct stop comes at this poll with the outputs on against a stop. The first
// one is the poll that sends the STOP_LOOP, so this is 20 ms later (TM3).
#define OBEY_POLLS              3u
// Longest time with no poll of the Machine in ON: 3 of its polls (TM16)
#define MACHINE_TIMEOUT_MS      300u
// The two outputs of the power stage, for the direct stop (IR8)
#define BUCK_OUTPUTS_ON         (HRTIM_OENR_TA1OEN | HRTIM_OENR_TA2OEN)
#define BUCK_OUTPUTS_STOP       (HRTIM_ODISR_TA1ODIS | HRTIM_ODISR_TA2ODIS)

/* Result of the last check of the CM7 heartbeat, and a lost heartbeat in ON:
 * the loop then stays off until the machine leaves ON. */
static bool m_cm7_ok           = true;
static bool m_cm7_lost_in_on   = false;
/* The Machine stopped in ON: no operator command can stop the loop then. */
static bool m_machine_lost     = false;
/* Messages that had no place: the next poll sends them again. */
static bool m_send_stop        = false;
static bool m_send_interlock   = false;

/*
 * The task handling the ADC supervisor
 */
static void prvSupervisorTask( void *pvParameters );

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
    // Also not after CM7 or the Machine stopped in ON: with that interlock
    // disabled, the loop must not start again by itself.
    return (REGS.byName.INTERLOCKS == NO_INTERLOCKS) && !m_cm7_lost_in_on && !m_machine_lost;
}

/* Signs of life of the Machine, only in ON (TM16). OFF and the soft interlock go
 * through the Machine: if it stops, this task must stop the loop. */
static void check_machine(void)
{
    static uint32_t   seen  = 0u;       /* its polls at the last change */
    static TickType_t since = 0u;       /* tick of the last change */
    const uint32_t    polls = machine_poll_count();
    const TickType_t  now   = xTaskGetTickCount();

    if ((polls != seen) || (REGS.byName.MACHINE_STATE != machine_state_ON))
    {
        seen           = polls;
        since          = now;
        m_machine_lost = false;
    }
    else if ((now - since) >= pdMS_TO_TICKS(MACHINE_TIMEOUT_MS))
    {
        m_machine_lost = true;
    }
}

/* The STOP_LOOP to the PS task and SUPERVISOR_INTERLOCK_SET to the Machine. A message that has no
 * place stays marked, and the next poll sends it again. */
static void send_marked(void)
{
    if (m_send_stop)
    {
        m_send_stop = !task_send_urgent(task_id_PS, ps_message_STOP_LOOP, REGS.byName.INTERLOCKS);
    }
    if (m_send_interlock)
    {
        m_send_interlock = !task_send_urgent(task_id_MACHINE, machine_message_SUPERVISOR_INTERLOCK_SET, REGS.byName.INTERLOCKS);
    }
}

/* The last protection: turns the power stage off directly if the PS task or CM7
 * does not do it (IR8, TM2). INTERLOCKS_MASK does not disable this stop, only the
 * interlock bit. */
static void check_outputs_obey(void)
{
    static uint32_t polls = 0u;         /* polls with the outputs on against the command */

    if (((SHARED.regulator_enable != 0u) && supervisor_permits_loop()) ||
        ((HRTIM1->sCommonRegs.OENR & BUCK_OUTPUTS_ON) == 0u))
    {
        polls = 0u;
        return;
    }

    if (!m_cm7_ok || (++polls >= OBEY_POLLS))
    {
        // If the command is still "on", the PS task did not do the STOP_LOOP.
        const bool ps_hangs = m_cm7_ok && (SHARED.regulator_enable != 0u);

        // A write of 1 stops an output, a write of 0 does nothing: no lock.
        HRTIM1->sCommonRegs.ODISR = BUCK_OUTPUTS_STOP;
        setAlarm(event_INTERLOCK, ps_hangs ? CM4_STOPPED_INTERLOCK_BIT : CM7_STOPPED_INTERLOCK_BIT);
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
            return ana18b_setup_failed();
        default:
            return true;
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
    setAlarm(event_WARNING, warnings);
}

/* An interlock is set: go to INTERLOCK, and tell the other tasks at once. The stop
 * of the loop does not wait for the Machine (MT6). */
static void enter_interlock(void)
{
    if ((REGS.byName.INTERLOCKS != NO_INTERLOCKS) && (REGS.byName.SUPERVISOR_STATE == supervisor_state_OK))
    {
        REGS.byName.SUPERVISOR_STATE = supervisor_state_INTERLOCK;
        m_send_stop      = true;
        m_send_interlock = true;
        send_marked();

        // show Interlock on LED2
        task_app_led_set_delay(LED2_INDEX, LED_INTERLOCK_PERIOD_0_MS, LED_INTERLOCK_PERIOD_1_MS);
    }
}

/* Set the interlock if its condition is true. */
static void interlock_if(bool condition, uint32_t interlock)
{
    if (condition)
    {
        setAlarm(event_INTERLOCK, interlock);
    }
}

/* The PS task judges the electrical values; only this task sets the interlocks (spec
 * ps_task, PT9). It ran before this one in this period, so a new fault gives its interlock at
 * once. The PS task stopped the loop already. The sequence of the lines gives the order of the
 * first and the second interlock. */
static void checkInterlocks(void)
{
    const uint32_t ps = ps_faults();

#if (PS_PINS_ASSIGNED == 1)
    interlock_if(!get_pin(LED_G_GPIO_Port, VAC_INTERLOCK), EXTERNAL_INTERLOCK_BIT);
    interlock_if(!get_pin(LED_G_GPIO_Port, PS_FLT_MON),    PS_PS_FAULT_INTERLOCK_BIT);
#endif
    interlock_if((ps & PS_STATUS_FAULT_I_PS_BIT) != 0u,    I_PS_INTERLOCK_BIT);
    interlock_if((ps & PS_STATUS_FAULT_V_PS_BIT) != 0u,    V_PS_INTERLOCK_BIT);
    // ANA board absent, I2C fault with no recovery, or board power loss
    interlock_if(ana18b_interlock(),                       ANA_BOARD_INTERLOCK_BIT);
    // CM7 stops its outputs by itself if the readings stop (IR4). This is the second check, in all states.
    interlock_if(!ADC_CheckReadings() || (SHARED.adc_readings_lost != 0u), ADC_STOPPED_INTERLOCK_BIT);
    interlock_if(adc_setup_bad(),                          ADC_SETUP_INTERLOCK_BIT);
    interlock_if((ps & PS_STATUS_FAULT_INVALID_BIT) != 0u, MEAS_INVALID_INTERLOCK_BIT);
    interlock_if((ps & PS_STATUS_FAULT_DC_LOW_BIT) != 0u,  DC_LINK_LOW_INTERLOCK_BIT);
    interlock_if((ps & PS_STATUS_FAULT_DC_HIGH_BIT) != 0u, DC_LINK_HIGH_INTERLOCK_BIT);
    // The temperature is NaN while the sensor does not answer: no interlock, that fault has its own warning.
    interlock_if(above(REGS.byName.ANA_TEMPERATURE, PARS.byName.ANA_TEMP_INTERLOCK_VAL), ANA_TEMP_INTERLOCK_BIT);
    // Heartbeat of both cores (IR8)
    interlock_if(!m_cm7_ok,                                CM7_STOPPED_INTERLOCK_BIT);
    interlock_if((SHARED.cm4_lost != 0u) || m_machine_lost, CM4_STOPPED_INTERLOCK_BIT);
    // CM7 stopped its outputs: V_PS does not agree with the duty
    interlock_if((ps & PS_STATUS_FAULT_SIGNAL_BIT) != 0u,  SIGNAL_INTERLOCK_BIT);
    enter_interlock();
}

/* The operator Reset, from the Machine. The PS task did its Reset before: if not, its old
 * faults set their interlocks again. The Machine gets
 * SUPERVISOR_RESET_DONE only if no interlock is there after it: else it stays in INTERLOCK. */
static void supervisor_reset(uint32_t interlocks_at_reset)
{
    // A SUPERVISOR_INTERLOCK_SET that had no place must reach the Machine before SUPERVISOR_RESET_DONE.
    send_marked();

    // A newer interlock than the Reset ends it, also if its cause is gone again (TM15).
    if (interlocks_at_reset != event_interlock_count())
    {
        return;
    }

    if (REGS.byName.SUPERVISOR_STATE == supervisor_state_INTERLOCK)
    {
        clearAlarms(true);
        REGS.byName.SUPERVISOR_STATE = supervisor_state_OK;

        // Remove Interlock on LED2
        task_app_led_set_delay(LED2_INDEX, LED_STARTUP_PERIOD_0_MS, LED_STARTUP_PERIOD_1_MS);
    }
    else
    {
        // reset command only resets warning when not interlocked
        clearAlarms(false);
    }

    // A cause that is still there, or that came during the Reset, sets its
    // interlock again now.
    checkInterlocks();
    if (REGS.byName.SUPERVISOR_STATE == supervisor_state_OK)
    {
        (void)task_send(task_id_MACHINE, machine_message_SUPERVISOR_RESET_DONE, 0u);
    }
}

void task_app_supervisor_create(void)
{
    task_queue_create(task_id_SUPERVISOR);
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
    task_message_t message;
    

    // Polls of the PS task at the last heartbeat
    uint32_t ps_polls_seen = 0u;
    // CM7 or the Machine was lost in ON at the last poll
    bool     was_lost      = false;

    // ON from boot, so the interlocks are checked at once (spec machine_task,
    // MT5). WARNINGS are not cleared: only the operator Reset clears them.
    REGS.byName.SUPERVISOR_STATE    = supervisor_state_OK;

    // Limits and gains of the defaults can be wrong for the hardware: one Reset
    // of the operator accepts them (IR9).
    if (flash_store_boot_on_defaults())
    {
        setAlarm(event_INTERLOCK, DEFAULT_PARAMS_INTERLOCK_BIT);
    }

    // The direct stop of the power stage needs the HRTIM clock on this core.
    __HAL_RCC_HRTIM1_CLK_ENABLE();

    for( ;; )
    {
        if (!task_receive(task_id_SUPERVISOR, &message, portMAX_DELAY))
        {
            continue;
        }

        switch (message.type)
        {
            case supervisor_message_RESET:
                supervisor_reset(message.value);
                break;
            case supervisor_message_SET_SOFT_INTERLOCK:
                setAlarm(event_INTERLOCK, SOFT_INTERLOCK_BIT);
                enter_interlock();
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

                check_machine();

                checkInterlocks();

                // A lost core or task with its interlock disabled: stop the loop too.
                if ((m_cm7_lost_in_on || m_machine_lost) && !was_lost)
                {
                    m_send_stop = true;
                }
                was_lost = m_cm7_lost_in_on || m_machine_lost;
                send_marked();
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
        case supervisor_state_OK:
            return "OK";
            break;
        case supervisor_state_INTERLOCK:
            return "INTERLOCK";
            break;
        default:
            // should not be reached
            return "";
            break;
    }
}
