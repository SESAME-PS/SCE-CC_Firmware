/*
 * ad7606c.h
 *
 * AD7606C-18 register access over SPI2, and programming the chip from an
 * ad7606c_settings_t (Common/header/ad7606c_settings.h).
 *
 * This replaces the configuration half of the ADI no-OS driver port in
 * AD7606.c, which was never made to work (its init was commented out, so the
 * chip ran on power-on defaults). It talks to the chip with polled 16-bit
 * frames and leaves SPI2 configured exactly as MX_SPI2_Init() left it, so the
 * 18-bit conversion-read DMA set up by init_SPI() afterwards is unaffected.
 *
 * CALL ONLY WHILE NO CONVERSION READOUT CAN RUN: conversion reads and register
 * access share SPI2 and the chip's serial port, and register mode suspends
 * conversion output. At boot that means before PWM_Start() starts CONVST and
 * before the BUSY interrupt is enabled.
 */

#ifndef AD7606C_H_
#define AD7606C_H_

#include <stdint.h>

#include "stm32h7xx_hal.h"
#include "ad7606c_settings.h"

/* What a configuration pass found, beyond the status code. All raw register
 * values, so they can be published as-is and decoded against the datasheet. */
typedef struct
{
    ad7606c_status_t status;
    uint32_t detail;            /* register address a VERIFY/INVALID refers to */
    uint32_t id;                /* ID register: device ID [7:4], silicon rev [3:0] */
    uint32_t status_reg;        /* STATUS register (RESET_DETECT, error summary) */
    uint32_t digital_diag_err;  /* DIGITAL_DIAG_ERR */
    uint32_t open_detected;     /* OPEN_DETECTED */
    uint32_t ov_err;            /* AIN_OV_DIAG_ERROR */
    uint32_t uv_err;            /* AIN_UV_DIAG_ERROR */
} ad7606c_result_t;

/*
 * Validate `settings`, program every configurable register, read each one
 * back, collect the diagnostic registers, and return the chip to ADC mode.
 * Nothing is written if validation fails. Blocking, a few milliseconds.
 */
ad7606c_result_t ad7606c_configure(SPI_HandleTypeDef *hspi, const ad7606c_settings_t *settings);

#endif /* AD7606C_H_ */
