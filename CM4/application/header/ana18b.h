/*
 * ana18b.h
 *
 * SCE2_ANA18b analog board peripherals on I2C1, owned by CM4:
 *  - TCA9555 16-bit I/O expander driving the ADC/DAC control lines. Only the
 *    firmware sets them (spec adc_input_range, IR2): the input switches follow
 *    the AD7606C range codes, the calibration lines follow the calibration,
 *    and the DAC lines stay low. ANA_GPIO_APPLIED shows the lines.
 *  - TMP117 temperature sensor, read periodically into ANA_TEMPERATURE.
 *
 * The ANA18b task also does the setup and the calibration of the ADC (ana18b_cal.c).
 *
 * After the scheduler starts, the ANA18b task (ana18b.c) is the only user of I2C1.
 * Anything else that needs the bus at runtime has to go through this module,
 * or a mutex has to be added - the HAL handle is not re-entrant.
 */

#ifndef ANA18B_H_
#define ANA18B_H_

#include <stdbool.h>
#include <stdint.h>

#include <FreeRTOS.h>
#include <task.h>

#include "ad7606c_settings.h"
#include "apptypes.h"

/* 7-bit I2C addresses. */
#define ANA_TCA9555_ADDRESS         0x20u
/* TMP117 address is set by its ADD0 pin: GND 0x48, V+ 0x49, SDA 0x4A, SCL 0x4B. */
#define ANA_TMP117_ADDRESS          0x48u

/* Expander output bit map (ANA_GPIO_APPLIED). Bits 0-7 are TCA9555 port 0,
 * bits 8-15 port 1. The lines go directly to the switch inputs (schematic
 * SCE2-ANA18b v1.1, pages 2 and 4). The ADG1436 connects SxA when INx = 1 and
 * SxB when INx = 0. Levels measured on the board (spec adc_input_range, T1):
 *   ADCx_SE          1 = ADCx- leg of the ADC on AGND (single ended),
 *                    0 = ADCx- input on the ADC (differential).
 *   ADC_CAL          1 = all eight ADCx+ legs on the calibration line,
 *                    0 = the ADCx+ inputs on the ADC.
 *   ADC_CAL_2V5_GND  1 = calibration line at 0 V (AGND), 0 = at 2.5 V.
 * At power-on the TCA9555 pins are inputs with pull-ups: all lines read 1
 * until ana18b_init() runs (ADC held in reset).
 * ADC_RST is the AD7606C's real RESET pin. Setting it wipes every chip
 * register back to its power-on default, and CM7 does not know it happened.
 * Only ana18b_init() (boot) and the power recovery (R8) pulse it, before
 * CM7 programs the chip. */
#define ANA_GPIO_ADC_RST            (1u << 0)
#define ANA_GPIO_ADC1_SE            (1u << 1)
#define ANA_GPIO_ADC2_SE            (1u << 2)
#define ANA_GPIO_ADC3_SE            (1u << 3)
#define ANA_GPIO_ADC4_SE            (1u << 4)
#define ANA_GPIO_ADC5_SE            (1u << 5)
#define ANA_GPIO_ADC6_SE            (1u << 6)
#define ANA_GPIO_ADC7_SE            (1u << 7)
#define ANA_GPIO_ADC8_SE            (1u << 8)
#define ANA_GPIO_ADC_CAL_2V5_GND    (1u << 9)
#define ANA_GPIO_ADC_CAL            (1u << 10)
#define ANA_GPIO_DAC_RST            (1u << 11)
#define ANA_GPIO_DAC_TC_SB          (1u << 12)
#define ANA_GPIO_DAC_M_Z            (1u << 13)
#define ANA_GPIO_14                 (1u << 14)
#define ANA_GPIO_15                 (1u << 15)

#define ANA_GPIO_OUTPUTS_MASK       0xFFFFu

/* SE bit of channel ch (0-7). */
#define ANA_GPIO_ADC_SE(ch)         (ANA_GPIO_ADC1_SE << (ch))
#define ANA_GPIO_ADC_SE_ALL         0x01FEu

/* Boot state, before the range codes are known: ADC out of reset, all eight
 * channels single ended, the inputs on the ADC (ADC_CAL clear), the idle
 * calibration line at 0 V, DAC control lines low. = 0x03FE (IR5).
 * Before spec adc_input_range the boot state set ADC_CAL (0x05FE): all
 * channels measured the calibration line after each boot (F3). */
#define ANA_GPIO_OUTPUTS_DEFAULT    ( ANA_GPIO_ADC_SE_ALL | ANA_GPIO_ADC_CAL_2V5_GND )

/* After a switch change the channel reading is marked not valid
 * (ADC_INPUT_SETTLING) for this time. Measured: a driven input settles
 * within one sample (< 5 ms) after the expander write (spec adc_input_range). */
#define ANA_INPUT_SETTLE_MS         100u

/* Longest wait for the expander to apply a switch change before a range
 * change (command 18) or a calibration step goes on. */
#define ANA_SWITCH_TIMEOUT_MS       500u

/* After a range request, while a channel waits for CM7 to apply its
 * differential code before its switch can follow, the task polls at this
 * period, for at most this time after the request. */
#define ANA_SWITCH_FAST_POLL_MS         5u
#define ANA_SWITCH_FAST_POLL_LIMIT_MS   1000u

/* How often the task checks the outputs for a change, and how often it
 * reads the temperature. The TMP117 converts once a second by default
 * (8 averages), so reading faster than that returns the same value. */
#define ANA_BOARD_POLL_PERIOD_MS        100u
#define ANA_BOARD_TEMPERATURE_PERIOD_MS 1000u

/* Run-time bus recovery and retry: at most once in this period while the
 * ANA board I2C is not OK (decision IB2). */
#define ANA_I2C_RETRY_PERIOD_MS         1000u

/* An I2C fault of the duration ANA_FAULT_TIME (parameter, default 3 s: about 3
 * recoveries) becomes an interlock (spec interlock_review, IR2). The expander
 * is checked once a second, so the total time from the loss of the board is at
 * most about 1 s longer. The permitted values: */
#define ANA_FAULT_TIME_MIN_S            0.5f
#define ANA_FAULT_TIME_MAX_S            60.0f

/* ANA_GPIO_APPLIED while the expander does not answer: outside the 16 bits. */
#define ANA_GPIO_APPLIED_NONE           0xFFFFFFFFu

/* ANA board I2C state, in the ANA_I2C_STATUS register. */
typedef enum
{
    ana_i2c_status_OK                = 0,
    ana_i2c_status_EXPANDER          = 1,   /* the TCA9555 does not answer (board absent or unpowered) */
    ana_i2c_status_TMP117            = 2,   /* the TMP117 does not answer; the expander is OK */
    ana_i2c_status_BUS_STUCK         = 3,   /* SDA or SCL stays low after a recovery */
    ana_i2c_status_ADC_SETUP_PENDING = 4,   /* board power came back; the AD7606C configure
                                               waits for machine state OFF or INTERLOCK */
    ana_i2c_status_dummy             = 0x7FFFFFFF
} ana_i2c_status_t;

/*
 * Free a stuck I2C1 bus: up to 9 SCL pulses on PB6 until a slave releases SDA
 * (PB7), then a STOP. Then reset I2C1 and initialise it again with the same
 * settings. Does not call the MSP init (too much stack for the ANA18b task).
 * Busy-waits about 0.1 ms at most. Use before the scheduler starts, or from
 * the ANA18b task only. Returns true if SDA and SCL are both high.
 */
bool ana_i2c_recover(void);

/*
 * Configure the expander and drive ANA_GPIO_OUTPUTS_DEFAULT. Blocking HAL
 * calls - call from main() before the scheduler starts, after MX_I2C1_Init().
 */
void ana18b_init(void);

/* True if the ANA board must interlock the supply: the expander does not
 * answer, or the bus is stuck, for the time ANA_FAULT_TIME; or the board lost
 * its power and its ADC is not set up yet. The Supervisor calls it at each
 * poll and sets the interlock. No wait and no lock. */
bool ana18b_interlock(void);

/* True if the loop may start: the expander answers and the ADC setup is not
 * pending, or the operator disabled the ANA board interlock (then the state
 * follows the mask at the next pass, in 100 ms). False until the first pass of the task. No wait and no lock. */
bool ana18b_ready(void);

/* WARNINGS bits from the boot (ANA_I2C_WARNING_BIT if the ADC reset pulse
 * failed), for the register initialisation. */
uint32_t ana18b_boot_warnings(void);

/* ANA board I2C state since boot, for the register initialisation. */
uint32_t ana18b_i2c_status(void);
uint32_t ana18b_i2c_errors(void);
uint32_t ana18b_i2c_recoveries(void);

/*
 * The functions below are only for the ANA18b task (ana18b.c and ana18b_cal.c).
 *
 * ana18b_delay(): a wait that continues the periodic work of the board (switches,
 * temperature, I2C and board power). The task uses it for each wait, so a
 * calibration does not hide a fault of the board.
 */
void ana18b_delay(uint32_t ms);

/* Around an ADC setup. After it, the board has no open setup from a power loss. */
void ana18b_setup_begin(void);
void ana18b_setup_end(void);

/*
 * The range codes that are about to go to the chip (command 18, the
 * calibration, the boot). Rule of the task (IR3): the SE bit of a channel is
 * 0 (differential) only if both the code in the chip (adc_range_applied) and
 * the requested code are differential. Thus a change to single ended puts
 * ADCx- on AGND before the chip changes, and a change to differential puts
 * ADCx- on the input only after the chip changed. Call it before the request
 * to CM7, then ana18b_apply_switches(). main() calls it at the boot.
 */
void ana18b_request_ranges(const uint32_t range[AD7606C_CHANNELS]);

/*
 * Calibration source: on puts all ADCx+ legs on the calibration line and all
 * ADCx- legs on AGND (IR4); gnd selects 0 V (true) or the 2.5 V reference.
 * Off: the inputs and the switches from the range codes, the line at 0 V.
 * Call ana18b_apply_switches() after it.
 */
void ana18b_set_calibration(bool on, bool gnd);

/*
 * Set the switches now. Returns false if the expander did not take them in
 * timeout_ms (I2C fault). 0 = one try.
 */
bool ana18b_apply_switches(uint32_t timeout_ms);

extern TaskHandle_t xCreatedAna18bTask;

/* Create the ANA18b task. */
void task_app_ana18b_create(void);

/*
 * Give one work to the ANA18b task: a calibration, or a setup (program the
 * AD7606C from the AD7606_* parameters). ONLY THE MACHINE TASK calls it, after it
 * checked its rule (spec task_messages, S6). It does not wait. refusal_PARAMETERS: the ADC
 * rate or the AD7606_* settings do not permit the work.
 */
refusal_t ana18b_start_work(ana18b_message_t message);

/* True from ana18b_start_work() until the work has finished. */
bool ana18b_is_working(void);

#endif /* ANA18B_H_ */
