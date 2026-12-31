/*
 * ana18b_cal.h
 *
 * ADC calibration. Switches the ADC board's inputs to its calibration source
 * and measures every channel at the range it is running, in one of two modes:
 *   ana18b_message_CALIBRATE_ADC_CHIP (system command 10): per-channel offset and gain trims
 *     into the AD7606_OFFSET_TRIM / AD7606_GAIN_TRIM parameters, programming
 *     each pass into the chip. Resets the firmware ADC_OFFSET / ADC_GAIN to 0/1.
 *   ana18b_message_CALIBRATE_ADC_FIRMWARE (system command 11): the fine ADC_OFFSET / ADC_GAIN
 *     parameters on top of the chip trims, without touching the chip.
 * Progress and outcome are in the ADC_CAL_STATUS register (adc_cal_status_t).
 *
 * Runs in the ANA18b task, which also does the periodic work of the ANA board. A
 * calibration takes a few seconds: it waits for the inputs to settle and for CM7
 * to apply each configure pass.
 */

#ifndef ANA18B_CAL_H_
#define ANA18B_CAL_H_

#include <stdbool.h>

#include "apptypes.h"
#include "ad7606c_settings.h"

/* Run one calibration, or program the AD7606C from the AD7606_* parameters. Only
 * the ANA18b task calls these two functions. They return when the work is done. */
void ana18b_run_calibration(ana18b_message_t message);
void ana18b_run_setup(void);

/* Write ADC_CAL_STATUS. Only for the ANA18b task and ana18b_start_work(). */
void ana18b_set_cal_status(adc_cal_status_t status);

/* True if the last ADC setup failed, and no later configure passed. No wait and
 * no lock. */
bool ana18b_setup_failed(void);

#endif /* ANA18B_CAL_H_ */
