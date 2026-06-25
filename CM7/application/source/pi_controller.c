/*
 * pi_controller.c
 *
 * Created: 2/24/2022 9:21:47 AM
 *  Author: Sofian.jafar
 */ 

/* own header file */
#include "pi_controller.h"

/* Standard includes. */
#include <stdint.h>
#include <math.h>

/* app includes. */
#include "application_config.h"

void reset_pi_controller(pi_controller_t *controller)
{
    // set all variables in the controller struct to zero    
    *controller = (pi_controller_t){0};

    // Write the values to corresponding registers
//    REGS.byName.DRIVE_DIFF = 0;
//    REGS.byName.ERROR = 0;
//    REGS.byName.DRIVE =0;
}

/* Called to read the control loop parameters from the registers */
void update_pi_controller(pi_controller_t *controller, controller_mode_t mode)
{
//    if (mode == STANDBY_CONTROLLER)
//    {
//        if ( (controller->kp         == REGS.byName.KP_STANDBY) &&
//             (controller->ki         == REGS.byName.KI_STANDBY) &&
//             (controller->di_dt_max  == REGS.byName.DI_DT_MAX) )
//        {
//            return;
//        }
//
//        controller->kp              = REGS.byName.KP_STANDBY;
//        controller->ki              = REGS.byName.KI_STANDBY;
//        controller->di_dt_max       = REGS.byName.DI_DT_MAX;
//        controller->period          = 1 / REGULATOR_STANDBY_FREQUENCY;
//    }
//    else if (mode == TRIGON_CONTROLLER)
//    {
//        if ( (controller->kp         == REGS.byName.KP_TRIG) &&
//             (controller->ki         == REGS.byName.KI_TRIG) &&
//             (controller->di_dt_max  == REGS.byName.DI_DT_MAX) &&
//             (controller->period     == REGS.byName.TRIG_PERIOD) )
//        {
//            return;
//        }
//
//        controller->kp              = REGS.byName.KP_TRIG;
//        controller->ki              = REGS.byName.KI_TRIG;
//        controller->di_dt_max       = REGS.byName.DI_DT_MAX;
//        controller->period          = REGS.byName.TRIG_PERIOD;
//    }
    
    // calculate maximum drive difference from the regulation period
    controller->drive_diff_max  = controller->di_dt_max * controller->period; 

    // calculate coefficients of the pi loop controller
    controller->k1 = controller->kp + ( controller->period * controller->ki );
    controller->k2 = -controller->kp;
}

/* Calculate the output of the regulation loop */
void calculate_pi_controller_drive(pi_controller_t *controller)
{
    // calculate difference in output value and limit it
    controller->drive_diff  = controller->k1 * controller->error + controller->k2 * controller->error_previous;

    controller->drive_diff_limited  = fminf(controller->drive_diff, controller->drive_diff_max);
    controller->drive_diff_limited  = fmaxf(controller->drive_diff_limited, -1 * controller->drive_diff_max);

    // calculate final output value and limit it
//    controller->drive       = controller->drive_previous + controller->drive_diff_limited;
//    controller->drive       = fminf(controller->drive, PARS.byName.I_FIL_MAX);
//    controller->drive       = fmaxf(controller->drive, PARS.byName.I_FIL_MIN);

    // Store values for the next iteration
    controller->error_previous  = controller->error;
    controller->drive_previous  = controller->drive;

//    // dI/dt warning detection
//    if (fabsf(controller->drive_diff) >= fabsf(controller->drive_diff_max))
//        set_bit(REGS.byName.WARNINGS, dI_dt_LIMITED_WARNING_BIT);
//    else
//        unset_bit(REGS.byName.WARNINGS, dI_dt_LIMITED_WARNING_BIT);
}

/* Ramp down the drive value with the biggest allowed dI/dt */
void rampdown_pi_controller_drive(pi_controller_t *controller)
{
    // Set difference in drive to maximum allowed value
    controller->drive_diff  = -1 * controller->drive_diff_max;

    controller->drive_diff_limited  = fminf(controller->drive_diff, controller->drive_diff_max);
    controller->drive_diff_limited  = fmaxf(controller->drive_diff_limited, -1 * controller->drive_diff_max);

    // calculate final output value and limit it
//    controller->drive       = controller->drive_previous + controller->drive_diff_limited;
//    controller->drive       = fminf(controller->drive, PARS.byName.I_FIL_MAX);
//    controller->drive       = fmaxf(controller->drive, PARS.byName.I_FIL_MIN);

    // Store values for the next iteration
    controller->error_previous  = controller->error;
    controller->drive_previous  = controller->drive;

//    // dI/dt warning detection
//    if (fabsf(controller->drive_diff) >= fabsf(controller->drive_diff_max))
//        set_bit(REGS.byName.WARNINGS, dI_dt_LIMITED_WARNING_BIT);
//    else
//        unset_bit(REGS.byName.WARNINGS, dI_dt_LIMITED_WARNING_BIT);
}

/* Write the values of the loop to registers */
void update_pi_controller_drive_registers(pi_controller_t *controller)
{
    // write regulation values to registers
//    REGS.byName.ERROR      = controller->error;
//    REGS.byName.DRIVE      = controller->drive;
//    REGS.byName.DRIVE_DIFF = controller->drive_diff_limited;
}
