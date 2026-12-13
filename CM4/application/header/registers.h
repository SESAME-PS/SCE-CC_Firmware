/*
 * registers.h
 *
 * Created: 3/16/2021 1:51:40 PM
 *  Author: Sofian
 */ 


#ifndef REGISTERS_H_
#define REGISTERS_H_

#include "apptypes.h"
#include "dsParameters.h"

/*************************************
         functions prototypes
 ************************************/
void init_Registers(void);

/*
 * Update each register that starts from a parameter value. Called at boot
 * (dsInitializeRegisters) and after each parameter load (flash_store.c
 * do_load, inside its critical section): keep it short and do not block.
 */
void registers_parameters_loaded(const ds_parameters_t *pars);

#endif /* REGISTERS_H_ */
