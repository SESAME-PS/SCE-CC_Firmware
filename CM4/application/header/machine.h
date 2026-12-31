/*
 * machine.h
 * 
 * The Machine task: the states, and the commands of all interfaces.
 * 
 * Created: 2/17/2021 9:45:24 AM
 *  Author: Sofian.jafar
 */ 


#ifndef MACHINE_H_
#define MACHINE_H_

#include "apptypes.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdbool.h>

// Task handle
extern TaskHandle_t    xCreatedMachineTask;

void            task_app_machine_create(void);

machine_state_t get_machine_state(void);

/* A command of an interface: send it to the Machine task and wait for its answer, normally
 * less than 1 ms. This is the only way for a command. refusal_NONE = accepted: the Machine
 * did its part, and the status register shows the work. Else the reason, and nothing occurs.
 * refusal_NO_ANSWER after MACHINE_ANSWER_MS: the Machine is late or hangs, and it can still do
 * the command. Do not call it from the Machine task or before the scheduler starts. */
refusal_t       machine_command(machine_message_t message);
/* Only the check, for a display: is this command permitted now? It changes nothing. */
refusal_t       machine_check(machine_message_t message);
/* The reason as text, for the consoles. */
const char *    machine_refusal_text(refusal_t why);
/* Polls of the Machine task: its sign of life for the Supervisor (TM16). */
uint32_t        machine_poll_count(void);
/* Changes of the configuration are
 * permitted only in OFF or INTERLOCK. For a display. */
bool            machine_allows_config(void);
const char *    get_machine_state_string(void);
/* The name of a state value. */
const char *    machine_state_name(uint32_t state);

#endif /* MACHINE_H_ */