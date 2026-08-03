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
#define ADC_MIN_VOLTAGE             -10
#define ADC_MAX_VOLTAGE             10
#define ADC_BIT_RESOLUTION          (float) (ADC_MAX_VOLTAGE - ADC_MIN_VOLTAGE) / ((1 << ADC_BITS))
#define ADC_CALIBRATION_REFERENCE   (float) 3   // reference voltage for calibration
#define ADC_CALIBRATION_READINGS    2  // number of average to take, this number is multiplies by 100
#define ADC_SCALE_REFERENCE_10V     10  //in Volts
#define ADC_SCALE_REFERENCE_1V      1  //in Volts

// one complete read is 16bit (2bytes) * number of ADC Channels
#define ADC_TOTAL_SAMPLE_LENGTH     (ADC_CHANNELS)
/* ADC uses TIMER_0 (set at 10kHz) for sampling, maximum frequency is 10ksample/s
   ADC sampling period = ADC_SAMPLING_PERIOD_MULT * CONF_TC0_TIMER_RC_TICK */
#define ADC_SAMPLING_PERIOD_MULT    1
#define ADC_BUFFER_LENGTH           1000

/**********************************************
 ***** PWM <-> ADC <-> regulation timing  *****
 **********************************************/
/* The whole timing chain, from the CPU clock down to the control loop:
 *
 *   f_HRCK = HRTIM_KERNEL_CLOCK_HZ * 32 / 2^PWM_CLOCK_PRESCALER   (HRTIM count clock)
 *   F_PWM  = f_HRCK / PWM_PERIOD_COUNTS                           (buck switching rate)
 *   F_ADC  = F_PWM  / N,   N = 2^ADC_FREQ_DIVIDER_POWER           (AD7606C sample rate)
 *   F_REG  = F_ADC  / M,   M = REGULATION_FREQ_DIVIDER            (voltage loop rate)
 *
 * The four values below are the ONE definition of the defaults. CM4 seeds its
 * datastream parameters from them (dsInitializeParameters) and CM7 falls back to
 * them when the shared block has not been populated yet, so the runtime defaults
 * and the compile-time fallbacks cannot drift apart. At runtime the operator sets
 * the parameters, CM4 publishes them in SHARED, and CM7 applies them once at boot
 * (HRTIM_ApplyBootConfig) and publishes the achieved frequencies back.
 *
 * The two PWM knobs are independent, and this is the part worth understanding:
 * the PRESCALER sets how fine the counter ticks are (and how low a frequency is
 * still reachable within the 16-bit period), while the PERIOD sets the frequency.
 *
 * DUTY RESOLUTION IS NOT THE PERIOD COUNT. See PWM_COMPARE_GRANULARITY below: the
 * compare registers only take effect on a 32-count grid on this part, so 64000
 * period counts is really 2000 usable steps.
 */

/* HRTIM Timer A prescaler, CKPSC[2:0]. Sets the count clock:
 *   0=MUL32  1=MUL16  2=MUL8  3=MUL4  4=MUL2  5=DIV1  6=DIV2  7=DIV4
 *
 * NOTE - MUL32 (0) IS DELIBERATE AND IS NOT DOCUMENTED FOR THE STM32H7.
 * The H7 HAL only defines DIV1(5)/DIV2(6)/DIV4(7), IS_HRTIM_PRESCALERRATIO()
 * rejects everything else, and the STM32H747 CMSIS header has no DLLCR register
 * (which is what enables the x32 clock on the F334/G4 HRTIM). Writing 0 passes
 * only because USE_FULL_ASSERT is off. The resulting COUNT RATE has been verified by
 * measurement - the period behaves as x32, which is what makes 240 kHz come out
 * exactly. Do NOT "correct" this to DIV1: that silently divides every frequency in
 * the system by 32.
 *
 * What does NOT work is the sub-tick placement - see PWM_COMPARE_GRANULARITY. */
#define PWM_CLOCK_PRESCALER_DEFAULT     0u

/* Compare-register granularity, in count-clock ticks. MEASURED ON THIS HARDWARE
 * (branch test/pwm-compare-resolution): the PWM edges only move when a compare
 * value crosses a multiple of 32. Intermediate values do nothing.
 *
 * The x32 mode is really a coarse counter at the kernel clock plus 5 DLL-driven
 * fine bits. The H7 has no DLLCR, so those 5 bits are inert: what survives is the
 * coarse behaviour, a 480 MHz counter with the compare registers scaled x32. At
 * PWM_PERIOD_COUNTS_DEFAULT that is 2000 real steps per period, not 64000.
 *
 * Note this is invisible in the PWM frequency, because 64000 is itself a multiple
 * of 32 - measuring 240 kHz exactly does not prove the fine bits work. It shows up
 * only in the duty cycle, which is why it went unnoticed.
 *
 * PWM1_SetDutyCycle() snaps to this grid explicitly rather than letting the
 * hardware truncate, so the duty it computes is the duty that is applied. */
#define PWM_COMPARE_GRANULARITY         32u

/* HRTIM Timer A period, in count-clock ticks. This is the direct frequency knob:
 *   15.36 GHz / 64000 = 240.000 kHz exactly.
 * Bounded below by the duty clamp in PWM1_SetDutyCycle() - see
 * HRTIM_PERIOD_COUNTS_MIN in hrtim.c - and above by the 16-bit period register.
 * Keep it a multiple of PWM_COMPARE_GRANULARITY, or the achieved period and the
 * compare grid stop lining up. */
#define PWM_PERIOD_COUNTS_DEFAULT       64000u

/* ADC divider exponent: the AD7606C converts once every N = 2^this PWM periods.
 * The division is done purely in HRTIM hardware, by running Timer B this many
 * prescaler steps coarser than Timer A, so N is always a power of two and the
 * combined Timer B prescaler (Timer A + this) must stay <= 7 (DIV4). */
#define ADC_FREQ_DIVIDER_POWER_DEFAULT  5u

/* Regulation multiplier M: the voltage loop runs every M ADC samples. */
#define REGULATION_DIVIDER_DEFAULT      4u

// HRTIM kernel clock, Hz (RCC_HRTIM1CLK_CPUCLK => CPU clock, see hrtim.c).
#define HRTIM_KERNEL_CLOCK_HZ      ((float)480000000)

/* Hard duty-cycle limits applied by PWM1_SetDutyCycle(), independent of (and on
 * top of) the regulator's own limits. These also bound how short the PWM period
 * may be: at PWM_DUTY_MAX the smallest compare written is
 * period * (0.5 - PWM_DUTY_MAX/2), and the HRTIM compare registers have a minimum
 * legal value - see HRTIM_PERIOD_COUNTS_MIN in hrtim.c. */
#define PWM_DUTY_MIN                ((float)0.05)
#define PWM_DUTY_MAX                ((float)0.95)

/* ---- Derived from the four defaults above. Do not give these their own literals. ---- */

// N, the ADC divider, as a count rather than an exponent.
#define ADC_PWM_DIVIDER_N_DEFAULT   (1u << ADC_FREQ_DIVIDER_POWER_DEFAULT)

// Nominal buck PWM frequency, Hz. Compile-time fallback only; the actual F_PWM is
// set at boot from SHARED and published in SHARED.pwm_frequency. Used to derive the
// control-loop sample period Ts = M * N / PWM_FREQUENCY_HZ_DEFAULT before the boot
// config has landed.
#define PWM_FREQUENCY_HZ_DEFAULT \
    (HRTIM_KERNEL_CLOCK_HZ * (float)32 / (float)(1u << PWM_CLOCK_PRESCALER_DEFAULT) \
     / (float)PWM_PERIOD_COUNTS_DEFAULT)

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
#define FLASH_PARS_MARKER               0xAE01234C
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

/**************** TCP CLI ***********************/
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
