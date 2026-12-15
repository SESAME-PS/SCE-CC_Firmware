/*
 * machine.c
 * 
 * State machine task, this is responsible for all state trsnsitions in the system.
 * 
 * Created: 2/17/2021 9:45:39 AM
 *  Author: Sofian.jafar
 */ 

/* Standard includes. */

#include "machine.h"

#include <stdint.h>
#include <string.h>
#include <stdlib.h>

/* FreeRTOS+CLI includes. */
#include "FreeRTOS_CLI.h"

/* app includes. */
#include "application_config.h"

#include "logger.h"
#include "regulator.h"
#include "supervisor.h"
#include "ps.h"
#include "dsRegisters.h"
#include "crash_record.h"

// Task handle
TaskHandle_t    xCreatedMachineTask;

// variable to store the transient state of the task
static machine_state_t          machine_transient_state;

/*
 * The task handling the State Machine task
 */
static void prvMachineTask( void *pvParameters );

void task_app_machine_create(void)
{
    /* Create the task that handles the State Machine. */
    if (xTaskCreate(prvMachineTask, MACHINE_TASK_NAME, MACHINE_TASK_STACK_SIZE, NULL, MACHINE_TASK_PRIORITY, &xCreatedMachineTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

static void prvMachineTask( void *pvParameters )
{
    /* this is to get around compiler complaining about improper type of variable 
     * complain from xTaskNotifyWait */
    union {
    uint32_t            xReceived_message;
    machine_message_t   Received_message;
    } message;
    
    // a counter for transient timeout
    uint16_t            transient_counter = 0;

    // initialize tasks
    
    // initialize state to OFF
    REGS.byName.MACHINE_STATE      = machine_state_UNDEFINED;
    machine_transient_state = machine_state_UNDEFINED;

    REGS.byName.CONTROL_MODE       = control_mode_REMOTE;

    // auto reset after half a second
    vTaskDelay(portTICK_PERIOD_MS * 500);
    xTaskNotify(xCreatedMachineTask  , machine_message_RESET   , eSetValueWithOverwrite);


    for( ;; )
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        // if system is in local mode the only accepted commands are REMOTE and INTERLOCK
        if ( (REGS.byName.CONTROL_MODE == control_mode_LOCAL) && 
             ( !( (message.Received_message == machine_message_REMOTE) || 
                  (message.Received_message == machine_message_INTERLOCK) || 
                  (message.Received_message == machine_message_RESET) ||
                  (message.Received_message == machine_message_POLL) ) ) )
        {
            continue;
        }

        switch (message.Received_message)
        {
            case machine_message_OFF:
                if ( (REGS.byName.MACHINE_STATE == machine_state_STANDBY) || (REGS.byName.MACHINE_STATE == machine_state_RAMPINGUP) || (REGS.byName.MACHINE_STATE == machine_state_TRIGON) )
                {
                    // here the regulator must ramp down the current then MACHINE will set power supplies off
                    
                    // notify functions with overwrite, this way the state machine has superiority over other notifications
                    xTaskNotify(xCreatedRegulatorTask  , regulator_message_OFF    , eSetValueWithOverwrite);

                    REGS.byName.MACHINE_STATE          = machine_state_RAMPINGDN;
                    machine_transient_state     = REGS.byName.MACHINE_STATE;
                }
                break;
            case machine_message_STANDBY:
                if (REGS.byName.MACHINE_STATE == machine_state_OFF)
                {
                    // here the regulator must ramp up the current
                    
                    // notify functions with overwrite, this way the state machine has superiority over other notifications
                    xTaskNotify(xCreatedPsTask         , ps_message_ON            , eSetValueWithOverwrite);
                    xTaskNotify(xCreatedRegulatorTask   , regulator_message_STANDBY , eSetValueWithOverwrite);
                    xTaskNotify(xCreatedLoggerTask      , logger_message_START      , eSetValueWithOverwrite);
                    
                    REGS.byName.MACHINE_STATE          = machine_state_RAMPINGUP;
                    machine_transient_state     = REGS.byName.MACHINE_STATE;
                }
                else if (REGS.byName.MACHINE_STATE == machine_state_TRIGON)
                {
                    // here the regulator swicthes state from TRIGON to STANDBY regualtion
                    // notify regulator task
                    xTaskNotify(xCreatedRegulatorTask   , regulator_message_STANDBY , eSetValueWithOverwrite);

                    REGS.byName.MACHINE_STATE          = machine_state_STANDBY;
                    machine_transient_state     = REGS.byName.MACHINE_STATE;
                }
                break;
            case machine_message_TRIGON:
                if (REGS.byName.MACHINE_STATE == machine_state_STANDBY)
                {
                    // here the regulator must ramp up the filament current and regulate the Gun current
                    
                    // notify functions with overwrite, this way the state machine has superiority over other notifications
                    xTaskNotify(xCreatedRegulatorTask   , regulator_message_TRIGON , eSetValueWithOverwrite);
                    
                    REGS.byName.MACHINE_STATE          = machine_state_TRIGON;
                    machine_transient_state     = REGS.byName.MACHINE_STATE;
                }
                break;
            case machine_message_INTERLOCK:
                // notify tasks
                xTaskNotify(xCreatedPsTask         , ps_message_INTERLOCK        , eSetValueWithOverwrite);
                xTaskNotify(xCreatedRegulatorTask   , regulator_message_INTERLOCK  , eSetValueWithOverwrite);
                xTaskNotify(xCreatedLoggerTask      , logger_message_INTERLOCK     , eSetValueWithOverwrite);

                REGS.byName.MACHINE_STATE              = machine_state_INTERLOCK;
                machine_transient_state         = REGS.byName.MACHINE_STATE;
                break;
            case machine_message_RESET:
                if ( (REGS.byName.MACHINE_STATE == machine_state_INTERLOCK) || 
                     (REGS.byName.MACHINE_STATE == machine_state_UNDEFINED) || 
                     (REGS.byName.MACHINE_STATE == machine_state_TIMEOUT)   ||
                     (REGS.byName.MACHINE_STATE == machine_state_LOCAL) )
                {
                    /* if the system in local mode set it back to remote
                     * the power supplies do not reset the FAULT line if they are in Local mode
                     * and this allows the device to always go back to a known state of remote */
                    if (REGS.byName.CONTROL_MODE == control_mode_LOCAL)
                    {
                        // notify functions with overwrite, this way the state machine has superiority over other notifications
                        xTaskNotify(xCreatedPsTask , ps_message_REMOTE     , eSetValueWithOverwrite);
                        
                        REGS.byName.CONTROL_MODE = control_mode_REMOTE;
                    }
                    
                    vTaskDelay(portTICK_RATE_MS * 20);

                    /* Now process the RESET command */
                    
                    /* notify functions with overwrite, this way the state machine has superiority over other notifications */
                    xTaskNotify(xCreatedPsTask         , ps_message_RESET         , eSetValueWithOverwrite);
                    xTaskNotify(xCreatedSupervisorTask  , supervisor_message_RESET  , eSetValueWithOverwrite);
                    xTaskNotify(xCreatedLoggerTask      , logger_message_RESET      , eSetValueWithOverwrite);
                    xTaskNotify(xCreatedRegulatorTask   , regulator_message_RESET   , eSetValueWithOverwrite);

                    REGS.byName.MACHINE_STATE          = machine_state_RESET;
                    machine_transient_state     = machine_state_OFF;
                    transient_counter           = 0;
                }
                else
                {
                    // This only sends a reset message to the supervisor to reset warnings
                    xTaskNotify(xCreatedSupervisorTask  , supervisor_message_RESET  , eSetValueWithOverwrite);
                }
                break;
            case machine_message_REMOTE:
                if (REGS.byName.CONTROL_MODE == control_mode_LOCAL)
                {
                    // Simply reset the machine task as it sets the device back to remote if found in local mode.
                    // notify functions with overwrite, this way the state machine has superiority over other notifications
                    xTaskNotify(xCreatedMachineTask, machine_message_RESET, eSetValueWithOverwrite);
                }
                break;
            case machine_message_LOCAL:
                if ( (REGS.byName.MACHINE_STATE == machine_state_OFF) || (REGS.byName.MACHINE_STATE == machine_state_INTERLOCK) )
                {
                    // notify functions with overwrite, this way the state machine has superiority over other notifications
                    xTaskNotify(xCreatedPsTask , ps_message_LOCAL     , eSetValueWithOverwrite);
                    
                    REGS.byName.MACHINE_STATE      = machine_state_LOCAL;
                    machine_transient_state = REGS.byName.MACHINE_STATE;
                    REGS.byName.CONTROL_MODE       = control_mode_LOCAL;
                }
                break;
            case machine_message_POLL:
                // read task status and process

                if (REGS.byName.MACHINE_STATE != machine_transient_state)
                {
                    // check if power supply transitioned state within time limit
                    if (transient_counter >= MACHINE_TRANSIENT_COUNT)
                    {
                        REGS.byName.MACHINE_STATE       = machine_state_TIMEOUT;
                        machine_transient_state  = REGS.byName.MACHINE_STATE;
                    }

                    switch (machine_transient_state)
                    {
                        case machine_state_OFF:
                        case machine_state_INTERLOCK:
                            if ( (get_regulator_state() == regulator_state_OFF) &&
                                 (get_ps_state()       == ps_state_OFF) )
                            {
                                REGS.byName.MACHINE_STATE = machine_transient_state;
                            }
                            break;
                        default:
                            break;
                    }
                    transient_counter++;
                }

                switch (REGS.byName.MACHINE_STATE)
                {
                    case machine_state_RAMPINGUP:
                        if (get_regulator_state() == regulator_state_STANDBY)
                        {
                            REGS.byName.MACHINE_STATE      = machine_state_STANDBY;
                            machine_transient_state = REGS.byName.MACHINE_STATE;
                        }
                        break;
                    case machine_state_RAMPINGDN:
                        if (get_regulator_state() == regulator_state_OFF)
                        {
                            REGS.byName.MACHINE_STATE      = machine_state_OFF;
                            machine_transient_state = REGS.byName.MACHINE_STATE;

                            // notify tasks to go to off state
                            xTaskNotify(xCreatedPsTask  , ps_message_OFF   , eSetValueWithOverwrite);
                        }
                        break;
                    default:
                        break;
                }
                break;
            default:
                break;
        }
    }
}
/*-----------------------------------------------------------*/

machine_state_t get_machine_state(void)
{
    return REGS.byName.MACHINE_STATE;
}

const char * get_machine_state_string(void)
{
    switch (REGS.byName.MACHINE_STATE)
    {
        case machine_state_OFF:
            return "OFF";
            break;
        case machine_state_RAMPINGUP:
            return "RAMPINGUP";
            break;
        case machine_state_RAMPINGDN:
            return "RAMPINGDN";
            break;
        case machine_state_STANDBY:
            return "STANDBY";
            break;
        case machine_state_TRIGON:
            return "TRIGON";
            break;
        case machine_state_INTERLOCK:
            return "INTERLOCK";
            break;
        case machine_state_RESET:
            return "RESET";
            break;
        case machine_state_TIMEOUT:
            return "TIMEOUT";
            break;
        case machine_state_UNDEFINED:
            return "UNDEFINED";
            break;
        default:
            return "";
            break;
    }
}
