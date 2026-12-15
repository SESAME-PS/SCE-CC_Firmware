/*
 * regulator.c
 *
 * Created: 1/10/2019 1:57:03 PM
 *  Author: Sofian.jafar
 */ 

/* own header file */
#include "regulator.h"

/* Standard includes. */
#include <stdint.h>
#include <math.h>

/* app includes. */
#include "application_config.h"

#include "dsParameters.h"
#include "dsRegisters.h"
#include "supervisor.h"
#include "machine.h"
#include "crash_record.h"

// Task handle
TaskHandle_t        xCreatedRegulatorTask;

typedef struct {
    float V_PS_SETPOINT_previous;
}previous_setpoints_t;

static inline void update_setpoints(previous_setpoints_t* setpoints)
{
    //check if setpoints have changed
    if (setpoints->V_PS_SETPOINT_previous != REGS.byName.V_PS_SETPOINT)
    {
        //write_V_PS(REGS.byName.V_PS_SETPOINT);
        setpoints->V_PS_SETPOINT_previous = REGS.byName.V_PS_SETPOINT;
    }
}

static inline void zero_setpoints(previous_setpoints_t* setpoints)
{
    //write_I_PS(0);
    //write_V_PS(0);
    setpoints->V_PS_SETPOINT_previous = 0;
}

// this function will be triggered by Gun Trigger interrupt
static void triggerReceived(void)
{
    BaseType_t xHigherPriorityTaskWoken;

    /* xHigherPriorityTaskWoken must be initialised to pdFALSE.  If calling
    xTaskNotifyFromISR() unblocks the handling task, and the priority of
    the handling task is higher than the priority of the currently running task,
    then xHigherPriorityTaskWoken will automatically get set to pdTRUE. */
    xHigherPriorityTaskWoken = pdFALSE;

    /* Unblock the handling task so the task can perform any processing necessitated
    by the interrupt.  xHandlingTask is the task's handle, which was obtained
    when the task was created.  The handling task's 0th notification value
    is bitwise ORed with the interrupt status - ensuring bits that are already
    set are not overwritten. */
    xTaskNotifyFromISR( xCreatedRegulatorTask,
                               regulator_message_TRIG,
                               eSetValueWithOverwrite,
                               &xHigherPriorityTaskWoken );

    // increment trigger counter
    REGS.byName.TRIGGER_COUNT++;

    /* Force a context switch if xHigherPriorityTaskWoken is now set to pdTRUE.
    The macro used to do this is dependent on the port and may be called
    portEND_SWITCHING_ISR. */
    portYIELD_FROM_ISR( xHigherPriorityTaskWoken );
}

/**
 * Enable interrupt for handling SH_TRIG pin
 */
static void GUN_TRIGGER_EXT_INTR(void)
{
//  TODO: Enable the trigger once pin is decided    
// this seems to be required
//    ext_irq_enable(SH_TRIG);
//    ext_irq_disable(SH_TRIG);
//
//    // register ADC_READY() as callback function for interrupt
//    ext_irq_register(SH_TRIG, triggerReceived);
}

/*
 * The ragulator task.
 */
static void prvRegulatorTask( void *pvParameters );

void task_app_regulator_create(void)
{
    /* Create the task that handles the CLI. */
    if (xTaskCreate(prvRegulatorTask, REGULATOR_TASK_NAME, REGULATOR_TASK_STACK_SIZE, NULL, REGULATOR_TASK_PRIORITY, &xCreatedRegulatorTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}
/*-----------------------------------------------------------*/

static void prvRegulatorTask( void *pvParameters )
{
    /* this is to get around compiler complaining about improper type of variable 
     * complain from xTaskNotifyWait */
    union {
    uint32_t            xReceived_message;
    regulator_message_t Received_message;
    } message;

    // struct for holding the PI, all memebers are initialized to zero automatically
//    pi_controller_t pi_controller;

    // struct for holding previous setpoints of power supplies
    previous_setpoints_t prev_setpoints;
	
	prev_setpoints.V_PS_SETPOINT_previous = 0;

    REGS.byName.REGULATOR_STATE  = regulator_state_UNDEFINED;

    //  enable extrenal interupt for detecting the trigger
//    GUN_TRIGGER_EXT_INTR();
    
    for(;;)
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));
        
        switch (message.Received_message)
        {
            case regulator_message_OFF:
                if (REGS.byName.REGULATOR_STATE == regulator_state_STANDBY || 
                    REGS.byName.REGULATOR_STATE == regulator_state_RAMPINGUP ||
                    REGS.byName.REGULATOR_STATE == regulator_state_TRIGON)
                {
                    // here the regulator must ramp down the current then MACHINE will set power supplies off
                    REGS.byName.REGULATOR_STATE = regulator_state_RAMPINGDN;
                }
                break;
            case regulator_message_STANDBY:
                if (REGS.byName.REGULATOR_STATE == regulator_state_OFF)
                {
                    // zero all control loop variables
//                    reset_pi_controller(&pi_controller);

                    // set output values for power supplies
                    update_setpoints(&prev_setpoints);

                    // here the regulator must ramp up the current to standby values
                    REGS.byName.REGULATOR_STATE = regulator_state_RAMPINGUP;
                }
                else if (REGS.byName.REGULATOR_STATE == regulator_state_TRIGON)
                {
                    /* Controller goes back to standby mode, regulation will continue.
                    /  reset previous error only. */
//                    pi_controller.error_previous = 0;
                    // the regulator can directly switch to standby state and take over the regulation
                    REGS.byName.REGULATOR_STATE = regulator_state_STANDBY;
                }
                break;
            case regulator_message_TRIGON:
                if (REGS.byName.REGULATOR_STATE == regulator_state_STANDBY)
                {
                    //regulation will continue, do not reset all previous values
//                    pi_controller.error_previous = 0;
                    //reset triger counter
                    REGS.byName.TRIGGER_COUNT = 0;
                    // the regulator is in TRIGON and waits for interrupt based triggers
                    REGS.byName.REGULATOR_STATE = regulator_state_TRIGON;
                }
                break;
            case regulator_message_INTERLOCK:
                // set output values for power supplies to zeroes
                zero_setpoints(&prev_setpoints);

                REGS.byName.REGULATOR_STATE = regulator_state_OFF;
                break;
            case regulator_message_RESET:
                if (REGS.byName.REGULATOR_STATE == regulator_state_UNDEFINED)
                    REGS.byName.REGULATOR_STATE = regulator_state_OFF;
                break;            
            /* STANDBY, RAMPINGUP and RAMPINGDN regulation loop */
            case regulator_message_POLL:
                if ( (REGS.byName.REGULATOR_STATE == regulator_state_STANDBY) || 
                     (REGS.byName.REGULATOR_STATE == regulator_state_RAMPINGUP) ||
                     (REGS.byName.REGULATOR_STATE == regulator_state_RAMPINGDN) )
                {
                    /* PI loop runs for STANDBY, RAMPINGUP and RAMPINGDN*/
                    // check if regualtion registers changed, if yes update the controller parameters
//                    update_pi_controller(&pi_controller, STANDBY_CONTROLLER);

                    //check if setpoints have changed and apply changes
                    update_setpoints(&prev_setpoints);

                    /* Calculate the error for the regulation loop
                    /  get the value for the reference register if ramping up or in standby
                    /  set the reference to zero if ramping down */
                    if ( (REGS.byName.REGULATOR_STATE == regulator_state_STANDBY) || 
                         (REGS.byName.REGULATOR_STATE == regulator_state_RAMPINGUP) )
                        {
                            // TODO: Change reference to the correct register
                            // pi_controller.error  = REGS.byName.ref_register - read_I_HV();
                            // calculate difference in output value and limit it
//                            calculate_pi_controller_drive(&pi_controller);
                        }
                    else if (REGS.byName.REGULATOR_STATE == regulator_state_RAMPINGDN)
                        {
                            // ramp down the drive value by the maximum allowed dI/dt
//                            rampdown_pi_controller_drive(&pi_controller);
                        }

                    // write drive value to power supply
                    //write_I_PS(pi_controller.drive);

                    // write regulation values to registers
//                    update_pi_controller_drive_registers(&pi_controller);

                    /* measure resistance only if the expected output from the is more than 1A
                       This is done to remove the initial error from the voltage measurement */
//                    if (REGS.byName.DRIVE > 1)
                        REGS.byName.RESISTANCE = REGS.byName.V_PS_MEAS / REGS.byName.I_PS_MEAS;

                    // detect arrival at STANDBY state
                    // TODO: Change reference to the correct register
                    // if ( (REGS.byName.REGULATOR_STATE == regulator_state_RAMPINGUP) && 
                    //      (read_I_HV() > (REGS.byName.ref_register * 0.98)) )
                    // {
                    //     REGS.byName.REGULATOR_STATE = regulator_state_STANDBY;
                    // }
                    // detect arrival at off state
//                    else if ( (REGS.byName.REGULATOR_STATE == regulator_state_RAMPINGDN) &&
//                              (REGS.byName.DRIVE <= pi_controller.drive_diff_max) )
//                    {
//                        // set output values for power supplies to zeroes
//                        zero_setpoints(&prev_setpoints);
//
//                        REGS.byName.REGULATOR_STATE = regulator_state_OFF;
//
//                        // show that the output is not limited anymore
//                        unset_bit(REGS.byName.WARNINGS, dI_dt_LIMITED_WARNING_BIT);
//                    }
                }
                break;
            default:
                break;
        }
    }
}

regulator_state_t get_regulator_state(void)
{
    return REGS.byName.REGULATOR_STATE;
}

const char * get_regulator_state_string(void)
{
    switch (REGS.byName.REGULATOR_STATE)
    {
        case regulator_state_OFF:
            return "OFF";
            break;
        case regulator_state_RAMPINGUP:
            return "RAMPINGUP";
            break;
        case regulator_state_RAMPINGDN:
            return "RAMPINGDN";
            break;
        case regulator_state_STANDBY:
            return "STANDBY";
            break;
        case regulator_state_TRIGON:
            return "TRIGON";
            break;
        case regulator_state_UNDEFINED:
            return "UNDEFINED";
            break;
        default:
            return "";
            break;
    }
}
