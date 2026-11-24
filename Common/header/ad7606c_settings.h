/*
 * ad7606c_settings.h
 *
 * AD7606C-18 configuration as both cores see it: the settings block, its
 * compiled defaults, and the result codes CM7 reports after programming the
 * chip.
 *
 * CM7 owns the chip - it is on SPI2 - and programs it from an
 * ad7606c_settings_t (ad7606c.c). Every field is one 32-bit word holding the
 * datasheet's own code, so the block can later be carried in the datastream
 * parameters and in shared memory without any translation layer.
 *
 * Four CONFIG register fields are deliberately NOT settings and are fixed by
 * CM7 instead, because each one is a property of the board wiring or of the
 * acquisition firmware rather than a tuning choice:
 *   - DOUT format:     1 line (DOUTA). The board and the SPI/DMA framing
 *                      read 8 x 18-bit frames from a single data line.
 *   - Status header:   off. It adds 8 bits to every channel frame and would
 *                      break the DMA framing.
 *   - External OS clk: off. Needs a clock on a pin the board does not drive.
 *   - Operation mode:  normal. Standby/shutdown stop the conversions the
 *                      voltage loop runs on.
 * RESET: the chip's RESET pin is ADC_RST on the ANA board's TCA9555, which
 * belongs to CM4 (I2C1). CM4 pulses it at boot before releasing CM7, so CM7
 * always programs the chip from a full reset. Any later reset - including a
 * write of ADC_RST through ANA_GPIO_OUTPUTS - silently returns every register
 * to its power-on default.
 *
 * Likewise the INT_CRC_ERR_EN bit of DIGITAL_DIAG_ENABLE is rejected: once set,
 * the chip requires a CRC byte on every SPI frame, which neither the register
 * access layer nor the acquisition DMA sends.
 */

#ifndef AD7606C_SETTINGS_H_
#define AD7606C_SETTINGS_H_

#include <stdint.h>

#define AD7606C_CHANNELS            8u

/* Range codes (RANGE_CHx_CHy registers). Bipolar and unipolar are single
 * ended; the differential codes need the inputs wired differentially. Codes
 * 12-15 alias to +/-20 V differential in the chip and are rejected here so
 * that each range has exactly one code. */
#define AD7606C_RANGE_PM2V5         0u
#define AD7606C_RANGE_PM5V          1u
#define AD7606C_RANGE_PM6V25        2u
#define AD7606C_RANGE_PM10V         3u
#define AD7606C_RANGE_PM12V5        4u
#define AD7606C_RANGE_0_5V          5u
#define AD7606C_RANGE_0_10V         6u
#define AD7606C_RANGE_0_12V5        7u
#define AD7606C_RANGE_DIFF_PM5V     8u
#define AD7606C_RANGE_DIFF_PM10V    9u
#define AD7606C_RANGE_DIFF_PM12V5   10u
#define AD7606C_RANGE_DIFF_PM20V    11u
#define AD7606C_RANGE_MAX           11u

/* Oversampling ratio code: ratio = 2^code, 1..256. */
#define AD7606C_OSR_MAX             8u
#define AD7606C_OS_PAD_MAX          15u
/* Per-channel calibration register limits. */
#define AD7606C_GAIN_MAX            63u     /* series-resistor compensation, 1024 ohm steps */
#define AD7606C_OFFSET_MIN          (-128)  /* LSB, two's-complement-style around 0x80 */
#define AD7606C_OFFSET_MAX          127
#define AD7606C_PHASE_MAX           255u    /* sampling delay, 1.25 us steps */
#define AD7606C_DIAG_MUX_MAX        7u

/* DIGITAL_DIAG_ENABLE bits. */
#define AD7606C_DIAG_ROM_CRC_ERR_EN     (1u << 0)
#define AD7606C_DIAG_MM_CRC_ERR_EN      (1u << 1)
#define AD7606C_DIAG_INT_CRC_ERR_EN     (1u << 2)   /* rejected - see above */
#define AD7606C_DIAG_SPI_WRITE_ERR_EN   (1u << 3)
#define AD7606C_DIAG_SPI_READ_ERR_EN    (1u << 4)
#define AD7606C_DIAG_BUSY_STUCK_EN      (1u << 5)
#define AD7606C_DIAG_CLK_COUNTERS_EN    (1u << 6)
#define AD7606C_DIAG_INTERFACE_CHECK_EN (1u << 7)   /* conversion data becomes a test pattern */

typedef struct
{
    uint32_t range[AD7606C_CHANNELS];       /* AD7606C_RANGE_* per channel */
    uint32_t bandwidth;                     /* bit n set = channel n+1 high bandwidth */
    uint32_t osr;                           /* oversampling code 0..8 (ratio 1..256) */
    uint32_t os_pad;                        /* oversampling padding 0..15 */
    uint32_t gain[AD7606C_CHANNELS];        /* CHx_GAIN 0..63 */
    int32_t  offset[AD7606C_CHANNELS];      /* CHx_OFFSET -128..127 LSB */
    uint32_t phase[AD7606C_CHANNELS];       /* CHx_PHASE 0..255 */
    uint32_t digital_diag_enable;           /* DIGITAL_DIAG_ENABLE, AD7606C_DIAG_* bits */
    uint32_t open_detect_enable;            /* OPEN_DETECT_ENABLE, bit per channel */
    uint32_t open_detect_queue;             /* OPEN_DETECT_QUEUE, raw register value */
    uint32_t ov_uv_diag_enable;             /* AIN_OV_UV_DIAG_ENABLE, raw register value */
    uint32_t diag_mux[AD7606C_CHANNELS];    /* DIAGNOSTIC_MUX code 0..7 per channel, 0 = input */
} ad7606c_settings_t;

/* Compiled defaults. These reproduce what the chip was actually running on
 * before CM7 started programming it - its own power-on state - so that turning
 * the configuration on does not move the tuned loop:
 *   +/-10 V on every channel (matches ADC_MIN/MAX_VOLTAGE), oversampling off,
 *   low bandwidth, no calibration trims, ROM CRC check only (the reset value),
 *   no analog diagnostics, diagnostic mux on the real inputs.
 * The one deliberate difference is the fixed 1-DOUT format - see above.
 *
 * Single definition: anything that needs "the defaults" (boot, a future
 * restore-defaults command, the datastream parameter initialiser) uses this. */
#define AD7606C_SETTINGS_DEFAULT                                                    \
{                                                                                   \
    .range               = { AD7606C_RANGE_PM10V, AD7606C_RANGE_PM10V,              \
                             AD7606C_RANGE_PM10V, AD7606C_RANGE_PM10V,              \
                             AD7606C_RANGE_PM10V, AD7606C_RANGE_PM10V,              \
                             AD7606C_RANGE_PM10V, AD7606C_RANGE_PM10V },            \
    .bandwidth           = 0x00u,                                                   \
    .osr                 = 0u,                                                      \
    .os_pad              = 0u,                                                      \
    .gain                = { 0u },                                                  \
    .offset              = { 0 },                                                   \
    .phase               = { 0u },                                                  \
    .digital_diag_enable = AD7606C_DIAG_ROM_CRC_ERR_EN,                             \
    .open_detect_enable  = 0x00u,                                                   \
    .open_detect_queue   = 0x00u,                                                   \
    .ov_uv_diag_enable   = 0x00u,                                                   \
    .diag_mux            = { 0u },                                                  \
}

/* Outcome of the last attempt to program the chip, published by CM7. */
typedef enum
{
    ad7606c_status_NOT_CONFIGURED   = 0,    /* never attempted (shared block is zeroed) */
    ad7606c_status_OK               = 1,    /* programmed and every register read back */
    ad7606c_status_SPI_ERROR        = 2,    /* a SPI transfer failed or timed out */
    ad7606c_status_ID_MISMATCH      = 3,    /* ID register wrong: chip absent, or not
                                               strapped for software mode (OS2:0 = 111) */
    ad7606c_status_VERIFY_FAILED    = 4,    /* a register read back different from what
                                               was written; detail = register address */
    ad7606c_status_INVALID_SETTINGS = 5,    /* a setting out of range; nothing written;
                                               detail = offending register address */
    ad7606c_status_dummy            = 0x7FFFFFFF  /* keep the enum 32-bit */
} ad7606c_status_t;

static inline const char *ad7606c_status_string(uint32_t status)
{
    switch (status)
    {
        case ad7606c_status_NOT_CONFIGURED:   return "NOT CONFIGURED";
        case ad7606c_status_OK:               return "OK";
        case ad7606c_status_SPI_ERROR:        return "SPI ERROR";
        case ad7606c_status_ID_MISMATCH:      return "ID MISMATCH";
        case ad7606c_status_VERIFY_FAILED:    return "VERIFY FAILED";
        case ad7606c_status_INVALID_SETTINGS: return "INVALID SETTINGS";
        default:                              return "UNKNOWN";
    }
}

#endif /* AD7606C_SETTINGS_H_ */
