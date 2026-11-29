/*
 * timebase_config.h
 *
 * The PWM / ADC / regulation timing chain: its defaults, its limits, and the
 * hardware constants they are derived from.
 *
 * Deliberately free of every HAL and RTOS dependency - it includes nothing at
 * all. That is what lets the pure timing modules (timebase.h, duty_modulator.h)
 * and the host test harness compile against the SAME constants the firmware
 * uses, instead of a copy that can drift. application_config.h includes this,
 * so both cores keep seeing these names exactly as before.
 *
 * Created: 20/8/2026
 *  Author: Sofian.jafar
 */

#ifndef TIMEBASE_CONFIG_H_
#define TIMEBASE_CONFIG_H_

/* ---------------------------------------------------------------------------
 * The timing chain, from the CPU clock down to the control loop:
 *
 *   count clock = HRTIM_KERNEL_CLOCK_HZ / 2^p     p = clock divider power
 *   F_PWM       = count clock / period counts     the buck switching rate
 *   F_ADC       = F_PWM / N                       N = ADC divider
 *   F_REG       = F_ADC / M                       M = regulation divider
 *
 * At the defaults below: 480 MHz / 2000 = 240.000 kHz switching, 240 kHz / 32 =
 * 7.500 kHz sampling, 7.5 kHz / 4 = 1.875 kHz loop.
 *
 * The four defaults are the ONE definition of those values. CM4 seeds its
 * datastream parameters from them (dsInitializeParameters) and CM7 falls back
 * to them when a parameter is out of range, so the runtime defaults and the
 * compile-time fallbacks cannot drift apart. At runtime the operator sets the
 * parameters, CM4 publishes them in SHARED, and CM7 applies them once at boot
 * (HRTIM_ApplyBootConfig) and publishes the ACHIEVED frequencies back.
 *
 * The two PWM knobs are independent: the CLOCK DIVIDER POWER sets how coarse
 * the counter ticks are (and therefore how low a frequency is still reachable
 * within the 16-bit period register), while the PERIOD COUNTS sets the
 * frequency.
 * ---------------------------------------------------------------------------*/

/* HRTIM kernel clock, Hz. RCC_HRTIM1CLK_CPUCLK => the CPU clock (see hrtim.c).
 */
#define HRTIM_KERNEL_CLOCK_HZ 480000000u

/* Clock divider power p: the count clock is HRTIM_KERNEL_CLOCK_HZ / 2^p.
 *
 * Stored in hardware as CKPSC = 5 + p, which is the whole point of expressing
 * it this way: CKPSC 0..4 select the x32..x2 DLL-multiplied clocks, and the
 * STM32H7 HRTIM has no DLL - it has no DLLCR register at all - so those
 * settings do not exist on this part. As an exponent starting at DIV1, an unset
 * or zeroed parameter lands on the correct setting instead of a reserved one,
 * and the reserved settings are not merely rejected but unreachable.
 *
 * See
 * docs/adr/0001-express-the-hrtim-time-base-in-divider-settings-that-exist.md
 * for why the previous configuration used CKPSC = 0 and why that is reversed.
 */
#ifndef PWM_CLOCK_DIVIDER_POWER_DEFAULT
#define PWM_CLOCK_DIVIDER_POWER_DEFAULT 0u
#endif
#define PWM_CLOCK_DIVIDER_POWER_MAX 2u

/* CKPSC value corresponding to clock divider power 0. CKPSC = 5 + p. */
#define HRTIM_CKPSC_DIV1 5u

/* Period counts: the HRTIM Timer A period register, in count-clock ticks. This
 * is the direct frequency knob - 480 MHz / 2000 = 240.000 kHz exactly - and,
 * because every count is now a real tick, it is also the number of duty steps
 * the converter has. One duty quantum is 1/2000 = 0.05%, i.e. 2.5 mV at the 5 V
 * DC link. The duty modulator makes the ACHIEVED resolution finer than that;
 * see duty_modulator.h. */
#ifndef PWM_PERIOD_COUNTS_DEFAULT
#define PWM_PERIOD_COUNTS_DEFAULT 2000u
#endif

/* ADC divider N: the AD7606C converts once every N PWM periods. A plain
 * integer, not an exponent - the division is done by HRTIM Timer B's own period
 * register (N x Timer A's), not by its clock divider, so it is not restricted
 * to powers of two. The upper bound is what fits Timer B's 16-bit period
 * register once the divider-step search has had its say; see timebase.h. */
#ifndef ADC_FREQ_DIVIDER_DEFAULT
#define ADC_FREQ_DIVIDER_DEFAULT 5u
#endif
#ifndef ADC_FREQ_DIVIDER_MAX
#define ADC_FREQ_DIVIDER_MAX 128u
#endif

/* Regulation divider M: the voltage loop runs once every M ADC samples. The
 * upper bound is a sanity limit, not a hardware one - at M = 65535 the loop
 * would run at 0.1 Hz. */
#ifndef REGULATION_DIVIDER_DEFAULT
#define REGULATION_DIVIDER_DEFAULT 4u
#endif
#ifndef REGULATION_DIVIDER_MAX
#define REGULATION_DIVIDER_MAX 65535u
#endif

/* Hard duty-cycle limits, applied to every individual switching pulse and
 * independent of (and on top of) the regulator's own limits. They also bound
 * how short the period may be - see timebase_period_counts_min(). */
#ifndef PWM_DUTY_MIN
#define PWM_DUTY_MIN ((float)0.05)
#endif
#ifndef PWM_DUTY_MAX
#define PWM_DUTY_MAX ((float)0.95)
#endif

/* AD7606C convert-start pulse width, nanoseconds. Specified in time rather than
 * counts because the CONVST timer's count clock varies with the number of
 * divider steps the derivation picks for it. The AD7606C needs tens of ns; 1 us
 * is comfortable and still a small fraction of the shortest sensible F_ADC
 * period. */
#ifndef CONVST_PULSE_NS
#define CONVST_PULSE_NS 1000u
#endif

/* Nominal buck PWM frequency, Hz. Compile-time fallback only - the actual F_PWM
 * is set at boot from SHARED and published in SHARED.pwm_frequency. Used to
 * derive the control-loop sample period Ts = M * N / F_PWM before the boot
 * config has landed. */
#define PWM_FREQUENCY_HZ_DEFAULT                                               \
  ((float)HRTIM_KERNEL_CLOCK_HZ /                                              \
   (float)(1u << PWM_CLOCK_DIVIDER_POWER_DEFAULT) /                            \
   (float)PWM_PERIOD_COUNTS_DEFAULT)

#endif /* TIMEBASE_CONFIG_H_ */
