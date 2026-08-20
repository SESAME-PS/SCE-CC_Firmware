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
#include "timebase.h"
/* USER CODE END Includes */

extern HRTIM_HandleTypeDef hhrtim;

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

void MX_HRTIM_Init(void);

void HAL_HRTIM_MspPostInit(HRTIM_HandleTypeDef *hhrtim);

/* USER CODE BEGIN Prototypes */

/* Apply the boot-time timing configuration that CM4 placed in shared memory:
 * derives the HRTIM Timer A (PWM) and Timer B (ADC CONVST) register values from
 * SHARED.pwm_clock_divider_power / pwm_period_counts / adc_freq_divider /
 * regulation_divider, programs them, and publishes the frequencies actually
 * achieved back into shared memory. Out-of-range values fall back to the
 * compile-time defaults rather than failing, so a bad stored parameter cannot
 * stop the controller booting; the published frequencies show what was applied.
 * Call once at startup, after the shared block is ready and after MX_HRTIM_Init(),
 * but BEFORE the HRTIM counters are started (PWM_Start). */
void HRTIM_ApplyBootConfig(void);

/* The time base actually in force - register values, achieved frequencies, and
 * which requested values were rejected. Valid before HRTIM_ApplyBootConfig()
 * runs too, where it describes the compile-time defaults. Use this instead of
 * reading the registers back: once the compare preload is enabled, a read of
 * PERxR returns the shadow register rather than the active one. */
const timebase_t *HRTIM_GetTimebase(void);

/* Timer A period actually in force, in count-clock ticks. Shorthand for
 * HRTIM_GetTimebase()->period_counts. */
uint32_t HRTIM_GetPeriodTicks(void);

/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif

#endif /* __HRTIM_H__ */

