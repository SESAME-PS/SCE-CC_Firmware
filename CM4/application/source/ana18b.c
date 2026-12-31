/*
 * ana18b.c
 *
 * The ANA18b task: all work with the SCE2_ANA18b analog board. This file has the
 * task and the peripherals on I2C1 (switches, temperature, board power); ana18b_cal.c
 * has the setup and the calibration of its ADC. One task owns all of it, so nothing
 * moves the input switches during a measurement (spec task_messages, S6).
 * See ana18b.h.
 */

#include "ana18b.h"
#include "ana18b_cal.h"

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
#include "apptypes.h"
#include "dsRegisters.h"
#include "dsParameters.h"
#include "event_history.h"
#include "shared_data.h"
#include "machine.h"
#include "ADC.h"
#include "ad7606c_params.h"
#include "crash_record.h"
#include "task_message.h"

/* TCA9555 command bytes. Writing two data bytes after an even command byte
 * fills the port 0 / port 1 pair in one transaction. */
#define TCA9555_REG_OUTPUT_PORT0    0x02u
#define TCA9555_REG_CONFIG_PORT0    0x06u
/* Direction register pair after a TCA9555 power-on: all pins inputs. */
#define TCA9555_CONFIG_POWER_ON     0xFFFFu

/* TMP117 registers. */
#define TMP117_REG_TEMPERATURE      0x00u
/* Read back until the first conversion completes after power-up (-256 C). */
#define TMP117_TEMPERATURE_RESET    ((int16_t)0x8000)
#define TMP117_DEGC_PER_LSB         0.0078125f

#define ANA_I2C_TIMEOUT_MS          10u

/* I2C1 pins (CubeMX: PB6 SCL, PB7 SDA, AF4 open-drain). */
#define ANA_I2C_PORT                GPIOB
#define ANA_I2C_SCL_PIN             GPIO_PIN_6
#define ANA_I2C_SDA_PIN             GPIO_PIN_7
#define ANA_I2C_SCL_POS             6u
#define ANA_I2C_SDA_POS             7u
/* Half of one recovery clock period: about 100 kHz. */
#define ANA_I2C_HALF_PERIOD_US      5u
/* A slave can hold SDA for at most 8 data bits and one ACK bit. */
#define ANA_I2C_RECOVERY_PULSES     9u

/* ADC_RST high time of the reset pulse after a board power loss. Two ticks,
 * so that it is at least 1 ms (a full AD7606C reset needs more than 3 us). */
#define ANA_ADC_RESET_TICKS         2u

TaskHandle_t xCreatedAna18bTask;

/* An ADC setup or a calibration runs, or waits in the queue. The Machine sets it,
 * this task clears it. */
static volatile bool m_working = false;

/* I2C state. Written by main() before the scheduler, then only by the
 * ANA18b task; other tasks read the registers. */
static uint32_t m_errors        = 0u;
static uint32_t m_recoveries    = 0u;
static uint32_t m_status        = (uint32_t)ana_i2c_status_OK;

/* For the Supervisor and the Machine (spec interlock_review). Only the
 * ANA18b task writes them; each is one 32-bit word or less. m_fault_tick is
 * written before m_fault. */
static volatile bool        m_ready         = false;    /* the board does not prevent a start */
static volatile bool        m_setup_pending = false;    /* board power came back, ADC setup to do */
static volatile bool        m_fault         = false;    /* the expander does not answer, or the bus is stuck */
static volatile TickType_t  m_fault_tick    = 0u;       /* start of the present fault */
static volatile uint32_t    m_power_losses  = 0u;       /* board power losses that the task found */

/* State of the board. Only the ANA18b task uses it. Static, not on the task stack: the stack is small
 * (machine_task.md section 1.1), and the HAL I2C calls use most of it. */
static struct
{
    bool        expander_ok;        /* the expander has the requested outputs */
    bool        tmp117_ok;          /* the last TMP117 read passed */
    bool        bus_stuck;          /* SDA or SCL stayed low after a recovery */
    bool        i2c_fault;          /* the last attempt failed: rate-limited retries */
    bool        adc_setup_pending;  /* R8: board power came back, the ADC needs a setup */
    bool        lost_in_setup;      /* a new power loss during the ADC setup: do it again */
    uint16_t    outputs_applied;    /* what the expander accepted */
    uint16_t    outputs_published;  /* the last known value in ANA_GPIO_APPLIED, for the settle marks */
    uint16_t    config;             /* the last read of the expander direction registers */
    uint32_t    temperature_tick;
    uint32_t    retry_tick;
    TickType_t  last_period;        /* the last pass that counted as a full period */
} m_task;

/* What the ADC setup and the calibration need. ana18b_target() turns it into
 * the expander outputs. main() writes the ranges once at the boot. */
static uint32_t m_requested_range[AD7606C_CHANNELS] =
{
    AD7606C_RANGE_RESET, AD7606C_RANGE_RESET, AD7606C_RANGE_RESET, AD7606C_RANGE_RESET,
    AD7606C_RANGE_RESET, AD7606C_RANGE_RESET, AD7606C_RANGE_RESET, AD7606C_RANGE_RESET
};
static bool m_cal_on  = false;
static bool m_cal_gnd = true;      /* idle calibration line at 0 V (IR5) */
static TickType_t m_request_tick;  /* when the last range request came */

/* Per channel: the tick until which the reading is not valid after a switch
 * change. Only the ANA18b task uses it. */
static TickType_t m_settle_until[AD7606C_CHANNELS];

/* ------------------------------------------------------------------------ */
/* Bus recovery                                                              */

/* Busy wait on the cycle counter. Works before the scheduler starts.
 * The loop count is a second limit: each pass takes at least one cycle, so
 * the wait also ends if the counter stops (for example, a debugger that
 * disconnects can clear TRCENA). */
static void ana_i2c_delay_us(uint32_t us)
{
    const uint32_t cycles = (SystemCoreClock / 1000000u) * us;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;
    const uint32_t start = DWT->CYCCNT;
    for (volatile uint32_t pass = 0u; (pass < cycles) && ((DWT->CYCCNT - start) < cycles); pass++)
    {
        ;
    }
}

static bool ana_i2c_scl_high(void)
{
    return (ANA_I2C_PORT->IDR & ANA_I2C_SCL_PIN) != 0u;
}

static bool ana_i2c_sda_high(void)
{
    return (ANA_I2C_PORT->IDR & ANA_I2C_SDA_PIN) != 0u;
}

/* Drive one pin low (true) or release it to the pull-up (false). */
static void ana_i2c_pin_low(uint32_t pin, bool low)
{
    ANA_I2C_PORT->BSRR = low ? (pin << 16) : pin;
}

/* Set the MODER field of both pins: 1 = output, 2 = alternate function. */
static void ana_i2c_pins_mode(uint32_t mode)
{
    uint32_t moder = ANA_I2C_PORT->MODER;

    moder &= ~((3u << (2u * ANA_I2C_SCL_POS)) | (3u << (2u * ANA_I2C_SDA_POS)));
    moder |=  (mode << (2u * ANA_I2C_SCL_POS)) | (mode << (2u * ANA_I2C_SDA_POS));
    ANA_I2C_PORT->MODER = moder;
}

bool ana_i2c_recover(void)
{
    // Stop the peripheral, so that it does not see the pulses as bus traffic.
    __HAL_I2C_DISABLE(&hi2c1);

    // Both pins released (output data high), then open-drain GPIO outputs.
    // OTYPER is already open-drain from the AF_OD setting; set it again to
    // be sure that the pins never drive high.
    ANA_I2C_PORT->BSRR    = ANA_I2C_SCL_PIN | ANA_I2C_SDA_PIN;
    ANA_I2C_PORT->OTYPER |= ANA_I2C_SCL_PIN | ANA_I2C_SDA_PIN;
    ana_i2c_pins_mode(1u);
    ana_i2c_delay_us(ANA_I2C_HALF_PERIOD_US);

    // A line is low with no transfer: a slave holds the bus. Clock it out.
    // If SCL itself is held low, the master cannot fix it: skip the pulses.
    if (ana_i2c_scl_high() && !ana_i2c_sda_high())
    {
        m_recoveries++;

        // Up to 9 clock pulses, until the slave releases SDA.
        for (uint32_t pulse = 0u; (pulse < ANA_I2C_RECOVERY_PULSES) && !ana_i2c_sda_high(); pulse++)
        {
            ana_i2c_pin_low(ANA_I2C_SCL_PIN, true);
            ana_i2c_delay_us(ANA_I2C_HALF_PERIOD_US);
            ana_i2c_pin_low(ANA_I2C_SCL_PIN, false);
            ana_i2c_delay_us(ANA_I2C_HALF_PERIOD_US);
        }

        // STOP: SDA low while SCL is low, SCL high, then SDA high.
        ana_i2c_pin_low(ANA_I2C_SCL_PIN, true);
        ana_i2c_delay_us(ANA_I2C_HALF_PERIOD_US);
        ana_i2c_pin_low(ANA_I2C_SDA_PIN, true);
        ana_i2c_delay_us(ANA_I2C_HALF_PERIOD_US);
        ana_i2c_pin_low(ANA_I2C_SCL_PIN, false);
        ana_i2c_delay_us(ANA_I2C_HALF_PERIOD_US);
        ana_i2c_pin_low(ANA_I2C_SDA_PIN, false);
        ana_i2c_delay_us(ANA_I2C_HALF_PERIOD_US);
    }
    else if (!ana_i2c_scl_high())
    {
        // SCL held low: count the attempt, nothing else is possible.
        m_recoveries++;
    }

    const bool bus_free = ana_i2c_scl_high() && ana_i2c_sda_high();

    // Pins back to I2C1. Then a peripheral reset clears any half-done state.
    // HAL_I2C_Init() programs the same settings again; it does not call the
    // MSP init because the handle is not in the RESET state. The analog
    // filter on and digital filter 0 are the reset values (as MX_I2C1_Init).
    ana_i2c_pins_mode(2u);
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();
    hi2c1.Lock  = HAL_UNLOCKED;
    hi2c1.State = HAL_I2C_STATE_READY;
    (void)HAL_I2C_Init(&hi2c1);

    return bus_free;
}

/* ------------------------------------------------------------------------ */
/* Devices                                                                   */

static bool tca9555_write_pair(uint8_t command, uint16_t value)
{
    uint8_t data[2] = { (uint8_t)(value & 0xFFu), (uint8_t)(value >> 8) };

    if (HAL_I2C_Mem_Write(&hi2c1, (uint16_t)(ANA_TCA9555_ADDRESS << 1), command,
                          I2C_MEMADD_SIZE_8BIT, data, sizeof(data),
                          ANA_I2C_TIMEOUT_MS) != HAL_OK)
    {
        m_errors++;
        return false;
    }
    return true;
}

static bool tca9555_read_pair(uint8_t command, uint16_t *value)
{
    uint8_t data[2];

    if (HAL_I2C_Mem_Read(&hi2c1, (uint16_t)(ANA_TCA9555_ADDRESS << 1), command,
                         I2C_MEMADD_SIZE_8BIT, data, sizeof(data),
                         ANA_I2C_TIMEOUT_MS) != HAL_OK)
    {
        m_errors++;
        return false;
    }
    *value = (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
    return true;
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
 * Read the TMP117 in degrees C into *degc. Returns false if the transfer
 * failed. *degc is NAN if the transfer failed or no conversion has completed.
 */
static bool tmp117_read_temperature(float *degc)
{
    uint8_t data[2];

    *degc = NAN;
    if (HAL_I2C_Mem_Read(&hi2c1, (uint16_t)(ANA_TMP117_ADDRESS << 1), TMP117_REG_TEMPERATURE,
                         I2C_MEMADD_SIZE_8BIT, data, sizeof(data),
                         ANA_I2C_TIMEOUT_MS) != HAL_OK)
    {
        m_errors++;
        return false;
    }

    int16_t raw = (int16_t)(((uint16_t)data[0] << 8) | data[1]);

    if (raw != TMP117_TEMPERATURE_RESET)
    {
        *degc = (float)raw * TMP117_DEGC_PER_LSB;
    }
    return true;
}

/* Expander configured with ADC_RST set, 1 ms, then ADC_RST clear. Blocking
 * HAL delay: before the scheduler only. */
static bool ana18b_boot_reset_pulse(void)
{
    if (!tca9555_configure((uint16_t)(ANA_GPIO_OUTPUTS_DEFAULT | ANA_GPIO_ADC_RST)))
    {
        return false;
    }
    HAL_Delay(1);
    return tca9555_write_pair(TCA9555_REG_OUTPUT_PORT0, (uint16_t)ANA_GPIO_OUTPUTS_DEFAULT);
}

void ana18b_init(void)
{
    /* Full reset of the AD7606C on the way up. ADC_RST on the expander is the
     * chip's real RESET pin, and only CM4 can drive it, so CM4 does it here -
     * before it releases CM7, which then programs the chip from a known reset
     * state. One I2C transfer of high time is ~0.1 ms plus the 1 ms delay, far
     * past the 3 us that separates a full reset from a partial one. CM7 starts
     * register access tens of milliseconds later, well after the chip's
     * device-setup time. */
    bool ok = ana18b_boot_reset_pulse();

    // R5: a failed pulse gets one bus recovery and one more try. If it still
    // fails, the boot continues: the warning shows it, and the task configures
    // the expander (and does the ADC setup, R8) when the board answers.
    if (!ok)
    {
        (void)ana_i2c_recover();
        ok = ana18b_boot_reset_pulse();
    }
    m_status = ok ? (uint32_t)ana_i2c_status_OK : (uint32_t)ana_i2c_status_EXPANDER;
}

/* The warning bit for the present I2C state (IR3): the temperature sensor
 * alone has its own bit, because the loop does not need it. */
static uint32_t ana18b_warning(void)
{
    switch ((ana_i2c_status_t)m_status)
    {
        case ana_i2c_status_OK:
            return NO_WARNINGS;
        case ana_i2c_status_TMP117:
            return ANA_TEMP_WARNING_BIT;
        default:
            return ANA_I2C_WARNING_BIT;
    }
}

/* Give the board state to the Supervisor and the Machine. Runs at the end of
 * each pass of the task. */
static void ana18b_update_state(void)
{
    const bool fault = m_task.bus_stuck || !m_task.expander_ok;

    // The start of a new fault: the time first, then the flag.
    if (fault && !m_fault)
    {
        m_fault_tick = xTaskGetTickCount();
    }
    m_fault         = fault;
    m_setup_pending = m_task.adc_setup_pending;
    // A fault prevents a start at once, not only after the time limit of the
    // interlock. The operator can disable the interlock in INTERLOCKS_MASK.
    m_ready         = (!fault && !m_task.adc_setup_pending) ||
                      ((PARS.byName.INTERLOCKS_MASK & ANA_BOARD_INTERLOCK_BIT) == 0u);
}

uint32_t ana18b_boot_warnings(void)
{
    return ana18b_warning();
}

bool ana18b_ready(void)
{
    return m_ready;
}

bool ana18b_interlock(void)
{
    /* Only the Supervisor task calls this. */
    static uint32_t losses_seen = 0u;
    const uint32_t  losses      = m_power_losses;

    // A power loss counts also if the ADC setup finished before this poll.
    const bool new_loss = (losses != losses_seen);
    losses_seen = losses;

    // A short I2C error is only a warning; a fault that stays interlocks.
    const bool long_fault = m_fault &&
        ((xTaskGetTickCount() - m_fault_tick) >= pdMS_TO_TICKS((uint32_t)(PARS.byName.ANA_FAULT_TIME * 1000.0f)));

    return new_loss || m_setup_pending || long_fault;
}

uint32_t ana18b_i2c_status(void)
{
    return m_status;
}

uint32_t ana18b_i2c_errors(void)
{
    return m_errors;
}

uint32_t ana18b_i2c_recoveries(void)
{
    return m_recoveries;
}

/* ------------------------------------------------------------------------ */
/* Requested outputs                                                         */

/*
 * The expander outputs that the firmware wants now (spec adc_input_range):
 *  - A channel is differential (SE bit 0) only if the code in the chip and the
 *    requested code are both differential (IR1, IR3). Between the two steps of
 *    a mode change the channel is "differential code, ADCx- on AGND", which is
 *    in the chip specification.
 *  - All channels single ended during a calibration (IR4) and while the chip
 *    waits for its setup after a board power loss (its codes are then at the
 *    reset value, not at adc_range_applied).
 *  - ADC_CAL and ADC_CAL_2V5_GND from the calibration; ADC_RST, the DAC and
 *    the spare lines 0.
 */
static uint16_t ana18b_target(void)
{
    const bool force_se = m_cal_on || m_task.adc_setup_pending;
    uint16_t outputs = 0u;

    // One SE bit for each channel: single ended unless both codes are differential.
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        const bool differential = !force_se &&
                                  ad7606c_range_is_differential(SHARED.adc_range_applied[ch]) &&
                                  ad7606c_range_is_differential(m_requested_range[ch]);
        if (!differential)
        {
            outputs |= (uint16_t)ANA_GPIO_ADC_SE(ch);
        }
    }

    if (m_cal_on)
    {
        outputs |= (uint16_t)ANA_GPIO_ADC_CAL;
    }
    if (m_cal_gnd)
    {
        outputs |= (uint16_t)ANA_GPIO_ADC_CAL_2V5_GND;
    }
    return outputs;
}

void ana18b_request_ranges(const uint32_t range[AD7606C_CHANNELS])
{
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        m_requested_range[ch] = range[ch];
    }
    m_request_tick = xTaskGetTickCount();
}

/* Bit per channel: the requested code is differential, but ADCx- is still on
 * AGND in `outputs`. Outside a calibration and a board setup, this is the
 * time between the request and the switch (the chip code first, IR3), or a
 * code that CM7 did not apply. The reading of such a channel is not valid. */
static uint32_t ana18b_switch_pending(uint16_t outputs)
{
    uint32_t mask = 0u;

    // Only the forced single-ended states are not a pending change.
    if (m_cal_on || m_task.adc_setup_pending)
    {
        return 0u;
    }
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (ad7606c_range_is_differential(m_requested_range[ch]) &&
            ((outputs & ANA_GPIO_ADC_SE(ch)) != 0u))
        {
            mask |= (1u << ch);
        }
    }
    return mask;
}

void ana18b_set_calibration(bool on, bool gnd)
{
    m_cal_gnd = gnd;
    m_cal_on  = on;
}

/* The expander has the outputs that the firmware wants now. */
static bool switches_set(void)
{
    return m_task.expander_ok && (m_task.outputs_applied == ana18b_target());
}

static uint32_t ana18b_service(void);

bool ana18b_apply_switches(uint32_t timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();
    const TickType_t limit = pdMS_TO_TICKS(timeout_ms);

    for (;;)
    {
        const TickType_t wait = ana18b_service();
        if (switches_set())
        {
            return true;
        }
        const TickType_t passed = xTaskGetTickCount() - start;
        if (passed >= limit)
        {
            return false;
        }
        vTaskDelay((wait < (limit - passed)) ? wait : (limit - passed));
    }
}

void ana18b_delay(uint32_t ms)
{
    const TickType_t start = xTaskGetTickCount();
    const TickType_t ticks = pdMS_TO_TICKS(ms);
    TickType_t       passed;

    while ((passed = xTaskGetTickCount() - start) < ticks)
    {
        const TickType_t wait = ana18b_service();
        vTaskDelay((wait < (ticks - passed)) ? wait : (ticks - passed));
    }
}

void ana18b_setup_begin(void)
{
    m_task.lost_in_setup = false;
}

void ana18b_setup_end(void)
{
    // After a power loss during the setup, the chip needs one more. A setup that
    // failed is not repeated: its interlock shows it.
    if (!m_task.lost_in_setup)
    {
        m_task.adc_setup_pending = false;
    }
}

/* Mark the channels whose input changed between two applied output states.
 * While the calibration line is on, no channel reads its input; a channel
 * whose switch does not yet agree with its requested code is not valid
 * either. Returns the ADC_INPUT_SETTLING bit mask. */
static uint32_t ana18b_settling(uint16_t before, uint16_t after)
{
    const TickType_t now = xTaskGetTickCount();
    const bool cal_changed = ((before ^ after) & ANA_GPIO_ADC_CAL) != 0u;
    uint32_t mask = ana18b_switch_pending(after);

    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        // A switch change on this channel, or the calibration line on or off.
        if (cal_changed || (((before ^ after) & ANA_GPIO_ADC_SE(ch)) != 0u))
        {
            m_settle_until[ch] = now + pdMS_TO_TICKS(ANA_INPUT_SETTLE_MS);
        }
        if (((after & ANA_GPIO_ADC_CAL) != 0u) || ((int32_t)(m_settle_until[ch] - now) > 0))
        {
            mask |= (1u << ch);
        }
    }
    return mask;
}

/* ------------------------------------------------------------------------ */
/* The periodic work                                                         */

/*
 * The expander does not have its outputs configured: the first pass, or a
 * transfer failed. Read the direction register first: the power-on value
 * means that the board lost power (R8). Then the AD7606C also lost its setup:
 * pulse ADC_RST and mark the CM7 configure as pending.
 * Returns true if the expander is configured to `outputs`.
 */
static inline __attribute__((always_inline)) bool ana18b_expander_restore(uint16_t outputs)
{
    uint16_t config;

    if (!tca9555_read_pair(TCA9555_REG_CONFIG_PORT0, &config))
    {
        return false;
    }

    // Still configured (a bus fault, no power loss): only write it again.
    if (config != TCA9555_CONFIG_POWER_ON)
    {
        return tca9555_configure(outputs);
    }

    // Board power came back: ADC_RST high for at least 1 ms, then low.
    if (!tca9555_configure((uint16_t)(outputs | ANA_GPIO_ADC_RST)))
    {
        return false;
    }
    vTaskDelay(ANA_ADC_RESET_TICKS);
    if (!tca9555_write_pair(TCA9555_REG_OUTPUT_PORT0, outputs))
    {
        return false;
    }
    m_task.adc_setup_pending = true;
    m_task.lost_in_setup     = true;
    m_power_losses++;
    return true;
}

/* Publish the I2C state to the registers. The warning bit latches: this code
 * only sets it. Only the operator Reset clears it (supervisor_reset());
 * the next pass sets it again if the fault is still there. */
static void ana18b_publish(uint32_t applied)
{
    REGS.byName.ANA_I2C_STATUS     = m_status;
    REGS.byName.ANA_I2C_ERRORS     = m_errors;
    REGS.byName.ANA_I2C_RECOVERIES = m_recoveries;
    REGS.byName.ANA_GPIO_APPLIED   = applied;
    // Settle marks only from known states: not while the expander does not answer.
    if (applied != ANA_GPIO_APPLIED_NONE)
    {
        REGS.byName.ADC_INPUT_SETTLING = ana18b_settling(m_task.outputs_published, (uint16_t)applied);
        m_task.outputs_published = (uint16_t)applied;
    }

    // Set only, never clear: the status register shows the present state.
    if (m_status != (uint32_t)ana_i2c_status_OK)
    {
        setAlarm(event_WARNING, ana18b_warning());
    }
}

#define ANA_BOARD_POLL_TICKS    pdMS_TO_TICKS(ANA_BOARD_POLL_PERIOD_MS)

static void ana18b_start(void)
{
    /* Assume nothing about what init achieved: configure on the first pass.
     * Read the temperature on the first pass. */
    m_task.expander_ok       = false;
    m_task.tmp117_ok         = true;
    m_task.temperature_tick  = ANA_BOARD_TEMPERATURE_PERIOD_MS / ANA_BOARD_POLL_PERIOD_MS;
    m_task.outputs_published = (uint16_t)ANA_GPIO_OUTPUTS_DEFAULT;
    m_task.last_period       = xTaskGetTickCount() - ANA_BOARD_POLL_TICKS;
}

/* One pass. full_period: the poll period passed. The passes between (a request, a
 * short wait) do not count for the temperature and the retry periods. */
static void ana18b_pass(bool full_period)
{
    const uint32_t temperature_every = ANA_BOARD_TEMPERATURE_PERIOD_MS / ANA_BOARD_POLL_PERIOD_MS;
    const uint32_t retry_every       = ANA_I2C_RETRY_PERIOD_MS / ANA_BOARD_POLL_PERIOD_MS;

    /* What the firmware wants now: from the range codes and the calibration. */
    uint16_t outputs = ana18b_target();

    if (full_period && (m_task.temperature_tick < temperature_every))
    {
        m_task.temperature_tick++;
    }

    // While the I2C is not OK, use the bus only once per retry period
    // (IB2), so a missing or stuck board does not keep the bus busy.
    bool attempt = true;
    if (m_task.i2c_fault)
    {
        attempt = full_period && (++m_task.retry_tick >= retry_every);
    }

    if (attempt)
    {
        // R2: a failed transfer before: free the bus, then try again.
        if (m_task.i2c_fault)
        {
            m_task.retry_tick = 0;
            m_task.bus_stuck  = !ana_i2c_recover();
        }

        if (m_task.bus_stuck)
        {
            // No transfer can pass while a line is held low.
            m_task.expander_ok = false;
            m_task.tmp117_ok   = false;
            REGS.byName.ANA_TEMPERATURE = NAN;
        }
        else
        {
            if (!m_task.expander_ok)
            {
                // First pass, or the last transfer failed: the expander may
                // have lost power or never been configured.
                m_task.expander_ok = ana18b_expander_restore(outputs);
                if (m_task.expander_ok)
                {
                    m_task.outputs_applied = outputs;
                }
            }
            else if (outputs != m_task.outputs_applied)
            {
                m_task.expander_ok = tca9555_write_pair(TCA9555_REG_OUTPUT_PORT0, outputs);
                if (m_task.expander_ok)
                {
                    m_task.outputs_applied = outputs;
                }
            }

            // Temperature once a second, or at each retry while in fault.
            if (m_task.temperature_tick >= temperature_every)
            {
                float degc;
                m_task.temperature_tick = 0;

                // Also check the expander once a second: it gets a write
                // only when the outputs change, so a lost board is not seen
                // otherwise. A failed read, or the direction registers not
                // at "all outputs" (a power-on reset), sends the next pass
                // to the restore path above (R8).
                if (m_task.expander_ok &&
                    (!tca9555_read_pair(TCA9555_REG_CONFIG_PORT0, &m_task.config) ||
                     (m_task.config != 0x0000u)))
                {
                    m_task.expander_ok = false;
                }
                m_task.tmp117_ok = tmp117_read_temperature(&degc);
                REGS.byName.ANA_TEMPERATURE = degc;
            }
        }

        // A failed device makes the next attempts rate-limited. A failed
        // TMP117 alone does not: it is read once a second only, and the
        // expander must follow the requested outputs without delay.
        const bool fault = m_task.bus_stuck || !m_task.expander_ok ||
                           (!m_task.tmp117_ok && !(ana_i2c_scl_high() && ana_i2c_sda_high()));

        // A new fault: recover at the next pass, not one period later.
        if (fault && !m_task.i2c_fault)
        {
            m_task.retry_tick = retry_every - 1u;
        }
        m_task.i2c_fault = fault;
    }

    // R8: ask the Machine for the ADC setup, again at each full period until it is
    // done. The Machine permits it only in OFF or INTERLOCK, and not during other
    // work of this task.
    if (full_period && m_task.adc_setup_pending && m_task.expander_ok)
    {
        // Not machine_command(): this task does not wait for an answer.
        (void)task_send_once(task_id_MACHINE, machine_message_CONFIGURE_ADC);
    }

    // One status, the most serious first.
    if (m_task.bus_stuck)
    {
        m_status = (uint32_t)ana_i2c_status_BUS_STUCK;
    }
    else if (!m_task.expander_ok)
    {
        m_status = (uint32_t)ana_i2c_status_EXPANDER;
    }
    else if (m_task.adc_setup_pending)
    {
        m_status = (uint32_t)ana_i2c_status_ADC_SETUP_PENDING;
    }
    else if (!m_task.tmp117_ok)
    {
        m_status = (uint32_t)ana_i2c_status_TMP117;
    }
    else
    {
        m_status = (uint32_t)ana_i2c_status_OK;
    }
    ana18b_update_state();
    ana18b_publish(m_task.expander_ok ? (uint32_t)m_task.outputs_applied : ANA_GPIO_APPLIED_NONE);
}

/* The periodic work: the switches, the temperature, the check of the I2C and of the
 * board power. Returns the ticks until the next call at the latest, never 0. It can
 * take some ms if the I2C fails. */
static uint32_t ana18b_service(void)
{
    TickType_t passed = xTaskGetTickCount() - m_task.last_period;
    const bool full   = (passed >= ANA_BOARD_POLL_TICKS);

    if (full)
    {
        m_task.last_period += passed;
        passed = 0u;
    }
    ana18b_pass(full);

    // While a channel waits for CM7 to apply its differential code (IR3), come
    // back soon, so that the switch follows within a few milliseconds. But only for
    // a short time after the request: a code that CM7 refused must not keep it.
    if (m_task.expander_ok && !m_task.i2c_fault &&
        (ana18b_switch_pending(m_task.outputs_applied) != 0u) &&
        ((xTaskGetTickCount() - m_request_tick) < pdMS_TO_TICKS(ANA_SWITCH_FAST_POLL_LIMIT_MS)))
    {
        return pdMS_TO_TICKS(ANA_SWITCH_FAST_POLL_MS);
    }
    return ANA_BOARD_POLL_TICKS - passed;
}

/* ------------------------------------------------------------------------ */
/* Task                                                                      */

static void prvAna18bTask(void *pvParameters)
{
    task_message_t message;

    (void)pvParameters;

    ana18b_start();
    for (;;)
    {
        // Wait for work until the board needs its next pass.
        if (!task_receive(task_id_ANA18B, &message, ana18b_service()))
        {
            continue;
        }
        if (message.type == ana18b_message_CONFIGURE_ADC)
        {
            ana18b_run_setup();
        }
        else
        {
            ana18b_run_calibration((ana18b_message_t)message.type);
        }
        m_working = false;
    }
}

refusal_t ana18b_start_work(ana18b_message_t message)
{
    // Only the Machine task comes here, and its rule checked m_working: no lock is necessary (M36).
    const bool calibration = (message != ana18b_message_CONFIGURE_ADC);

    // The measurements of a calibration are sized for a minimum ADC rate. The settings of the
    // chip must be valid, but the setup after a power loss runs with all settings: if they are
    // not valid, it must fail (interlock 18).
    if (calibration ? !ADC_rate_ok() : (!m_setup_pending && !ad7606c_params_valid()))
    {
        return refusal_PARAMETERS;
    }

    m_working = true;
    if (calibration)
    {
        ana18b_set_cal_status(adc_cal_status_RUNNING);
    }
    if (task_send(task_id_ANA18B, message, 0u))
    {
        return refusal_NONE;
    }
    if (calibration)
    {
        ana18b_set_cal_status(adc_cal_status_FAILED_CONFIG);
    }
    m_working = false;
    return refusal_NO_PLACE;
}

bool ana18b_is_working(void)
{
    return m_working;
}

void task_app_ana18b_create(void)
{
    task_queue_create(task_id_ANA18B);
    if (xTaskCreate(prvAna18bTask, ANA18B_TASK_NAME, ANA18B_TASK_STACK_SIZE, NULL,
                    ANA18B_TASK_PRIORITY, &xCreatedAna18bTask) != pdPASS)
    {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}
