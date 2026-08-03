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
 * that generates the AD7606C CONVST pulse once every N = 2^ADC_FREQ_DIVIDER_POWER
 * PWM periods. The division is done purely in hardware, by running Timer B N x
 * slower than Timer A - each coarser prescaler step halves the count rate - while
 * both timers carry the SAME period value, so their period-ends coincide exactly
 * and never drift apart.
 *
 * That is also why the ADC divider has to live on the prescaler rather than on
 * Timer B's period: a period of N x Timer A's would be 64000 * 16 = 1024000 at the
 * defaults, far past the 16-bit period register.
 *
 * The CONVST output is SET on Timer B period-end and RESET on CMP1, i.e. it
 * pulses high at the PWM period boundary. The center-aligned PWM pulse straddles
 * the period midpoint, so the period boundary is the quiet zone - the AD7606
 * samples (on CONVST's rising edge) away from the switching edges.
 * ---------------------------------------------------------------------------*/

/* Boot-time prescalers used by MX_HRTIM_Init(), before the shared block is read.
 * HRTIM_ApplyBootConfig() overrides both from SHARED. The defaults live in
 * application_config.h - see the note there on why MUL32 (0) is deliberate
 * despite being undocumented for the H7. */
#define PWM_TIMER_PRESCALER_BOOT    PWM_CLOCK_PRESCALER_DEFAULT
#define CONVST_TIMER_PRESCALER \
    (PWM_CLOCK_PRESCALER_DEFAULT + ADC_FREQ_DIVIDER_POWER_DEFAULT)

/* CKPSC is a 3-bit field: Timer B's combined prescaler must still fit. This is the
 * real constraint behind "N is limited by the Timer A prescaler". */
#if (CONVST_TIMER_PRESCALER > 7)
#error "PWM_CLOCK_PRESCALER_DEFAULT + ADC_FREQ_DIVIDER_POWER_DEFAULT exceeds CKPSC max (7 = DIV4)"
#endif

// CONVST high time, in Timer B counts (reset compare). At the defaults Timer B
// counts at 15.36 GHz / 16 = 960 MHz, so 1000 counts is ~1.04 us - comfortably
// above the AD7606C minimum CONVST high time.
#define CONVST_PULSE_COUNTS      1000u

/* Smallest legal Timer A period, derived rather than guessed.
 * PWM1_SetDutyCycle() clamps duty to [PWM_DUTY_MIN, PWM_DUTY_MAX] and splits the
 * on-time about the centre, so the smallest compare it can ever emit is
 * period * (0.5 - PWM_DUTY_MAX/2). The HRTIM compare registers have a minimum
 * legal value of 0x60, so the period must be at least that much larger.
 *
 * At PWM_DUTY_MAX = 0.95 this works out to 96 / 0.025 = 3840 counts.
 *
 * This bound survives the compare-grid quantization PWM1_SetDutyCycle() applies,
 * which is not obvious: snapping the centre DOWN to a grid multiple moves the
 * earlier compare up to (granularity - 1) ticks closer to zero, but the on-time is
 * snapped by the same grid and its ceiling truncated, which gives the margin back.
 * Swept exhaustively over periods 2000-8000 against the full duty range: the
 * highest period that can drive CMP1 below HRTIM_COMPARE_MIN is 3775, so 3840
 * holds - with 65 ticks to spare, which is thin. Re-run that sweep before changing
 * PWM_COMPARE_GRANULARITY, PWM_DUTY_MAX, or the compare arithmetic. */
#define HRTIM_COMPARE_MIN           0x60u
#define HRTIM_PERIOD_COUNTS_MIN \
    ((uint32_t)((float)HRTIM_COMPARE_MIN / ((float)0.5 - (PWM_DUTY_MAX / (float)2)) + (float)0.5))
#define HRTIM_PERIOD_COUNTS_MAX     0xFFFFu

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
  pTimeBaseCfg.PrescalerRatio = PWM_TIMER_PRESCALER_BOOT;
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
  pCompareCfg.CompareValue = CONVST_PULSE_COUNTS;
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

/* Timer A period actually programmed, in count-clock ticks. Cached rather than
 * read back from PERxR, because by the time anything wants it the compare preload
 * (PREEN) is enabled and a read of PERxR returns the shadow register, not the
 * active one. Seeded with the compile-time default so it is valid even if
 * HRTIM_ApplyBootConfig() has not run. */
static uint32_t m_period_ticks = PWM_PERIOD_COUNTS_DEFAULT;

uint32_t HRTIM_GetPeriodTicks(void)
{
  return m_period_ticks;
}

void HRTIM_ApplyBootConfig(void)
{
  // Boot-time frequency configuration placed in shared memory by CM4 (from the
  // datastream parameters), read ONCE here.
  //   pwm_clock_prescaler    -> HRTIM Timer A CKPSC, 0..7. Sets the count clock,
  //                             i.e. the duty resolution - not the frequency.
  //   pwm_period_counts      -> HRTIM Timer A period. THIS is what sets F_PWM.
  //   adc_freq_divider_power -> ADC divider exponent: N = 2^power. Timer B runs
  //                             `power` prescaler steps coarser than Timer A, so
  //                             it rolls over once every N PWM periods.
  uint32_t pwm_presc = SHARED.pwm_clock_prescaler;
  uint32_t adc_power = SHARED.adc_freq_divider_power;
  uint32_t period    = SHARED.pwm_period_counts;

  // Validate, and fall back to the compile-time defaults rather than refusing to
  // boot. These values originate in flash-backed parameters, so a bad one must not
  // be able to brick the controller - and the operator can see what actually took
  // in the PWM_FREQUENCY / ADC_FREQUENCY registers published at the end of this
  // function.
  //
  // CKPSC is a 3-bit field, so Timer A must be 0..7 AND Timer B's coarser
  // prescaler (Timer A + power) must still fit in it - that second condition is
  // what really limits N for a given Timer A prescaler.
  if ((pwm_presc > HRTIM_PRESCALERRATIO_DIV4) ||
      ((pwm_presc + adc_power) > HRTIM_PRESCALERRATIO_DIV4))
  {
    pwm_presc = PWM_CLOCK_PRESCALER_DEFAULT;
    adc_power = ADC_FREQ_DIVIDER_POWER_DEFAULT;
  }

  // The period must fit the 16-bit register, must leave the duty clamp enough
  // room to emit a legal compare (see HRTIM_PERIOD_COUNTS_MIN), and must exceed
  // the CONVST pulse width or Timer B's output would never be reset.
  if ((period < HRTIM_PERIOD_COUNTS_MIN) ||
      (period > HRTIM_PERIOD_COUNTS_MAX) ||
      (period <= CONVST_PULSE_COUNTS))
  {
    period = PWM_PERIOD_COUNTS_DEFAULT;
  }

  uint32_t timerA_presc = pwm_presc;
  uint32_t timerB_presc = pwm_presc + adc_power;

  // Re-apply both time bases with the requested prescaler and period, in
  // continuous mode as MX_HRTIM_Init() did. Both timers get the SAME period value
  // - that is what makes their period-ends coincide, with Timer B's coarser
  // prescaler providing the exact N x division. Safe here because the counters are
  // still stopped (PWM_Start runs later) and TimeBaseConfig does not touch the
  // output/compare setup.
  m_period_ticks = period;   // cached for PWM1_SetDutyCycle (see HRTIM_GetPeriodTicks)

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

