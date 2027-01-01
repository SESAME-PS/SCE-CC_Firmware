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
#include "fatfs.h"
#include "i2c.h"
#include "tim.h"
#include "gpio.h"
#include "fmc.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdbool.h>
#include <stdint.h>

#include "application_commands.h"
#include "LED.h"
#include "console.h"
#include "usb_console.h"

#include "machine.h"
#include "logger.h"
#include "supervisor.h"
#include "ana18b.h"
#include "flash_store.h"
#include "fw_update.h"
#include "ad7606c_params.h"
#include "ps.h"
#include "FreeRTOSTimer.h"
#include "TCPIP.h"
#include "parameters.h"
#include "registers.h"
#include "application_config.h"
#include "ADC.h"
#include "TCPDebugLog.h"
#include "msp_fill.h"
#include "crash_record.h"
#include "crash_log.h"
#include "rtc_time.h"

#include "usb_device.h"
#include "application_config.h"

#include "sdmmc.h"
#include "mx25l.h"
#ifdef AB_SELFTEST
#include "ab_record.h"
#endif
#include "sdcard_logger.h"

#include "shared_data.h"
#include "adc_store.h"

#include "FreeRTOS.h"
#include "task.h"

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
extern  const char * cm7_code_start; /* section containing CM4 Code */

volatile uint32_t SD_card_detected;


// a persistent indicator for power on reset after applying power for the first time
uint32_t resetDetectFlag __attribute__( (section( ".noinit_data" ) ) );

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN PFP */
#if (FAULT_TEST == 1)
void vRegisterFaultTestCommand(void);
#endif

void SystemClock_Config(void);
void PeriphCommonClock_Config(void);
static void MPU_Config_SDRAM(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
// initialize the power management IC
static int initPMIC(void)
{
  /* Setup power supply rails */
  uint8_t data[2];

  //initialize the PMIC registers:
	// LDO2 to 1.8V
  data[0]=0x4F;
  data[1]=0x0;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  /* ATTENTION: if I write this register - the I2C is dead, read ChipID does not work anymore
    * write this register as the last one!
    */
#if 0
  data[0]=0x50;
  data[1]=0xF;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);
#endif

  // LDO1 to 1.0V
  data[0]=0x4c;
  data[1]=0x5;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x4d;
  data[1]=0xF;			//was 0x3
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  // LDO3 to 1.2V
  data[0]=0x52;
  data[1]=0x9;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x53;
  data[1]=0xF;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  for (int i = 0; i < 100000; i++)
    __NOP();

  //charger LED off - duty cycle
  data[0]=0x9C;
  data[1]=(1 << 7);
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  // Disable charger led
  data[0]=0x9E;
  data[1]=(1 << 5);
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  for (int i = 0; i < 100000; i++)
    __NOP();

  // SW3: set 2A as current limit
  // Helps keeping the rail up at wifi startup
  data[0]=0x42;
  data[1]=(2);
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  for (int i = 0; i < 100000; i++)
    __NOP();

  // Change VBUS INPUT CURRENT LIMIT to 1.5A
  data[0]=0x94;
  data[1]=(20 << 3);		//0xA0
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  // SW2 to 3.3V (SW2_VOLT) !!!
  // this changes to 3.3V for MCU and board!
  /* we can set here 3.3V, but:
    * it has to be done before PMIC has started, when PMIC has entered RUN state,
    * any write does not change anymore, so, it must be done as the very first initialization,
    * resetting MCU does not help: PMIC is not reset, just via power cycle, so, this code
    * must be the first done after power cycle, not later again
    */
  data[0]=0x38;
  data[1]=0x7;			//7 = 3.3V, was 0x6 = 3.0V
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x39;
  data[1]=0x6;			//6 = 3.0V, 7 = 3.3V, 5 = 2.5 - but I do not see it
  /*
    * it depends on SW1 config!:
    * if SW1 0x32 is 0x06 (3.0V) : in STANDBY we see on SW2 2.7V
    * if SW1 0x32 is 0x07 (3.0V) : in STANDBY we see correct SW2 3.0V
    */
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x3A;
  data[1]=0x6;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x3B;
  data[1]=0xF;				//was 0xF - 0x1 to change to STANDBY voltage!
  /* this allows to toggle via STANDBY (PJ0 = high) to standby voltage 3.0V - IT WORKS */
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  // SW1 to 3.3V (SW1_VOLT) !!!
  /* no idea if RUN vs. STANDBY works on SW1 (does not look like)
    * this is SW1 as VCAP - MCU digital voltage supply
    */
  data[0]=0x32;
  data[1]=0x7;			//7 = 3.3V, was 0x6 = 3.0V - works to change here
  /* 6 = 3.0V for MCU, VCAP, but it influences the SW2 STANDBY voltage: down to 2.7V! */
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x33;
  data[1]=0x6;			//but STANDBY mode is not entered - why not?
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x34;
  data[1]=0x6;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

  data[0]=0x35;
  data[1]=0xF;				//was 0xF - 0x1 to change to STANDBY voltage - does NOT work
  /* ATT: if we set this to 0x1: on STANDBY the SW2 is just 2.0V - USB-C UART dead, but core still running
    * the SW1, VCAP, MCU digital voltage goes to 2.1V
    * WHY?
    */
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

#if NOT_EFFECTIVE_DUE_TO_OTP
    // SW3 to 3.3V (SW3_VOLT) !!! does not seem to have effect
    // I2C pull-ups remain on 3.1V
    /* Reason: SW3 gets all the parameters only from OTP, not via register write,
      * so, we cannot change: it remains on SW3_VOLT as 0xD = 3.1V (all voltages use the same parameter)
      * it looks like this voltage we see on I2C pull-ups (measure SDA or SCL voltage)
      * SW3 does not have DVFS! (no difference RUN, STANDBY, SLEEP - all the same */
      */
    data[0]=0x3E;
    data[1]=0xF;
    HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

    data[0]=0x3F;
    data[1]=0xF;
    HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

    data[0]=0x40;
    data[1]=0xF;
    HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);

    data[0]=0x41;
    data[1]=0xF;
    HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);
#endif

#if 1
  for (int i = 0; i < 100000; i++)
    __NOP();
  data[0]=0x50;
  data[1]=0xF;
  HAL_I2C_Master_Transmit(&hi2c1, 0x08 << 1, data, sizeof(data), 100);
#endif

  /* Remark:
    * it looks like: we can write the register again after done once already
    * on power-up, but no effects.
    * We need a power cycle of the board to make changes done here effective!
    */

  return 0;		//OK
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
  GPIO_InitTypeDef GPIO_InitStruct;

  // Fill the free main stack, so sys-stats can give its highest use (spec task_stack_sizing, TS5)
  msp_fill();

	__HAL_RCC_GPIOJ_CLK_ENABLE();

	HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_0, GPIO_PIN_RESET);				//drive pin output low when enabled = RUN mode
	GPIO_InitStruct.Pull = GPIO_NOPULL;
	GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
	GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
	GPIO_InitStruct.Pin = GPIO_PIN_0;
	HAL_GPIO_Init(GPIOJ, &GPIO_InitStruct);


  // Zero the cross-core shared block BEFORE starting the CM7 core below. This is
  // essential: the .shared_data section is NOLOAD and keeps the previous run's
  // contents (including the init_status "ready" flag) across a warm reset, and
  // the STOP/HSEM boot handshake does NOT reliably hold CM7 back from using
  // shared memory (confirmed in release, not just under the debugger). Clearing
  // the flag here, while CM7 is still unstarted, is what makes CM7's
  // shared_data_is_ready() wait honest - it blocks on a fresh flag, never a stale
  // one. Config is seeded and the ready flag is published later (see below), once
  // dsInitialize() has populated PARS.
  shared_data_init();
#if (FAULT_TEST == 1)
  // failure_hooks test build: clear the CM7 test word (outside shared_data_t).
  // The AXI SRAM can lose the last 32-bit write of CM7 at a reset (64-bit ECC
  // buffer), so CM7 alone cannot clear it before its crash.
  *(volatile uint32_t *)(SHARED_DATA_BASE + SHARED_DATA_MAX_SIZE - 4u) = 0u;
#endif
  // The ADC store's ping-pong and indices too (NOLOAD, like the shared block).
  adc_store_clear();

  #if defined (CM7_BOOT_COMBINED_FLASH)
    #pragma message "CM7 booting from Combined Flash with CM4, the linker script will set the address of the vector table and the startup code will copy the code as needed"
    /* Configure the boot address for CPU1 (Cortex-M7) 
     * from the CM7_FLASH portion in the CM4 binary loaded into its flas 
     * CM7 will handle copying the code from the flash to its ITCM and DTCM as needed */
    HAL_SYSCFG_CM7BootAddConfig(SYSCFG_BOOT_ADDR0, (uint32_t)&cm7_code_start);
  #else
    #pragma message "CM7 booting from default location in FLASH, nothing to change"
  #endif
  // boot m7
  HAL_RCCEx_EnableBootCore(RCC_BOOT_C1);
  
  /* Wait until CPU2 boots and enters in sleep mode*/
  for (uint32_t i = 0; i<1000000; i++)
  {
    __NOP();
  }

  /* USER CODE END 1 */

/* USER CODE BEGIN Boot_Mode_Sequence_1 */



/* USER CODE END Boot_Mode_Sequence_1 */
  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */
  // SDRAM must be Normal memory before anything touches it (MX_FMC_Init, below).
  MPU_Config_SDRAM();

  // Allocate D2 SRAM1-3 to CM4 (RCC_C2_AHB2ENR, through the core's own alias).
  // CM4 .data, .bss, heap and stack live there. D2 already runs while CM4 runs,
  // so startup could fill .data and .bss before this; the bits make the
  // allocation explicit, so D2 also stays in DRun in CM4 sleep modes (RM0399).
  __HAL_RCC_D2SRAM1_CLK_ENABLE();
  __HAL_RCC_D2SRAM2_CLK_ENABLE();
  __HAL_RCC_D2SRAM3_CLK_ENABLE();

  /* Enable oscillator pin */
  __HAL_RCC_GPIOH_CLK_ENABLE();
  GPIO_InitTypeDef  gpio_osc_init_structure;
  gpio_osc_init_structure.Pin = GPIO_PIN_1;
  gpio_osc_init_structure.Mode = GPIO_MODE_OUTPUT_PP;
  gpio_osc_init_structure.Pull = GPIO_PULLUP;
  gpio_osc_init_structure.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOH, &gpio_osc_init_structure);
  HAL_Delay(10);
  HAL_GPIO_WritePin(GPIOH, GPIO_PIN_1, 1);

  /* Configure the system clock */
  SystemClock_Config();

  /* Configure the peripherals common clocks */
  PeriphCommonClock_Config();

  HAL_Delay(10);

  /* When system initialization is finished, Cortex-M4 will release Cortex-M7 by means of
  HSEM notification */
  /*HW semaphore Clock enable*/
  __HAL_RCC_HSEM_CLK_ENABLE();
  /*Take HSEM */
  HAL_HSEM_FastTake(HSEM_ID_0);
  /*Release HSEM in order to notify the CPU1(CM7)*/
  HAL_HSEM_Release(HSEM_ID_0,0);
  /* wait until CPU1 wakes up from stop mode */
  uint32_t timeout = 0xFFFF;
  while((__HAL_RCC_GET_FLAG(RCC_FLAG_D1CKRDY) == RESET) && (timeout-- > 0));
  if ( timeout < 0 )
  {
  Error_Handler();
  }
  /* Wait until CPU2 fully wakes up from sleep mode */
  for (uint32_t i = 0; i<1000000; i++)
  {
    __NOP();
  }
  /* USER CODE END Init */

  /* USER CODE BEGIN SysInit */
  // Turn on the LSE now: it starts while the other peripherals start (spec rtc_enable)
  rtc_time_start();

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  HAL_Delay(1);
  MX_DMA_Init();
  HAL_Delay(1);
  MX_FMC_Init();
  HAL_Delay(10);
  MX_I2C1_Init();
  MX_TIM2_Init();
  HAL_Delay(1);
  /* USER CODE BEGIN 2 */

  // wait for perephirals to properly start
  HAL_Delay(10);

  // Free the I2C1 bus if a slave holds SDA low from a reset in the middle of
  // a transfer (an MCU reset does not reset the ANA board slaves). Before
  // initPMIC(), because the PMIC is on I2C1 too.
  (void)ana_i2c_recover();

  initPMIC();

  HAL_Delay(10);

  // ANA board I/O expander to its boot state (TCA9555 on I2C1)
  ana18b_init();

  // QSPI NOR flash (parameter sets). Before dsInitialize(), which loads them.
  // A failure is reported by mx25l_status(); the store then runs on defaults.
  (void)mx25l_init();
#ifdef MX25L_SELFTEST
  // Destroys the last sector of the store's region (spec T2 acceptance).
  (void)mx25l_selftest(FLASH_STORE_QSPI_BASE + FLASH_STORE_QSPI_SIZE - MX25L_SECTOR_SIZE);
#endif
#ifdef AB_SELFTEST
  // Destroys the two sectors before that one (spec T3 acceptance).
  (void)ab_selftest(FLASH_STORE_QSPI_BASE + FLASH_STORE_QSPI_SIZE - 3u * MX25L_SECTOR_SIZE,
                    FLASH_STORE_QSPI_BASE + FLASH_STORE_QSPI_SIZE - 2u * MX25L_SECTOR_SIZE);
#endif
  
  // a modified version of uSD card initialization that does not get stuck if no sd card present
  // initialize to zero, if a card is detected it will be 1;
  SD_card_detected = 0;
  MX_SDMMC2_SD_Init_User();

  // an example of writing to sd card
  // sdWriteTest();

  // automatic power reset on power up, sometimes needed for the first time
  // if ( resetDetectFlag != RESET_DETECT_FLAG_VALUE )
  // {
  //   resetDetectFlag = RESET_DETECT_FLAG_VALUE;

  //   // do the expected delay before resetting
  //   HAL_Delay(FIRST_RESET_DELAY_MS);

  //   HAL_NVIC_SystemReset();
  // }

  /* Enable USB PHY pin */
  __HAL_RCC_GPIOJ_CLK_ENABLE();
  GPIO_InitTypeDef  gpio_usb_init_structure;
  gpio_usb_init_structure.Pin = GPIO_PIN_4;
  gpio_usb_init_structure.Mode = GPIO_MODE_OUTPUT_PP;
  gpio_usb_init_structure.Pull = GPIO_PULLUP;
  gpio_usb_init_structure.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOJ, &gpio_usb_init_structure);
  HAL_Delay(10);
  HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_4, 0);
  HAL_Delay(10);
  HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_4, 1);
  // wait for USB PHY to properly start
  HAL_Delay(10);

  // Must be called only after 3.1V power supply has setlled and the PJ_4 is pulled high
  MX_USB_DEVICE_Init();

  // an example of writing to sd card
  // sdWriteTest();

  // RTC: wait for the LSE, set up the RTC (a running RTC keeps its time).
  // Before fw_update_boot(): its record writes at the boot get the time
  // (spec rtc_timestamps). No FreeRTOS call here, so the HAL tick still runs.
  rtc_time_init();

  // Firmware update record (QSPI). Before dsInitialize(): the registers show it.
  fw_update_boot();

  /* initialize datastream interface */    
  dsInitialize();

  
  /* Finish the cross-core shared-block handshake. The block was already ZEROED at
   * the very start of main() (before the CM7 core was started) - that pre-start
   * zeroing is what makes CM7's shared_data_is_ready() wait honest. Now that
   * dsInitialize() has populated PARS, seed CM7's boot-time HRTIM frequency
   * configuration from the parameters and publish the ready flag LAST. Publishing
   * here is what releases CM7 from its wait, so CM7 does not start the PWM until
   * CM4 has finished its own initialization and handed over a valid config. */
  SHARED.pwm_clock_divider_power = PARS.byName.PWM_CLOCK_DIVIDER_POWER;
  SHARED.pwm_period_counts       = PARS.byName.PWM_PERIOD_COUNTS;
  SHARED.adc_freq_divider        = PARS.byName.ADC_FREQ_DIVIDER;
  SHARED.regulation_divider      = PARS.byName.REGULATION_FREQ_DIVIDER;

  /* ADC offset/gain calibration. The supervisor refreshes these at 100 Hz, but they
   * MUST also be seeded here: the shared block is zeroed at boot, and CM7 starts
   * regulating as soon as the ready flag goes up - well before the supervisor task
   * has run a single pass. A gain of 0 in that window reads every channel as 0 V,
   * which drives the loop to its duty limit. See shared_data.h. */
  for (uint32_t i = 0; i < SHARED_ADC_CHANNELS; i++)
  {
      SHARED.adc_offset[i] = PARS.byName.ADC_OFFSET[i];
      SHARED.adc_gain[i]   = PARS.byName.ADC_GAIN[i];
  }

  /* AD7606C configuration CM7 programs the chip with before CONVST starts. Same
   * rule as the calibration above: it has to be in place before the ready flag,
   * because CM7 acts on it immediately. */
  {
      ad7606c_settings_t adc_settings;
      ad7606c_params_to_settings(&PARS, &adc_settings);
      SHARED.adc_settings = adc_settings;
      // The input switches follow these codes: a differential channel goes to
      // its ADCx- input only after CM7 has programmed its code (IR3).
      ana18b_request_ranges(adc_settings.range);
  }

  shared_data_publish_ready();

  // Initialize FreeRTOS+TCP
  TCPIP_init();
  
  // Register user defined CLI commands
  vRegisterApplicationCLICommands();
#if (FAULT_TEST == 1)
  vRegisterFaultTestCommand();
#endif
  // Crash records of the last run: FW:CRASH, and the debug log line (sent when
  // the network is up). The Flash store task copies them to the QSPI log.
  crash_log_register_cli();
  crash_log_boot_report();

  // RTC: the access lock, RTC:GET and RTC:SET
  rtc_time_register_cli();

  // Task for toggling LED periodically
  task_app_led_create();

  // The lock that the USB and the TCP console share
  console_create();

  // start Tasks to handle USB serial link
  usb_uart_start();

  task_app_supervisor_create();

  // Power supply: judges the measurements and the regulation (spec ps_task).
  // After the Supervisor, which enables the HRTIM clock at its start.
  task_app_ps_create();

  // State machine: OFF / STANDBY / ON / INTERLOCK, owns the CM7 loop
  // request (spec machine_task). The Logger and CM4 Regulator tasks are
  // not created, so their commands are refused.
  task_app_machine_create();

  // ANA18b: the ANA board (I/O expander, TMP117 into ANA_TEMPERATURE), and the setup and
  // the calibration of the AD7606C
  task_app_ana18b_create();

  // Parameter store: writes saves to flash in the background.
  task_app_flash_store_create();

  // Firmware update: download over TCP into the QSPI (the store task does the QSPI work)
  task_app_fw_update_create();

  // Start sdcard logging task
  task_app_sdcard_logger_create();
  
  // Creates and starts the software timers: a failure is fatal (FH6).
  if (startFreeRTOSTaskTimers() != pdPASS)
  {
    CREATE_FAILED();
  }
  
  /* Start scheduler */
  vTaskStartScheduler();

  /* We should never get here as control is now taken by the scheduler */

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
	  // HAL_GPIO_TogglePin(LED_R_GPIO_Port, LED_R_Pin);
    HAL_GPIO_TogglePin(LED_G_GPIO_Port, LED_G_Pin);
	  HAL_Delay(200);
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
   RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
   RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS;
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
/* SDRAM (0xC0000000, 8 MB) as Normal, non-cacheable, shareable, no execute.
 * The default memory map makes it Device memory, where unaligned accesses
 * fault. Everything else keeps the default map (PRIVDEFENA). */
static void MPU_Config_SDRAM(void)
{
  MPU_Region_InitTypeDef r = {0};

  HAL_MPU_Disable();

  r.Enable           = MPU_REGION_ENABLE;
  r.Number           = MPU_REGION_NUMBER0;
  r.BaseAddress      = 0xC0000000;
  r.Size             = MPU_REGION_SIZE_8MB;
  r.SubRegionDisable = 0x00;
  r.TypeExtField     = MPU_TEX_LEVEL1;          // TEX=1, C=0, B=0: Normal, non-cacheable
  r.AccessPermission = MPU_REGION_FULL_ACCESS;
  r.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
  r.IsShareable      = MPU_ACCESS_SHAREABLE;
  r.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
  r.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
  HAL_MPU_ConfigRegion(&r);

  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

#if (FAULT_TEST == 1)
/* failure_hooks test build only. CLI "FAULT:TEST <kind> [addr]" makes one
 * failure on purpose (tests T1-T5). */
#include "FreeRTOS_CLI.h"
#include "queue.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Test word at the end of the 4 KB SHARED area. shared_data_t does not use it.
 * CM7 makes a fault when it reads FAULT_TEST_CM7_MAGIC there. */
#define FAULT_TEST_CM7_WORD   (*(volatile uint32_t *)(SHARED_DATA_BASE + SHARED_DATA_MAX_SIZE - 4u))
#define FAULT_TEST_CM7_MAGIC  0xFA017E57u
#define FAULT_TEST_BAD_ADDR   0x60000000u   /* FMC bank 1: not configured */
#define FAULT_TEST_MALLOC_MAX 512u

static void *m_fault_test_blocks[FAULT_TEST_MALLOC_MAX];

static BaseType_t prvFaultTest(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0, len_addr = 0;
    const char *kind = FreeRTOS_CLIGetParameter(cmd, 1, &len);
    const char *addr_text = FreeRTOS_CLIGetParameter(cmd, 2, &len_addr);
    const uint32_t addr = (addr_text != NULL) ? (uint32_t)strtoul(addr_text, NULL, 0) : FAULT_TEST_BAD_ADDR;

    if ((kind != NULL) && (strncmp(kind, "MALLOC", 6) == 0))
    {
        /* T1: allocate 1 KB blocks until the heap is full, then release all. */
        const size_t free_before = xPortGetFreeHeapSize();
        uint32_t n = 0u;
        while (n < FAULT_TEST_MALLOC_MAX)
        {
            m_fault_test_blocks[n] = pvPortMalloc(1024u);
            if (m_fault_test_blocks[n] == NULL)
            {
                break;
            }
            n++;
        }
        const size_t free_full = xPortGetFreeHeapSize();
        for (uint32_t i = 0u; i < n; i++)
        {
            vPortFree(m_fault_test_blocks[i]);
        }
        snprintf(out, max, "MALLOC: %lu blocks of 1 KB, free heap %lu -> %lu -> %lu\r\n",
                 (unsigned long)n, (unsigned long)free_before, (unsigned long)free_full,
                 (unsigned long)xPortGetFreeHeapSize());
    }
    else if ((kind != NULL) && (strncmp(kind, "ASSERT", 6) == 0))
    {
        configASSERT(0);   /* T2 */
        snprintf(out, max, "ASSERT: returned\r\n");
    }
    else if ((kind != NULL) && (strncmp(kind, "HARDFAULT7", 10) == 0))
    {
        FAULT_TEST_CM7_WORD = FAULT_TEST_CM7_MAGIC;   /* T3 on CM7 */
        snprintf(out, max, "HARDFAULT7: CM7 fault requested\r\n");
    }
    else if ((kind != NULL) && (strncmp(kind, "HARDFAULT", 9) == 0))
    {
        const uint32_t value = *(volatile uint32_t *)addr;   /* T3 on CM4 */
        snprintf(out, max, "HARDFAULT: read 0x%08lX at 0x%08lX, no fault\r\n",
                 (unsigned long)value, (unsigned long)addr);
    }
    else if ((kind != NULL) && (strncmp(kind, "ERROR", 5) == 0))
    {
        Error_Handler();   /* T5 */
        snprintf(out, max, "ERROR: returned\r\n");
    }
    else if ((kind != NULL) && (strncmp(kind, "CREATE", 6) == 0))
    {
        /* T5: a create call that fails, with the check of the real create calls. */
        QueueHandle_t q = xQueueCreate(100000u, 16u);
        if (q == NULL)
        {
            CREATE_FAILED();
        }
        snprintf(out, max, "CREATE: handle 0x%08lX, the code continues\r\n", (unsigned long)(uintptr_t)q);
    }
    else
    {
        snprintf(out, max, "use FAULT:TEST MALLOC|ASSERT|HARDFAULT [addr]|HARDFAULT7|ERROR|CREATE\r\n");
    }
    return pdFALSE;
}

static const CLI_Command_Definition_t FaultTestCommand =
{
    "FAULT:TEST",
    "\r\nFAULT:TEST <kind> [addr] :\r\n Test build: make one failure (MALLOC, ASSERT, HARDFAULT, HARDFAULT7, ERROR, CREATE).\r\n",
    prvFaultTest,
    -1
};

void vRegisterFaultTestCommand(void)
{
    FreeRTOS_CLIRegisterCommand(&FaultTestCommand);
}
#endif /* FAULT_TEST */

/* Spec failure_hooks, FH4: count the failure, keep the task and the size,
 * set MALLOC_FAILED_WARNING_BIT, and continue. The caller handles the NULL
 * (FreeRTOS+TCP counts a network buffer that it cannot get). */
void vApplicationMallocFailedHook( void )
{
    crash_log_malloc_failed();
}
/*-----------------------------------------------------------*/

/* The kernel found a stack overflow at a task switch (method 2). The memory
 * next to the stack can be damaged: a fatal failure with the task name. */
void vApplicationStackOverflowHook( TaskHandle_t xTask, char *pcTaskName )
{
    ( void ) xTask;
    crash_fatal( crash_cause_STACK_OVERFLOW, NULL, 0u, pcTaskName, 0u );
}
/*-----------------------------------------------------------*/

/* configASSERT failed: a fatal failure with the file and the line. */
void vAssertCalled( const char * pcFile,
                    uint32_t ulLine )
{
    crash_fatal( crash_cause_ASSERT, pcFile, ulLine, NULL, 0u );
}
/* USER CODE END 4 */

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM4 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM4)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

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
