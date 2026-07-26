/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    hrtim.h
  * @brief   This file contains all the function prototypes for
  *          the hrtim.c file
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __HRTIM_H__
#define __HRTIM_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

extern HRTIM_HandleTypeDef hhrtim;

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

void MX_HRTIM_Init(void);

void HAL_HRTIM_MspPostInit(HRTIM_HandleTypeDef *hhrtim);

/* USER CODE BEGIN Prototypes */

/* Apply the boot-time PWM/ADC frequency configuration that CM4 placed in shared
 * memory: sets the HRTIM Timer A (PWM) and Timer B (ADC CONVST) prescalers from
 * SHARED.pwm_freq_multiplier / SHARED.adc_freq_divider_power, then computes and
 * publishes the actual PWM / ADC / regulation frequencies back into shared
 * memory. Call once at startup, after the shared block is ready and after
 * MX_HRTIM_Init(), but BEFORE the HRTIM counters are started (PWM_Start). */
void HRTIM_ApplyBootConfig(void);

/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif

#endif /* __HRTIM_H__ */

