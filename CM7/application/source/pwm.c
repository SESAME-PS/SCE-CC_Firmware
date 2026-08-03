/*
 * pwm.c
 *
 * Application-level control of the HRTIM PWM output (Timer A, channels TA1/TA2).
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "pwm.h"
#include "hrtim.h"
#include "application_config.h"

#include <math.h>

static uint16_t HRTIM1_Period_Value = PWM_PERIOD_COUNTS_DEFAULT;
static uint16_t HRTIM1_Center_Value = PWM_PERIOD_COUNTS_DEFAULT / 2u;

void PWM_Init(void)
{
  // Take the period from the HRTIM module rather than reading PERxR back.
  // HRTIM_ApplyBootConfig() runs before this and enables the compare preload
  // (PREEN), after which a read of PERxR returns the shadow register rather than
  // the active one - so a read-back here could silently scale every duty cycle.
  HRTIM1_Period_Value = (uint16_t)HRTIM_GetPeriodTicks();
  HRTIM1_Center_Value = HRTIM1_Period_Value / 2u; // center-aligned: pulse straddles the midpoint
}

void PWM_Start(void)
{
  // Start the PWM outputs (TA1/TA2) and the ADC CONVST output (TB2/PA8) together.
  HAL_HRTIM_WaveformOutputStart(&hhrtim, HRTIM_OUTPUT_TA1 | HRTIM_OUTPUT_TA2 | HRTIM_OUTPUT_TB2);
  // Start Timer A (PWM) and Timer B (CONVST) counters in a single register write
  // so they start on the same cycle and stay phase-locked (Timer B period is an
  // exact N x multiple of Timer A's - see hrtim.c).
  HAL_HRTIM_WaveformCounterStart(&hhrtim, HRTIM_TIMERID_TIMER_A | HRTIM_TIMERID_TIMER_B);
}

void PWM1_SetDutyCycle(float dutyCycle)
{
  // Limits shared with application_config.h, where they also bound the shortest
  // legal PWM period (HRTIM_PERIOD_COUNTS_MIN).
  dutyCycle = fmaxf(PWM_DUTY_MIN, fminf(dutyCycle, PWM_DUTY_MAX));

  // Total on-time in count-clock ticks, snapped to the grid the compare registers
  // actually resolve (PWM_COMPARE_GRANULARITY - the fine bits are inert on this
  // part). Rounding to nearest rather than truncating halves the mean duty error.
  uint32_t width = (uint32_t)((HRTIM1_Period_Value * dutyCycle
                               / (float)PWM_COMPARE_GRANULARITY) + 0.5f)
                   * PWM_COMPARE_GRANULARITY;

  // Rounding to NEAREST above can land half a grid step outside the duty clamp -
  // 0.025% of the period at the default, but 0.3% at the shortest legal period.
  // Only the ceiling is re-applied here, and the asymmetry is deliberate:
  //
  //   MAX is hard. Over-shooting it is the direction that puts extra energy into
  //   the power stage, so the grid multiple is truncated and the achieved duty is
  //   guaranteed <= PWM_DUTY_MAX (up to one grid step below it at worst).
  //
  //   MIN is honoured to within half a grid step. Forcing it exactly is not worth
  //   it: PWM_DUTY_MIN is a float32 fractionally ABOVE 0.05, so rounding the floor
  //   up costs a whole extra grid step at the default period for no benefit. The
  //   things the floor actually protects - a compare above HRTIM_COMPARE_MIN and a
  //   non-degenerate pulse - are guaranteed by HRTIM_PERIOD_COUNTS_MIN instead, and
  //   rounding down can only make the pulse narrower, which relaxes both.
  uint32_t width_max = ((uint32_t)(HRTIM1_Period_Value * PWM_DUTY_MAX)
                        / PWM_COMPARE_GRANULARITY) * PWM_COMPARE_GRANULARITY;
  if (width > width_max) { width = width_max; }

  // Split the on-time either side of the centre. Both halves must land on the
  // grid independently, or the hardware truncates them and the width we get is
  // not the width we computed.
  //
  // Splitting as (floor, ceil) of half the width - rather than forcing both
  // halves equal - is what buys the extra bit of duty resolution. Equal halves
  // can only ever produce EVEN multiples of the grid, so the duty quantum would
  // be 2 * PWM_COMPARE_GRANULARITY; allowing the two sides to differ by one grid
  // step makes odd multiples reachable too, halving the quantum to
  // PWM_COMPARE_GRANULARITY / period.
  //
  // The cost is that odd widths sit off-centre by half a grid step - 16 ticks,
  // about 1 ns in a 4.17 us period. That is deliberate, and far cheaper than
  // moving only one edge: a true single-edge scheme would walk the switching
  // transition towards the period boundary, which is where Timer B fires the ADC
  // CONVST precisely because it is the quiet zone (see hrtim.c).
  uint32_t half_grids  = (width / PWM_COMPARE_GRANULARITY) / 2u;
  uint32_t before      = half_grids * PWM_COMPARE_GRANULARITY;
  uint32_t after       = width - before;

  // The centre itself has to be on the grid for the two sums below to stay on it.
  uint32_t centre = (HRTIM1_Center_Value / PWM_COMPARE_GRANULARITY)
                    * PWM_COMPARE_GRANULARITY;

  // Set new compare values for Timer A outputs 1 and 2. Timer A's compare
  // registers are preloaded (HRTIM_ApplyBootConfig sets PREEN + TRSTU), so these
  // two writes go to the shadow registers and transfer together on the next
  // counter roll-over. That makes the pair atomic and the duty change aligned to
  // a period boundary, so this may be called at any point in the PWM period.
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP1xR = centre - before;
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP2xR = centre + after;
}
