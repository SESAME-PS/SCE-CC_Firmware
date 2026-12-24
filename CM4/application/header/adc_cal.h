/*
 * adc_cal.h
 *
 * ADC calibration. Switches the ADC board's inputs to its calibration source
 * and measures every channel at the range it is running, in one of two modes:
 *   adc_cal_message_CHIP (system command 10): per-channel offset and gain trims
 *     into the AD7606_OFFSET_TRIM / AD7606_GAIN_TRIM parameters, programming
 *     each pass into the chip. Resets the firmware ADC_OFFSET / ADC_GAIN to 0/1.
 *   adc_cal_message_FIRMWARE (system command 11): the fine ADC_OFFSET / ADC_GAIN
 *     parameters on top of the chip trims, without touching the chip.
 * Progress and outcome are in the ADC_CAL_STATUS register (adc_cal_status_t).
 *
 * Runs in its own CM4 task because it takes a few seconds: it needs the ADC
 * board task to switch the TCA9555 and CM7 to apply each configure pass.
 */

#ifndef ADC_CAL_H_
#define ADC_CAL_H_

#include <stdbool.h>

#include <FreeRTOS.h>
#include <task.h>

#include "apptypes.h"

extern TaskHandle_t xCreatedAdcCalTask;

void task_app_adc_cal_create(void);

/*
 * Start a calibration by sending `message` to the calibration task. The caller
 * checks the operating conditions (supply OFF, loop off); this only refuses if
 * one is already running or the ADC rate is below ADC_CAL_MIN_RATE_HZ. Returns
 * at once.
 */
bool adc_cal_start(adc_cal_message_t message);

/*
 * Ask the calibration task to program the AD7606C again from the AD7606_*
 * parameters, after an ANA board power loss (spec i2c_bus_recovery, R8). The
 * task has the stack for the configure request; the ANA board task does not.
 * Returns false, and sends nothing, while a calibration or setup runs. The
 * caller checks the machine state. Returns at once.
 */
bool adc_cal_request_setup(void);

/* True from adc_cal_start() or adc_cal_request_setup() until the procedure
 * has finished. */
bool adc_cal_is_running(void);

/* True if the ADC setup after an ANA board power loss failed, and no later
 * configure passed. No wait and no lock. */
bool adc_cal_setup_failed(void);

#endif /* ADC_CAL_H_ */
