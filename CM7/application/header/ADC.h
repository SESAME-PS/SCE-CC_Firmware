/*
 * ADC.h
 *
 * Handling ADCV AD7656 over SPI2
 * ADC runs using Timer3 and DMA, automatically writing to the ADC buffers
 * 
 * Created: 29/8/2019 3:47:36 PM
 *  Author: Sofian.jafar
 */ 

#ifndef ADC_H_
#define ADC_H_

// enable callbacks for SPI
//#ifdef USE_HAL_SPI_REGISTER_CALLBACKS
//	#undef USE_HAL_SPI_REGISTER_CALLBACKS
//#endif
//#define USE_HAL_SPI_REGISTER_CALLBACKS 1;

#include "main.h"

#include "biquad.h"

void  init_SPI(void);

/* Act on a runtime AD7606C reconfiguration request from CM4, if one is pending
 * (SHARED.adc_config_request != adc_config_handled). Pauses the voltage loop,
 * stops conversions, programs and verifies the chip, restarts acquisition and
 * resumes the loop if it was running. Blocking for a few milliseconds; call
 * from thread context only - the housekeeping poll. */
void  ADC_ServiceConfigRequest(void);


/* The anti-alias filtered measurement for a channel, in Volts at the ADC input,
 * with CM4's offset and gain calibration applied.
 *
 * There is no averaging length to pass: the filtering is a second-order
 * Butterworth section stepped once per ADC sample inside the ADC DMA-complete
 * interrupt, so it is a property of the measurement rather than an argument the
 * caller chooses. That is the point - two callers can no longer disagree about
 * what the measurement is. See biquad.h and
 * docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md.
 *
 * NOT the same function as CM4's read_ADC(), which averages the shared ring
 * itself and keeps its own signature. Same name, different core, different job. */
float read_ADC(uint32_t channel);

/* Copy CM4's ADC gain and offset (SHARED.adc_gain / adc_offset) into the DTCM
 * copy that read_ADC() uses. Call at 100 Hz from the main loop (done in
 * Regulator_ApplyConfig), never from an interrupt. */
void  ADC_RefreshCalibration(void);

/* The newest raw count for a channel, unfiltered and uncalibrated, straight from
 * the shared ring. For diagnostics and for comparing against the filtered value;
 * the control loop does not use it. */
int32_t read_ADC_raw_count(uint32_t channel);

/* Prepares every channel's feedback filter for a run: loads the given corner and
 * primes each section from its newest raw count, so the first filtered value out
 * is that count exactly rather than the start of a settling curve.
 *
 * Call alongside controller_reset() and PWM_ResetModulator() when starting a run,
 * while the loop is stopped. Priming rather than zeroing is not a refinement:
 * from zero state a 234 Hz section presents Vout climbing from 0 V for about
 * 10 ms, and the anti-windup clamp lets the integrator chase it.
 *
 * Briefly masks the ADC DMA interrupt, which owns the filter state - so it must
 * not be called from that interrupt, and it delays one conversion by a few
 * hundred nanoseconds if one lands while it runs. */
void  ADC_PrimeFilters(biquad_corner_t corner);

/* Changes the feedback filter's corner while everything is running, and does
 * nothing at all if it is already the one in force - so it is cheap to call from
 * a periodic housekeeping task, which is what the operator's register does.
 *
 * BUMP-FREE. Each section is re-primed from its own current output, so the value
 * the loop reads is continuous across the change; what alters is how quickly it
 * moves from there. Without that, swapping coefficients under a state scaled for
 * the old ones puts a step into the feedback of a live control loop.
 *
 * Masks the ADC DMA interrupt for the few hundred nanoseconds it takes, for the
 * same reason ADC_PrimeFilters() does, and must not be called from it. */
void  ADC_SetFilterCorner(biquad_corner_t corner);

/* The corner in force, for republishing to the operator. */
biquad_corner_t ADC_FilterCorner(void);



#endif /* ADC_H_ */
