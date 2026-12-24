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

/* True if the DC link is high enough for ON: not below DC_LINK_LOW_INTERLOCK_VAL,
 * or this interlock is disabled (limit 0, or INTERLOCKS_MASK). */
bool                supervisor_dc_link_ok(void);

void                task_app_supervisor_create(void);

supervisor_state_t  get_supervisor_state(void);
const char *        get_supervisor_state_string(void);

#endif /* SUPERVISOR_H_ */