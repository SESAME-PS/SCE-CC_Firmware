/*
 * isr_profile.c
 *
 * DWT-based cycle instrumentation for the CM7 fast path. See isr_profile.h for
 * what the four recorded quantities mean and why they differ.
 *
 * Created: 24/8/2026
 *  Author: Sofian.jafar
 */

#include "isr_profile.h"

#if (ENABLE_ISR_PROFILING == 1)

#include <string.h>

volatile isr_profile_stat_t g_prof_modulator;
volatile isr_profile_stat_t g_prof_mod_latency;
volatile isr_profile_stat_t g_prof_dma1_s0;
volatile isr_profile_stat_t g_prof_sample_publish;
volatile isr_profile_stat_t g_prof_adc_filter;
volatile isr_profile_stat_t g_prof_regulator;
volatile isr_profile_stat_t g_prof_exti1;
volatile isr_profile_stat_t g_prof_dma1_s1;

volatile uint32_t g_prof_modulator_cycles = 0u;
volatile uint32_t g_prof_idle_count       = 0u;
volatile uint32_t g_prof_idle_rate        = 0u;
uint32_t          g_prof_dwt_ok           = 0u;
uint32_t          g_prof_overhead_cycles  = 0u;

/* Every statistic, for the operations that have to touch all of them. Keeping
 * this next to the definitions above is what stops it going stale: a new stat
 * added without a line here would never be cleared by isr_profile_reset(). */
static volatile isr_profile_stat_t * const m_all_stats[] = {
    &g_prof_modulator,
    &g_prof_mod_latency,
    &g_prof_dma1_s0,
    &g_prof_sample_publish,
    &g_prof_adc_filter,
    &g_prof_regulator,
    &g_prof_exti1,
    &g_prof_dma1_s1,
};
#define ISR_PROFILE_STAT_COUNT  (sizeof(m_all_stats) / sizeof(m_all_stats[0]))

/* DWT Lock Access Register. Not declared by every CMSIS version's DWT_Type, so
 * it is reached through its architectural offset rather than a struct field. */
#define DWT_LAR_ADDR    (*(volatile uint32_t *)(DWT_BASE + 0xFB0UL))
#define DWT_LAR_UNLOCK  0xC5ACCE55UL

/* Cortex-M7 exception entry plus exit, in cycles, for a handler that takes no
 * FPU state. The modulator is deliberately integer-only (see duty_modulator.h),
 * so lazy FP stacking never triggers on it and this is the whole cost.
 *
 * A starting estimate only, and a low one - the measured entry latency alone is
 * 33.88. See g_prof_overhead_cycles in isr_profile.h for how to correct it from
 * the debugger. */
#define ISR_PROFILE_EXCEPTION_CYCLES_ESTIMATE   22u

/* Number of calibration iterations. The minimum over the run is taken, so this
 * only has to be long enough to catch one uninterrupted pass. */
#define ISR_PROFILE_CALIBRATION_ITERATIONS      64u

void isr_profile_reset(void)
{
    for (uint32_t i = 0u; i < ISR_PROFILE_STAT_COUNT; i++)
    {
        memset((void *)m_all_stats[i], 0, sizeof(isr_profile_stat_t));
    }

    g_prof_modulator_cycles = 0u;
    g_prof_idle_count       = 0u;
    g_prof_idle_rate        = 0u;
}

void isr_profile_idle_latch(void)
{
    static uint32_t previous = 0u;

    uint32_t now      = g_prof_idle_count;
    g_prof_idle_rate  = now - previous;   /* wrap-safe */
    previous          = now;
}

void isr_profile_init(void)
{
    /* Enabling the counter. TRCENA is necessary but on Cortex-M7 it is not
     * always sufficient with no debugger attached - the DWT block can still be
     * locked - hence the LAR write. Writing LAR is harmless where the register
     * is not implemented. */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT_LAR_ADDR      = DWT_LAR_UNLOCK;
    DWT->CYCCNT       = 0u;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;

    /* Prove it actually runs before anything depends on it. Without this a
     * locked DWT silently reports zero for every statistic, which is
     * indistinguishable from an instrumentation bug and costs rig time. */
    uint32_t a = DWT->CYCCNT;
    uint32_t b = DWT->CYCCNT;
    g_prof_dwt_ok = (b != a) ? 1u : 0u;

    if (!g_prof_dwt_ok)
    {
        g_prof_overhead_cycles = 0u;
        isr_profile_reset();
        return;
    }

    /* Measure what the modulator's own bracket costs, by running it around an
     * empty body. The minimum is the uncontended figure; anything longer means
     * something interrupted the pass.
     *
     * This runs before PWM_Start() enables the modulator interrupt, so nothing
     * on the fast path is live yet. */
    uint32_t bracket_min = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < ISR_PROFILE_CALIBRATION_ITERATIONS; i++)
    {
        uint32_t outer = DWT->CYCCNT;
        uint32_t t0    = isr_profile_mod_begin();
        isr_profile_mod_end(t0, 0u);
        uint32_t cost  = DWT->CYCCNT - outer;

        if (cost < bracket_min)
        {
            bracket_min = cost;
        }
    }

    /* What g_prof_modulator_cycles fails to account for per invocation: the
     * bracket that sits outside its own span, plus exception entry and exit. */
    g_prof_overhead_cycles = bracket_min + ISR_PROFILE_EXCEPTION_CYCLES_ESTIMATE;

    /* The calibration loop just wrote 64 fake modulator invocations into the
     * statistics. Clear them so the first real reading is the first real
     * interrupt. */
    isr_profile_reset();
}

#endif /* ENABLE_ISR_PROFILING */
