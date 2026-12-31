/*
 * task_message.h
 *
 * Commands between the tasks of CM4: one queue for each task, one message type,
 * and one set of functions. Spec: task_messages (TM1, TM7, TM9).
 *
 * Rules:
 * - The queue keeps the sequence of the messages. No message replaces another.
 * - TASK_QUEUE_URGENT places are only for task_send_urgent(). Thus a STOP_LOOP has a
 *   place when the commands and the polls fill the other places.
 * - An urgent message keeps its place in the sequence. It does not go to the
 *   front: if it did, an older Reset could clear a newer interlock.
 * - An urgent message makes all older messages of that queue "old". The receiver
 *   asks task_message_is_old() before it does a START_LOOP.
 * - No send function waits. Each one tells the sender if the message has a place.
 *
 * Use these functions only from tasks and timer callbacks, not from interrupts.
 */

#ifndef TASK_MESSAGE_H_
#define TASK_MESSAGE_H_

#include <stdbool.h>
#include <stdint.h>

#define TASK_QUEUE_LENGTH   6u      /* all places of a queue */
#define TASK_QUEUE_URGENT   2u      /* of these, only for task_send_urgent() */

/* The tasks that have a queue. */
typedef enum
{
    task_id_MACHINE = 0,
    task_id_SUPERVISOR,
    task_id_PS,
    task_id_ANA18B,
    task_id_FLASH_STORE,
    task_id_FW_UPDATE,
    task_id_COUNT
} task_id_t;

typedef struct
{
    uint32_t type;      /* 0 to 31, the enumeration of the receiver (apptypes.h) */
    uint32_t value;     /* for example the cause of a stop */
    uint32_t urgent;    /* count of the urgent messages when this one was sent */
} task_message_t;

/* Make the queue of a task. Call it before the first task can send to it. */
void task_queue_create(task_id_t task);

/* Send a message. False if there is no place or no queue: the receiver does not get it. */
bool task_send(task_id_t to, uint32_t type, uint32_t value);
/* The same, for a STOP_LOOP or a SUPERVISOR_INTERLOCK_SET: it can also use the urgent places. The
 * older messages are "old" also if this function returns false. */
bool task_send_urgent(task_id_t to, uint32_t type, uint32_t value);
/* Send only if this type does not wait already (POLL, COPY_SETTINGS). True if one
 * waits. Always use this function for such a type. */
bool task_send_once(task_id_t to, uint32_t type);

/* Wait for the next message, for ticks at most. False if none came. */
bool task_receive(task_id_t self, task_message_t *message, uint32_t ticks);

/* A newer urgent message was sent after this one. Do not do a START_LOOP then. */
bool task_message_is_old(task_id_t self, const task_message_t *message);

/* Messages that had no place since the start (sys-stats). Normally 0. */
uint32_t task_message_refused(void);

#endif /* TASK_MESSAGE_H_ */
