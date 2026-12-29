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

// Send a message to a task only if the task exists (spec machine_task, R1 and
// R4). xTaskNotify() with a NULL handle fails configASSERT and stops CM4
// (fault A). True when the task got the message; false for a NULL handle, or
// when eSetValueWithoutOverwrite finds a message that is not read yet.
#define app_notify(task, message, action) \
    ( ((task) != NULL) && (xTaskNotify((task), (uint32_t)(message), (action)) == pdPASS) )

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
// Layout of the stored parameters (flash_store.c).
// ADD NEW PARAMETERS ONLY AT THE END of ds_sce2_cc_parameters.h, and do not
// change this number: the stored sets still load, and the new parameters get
// their defaults (spec parameter_set_names, SN6).
// Bump it when fields are removed, reordered or retyped: a stored record of
// another version is ignored and the device boots on defaults (with
// PARAMS_DEFAULTS_WARNING_BIT set). All stored sets then read as empty.
#define PARAMETERS_LAYOUT_VERSION       1u

// Region of the QSPI flash (byte offsets in the chip) reserved for the
// parameter store. Clear of Arduino's MBR at 0 and Wi-Fi image at 15.5 MB.
// Spec: Documents_Tools/specs/Done/parameter_sets_qspi/parameter_sets_qspi.md
#define FLASH_STORE_QSPI_BASE           0x00E00000u
#define FLASH_STORE_QSPI_SIZE           0x00100000u
#define FLASH_STORE_SET_COUNT           8u          // parameter sets the user can save and load
// History of the interlocks and warnings (event_history.c, spec fault_history):
// a ring of 16 sectors of 4 KB with 2048 events of 32 bytes, after the crash log.
#define HISTORY_QSPI_BASE               0x00320000u
#define HISTORY_QSPI_SECTORS            16u
#define HISTORY_RAM_EVENTS              128u        // events in RAM until the flash has them
#define FLASH_STORE_SYSTEM_LAYOUT       1u          // bump if flash_store.c's system record changes

// T7 robustness test builds only (parameter_sets_qspi spec). Keep both off in
// a normal build. The rig scripts are in the spec folder.
// #define FLASH_STORE_CUT_TEST            // CLI "CUT:ARM ms": reset the MCU ms after the next save, load or rename starts
// #define MX25L_FORCE_OFFLINE          // treat the QSPI chip as absent (boot on defaults, OFFLINE)

// Network driver test builds only (network_interface spec, section 6). Keep
// all off in a normal build. The rig scripts are in the spec folder.
// #define NI_TEST                         // test counters, CLI "NET:STAT [CLR]" and "NET:FAULT FBE|MAC|RBU|TXHOLD|MUTEX|TXFAIL"
// #define NI_TEST_INIT_FAIL            // with NI_TEST: act as if HAL_ETH_Init() failed (T8)

// Test only (failure_hooks spec, tests T1-T5). Keep it 0 in a normal build.
// 1: the CLI command "FAULT:TEST MALLOC|ASSERT|HARDFAULT|HARDFAULT7|ERROR|CREATE"
// makes one failure on purpose. The rig scripts are in the spec folder.
#define FAULT_TEST                      0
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
// Task stack size in words: 241 used at the worst case, rule TS1 (spec task_stack_sizing)
#define TCP_CLI_TASK_STACK_SIZE         ( 352 )
// Task name
#define TCP_CLI_TASK_NAME               "[A] TCP CLI"
// Port for TCP telnet interface
#define TCP_CLI_PORT                    22008

/**************** Control panel ***********************/
// Panel in a text terminal. Spec: Documents_Tools/specs/Done/tcp_control_panel/tcp_control_panel.md
// Session buffers: keys are 1 to 6 bytes; the first picture is about 3.4 KB
#define CONTROL_PANEL_RX_BUFFER_SIZE    256
#define CONTROL_PANEL_RX_WINDOW_MSS     1
#define CONTROL_PANEL_TX_BUFFER_SIZE    4096
#define CONTROL_PANEL_TX_WINDOW_MSS     2
// Task Priority: below the datastream and the consoles
#define CONTROL_PANEL_TASK_PRIORITY     (tskIDLE_PRIORITY + 2)
// Task stack size, in words: 266 used at the worst measured case (cable pulls and network floods)
#define CONTROL_PANEL_TASK_STACK_SIZE   ( 384 )
// Task name
#define CONTROL_PANEL_TASK_NAME         "[A] Panel"
// Port
#define CONTROL_PANEL_PORT              22030
// Time between two pictures, and the shortest time from a key to a picture [ms]
#define CONTROL_PANEL_PICTURE_MS        250
#define CONTROL_PANEL_KEY_MS            50
// An ESC with no more bytes for this time is the Esc key [ms]
#define CONTROL_PANEL_ESC_MS            100
// Another key sequence or telnet option that stops for this time is dropped [ms]
#define CONTROL_PANEL_SEQUENCE_MS       500
// A command: the longest time to its new state, and the time after a Reset in
// which an interlock with an active cause comes back [ms]
#define CONTROL_PANEL_RESULT_MS         1000
#define CONTROL_PANEL_RESET_MS          500
// Keys are dropped for this time after the panel closes a dialog by itself [ms]
#define CONTROL_PANEL_CLOSED_MS         1000
// The session is lost when the client confirms no data for this time [ms]
#define CONTROL_PANEL_STALL_MS          5000

/****** TCP and UDP datastream **********************/
// The datastream library takes its task settings (priority, stack, port) from
// CM4/application/header/ds_app_config.h, not from this file.

/****** Port numbers ********************************/
// Each server has its port in its section of this file. ds_app_config.h sets
// TCP 22009, UDP 22011 (datastream and discovery) and UDP 22012 (data stream).
// Rule for a new port: a free number in 22008-22030, not used by any other
// service, also not with the other protocol. IANA has no service in 22006-22124
// (list of 2026-12-24). The check in TCPIP.c stops the build at a double number:
// add the new port there. Spec: Documents_Tools/specs/Done/network_ports/network_ports.md

/**************** TCP Debug CLI ***********************/
#define TCP_DEBUG_LOG_TASK_CREATE           1
#if( TCP_DEBUG_LOG_TASK_CREATE == 1 )
    // Task Priority
    #define TCP_DEBUG_LOG_TASK_PRIORITY     tskIDLE_PRIORITY + 8
    // Task stack size in words: 93 used at the worst case, rule TS1 (spec task_stack_sizing)
    #define TCP_DEBUG_LOG_TASK_STACK_SIZE   ( 128 )
    // Task name
    #define TCP_DEBUG_LOG_TASK_NAME         "[A] TCP DEBUG CLI"
    // Port for TCP telnet interface
    #define TCP_DEBUG_LOG_PORT              22020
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
// Task stack size in words: 235 used at the worst case, rule TS1 (spec task_stack_sizing)
#define USB_CLI_TASK_STACK_SIZE         ( 320 )
// Task name
#define USB_CLI_TASK_NAME               "[A] USB CLI"
// The USB console loses the write control after this time with no received
// character: the firmware cannot see that its client is gone (spec control_release, CR10)
#define USB_CLI_CONTROL_TIMEOUT_MS      (15u * 60u * 1000u)

/**************** Write control *****************/
// A client in control is lost in STANDBY: time for the Machine task to execute an
// ON command that this client sent just before, so that the warning is not missed
#define CONTROL_LOST_WAIT_MS            20u

/**************** USB info print ***********************/
// Task Priority
#define USB_INFO_TASK_STACK_PRIORITY    (tskIDLE_PRIORITY + 1)
// Task stack size in words: 268 used at the worst case, rule TS1 (spec task_stack_sizing)
#define USB_INFO_TASK_STACK_SIZE        ( 384 )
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

/**************** Firmware update ***********************/
// Download into the QSPI, copy into the inactive flash bank, bank swap.
// Image format: fw_image.h. Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md
// Task Priority: low, so a download never delays the control tasks
#define FW_UPDATE_TASK_PRIORITY         (tskIDLE_PRIORITY + 1)
// Task stack size in words: 93 used at the worst case, rule TS1 (spec task_stack_sizing).
// The 4 KB block buffer is static, not on the stack.
#define FW_UPDATE_TASK_STACK_SIZE       ( 128 )
// Task name
#define FW_UPDATE_TASK_NAME             "[A] FW Update"
// Port for the TCP download
#define FW_UPDATE_PORT                  22025
// A download stops when no data comes for this time [ms]
#define FW_UPDATE_TIMEOUT_MS            10000
// Session buffers: the host sends a byte stream; two 4 KB blocks fit in the receive buffer
#define FW_UPDATE_RX_BUFFER_SIZE        8192
#define FW_UPDATE_RX_WINDOW_MSS         4
#define FW_UPDATE_TX_BUFFER_SIZE        512
#define FW_UPDATE_TX_WINDOW_MSS         1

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
    // Task stack size in words: 151 used at the worst case, rule TS1 (spec task_stack_sizing)
    #define LOG_DUMP_TASK_STACK_SIZE    ( 224 )
    // Task name
    #define LOG_DUMP_TASK_NAME          "[A] Log Dump"
    // number of bits to shift for general status register
    #define LOG_DUMP_STATUS_BIT_SHIFT   16
    // Port for TCP socket
    #define LOG_DUMP_PORT               22010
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
    // Task stack size, in words: 71 used after the first ON, because the check
    // of the DC link uses the FPU and each context switch then saves 34 words
    // more (spec tcp_control_panel, 7.12); the task_stack_sizing rule gives 128
    #define MACHINE_TASK_STACK_SIZE     ( 128 )
    // Task name
    #define MACHINE_TASK_NAME           "[A] Machine"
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
    // Task stack size in words: 101 used at the worst case, rule TS1 (spec task_stack_sizing)
    #define ANA_BOARD_TASK_STACK_SIZE       ( 160 )
    // Task name
    #define ANA_BOARD_TASK_NAME             "[A] ANA Board"

/**************** AD7606C calibration **********************/
    // Task Priority - housekeeping; it mostly waits on the ADC and on CM7
    #define ADC_CAL_TASK_PRIORITY           tskIDLE_PRIORITY + 3
    // Task stack size in words: 144 used at the worst case, rule TS1 (spec task_stack_sizing)
    #define ADC_CAL_TASK_STACK_SIZE         ( 192 )
    // Task name
    #define ADC_CAL_TASK_NAME               "[A] ADC Cal"
    // Slowest achieved ADC rate a calibration may run at. Each measurement waits
    // whole reader windows (ADC_STORE_READER_ROWS samples), so at 100 Hz one window is
    // 5 s and a calibration takes many minutes; below it, refuse.
    #define ADC_CAL_MIN_RATE_HZ             100.0f

/**************** Parameter store **********************/
    // Task Priority - lowest useful: a save may wait seconds on a sector erase
    #define FLASH_STORE_TASK_PRIORITY       tskIDLE_PRIORITY + 1
    // Task stack size in words: 135 used at the worst case, rule TS1 (spec task_stack_sizing)
    #define FLASH_STORE_TASK_STACK_SIZE     ( 192 )
    // Task name
    #define FLASH_STORE_TASK_NAME           "[A] Flash store"
    // How long MEMORY_RESET must be held at boot to start on defaults
    #define FLASH_STORE_FACTORY_RESET_MS    3000u

/**************** PS **********************/
    // Task Priority: the same as the Supervisor, above the network tasks (spec ps_task, F13)
    #define PS_TASK_PRIORITY           SUPERVISOR_TASK_PRIORITY
    // Task stack size in words
    #define PS_TASK_STACK_SIZE         ( 128 )
    // Task name
    #define PS_TASK_NAME               "[A] PS"

/**************** sd card logger ***********************/
// Task Priority: below the Supervisor, so that a slow card cannot delay the
// interlocks (spec interlock_review, IR12)
#define SDCARD_LOGGER_STACK_PRIORITY      (tskIDLE_PRIORITY + 1)
// Task stack size in words: 424 used at the worst case, rule TS1 (spec task_stack_sizing).
// The time prefix of the debug log adds 16 words: 440 used (spec rtc_timestamps, F4).
#define SDCARD_LOGGER_STACK_SIZE          ( 608 )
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
