/**
;********************************************************************************
;* File Name          : cm7_code.c
;* @author  MCD Application Team
;* Description        : Coretx-M4 binary code include .c file
;*                      allowing to include the Coretx-M4 binary into the
;*                      Coretx-M7 MDK-ARM project
;******************************************************************************
* @attention
*
* Copyright (c) 2019 STMicroelectronics.
* All rights reserved.
*
* This software is licensed under terms that can be found in the LICENSE file
* in the root directory of this software component.
* If no LICENSE file comes with this software, it is provided AS-IS.
*
******************************************************************************
*/

/* Includes ------------------------------------------------------------------*/
#include "string.h"



#if defined (__GNUC__)
  #if defined (CM7_BOOT_COMBINED_FLASH)
    #if defined (DEBUG)
      asm(".section .cm7_code,\"a\";"
                              ".incbin \"../../../CM7/Release_Combined/SCE-CC_Firmware_CM7.bin\";"
      );
    #else
      asm(".section .cm7_code,\"a\";"
                              ".incbin \"../../../CM7/Release_Combined/SCE-CC_Firmware_CM7.bin\";"
      );
    #endif
  #endif
#endif

/**
  * @}
  */

/**
  * @}
  */

/**
  * @}
  */

/**
  * @}
  */

