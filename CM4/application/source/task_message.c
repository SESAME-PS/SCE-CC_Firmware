/*
 * task_message.c
 *
 * Commands between the tasks of CM4. See task_message.h.
 * Spec: task_messages
 */

#include "task_message.h"

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include "crash_record.h"

typedef struct
{
    QueueHandle_t     handle;
    uint32_t          waiting;  /* one bit for each type of task_send_once() that waits */
    volatile uint32_t urgent;   /* count of the urgent messages */
} task_queue_t;

static task_queue_t m_queues[task_id_COUNT];
static uint32_t     m_refused = 0u; /* messages with no place */

/* The queue of a task, or NULL if the task has none. */
static task_queue_t *find_queue(uint32_t task)
{
    return ((task < task_id_COUNT) && (m_queues[task].handle != NULL)) ? &m_queues[task] : NULL;
}

/* Put a message into a queue, but keep keep_free places free. Call it in a
 * critical section: the check and the send must not be separated. The send does
 * not wait. A task switch that it causes occurs after the critical section. */
static bool put(task_queue_t *queue, task_message_t *message, UBaseType_t keep_free)
{
    message->urgent = queue->urgent;
    if ((uxQueueSpacesAvailable(queue->handle) > keep_free) &&
        (xQueueSend(queue->handle, message, 0u) == pdPASS))
    {
        return true;
    }
    m_refused++;
    return false;
}

static bool send(task_id_t to, uint32_t type, uint32_t value, bool urgent)
{
    task_queue_t   *queue   = find_queue(to);
    task_message_t  message = { .type = type, .value = value };
    bool            sent;

    if (queue == NULL)
    {
        return false;
    }

    taskENTER_CRITICAL();
    if (urgent)
    {
        queue->urgent++;            // also if there is no place: no older START_LOOP runs
    }
    sent = put(queue, &message, urgent ? 0u : TASK_QUEUE_URGENT);
    taskEXIT_CRITICAL();

    return sent;
}

void task_queue_create(task_id_t task)
{
    configASSERT((task < task_id_COUNT) && (m_queues[task].handle == NULL));
    m_queues[task].handle = xQueueCreate(TASK_QUEUE_LENGTH, sizeof(task_message_t));
    if (m_queues[task].handle == NULL)
    {
        CREATE_FAILED();    /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

bool task_send(task_id_t to, uint32_t type, uint32_t value)
{
    return send(to, type, value, false);
}

bool task_send_urgent(task_id_t to, uint32_t type, uint32_t value)
{
    return send(to, type, value, true);
}

bool task_send_once(task_id_t to, uint32_t type)
{
    task_queue_t   *queue   = find_queue(to);
    task_message_t  message = { .type = type };
    bool            waits;

    configASSERT(type < 32u);
    if (queue == NULL)
    {
        return false;
    }

    taskENTER_CRITICAL();
    waits = (queue->waiting & (1u << type)) != 0u;
    if (!waits)
    {
        waits = put(queue, &message, TASK_QUEUE_URGENT);
        if (waits)
        {
            queue->waiting |= (1u << type);
        }
    }
    taskEXIT_CRITICAL();

    return waits;
}

bool task_receive(task_id_t self, task_message_t *message, uint32_t ticks)
{
    task_queue_t *queue = find_queue(self);

    configASSERT(queue != NULL);
    if (xQueueReceive(queue->handle, message, ticks) != pdPASS)
    {
        return false;
    }

    // From here, task_send_once() sends this type again. A call before this line
    // sends nothing, but the receiver did not start its work yet: no value is lost.
    if (message->type < 32u)
    {
        taskENTER_CRITICAL();
        queue->waiting &= ~(1u << message->type);
        taskEXIT_CRITICAL();
    }
    return true;
}

uint32_t task_message_refused(void)
{
    return m_refused;
}

bool task_message_is_old(task_id_t self, const task_message_t *message)
{
    const task_queue_t *queue = find_queue(self);

    configASSERT(queue != NULL);
    return message->urgent != queue->urgent;
}
