/*
 * supervisor.h
 * 
 * supervisor task for monitoring the different interlocks of the power supplies.
 * 
 * Created: 14/03/2021 02:00:31 PM
 *  Author: skjafar
 */ 


#ifndef SUPERVISOR_H_
#define SUPERVISOR_H_

#include <FreeRTOS.h>
#include <task.h>

#include <stdbool.h>

#include "apptypes.h"

// Task handle
extern TaskHandle_t        xCreatedSupervisorTask;

void                setInterlock( uint32_t interlock );
void                setWarning(uint32_t warnings);

/* False with an interlock, or after CM7 stopped in ON. */
bool                supervisor_permits_loop(void);

void                task_app_supervisor_create(void);

supervisor_state_t  get_supervisor_state(void);
const char *        get_supervisor_state_string(void);

#endif /* SUPERVISOR_H_ */