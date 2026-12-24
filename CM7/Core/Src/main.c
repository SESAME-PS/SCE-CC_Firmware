/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
#include "main.h"
#include "dma.h"
#include "hrtim.h"
#include "spi.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

#include <string.h>
#include "application_config.h"
#include "ADC.h"
#include "pwm.h"
#include "regulator.h"
#include "shared_data.h"
#include "isr_profile.h"
#include "msp_fill.h"
#include "crash_record.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

#ifndef HSEM_ID_0
#define HSEM_ID_0 (0U) /* HW semaphore 0*/
#endif

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
extern  const char * cm7_code_start;  /* section containing CM7 Code */
extern const uint32_t _siisr_vector; /* start of the vector table in flash */
extern const uint32_t _sisr_vector;  /* start of isr vector in ITCM */
extern const uint32_t _eisr_vector; /* end of the vector table in ITCM */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
void PeriphCommonClock_Config(void);
static void MPU_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  // Fill the free main stack, so msp.sh can read its highest use over SWD (spec task_stack_sizing, TS5)
  msp_fill();

  // set the address of the Vector Table if M4 core is booting from RAM
  #if defined (CM7_BOOT_COMBINED_FLASH)
    #pragma message "CM7 booting from Combined Flash with CM4, the linker script will set the address of the vector table and the startup code will copy the code as needed"
  #else
    #pragma message "CM7 booting from default location in FLASH, nothing to change"
  #endif

  // Move the vector table to ITCM memory
  /* Copy CM7 isr vector table from Flash to ITCM memory for faster execution*/
  uint32_t isr_vector_size = (uint32_t)&_eisr_vector - (uint32_t)&_siisr_vector;
  memcpy((void *)D1_ITCMRAM_BASE,  (const void *)&_siisr_vector, isr_vector_size);
  // memcpy(D1_ITCMRAM_BASE,  (void *)&cm7_code_start, 0x646);
  SCB->VTOR = D1_ITCMRAM_BASE  ; /* Vector Table Relocation in Internal D1 ITCM-RAM */
  /* USER CODE END 1 */
/* USER CODE BEGIN Boot_Mode_Sequence_0 */
  int32_t timeout;
/* USER CODE END Boot_Mode_Sequence_0 */

  /* MPU Configuration--------------------------------------------------------*/
  // Block speculative reads of the unused external areas and make SDRAM Normal memory.
  MPU_Config();

/* USER CODE BEGIN Boot_Mode_Sequence_1 */
  
  /* Enable I-Cache---------------------------------------------------------*/
  #if (ENABLE_ICACHE == 1)
    SCB_EnableICache();
  #endif


  /* Enable D-Cache---------------------------------------------------------*/
  #if (ENABLE_DCACHE == 1)
    SCB_EnableDCache();
  #endif

  /*HW semaphore Clock enable*/
  __HAL_RCC_HSEM_CLK_ENABLE();
  /* Activate HSEM notification for Cortex-M7*/
  HAL_HSEM_ActivateNotification(__HAL_HSEM_SEMID_TO_MASK(HSEM_ID_0));
  /*
  Domain D1 goes to STOP mode (Cortex-M7 in deep-sleep) waiting for Cortex-M4 to
  perform system initialization (system clock config, external memory configuration.. )
  */
  HAL_PWREx_ClearPendingEvent();
  HAL_PWREx_EnterSTOPMode(PWR_MAINREGULATOR_ON, PWR_STOPENTRY_WFE, PWR_D1_DOMAIN);

  // The STOP wait above can end before CM4 releases HSEM 0 (spec cm7_hal_tick, K0).
  // Stay here until the release. CM4 sets the clocks before it releases HSEM 0, so
  // HAL_Init() below reads the real clocks and the TIM5 tick is 1 ms.
  while (__HAL_HSEM_GET_FLAG(__HAL_HSEM_SEMID_TO_MASK(HSEM_ID_0)) == 0U)
  {
    __NOP();
  }

  /* Clear HSEM flag */
  __HAL_HSEM_CLEAR_FLAG(__HAL_HSEM_SEMID_TO_MASK(HSEM_ID_0));
  /* Deactivate HSEM notification for Cortex-M4*/
  HAL_HSEM_DeactivateNotification(__HAL_HSEM_SEMID_TO_MASK(HSEM_ID_0));

/* USER CODE END Boot_Mode_Sequence_1 */
  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

/* USER CODE BEGIN Boot_Mode_Sequence_2 */

/* USER CODE END Boot_Mode_Sequence_2 */

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_SPI2_Init();
  MX_SPI5_Init();
  MX_HRTIM_Init();
  /* USER CODE BEGIN 2 */

  // Block until CM4 has published the boot config into the shared block. CM4
  // zeroes the block BEFORE it starts this core, so this flag is fresh (never a
  // stale value left in NOLOAD shared SRAM); CM4 then finishes its own init and
  // calls shared_data_publish_ready() LAST, which is what releases us here. We
  // therefore wait through the whole of CM4's startup - the generous 10 s timeout
  // is only a fault net for CM4 never coming up. Do NOT touch SHARED before this.
  HAL_Delay(10);
  {
    uint32_t shared_wait_start = HAL_GetTick();
    while (!shared_data_is_ready())
    {
      if ((HAL_GetTick() - shared_wait_start) >= 10000u)   // 10 s fault-net timeout
      {
        Error_Handler();   // CM4 never published the shared-data ready flag
      }
    }
  }

  HAL_Delay(10);
  // Apply the boot-time PWM/ADC frequency configuration CM4 placed in shared
  // memory to the HRTIM (Timer A/B prescalers), and publish the resulting actual
  // PWM/ADC/regulation frequencies back to shared memory. Must run after the
  // shared block is ready and after MX_HRTIM_Init(), but before PWM_Start().
  HRTIM_ApplyBootConfig();

  HAL_Delay(10);
  init_SPI();
  HAL_Delay(10);

  // Initialize inter-core communication (CM7 side)
//  inter_core_comm_init(INTER_CORE_CM7);

  // Start the cycle counter and calibrate the instrumentation overhead. Must
  // run before PWM_Start() enables the modulator interrupt: the calibration
  // needs an uninterrupted core, and every bracket below depends on the counter
  // already running. Compiles away when ENABLE_ISR_PROFILING is 0.
  isr_profile_init();

  PWM_Init();
  PWM_Start();

  // Bring up the closed-loop voltage regulator, OFF. The fast voltage loop runs
  // in the ADC DMA-complete ISR (Regulator_OnAdcSample -> Regulator_Update every
  // M ADC samples). It starts only when CM4 sets SHARED.regulator_enable (the
  // REGULATOR_ENABLE register) - see Regulator_FollowEnable() below. The
  // setpoint comes from CM4 through Regulator_ApplyConfig().
  Regulator_Init();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */

  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */

#if (FAULT_TEST == 1)
    // failure_hooks test build only (T3 on CM7): CM4 "FAULT:TEST HARDFAULT7"
    // writes the magic into the test word at the end of the SHARED area.
    if (*(volatile uint32_t *)(SHARED_DATA_BASE + SHARED_DATA_MAX_SIZE - 4u) == 0xFA017E57u)
    {
      *(volatile uint32_t *)(SHARED_DATA_BASE + SHARED_DATA_MAX_SIZE - 4u) = 0u;
      (void)*(volatile uint32_t *)0x60000000u;   // FMC bank 1: not configured
    }
#endif

    // Non-blocking housekeeping scheduler. The fast voltage loop runs in the ADC
    // ISR; here we only do slow, non-time-critical work off the HAL tick.
    static uint32_t last_housekeeping_tick = 0;
    static uint32_t last_led_tick          = 0;
#if (ENABLE_ISR_PROFILING == 1)
    static uint32_t last_idle_tick         = 0;
#endif

    // Total CPU utilisation, measured with no instrumentation inside any
    // interrupt at all: this loop only runs on cycles the interrupts left
    // behind, so its rate is proportional to the core's spare capacity. It is
    // the cross-check on the per-interrupt DWT figures - if those do not sum to
    // what this reports, one of them is wrong. See isr_profile.h.
    ISR_PROFILE_IDLE_TICK();

    uint32_t now = HAL_GetTick();

    // 100 Hz: pull CM4-commanded setpoint / PI gains / regulation multiplier from
    // shared memory and apply them (also recomputes and publishes the loop Ts).
    if ((now - last_housekeeping_tick) >= 10u)   // 10 ms = 100 Hz
    {
        last_housekeeping_tick = now;
        Regulator_ApplyConfig();

        // Start or stop the voltage loop as CM4 asks, and report its state.
        Regulator_FollowEnable();

        // Runtime AD7606C reconfiguration requested by CM4, if any. Blocks for
        // a few milliseconds when it acts; the fast path runs in interrupts.
        ADC_ServiceConfigRequest();

        // Last: this loop runs and follows the commands of CM4 (IR8). CM4 is
        // not the writer, and CM7 has no other writer.
        SHARED.cm7_heartbeat++;
    }

    // ~1 Hz heartbeat LED.
    if ((now - last_led_tick) >= 500u)
    {
        last_led_tick = now;
        HAL_GPIO_TogglePin(LED_B_GPIO_Port, LED_B_Pin);
    }

#if (ENABLE_ISR_PROFILING == 1)
    // 1 Hz: latch the idle rate. A separate branch from the LED rather than a
    // division of it, so g_idle_rate reads directly as loops per second.
    if ((now - last_idle_tick) >= 1000u)
    {
        last_idle_tick = now;
        ISR_PROFILE_IDLE_LATCH();
    }
#endif
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Supply configuration update enable
  */
  HAL_PWREx_ConfigSupply(PWR_SMPS_1V8_SUPPLIES_LDO);

  /** Configure the main internal regulator output voltage
  */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE0);

  while(!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE|RCC_OSCILLATORTYPE_LSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS;
  RCC_OscInitStruct.LSEState = RCC_LSE_BYPASS;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 5;
  RCC_OscInitStruct.PLL.PLLN = 192;
  RCC_OscInitStruct.PLL.PLLP = 2;
  RCC_OscInitStruct.PLL.PLLQ = 2;
  RCC_OscInitStruct.PLL.PLLR = 2;
  RCC_OscInitStruct.PLL.PLLRGE = RCC_PLL1VCIRANGE_2;
  RCC_OscInitStruct.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
  RCC_OscInitStruct.PLL.PLLFRACN = 0;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2
                              |RCC_CLOCKTYPE_D3PCLK1|RCC_CLOCKTYPE_D1PCLK1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.SYSCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_APB3_DIV2;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_APB2_DIV2;
  RCC_ClkInitStruct.APB4CLKDivider = RCC_APB4_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief Peripherals Common Clock Configuration
  * @retval None
  */
void PeriphCommonClock_Config(void)
{
  RCC_PeriphCLKInitTypeDef PeriphClkInitStruct = {0};

  /** Initializes the peripherals clock
  */
  PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_SDMMC|RCC_PERIPHCLK_SPI2;
  PeriphClkInitStruct.PLL2.PLL2M = 5;
  PeriphClkInitStruct.PLL2.PLL2N = 72;
  PeriphClkInitStruct.PLL2.PLL2P = 3;
  PeriphClkInitStruct.PLL2.PLL2Q = 3;
  PeriphClkInitStruct.PLL2.PLL2R = 2;
  PeriphClkInitStruct.PLL2.PLL2RGE = RCC_PLL2VCIRANGE_2;
  PeriphClkInitStruct.PLL2.PLL2VCOSEL = RCC_PLL2VCOWIDE;
  PeriphClkInitStruct.PLL2.PLL2FRACN = 0;
  PeriphClkInitStruct.SdmmcClockSelection = RCC_SDMMCCLKSOURCE_PLL2;
  PeriphClkInitStruct.Spi123ClockSelection = RCC_SPI123CLKSOURCE_PLL2;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

 /* MPU Configuration */

void MPU_Config(void)
{
  MPU_Region_InitTypeDef MPU_InitStruct = {0};

  /* Disables the MPU */
  HAL_MPU_Disable();

  /** Initializes and configures the Region and the memory to be protected
  */
  MPU_InitStruct.Enable = MPU_REGION_ENABLE;
  MPU_InitStruct.Number = MPU_REGION_NUMBER0;
  MPU_InitStruct.BaseAddress = 0x0;
  MPU_InitStruct.Size = MPU_REGION_SIZE_4GB;
  MPU_InitStruct.SubRegionDisable = 0x87;
  MPU_InitStruct.TypeExtField = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_NO_ACCESS;
  MPU_InitStruct.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;

  HAL_MPU_ConfigRegion(&MPU_InitStruct);

  /* Region 1 overrides region 0 for the SDRAM (0xC0000000, 8 MB): Normal,
   * non-cacheable, shareable, no execute. The ADC store's MDMA writes it and
   * CM4 reads it, so it must never be cached here. */
  MPU_InitStruct.Enable = MPU_REGION_ENABLE;
  MPU_InitStruct.Number = MPU_REGION_NUMBER1;
  MPU_InitStruct.BaseAddress = 0xC0000000;
  MPU_InitStruct.Size = MPU_REGION_SIZE_8MB;
  MPU_InitStruct.SubRegionDisable = 0x00;
  MPU_InitStruct.TypeExtField = MPU_TEX_LEVEL1;
  MPU_InitStruct.AccessPermission = MPU_REGION_FULL_ACCESS;
  MPU_InitStruct.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;
  HAL_MPU_ConfigRegion(&MPU_InitStruct);

  /* Enables the MPU; everything not covered keeps the default map */
  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);

}

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM5 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM5)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */
  // 1 kHz, also while the main loop is blocked: stop the outputs if the ADC
  // readings stop (spec interlock_review, IR4).
  if (htim->Instance == TIM5)
  {
    Regulator_OnTick();
  }

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* A HAL init failed: a fatal failure. The record holds the caller address. */
  crash_fatal(crash_cause_ERROR_HANDLER, NULL, 0u, NULL, (uint32_t)__builtin_return_address(0));
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
