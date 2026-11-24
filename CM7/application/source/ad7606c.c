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

/* Register map (AD7606C datasheet, software mode). */
#define REG_STATUS              0x01u
#define REG_CONFIG              0x02u
#define REG_RANGE_CH1_CH2       0x03u   /* +1 per channel pair, to 0x06 */
#define REG_BANDWIDTH           0x07u
#define REG_OVERSAMPLING        0x08u
#define REG_GAIN_CH1            0x09u   /* +1 per channel, to 0x10 */
#define REG_OFFSET_CH1          0x11u   /* to 0x18 */
#define REG_PHASE_CH1           0x19u   /* to 0x20 */
#define REG_DIGITAL_DIAG_ENABLE 0x21u
#define REG_DIGITAL_DIAG_ERR    0x22u
#define REG_OPEN_DETECT_ENABLE  0x23u
#define REG_OPEN_DETECTED       0x24u
#define REG_AIN_OV_UV_ENABLE    0x25u
#define REG_AIN_OV_ERROR        0x26u
#define REG_AIN_UV_ERROR        0x27u
#define REG_DIAG_MUX_CH1_CH2    0x28u   /* +1 per channel pair, to 0x2B */
#define REG_OPEN_DETECT_QUEUE   0x2Cu
#define REG_ID                  0x2Fu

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
    return HAL_SPI_Init(hspi) == HAL_OK;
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
 * Range-check the settings and build the register image. Returns 0 if valid,
 * otherwise the address of the first register whose setting is out of range.
 */
static uint32_t build_image(const ad7606c_settings_t *s, reg_write_t image[REG_IMAGE_LENGTH])
{
    uint32_t n = 0;

    image[n++] = (reg_write_t){ REG_CONFIG, CONFIG_FIXED_VALUE };

    for (uint32_t pair = 0; pair < AD7606C_CHANNELS / 2u; pair++)
    {
        uint32_t lo = s->range[2u * pair];
        uint32_t hi = s->range[2u * pair + 1u];
        if ((lo > AD7606C_RANGE_MAX) || (hi > AD7606C_RANGE_MAX))
        {
            return REG_RANGE_CH1_CH2 + pair;
        }
        image[n++] = (reg_write_t){ (uint8_t)(REG_RANGE_CH1_CH2 + pair), (uint8_t)(lo | (hi << 4)) };
    }

    if (s->bandwidth > 0xFFu)                                       return REG_BANDWIDTH;
    image[n++] = (reg_write_t){ REG_BANDWIDTH, (uint8_t)s->bandwidth };

    if ((s->osr > AD7606C_OSR_MAX) || (s->os_pad > AD7606C_OS_PAD_MAX)) return REG_OVERSAMPLING;
    image[n++] = (reg_write_t){ REG_OVERSAMPLING, (uint8_t)((s->os_pad << 4) | s->osr) };

    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (s->gain[ch] > AD7606C_GAIN_MAX)                         return REG_GAIN_CH1 + ch;
        image[n++] = (reg_write_t){ (uint8_t)(REG_GAIN_CH1 + ch), (uint8_t)s->gain[ch] };
    }
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if ((s->offset[ch] < AD7606C_OFFSET_MIN) || (s->offset[ch] > AD7606C_OFFSET_MAX))
        {
            return REG_OFFSET_CH1 + ch;
        }
        /* 0x80 is zero offset. */
        image[n++] = (reg_write_t){ (uint8_t)(REG_OFFSET_CH1 + ch), (uint8_t)(s->offset[ch] + 0x80) };
    }
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (s->phase[ch] > AD7606C_PHASE_MAX)                       return REG_PHASE_CH1 + ch;
        image[n++] = (reg_write_t){ (uint8_t)(REG_PHASE_CH1 + ch), (uint8_t)s->phase[ch] };
    }

    if ((s->digital_diag_enable > 0xFFu) ||
        (s->digital_diag_enable & AD7606C_DIAG_INT_CRC_ERR_EN))     return REG_DIGITAL_DIAG_ENABLE;
    image[n++] = (reg_write_t){ REG_DIGITAL_DIAG_ENABLE, (uint8_t)s->digital_diag_enable };

    if (s->open_detect_enable > 0xFFu)                              return REG_OPEN_DETECT_ENABLE;
    image[n++] = (reg_write_t){ REG_OPEN_DETECT_ENABLE, (uint8_t)s->open_detect_enable };

    if (s->ov_uv_diag_enable > 0xFFu)                               return REG_AIN_OV_UV_ENABLE;
    image[n++] = (reg_write_t){ REG_AIN_OV_UV_ENABLE, (uint8_t)s->ov_uv_diag_enable };

    for (uint32_t pair = 0; pair < AD7606C_CHANNELS / 2u; pair++)
    {
        uint32_t lo = s->diag_mux[2u * pair];
        uint32_t hi = s->diag_mux[2u * pair + 1u];
        if ((lo > AD7606C_DIAG_MUX_MAX) || (hi > AD7606C_DIAG_MUX_MAX))
        {
            return REG_DIAG_MUX_CH1_CH2 + pair;
        }
        image[n++] = (reg_write_t){ (uint8_t)(REG_DIAG_MUX_CH1_CH2 + pair), (uint8_t)(lo | (hi << 3)) };
    }

    if (s->open_detect_queue > 0xFFu)                               return REG_OPEN_DETECT_QUEUE;
    image[n++] = (reg_write_t){ REG_OPEN_DETECT_QUEUE, (uint8_t)s->open_detect_queue };

    return 0;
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

    uint32_t bad = build_image(settings, image);
    if (bad != 0u)
    {
        r.status = ad7606c_status_INVALID_SETTINGS;
        r.detail = bad;
        return r;
    }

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
