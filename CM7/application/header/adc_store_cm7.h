/*
 * adc_store_cm7.h
 *
 * CM7 side of the ADC store: copies each full ping-pong half into the SDRAM
 * ring with MDMA. Layout: Common/header/adc_store.h.
 */

#ifndef ADC_STORE_CM7_H_
#define ADC_STORE_CM7_H_

#include <stdint.h>

/* Set up MDMA and start the store. Call once, before ADC streaming starts. */
void adc_store_start(void);

/* From the ADC ISR when ping-pong half `half` (0/1) is full: start its copy, or
 * drop it if a copy still runs, or skip it if the store is frozen. Never waits. */
void adc_store_block_full(uint32_t half);

#endif /* ADC_STORE_CM7_H_ */
