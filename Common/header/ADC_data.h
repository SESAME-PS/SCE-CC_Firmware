/*
 * ADC_data.h
 *
 * Single source of truth for the ADC sample buffer that is shared between the
 * CM7 and CM4 cores. CM7 samples the AD7606 and writes ADC_buff / buff_index;
 * CM4 reads them back. Both cores must agree on the exact type, size, order and
 * alignment of these objects, so the definition lives here and is included by
 * both projects instead of being duplicated (and drifting) in each ADC.c.
 *
 * IMPORTANT - this header *defines* (allocates) the objects, it does not merely
 * declare them:
 *   - Include it in exactly ONE translation unit per project (each project's
 *     ADC.c). Including it in a second .c file of the same project would create
 *     a second, separate copy (the objects are `static`) and break the sharing
 *     within that project.
 *   - The objects live in the ".adc_data" linker section. This header fixes
 *     their layout *within* that section; the section's physical base address
 *     is set independently by each project's linker script (the RAM_ADC region).
 *     For the cores to actually share the buffer, both RAM_ADC regions must map
 *     to the same physical SRAM.
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#ifndef ADC_DATA_H_
#define ADC_DATA_H_

#include <stdint.h>
#include "application_config.h"   /* ADC_BUFFER_LENGTH, ADC_CHANNELS */

/* Current write index into ADC_buff. Given its own 32-byte-aligned slot so the
 * two cores agree on its placement and it never shares a cache line with the
 * sample data below. */
static volatile uint16_t buff_index
    __attribute__( ( section( ".adc_data" ), aligned( 32 ) ) ) = 0;

/* Ring buffer of ADC samples, written by CM7 and read by CM4. */
static volatile int32_t ADC_buff[ADC_BUFFER_LENGTH][ADC_CHANNELS]
    __attribute__( ( section( ".adc_data" ), aligned( 32 ) ) );

#endif /* ADC_DATA_H_ */
