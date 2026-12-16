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
 * always programs the chip from a full reset. Any later reset silently returns
 * every register to its power-on default. Only the firmware drives ADC_RST
 * (boot, ANA board power recovery); no register can write it.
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
 * that each range has exactly one code.
 *
 * The code also selects the ANA board input switch of the channel (spec
 * adc_input_range, IR1): codes 0-7 put ADCx- on AGND (ADCx_SE = 1), codes
 * 8-11 put the ADCx- input on the ADC (ADCx_SE = 0). The ANA board task
 * derives the switch from the code (ana_board.c); nothing else sets it. */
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
#define AD7606C_RANGE_FIRST_DIFF    AD7606C_RANGE_DIFF_PM5V

/* True for a differential range code (8-11): the channel needs ADCx- on its
 * input, not on AGND. */
static inline int ad7606c_range_is_differential(uint32_t code)
{
    return (code >= AD7606C_RANGE_FIRST_DIFF) && (code <= AD7606C_RANGE_MAX);
}

/* What the chip runs on after a reset in software mode, and therefore what CM7
 * reports as the applied range whenever configuring did not succeed. */
#define AD7606C_RANGE_RESET         AD7606C_RANGE_PM10V

/* Conversion results are 18-bit. */
#define AD7606C_CODE_BITS           18u
#define AD7606C_CODE_MASK           ((1u << AD7606C_CODE_BITS) - 1u)

/* Oversampling ratio code: ratio = 2^code, 1..256. */
#define AD7606C_OSR_MAX             8u
#define AD7606C_OS_PAD_MAX          15u
/* Per-channel calibration register limits. */
#define AD7606C_GAIN_MAX            63u     /* series-resistor compensation, 1024 ohm steps */
/* CHx_OFFSET: register = 0x80 + trim. One trim step is 4 LSB of the 18-bit
 * code at the channel's selected range (datasheet: "a resolution of 4 LSB";
 * 0x83 = +12 LSB, 0xFF = +508 LSB, 0x00 = -512 LSB). +1 raises the reading. */
#define AD7606C_OFFSET_MIN          (-128)  /* x 4 LSB = -512 LSB */
#define AD7606C_OFFSET_MAX          127     /* x 4 LSB = +508 LSB */
#define AD7606C_OFFSET_LSB_PER_STEP 4.0f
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
    int32_t  offset[AD7606C_CHANNELS];      /* CHx_OFFSET -128..127, 4 LSB per step */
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

/*
 * Span of a range in volts (max - min). An unknown code is treated as the reset
 * range, so a corrupt value can never produce a zero or wild scale.
 */
static inline float ad7606c_range_span_volts(uint32_t range)
{
    switch (range)
    {
        case AD7606C_RANGE_PM2V5:       return 5.0f;
        case AD7606C_RANGE_PM5V:        return 10.0f;
        case AD7606C_RANGE_PM6V25:      return 12.5f;
        case AD7606C_RANGE_PM10V:       return 20.0f;
        case AD7606C_RANGE_PM12V5:      return 25.0f;
        case AD7606C_RANGE_0_5V:        return 5.0f;
        case AD7606C_RANGE_0_10V:       return 10.0f;
        case AD7606C_RANGE_0_12V5:      return 12.5f;
        case AD7606C_RANGE_DIFF_PM5V:   return 10.0f;
        case AD7606C_RANGE_DIFF_PM10V:  return 20.0f;
        case AD7606C_RANGE_DIFF_PM12V5: return 25.0f;
        case AD7606C_RANGE_DIFF_PM20V:  return 40.0f;
        default:                        return 20.0f;   /* AD7606C_RANGE_RESET */
    }
}

/* Volts per LSB of a decoded count on a channel running at `range`. */
static inline float ad7606c_volts_per_lsb(uint32_t range)
{
    return ad7606c_range_span_volts(range) / (float)(1u << AD7606C_CODE_BITS);
}

/*
 * Sign bit to decode a channel's raw code with: counts = (raw ^ m) - m.
 * Bipolar and differential ranges output two's complement, so m is the 18-bit
 * sign bit and this sign-extends. Unipolar ranges output straight binary from
 * 0 V, so m is 0 and the code passes through unchanged.
 */
static inline uint32_t ad7606c_sign_bit(uint32_t range)
{
    return ((range >= AD7606C_RANGE_0_5V) && (range <= AD7606C_RANGE_0_12V5))
           ? 0u : (1u << (AD7606C_CODE_BITS - 1u));
}

/* Register addresses (software mode). Here rather than in CM7's driver so that
 * a validation failure can name the register on both cores. */
#define AD7606C_REG_STATUS              0x01u
#define AD7606C_REG_CONFIG              0x02u
#define AD7606C_REG_RANGE_CH1_CH2       0x03u   /* +1 per channel pair, to 0x06 */
#define AD7606C_REG_BANDWIDTH           0x07u
#define AD7606C_REG_OVERSAMPLING        0x08u
#define AD7606C_REG_GAIN_CH1            0x09u   /* +1 per channel, to 0x10 */
#define AD7606C_REG_OFFSET_CH1          0x11u   /* to 0x18 */
#define AD7606C_REG_PHASE_CH1           0x19u   /* to 0x20 */
#define AD7606C_REG_DIGITAL_DIAG_ENABLE 0x21u
#define AD7606C_REG_DIGITAL_DIAG_ERR    0x22u
#define AD7606C_REG_OPEN_DETECT_ENABLE  0x23u
#define AD7606C_REG_OPEN_DETECTED       0x24u
#define AD7606C_REG_AIN_OV_UV_ENABLE    0x25u
#define AD7606C_REG_AIN_OV_ERROR        0x26u
#define AD7606C_REG_AIN_UV_ERROR        0x27u
#define AD7606C_REG_DIAG_MUX_CH1_CH2    0x28u   /* +1 per channel pair, to 0x2B */
#define AD7606C_REG_OPEN_DETECT_QUEUE   0x2Cu
#define AD7606C_REG_ID                  0x2Fu

/*
 * Range-check a settings block. Returns 0 if every field is legal, otherwise
 * the address of the register the first bad field belongs to (never 0, since
 * no setting lives at address 0).
 *
 * The one definition of "legal", used by CM4 to refuse a bad configure request
 * before anything is sent, and by CM7 before it writes a single register.
 */
static inline uint32_t ad7606c_validate(const ad7606c_settings_t *s)
{
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (s->range[ch] > AD7606C_RANGE_MAX)      return AD7606C_REG_RANGE_CH1_CH2 + ch / 2u;
    }
    if (s->bandwidth > 0xFFu)                      return AD7606C_REG_BANDWIDTH;
    if ((s->osr > AD7606C_OSR_MAX) ||
        (s->os_pad > AD7606C_OS_PAD_MAX))          return AD7606C_REG_OVERSAMPLING;
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (s->gain[ch] > AD7606C_GAIN_MAX)        return AD7606C_REG_GAIN_CH1 + ch;
    }
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if ((s->offset[ch] < AD7606C_OFFSET_MIN) ||
            (s->offset[ch] > AD7606C_OFFSET_MAX))  return AD7606C_REG_OFFSET_CH1 + ch;
    }
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (s->phase[ch] > AD7606C_PHASE_MAX)      return AD7606C_REG_PHASE_CH1 + ch;
    }
    if ((s->digital_diag_enable > 0xFFu) ||
        (s->digital_diag_enable & AD7606C_DIAG_INT_CRC_ERR_EN))
                                                   return AD7606C_REG_DIGITAL_DIAG_ENABLE;
    if (s->open_detect_enable > 0xFFu)             return AD7606C_REG_OPEN_DETECT_ENABLE;
    if (s->ov_uv_diag_enable > 0xFFu)              return AD7606C_REG_AIN_OV_UV_ENABLE;
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        if (s->diag_mux[ch] > AD7606C_DIAG_MUX_MAX) return AD7606C_REG_DIAG_MUX_CH1_CH2 + ch / 2u;
    }
    if (s->open_detect_queue > 0xFFu)              return AD7606C_REG_OPEN_DETECT_QUEUE;
    return 0u;
}

/* GAIN_TRIM compensates N x 1024 ohm of series resistance in front of the
 * chip's 1 Mohm input; one step is therefore about 0.1 % of gain. The ADC board
 * fits 8.1 kohm per channel, so a channel with nothing else wrong needs N ~ 8. */
#define AD7606C_INPUT_OHMS          1000000.0f
#define AD7606C_GAIN_TRIM_OHMS      1024.0f
#define AD7606C_BOARD_SERIES_OHMS   8100.0f

/* Result of the AD7606C calibration (command 10), in ADC_CAL_STATUS. */
typedef enum
{
    adc_cal_status_IDLE           = 0,
    adc_cal_status_RUNNING        = 1,
    adc_cal_status_DONE           = 2,
    adc_cal_status_DONE_LIMITS    = 3,  /* done; some channel hit a trim limit,
                                           clipped, or could not be measured */
    adc_cal_status_FAILED_CONFIG  = 4,  /* a chip configure pass did not verify */
    adc_cal_status_FAILED_TIMEOUT = 5,  /* a configure request was not handled */
    adc_cal_status_FAILED_I2C     = 6,  /* the ANA board expander did not apply the
                                           calibration switch (I2C fault) */
    adc_cal_status_dummy          = 0x7FFFFFFF
} adc_cal_status_t;

static inline const char *adc_cal_status_string(uint32_t status)
{
    switch (status)
    {
        case adc_cal_status_IDLE:           return "IDLE";
        case adc_cal_status_RUNNING:        return "RUNNING";
        case adc_cal_status_DONE:           return "DONE";
        case adc_cal_status_DONE_LIMITS:    return "DONE (LIMITS)";
        case adc_cal_status_FAILED_CONFIG:  return "FAILED (CONFIGURE)";
        case adc_cal_status_FAILED_TIMEOUT: return "FAILED (TIMEOUT)";
        case adc_cal_status_FAILED_I2C:     return "FAILED (I2C)";
        default:                            return "UNKNOWN";
    }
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
    ad7606c_status_INVALID_SETTINGS = 5,    /* a parameter was out of range, so the
                                               compiled defaults were programmed and
                                               verified instead; detail = register
                                               the bad parameter belongs to */
    ad7606c_status_BUSY             = 6,    /* a reconfiguration was requested and CM7
                                               has not finished it yet (set by CM4) */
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
        case ad7606c_status_BUSY:             return "BUSY";
        default:                              return "UNKNOWN";
    }
}

#endif /* AD7606C_SETTINGS_H_ */
