/*
 * isr_profile.h
 *
 * Cycle-accurate timing instrumentation for the CM7 fast path, built on the
 * Cortex-M7 DWT cycle counter.
 *
 * The whole module is behind ENABLE_ISR_PROFILING (application_config.h). With
 * the switch at 0 every macro below expands to nothing, no statistics are
 * defined, and the module contributes neither code nor data - so a Release build
 * with profiling off is byte-identical to one built without this file.
 *
 * Readout is the CubeIDE live-expression view. Nothing here reaches shared
 * memory or the datastream register map, which is why the accumulators are
 * allowed to be 64-bit: the 32-bit-only rule in shared_data.h applies to the
 * CM4/CM7 shared block, not to CM7-local statistics.
 *
 * ---------------------------------------------------------------------------
 * The four quantities, which are NOT interchangeable
 *
 *   self time     cycles the handler body actually burns. This is the CPU
 *                 budget number. Fields last/max/sum.
 *   elapsed time  entry to exit including being preempted. This is the deadline
 *                 number. Fields elapsed_last/elapsed_max.
 *   interference  cycles the 240 kHz modulator stole from this handler while it
 *                 ran. elapsed - self, and the reason the two differ.
 *   entry latency hardware event to first instruction. DWT cannot see this - it
 *                 only starts counting once already inside the handler. Measured
 *                 for the modulator from the HRTIM counter instead; see below.
 *
 * For the modulator itself (NVIC priority 0, nothing preempts it) self equals
 * elapsed and interference is always zero.
 * ---------------------------------------------------------------------------
 *
 * Created: 24/8/2026
 *  Author: Sofian.jafar
 */

#ifndef ISR_PROFILE_H_
#define ISR_PROFILE_H_

#include "application_config.h"

/* Instrumented sites. One stat slot each. */
typedef enum {
    ISR_PROFILE_MODULATOR = 0,  /* HRTIM1_TIMA_IRQHandler body, 240 kHz, prio 0 */
    ISR_PROFILE_MOD_LATENCY,    /* modulator exception entry latency, from CNTxR */
    ISR_PROFILE_DMA1_S0,        /* DMA1_Stream0_IRQHandler, ADC complete, prio 1 */
    ISR_PROFILE_HSEM_WAIT,      /* the spin on HSEM_ADC inside the above         */
    ISR_PROFILE_REGULATOR,      /* Regulator_Update(), every M-th ADC sample     */
    ISR_PROFILE_EXTI1,          /* EXTI1_IRQHandler, ADC BUSY, prio 1            */
    ISR_PROFILE_DMA1_S1,        /* DMA1_Stream1_IRQHandler, SPI2 TX, prio 1      */
    ISR_PROFILE_COUNT
} isr_profile_id_t;

typedef struct {
    uint32_t count;             /* invocations                                  */
    uint32_t last;              /* SELF cycles, most recent                     */
    uint32_t max;               /* SELF cycles, worst case since boot           */
    uint64_t sum;               /* SELF cycles, running total; mean = sum/count */
    uint32_t elapsed_last;      /* elapsed cycles incl. preemption, most recent */
    uint32_t elapsed_max;       /* elapsed cycles incl. preemption, worst case  */
    uint32_t interference;      /* modulator cycles stolen, most recent run     */
    uint32_t interference_max;  /* modulator cycles stolen, worst case          */
    uint32_t preempts_max;      /* worst-case modulator preemptions in one run  */
} isr_profile_stat_t;

#if (ENABLE_ISR_PROFILING == 1)

/* The statistics. Volatile because several slots are written by one interrupt
 * and read by another: the modulator's count doubles as the preemption counter
 * for every lower-priority site. */
extern volatile isr_profile_stat_t g_isr_profile[ISR_PROFILE_COUNT];

/* Running total of modulator SELF cycles. Wraps every ~9 s at 480 MHz; only
 * ever used as an unsigned difference, which is wrap-safe - the same argument
 * as m_periods_serviced in pwm.c. */
extern volatile uint32_t g_modulator_cycles_total;

/* Non-zero once DWT->CYCCNT has been proven to actually increment. CHECK THIS
 * FIRST: TRCENA alone does not always start the counter on Cortex-M7, and a
 * dead counter makes every statistic read zero, which looks exactly like a
 * firmware bug. */
extern uint32_t g_isr_profile_dwt_ok;

/* Cycles a modulator invocation costs that g_modulator_cycles_total does NOT
 * account for: exception entry, the CNTxR and CYCCNT reads that bracket the
 * body, the statistics update afterwards, and exception exit. Used to correct
 * the interference figure for every preempted site.
 *
 * This is an ESTIMATE until measured. Derive the real value on the rig from the
 * idle counter, which sees the complete cost including exception entry:
 *
 *   total_per_invocation = (idle_baseline - idle_with_modulator)
 *                          / idle_baseline * 480e6 / 240e3
 *   g_isr_profile_overhead_cycles = total_per_invocation
 *                                   - g_isr_profile[ISR_PROFILE_MODULATOR] mean
 *
 * Writable at runtime so it can be corrected from the debugger without a
 * rebuild; every subsequent self-time then uses the corrected value. */
extern uint32_t g_isr_profile_overhead_cycles;

/* Free-running main-loop counter and its latched per-second rate. Total CPU
 * utilisation with ZERO instrumentation inside any interrupt:
 *
 *   utilisation = 1 - (g_idle_rate / idle_baseline)
 *
 * where idle_baseline is captured with the regulator disabled and the modulator
 * interrupt not yet enabled. This is the cross-check: if the per-site DWT
 * numbers do not sum to what this reports, one of them is wrong. */
extern volatile uint32_t g_idle_loop_count;
extern volatile uint32_t g_idle_rate;

/* Enables DWT->CYCCNT, proves it runs, and measures the bracket overhead.
 * Call once from main(), before the modulator interrupt is enabled. */
void isr_profile_init(void);

/* Zeroes every statistic. The max fields are since-boot otherwise. */
void isr_profile_reset(void);

/* Latches g_idle_rate from g_idle_loop_count. Call at exactly 1 Hz from the
 * main loop, so the latched value reads directly as loops per second. */
void isr_profile_idle_latch(void);

/* --- the brackets ------------------------------------------------------- */

typedef struct {
    uint32_t t0;   /* CYCCNT at entry                        */
    uint32_t m0;   /* modulator cycle total at entry         */
    uint32_t n0;   /* modulator invocation count at entry    */
} isr_profile_scope_t;

/* The modulator's own bracket. Deliberately cheaper than the general one: it
 * cannot be preempted, so it takes no interference snapshots. */
__STATIC_FORCEINLINE uint32_t isr_profile_mod_begin(void)
{
    __asm volatile ("" ::: "memory");
    return DWT->CYCCNT;
}

__STATIC_FORCEINLINE void isr_profile_mod_end(uint32_t t0, uint32_t latency)
{
    __asm volatile ("" ::: "memory");
    uint32_t cycles = DWT->CYCCNT - t0;

    volatile isr_profile_stat_t *p = &g_isr_profile[ISR_PROFILE_MODULATOR];
    p->count++;
    p->last         = cycles;
    p->elapsed_last = cycles;              /* nothing preempts priority 0 */
    p->sum         += cycles;
    if (cycles > p->max)         { p->max         = cycles; }
    if (cycles > p->elapsed_max) { p->elapsed_max = cycles; }

    /* Published for the preempted sites below. Must be updated AFTER p->count,
     * so a lower-priority handler that samples between the two sees a
     * preemption it has not yet been charged for rather than the reverse. */
    g_modulator_cycles_total += cycles;

    volatile isr_profile_stat_t *q = &g_isr_profile[ISR_PROFILE_MOD_LATENCY];
    q->count++;
    q->last  = latency;
    q->sum  += latency;
    if (latency > q->max) { q->max = latency; }
}

/* The general bracket, for anything the modulator can preempt. */
__STATIC_FORCEINLINE void isr_profile_begin(isr_profile_scope_t *s)
{
    __asm volatile ("" ::: "memory");
    s->t0 = DWT->CYCCNT;
    s->m0 = g_modulator_cycles_total;
    s->n0 = g_isr_profile[ISR_PROFILE_MODULATOR].count;
}

__STATIC_FORCEINLINE void isr_profile_end(const isr_profile_scope_t *s, isr_profile_id_t id)
{
    __asm volatile ("" ::: "memory");
    uint32_t elapsed = DWT->CYCCNT - s->t0;

    /* All three deltas are unsigned differences of single aligned 32-bit words:
     * each read is atomic and each subtraction is wrap-safe. */
    uint32_t stolen   = g_modulator_cycles_total - s->m0;
    uint32_t preempts = g_isr_profile[ISR_PROFILE_MODULATOR].count - s->n0;

    /* The measured interference under-counts, because g_modulator_cycles_total
     * only spans the modulator's instrumented body - not its exception entry,
     * exit, or its own bracket. Charge those back at one overhead constant per
     * preemption. */
    uint32_t charged = stolen + (preempts * g_isr_profile_overhead_cycles);
    uint32_t self    = (elapsed > charged) ? (elapsed - charged) : 0u;

    volatile isr_profile_stat_t *p = &g_isr_profile[id];
    p->count++;
    p->last         = self;
    p->elapsed_last = elapsed;
    p->interference = charged;
    p->sum         += self;
    if (self     > p->max)              { p->max              = self;     }
    if (elapsed  > p->elapsed_max)      { p->elapsed_max      = elapsed;  }
    if (charged  > p->interference_max) { p->interference_max = charged;  }
    if (preempts > p->preempts_max)     { p->preempts_max     = preempts; }
}

#define ISR_PROFILE_SCOPE(name)         isr_profile_scope_t name; isr_profile_begin(&(name))
#define ISR_PROFILE_SCOPE_END(name, id) isr_profile_end(&(name), (id))
#define ISR_PROFILE_IDLE_TICK()         (g_idle_loop_count++)
#define ISR_PROFILE_IDLE_LATCH()        isr_profile_idle_latch()

#else  /* ENABLE_ISR_PROFILING == 0 : everything compiles away */

#define ISR_PROFILE_SCOPE(name)         ((void)0)
#define ISR_PROFILE_SCOPE_END(name, id) ((void)0)
#define ISR_PROFILE_IDLE_TICK()         ((void)0)
#define ISR_PROFILE_IDLE_LATCH()        ((void)0)

__STATIC_FORCEINLINE uint32_t isr_profile_mod_begin(void) { return 0u; }
__STATIC_FORCEINLINE void isr_profile_mod_end(uint32_t t0, uint32_t latency)
{
    (void)t0; (void)latency;
}

__STATIC_FORCEINLINE void isr_profile_init(void)  { }
__STATIC_FORCEINLINE void isr_profile_reset(void) { }

#endif /* ENABLE_ISR_PROFILING */

#endif /* ISR_PROFILE_H_ */
