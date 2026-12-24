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
#include "timebase.h"

/* ---------------------------------------------------------------------------
 * ADC CONVST time base (HRTIM Timer B, output TB2 on PA8 = HRTIM_CHB2).
 *
 * Timer B is a second HRTIM time base, phase-locked to the buck PWM (Timer A),
 * that generates the AD7606C CONVST pulse once every N PWM periods. The division
 * is done purely in hardware, by giving Timer B a PERIOD of N x Timer A's, so
 * their period ends coincide exactly and never drift apart. When that product
 * will not fit the 16-bit period register, Timer B additionally counts coarser
 * than Timer A and its period is shifted down to match - see timebase.h, which
 * owns all of that arithmetic.
 *
 * The CONVST output is SET on Timer B period-end and RESET on CMP1, i.e. it
 * pulses high at the PWM period boundary. The center-aligned PWM pulse straddles
 * the period midpoint, so the period boundary is the quiet zone - the AD7606
 * samples (on CONVST's rising edge) away from the switching edges.
 * ---------------------------------------------------------------------------*/

/* Boot-time register values used by MX_HRTIM_Init(), before the shared block is
 * readable. HRTIM_ApplyBootConfig() overrides every one of them from SHARED
 * before the counters are started, so these only have to be legal, not correct.
 * They are the defaults, which keeps the two consistent when SHARED holds the
 * defaults too. */
#define PWM_TIMER_CKPSC_BOOT     (HRTIM_CKPSC_DIV1 + PWM_CLOCK_DIVIDER_POWER_DEFAULT)
#define CONVST_TIMER_CKPSC_BOOT  PWM_TIMER_CKPSC_BOOT
#define CONVST_PERIOD_COUNTS_BOOT     (PWM_PERIOD_COUNTS_DEFAULT * ADC_FREQ_DIVIDER_DEFAULT)
#define CONVST_PULSE_COUNTS_BOOT     (CONVST_PULSE_NS * (HRTIM_KERNEL_CLOCK_HZ / 1000000u) / 1000u)

/* The defaults have to survive the derivation untouched, or every boot would
 * silently run on a fallback. timebase.c guarantees this for the CONVST fit; the
 * two checks it cannot make at compile time are that the default period fits the
 * register and that the default CONVST period does too. */
#if (CONVST_PERIOD_COUNTS_BOOT > TIMEBASE_PERIOD_COUNTS_MAX)
#error "PWM_PERIOD_COUNTS_DEFAULT x ADC_FREQ_DIVIDER_DEFAULT will not fit Timer B's period register"
#endif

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
  pTimeBaseCfg.Period = PWM_PERIOD_COUNTS_DEFAULT;
  pTimeBaseCfg.RepetitionCounter = 0x00;
  pTimeBaseCfg.PrescalerRatio = PWM_TIMER_CKPSC_BOOT;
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
  pTimeBaseCfg.Period = CONVST_PERIOD_COUNTS_BOOT;
  pTimeBaseCfg.PrescalerRatio = CONVST_TIMER_CKPSC_BOOT;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }
  pCompareCfg.CompareValue = CONVST_PULSE_COUNTS_BOOT;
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

/* The time base actually in force. Cached rather than read back from the
 * registers, because by the time anything wants it the compare preload (PREEN)
 * is enabled and a read of PERxR returns the shadow register, not the active
 * one. Seeded with the compile-time defaults so it is valid even if
 * HRTIM_ApplyBootConfig() has not run. */
static timebase_t m_timebase;
static uint8_t    m_timebase_valid = 0u;

const timebase_t *HRTIM_GetTimebase(void)
{
  if (!m_timebase_valid)
  {
    timebase_request_t defaults = { PWM_CLOCK_DIVIDER_POWER_DEFAULT,
                                    PWM_PERIOD_COUNTS_DEFAULT,
                                    ADC_FREQ_DIVIDER_DEFAULT,
                                    REGULATION_DIVIDER_DEFAULT };
    timebase_derive(&defaults, &m_timebase);
    m_timebase_valid = 1u;
  }
  return &m_timebase;
}

uint32_t HRTIM_GetPeriodTicks(void)
{
  return HRTIM_GetTimebase()->period_counts;
}

void HRTIM_ApplyBootConfig(void)
{
  // Boot-time timing configuration placed in shared memory by CM4 (from the
  // datastream parameters), read ONCE here. All of the arithmetic, validation
  // and fallback logic lives in timebase.c; this function is the adapter that
  // programs what comes back and publishes the result.
  timebase_request_t request;
  request.clock_divider_power = SHARED.pwm_clock_divider_power;
  request.period_counts       = SHARED.pwm_period_counts;
  request.adc_divider         = SHARED.adc_freq_divider;
  request.regulation_divider  = SHARED.regulation_divider;

  timebase_derive(&request, &m_timebase);
  m_timebase_valid = 1u;

  // Re-apply both time bases, in continuous mode as MX_HRTIM_Init() did. Timer B
  // carries a period of N x Timer A's, which is what makes their period ends
  // coincide. Safe here because the counters are still stopped (PWM_Start runs
  // later) and TimeBaseConfig does not touch the output/compare setup.
  HRTIM_TimeBaseCfgTypeDef pTimeBaseCfg = {0};
  pTimeBaseCfg.RepetitionCounter = 0x00;
  pTimeBaseCfg.Mode              = HRTIM_MODE_CONTINUOUS;

  pTimeBaseCfg.Period         = m_timebase.pwm_period;
  pTimeBaseCfg.PrescalerRatio = m_timebase.pwm_ckpsc;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_A, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }

  pTimeBaseCfg.Period         = m_timebase.convst_period;
  pTimeBaseCfg.PrescalerRatio = m_timebase.convst_ckpsc;
  if (HAL_HRTIM_TimeBaseConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B, &pTimeBaseCfg) != HAL_OK)
  {
    Error_Handler();
  }

  // CONVST high time. Expressed in nanoseconds and converted by timebase.c using
  // Timer B's own count clock, which varies with the divider steps the CONVST
  // period search chose.
  HRTIM_CompareCfgTypeDef pCompareCfg = {0};
  pCompareCfg.CompareValue = m_timebase.convst_compare;
  if (HAL_HRTIM_WaveformCompareConfig(&hhrtim, HRTIM_TIMERINDEX_TIMER_B,
                                      HRTIM_COMPAREUNIT_1, &pCompareCfg) != HAL_OK)
  {
    Error_Handler();
  }

  // Publish the ACHIEVED frequencies for CM4 to display. When something was
  // rejected these are the fallback's frequencies, which is the whole point:
  // they show what took, not what was asked for.
  SHARED.pwm_frequency        = m_timebase.pwm_frequency;
  SHARED.adc_frequency        = m_timebase.adc_frequency;
  SHARED.regulation_frequency = m_timebase.regulation_frequency;
  SHARED.timebase_rejected    = m_timebase.rejected;   // CM4 shows a warning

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

