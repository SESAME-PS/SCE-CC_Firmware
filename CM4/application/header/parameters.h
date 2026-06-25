/*
 * flash.h
 *
 * Created: 2/7/2021 3:29:01 PM
 *  Author: Sofian.jafar
 */ 

#ifndef FLASH_H_
#define FLASH_H_

#include "apptypes.h"
#include "dsParameters.h"

typedef enum {
    ERASE_FLASH,
    NO_ERASE_FLASH
} erase_flash_t;


/*************************************
    Static functions prototypes
 ************************************/
/*
 * write parameters struct to flash
 */
void vWriteParametersToFlash(ds_parameters_t * parList, erase_flash_t erase);

/*
 * read parameters struct from flash
 */
void    vReadParametersFromFlash(ds_parameters_t * parList);

void    init_Parameters(void);

#endif /* FLASH_H_ */
