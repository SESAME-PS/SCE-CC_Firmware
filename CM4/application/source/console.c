/*
 * console.c
 *
 * The common part of the text consoles: only one console runs a command at a
 * time. The consoles are in usb_console.c and TCPConsole.c.
 */

#include "console.h"

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "FreeRTOS_CLI.h"

#include "application_config.h"
#include "crash_record.h"

/* The command interpreter: held for one complete command (console_run()). */
static SemaphoreHandle_t                m_command_mutex;
static console_counters_t               m_counters;

const char * const pcConsoleLineTooLong = "Line too long. The maximum is 59 characters.\r\n";
const char * const pcConsoleBusy        = "Console busy. Send the line again.\r\n";

void console_create(void)
{
    m_command_mutex = xSemaphoreCreateMutex();
    if (m_command_mutex == NULL)
    {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

void console_count_dropped(void)
{
    taskENTER_CRITICAL();
    m_counters.dropped++;
    taskEXIT_CRITICAL();
}

void console_count_busy(void)
{
    taskENTER_CRITICAL();
    m_counters.busy++;
    taskEXIT_CRITICAL();
}

console_counters_t console_counters(void)
{
    taskENTER_CRITICAL();
    const console_counters_t copy = m_counters;
    taskEXIT_CRITICAL();
    return copy;
}

bool console_run(const char *line, char *out, size_t size, console_send_t send, void *context)
{
    BaseType_t more;
    bool       reads = true;

    if (xSemaphoreTake(m_command_mutex, pdMS_TO_TICKS(CONSOLE_WAIT_MS)) != pdTRUE)
    {
        console_count_busy();
        (void)send(pcConsoleBusy, context);
        return false;
    }

    // Each call gives the next part of the output, until it returns pdFALSE. Do not
    // stop before that: the next command would continue this one.
    do
    {
        out[0] = '\0';
        more = FreeRTOS_CLIProcessCommand(line, out, size);
        if (reads)
        {
            reads = send(out, context);
        }
    } while (more != pdFALSE);

    (void)xSemaphoreGive(m_command_mutex);
    return true;
}
