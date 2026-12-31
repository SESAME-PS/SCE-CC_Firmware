/*
 * ps.h
 *
 * The PS task judges the power supply and the regulation (spec ps_task).
 * See ps.c.
 *
 * Created: 2/15/2021 11:25:23 AM
 *  Author: Sofian.jafar
 */


#ifndef PS_H_
#define PS_H_

#include <stdbool.h>
#include <stdint.h>

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"

#include "apptypes.h"

// Task handle
extern TaskHandle_t    xCreatedPsTask;

void            task_app_ps_create(void);

ps_state_t      get_ps_state(void);
const char *    get_ps_state_string(void);
/* The name of a state value. */
const char *    ps_state_name(uint32_t state);

/* True if ADC channel `ch` measures its input. In OFF, STANDBY and INTERLOCK,
 * the calibration source or a switch change can replace the input for a short
 * time (ADC_INPUT_SETTLING, IR5). In ON the check never stops. */
bool            ps_input_valid(uint32_t ch);

/* For the Supervisor */
uint32_t        ps_faults(void);            /* PS_STATUS_FAULT_* since the last Reset */
uint32_t        ps_poll_count(void);        /* finished polls, for the heartbeat */

/* A register or a parameter that CM7 uses changed: the PS task copies the settings
 * now. Call it after the write, also in a critical section. It does not wait. */
void            ps_settings_changed(void);

#endif /* PS_H_ */
