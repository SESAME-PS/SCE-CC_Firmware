/*
 * pi_controller.h
 *
 * Created: 2/24/2022 9:21:29 AM
 *  Author: Sofian.jafar
 */ 


#ifndef PI_CONTROLLER_H_
#define PI_CONTROLLER_H_

#include "apptypes.h"

// Struct for holding PI controller parameters
typedef struct {
    float kp;
    float ki;
    float k1;
    float k2;
    float period;
    float di_dt_max;
    float drive_diff_max;
    float error;
    float error_previous;
    float drive_diff;
    float drive_diff_limited;
    float drive;
    float drive_previous;
}pi_controller_t;

typedef enum {
    STANDBY_CONTROLLER,
    TRIGON_CONTROLLER
}controller_mode_t;

void reset_pi_controller(pi_controller_t *controller);

/* Called to read the control loop parameters from the registers */
void update_pi_controller(pi_controller_t *controller, controller_mode_t mode);

/* Calculate the output of the regulation loop */
void calculate_pi_controller_drive(pi_controller_t *controller);

/* Ramp down the drive value with the biggest allowed dI/dt */
void rampdown_pi_controller_drive(pi_controller_t *controller);

/* Write the values of the loop to registers */
void update_pi_controller_drive_registers(pi_controller_t *controller);

#endif /* PI_CONTROLLER_H_ */