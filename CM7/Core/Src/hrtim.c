/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    hrtim.c
  * @brief   This file provides code for the configuration
  *          of the HRTIM instances.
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
/* Includes ------------------------------------------------------------------*/
#include "hrtim.h"

/* USER CODE BEGIN 0 */
#include "application_config.h"
#include "shared_data.h"

/* ---------------------------------------------------------------------------
 * ADC CONVST time base (HRTIM Timer B, output TB2 on PA8 = HRTIM_CHB2).
 *
 * Timer B is a second HRTIM time base, phase-locked to the buck PWM (Timer A),
 * that generates the AD7606C CONVST pulse once every ADC_PWM_DIVIDER_N_DEFAULT PWM
 * periods (at compile-time; at boot, SHARED.adc_freq_divider_power overrides this).
 * The division is done in hardware by running Timer B N x slower than Timer A
 * (Timer A uses CKPSC=MUL32; each coarser prescaler step halves the rate) with the
 * same 0xFFFE period value, so their period-ends coincide with no drift.
 *
 * The CONVST output is SET on Timer B period-end and RESET on CMP1, i.e. it
 * pulses high at the PWM period boundary. The center-aligned PWM pulse straddles
 * the period midpoint, so the period boundary is the quiet zone - the AD7606
 * samples (on CONVST's rising edge) away from the switching edges.
 * ---------------------------------------------------------------------------*/

#define PWM_CLOCK_PRESCALER HRTIM_PRESCALERRATIO_DIV1-5

 // N -> HRTIM prescaler that makes Timer B exactly N x slower than Timer A.
#if   (ADC_PWM_DIVIDER_N_DEFAULT == 2u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 1
#elif (ADC_PWM_DIVIDER_N_DEFAULT == 4u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 2
#elif (ADC_PWM_DIVIDER_N_DEFAULT == 8u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 3
#elif (ADC_PWM_DIVIDER_N_DEFAULT == 16u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 4
#elif (ADC_PWM_DIVIDER_N_DEFAULT == 32u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 5
#elif (ADC_PWM_DIVIDER_N_DEFAULT == 64u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 6
#elif (ADC_PWM_DIVIDER_N_DEFAULT == 128u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 7
#elif (ADC_PWM_DIVIDER_N_DEFAULT == 256u)
#define CONVST_TIMER_PRESCALER   PWM_CLOCK_PRESCALER + 8
#else
#error "ADC_PWM_DIVIDER_N_DEFAULT must be a power of two in [2, 256] (HRTIM hardware division)"
#endif

// CONVST high time, in Timer B counts (reset compare). ~1000 counts is a few
// hundred ns at N=8, comfortably above the AD7606 min CONVST high time.
#define CONVST_PULSE_COUNTS      1000u

// PA8/HRTIM_CHB2 alternate function.
// TODO VERIFY against the STM32H747 datasheet / CubeMX: PA8's HRTIM1 AF number
// (AF1/AF2/AF3). AF1 is TIM1_CH1 on PA8, so HRTIM is expected on AF2 or AF3.
#define CONVST_HRTIM_AF          GPIO_AF3_HRTIM1
/* USER CODE END 0 */

HRTIM_HandleTypeDef hhrtim;

/* HRTIM init function */
void MX_HRTIM_Init(void)
{

  /* USER CODE BEGIN HRTIM_Init 0 */

  /* USER CODE END HRTIM_Init 0 */

  HRTIM_TimeBaseCfgTypeDef pTimeBaseCfg = {0};
  HRTIM_TimerCfgTypeDef pTimerCfg = {0};
  HRTIM_CompareCfgTypeDef pCompareCfg = {0};
  HRTIM_DeadTimeCfgTypeDef pDeadTimeCfg = {0};
  HRTIM_OutputCfgTypeDef pOutputCfg = {0};

  /* USER CODE BEGIN HRTIM_Init 1 */

  /* USER CODE END HRTIM_Init 1 */
  hhrtim.Instance = HRTIM1;
  hhrtim.Init.HRTIMInterruptResquests = HRTIM_IT_NONE;
  hhrtim.Init.SyncOptions = HRTIM_SYNCOPTION_NONE;
  if (HAL_HRTIM_Init(&hhrtim) != HAL_OK)
  {
    Error_Handler();
  }
  pTimeBaseCfg.Period = 0xFFFF-1;
  pTimeBaseCfg.RepetitionCounter = 0x00;
  pTimeBaseCfg.PrescalerRatio = PWM_CLOCK_PRESCALER;
  pTimeBaseCfg.Mode = HRTIM_MODE_CONTINUOUS;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pTimerCfg.InterruptRequests = HRTIM_TIM_IT_NONE;
  pTimerCfg.DMARequests = HRTIM_TIM_DMA_NONE;
  pTimerCfg.DMASrcAddress = 0x0000;
  pTimerCfg.DMADstAddress = 0x0000;
  pTimerCfg.DMASize = 0x1;
  pTimerCfg.HalfModeEnable = HRTIM_HALFMODE_DISABLED;
  pTimerCfg.StartOnSync = HRTIM_SYNCSTART_DISABLED;
  pTimerCfg.ResetOnSync = HRTIM_SYNCRESET_DISABLED;
  pTimerCfg.DACSynchro = HRTIM_DACSYNC_NONE;
  pTimerCfg.PreloadEnable = HRTIM_PRELOAD_DISABLED;
  pTimerCfg.UpdateGating = HRTIM_UPDATEGATING_INDEPENDENT;
  pTimerCfg.BurstMode = HRTIM_TIMERBURSTMODE_MAINTAINCLOCK;
  pTimerCfg.RepetitionUpdate = HRTIM_UPDATEONREPETITION_DISABLED;
  pTimerCfg.PushPull = HRTIM_TIMPUSHPULLMODE_DISABLED;
  pTimerCfg.FaultEnable = HRTIM_TIMFAULTENABLE_NONE;
  pTimerCfg.FaultLock = HRTIM_TIMFAULTLOCK_READWRITE;
  pTimerCfg.DeadTimeInsertion = HRTIM_TIMDEADTIMEINSERTION_ENABLED;
  pTimerCfg.DelayedProtectionMode = HRTIM_TIMER_A_B_C_DELAYEDPROTECTION_DISABLED;
  pTimerCfg.UpdateTrigger = HRTIM_TIMUPDATETRIGGER_NONE;
  pTimerCfg.ResetTrigger = HRTIM_TIMRESETTRIGGER_NONE;
  pTimerCfg.ResetUpdate = HRTIM_TIMUPDATEONRESET_DISABLED;
  if (HAL_HRTIM_WaveformTimerConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, &pTimerCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pTimerCfg.DeadTimeInsertion = HRTIM_TIMDEADTIMEINSERTION_DISABLED;
  if (HAL_HRTIM_WaveformTimerConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B, &pTimerCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pCompareCfg.CompareValue = 1000;
  if (HAL_HRTIM_WaveformCompareConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, HRTIM_COMPAREUNIT_1, &pCompareCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pCompareCfg.CompareValue = 1400;
  pCompareCfg.AutoDelayedMode = HRTIM_AUTODELAYEDMODE_REGULAR;
  pCompareCfg.AutoDelayedTimeout = 0x0000;

  if (HAL_HRTIM_WaveformCompareConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, HRTIM_COMPAREUNIT_2, &pCompareCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pDeadTimeCfg.Prescaler = HRTIM_TIMDEADTIME_PRESCALERRATIO_DIV1;
  pDeadTimeCfg.RisingValue = 0x000;
  pDeadTimeCfg.RisingSign = HRTIM_TIMDEADTIME_RISINGSIGN_POSITIVE;
  pDeadTimeCfg.RisingLock = HRTIM_TIMDEADTIME_RISINGLOCK_WRITE;
  pDeadTimeCfg.RisingSignLock = HRTIM_TIMDEADTIME_RISINGSIGNLOCK_WRITE;
  pDeadTimeCfg.FallingValue = 0x000;
  pDeadTimeCfg.FallingSign = HRTIM_TIMDEADTIME_FALLINGSIGN_POSITIVE;
  pDeadTimeCfg.FallingLock = HRTIM_TIMDEADTIME_FALLINGLOCK_WRITE;
  pDeadTimeCfg.FallingSignLock = HRTIM_TIMDEADTIME_FALLINGSIGNLOCK_WRITE;
  if (HAL_HRTIM_DeadTimeConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, &pDeadTimeCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pOutputCfg.Polarity = HRTIM_OUTPUTPOLARITY_HIGH;
  pOutputCfg.SetSource = HRTIM_OUTPUTSET_TIMCMP1;
  pOutputCfg.ResetSource = HRTIM_OUTPUTRESET_TIMCMP2;
  pOutputCfg.IdleMode = HRTIM_OUTPUTIDLEMODE_NONE;
  pOutputCfg.IdleLevel = HRTIM_OUTPUTIDLELEVEL_INACTIVE;
  pOutputCfg.FaultLevel = HRTIM_OUTPUTFAULTLEVEL_NONE;
  pOutputCfg.ChopperModeEnable = HRTIM_OUTPUTCHOPPERMODE_DISABLED;
  pOutputCfg.BurstModeEntryDelayed = HRTIM_OUTPUTBURSTMODEENTRY_REGULAR;
  if (HAL_HRTIM_WaveformOutputConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, HRTIM_OUTPUT_TA1, &pOutputCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pOutputCfg.SetSource = HRTIM_OUTPUTSET_NONE;
  pOutputCfg.ResetSource = HRTIM_OUTPUTRESET_NONE;
  if (HAL_HRTIM_WaveformOutputConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, HRTIM_OUTPUT_TA2, &pOutputCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pOutputCfg.SetSource = HRTIM_OUTPUTSET_TIMPER;
  pOutputCfg.ResetSource = HRTIM_OUTPUTRESET_TIMCMP1;
  if (HAL_HRTIM_WaveformOutputConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B, HRTIM_OUTPUT_TB2, &pOutputCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pTimeBaseCfg.PrescalerRatio = CONVST_TIMER_PRESCALER;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pCompareCfg.CompareValue = 1000;
  if (HAL_HRTIM_WaveformCompareConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B, HRTIM_COMPAREUNIT_1, &pCompareCfg) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN HRTIM_Init 2 */

  /* USER CODE END HRTIM_Init 2 */
  HAL_HRTIM_MspPostInit(&hhrtim);

}

void HAL_HRTIM_MspInit(HRTIM_HandleTypeDef* hrtimHandle)
{

  RCC_PeriphCLKInitTypeDef PeriphClkInitStruct = {0};
  if(hrtimHandle->Instance==HRTIM1)
  {
  /* USER CODE BEGIN HRTIM1_MspInit 0 */

  /* USER CODE END HRTIM1_MspInit 0 */

  /** Initializes the peripherals clock
  */
    PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_HRTIM1;
    PeriphClkInitStruct.Hrtim1ClockSelection = RCC_HRTIM1CLK_CPUCLK;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK)
    {
      Error_Handler();
    }

    /* HRTIM1 clock enable */
    __HAL_RCC_HRTIM1_CLK_ENABLE();
  /* USER CODE BEGIN HRTIM1_MspInit 1 */
    /* HRTIM1 interrupt Init */
    // HAL_NVIC_SetPriority(HRTIM1_TIMA_IRQn, 0, 0);
    // HAL_NVIC_EnableIRQ(HRTIM1_TIMA_IRQn);
  /* USER CODE END HRTIM1_MspInit 1 */
  }
}

void HAL_HRTIM_MspPostInit(HRTIM_HandleTypeDef* hrtimHandle)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};
  if(hrtimHandle->Instance==HRTIM1)
  {
  /* USER CODE BEGIN HRTIM1_MspPostInit 0 */

  /* USER CODE END HRTIM1_MspPostInit 0 */

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    /**HRTIM GPIO Configuration
    PA8     ------> HRTIM_CHB2
    PC7     ------> HRTIM_CHA2
    PC6     ------> HRTIM_CHA1
    */
    GPIO_InitStruct.Pin = ADC_CONVST_Pin;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    GPIO_InitStruct.Alternate = GPIO_AF2_HRTIM1;
    HAL_GPIO_Init(ADC_CONVST_GPIO_Port, &GPIO_InitStruct);

    GPIO_InitStruct.Pin = PS_PWM_OUT1B_Pin|PS_PWM_OUT1A_Pin;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    GPIO_InitStruct.Alternate = GPIO_AF1_HRTIM1;
    HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /* USER CODE BEGIN HRTIM1_MspPostInit 1 */
    
    HAL_NVIC_EnableIRQ(HRTIM1_TIMA_IRQn);
    
    HAL_NVIC_EnableIRQ(HRTIM1_TIMB_IRQn);
    __HAL_RCC_HRTIM1_CLK_ENABLE();
  /* USER CODE END HRTIM1_MspPostInit 1 */
  }

}

void HAL_HRTIM_MspDeInit(HRTIM_HandleTypeDef* hrtimHandle)
{

  if(hrtimHandle->Instance==HRTIM1)
  {
  /* USER CODE BEGIN HRTIM1_MspDeInit 0 */

  /* USER CODE END HRTIM1_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_HRTIM1_CLK_DISABLE();
  /* USER CODE BEGIN HRTIM1_MspDeInit 1 */

  /* USER CODE END HRTIM1_MspDeInit 1 */
  }
}

/* USER CODE BEGIN 1 */

void HRTIM_ApplyBootConfig(void)
{
  // Boot-time frequency configuration placed in shared memory by CM4 (from the
  // datastream parameters), read ONCE here.
  //   pwm_freq_multiplier    -> HRTIM Timer A PrescalerRatio (CKPSC), 0..5.
  //   adc_freq_divider_power -> ADC divider exponent: N = 2^power. Timer B runs
  //                             `power` prescaler steps coarser than Timer A, so
  //                             it rolls over once every N PWM periods.
  uint32_t pwm_presc = SHARED.pwm_freq_multiplier;
  uint32_t adc_power = SHARED.adc_freq_divider_power;
  uint32_t timerA_presc = pwm_presc;
  uint32_t timerB_presc = pwm_presc + adc_power;

  // Validate against the hardware CKPSC range. Timer A must be MUL32..DIV1 (0..5)
  // per the parameter spec; Timer B's coarser prescaler must not exceed DIV4 (7).
  if ((pwm_presc > HRTIM_PRESCALERRATIO_DIV1) ||
      (timerB_presc > HRTIM_PRESCALERRATIO_DIV4))
  {
    Error_Handler();   // invalid boot frequency configuration
  }

  // Re-apply both time bases with the requested prescalers. Same period (0xFFFE,
  // for max 16-bit resolution) and continuous mode as MX_HRTIM_Init(); this only
  // changes CKPSC. Safe here because the counters are still stopped (PWM_Start
  // runs later) and TimeBaseConfig does not touch the output/compare setup.
  uint32_t period = hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].PERxR;

  HRTIM_TimeBaseCfgTypeDef pTimeBaseCfg = {0};
  pTimeBaseCfg.Period            = period;
  pTimeBaseCfg.RepetitionCounter = 0x00;
  pTimeBaseCfg.Mode              = HRTIM_MODE_CONTINUOUS;

  pTimeBaseCfg.PrescalerRatio = timerA_presc;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pTimeBaseCfg.PrescalerRatio = timerB_presc;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }

  // Compute the ACTUAL achieved frequencies and publish them for CM4 to display.
  //   f_HRCK = f_HRTIM * 32 / 2^CKPSC   (finer prescaler => faster count clock)
  //   F_PWM  = f_HRCK / period
  //   ADC    = F_PWM / N,   N = 2^adc_power
  //   REG    = ADC   / M,   M = regulation_divider (0 => firmware default)
  float f_hrck   = HRTIM_KERNEL_CLOCK_HZ * 32.0f / (float)(1u << timerA_presc);
  float f_pwm    = f_hrck / (float)period;
  uint32_t n_adc = (1u << adc_power);
  float f_adc    = f_pwm / (float)n_adc;

  uint32_t m_reg = SHARED.regulation_divider;
  if (m_reg == 0u)
  {
    m_reg = REGULATION_DIVIDER_DEFAULT;
  }
  float f_reg = f_adc / (float)m_reg;

  SHARED.pwm_frequency        = f_pwm;
  SHARED.adc_frequency        = f_adc;
  SHARED.regulation_frequency = f_reg;

  // ---- Timer A compare preload -------------------------------------------
  // Make PWM1_SetDutyCycle()'s compare writes latch at the period boundary
  // instead of taking effect the instant they are written.
  //
  // TA1 is set on CMP1 and reset on CMP2, so an unpreloaded write landing while
  // the output is high, with a new CMP2 already behind the counter, loses the
  // reset event for that period - the pulse runs on to the NEXT period's CMP2,
  // about 1.5x the intended on-time into the buck. The two compare writes are
  // also not atomic with respect to each other, so the counter can land between
  // them and produce one asymmetric pulse. The control loop runs from the ADC
  // DMA-complete ISR, which lands at an arbitrary point in some later PWM period
  // (~15-20 us of conversion + SPI transfer after CONVST), so neither case is a
  // corner case - both are reachable on any regulation update.
  //   PREEN: enable the shadow registers.
  //   TRSTU: transfer shadow -> active on the counter reset / roll-over event.
  // Costs up to one PWM period of actuation delay (~4 us), negligible against
  // the control-loop period Ts (hundreds of us) and deterministic, which the
  // previous behaviour was not.
  //
  // MUST be done here, at the END of the boot config: PERxR is preloaded too, so
  // enabling this any earlier would strand MX_HRTIM_Init()'s and this function's
  // own period writes in the shadow registers, with the counters stopped and no
  // update event to transfer them. By this point all static configuration is in
  // the active registers, and PWM_Start() has not run yet.
  //
  // Deliberately NOT applied to Timer B (CONVST): its period and CMP1 are written
  // once at boot and never at runtime, so preload would only add that same
  // boot-transfer problem for no benefit.
  //
  // NOTE: this is why MX_HRTIM_Init() above still has
  // pTimerCfg.PreloadEnable = HRTIM_PRELOAD_DISABLED - that line is CubeMX
  // generated and would be overwritten on the next regen, so the setting is
  // applied here, inside a USER CODE block, instead.
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].TIMxCR |=
      (HRTIM_TIMCR_PREEN | HRTIM_TIMCR_TRSTU);
}

/* USER CODE END 1 */

