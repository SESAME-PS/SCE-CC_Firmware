/*
 * machine.c
 *
 * State machine task. It owns MACHINE_STATE and, through it, the voltage loop
 * on CM7 (spec machine_task, decisions MT1-MT6 of 2026-12-16).
 *
 * States: OFF, STANDBY, ON, INTERLOCK. There is no ramp state: the CM7 loop
 * starts and stops at once. ON was TRIGON in AGPS; this is not a triggered
 * system.
 *
 *   OFF       -> STANDBY    command 2, only with the Supervisor ON (no
 *                           interlock) and no ADC calibration running
 *   STANDBY   -> ON         command 3: the CM7 voltage loop starts
 *   ON        -> STANDBY    command 2: the loop stops
 *   STANDBY,
 *   ON        -> OFF        command 1
 *   any       -> INTERLOCK  an interlock (the Supervisor sends it; the 10 Hz
 *                           poll also reads SUPERVISOR_STATE, so an event that
 *                           a command overwrites is not lost)
 *   INTERLOCK -> OFF        command 5 (operator Reset), when the Supervisor
 *                           is ON again after its Reset
 *
 * One source of truth: the rule table m_rules[] below. machine_request()
 * (the system commands) and the task both use machine_next_state(), so the
 * reply to a command and the action of the task follow the same rules.
 *
 * The loop runs in ON only: the Supervisor starts it from MACHINE_STATE (MT3;
 * the REGULATOR_ENABLE register is removed). REGULATOR_STATE shows what CM7
 * does. The Supervisor also stops the loop by itself while INTERLOCKS is not
 * 0 (MT6).
 *
 * The PS, Logger and CM4 Regulator tasks are not created: there are no PS
 * pins yet, the ADC store replaces the logger, and the loop is on CM7.
 *
 * Created: 2/17/2021 9:45:39 AM
 *  Author: Sofian.jafar
 */

#include "machine.h"

#include <stdint.h>
#include <stdbool.h>

/* app includes. */
#include "application_config.h"

#include "supervisor.h"
#include "adc_cal.h"
#include "ana_board.h"
#include "ADC.h"
#include "dsRegisters.h"
#include "dsParameters.h"
#include "crash_record.h"

// Task handle
TaskHandle_t    xCreatedMachineTask;

// How long the operator Reset waits for the Supervisor to leave INTERLOCK.
// supervisorResetAction() takes about 50 ms.
#define MACHINE_RESET_WAIT_MS       200u
#define MACHINE_RESET_STEP_MS       10u

/*
 * The task handling the State Machine task
 */
static void prvMachineTask( void *pvParameters );

/* ---- The rules: one source of truth for commands and task --------------- */

/* The ANA board does not prevent a start: it answers and is set up, or the
 * operator disabled its interlock in INTERLOCKS_MASK. A fault refuses the
 * start at once, not only after the time limit of the interlock. */
static bool machine_ana_board_ok(void)
{
    return ana_board_ready() ||
           ((PARS.byName.INTERLOCKS_MASK & ANA_BOARD_INTERLOCK_BIT) == 0u);
}

/* The voltage loop may start: no interlock, no ANA board fault, and no ADC
 * calibration (the calibration source replaces the feedback input). */
static bool machine_ready_to_run(void)
{
    return (get_supervisor_state() == supervisor_state_ON) &&
           machine_ana_board_ok() && !adc_cal_is_running();
}

/* ON also needs ADC readings: without them the loop has no feedback. The mask
 * does not disable this (IR4). CM7 refuses the start too. And it needs the DC
 * link (IR7). */
static bool machine_ready_for_on(void)
{
    return machine_ready_to_run() && ADC_readings_ok() && supervisor_dc_link_ok();
}

/* One permitted state change. condition NULL = no extra condition. */
typedef struct
{
    machine_state_t     from;
    machine_message_t   message;
    bool              (*condition)(void);
    machine_state_t     to;
} machine_rule_t;

static const machine_rule_t m_rules[] =
{
    /* from                    message                    condition              to                    */
    { machine_state_OFF,       machine_message_STANDBY,   machine_ready_to_run,  machine_state_STANDBY },
    { machine_state_ON,        machine_message_STANDBY,   NULL,                  machine_state_STANDBY },
    { machine_state_STANDBY,   machine_message_ON,        machine_ready_for_on,  machine_state_ON      },
    { machine_state_STANDBY,   machine_message_OFF,       NULL,                  machine_state_OFF     },
    { machine_state_ON,        machine_message_OFF,       NULL,                  machine_state_OFF     },
};

bool machine_next_state(machine_message_t message, machine_state_t *next)
{
    const machine_state_t now = REGS.byName.MACHINE_STATE;

    switch (message)
    {
        case machine_message_INTERLOCK:
            // From any state.
            *next = machine_state_INTERLOCK;
            return true;
        case machine_message_RESET:
            // The operator Reset, in any state: from INTERLOCK it ends in OFF
            // (machine_reset() waits for the Supervisor); else the state stays.
            *next = (now == machine_state_INTERLOCK) ? machine_state_OFF : now;
            return true;
        default:
            break;
    }

    // The table: the first rule for this state and message decides.
    for (uint32_t i = 0u; i < (sizeof(m_rules) / sizeof(m_rules[0])); i++)
    {
        const machine_rule_t *rule = &m_rules[i];

        if ((rule->from == now) && (rule->message == message))
        {
            if ((rule->condition != NULL) && !rule->condition())
            {
                return false;
            }
            *next = rule->to;
            return true;
        }
    }
    return false;   // not in the table: refused (REMOTE and LOCAL need the PS pins)
}

machine_refusal_t machine_refusal(machine_message_t message)
{
    const machine_state_t now = REGS.byName.MACHINE_STATE;
    const machine_rule_t *rule = NULL;
    machine_state_t next;

    if (machine_next_state(message, &next))
    {
        return machine_refusal_NONE;
    }
    for (uint32_t i = 0u; (i < (sizeof(m_rules) / sizeof(m_rules[0]))) && (rule == NULL); i++)
    {
        if ((m_rules[i].from == now) && (m_rules[i].message == message))
        {
            rule = &m_rules[i];
        }
    }
    if (rule == NULL)
    {
        return machine_refusal_STATE;
    }

    // The parts of machine_ready_to_run(), then the parts that only ON needs.
    if (get_supervisor_state() != supervisor_state_ON)
    {
        return machine_refusal_SUPERVISOR;
    }
    if (!machine_ana_board_ok())
    {
        return machine_refusal_ANA_BOARD;
    }
    if (adc_cal_is_running())
    {
        return machine_refusal_ADC_CAL;
    }
    if (rule->condition == machine_ready_for_on)
    {
        if (!ADC_readings_ok())
        {
            return machine_refusal_ADC_READINGS;
        }
        if (!supervisor_dc_link_ok())
        {
            return machine_refusal_DC_LINK;
        }
    }
    return machine_refusal_CONDITION;   // a new condition, or it is permitted again now
}

bool machine_request(machine_message_t message)
{
    machine_state_t next;

    // The task checks the rules again when it acts: the state can change in
    // the few ms before it runs (for example an interlock).
    return machine_next_state(message, &next) &&
           app_notify(xCreatedMachineTask, message, eSetValueWithOverwrite);
}

bool machine_allows_config(void)
{
    return (REGS.byName.MACHINE_STATE == machine_state_OFF) ||
           (REGS.byName.MACHINE_STATE == machine_state_INTERLOCK);
}

void task_app_machine_create(void)
{
    /* Create the task that handles the State Machine. */
    if (xTaskCreate(prvMachineTask, MACHINE_TASK_NAME, MACHINE_TASK_STACK_SIZE, NULL, MACHINE_TASK_PRIORITY, &xCreatedMachineTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

/* Set the state. The Supervisor starts or stops the CM7 loop from it at its
 * next 10 ms poll. */
static void machine_set_state(machine_state_t state)
{
    REGS.byName.MACHINE_STATE = state;
}

/* The operator Reset. The Supervisor clears INTERLOCKS and WARNINGS (only
 * this Reset clears them). From INTERLOCK, the machine goes to OFF when the
 * Supervisor is ON again; if an interlock is still there, it stays in
 * INTERLOCK. */
static void machine_reset(void)
{
    // An INTERLOCK event that this Reset overwrote: go to INTERLOCK first, so
    // the Reset ends in OFF and the loop does not start again by itself.
    if (get_supervisor_state() == supervisor_state_INTERLOCK)
    {
        machine_set_state(machine_state_INTERLOCK);
    }

    (void)app_notify(xCreatedSupervisorTask, supervisor_message_RESET, eSetValueWithOverwrite);

    if (REGS.byName.MACHINE_STATE != machine_state_INTERLOCK)
    {
        return;
    }

    // Wait for the Supervisor to finish its Reset.
    for (uint32_t waited = 0u; waited < MACHINE_RESET_WAIT_MS; waited += MACHINE_RESET_STEP_MS)
    {
        if (get_supervisor_state() == supervisor_state_ON)
        {
            machine_set_state(machine_state_OFF);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(MACHINE_RESET_STEP_MS));
    }
}

static void prvMachineTask( void *pvParameters )
{
    /* this is to get around compiler complaining about improper type of variable
     * complain from xTaskNotifyWait */
    union {
    uint32_t            xReceived_message;
    machine_message_t   Received_message;
    } message;

    ( void ) pvParameters;

    // Boot in OFF with the loop off (MT5). No automatic Reset: the latched
    // WARNINGS stay until the operator Reset.
    REGS.byName.CONTROL_MODE = control_mode_REMOTE;
    machine_set_state(machine_state_OFF);

    for( ;; )
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        switch (message.Received_message)
        {
            case machine_message_OFF:
            case machine_message_STANDBY:
            case machine_message_ON:
            {
                // The same rules as the reply to the command (m_rules[]).
                machine_state_t next;

                if (machine_next_state(message.Received_message, &next))
                {
                    machine_set_state(next);
                }
                break;
            }
            case machine_message_INTERLOCK:
                machine_set_state(machine_state_INTERLOCK);
                break;
            case machine_message_RESET:
                machine_reset();
                break;
            case machine_message_POLL:
                // Backup for a lost INTERLOCK event (MT6).
                if ( (REGS.byName.MACHINE_STATE != machine_state_INTERLOCK) &&
                     (get_supervisor_state() == supervisor_state_INTERLOCK) )
                {
                    machine_set_state(machine_state_INTERLOCK);
                }
                break;
            default:
                // REMOTE and LOCAL need the PS pins: not used yet.
                break;
        }
    }
}
/*-----------------------------------------------------------*/

machine_state_t get_machine_state(void)
{
    return REGS.byName.MACHINE_STATE;
}

const char * get_machine_state_string(void)
{
    switch (REGS.byName.MACHINE_STATE)
    {
        case machine_state_OFF:
            return "OFF";
            break;
        case machine_state_STANDBY:
            return "STANDBY";
            break;
        case machine_state_ON:
            return "ON";
            break;
        case machine_state_INTERLOCK:
            return "INTERLOCK";
            break;
        default:
            return "";
            break;
    }
}
