/*
 * adc_store_cm7.h
 *
 * CM7 side of the ADC store: copies each full ping-pong half into the SDRAM
 * ring with MDMA and writes the slot header. Layout: Common/header/adc_store.h.
 * Spec: Documents_Tools/specs/Done/adc_sdram_storage/adc_sdram_storage.md
 */

#ifndef ADC_STORE_CM7_H_
#define ADC_STORE_CM7_H_

#include <stdint.h>

/* Initialise the control area and MDMA. Call once, before ADC streaming starts. */
void adc_store_start(void);

/* From the ADC ISR when ping-pong half `half` (0/1) has just been filled.
 * Starts its copy, or drops it if a copy is still running or the store is
 * frozen. Never waits. */
void adc_store_half_complete(uint32_t half);

#endif /* ADC_STORE_CM7_H_ */
