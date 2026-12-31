/*
 * machine_rules_host_test.c
 *
 * Host test of machine.c: the rules of the commands, and what the Machine task does
 * with each message. No board is necessary. Run it with machine_rules_host_test.sh.
 * Spec: task_messages (S7, S8).
 *
 * machine.c is included. The other tasks are simulated: each condition is a variable,
 * and each sent message goes to a list. An interface that waits for its answer lets the Machine run.
 *
 * With -DS6_CODE the rule part runs with the code before S7 (it has no reasons and no
 * rule for Load, install and rollback).
 */
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "machine.h"
#include "ana18b.h"
#include "flash_store.h"
#include "fw_update.h"
#include "ps.h"
#include "supervisor.h"
#include "task_message.h"

__typeof__(REGS) REGS;

static int m_checks, m_fails;
static void check(bool ok, const char *text)
{
    m_checks++;
    if (!ok) { m_fails++; printf("FAIL %s\n", text); }
}

/* ---- The simulated tasks -------------------------------------------------- */
static struct { bool supervisor, ana, working, loading, installing, accept, place, hangs; ps_state_t ps; } m_is;
static uint32_t m_interlock_count;

supervisor_state_t get_supervisor_state(void) { return m_is.supervisor ? supervisor_state_OK : supervisor_state_INTERLOCK; }
ps_state_t get_ps_state(void) { return m_is.ps; }
bool ana18b_ready(void) { return m_is.ana; }
bool ana18b_is_working(void) { return m_is.working; }
uint32_t event_interlock_count(void) { return m_interlock_count; }
TickType_t xTaskGetTickCount(void) { return 0u; }
void task_queue_create(task_id_t task) { (void)task; }
BaseType_t xTaskCreate(TaskFunction_t f, const char *n, int s, void *p, int q, TaskHandle_t *h)
{ (void)f; (void)n; (void)s; (void)p; (void)q; (void)h; return pdPASS; }

/* The conditions that all rules use, as a number, so that both versions have the same sequence. */
#define CONDITIONS  (2 * 2 * 2 * 4)
static void set_conditions(int n)
{
    memset(&m_is, 0, sizeof(m_is));
    m_is.supervisor = (n & 1) != 0;
    m_is.ana        = (n & 2) != 0;
    m_is.working    = (n & 4) != 0;
    m_is.ps         = (ps_state_t)(n >> 3);
    m_is.accept     = true;
    m_is.place      = true;
}
static const machine_state_t m_states[] = { machine_state_OFF, machine_state_STANDBY, machine_state_ON, machine_state_INTERLOCK };

/* The rules, written a second time from the documents: true if the command is permitted. */
static bool expected(machine_message_t message, machine_state_t now)
{
    const bool ready = m_is.supervisor && m_is.ana && !m_is.working;

    switch (message)
    {
        case machine_message_GO_TO_OFF:               return (now == machine_state_STANDBY) || (now == machine_state_ON);
        case machine_message_GO_TO_STANDBY:           return (now == machine_state_ON) || ((now == machine_state_OFF) && ready);
        case machine_message_GO_TO_ON:                return (now == machine_state_STANDBY) && ready &&
                                                       ((m_is.ps == ps_state_READY) || (m_is.ps == ps_state_RUNNING));
        case machine_message_RESET:
        case machine_message_SET_SOFT_INTERLOCK:    return true;
        case machine_message_CALIBRATE_ADC_CHIP:
        case machine_message_CALIBRATE_ADC_FIRMWARE:return (now == machine_state_OFF) && !m_is.working && (m_is.ps != ps_state_RUNNING);
        case machine_message_CONFIGURE_ADC:         return ((now == machine_state_OFF) || (now == machine_state_INTERLOCK)) && !m_is.working;
        default:                                return false;
    }
}
static const machine_message_t m_commands[] =
{
    machine_message_GO_TO_OFF, machine_message_GO_TO_STANDBY, machine_message_GO_TO_ON, machine_message_RESET, machine_message_SET_SOFT_INTERLOCK,
    machine_message_CALIBRATE_ADC_CHIP, machine_message_CALIBRATE_ADC_FIRMWARE, machine_message_CONFIGURE_ADC,
};

#ifdef S6_CODE
bool task_send(task_id_t to, task_id_t from, uint8_t type, uint32_t value, uint16_t *number) { (void)to; (void)from; (void)type; (void)value; (void)number; return true; }
bool task_send_urgent(task_id_t to, task_id_t from, uint8_t type, uint32_t value, uint16_t *number) { return task_send(to, from, type, value, number); }
bool task_receive(task_id_t self, task_message_t *message, uint32_t ticks) { (void)self; (void)message; (void)ticks; return false; }
bool task_message_is_old(task_id_t self, const task_message_t *message) { (void)self; (void)message; return false; }
bool ana18b_start_work(ana18b_message_t message) { (void)message; return true; }
#include "machine.c"
static bool permitted(machine_message_t message) { machine_state_t next; return machine_next_state(message, &next); }
#else

/* ---- The messages: a queue for the Machine, and a list of the sent messages ---- */
typedef struct { task_id_t to; uint32_t type, value; bool urgent; } sent_t;
static sent_t         m_sent[16];
static unsigned       m_sent_count, m_in, m_out;
static task_message_t m_queue[16];
static uint32_t       m_urgent;     /* count of the urgent messages to the Machine */
static jmp_buf        m_empty;
static int            m_refused_calls;
static refusal_t      m_refused_why;
static uint32_t       m_cause;      /* the Supervisor finds this interlock at its Reset */

static void run(void);
static void supervisor(uint32_t type, uint32_t value);

static bool put(task_id_t to, uint32_t type, uint32_t value, bool urgent)
{
    if ((to == task_id_MACHINE) && urgent) { m_urgent++; }
    if (!m_is.place) { return false; }
    if (to == task_id_MACHINE) { m_queue[m_in++] = (task_message_t){ .type = type, .value = value, .urgent = m_urgent }; }
    else                       { m_sent[m_sent_count++] = (sent_t){ to, type, value, urgent }; }
    if (to == task_id_SUPERVISOR) { supervisor(type, value); }  /* its priority is higher: it runs at once */
    return true;
}
bool task_send(task_id_t to, uint32_t type, uint32_t value) { return put(to, type, value, false); }
bool task_send_urgent(task_id_t to, uint32_t type, uint32_t value) { return put(to, type, value, true); }
bool task_message_is_old(task_id_t self, const task_message_t *message) { (void)self; return message->urgent != m_urgent; }
bool task_receive(task_id_t self, task_message_t *message, uint32_t ticks)
{
    (void)self; (void)ticks;
    if (m_out == m_in) { longjmp(m_empty, 1); }     /* the task has nothing to do: back to the test */
    *message = m_queue[m_out++];
    return true;
}
bool flash_store_is_loading(void) { return m_is.loading; }
bool fw_update_is_working(void) { return m_is.installing; }
refusal_t ana18b_start_work(ana18b_message_t m)
{
    if (!m_is.accept) { return refusal_PARAMETERS; }
    m_is.working = task_send(task_id_ANA18B, m, 0u);
    return m_is.working ? refusal_NONE : refusal_NO_PLACE;
}
refusal_t flash_store_start_load(void)
{
    if (!m_is.accept || m_is.loading) { return refusal_STORE_BUSY; }
    m_is.loading = task_send(task_id_FLASH_STORE, flash_store_message_LOAD_PARAMETERS, 0u);
    return m_is.loading ? refusal_NONE : refusal_NO_PLACE;
}
refusal_t fw_update_start(fw_update_message_t m)
{
    if (!m_is.accept) { return refusal_NO_IMAGE; }
    m_is.installing = task_send(task_id_FW_UPDATE, m, 0u);
    return m_is.installing ? refusal_NONE : refusal_NO_PLACE;
}
static void refused(refusal_t why) { m_refused_calls++; m_refused_why = why; }
void flash_store_load_refused(refusal_t why) { refused(why); }
void fw_update_install_refused(refusal_t why) { refused(why); }
void fw_update_rollback_refused(refusal_t why) { refused(why); }

/* The Supervisor, as supervisor_reset() and enter_interlock(). */
static void supervisor(uint32_t type, uint32_t value)
{
    if (type == supervisor_message_SET_SOFT_INTERLOCK)
    {
        m_interlock_count++;
        if (m_is.supervisor) { m_is.supervisor = false; (void)task_send_urgent(task_id_MACHINE, machine_message_SUPERVISOR_INTERLOCK_SET, 0u); }
    }
    else if ((type == supervisor_message_RESET) && (value == m_interlock_count) && (m_cause == 0u))
    {
        m_is.supervisor = true;
        (void)task_send(task_id_MACHINE, machine_message_SUPERVISOR_RESET_DONE, 0u);
    }
}

/* The answer of the Machine. m_late: an answer that is there already. */
static uint32_t m_answer; static bool m_answered; static int m_answers;
#define SELF ((TaskHandle_t)(uintptr_t)0x1000u)
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return SELF; }
BaseType_t xTaskNotifyStateClearIndexed(TaskHandle_t t, UBaseType_t i) { (void)t; (void)i; m_answered = false; return pdTRUE; }
BaseType_t xTaskNotifyIndexed(TaskHandle_t t, UBaseType_t i, uint32_t value, int action)
{
    check(t == SELF && i == 1u && action == eSetValueWithOverwrite, "the answer goes to the task that sent the command");
    m_answer = value; m_answered = true; m_answers++;
    return pdPASS;
}
static uint32_t m_late;
BaseType_t xTaskNotifyWaitIndexed(UBaseType_t i, uint32_t c1, uint32_t c2, uint32_t *value, TickType_t t)
{
    (void)i; (void)c1; (void)c2; (void)t;
    if (m_late != 0u) { *value = m_late; m_late = 0u; return pdTRUE; }
    if (!m_is.hangs) { run(); }
    *value = m_answer;
    const bool got = m_answered; m_answered = false;
    return got ? pdTRUE : pdFALSE;
}

#include "machine.c"
static bool permitted(machine_message_t message) { return machine_check(message) == refusal_NONE; }

/* All good: the supply can start. */
static void begin(machine_state_t state)
{
    set_conditions(3 + (ps_state_READY << 3));
    m_sent_count = m_in = m_out = 0u;
    m_urgent = 0u; m_refused_calls = 0; m_cause = 0u; m_late = 0u; m_answers = 0;
    m_is.supervisor = state != machine_state_INTERLOCK;
    REGS.byName.MACHINE_STATE = state;
}
/* The Machine task handles all messages that wait. */
static void run(void)
{
    if (setjmp(m_empty) == 0)
    {
        task_message_t message;
        while (task_receive(task_id_MACHINE, &message, 0u)) { do_message(&message); }
    }
}
static bool sent(unsigned i, task_id_t to, uint32_t type, bool urgent)
{
    return (i < m_sent_count) && (m_sent[i].to == to) && (m_sent[i].type == type) && (m_sent[i].urgent == urgent);
}
static bool in(machine_state_t state) { return REGS.byName.MACHINE_STATE == state; }
/* A command of a second client: it waits in the queue, and the first client does not see its answer. */
static void queue(machine_message_t message, bool urgent) { (void)put(task_id_MACHINE, message, 0u, urgent); }

/* Load, install and rollback, and what each work blocks. */
static void test_new_rules(void)
{
    for (unsigned s = 0; s < 4u; s++)
    {
        const bool safe = (m_states[s] == machine_state_OFF) || (m_states[s] == machine_state_INTERLOCK);
        for (int n = 0; n < CONDITIONS * 4; n++)
        {
            set_conditions(n % CONDITIONS);
            m_is.loading    = ((n / CONDITIONS) & 1) != 0;
            m_is.installing = ((n / CONDITIONS) & 2) != 0;
            REGS.byName.MACHINE_STATE = m_states[s];
            const bool free = !m_is.loading && !m_is.installing;

            check(permitted(machine_message_LOAD_PARAMETERS) == (safe && !m_is.working && free), "Load");
            check(permitted(machine_message_INSTALL_FIRMWARE) == (safe && !m_is.working && free), "install");
            check(permitted(machine_message_ROLL_BACK_FIRMWARE) == (safe && !m_is.working && free), "rollback");
            check(permitted(machine_message_GO_TO_OFF) == expected(machine_message_GO_TO_OFF, m_states[s]), "OFF: nothing blocks it");
            check(permitted(machine_message_SET_SOFT_INTERLOCK) && permitted(machine_message_RESET), "soft interlock and Reset: always");
            check(permitted(machine_message_GO_TO_STANDBY) == (expected(machine_message_GO_TO_STANDBY, m_states[s]) && (free || (m_states[s] == machine_state_ON))),
                  "STANDBY: not during a Load or an installation, but always from ON");
            check(permitted(machine_message_CONFIGURE_ADC) == (expected(machine_message_CONFIGURE_ADC, m_states[s]) && free), "ADC setup: not during a Load or an installation");
            check(permitted(machine_message_CALIBRATE_ADC_CHIP) == (expected(machine_message_CALIBRATE_ADC_CHIP, m_states[s]) && free), "calibration: not during a Load or an installation");
        }
    }
    REGS.byName.MACHINE_STATE = 999u;
    check(!permitted(machine_message_GO_TO_OFF), "a state that is not known: refused");
    REGS.byName.MACHINE_STATE = machine_state_OFF;
    for (uint32_t m = machine_message_COMMANDS; m <= machine_message_POLL; m++)
    {
        check(machine_command((machine_message_t)m) == refusal_NOT_AVAILABLE, "an interface cannot send a message of a task");
    }
}

static void test_reasons(void)
{
    begin(machine_state_OFF);     check(machine_check(machine_message_GO_TO_ON) == refusal_STATE, "ON in OFF: the state");
    begin(machine_state_OFF);     m_is.supervisor = false; m_is.ana = false; check(machine_check(machine_message_GO_TO_STANDBY) == refusal_INTERLOCK, "an interlock is the first reason");
    begin(machine_state_OFF);     m_is.ana = false;      check(machine_check(machine_message_GO_TO_STANDBY) == refusal_ANA_BOARD, "the ANA board");
    begin(machine_state_OFF);     m_is.working = true;   check(machine_check(machine_message_GO_TO_STANDBY) == refusal_ADC_WORK, "ADC work");
    begin(machine_state_OFF);     m_is.loading = true;   check(machine_check(machine_message_GO_TO_STANDBY) == refusal_LOAD, "a Load");
    begin(machine_state_OFF);     m_is.installing = true; check(machine_check(machine_message_GO_TO_STANDBY) == refusal_UPDATE, "an installation");
    begin(machine_state_STANDBY); m_is.ps = ps_state_NOT_READY; check(machine_check(machine_message_GO_TO_ON) == refusal_PS, "the PS task");
    begin(machine_state_OFF);     m_is.ps = ps_state_RUNNING; check(machine_check(machine_message_CALIBRATE_ADC_CHIP) == refusal_PS, "calibration: the loop still runs");
    for (int i = 0; i <= refusal_NO_ANSWER; i++) { check(machine_refusal_text((refusal_t)i)[0] != '\0', "each reason has a text"); }
}

/* What an interface gets: the Machine did the command, or the reason. */
static void test_requests(void)
{
    begin(machine_state_OFF); m_is.accept = false;
    check(machine_command(machine_message_CALIBRATE_ADC_CHIP) == refusal_PARAMETERS && m_sent_count == 0u && !m_is.working, "calibration: the parameters do not permit it");
    begin(machine_state_ON);
    check(machine_command(machine_message_LOAD_PARAMETERS) == refusal_STATE && m_refused_calls == 1 && !m_is.loading, "Load in ON: refused, the store is not reserved");
    begin(machine_state_OFF);
    check(machine_command(machine_message_LOAD_PARAMETERS) == refusal_NONE && m_is.loading && m_refused_calls == 0, "Load in OFF: at the answer, the store is reserved");
    check(machine_command(machine_message_LOAD_PARAMETERS) == refusal_LOAD && m_refused_calls == 1 && m_is.loading, "a second Load: refused, the first one stays");
    check(machine_command(machine_message_INSTALL_FIRMWARE) == refusal_LOAD && !m_is.installing, "an installation during a Load: refused");
    begin(machine_state_OFF);
    check(machine_command(machine_message_CALIBRATE_ADC_CHIP) == refusal_NONE && m_is.working, "calibration: at the answer, the work is marked");
    check(machine_command(machine_message_INSTALL_FIRMWARE) == refusal_ADC_WORK && !m_is.installing && m_refused_why == refusal_ADC_WORK, "an installation during a calibration: refused");
    begin(machine_state_OFF);
    check(machine_command(machine_message_INSTALL_FIRMWARE) == refusal_NONE && machine_command(machine_message_GO_TO_STANDBY) == refusal_UPDATE && in(machine_state_OFF), "STANDBY during an installation: refused");
    begin(machine_state_OFF); m_is.place = false;
    check(machine_command(machine_message_LOAD_PARAMETERS) == refusal_NO_PLACE && m_refused_calls == 1 && !m_is.loading && m_in == 0u, "no place at the Machine: refused, and shown");
    begin(machine_state_OFF); m_is.accept = false;
    check(machine_command(machine_message_INSTALL_FIRMWARE) == refusal_NO_IMAGE && m_refused_calls == 1, "install with no image");

    /* The answer: none, late, and only one for each command. */
    begin(machine_state_OFF); m_is.hangs = true;
    check(machine_command(machine_message_GO_TO_STANDBY) == refusal_NO_ANSWER, "the Machine hangs: no answer");
    begin(machine_state_STANDBY); m_late = ((uint32_t)machine_message_LOAD_PARAMETERS << 8) | refusal_LOAD;
    check(machine_command(machine_message_GO_TO_ON) == refusal_NONE && in(machine_state_ON) && m_answers == 1, "a late answer of an older command does not count");
    begin(machine_state_OFF); queue(machine_message_CONFIGURE_ADC, false); run();
    check(m_answers == 0 && m_is.working, "the ANA18b task gets no answer");
}

static void test_task(void)
{
    /* The state commands. */
    begin(machine_state_OFF); (void)machine_command(machine_message_GO_TO_STANDBY); run();
    check(in(machine_state_STANDBY) && m_sent_count == 0u, "OFF to STANDBY: no message to the PS task");
    begin(machine_state_STANDBY); (void)machine_command(machine_message_GO_TO_ON); run();
    check(in(machine_state_ON) && m_sent_count == 1u && sent(0, task_id_PS, ps_message_START_LOOP, false), "ON: a START");
    begin(machine_state_ON); (void)machine_command(machine_message_GO_TO_OFF); run();
    check(in(machine_state_OFF) && m_sent_count == 1u && sent(0, task_id_PS, ps_message_STOP_LOOP, true), "OFF: a STOP, urgent");
    begin(machine_state_ON); m_is.working = m_is.loading = true; m_is.supervisor = false; (void)machine_command(machine_message_GO_TO_STANDBY); run();
    check(in(machine_state_STANDBY) && sent(0, task_id_PS, ps_message_STOP_LOOP, true), "ON to STANDBY: nothing blocks the STOP");

    /* A stop after an ON that waits: no START. */
    begin(machine_state_STANDBY); queue(machine_message_GO_TO_ON, false); queue(machine_message_GO_TO_OFF, true); run();
    check(in(machine_state_OFF) && m_sent_count == 0u, "ON, OFF: the loop does not start");

    /* A START that the PS task refuses, also a late one. */
    begin(machine_state_ON); (void)task_send(task_id_MACHINE, machine_message_PS_START_REFUSED, 0u); run();
    check(in(machine_state_STANDBY) && sent(0, task_id_PS, ps_message_STOP_LOOP, true), "START refused: STOP, then STANDBY");
    begin(machine_state_OFF); (void)task_send(task_id_MACHINE, machine_message_PS_START_REFUSED, 0u); run();
    check(in(machine_state_OFF) && m_sent_count == 0u, "START refused, but the state is OFF already: nothing");
    begin(machine_state_STANDBY); queue(machine_message_GO_TO_ON, false); m_is.place = false; run();
    check(in(machine_state_STANDBY), "no place for the START: back to STANDBY");

    /* The Reset: PS task, then the Supervisor with the count, then OFF. */
    begin(machine_state_INTERLOCK); m_interlock_count = 7u;
    check(machine_command(machine_message_RESET) == refusal_NONE, "Reset: accepted"); run();
    check(m_sent_count == 2u && sent(0, task_id_PS, ps_message_RESET, false) && sent(1, task_id_SUPERVISOR, supervisor_message_RESET, false) && m_sent[1].value == 7u,
          "Reset: the PS task first, then the Supervisor with the count");
    check(in(machine_state_OFF), "then OFF");
    begin(machine_state_INTERLOCK); m_cause = 1u; (void)machine_command(machine_message_RESET); run();
    check(in(machine_state_INTERLOCK), "the cause is still there: INTERLOCK");
    begin(machine_state_ON); (void)machine_command(machine_message_RESET); run();
    check(in(machine_state_ON), "a Reset in ON (warnings) does not change the state");

    /* A soft interlock near a Reset, in each sequence of two clients: the last command is right. */
    begin(machine_state_INTERLOCK); queue(machine_message_RESET, false); queue(machine_message_SET_SOFT_INTERLOCK, true); run();
    check(in(machine_state_INTERLOCK) && !m_is.supervisor, "Reset, soft interlock: INTERLOCK");
    begin(machine_state_INTERLOCK); queue(machine_message_SET_SOFT_INTERLOCK, true); queue(machine_message_RESET, false); run();
    check(in(machine_state_OFF) && m_is.supervisor, "soft interlock, Reset: OFF");
    begin(machine_state_INTERLOCK); queue(machine_message_RESET, false); queue(machine_message_SET_SOFT_INTERLOCK, true); queue(machine_message_RESET, false); run();
    check(in(machine_state_OFF) && m_is.supervisor, "Reset, soft interlock, Reset: OFF");
    begin(machine_state_ON); queue(machine_message_SET_SOFT_INTERLOCK, true); queue(machine_message_RESET, false); run();
    check(in(machine_state_OFF) && m_is.supervisor, "ON, soft interlock, Reset: OFF");

    /* Load, against STANDBY, from two clients in both sequences. Only one of them occurs. */
    begin(machine_state_OFF); queue(machine_message_LOAD_PARAMETERS, false); queue(machine_message_GO_TO_STANDBY, true); run();
    check(in(machine_state_OFF) && m_sent_count == 1u && sent(0, task_id_FLASH_STORE, flash_store_message_LOAD_PARAMETERS, false), "Load, STANDBY: only the Load");
    begin(machine_state_OFF); queue(machine_message_GO_TO_STANDBY, true); queue(machine_message_LOAD_PARAMETERS, false); run();
    check(in(machine_state_STANDBY) && m_sent_count == 0u && !m_is.loading && m_refused_why == refusal_STATE, "STANDBY, Load: only STANDBY");

    /* Work for the other tasks. */
    begin(machine_state_OFF); (void)machine_command(machine_message_CALIBRATE_ADC_FIRMWARE); (void)machine_command(machine_message_CONFIGURE_ADC); run();
    check(m_sent_count == 1u && sent(0, task_id_ANA18B, ana18b_message_CALIBRATE_ADC_FIRMWARE, false), "two ADC works: only the first one");
    begin(machine_state_INTERLOCK); (void)machine_command(machine_message_INSTALL_FIRMWARE); run();
    check(m_sent_count == 1u && sent(0, task_id_FW_UPDATE, fw_update_message_INSTALL_FIRMWARE, false), "install: to the update task");
    begin(machine_state_OFF); (void)machine_command(machine_message_ROLL_BACK_FIRMWARE); run();
    check(m_sent_count == 1u && sent(0, task_id_FW_UPDATE, fw_update_message_ROLL_BACK_FIRMWARE, false), "rollback: to the update task");
    begin(machine_state_ON); (void)machine_command(machine_message_SET_SOFT_INTERLOCK); run();
    check(m_sent_count == 1u && sent(0, task_id_SUPERVISOR, supervisor_message_SET_SOFT_INTERLOCK, true), "soft interlock: to the Supervisor, urgent");
    const uint32_t polls = machine_poll_count();
    begin(machine_state_OFF); (void)task_send(task_id_MACHINE, machine_message_POLL, 0u); (void)task_send(task_id_MACHINE, 31u, 0u); run();
    check(machine_poll_count() == polls + 1u && in(machine_state_OFF), "a poll; a message that is not known: nothing");
}
#endif

static void test_rules(void)
{
    int different = 0, yes = 0, all = 0;

    for (unsigned c = 0; c < sizeof(m_commands) / sizeof(m_commands[0]); c++)
    {
        for (unsigned s = 0; s < 4u; s++)
        {
            for (int n = 0; n < CONDITIONS; n++)
            {
                set_conditions(n);
                REGS.byName.MACHINE_STATE = m_states[s];
                const bool is = permitted(m_commands[c]);
                all++;
                yes += is;
                different += (is != expected(m_commands[c], m_states[s]));
            }
        }
    }
    printf("rules: %d cases, %d permitted, %d different from the expected rules\n", all, yes, different);
    check(different == 0, "each command, each state, each condition");
}

int main(void)
{
    test_rules();
#ifndef S6_CODE
    test_new_rules();
    test_reasons();
    test_requests();
    test_task();
#endif
    printf("%d checks, %d failures\n", m_checks, m_fails);
    return m_fails != 0;
}
