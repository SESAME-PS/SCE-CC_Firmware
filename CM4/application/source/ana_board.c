/*
 * ana_board.c
 *
 * SCE2_ANA18b analog board peripherals on I2C1. See ana_board.h.
 */

#include "ana_board.h"

/* Standard includes. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"

/* HAL / app includes. */
#include "i2c.h"
#include "application_config.h"
#include "dsRegisters.h"

/* TCA9555 command bytes. Writing two data bytes after an even command byte
 * fills the port 0 / port 1 pair in one transaction. */
#define TCA9555_REG_OUTPUT_PORT0    0x02u
#define TCA9555_REG_CONFIG_PORT0    0x06u

/* TMP117 registers. */
#define TMP117_REG_TEMPERATURE      0x00u
/* Read back until the first conversion completes after power-up (-256 C). */
#define TMP117_TEMPERATURE_RESET    ((int16_t)0x8000)
#define TMP117_DEGC_PER_LSB         0.0078125f

#define ANA_I2C_TIMEOUT_MS          10u

TaskHandle_t xCreatedAnaBoardTask;

static void prvAnaBoardTask(void *pvParameters);

static bool tca9555_write_pair(uint8_t command, uint16_t value)
{
    uint8_t data[2] = { (uint8_t)(value & 0xFFu), (uint8_t)(value >> 8) };

    return HAL_I2C_Mem_Write(&hi2c1, (uint16_t)(ANA_TCA9555_ADDRESS << 1), command,
                             I2C_MEMADD_SIZE_8BIT, data, sizeof(data),
                             ANA_I2C_TIMEOUT_MS) == HAL_OK;
}

/*
 * Make all 16 pins outputs and drive them to `outputs`. The output latch is
 * written first so the pins come out of high impedance already at the
 * requested level rather than at the power-on default (all high).
 */
static bool tca9555_configure(uint16_t outputs)
{
    return tca9555_write_pair(TCA9555_REG_OUTPUT_PORT0, outputs) &&
           tca9555_write_pair(TCA9555_REG_CONFIG_PORT0, 0x0000u);
}

/*
 * Read the TMP117 in degrees C. Returns NAN if the read failed or no
 * conversion has completed yet.
 */
static float tmp117_read_temperature(void)
{
    uint8_t data[2];

    if (HAL_I2C_Mem_Read(&hi2c1, (uint16_t)(ANA_TMP117_ADDRESS << 1), TMP117_REG_TEMPERATURE,
                         I2C_MEMADD_SIZE_8BIT, data, sizeof(data),
                         ANA_I2C_TIMEOUT_MS) != HAL_OK)
    {
        return NAN;
    }

    int16_t raw = (int16_t)(((uint16_t)data[0] << 8) | data[1]);

    if (raw == TMP117_TEMPERATURE_RESET)
    {
        return NAN;
    }

    return (float)raw * TMP117_DEGC_PER_LSB;
}

void ana_board_init(void)
{
    /* Full reset of the AD7606C on the way up. ADC_RST on the expander is the
     * chip's real RESET pin, and only CM4 can drive it, so CM4 does it here -
     * before it releases CM7, which then programs the chip from a known reset
     * state. One I2C transfer of high time is ~0.1 ms plus the 1 ms delay, far
     * past the 3 us that separates a full reset from a partial one. CM7 starts
     * register access tens of milliseconds later, well after the chip's
     * device-setup time.
     *
     * Results deliberately not acted on here: if the board is absent or a write
     * fails, the task retries the full configuration on its first pass. */
    (void)tca9555_configure((uint16_t)(ANA_GPIO_OUTPUTS_DEFAULT | ANA_GPIO_ADC_RST));
    HAL_Delay(1);
    (void)tca9555_write_pair(TCA9555_REG_OUTPUT_PORT0, (uint16_t)ANA_GPIO_OUTPUTS_DEFAULT);
}

void task_app_ana_board_create(void)
{
    if (xTaskCreate(prvAnaBoardTask, ANA_BOARD_TASK_NAME, ANA_BOARD_TASK_STACK_SIZE, NULL,
                    ANA_BOARD_TASK_PRIORITY, &xCreatedAnaBoardTask) != pdPASS)
    {
        while (1)
        {
            ;
        }
    }
}

static void prvAnaBoardTask(void *pvParameters)
{
    (void)pvParameters;

    const uint32_t temperature_every = ANA_BOARD_TEMPERATURE_PERIOD_MS / ANA_BOARD_POLL_PERIOD_MS;

    /* Assume nothing about what init achieved: configure on the first pass. */
    bool        expander_ok      = false;
    uint16_t    outputs_applied  = 0;
    uint32_t    temperature_tick = temperature_every;   /* read on the first pass */

    for (;;)
    {
        /* Single 32-bit read; the datastream task is the only other writer. */
        uint16_t outputs = (uint16_t)(REGS.byName.ANA_GPIO_OUTPUTS & ANA_GPIO_OUTPUTS_MASK);

        if (!expander_ok)
        {
            /* First pass, or the last transfer failed: the expander may have
             * been reset or never configured, so rewrite direction as well. */
            expander_ok = tca9555_configure(outputs);
            if (expander_ok)
            {
                outputs_applied = outputs;
            }
        }
        else if (outputs != outputs_applied)
        {
            expander_ok = tca9555_write_pair(TCA9555_REG_OUTPUT_PORT0, outputs);
            if (expander_ok)
            {
                outputs_applied = outputs;
            }
        }

        if (++temperature_tick >= temperature_every)
        {
            temperature_tick = 0;
            REGS.byName.ANA_TEMPERATURE = tmp117_read_temperature();
        }

        /* Plain delay: INCLUDE_xTaskDelayUntil is off, and a little drift in a
         * housekeeping poll does not matter. */
        vTaskDelay(pdMS_TO_TICKS(ANA_BOARD_POLL_PERIOD_MS));
    }
}
