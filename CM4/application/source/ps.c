/*
 * ps.c
 * 
 * This is a FreeRTOS task that handles the Power Supply
 *
 * Created: 6/13/2021 10:25:44 AM
 *  Author: Sofian.jafar
 */ 

/* Standard includes. */

#include "ps.h"

#include <stdint.h>

/* FreeRTOS+CLI includes. */
#include "FreeRTOS_CLI.h"

/* app includes. */
#include "application_config.h"
#include "application_pins.h"

#include "dsParameters.h"
#include "supervisor.h"
#include "dsRegisters.h"

#include "stdbool.h"
#include "crash_record.h"

// Task handle
TaskHandle_t    xCreatedPsTask;

// variable to store the transient state of the task
static volatile ps_state_t         ps_transient_state;

// variable to store control mode
static volatile ps_control_mode_t  ps_control_mode;

/*
 * The task handling the PS
 */
static void prvPSTask( void *pvParameters );

void task_app_ps_create(void)
{
    /* Create the task that handles the PS. */
    if (xTaskCreate(prvPSTask, PS_TASK_NAME, PS_TASK_STACK_SIZE, NULL, PS_TASK_PRIORITY, &xCreatedPsTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

static void prvPSTask( void *pvParameters )
{
    /* this is to get around compiler complaining about improper type of variable 
     * complain from xTaskNotifyWait */
    union {
    uint32_t        xReceived_message;
    ps_message_t   Received_message;
    } message;
    
    // a counter for transient timeout
    uint16_t        transient_counter = 0;

    bool            ON_mon;
    bool            MAINS_mon;
    bool            INTERLOCK_mon;
    bool            FAULT_mon;
    bool            CC_CV_mon;

    // initialize DACs
    // TODO: uncomment lines when DAC SPI is implemented
    //write_I_PS(0);
    //write_V_PS(0);

    // initialize outputs
    set_pin(LED_G_GPIO_Port, PS_OFF_CTRL     , false);	// low -> output open -> PS OFF command, does not accept ON command
    set_pin(LED_G_GPIO_Port, PS_ON_CTRL      , false);   // low -> output open -> PS ON command disabled (not necessary but nice to do)
    set_pin(LED_G_GPIO_Port, PS_INHBT_CTRL   , false);   // low -> output open -> Inhibit disabled (inhibit is connected correctly in SCE2-AGPS -> not used)
    set_pin(LED_G_GPIO_Port, PS_REMOTE_CTRL  , true);	// high -> output grounded -> PS is in remote mode 
    set_pin(LED_G_GPIO_Port, PS_INTERLOCK_CTRL  , true); // low -> output open -> interlock disabled
    
    // initialize state and control mode
    REGS.byName.PS_STATE      = ps_state_UNDEFINED;
    ps_control_mode    = ps_control_REMOTE;

    for( ;; )
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        // when in local mode only accept REMOTE, RESET and INTERLOCK messages
        if ( (ps_control_mode == ps_control_LOCAL) && 
             ( !( (message.Received_message == ps_message_REMOTE) || 
                  (message.Received_message == ps_message_INTERLOCK) || 
                  (message.Received_message == ps_message_RESET) ||
                  (message.Received_message == ps_message_POLL) ) ) )
        {
            continue;
        }

        switch (message.Received_message)
        {
            case ps_message_ON:
                if (REGS.byName.PS_STATE == ps_state_OFF)
                {       
                    set_pin(LED_G_GPIO_Port, PS_OFF_CTRL, true);    // high -> output grounded -> PS accepts ON command
                    set_pin(LED_G_GPIO_Port, PS_ON_CTRL , true);    // high -> output grounded -> PS ON command enabled
                    REGS.byName.PS_STATE      = ps_state_TRANSIENT;
                    ps_transient_state = ps_state_ON;
                    transient_counter   = 0;
                }
                break;
            case ps_message_OFF:
                if (REGS.byName.PS_STATE == ps_state_ON)
                {
                    set_pin(LED_G_GPIO_Port, PS_OFF_CTRL, false);     // low -> output open -> PS OFF command, does not accept ON command
                    set_pin(LED_G_GPIO_Port, PS_ON_CTRL , false);     // low -> output open -> PS ON command disabled (not necessary but nice to do)
                    REGS.byName.PS_STATE      = ps_state_TRANSIENT;
                    ps_transient_state = ps_state_OFF;
                    transient_counter   = 0;
                }
                break;
            case ps_message_REMOTE:
                if ( (REGS.byName.PS_STATE == ps_state_OFF) ||
                     (REGS.byName.PS_STATE == ps_state_INTERLOCK) ||
                     (REGS.byName.PS_STATE == ps_state_LOCAL) )
                {
                    set_pin(LED_G_GPIO_Port, PS_REMOTE_CTRL, true);    // high -> output grounded -> PS is in remote mode
                    ps_control_mode = ps_control_REMOTE;
                    // reset the task to set it to a known state after setting remote control
                    xTaskNotify(xCreatedPsTask, ps_message_RESET, eSetValueWithOverwrite);
                }
                break;
            case ps_message_LOCAL:
                if ( (REGS.byName.PS_STATE == ps_state_OFF) ||
                     (REGS.byName.PS_STATE == ps_state_INTERLOCK) )
                {
                    set_pin(LED_G_GPIO_Port, PS_REMOTE_CTRL, false);     // low -> output open -> PS is in local mode
                    REGS.byName.PS_STATE   = ps_state_LOCAL;   
                    ps_control_mode = ps_control_LOCAL;
                }
                break;
            case ps_message_INTERLOCK:
                set_pin(LED_G_GPIO_Port, PS_INTERLOCK_CTRL  , false);   // low -> output open -> PS interlock command
                set_pin(LED_G_GPIO_Port, PS_OFF_CTRL        , false);   // low -> output open -> PS OFF command, does not accept ON command
                set_pin(LED_G_GPIO_Port, PS_ON_CTRL         , false);   // low -> output open -> PS ON command disabled (not necessary but nice to do)
                // set output values for power supply
                // TODO: uncomment lines when DAC SPI is implemented
                //write_V_PS(0);
                //write_I_PS(0);
                REGS.byName.PS_STATE      = ps_state_TRANSIENT;
                ps_transient_state = ps_state_INTERLOCK;
                transient_counter   = 0;
                break;
            case ps_message_RESET:
                if ( (REGS.byName.PS_STATE == ps_state_INTERLOCK) || 
                     (REGS.byName.PS_STATE == ps_state_FAULT)     || 
                     (REGS.byName.PS_STATE == ps_state_TIMEOUT)   || 
                     (REGS.byName.PS_STATE == ps_state_UNDEFINED) ||
                     (REGS.byName.PS_STATE == ps_state_LOCAL) )
                {
                    set_pin(LED_G_GPIO_Port, PS_INTERLOCK_CTRL  , true);    // high -> output short -> PS interlock disabled
                    set_pin(LED_G_GPIO_Port, PS_OFF_CTRL        , false);   // low -> output open -> PS OFF command, does not accept ON command
                    set_pin(LED_G_GPIO_Port, PS_ON_CTRL         , false);   // low -> output open -> PS ON command disabled (not necessary but nice to do)
                    
                    // allow time for the power supply to reset the FAULT line
                    vTaskDelay(portTICK_RATE_MS * 100);

                    REGS.byName.PS_STATE      = ps_state_TRANSIENT;
                    ps_transient_state = ps_state_OFF;
                    transient_counter   = 0;
                }
                break;
            case ps_message_POLL:
                ON_mon          = get_pin(LED_G_GPIO_Port, PS_ON_MON);
                MAINS_mon       = !get_pin(LED_G_GPIO_Port, PS_MAINS_MON);
                INTERLOCK_mon   = !get_pin(LED_G_GPIO_Port, PS_INTERLOCK_MON);
                FAULT_mon       = !get_pin(LED_G_GPIO_Port, PS_FLT_MON);
                CC_CV_mon       = !get_pin(LED_G_GPIO_Port, PS_CC_CV_MON);

                if (ON_mon)
                    set_bit(REGS.byName.PS_STATUS, PS_STATUS_ON_BIT);
                else
                    unset_bit(REGS.byName.PS_STATUS, PS_STATUS_ON_BIT);
                
                if (MAINS_mon)
                    set_bit(REGS.byName.PS_STATUS, PS_STATUS_MAINS_BIT);
                else
                    unset_bit(REGS.byName.PS_STATUS, PS_STATUS_MAINS_BIT);

                if (INTERLOCK_mon)
                    set_bit(REGS.byName.PS_STATUS, PS_STATUS_INTERLOCK_BIT);
                else
                    unset_bit(REGS.byName.PS_STATUS, PS_STATUS_INTERLOCK_BIT);

                if (FAULT_mon)
                    set_bit(REGS.byName.PS_STATUS, PS_STATUS_FAULT_BIT);
                else
                    unset_bit(REGS.byName.PS_STATUS, PS_STATUS_FAULT_BIT);

                if (CC_CV_mon)
                    set_bit(REGS.byName.PS_STATUS, PS_STATUS_CC_CV_BIT);
                else
                    unset_bit(REGS.byName.PS_STATUS, PS_STATUS_CC_CV_BIT);

                if (REGS.byName.PS_STATE == ps_state_TRANSIENT)
                {
                    // check if power supply transitioned state within time limit
                    if (transient_counter >= PS_TRANSIENT_COUNT)
                    {
                        REGS.byName.PS_STATE      = ps_state_TIMEOUT;
                        ps_transient_state = ps_state_TIMEOUT;

                        setInterlock(PS_PS_FAULT_INTERLOCK_BIT);   // time-out: the PS did not answer
                    }

                    switch (ps_transient_state)
                    {
                        case ps_state_OFF:
                            if (ON_mon == false)
                            {
                                REGS.byName.PS_STATE = ps_transient_state;
                                // set output values for power supply
                                // TODO: uncomment lines when DAC SPI is implemented
                                //write_V_PS(0);
                                //write_I_PS(0);
                            }
                            break;
                        case ps_state_ON:
                            if (ON_mon == true)
                            {
                                REGS.byName.PS_STATE = ps_transient_state;
                            }
                            break;
                        case ps_state_INTERLOCK:
                            if (INTERLOCK_mon == true)
                            {
                                REGS.byName.PS_STATE = ps_transient_state;
                            }
                            break;
                        default:
                            break;
                    }
                    transient_counter++;
                }
                else if ( (REGS.byName.PS_STATE == ps_state_INTERLOCK) && (INTERLOCK_mon == false) )
                {
                    REGS.byName.PS_STATE = ps_state_UNDEFINED;
                }
                else if (REGS.byName.PS_STATE != ps_state_LOCAL)
                {
                    if ( (REGS.byName.PS_STATE == ps_state_ON) && (ON_mon == false) )
                    {
                        REGS.byName.PS_STATE = ps_state_UNDEFINED;
                    }
                    else if ( (REGS.byName.PS_STATE == ps_state_OFF) && (ON_mon == true) )
                    {
                        REGS.byName.PS_STATE = ps_state_UNDEFINED;
                    }
                }
                break;
            default:
                break;
        }
    }
}
/*-----------------------------------------------------------*/

ps_state_t get_ps_state(void)
{
    return REGS.byName.PS_STATE;
}

const char * get_ps_state_string(void)
{
    switch (REGS.byName.PS_STATE)
    {
        case ps_state_OFF:
            return "OFF";
            break;
        case ps_state_ON:
            return "ON";
            break;
        case ps_state_FAULT:
            return "FAULT";
            break;
        case ps_state_INTERLOCK:
            return "INTERLOCK";
            break;
        case ps_state_TRANSIENT:
            return "TRANSIENT";
            break;
        case ps_state_TIMEOUT:
            return "TIMEOUT";
            break;
        case ps_state_UNDEFINED:
            return "UNDEFINED";
            break;
        default:
            return "";
            break;
    }
}
