/*
 * machine.h
 * 
 * State machine task, this is responsible for all state trsnsitions in the system.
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

/* The state rules (spec machine_task): the one source of truth.
 * machine_next_state(): true if the message is permitted now, with the state
 * after it in *next. No side effects. */
bool            machine_next_state(machine_message_t message, machine_state_t *next);
/* A system command: check the rules, then send the message to the Machine
 * task. True = accepted (reply OK). */
bool            machine_request(machine_message_t message);
/* Configuration changes (firmware install and rollback, Load Parameters,
 * ADC configure, the ANA board ADC setup) are permitted only in OFF or
 * INTERLOCK. The ADC calibration is stricter: OFF only (adc_cal_allowed()). */
bool            machine_allows_config(void);
const char *    get_machine_state_string(void);

#endif /* MACHINE_H_ */