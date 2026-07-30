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

  // Compare value derived from the duty cycle (0.0-1.0), halved because it is
  // applied symmetrically around the center value (center-aligned PWM)
  uint32_t compareValue = (uint32_t)(HRTIM1_Period_Value * dutyCycle / 2.0f);

  // Set new compare values for Timer A outputs 1 and 2. Timer A's compare
  // registers are preloaded (HRTIM_ApplyBootConfig sets PREEN + TRSTU), so these
  // two writes go to the shadow registers and transfer together on the next
  // counter roll-over. That makes the pair atomic and the duty change aligned to
  // a period boundary, so this may be called at any point in the PWM period.
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP1xR = HRTIM1_Center_Value - compareValue;
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP2xR = HRTIM1_Center_Value + compareValue;
}
