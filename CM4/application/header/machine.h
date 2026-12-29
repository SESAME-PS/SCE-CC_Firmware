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
/* Why a system command is refused now (spec tcp_control_panel, TP11). It reads
 * the same rule table and conditions as machine_next_state(), and it changes
 * nothing. If more than one condition fails, it gives the first one. */
typedef enum
{
    machine_refusal_NONE = 0,       // the command is permitted now
    machine_refusal_STATE,          // no rule for this command in this state
    machine_refusal_SUPERVISOR,     // an interlock is active (the Supervisor is not ON)
    machine_refusal_ANA_BOARD,      // the ANA board does not answer, or is not set up
    machine_refusal_ADC_CAL,        // an ADC calibration runs
    machine_refusal_PS,             // the PS task does not permit a start: PS_STATUS gives the reason
    machine_refusal_CONDITION       // another condition of the rule
} machine_refusal_t;
machine_refusal_t machine_refusal(machine_message_t message);
/* Configuration changes (firmware install and rollback, Load Parameters,
 * ADC configure, the ANA board ADC setup) are permitted only in OFF or
 * INTERLOCK. The ADC calibration is stricter: OFF only (adc_cal_allowed()). */
bool            machine_allows_config(void);
const char *    get_machine_state_string(void);
/* The name of a state value. */
const char *    machine_state_name(uint32_t state);

#endif /* MACHINE_H_ */