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

#include <math.h>

static uint16_t HRTIM1_Period_Value = 0xFFFF;
static uint16_t HRTIM1_Center_Value = 0x7FFF;

void PWM_Init(void)
{
  HRTIM1_Period_Value = hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].PERxR; // Get the period value of Timer A
  HRTIM1_Center_Value = HRTIM1_Period_Value / 2; // Set the center value to half of the period
}

void PWM_Start(void)
{
  HAL_HRTIM_WaveformOutputStart(&hhrtim, HRTIM_OUTPUT_TA1);       // Start the output TA1
  HAL_HRTIM_WaveformOutputStart(&hhrtim, HRTIM_OUTPUT_TA2);       // Start the output TA2
  HAL_HRTIM_WaveformCounterStart(&hhrtim, HRTIM_TIMERID_TIMER_A); // Start the counter of Timer A operating in waveform mode
}

void PWM1_SetDutyCycle(float dutyCycle)
{
  dutyCycle = fmaxf(0.05f, fminf(dutyCycle, 0.95f));

  // Compare value derived from the duty cycle (0.0-1.0), halved because it is
  // applied symmetrically around the center value (center-aligned PWM)
  uint32_t compareValue = (uint32_t)(HRTIM1_Period_Value * dutyCycle / 2.0f);

  // Set new compare values for Timer A outputs 1 and 2
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP1xR = HRTIM1_Center_Value - compareValue;
  hhrtim.Instance->sTimerxRegs[HRTIM_TIMERINDEX_TIMER_A].CMP2xR = HRTIM1_Center_Value + compareValue;
}
