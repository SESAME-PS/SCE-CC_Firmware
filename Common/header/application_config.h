/*
 * application_config.h
 *
 * Created: 11/1/2018 12:19:06 PM
 *  Author: Sofian.jafar
 *
    ***************************************************************************
    *    Configure the different aspects of the application                   *
    ***************************************************************************
    1 tab == 4 spaces!
*/

#ifndef APPLICATION_CONFIG_H_
#define APPLICATION_CONFIG_H_

#ifdef CORE_CM4
	#include "FreeRTOSConfig.h"
#endif
#include "apptypes.h"
#include "main.h"

// define base address of SRAM3
#define D2_SRAM3_BASE               0x30040000UL
/* Firmware version */
#define FW_VERSION                  0.1f

/* Enable ICache and DCache */
#define ENABLE_ICACHE               0

#define ENABLE_DCACHE               0
#if (ENABLE_DCACHE == 1)
    #define CONF_BOARD_ENABLE_CACHE
#endif

/* Enable DWT cycle instrumentation of the CM7 fast-path interrupts. CM7 only;
 * CM4 ignores it. Read the results in the CubeIDE live-expression view - they
 * never reach shared memory or the datastream registers. See isr_profile.h.
 *
 * OFF by default, and it must stay off in production. Measured on Release -O3,
 * the bracket takes HRTIM1_TIMA_IRQHandler from 32 instructions to 76 - it more
 * than doubles the handler it is measuring. That is survivable (both are far
 * inside the 2000-cycle PWM period) and the overhead is calibrated out at boot
 * rather than assumed - see g_prof_overhead_cycles - but it is not
 * something to carry in a shipping build, and it is why the idle-counter
 * cross-check matters: that one perturbs nothing.
 *
 * Measure on Release. Debug is -Og and its numbers mean nothing. */
#define ENABLE_ISR_PROFILING        0

/****************************************************
 ********** Power On reset definitions **************
 ****************************************************/
// value to be stored in order to detect reset has occured in the previous run

#define RESET_DETECT_FLAG_VALUE    0xABC123E0
#define FIRST_RESET_DELAY_MS       5000

/* set TESTING to 1 to be able to control the DAC and I/O values directly */
#define TESTING                     0
/* if TESTING is enabled do you want the calibration procedure to be enabled?
 * if calibration is enabled the I/O pins controlling the calibration procedure
 * will not be available for direct manipulation */
#define ENABLE_CAL                  1

/* Enable allocating functions in ITCM */
#define ALLOCATE_FUNCTIONS_IN_ITCM  1

// This is handled in the linker script for this project
#if (ALLOCATE_FUNCTIONS_IN_ITCM == 0)
    #define ITCM_FUNCTION   __attribute__((section(".itcmram")))
#else
    #define ITCM_FUNCTION
#endif

/****************************************************
 ***** EXTRA Definitions for application macros *****
 ****************************************************/
// use notifications for blocking messaging between tasks
#define xTaskMessageWait(message)   xTaskNotifyWait( 0xffffffff, 0xffffffff, message, portMAX_DELAY)

// gpio_set_pin_level helper macro
#define set_pin(port, pin, level)   HAL_GPIO_WritePin(port, pin, level)
#define get_pin(port, pin)          HAL_GPIO_ReadPin(port, pin)

// set and unset bit helper macro
#define set_bit(register, mask)     register |= mask
#define unset_bit(register, mask)   register &= ~mask             

/************************
 ***** ADC Settings *****
 ************************/
// number of ADC channels, each ADC chip adds 6 channels
#define ADC_CHANNELS                8

#define ADC_BITS                    18
/* No global volts-per-LSB: each channel's scale follows its AD7606C range. Use
 * ADC_volts_per_lsb(channel) on CM4; CM7 scales inside read_ADC(). */
#define ADC_SCALE_REFERENCE_10V     10  //in Volts
#define ADC_SCALE_REFERENCE_1V      1  //in Volts

/* ADC uses TIMER_0 (set at 10kHz) for sampling, maximum frequency is 10ksample/s
   ADC sampling period = ADC_SAMPLING_PERIOD_MULT * CONF_TC0_TIMER_RC_TICK */
#define ADC_SAMPLING_PERIOD_MULT    1

/**********************************************
 ***** PWM <-> ADC <-> regulation timing  *****
 **********************************************/
/* The whole timing chain - its defaults, its limits, and the hardware constants
 * behind them - lives in timebase_config.h, which is deliberately free of every
 * HAL and RTOS dependency so the pure timing modules and the host test harness
 * can share it. Included here so both cores keep seeing those names through
 * application_config.h exactly as they did before.
 *
 * The arithmetic that turns those parameters into HRTIM register values, and the
 * validation and fallback rules around them, live in CM7's timebase.c. */
#include "timebase_config.h"

/************************
 ***** DAC Settings *****
 ************************/
#define DAC_CHANNELS                4
#define DAC_BITS                    16
#define DAC_SAMPLE_LENGTH           DAC_BITS / 8 // in bytes
#define DAC_OUTPUT_VOLTAGE          12.5
#define DAC_BIT_RESOLUTION          (((1 << DAC_BITS)-1)/DAC_OUTPUT_VOLTAGE)
#define DAC_VOLT_PER_BIT            1 / DAC_BIT_RESOLUTION
// this value will be used with the PS maximum values (parameter.V_MAX_PS_PS) to calculate DAC output scaling
#define DAC_SCALE_REFERENCE        10  // in Volts

#define DAC_PRESCALE                DAC_BIT_RESOLUTION * DAC_SCALE_REFERENCE

// number of ticks before a timeout
#define DAC_TIMEOUT                 100

/************************
 **** FLASH Settings ****
 ************************/
#define FLASH_CHUNK_SIZE                256    // This is in bits, maximum allowed programming buffer for flash at a time
#define FLASH_BYTES_PER_CHUNK           (FLASH_CHUNK_SIZE / 8)
#define FLASH_CHUNKS_PER_BANK           (FLASH_BANK_SIZE / FLASH_BYTES_PER_CHUNK)   // This is in bytes
#define FLASH_CHUNKS_PER_SECTOR         (FLASH_SECTOR_SIZE / FLASH_BYTES_PER_CHUNK)   // This is in bytes
#define FLASH_PARS_PER_CHUNK            (FLASH_BYTES_PER_CHUNK / sizeof(uint32_t))
// Layout of the stored parameters (flash_store.c). Bump whenever
// ds_sce2_cc_parameters.h changes - fields added, removed, reordered or retyped:
// a stored record whose layout does not match is ignored and the device boots
// on defaults (with PARAMS_DEFAULTS_WARNING_BIT set).
#define PARAMETERS_LAYOUT_VERSION       1u

// Region of the QSPI flash (byte offsets in the chip) reserved for the
// parameter store. Clear of Arduino's MBR at 0 and Wi-Fi image at 15.5 MB.
// Spec: Documents_Tools/specs/Done/parameter_sets_qspi/parameter_sets_qspi.md
#define FLASH_STORE_QSPI_BASE           0x00E00000u
#define FLASH_STORE_QSPI_SIZE           0x00100000u
#define FLASH_STORE_SET_COUNT           8u          // parameter sets the user can save and load
#define FLASH_STORE_SYSTEM_LAYOUT       1u          // bump if flash_store.c's system record changes

// T7 robustness test builds only (parameter_sets_qspi spec). Keep both off in
// a normal build. The rig scripts are in the spec folder.
// #define FLASH_STORE_CUT_TEST            // CLI "CUT:ARM ms": reset the MCU ms after the next save or load starts
// #define MX25L_FORCE_OFFLINE          // treat the QSPI chip as absent (boot on defaults, OFFLINE)

// Network driver test builds only (network_interface spec, section 6). Keep
// all off in a normal build. The rig scripts are in the spec folder.
// #define NI_TEST                         // test counters, CLI "NET:STAT [CLR]" and "NET:FAULT FBE|MAC|RBU|TXHOLD|MUTEX|TXFAIL"
// #define NI_TEST_INIT_FAIL            // with NI_TEST: act as if HAL_ETH_Init() failed (T8)
#define DEFAULT_DEVICE_ID               (uint32_t)(0xFFFFFFFF - 0x000000AA)         // Some unique ID for the device as a default

/************************
 ***** I2C Settings *****
 ************************/
// number of Temperature sensors
#define TEMPERATURE_SENSOR_COUNT        2

#define TEMPERATURE_SENSOR_BITS         16
#define CONVERT_TEMPERATURE_READING(x)  ((float) x) / ((float) 16) 

/* ADC uses TIMER_0 (set at 10kHz) for sampling, maximum frequency is 10ksample/s
   ADC sampling period = ADC_SAMPLING_PERIOD_MULT * CONF_TC0_TIMER_RC_TICK */
#define I2C_SAMPLING_PERIOD_MULT        1
#define TEMPERATURE_BUFFER_LENGTH       2

#define TEMPERATURE_SENSOR_ONE_SHOT_ENABLE   0x80
#define TEMPERATURE_SENSOR_ONE_SHOT_DISABLE  0x00

#define TEMPERATURE_SENSOR_9_BIT_RESOLUTION  0x00
#define TEMPERATURE_SENSOR_10_BIT_RESOLUTION 0x20
#define TEMPERATURE_SENSOR_11_BIT_RESOLUTION 0x40
#define TEMPERATURE_SENSOR_12_BIT_RESOLUTION 0x60

#define TEMPERATURE_SENSOR_READING_REGISTER  0x00
#define TEMPERATURE_SENSOR_CONFIG_REGISTER   0x01

/************************
 ***** Tasks Config *****
 ************************/

/********* Application TCP servers (tcp_server.c) **********/
// Spec: Documents_Tools/specs/Done/tcp_servers/tcp_servers.md
// Interval at which a session looks for a waiting client
#define TCP_SERVER_ACCEPT_POLL_MS       50
// Listen backlog: the served client and one waiting client
#define TCP_SERVER_LISTEN_BACKLOG       2
// Time between the FIN to a refused or replaced client and the close of its socket
#define TCP_SERVER_REFUSE_DELAY_MS      10
// Maximum time to wait for a closed session to finish
#define TCP_SERVER_CLOSE_TIMEOUT_MS     1000
// Time between two attempts to open a listen socket
#define TCP_SERVER_RETRY_MS             1000

/**************** TCP CLI ***********************/
// Session buffers: lines are at most 60 bytes, one output chunk at most 1024 bytes
#define TCP_CLI_RX_BUFFER_SIZE          512
#define TCP_CLI_RX_WINDOW_MSS           1
#define TCP_CLI_TX_BUFFER_SIZE          2048
#define TCP_CLI_TX_WINDOW_MSS           1
// Task Priority
#define TCP_CLI_TASK_PRIORITY           tskIDLE_PRIORITY + 5
// Task stack size
#define TCP_CLI_TASK_STACK_SIZE         6 * configMINIMAL_STACK_SIZE
// Task name
#define TCP_CLI_TASK_NAME               "[A] TCP CLI"
// Port for TCP telnet interface
#define TCP_CLI_PORT                    2008

/****** TCP Datastream control interface **********/
// Task Priority
#define TCP_DATASTREAM_TASK_PRIORITY    tskIDLE_PRIORITY + 6
// Task stack size
#define TCP_DATASTREAM_TASK_STACK_SIZE  2 * configMINIMAL_STACK_SIZE
// Task name
#define TCP_DATASTREAM_TASK_NAME        "[A] TCP DSTREAM"
// Port for TCP socket interface
#define TCP_DATASTREAM_PORT             2009

/****** UDP Datastream control interface **********/
// Task Priority
#define UDP_DATASTREAM_TASK_PRIORITY    tskIDLE_PRIORITY + 6
// Task stack size
#define UDP_DATASTREAM_TASK_STACK_SIZE  2 * configMINIMAL_STACK_SIZE
// Task name
#define UDP_DATASTREAM_TASK_NAME        "[A] UDP DSTREAM"
// Port for UDP socket interface
#define UDP_DATASTREAM_PORT             2010

/**************** TCP Debug CLI ***********************/
#define TCP_DEBUG_LOG_TASK_CREATE           1
#if( TCP_DEBUG_LOG_TASK_CREATE == 1 )
    // Task Priority
    #define TCP_DEBUG_LOG_TASK_PRIORITY     tskIDLE_PRIORITY + 8
    // Task stack size
    #define TCP_DEBUG_LOG_TASK_STACK_SIZE   8 * configMINIMAL_STACK_SIZE
    // Task name
    #define TCP_DEBUG_LOG_TASK_NAME         "[A] TCP DEBUG CLI"
    // Port for TCP telnet interface
    #define TCP_DEBUG_LOG_PORT              2020
    // Session buffers (spec tcp_servers, D3): output only
    #define TCP_DEBUG_LOG_RX_BUFFER_SIZE    256
    #define TCP_DEBUG_LOG_RX_WINDOW_MSS     1
    #define TCP_DEBUG_LOG_TX_BUFFER_SIZE    2048
    #define TCP_DEBUG_LOG_TX_WINDOW_MSS     1
    // Test only: 1 adds the CLI command "debug-test N" (spec tcp_servers, T5). Keep 0.
    #define TCP_DEBUG_LOG_TEST              0
    // maximum message size
    #define DEBUG_MAX_MESSAGE_SIZE          400
    // Queue size
    #define TCPDebugQueue_SIZE              16
#endif

/**************** USB CLI ***********************/
// Task Priority
#define USB_CLI_TASK_PRIORITY           (tskIDLE_PRIORITY + 1)
// Task stack size
#define USB_CLI_TASK_STACK_SIZE         ( 10 * configMINIMAL_STACK_SIZE )
// Task name
#define USB_CLI_TASK_NAME               "[A] USB CLI"

/**************** USB info print ***********************/
// Task Priority
#define USB_INFO_TASK_STACK_PRIORITY    (tskIDLE_PRIORITY + 1)
// Task stack size
#define USB_INFO_TASK_STACK_SIZE        ( 6 * configMINIMAL_STACK_SIZE )
// Task name
#define USB_INFO_TASK_NAME              "[A] USB Info"


/**************** UDP CLI ***********************/
// If the application has UDP Command Line Interface or not
#define CREATE_UDP_CLI_TASK          0
// if TCP_CLI task is being created configure it
#if( CREATE_UDP_CLI_TASK == 1 )
    // Task Priority
    #define UDP_CLI_TASK_PRIORITY       tskIDLE_PRIORITY + 1
    // Task stack size
    #define UDP_CLI_TASK_STACK_SIZE     6 * configMINIMAL_STACK_SIZE
    // Port for UDP telnet interface
    #define UDP_CLI_PORT                2007
#endif

/**************** Firmware Download ***********************/
// Task Priority
#define FIRMWARE_DL_TASK_PRIORITY           (tskIDLE_PRIORITY + 1)
// Task stack size
#define FIRMWARE_DL_TASK_STACK_SIZE         ( 4 * configMINIMAL_STACK_SIZE )
// Task name
#define FIRMWARE_DL_TASK_NAME               "[A] FIRMWARE DL"
// Port for TCP socket interface
#define FIRMWARE_DL_PORT                    2025
// location to write downloaded file (this should be the begining of Block 2)
#define FIRMWARE_DL_FLASH_ADDRESS           0x08100000
// Timeout time in ms for receiving data
#define FIRMWARE_DL_TIMEOUT                 10000
// number of sectors used for firmware
#define FIRMWARE_SECTORS                    7
// maximum allowed size for firmware
#define FIRMWARE_MAX_SIZE                   FLASH_SECTOR_SIZE * FIRMWARE_SECTORS

/**************** ADC Logger *******************/
    // Task Priority
    #define LOGGER_TASK_PRIORITY        tskIDLE_PRIORITY + 9
    // Task stack size
    #define LOGGER_TASK_STACK_SIZE      2 * configMINIMAL_STACK_SIZE
    // Task name
    #define LOGGER_TASK_NAME            "[A] ADC Logger"
    // Logger  buffer depth
    #define LOGGER_BUFFER_LENGTH        4096
    #define LOGGER_INTERLOCK_LENGTH        LOGGER_BUFFER_LENGTH / 4

    #define LOGGER_SAMPLING_PERIOD      20  // multiples of 100us of TIMER_0
    // number of bits to shift for general status register
    #define LOGGER_STATUS_BIT_SHIFT     16

/**************** ADC Log Dump *******************/
    // Task Priority
    #define LOG_DUMP_TASK_PRIORITY      tskIDLE_PRIORITY + 2
    // Task stack size
    #define LOG_DUMP_TASK_STACK_SIZE    4 * configMINIMAL_STACK_SIZE
    // Task name
    #define LOG_DUMP_TASK_NAME          "[A] Log Dump"
    // number of bits to shift for general status register
    #define LOG_DUMP_STATUS_BIT_SHIFT   16
    // Port for TCP socket
    #define LOG_DUMP_PORT               2011
    // Session buffers (spec tcp_servers, D3): requests are 2 bytes, dumps are long
    #define LOG_DUMP_RX_BUFFER_SIZE     256
    #define LOG_DUMP_RX_WINDOW_MSS      1
    #define LOG_DUMP_TX_BUFFER_SIZE     4096
    #define LOG_DUMP_TX_WINDOW_MSS      2
    // Dump output is sent in chunks of this size, not one send per value
    // (spec dump_cable_stall, D1). Static RAM, not on the task stack.
    #define LOG_DUMP_SEND_CHUNK         1024

/**************** State Machine **********************/
    // Task Priority
    #define MACHINE_TASK_PRIORITY       tskIDLE_PRIORITY + 4
    // Task stack size
    #define MACHINE_TASK_STACK_SIZE     2 * configMINIMAL_STACK_SIZE
    // Task name
    #define MACHINE_TASK_NAME           "[A] Machine"
    // Transient count
    #define MACHINE_TRANSIENT_COUNT     10
    // number of bits to shift for general status register
    #define MACHINE_STATUS_BIT_SHIFT    0
    
/**************** Supervisor **********************/
    // Task Priority
    #define SUPERVISOR_TASK_PRIORITY        tskIDLE_PRIORITY + 7
    // Task stack size
    #define SUPERVISOR_TASK_STACK_SIZE      2 * configMINIMAL_STACK_SIZE
    // Task name
    #define SUPERVISOR_TASK_NAME            "[A] Supervisor"

/**************** ANA board (I2C1) **********************/
    // Task Priority - slow housekeeping, below everything that matters to regulation
    #define ANA_BOARD_TASK_PRIORITY         tskIDLE_PRIORITY + 2
    // Task stack size. +32 words over 2 x minimal: 23 % was free at REGRESSION N5
    // with 128 words, below the 25 % limit (spec i2c_bus_recovery, 6.4).
    #define ANA_BOARD_TASK_STACK_SIZE       ( 2 * configMINIMAL_STACK_SIZE + 32 )
    // Task name
    #define ANA_BOARD_TASK_NAME             "[A] ANA Board"

/**************** AD7606C calibration **********************/
    // Task Priority - housekeeping; it mostly waits on the ADC and on CM7
    #define ADC_CAL_TASK_PRIORITY           tskIDLE_PRIORITY + 3
    // Task stack size
    #define ADC_CAL_TASK_STACK_SIZE         3 * configMINIMAL_STACK_SIZE
    // Task name
    #define ADC_CAL_TASK_NAME               "[A] ADC Cal"
    // Slowest achieved ADC rate a calibration may run at. Each measurement waits
    // whole ring refills (ADC_STORE_LIVE_ROWS samples), so at 100 Hz one ring is
    // 5 s and a calibration takes many minutes; below it, refuse.
    #define ADC_CAL_MIN_RATE_HZ             100.0f

/**************** Parameter store **********************/
    // Task Priority - lowest useful: a save may wait seconds on a sector erase
    #define FLASH_STORE_TASK_PRIORITY       tskIDLE_PRIORITY + 1
    // Task stack size
    #define FLASH_STORE_TASK_STACK_SIZE     8 * configMINIMAL_STACK_SIZE   // HAL QSPI calls + content checks
    // Task name
    #define FLASH_STORE_TASK_NAME           "[A] Flash store"
    // How long MEMORY_RESET must be held at boot to start on defaults
    #define FLASH_STORE_FACTORY_RESET_MS    3000u

/**************** PS **********************/
    // Task Priority
    #define PS_TASK_PRIORITY           tskIDLE_PRIORITY + 3
    // Task stack size
    #define PS_TASK_STACK_SIZE         2 * configMINIMAL_STACK_SIZE
    // Task name
    #define PS_TASK_NAME               "[A] PS"
    // Transient count
    #define PS_TRANSIENT_COUNT         50
    // number of bits to shift for general status register
    #define PS_STATUS_BIT_SHIFT        8

/**************** Regulator **********************/
// If the application regulation task is running or not
    // Task Priority
    #define REGULATOR_TASK_PRIORITY     tskIDLE_PRIORITY + 8
    // Task stack size
    #define REGULATOR_TASK_STACK_SIZE   3 * configMINIMAL_STACK_SIZE
    // regulation sample rate for the STANBY regulation, this is tied to the FreeRTOS timer
    #define REGULATOR_STANDBY_FREQUENCY (float) 100
    // Task name
    #define REGULATOR_TASK_NAME         "[A] Regulator"
    // number of bits to shift for general status register
    #define REGULATOR_STATUS_BIT_SHIFT  12

/**************** sd card logger ***********************/
// Task Priority
#define SDCARD_LOGGER_STACK_PRIORITY      configMAX_PRIORITIES - 1
// Task stack size
#define SDCARD_LOGGER_STACK_SIZE          ( 15 * configMINIMAL_STACK_SIZE )
// Task name
#define SDCARD_LOGGER_NAME                "[A] SDCard Logger"
// wait time at boot
#define SDCARD_LOGGER_BOOT_WAIT           pdMS_TO_TICKS(5 * 1000)    // 30 seconds wait until log starts
// new entry interval
#define SDCARD_LOGGER_NEW_ENTRY_INTERVAL  pdMS_TO_TICKS(2 * 1000)     // 2 seconds
// new file interval
#define SDCARD_LOGGER_NEW_FILE_INTERVAL   pdMS_TO_TICKS(7200 * 1000)	//pdMS_TO_TICKS(1000 * 3600)  // 1 hour

/**************** LEDs toggling **********************/
// Task Priority, set it to highest priority
#define LED_TASK_STACK_PRIORITY         (configMAX_PRIORITIES - 1)
// Task stack size
#define LED_TASK_STACK_SIZE             1 * configMINIMAL_STACK_SIZE
// Task name
#define LED1_TASK_NAME                   "[A] LED1"
#define LED2_TASK_NAME                   "[A] LED2"

#define LED_MAX_PERIOD_MS               5000
#define LED_MIN_PERIOD_MS               50

#define LED_STARTUP_PERIOD_0_MS         2000
#define LED_STARTUP_PERIOD_1_MS         2000
#define LED_ETH_CONNECTED_PERIOD_0_MS   1000
#define LED_ETH_CONNECTED_PERIOD_1_MS   500
#define LED_INTERLOCK_PERIOD_0_MS       100
#define LED_INTERLOCK_PERIOD_1_MS       100

#define LED1_INDEX                      0
#define LED2_INDEX                      1

#endif /* APPLICATION_CONFIG_H_ */
