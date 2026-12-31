/*
 * machine.c
 *
 * The Machine task: the center of the control. It owns MACHINE_STATE, and all commands of
 * the interfaces go through it (specs machine_task and task_messages).
 *
 *   interface -> machine_command() -> Machine task -> PS, Supervisor, ANA18b, Flash store, FW Update
 *   interface <- accepted, or the reason
 *
 * States:
 *   OFF       -> STANDBY    command 2, only with no interlock and no other work
 *   STANDBY   -> ON         command 3: the CM7 voltage loop starts
 *   ON        -> STANDBY    command 2: the loop stops
 *   STANDBY, ON -> OFF      command 1
 *   any       -> INTERLOCK  an interlock (the Supervisor sends it)
 *   INTERLOCK -> OFF        command 5 (operator Reset), when the PS task and the Supervisor
 *                           did their Reset and no interlock came back
 * There is no ramp state: the loop starts and stops at once. It runs in ON only (MT3).
 *
 * m_rules[] below has one line for each command: where it is permitted, its conditions, and
 * what the task does. Only this task does commands, one after the other: it checks a command
 * once, does it, and answers. The interface waits for the answer.
 *
 * The STOP_LOOP for an interlock goes from the Supervisor directly to the PS task (MT6), so it
 * does not need this task. The settings of the loop also go directly to the PS task.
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
#include "ana18b.h"
#include "flash_store.h"
#include "fw_update.h"
#include "ps.h"
#include "task_message.h"
#include "dsRegisters.h"
#include "crash_record.h"
#include "event_history.h"

// Task handle
TaskHandle_t    xCreatedMachineTask;

static volatile uint32_t m_poll_count = 0u;

/* Set the state. The loop follows the START_LOOP and the STOP_LOOP, not this value. */
static void machine_set_state(machine_state_t state)
{
    REGS.byName.MACHINE_STATE = state;
}

/* ---- The conditions of the rules ----------------------------------------- */

/* This task uses only the states of the other tasks (spec ps_task, R1). It reads no measured
 * value, no limit and no INTERLOCKS_MASK; check_machine_states.py checks this. */

/* Only one work at a time: an ADC calibration, an ADC setup, a Load, or an installation or a
 * rollback of the firmware. STANDBY and ON also wait for its end. */
static refusal_t check_no_work(void)
{
    return ana18b_is_working()      ? refusal_ADC_WORK :
           flash_store_is_loading() ? refusal_LOAD     :
           fw_update_is_working()   ? refusal_UPDATE   : refusal_NONE;
}

/* The loop can run. From ON, the command STANDBY only stops it: no condition. */
static refusal_t check_standby(void)
{
    if (REGS.byName.MACHINE_STATE == machine_state_ON)
    {
        return refusal_NONE;
    }
    return (get_supervisor_state() != supervisor_state_OK) ? refusal_INTERLOCK :
           !ana18b_ready()                                 ? refusal_ANA_BOARD : check_no_work();
}

/* Also the power supply: valid readings, the DC link is not too low (IR7), no fault. The PS
 * state is still ON for some ms after the command STANDBY; a start is also permitted then. */
static refusal_t check_on(void)
{
    const refusal_t  why = check_standby();
    const ps_state_t ps  = get_ps_state();

    return ((why == refusal_NONE) && (ps != ps_state_READY) && (ps != ps_state_RUNNING)) ? refusal_PS : why;
}

/* A calibration puts the calibration source on all inputs: the loop must be off, not only
 * commanded off. */
static refusal_t check_calibration(void)
{
    const refusal_t why = check_no_work();

    return ((why == refusal_NONE) && (get_ps_state() == ps_state_RUNNING)) ? refusal_PS : why;
}

/* ---- The actions of the rules: only the Machine task calls them ---------- */

/* STOP_LOOP to the PS task, before the machine leaves ON. */
static void leave_on(machine_state_t next)
{
    if (REGS.byName.MACHINE_STATE == machine_state_ON)
    {
        // It has no place only if two STOP_LOOP messages wait already. If the PS task does not read
        // them, the heartbeat stops the loop.
        (void)task_send_urgent(task_id_PS, ps_message_STOP_LOOP, 0u);
    }
    machine_set_state(next);
}

static refusal_t do_off(void)
{
    leave_on(machine_state_OFF);
    return refusal_NONE;
}

static refusal_t do_standby(void)
{
    leave_on(machine_state_STANDBY);
    return refusal_NONE;
}

static refusal_t do_on(void)
{
    // The state first: the PS task starts the loop only in ON.
    machine_set_state(machine_state_ON);
    if (!task_send(task_id_PS, ps_message_START_LOOP, 0u))
    {
        machine_set_state(machine_state_STANDBY);
        return refusal_NO_PLACE;
    }
    return refusal_NONE;
}

/* The PS task first: it must forget its faults before the Supervisor looks at them. It has a
 * higher priority than this task, so it did its Reset when task_send() returns. If not, its
 * faults set their interlocks again. The Supervisor compares the count: a newer interlock than
 * this Reset ends it (TM15). */
static refusal_t do_reset(void)
{
    const uint32_t interlocks = event_interlock_count();

    return (task_send(task_id_PS, ps_message_RESET, 0u) &&
            task_send(task_id_SUPERVISOR, supervisor_message_RESET, interlocks)) ? refusal_NONE : refusal_NO_PLACE;
}

static refusal_t do_soft_interlock(void)
{
    return task_send_urgent(task_id_SUPERVISOR, supervisor_message_SET_SOFT_INTERLOCK, 0u) ? refusal_NONE : refusal_NO_PLACE;
}

/* The start functions of the other tasks check their own conditions, show the work in its
 * status register, and send the message. */
static refusal_t do_calibrate_adc_chip(void)     { return ana18b_start_work(ana18b_message_CALIBRATE_ADC_CHIP); }
static refusal_t do_calibrate_adc_firmware(void) { return ana18b_start_work(ana18b_message_CALIBRATE_ADC_FIRMWARE); }
static refusal_t do_configure_adc(void)          { return ana18b_start_work(ana18b_message_CONFIGURE_ADC); }
static refusal_t do_load_parameters(void)        { return flash_store_start_load(); }
static refusal_t do_install_firmware(void)       { return fw_update_start(fw_update_message_INSTALL_FIRMWARE); }
static refusal_t do_roll_back_firmware(void)     { return fw_update_start(fw_update_message_ROLL_BACK_FIRMWARE); }

/* ---- The rules ----------------------------------------------------------- */

#define IN(state)   (1uL << (machine_state_##state))
#define IN_ALL      (IN(OFF) | IN(STANDBY) | IN(ON) | IN(INTERLOCK))

typedef struct
{
    uint32_t    states;             /* the command is permitted in these states */
    bool        stops;              /* it can use the urgent places, and no older ON runs after it */
    refusal_t (*check)(void);       /* more conditions, or NULL */
    refusal_t (*action)(void);
    void      (*refused)(refusal_t why);    /* show a refusal in the status register, or NULL */
} machine_rule_t;

static const machine_rule_t m_rules[machine_message_COMMANDS] =
{
    [machine_message_GO_TO_OFF]              = { IN(STANDBY) | IN(ON),    true,  NULL,              do_off,                    NULL },
    [machine_message_GO_TO_STANDBY]          = { IN(OFF) | IN(ON),        true,  check_standby,     do_standby,                NULL },
    [machine_message_GO_TO_ON]               = { IN(STANDBY),             false, check_on,          do_on,                     NULL },
    [machine_message_RESET]                  = { IN_ALL,                  false, NULL,              do_reset,                  NULL },
    [machine_message_SET_SOFT_INTERLOCK]     = { IN_ALL,                  true,  NULL,              do_soft_interlock,         NULL },
    [machine_message_CALIBRATE_ADC_CHIP]     = { IN(OFF),                 false, check_calibration, do_calibrate_adc_chip,     NULL },
    [machine_message_CALIBRATE_ADC_FIRMWARE] = { IN(OFF),                 false, check_calibration, do_calibrate_adc_firmware, NULL },
    [machine_message_CONFIGURE_ADC]          = { IN(OFF) | IN(INTERLOCK), false, check_no_work,     do_configure_adc,          NULL },
    [machine_message_LOAD_PARAMETERS]        = { IN(OFF) | IN(INTERLOCK), false, check_no_work,     do_load_parameters,        flash_store_load_refused },
    [machine_message_INSTALL_FIRMWARE]       = { IN(OFF) | IN(INTERLOCK), false, check_no_work,     do_install_firmware,       fw_update_install_refused },
    [machine_message_ROLL_BACK_FIRMWARE]     = { IN(OFF) | IN(INTERLOCK), false, check_no_work,     do_roll_back_firmware,     fw_update_rollback_refused },
};

refusal_t machine_check(machine_message_t message)
{
    const machine_state_t now = REGS.byName.MACHINE_STATE;

    if (message >= machine_message_COMMANDS)
    {
        return refusal_NOT_AVAILABLE;
    }
    if ((now > machine_state_INTERLOCK) || ((m_rules[message].states & (1uL << now)) == 0u))
    {
        return refusal_STATE;
    }
    return (m_rules[message].check != NULL) ? m_rules[message].check() : refusal_NONE;
}

/* The answer to an interface: a task notification with its own index, so it does not disturb
 * another use. It holds the command and the reason. A late answer of an older command does
 * not have the number of the new one. */
#define ANSWER_INDEX        1u
#define ANSWER(command, why)    (((uint32_t)(command) << 8) | (uint32_t)(why))

refusal_t machine_command(machine_message_t message)
{
    const TaskHandle_t self = xTaskGetCurrentTaskHandle();
    uint32_t           answer;

    if (message >= machine_message_COMMANDS)
    {
        return refusal_NOT_AVAILABLE;
    }
    const machine_rule_t *rule = &m_rules[message];

    (void)xTaskNotifyStateClearIndexed(NULL, ANSWER_INDEX);
    if (!(rule->stops ? task_send_urgent(task_id_MACHINE, message, (uint32_t)(uintptr_t)self)
                      : task_send(task_id_MACHINE, message, (uint32_t)(uintptr_t)self)))
    {
        if (rule->refused != NULL)
        {
            rule->refused(refusal_NO_PLACE);
        }
        return refusal_NO_PLACE;
    }
    do
    {
        if (xTaskNotifyWaitIndexed(ANSWER_INDEX, 0u, 0u, &answer, pdMS_TO_TICKS(MACHINE_ANSWER_MS)) != pdTRUE)
        {
            return refusal_NO_ANSWER;
        }
    } while ((answer >> 8) != (uint32_t)message);

    return (refusal_t)(answer & 0xFFu);
}

/* A command, in the Machine task: check it, do it, and answer. */
static void do_command(const task_message_t *message)
{
    const machine_message_t command = (machine_message_t)message->type;
    const machine_rule_t   *rule    = &m_rules[command];
    refusal_t               why;

    if ((command == machine_message_GO_TO_ON) && task_message_is_old(task_id_MACHINE, message))
    {
        why = refusal_STATE;    // a stop or an interlock came after this ON: do not start
    }
    else
    {
        why = machine_check(command);
        if (why == refusal_NONE)
        {
            why = rule->action();
        }
    }
    if ((why != refusal_NONE) && (rule->refused != NULL))
    {
        rule->refused(why);
    }
    // The ANA18b task sends CONFIGURE_ADC with no value: it does not wait for an answer.
    if (message->value != 0u)
    {
        (void)xTaskNotifyIndexed((TaskHandle_t)(uintptr_t)message->value, ANSWER_INDEX, ANSWER(command, why), eSetValueWithOverwrite);
    }
}

/* ---- The task ------------------------------------------------------------ */

static void do_message(const task_message_t *message)
{
    switch (message->type)
    {
        case machine_message_POLL:
            m_poll_count++;
            break;
        case machine_message_SUPERVISOR_INTERLOCK_SET:
            // The Supervisor sent the STOP_LOOP to the PS task itself.
            machine_set_state(machine_state_INTERLOCK);
            break;
        case machine_message_PS_START_REFUSED:
            // The STOP_LOOP first: this message can be from an older ON.
            if (REGS.byName.MACHINE_STATE == machine_state_ON)
            {
                leave_on(machine_state_STANDBY);
            }
            break;
        case machine_message_SUPERVISOR_RESET_DONE:
            // The two messages of the Supervisor come in their sequence, so the last one is right.
            if (REGS.byName.MACHINE_STATE == machine_state_INTERLOCK)
            {
                machine_set_state(machine_state_OFF);
            }
            break;
        default:
            if (message->type < machine_message_COMMANDS)
            {
                do_command(message);
            }
            break;
    }
}

static void prvMachineTask( void *pvParameters )
{
    task_message_t message;

    ( void ) pvParameters;

    // Boot in OFF with the loop off (MT5). No automatic Reset: the latched
    // WARNINGS stay until the operator Reset.
    REGS.byName.CONTROL_MODE = control_mode_REMOTE;
    machine_set_state(machine_state_OFF);

    for( ;; )
    {
        if (task_receive(task_id_MACHINE, &message, portMAX_DELAY))
        {
            do_message(&message);
        }
    }
}

void task_app_machine_create(void)
{
    task_queue_create(task_id_MACHINE);
    /* Create the task that handles the State Machine. */
    if (xTaskCreate(prvMachineTask, MACHINE_TASK_NAME, MACHINE_TASK_STACK_SIZE, NULL, MACHINE_TASK_PRIORITY, &xCreatedMachineTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

/* ---- For the other tasks ------------------------------------------------- */

uint32_t machine_poll_count(void)
{
    return m_poll_count;
}

bool machine_allows_config(void)
{
    return (REGS.byName.MACHINE_STATE == machine_state_OFF) ||
           (REGS.byName.MACHINE_STATE == machine_state_INTERLOCK);
}

const char * machine_refusal_text(refusal_t why)
{
    static const char * const text[] =
    {
        [refusal_NONE]          = "no error",
        [refusal_STATE]         = "not permitted in this machine state",
        [refusal_INTERLOCK]     = "an interlock is active",
        [refusal_ANA_BOARD]     = "the ANA board does not answer or is not set up",
        [refusal_ADC_WORK]      = "an ADC calibration or an ADC setup runs",
        [refusal_PS]            = "the power supply is not ready (PS_STATUS)",
        [refusal_LOAD]          = "a Load of the parameters runs",
        [refusal_UPDATE]        = "a firmware download or installation runs",
        [refusal_PARAMETERS]    = "the ADC parameters do not permit it",
        [refusal_STORE_BUSY]    = "a Load or a Save is in progress",
        [refusal_STORE_OFFLINE] = "the parameter flash does not answer",
        [refusal_NO_IMAGE]      = "there is no firmware image for it",
        [refusal_CLOCK]         = "the time is not valid, or the clock does not run",
        [refusal_NO_PLACE]      = "too many commands wait, try again",
        [refusal_NOT_AVAILABLE] = "not available",
        [refusal_NO_ANSWER]     = "the Machine task does not answer: look at the state",
    };
    return ((uint32_t)why < (sizeof(text) / sizeof(text[0]))) ? text[why] : "";
}

machine_state_t get_machine_state(void)
{
    return REGS.byName.MACHINE_STATE;
}

const char * get_machine_state_string(void)
{
    return machine_state_name(REGS.byName.MACHINE_STATE);
}

const char * machine_state_name(uint32_t state)
{
    switch (state)
    {
        case machine_state_OFF:
            return "OFF";
        case machine_state_STANDBY:
            return "STANDBY";
        case machine_state_ON:
            return "ON";
        case machine_state_INTERLOCK:
            return "INTERLOCK";
        default:
            return "";
    }
}
