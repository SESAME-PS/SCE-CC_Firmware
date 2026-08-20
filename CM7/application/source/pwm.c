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

  // Leave the compare registers holding the narrowest legal pulse rather than
  // the placeholder values MX_HRTIM_Init() wrote. Nothing switches on them until
  // PWM_EnableOutputs(), but if anything ever does, it should be a duty this
  // firmware chose.
  PWM1_SetDutyCycle(PWM_DUTY_MIN);
}

void PWM_Start(void)
{
  // Start the ADC CONVST output (TB2/PA8) ONLY. The buck outputs stay inactive
  // until the regulator enables them - see PWM_EnableOutputs(). Sampling has to
  // run first so the loop has fresh measurements the moment it starts.
  HAL_HRTIM_WaveformOutputStart(&hhrtim, HRTIM_OUTPUT_TB2);
  // Start Timer A (PWM) and Timer B (CONVST) counters in a single register write
  // so they start on the same cycle and stay phase-locked (Timer B's period is an
  // exact N x multiple of Timer A's - see timebase.h).
  HAL_HRTIM_WaveformCounterStart(&hhrtim, HRTIM_TIMERID_TIMER_A | HRTIM_TIMERID_TIMER_B);
}

void PWM_EnableOutputs(void)
{
  // Timer A keeps counting whether or not its outputs are enabled, so the duty
  // last commanded is already in the active compare registers by now - the
  // preload transfers on every roll-over, one PWM period after the write.
  HAL_HRTIM_WaveformOutputStart(&hhrtim, HRTIM_OUTPUT_TA1 | HRTIM_OUTPUT_TA2);
}

void PWM_DisableOutputs(void)
{
  // Both outputs go to their inactive level, which turns both switches off and
  // leaves the phase node floating. Timer A keeps running, so CONVST stays
  // phase-locked and the ADC keeps sampling with the power stage quiet.
  HAL_HRTIM_WaveformOutputStop(&hhrtim, HRTIM_OUTPUT_TA1 | HRTIM_OUTPUT_TA2);
}

void PWM1_SetDutyCycle(float dutyCycle)
{
  // Limits shared with timebase_config.h, where they also bound the shortest
  // legal PWM period (timebase_period_counts_min).
  dutyCycle = fmaxf(PWM_DUTY_MIN, fminf(dutyCycle, PWM_DUTY_MAX));

  // Total on-time in count-clock ticks. Every count is a real tick now, so this
  // is a plain rounding to the nearest tick - rounding to nearest rather than
  // truncating halves the mean duty error.
  uint32_t width = (uint32_t)((float)HRTIM1_Period_Value * dutyCycle + 0.5f);

  // Rounding to NEAREST above can land half a tick outside the duty clamp. Only
  // the ceiling is re-applied, and the asymmetry is deliberate:
  //
  //   MAX is hard. Over-shooting it is the direction that puts extra energy into
  //   the power stage, so the on-time is truncated and the achieved duty is
  //   guaranteed <= PWM_DUTY_MAX (up to one tick below it at worst).
  //
  //   MIN is honoured to within half a tick. Forcing it exactly is not worth it:
  //   PWM_DUTY_MIN is a float32 fractionally ABOVE 0.05, so rounding the floor up
  //   costs a whole extra tick for no benefit. The things the floor actually
  //   protects - a compare above the register minimum and a non-degenerate pulse -
  //   are guaranteed by timebase_period_counts_min() instead, and rounding down
  //   can only make the pulse narrower, which relaxes both.
  uint32_t width_max = (uint32_t)((float)HRTIM1_Period_Value * PWM_DUTY_MAX);
  if (width > width_max) { width = width_max; }

  // Split the on-time either side of the centre.
  //
  // Splitting as (floor, ceil) of half the width - rather than forcing both
  // halves equal - is what buys the last bit of duty resolution. Equal halves can
  // only ever produce EVEN widths, so the duty quantum would be two ticks;
  // allowing the two sides to differ by one tick makes odd widths reachable too,
  // halving the quantum to one tick in the period.
  //
  // The cost is that odd widths sit off-centre by half a tick - about 1 ns in a
  // 4.17 us period. That is deliberate, and far cheaper than moving only one
  // edge: a true single-edge scheme would walk the switching transition towards
  // the period boundary, which is where Timer B fires the ADC CONVST precisely
  // because it is the quiet zone (see hrtim.c).
  uint32_t before = width / 2u;
  uint32_t after  = width - before;

  // Set new compare values for Timer A outputs 1 and 2. Timer A's compare
  // registers are preloaded (HRTIM_ApplyBootConfig sets PREEN + TRSTU), so these
  // two writes go to the shadow registers and transfer together on the next
  // counter roll-over. That makes the pair atomic and the duty change aligned to
  // a period boundary, so this may be called at any point in the PWM period.
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP1xR = HRTIM1_Center_Value - before;
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP2xR = HRTIM1_Center_Value + after;
}
