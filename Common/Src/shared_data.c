/*
 * shared_data.c
 *
 * Single definition of the cross-core shared register block. Compiled by both
 * the CM7 and CM4 projects; each build places its own SHARED instance in the
 * ".shared_data" section, which both linker scripts map to the same physical
 * shared SRAM. See shared_data.h for the concurrency rationale and rules.
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "shared_data.h"

#include <string.h>

/* The one and only instance, in the shared-memory section. NOLOAD in the linker
 * script, so it is not zeroed by startup - shared_data_init() must clear it. */
volatile shared_data_t SHARED __attribute__( ( section( ".shared_data" ), aligned( 32 ) ) );

void shared_data_init(void)
{
    memset((void *)&SHARED, 0, sizeof(SHARED));
}
