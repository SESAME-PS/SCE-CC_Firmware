/*
 * ana_board.h
 *
 * SCE2_ANA18b analog board peripherals on I2C1, owned by CM4:
 *  - TCA9555 16-bit I/O expander driving the ADC/DAC control lines, set from
 *    the ANA_GPIO_OUTPUTS register.
 *  - TMP117 temperature sensor, read periodically into ANA_TEMPERATURE.
 *
 * After the scheduler starts, the ANA board task is the only user of I2C1.
 * Anything else that needs the bus at runtime has to go through this module,
 * or a mutex has to be added - the HAL handle is not re-entrant.
 */

#ifndef ANA_BOARD_H_
#define ANA_BOARD_H_

#include <stdint.h>

#include <FreeRTOS.h>
#include <task.h>

/* 7-bit I2C addresses. */
#define ANA_TCA9555_ADDRESS         0x20u
/* TMP117 address is set by its ADD0 pin: GND 0x48, V+ 0x49, SDA 0x4A, SCL 0x4B. */
#define ANA_TMP117_ADDRESS          0x48u

/* ANA_GPIO_OUTPUTS bit map. Bits 0-7 are TCA9555 port 0, bits 8-15 port 1. */
/* ADC_RST is the AD7606C's real RESET pin. Setting it - or pulsing it through
 * the register - wipes every chip register back to its power-on default, and
 * CM7 does not know it happened: the chip keeps converting at the default
 * ranges and oversampling instead of the configured ones. ana_board_init()
 * pulses it once at boot, before CM7 programs the chip. */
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

/* Boot state: ADC out of reset, all eight channels single-ended, ADC_CAL set,
 * DAC control lines low. = 0x05FE */
#define ANA_GPIO_OUTPUTS_DEFAULT    ( ANA_GPIO_ADC1_SE | ANA_GPIO_ADC2_SE | ANA_GPIO_ADC3_SE | \
                                      ANA_GPIO_ADC4_SE | ANA_GPIO_ADC5_SE | ANA_GPIO_ADC6_SE | \
                                      ANA_GPIO_ADC7_SE | ANA_GPIO_ADC8_SE | ANA_GPIO_ADC_CAL )

/* How often the task checks ANA_GPIO_OUTPUTS for a change, and how often it
 * reads the temperature. The TMP117 converts once a second by default
 * (8 averages), so reading faster than that returns the same value. */
#define ANA_BOARD_POLL_PERIOD_MS        100u
#define ANA_BOARD_TEMPERATURE_PERIOD_MS 1000u

extern TaskHandle_t xCreatedAnaBoardTask;

/*
 * Configure the expander and drive ANA_GPIO_OUTPUTS_DEFAULT. Blocking HAL
 * calls - call from main() before the scheduler starts, after MX_I2C1_Init().
 */
void ana_board_init(void);

/*
 * Start the task that keeps the expander in step with ANA_GPIO_OUTPUTS and
 * reads the TMP117 into ANA_TEMPERATURE.
 */
void task_app_ana_board_create(void);

#endif /* ANA_BOARD_H_ */
