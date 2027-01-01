/*
 * console.h
 *
 * The common part of the text consoles (usb_console.c and TCPConsole.c): the
 * lock for one command at a time, the messages and the counters.
 */

#ifndef CONSOLE_H_
#define CONSOLE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Create the lock. Call it before the scheduler starts, and before a console. */
void console_create(void);

/* Longest input line of the USB and the TCP console, with its end byte. */
#define CONSOLE_LINE_SIZE       60

/* Messages of both consoles. */
extern const char * const pcConsoleLineTooLong;
extern const char * const pcConsoleBusy;

/* Time-outs of both consoles, for sys-stats. */
typedef struct
{
    uint32_t busy;      /* lines that did not run: the other console or the live page was busy */
    uint32_t dropped;   /* outputs that were cut: the client did not read */
} console_counters_t;

/* Send one part of an output. false: the client is lost or does not read. */
typedef bool (*console_send_t)(const char *text, void *context);

/* Run one command line, and send its output with send(). Only one console runs a
 * command at a time: wait at most CONSOLE_WAIT_MS for the other one, then send
 * pcConsoleBusy and return false. If a send fails, the command runs to its end with
 * no output, because the interpreter and the commands keep their state until then. */
bool console_run(const char *line, char *out, size_t size, console_send_t send, void *context);

/* Count a line that did not run, and an output that was cut. */
void console_count_busy(void);
void console_count_dropped(void);

console_counters_t console_counters(void);

#endif /* CONSOLE_H_ */
