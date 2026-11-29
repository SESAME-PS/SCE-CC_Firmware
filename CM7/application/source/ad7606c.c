/*
 * ad7606c.c
 *
 * AD7606C-18 register access and configuration. See ad7606c.h.
 *
 * SERIAL REGISTER PROTOCOL (software mode, 16-bit frames, MSB first)
 *   bit 15     WEN   - 0 for a register access. Conversion reads send all
 *                      ones, which is why they never disturb the registers.
 *   bit 14     R/W   - 1 = read, 0 = write
 *   bits 13:8  address
 *   bits 7:0   data (write) / don't care (read)
 *
 *   - The first register command received in ADC mode moves the chip into
 *     register mode.
 *   - A read returns its data in the low byte of the NEXT frame, so a read is
 *     two frames: the command, then any command to clock the answer out.
 *   - Writing 0x00 to address 0 returns the chip to ADC mode.
 */

#include "ad7606c.h"

#include <stdbool.h>

/* Register addresses come from ad7606c_settings.h (shared with CM4). */
#define REG_STATUS              AD7606C_REG_STATUS
#define REG_CONFIG              AD7606C_REG_CONFIG
#define REG_RANGE_CH1_CH2       AD7606C_REG_RANGE_CH1_CH2
#define REG_BANDWIDTH           AD7606C_REG_BANDWIDTH
#define REG_OVERSAMPLING        AD7606C_REG_OVERSAMPLING
#define REG_GAIN_CH1            AD7606C_REG_GAIN_CH1
#define REG_OFFSET_CH1          AD7606C_REG_OFFSET_CH1
#define REG_PHASE_CH1           AD7606C_REG_PHASE_CH1
#define REG_DIGITAL_DIAG_ENABLE AD7606C_REG_DIGITAL_DIAG_ENABLE
#define REG_DIGITAL_DIAG_ERR    AD7606C_REG_DIGITAL_DIAG_ERR
#define REG_OPEN_DETECT_ENABLE  AD7606C_REG_OPEN_DETECT_ENABLE
#define REG_OPEN_DETECTED       AD7606C_REG_OPEN_DETECTED
#define REG_AIN_OV_UV_ENABLE    AD7606C_REG_AIN_OV_UV_ENABLE
#define REG_AIN_OV_ERROR        AD7606C_REG_AIN_OV_ERROR
#define REG_AIN_UV_ERROR        AD7606C_REG_AIN_UV_ERROR
#define REG_DIAG_MUX_CH1_CH2    AD7606C_REG_DIAG_MUX_CH1_CH2
#define REG_OPEN_DETECT_QUEUE   AD7606C_REG_OPEN_DETECT_QUEUE
#define REG_ID                  AD7606C_REG_ID

#define FRAME_READ              0x4000u
#define FRAME_ADDR(a)           (((uint16_t)(a) & 0x3Fu) << 8)

/* AD7606C-18 device ID, ID register bits [7:4]. */
#define AD7606C_18_DEVICE_ID    0x3u

/* CONFIG: normal operation, 1 DOUT, internal OS clock, no status header.
 * Fixed, not a setting - see ad7606c_settings.h. */
#define CONFIG_FIXED_VALUE      0x00u

#define SPI_TIMEOUT_MS          5u

/* Register image built from the settings: what to write, in order. */
typedef struct
{
    uint8_t addr;
    uint8_t value;
} reg_write_t;

#define REG_IMAGE_LENGTH        (1u + 4u + 1u + 1u + 8u + 8u + 8u + 1u + 1u + 1u + 4u + 1u)

/* ------------------------------------------------------------------------ */

static bool set_frame_size(SPI_HandleTypeDef *hspi, uint32_t data_size)
{
    if (hspi->Init.DataSize == data_size)
    {
        return true;
    }
    hspi->Init.DataSize = data_size;
    if (HAL_SPI_Init(hspi) != HAL_OK)
    {
        return false;
    }

    /* Clear what the conversion-read path leaves behind. That path starts each
     * transfer itself and clears EOT/TXTF/SUSP only BEFORE the next one (see the
     * BUSY handler in ADC.c), so after the last read they are still set, and
     * disabling SPE does not clear them. HAL's polled transfer does not clear
     * them on entry either, and with TXTF set the TX FIFO never reports space -
     * the first register frame times out. At boot SPI2 has never streamed, which
     * is why only a runtime reconfiguration hit this. */
    __HAL_SPI_CLEAR_EOTFLAG(hspi);
    __HAL_SPI_CLEAR_TXTFFLAG(hspi);
    __HAL_SPI_CLEAR_SUSPFLAG(hspi);
    __HAL_SPI_CLEAR_OVRFLAG(hspi);
    __HAL_SPI_CLEAR_UDRFLAG(hspi);
    __HAL_SPI_CLEAR_MODFFLAG(hspi);
    return true;
}

static bool transfer(SPI_HandleTypeDef *hspi, uint16_t tx, uint16_t *rx)
{
    uint16_t in = 0;
    bool ok = HAL_SPI_TransmitReceive(hspi, (uint8_t *)&tx, (uint8_t *)&in, 1,
                                      SPI_TIMEOUT_MS) == HAL_OK;
    if (rx != NULL)
    {
        *rx = in;
    }
    return ok;
}

static bool reg_write(SPI_HandleTypeDef *hspi, uint8_t addr, uint8_t value)
{
    return transfer(hspi, (uint16_t)(FRAME_ADDR(addr) | value), NULL);
}

static bool reg_read(SPI_HandleTypeDef *hspi, uint8_t addr, uint8_t *value)
{
    uint16_t cmd = (uint16_t)(FRAME_READ | FRAME_ADDR(addr));
    uint16_t rx;

    if (!transfer(hspi, cmd, NULL) || !transfer(hspi, cmd, &rx))
    {
        return false;
    }
    *value = (uint8_t)(rx & 0xFFu);
    return true;
}

/* ------------------------------------------------------------------------ */

/*
 * Build the register image from settings that ad7606c_validate() has already
 * accepted, so every field fits its register.
 */
static void build_image(const ad7606c_settings_t *s, reg_write_t image[REG_IMAGE_LENGTH])
{
    uint32_t n = 0;

    image[n++] = (reg_write_t){ REG_CONFIG, CONFIG_FIXED_VALUE };

    for (uint32_t pair = 0; pair < AD7606C_CHANNELS / 2u; pair++)
    {
        image[n++] = (reg_write_t){ (uint8_t)(REG_RANGE_CH1_CH2 + pair),
                                    (uint8_t)(s->range[2u * pair] | (s->range[2u * pair + 1u] << 4)) };
    }

    image[n++] = (reg_write_t){ REG_BANDWIDTH, (uint8_t)s->bandwidth };
    image[n++] = (reg_write_t){ REG_OVERSAMPLING, (uint8_t)((s->os_pad << 4) | s->osr) };

    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        image[n++] = (reg_write_t){ (uint8_t)(REG_GAIN_CH1 + ch), (uint8_t)s->gain[ch] };
    }
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        /* 0x80 is zero offset. */
        image[n++] = (reg_write_t){ (uint8_t)(REG_OFFSET_CH1 + ch), (uint8_t)(s->offset[ch] + 0x80) };
    }
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        image[n++] = (reg_write_t){ (uint8_t)(REG_PHASE_CH1 + ch), (uint8_t)s->phase[ch] };
    }

    image[n++] = (reg_write_t){ REG_DIGITAL_DIAG_ENABLE, (uint8_t)s->digital_diag_enable };
    image[n++] = (reg_write_t){ REG_OPEN_DETECT_ENABLE, (uint8_t)s->open_detect_enable };
    image[n++] = (reg_write_t){ REG_AIN_OV_UV_ENABLE, (uint8_t)s->ov_uv_diag_enable };

    for (uint32_t pair = 0; pair < AD7606C_CHANNELS / 2u; pair++)
    {
        image[n++] = (reg_write_t){ (uint8_t)(REG_DIAG_MUX_CH1_CH2 + pair),
                                    (uint8_t)(s->diag_mux[2u * pair] | (s->diag_mux[2u * pair + 1u] << 3)) };
    }

    image[n++] = (reg_write_t){ REG_OPEN_DETECT_QUEUE, (uint8_t)s->open_detect_queue };
}

/* Talk to the chip in register mode. Assumes 16-bit frames are selected. */
static void configure_in_register_mode(SPI_HandleTypeDef *hspi, const reg_write_t image[REG_IMAGE_LENGTH],
                                       ad7606c_result_t *r)
{
    uint8_t value;

    /* The first register command also moves the chip into register mode. */
    if (!reg_read(hspi, REG_ID, &value))
    {
        r->status = ad7606c_status_SPI_ERROR;
        return;
    }
    r->id = value;
    if ((value >> 4) != AD7606C_18_DEVICE_ID)
    {
        r->status = ad7606c_status_ID_MISMATCH;
        r->detail = REG_ID;
        return;
    }

    for (uint32_t i = 0; i < REG_IMAGE_LENGTH; i++)
    {
        if (!reg_write(hspi, image[i].addr, image[i].value))
        {
            r->status = ad7606c_status_SPI_ERROR;
            r->detail = image[i].addr;
            return;
        }
    }

    for (uint32_t i = 0; i < REG_IMAGE_LENGTH; i++)
    {
        if (!reg_read(hspi, image[i].addr, &value))
        {
            r->status = ad7606c_status_SPI_ERROR;
            r->detail = image[i].addr;
            return;
        }
        if (value != image[i].value)
        {
            r->status = ad7606c_status_VERIFY_FAILED;
            r->detail = image[i].addr;
            return;
        }
    }

    /* Diagnostics, for the operator. A read failure here does not undo a
     * configuration that has already been verified, so it is not an error. */
    if (reg_read(hspi, REG_STATUS, &value))           r->status_reg       = value;
    if (reg_read(hspi, REG_DIGITAL_DIAG_ERR, &value)) r->digital_diag_err = value;
    if (reg_read(hspi, REG_OPEN_DETECTED, &value))    r->open_detected    = value;
    if (reg_read(hspi, REG_AIN_OV_ERROR, &value))     r->ov_err           = value;
    if (reg_read(hspi, REG_AIN_UV_ERROR, &value))     r->uv_err           = value;

    r->status = ad7606c_status_OK;
}

ad7606c_result_t ad7606c_configure(SPI_HandleTypeDef *hspi, const ad7606c_settings_t *settings)
{
    ad7606c_result_t r = { .status = ad7606c_status_NOT_CONFIGURED };
    reg_write_t image[REG_IMAGE_LENGTH];

    uint32_t bad = ad7606c_validate(settings);
    if (bad != 0u)
    {
        r.status = ad7606c_status_INVALID_SETTINGS;
        r.detail = bad;
        return r;
    }
    build_image(settings, image);

    const uint32_t data_frame_size = hspi->Init.DataSize;

    if (!set_frame_size(hspi, SPI_DATASIZE_16BIT))
    {
        r.status = ad7606c_status_SPI_ERROR;
        return r;
    }

    configure_in_register_mode(hspi, image, &r);

    /* Always try to leave register mode, whatever happened above - a chip
     * stuck in register mode outputs no conversion data at all. */
    bool left = reg_write(hspi, 0x00u, 0x00u);

    if (!set_frame_size(hspi, data_frame_size) || !left)
    {
        if (r.status == ad7606c_status_OK)
        {
            r.status = ad7606c_status_SPI_ERROR;
        }
    }

    return r;
}
