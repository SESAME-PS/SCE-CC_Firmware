/*
 * timebase.h
 *
 * Turns the operator's timing parameters - clock divider power, period counts,
 * ADC divider, regulation divider - into the HRTIM register values for both
 * timers and the frequencies those registers actually achieve.
 *
 * All of the arithmetic, validation and fallback logic for the timing chain
 * lives here. hrtim.c is an adapter: it calls timebase_derive(), programs the
 * registers with what comes back, and publishes the frequencies. Nothing in this
 * module touches hardware or the HAL, so it compiles on a host and its behaviour
 * can be measured rather than argued about - see
 * Documents_Tools/timebase_test/.
 *
 * TWO TIMERS, ONE TIME BASE
 *   Timer A carries the buck PWM. Timer B carries the AD7606C CONVST pulse, and
 *   its period is N x Timer A's, so it rolls over once every N PWM periods. Both
 *   counters start in a single register write and their period ends coincide
 *   EXACTLY - that is what keeps CONVST phase-locked to the switching edges
 *   rather than merely close to them, and it is why the ADC divider lives on
 *   Timer B's period register rather than on its clock divider.
 *
 *   When N x period will not fit Timer B's 16-bit period register, Timer B takes
 *   additional clock divider steps - it counts coarser than Timer A - and its
 *   period register is shifted down to match. The exact-coincidence property
 *   survives only while the shift is exact, so a shift that would leave a
 *   remainder is not used.
 *
 * Created: 20/8/2026
 *  Author: Sofian.jafar
 */

#ifndef TIMEBASE_H_
#define TIMEBASE_H_

#include <stdint.h>

#include "timebase_config.h"

/* Largest value the HRTIM period registers accept. 0xFFFF and 0x0000 are
 * forbidden; RM0433 gives the maximum as 0xFFFD. */
#define TIMEBASE_PERIOD_COUNTS_MAX      0xFFFDu

/* Which of the requested values could not be applied. Zero means the request was
 * applied exactly as asked. A non-zero value is not a failure to boot: the
 * offending input has been replaced by its compile-time default and the
 * configuration that came back is usable, which is what keeps a bad stored
 * parameter from stopping the controller. The achieved frequencies published
 * after configuration are how an operator sees what actually took. */
#define TIMEBASE_REJECT_NONE                0x00u
#define TIMEBASE_REJECT_CLOCK_DIVIDER_POWER 0x01u
#define TIMEBASE_REJECT_PERIOD_COUNTS       0x02u
#define TIMEBASE_REJECT_ADC_DIVIDER         0x04u
#define TIMEBASE_REJECT_REGULATION_DIVIDER  0x08u
/* The CONVST timer's period could not be made to fit its 16-bit register at any
 * available number of divider steps, or the CONVST pulse would not fit inside
 * it. Unlike the flags above this one is a property of the COMBINATION, so the
 * whole request falls back to the defaults rather than one field. */
#define TIMEBASE_REJECT_CONVST_FIT          0x10u

/* What the operator asked for. Field meanings are the four terms in
 * timebase_config.h's timing chain. */
typedef struct
{
    uint32_t clock_divider_power;   /* p, count clock = kernel / 2^p */
    uint32_t period_counts;         /* Timer A period, count-clock ticks */
    uint32_t adc_divider;           /* N, PWM periods per conversion */
    uint32_t regulation_divider;    /* M, ADC samples per loop iteration */
} timebase_request_t;

/* What the hardware will actually do. */
typedef struct
{
    /* The request as accepted - identical to the request unless `rejected` is
     * non-zero, in which case the offending fields hold their defaults. */
    uint32_t clock_divider_power;
    uint32_t period_counts;
    uint32_t adc_divider;
    uint32_t regulation_divider;

    /* HRTIM register values. */
    uint32_t pwm_ckpsc;             /* Timer A CKPSC[2:0] */
    uint32_t pwm_period;            /* Timer A PERxR */
    uint32_t convst_ckpsc;          /* Timer B CKPSC[2:0] */
    uint32_t convst_period;         /* Timer B PERxR = N x pwm_period / 2^steps */
    uint32_t convst_compare;        /* Timer B CMP1xR, the CONVST high time */
    uint32_t convst_divider_steps;  /* clock divider steps Timer B took beyond p */

    /* Smallest legal Timer A compare register value at this clock divider power.
     * The duty command has to stay far enough inside the period to honour it. */
    uint32_t compare_min;

    /* Achieved, not requested. */
    float pwm_frequency;            /* Hz */
    float adc_frequency;            /* Hz */
    float regulation_frequency;     /* Hz */

    uint32_t rejected;              /* TIMEBASE_REJECT_* bitmask */
} timebase_t;

/* Derives `out` from `request`, applying the validation and fallback rules.
 * Always produces a usable configuration: an input that cannot be honoured is
 * replaced by its default and reported in out->rejected. */
void timebase_derive(const timebase_request_t *request, timebase_t *out);

/* Smallest legal compare and period register value at clock divider power `p`,
 * in count-clock ticks. RM0433 states the limit as a number of kernel-clock
 * periods - 3 at CKPSC 5, 2 at CKPSC 6, 1 at CKPSC 7 - and this returns those
 * numbers as register values, which is the conservative reading of the two
 * available. Values of `p` above PWM_CLOCK_DIVIDER_POWER_MAX return the tightest
 * bound rather than reading off the end. */
uint32_t timebase_compare_min(uint32_t clock_divider_power);

/* Shortest period counts in which the duty clamp can still be honoured at clock
 * divider power `p`. Below this the smallest compare PWM_SetDutyCommand() can
 * emit drops under timebase_compare_min(). */
uint32_t timebase_period_counts_min(uint32_t clock_divider_power);

#endif /* TIMEBASE_H_ */
