/*
 * adc_store.c
 *
 * Single definition of the shared AXI block of the ADC store (ping-pong and
 * control area). Compiled by both cores; both linker scripts place the
 * ".adc_store" section at ADC_STORE_AXI_BASE. See adc_store.h.
 */

#include "adc_store.h"

#include <string.h>

/* NOLOAD: not zeroed by startup; CM4 clears it at boot (adc_store_clear), CM7 starts it. */
volatile adc_store_axi_t ADC_STORE __attribute__((section(".adc_store"), aligned(32)));

void adc_store_clear(void)
{
    memset((void *)&ADC_STORE, 0, sizeof(ADC_STORE));
}
