/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    tim.c
  * @brief   This file provides code for the configuration
  *          of the TIM instances.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "tim.h"

/* USER CODE BEGIN 0 */
#include "FreeRTOS.h"
#include "task.h"

/* Interrupt count. */
static volatile uint64_t ullFreeRTOSTimerCount = 0;

uint32_t ulTimer2Flags;
void TIM2_IRQHandler(void)
{
	ulTimer2Flags = htim2.Instance->SR;
	if( ( ulTimer2Flags & TIM_FLAG_UPDATE ) != 0 )
	{
		__HAL_TIM_CLEAR_FLAG( &htim2, TIM_FLAG_UPDATE );
    // this is safe to do in interrupt context because it is high priority than FreeRTOS
		ullFreeRTOSTimerCount++;
	}
}
/* USER CODE END 0 */

TIM_HandleTypeDef htim2;

/* TIM2 init function */
void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 225;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 100;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */
  
  // start the timer
  HAL_TIM_Base_Start_IT(&htim2);

  /* USER CODE END TIM2_Init 2 */

}

void HAL_TIM_Base_MspInit(TIM_HandleTypeDef* tim_baseHandle)
{

  if(tim_baseHandle->Instance==TIM2)
  {
  /* USER CODE BEGIN TIM2_MspInit 0 */

  /* USER CODE END TIM2_MspInit 0 */
    /* TIM2 clock enable */
    __HAL_RCC_TIM2_CLK_ENABLE();
  /* USER CODE BEGIN TIM2_MspInit 1 */
  
	HAL_NVIC_EnableIRQ( TIM2_IRQn );

  /* USER CODE END TIM2_MspInit 1 */
  }
}

void HAL_TIM_Base_MspDeInit(TIM_HandleTypeDef* tim_baseHandle)
{

  if(tim_baseHandle->Instance==TIM2)
  {
  /* USER CODE BEGIN TIM2_MspDeInit 0 */

  /* USER CODE END TIM2_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_TIM2_CLK_DISABLE();
  /* USER CODE BEGIN TIM2_MspDeInit 1 */

  /* USER CODE END TIM2_MspDeInit 1 */
  }
}

/* USER CODE BEGIN 1 */
__attribute__((used)) uint64_t ullGetRunTimeCounterValue( void )
{
  volatile uint64_t currentCount;
  uint32_t uxSavedInterruptStatus;
  
  /* Enter critical section - disable interrupts 
   * Works correctly from both task and ISR context */
  uxSavedInterruptStatus = taskENTER_CRITICAL_FROM_ISR();
  {
      currentCount = ullFreeRTOSTimerCount;
  }
  /* Exit critical section - restore interrupts */
  taskEXIT_CRITICAL_FROM_ISR(uxSavedInterruptStatus);
  
  return currentCount;
}

float fGetRunTimeCounterValueInSeconds( void )
{
  volatile float currentCount;
  uint32_t uxSavedInterruptStatus;
  
  /* Enter critical section - disable interrupts 
   * Works correctly from both task and ISR context */
  uxSavedInterruptStatus = taskENTER_CRITICAL_FROM_ISR();
  {
      currentCount = (float)ullFreeRTOSTimerCount / 10000.0f; // 100us tick
  }
  /* Exit critical section - restore interrupts */
  taskEXIT_CRITICAL_FROM_ISR(uxSavedInterruptStatus);
  
  return currentCount;
}
/* USER CODE END 1 */

