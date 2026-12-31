/*
 * task_message_host_test.c
 *
 * Host test of task_message.c (commands between tasks). No board is necessary.
 * Run it with task_message_host_test.sh. Spec: task_messages (T13).
 *
 * A simulated FreeRTOS queue replaces the kernel. It also checks that each send
 * is in a critical section and does not wait. The .c file is included, so that
 * each case can start with empty queues.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "task_message.h"

/* ---- The simulated kernel ------------------------------------------------ */
typedef struct { unsigned length, size, count; uint8_t *data; } sim_queue_t;
typedef sim_queue_t  *QueueHandle_t;
typedef unsigned long UBaseType_t;
typedef long          BaseType_t;
#define pdPASS  1
#define pdFAIL  0

static int  m_checks, m_fails, m_critical, m_create_failed, m_asserts;
static bool m_no_memory;

#define configASSERT(x)         do { if (!(x)) { m_asserts++; } } while (0)
#define CREATE_FAILED()         (m_create_failed++)
#define taskENTER_CRITICAL()    (m_critical++)
#define taskEXIT_CRITICAL()     (m_critical--)

static void check(bool ok, const char *text)
{
    m_checks++;
    if (!ok) { m_fails++; printf("FAIL %s\n", text); }
}
static QueueHandle_t xQueueCreate(unsigned length, unsigned size)
{
    if (m_no_memory) { return NULL; }
    sim_queue_t *q = calloc(1, sizeof(*q));
    q->length = length; q->size = size; q->data = malloc((size_t)length * size);
    return q;
}
static UBaseType_t uxQueueSpacesAvailable(QueueHandle_t q)
{
    if (m_critical != 1) { check(false, "the places are read out of a critical section"); }
    return q->length - q->count;
}
static BaseType_t xQueueSend(QueueHandle_t q, const void *item, uint32_t ticks)
{
    if ((m_critical != 1) || (ticks != 0u)) { check(false, "a send waits, or is out of a critical section"); }
    if (q->count == q->length) { return pdFAIL; }
    memcpy(&q->data[(size_t)q->count * q->size], item, q->size);
    q->count++;
    return pdPASS;
}
static BaseType_t xQueueReceive(QueueHandle_t q, void *item, uint32_t ticks)
{
    (void)ticks;
    if (m_critical != 0) { check(false, "a receive is in a critical section"); }
    if (q->count == 0u) { return pdFAIL; }
    memcpy(item, q->data, q->size);
    q->count--;
    memmove(q->data, &q->data[q->size], (size_t)q->count * q->size);
    return pdPASS;
}

#include "task_message.c"

/* ---- Help functions ------------------------------------------------------ */
enum { START, STOP, RESET, SETTINGS, POLL, KINDS };
#define PS  task_id_PS
#define MC  task_id_MACHINE

static void boot(void)
{
    for (int i = 0; i < task_id_COUNT; i++)
    {
        if (m_queues[i].handle != NULL) { free(m_queues[i].handle->data); free(m_queues[i].handle); }
    }
    memset(m_queues, 0, sizeof(m_queues));
    task_queue_create(PS);
    task_queue_create(MC);
}
static bool send_kind(int kind)
{
    if (kind == STOP) { return task_send_urgent(PS, STOP, 0u); }
    if (kind >= SETTINGS) { return task_send_once(PS, (uint8_t)kind); }
    return task_send(PS, (uint8_t)kind, 0u);
}

/* ---- The cases ----------------------------------------------------------- */

/* All sequences of 3 messages. The receiver runs after each possible number of
 * messages, so it reads 0 to 3 of them late. A model gives the correct result. */
static void test_sequences(void)
{
    int cases = 0, bad_sequence = 0, bad_loop = 0, bad_once = 0;

    for (int code = 0; code < KINDS * KINDS * KINDS; code++)
    {
        const int kind[3] = { code % KINDS, (code / KINDS) % KINDS, code / (KINDS * KINDS) };

        for (int reads = 0; reads < 8; reads++)     /* bit n: the receiver runs after message n */
        {
            int want[3], want_n = 0, got_n = 0;
            bool loop = false, want_loop = false;

            boot();
            for (int i = 0; i < 3; i++)
            {
                bool waits = false;

                for (int k = got_n; k < want_n; k++) { waits = waits || (want[k] == kind[i]); }
                if (!((kind[i] >= SETTINGS) && waits)) { want[want_n++] = kind[i]; }
                if (!send_kind(kind[i])) { bad_once++; }

                /* The last command of START and STOP decides. */
                if (kind[i] == START) { want_loop = true; }
                if (kind[i] == STOP)  { want_loop = false; }

                if (((reads >> i) & 1) || (i == 2))
                {
                    task_message_t m;

                    while (task_receive(PS, &m, 0u))
                    {
                        if ((got_n >= want_n) || ((int)m.type != want[got_n])) { bad_sequence++; }
                        else { got_n++; }
                        if ((m.type == START) && !task_message_is_old(PS, &m))
                        {
                            /* R5: no start while a newer stop waits. */
                            for (int k = got_n; k < want_n; k++) { if (want[k] == STOP) { bad_loop++; } }
                            loop = true;
                        }
                        if (m.type == STOP) { loop = false; }
                    }
                    if ((got_n != want_n) || (loop != want_loop)) { bad_loop++; }
                }
            }
            cases++;
        }
    }
    printf("sequences: %d cases\n", cases);
    check(bad_sequence == 0, "all messages arrive, in sequence");
    check(bad_loop == 0,     "the last START or STOP decides, and no START runs before a waiting STOP");
    check(bad_once == 0,     "each message of a sequence has a place");
}

static void test_full(void)
{
    task_message_t m;
    int n = 0, stops = 0;

    boot();
    while (task_send(PS, RESET, 0u)) { n++; }
    check(n == 4, "4 places for commands");
    check(!task_send_once(PS, POLL), "a POLL gets an error when the 4 places are full");
    check(m_queues[PS].waiting == 0u, "a refused POLL is not marked as waiting");
    check(task_send_urgent(PS, STOP, 7u), "a STOP has a place in a full queue");
    check(task_send_urgent(PS, STOP, 8u), "a second STOP has a place");
    check(!task_send_urgent(PS, STOP, 9u), "a third STOP gets an error");
    check(!task_send(PS, START, 0u), "a START gets an error in a full queue");
    while (task_receive(PS, &m, 0u)) { if (m.type == STOP) { stops++; check(m.value == 6u + (uint32_t)stops, "value and sequence of the STOPs"); } }
    check(stops == 2, "both STOPs arrive");
    check(task_send_once(PS, POLL), "a POLL has a place again");

    /* A START, then a STOP that has no place: the START must not run. */
    boot();
    check(task_send(PS, START, 0u), "START");
    for (int i = 0; i < 5; i++) { (void)task_send_urgent(PS, RESET, 0u); }
    check(!task_send_urgent(PS, STOP, 0u), "no place for the STOP");
    check(task_receive(PS, &m, 0u) && (m.type == START) && task_message_is_old(PS, &m), "the START is old");
    while (task_receive(PS, &m, 0u)) { }
    check(task_send(PS, START, 0u) && task_receive(PS, &m, 0u) && !task_message_is_old(PS, &m), "a START after the STOP is not old");
}

static void test_once(void)
{
    task_message_t m;

    boot();
    for (int i = 0; i < 20; i++) { check(task_send_once(PS, POLL) && task_send_once(PS, SETTINGS), "a second POLL or SETTINGS is not an error"); }
    check(m_queues[PS].handle->count == 2u, "only one POLL and one SETTINGS wait");
    check(task_receive(PS, &m, 0u) && (m.type == POLL), "the POLL");
    check(task_send_once(PS, SETTINGS) && (m_queues[PS].handle->count == 1u), "the SETTINGS still waits");
    check(task_send_once(PS, POLL) && (m_queues[PS].handle->count == 2u), "a POLL that was read can wait again");
    check(task_send_once(MC, POLL) && (m_queues[MC].handle->count == 1u), "each queue has its own marks");
}

static void test_no_task(void)
{
    boot();
    check(!task_send(task_id_ANA18B, RESET, 0u) && !task_send_urgent(task_id_ANA18B, STOP, 0u) &&
          !task_send_once(task_id_ANA18B, POLL), "a task with no queue: an error, no crash");
    check(!task_send(task_id_COUNT, RESET, 0u), "no task: an error");
    check((m_asserts == 0) && (m_create_failed == 0), "no assert in all cases before");
    m_no_memory = true;
    task_queue_create(task_id_ANA18B);
    m_no_memory = false;
    check(m_create_failed == 1, "no memory for the queue: CREATE_FAILED");
}

int main(void)
{
    check(sizeof(task_message_t) == 12u, "a message has 12 bytes");
    test_sequences();
    test_full();
    test_once();
    test_no_task();
    boot();
    for (int i = 0; i < task_id_COUNT; i++) { if (m_queues[i].handle != NULL) { free(m_queues[i].handle->data); free(m_queues[i].handle); } }
    check(m_critical == 0, "each critical section ends");
    printf("%d checks, %d failed\n", m_checks, m_fails);
    return (m_fails == 0) ? 0 : 1;
}
