/*
 * shared_data.c
 *
 * Single definition of the cross-core shared register block. Compiled by both
 * the CM7 and CM4 projects; each build places its own SHARED instance in the
 * ".shared_data" section, which both linker scripts place at the same address
 * (SHARED_DATA_BASE, AXI SRAM). See shared_data.h for the concurrency rationale and rules.
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "shared_data.h"

#include <string.h>

/* Data Memory Barrier: forces every memory write before it to become visible to
 * the other core before any write after it. Without it, the other core could see
 * our "ready" flag set while the earlier field writes are not visible yet, and
 * read stale data. It only orders accesses - it does not flush or stall. The
 * "memory" clobber stops the compiler reordering across it too.
 *
 * Inlined here rather than via a CMSIS header so this Common translation unit
 * stays free of core-specific includes (compiled by both the CM7 and CM4
 * projects). "0xF" selects a full-system (SY) barrier. */
#define SHARED_DMB()  __asm volatile ("dmb 0xF" ::: "memory")

/* The one and only instance, in the shared-memory section. NOLOAD in the linker
 * script, so it is not zeroed by startup - shared_data_init() must clear it. */
volatile shared_data_t SHARED __attribute__( ( section( ".shared_data" ), aligned( 32 ) ) );

void shared_data_init(void)
{
    /* Zero every register, including init_status (NOLOAD => undefined at
     * power-on). This clears any stale ready flag left by a previous run, so the
     * block reads as all-zero and NOT ready until shared_data_publish_ready(). */
    memset((void *)&SHARED, 0, sizeof(SHARED));
}

void shared_data_publish_ready(void)
{
    /* Order first: every store the initializer made before this point (the
     * zeroing plus any boot-time values) must be globally visible BEFORE the
     * ready flag, so the peer core can never observe "ready" together with a
     * stale or half-written field. */
    SHARED_DMB();

    /* Publish: the peer core spins on this until it reads the magic. */
    SHARED.init_status = SHARED_DATA_READY_MAGIC;
    SHARED_DMB();
}

uint32_t shared_data_is_ready(void)
{
    if (SHARED.init_status == SHARED_DATA_READY_MAGIC)
    {
        /* Order this readiness observation before any later SHARED reads so the
         * caller cannot hoist a field load ahead of the ready check. */
        SHARED_DMB();
        return 1u;
    }
    return 0u;
}
