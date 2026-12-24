/*
 * pwm.c
 *
 * Application-level control of the HRTIM PWM output (Timer A, channels TA1/TA2),
 * and the duty modulator that runs on top of it.
 *
 * Created: 21/7/2026
 *  Author: Sofian.jafar
 */

#include "pwm.h"
#include "hrtim.h"
#include "application_config.h"
#include "duty_modulator.h"
#include "isr_profile.h"

#include <math.h>

#define PWM_TIMER   HRTIM_TIMERINDEX_TIMER_A

/* Exception entry latency for the modulator, without a debug pin.
 *
 * The interrupt fires on Timer A's repetition event and the repetition counter
 * is 0 (see PWM_Start), so the event coincides with the counter rolling over to
 * zero. Reading CNTxR as the FIRST statement of the handler therefore returns
 * the count-clock ticks that elapsed between the hardware event and the first
 * instruction of this firmware - the exception entry cost, which DWT->CYCCNT
 * cannot see because it only starts counting once already inside the handler.
 *
 * At the default clock divider power p = 0 (timebase_config.h) the count clock
 * is 480 MHz, identical to the core clock, so one count is exactly one core
 * cycle. At p > 0 the reading is still correct in count-clock ticks but is no
 * longer 1:1 with cycles. The value saturates at period_counts (2000 = 4.167 us
 * at the defaults), which is the entire range of interest - a latency longer
 * than one PWM period would already be showing up as a modulator underrun. */
#if (ENABLE_ISR_PROFILING == 1)
    #define PWM_PROFILE_LATENCY_READ()  (hhrtim.Instance->sTimerxRegs[PWM_TIMER].CNTxR)
#else
    #define PWM_PROFILE_LATENCY_READ()  0u
#endif

static uint32_t m_period_counts = PWM_PERIOD_COUNTS_DEFAULT;

/* N, cached at init. The underrun accounting needs it once per control-loop
 * iteration, which runs in the ADC interrupt - and reaching into the HRTIM
 * module from there would put a lazily-initialised cross-module call in the
 * control path for a value that cannot change after boot. */
static uint32_t m_adc_divider = ADC_FREQ_DIVIDER_DEFAULT;

/* ---------------------------------------------------------------------------
 * Control loop -> modulator handoff
 *
 * Two slots and one index. The control loop fills the slot the modulator is NOT
 * reading and then stores the index, which is a single aligned 32-bit write and
 * therefore the commit point: the modulator either sees the old index and the
 * old slot, or the new index and the fully-written new slot, and never a mixture.
 * No critical section, so the control loop never has to disable the interrupt
 * that is doing the actuating.
 *
 * Two slots are enough because a control iteration is 128 PWM periods apart at
 * the defaults - the writer cannot lap the reader.
 * ---------------------------------------------------------------------------*/
static duty_command_t     m_command[2];
static volatile uint32_t  m_command_index = 0u;

static duty_modulator_t   m_modulator;

/* Which command the interrupt programmed the leading compare for. The leading
 * compare only changes when the control loop publishes a new command, so this
 * saves a register write on the other 127 periods out of 128 - and, more to the
 * point, keeps the two compares consistent with each other: writing the leading
 * one from the control loop and the trailing one from the interrupt would let a
 * period start with one duty's leading edge and another duty's trailing edge. */
static uint32_t m_command_index_applied = 0xFFFFFFFFu;

/* Modulator progress, for underrun accounting. m_periods_serviced is written by
 * the modulator interrupt and read by the control loop; a single aligned 32-bit
 * word, so the read is atomic and needs no lock. The other two are touched only
 * by the control loop. */
static volatile uint32_t m_periods_serviced = 0u;
static uint32_t          m_periods_previous = 0u;
static uint32_t          m_underruns        = 0u;
static uint8_t           m_accounting_primed = 0u;
static uint32_t          m_divider_previous = 0u;

/* ---------------------------------------------------------------------------
 * Interrupt priorities
 *
 * The whole preemption ordering for the fast path, in one place. The HAL's own
 * MX_*_Init() functions set their own priorities from the .ioc, and this
 * deliberately overrides them: keeping the ordering in four generated files
 * would mean the next CubeMX regeneration silently reshuffles the control path.
 *
 *   0  modulator (HRTIM Timer A repetition)   - must never be starved; it has
 *      one PWM period to run in, and the control loop below it occupies the CPU
 *      for a significant fraction of one.
 *   1  ADC DMA complete, ADC busy             - the control loop itself
 *   2  SPI2                                   - the ADC transfer
 *
 * The relative order of the ADC and SPI interrupts is unchanged; they have both
 * moved down one level to make room at the top.
 * ---------------------------------------------------------------------------*/
#define PWM_IRQ_PRIORITY_MODULATOR   0u
#define PWM_IRQ_PRIORITY_ADC         1u
#define PWM_IRQ_PRIORITY_SPI         2u

static void PWM_ApplyInterruptPriorities(void)
{
  HAL_NVIC_SetPriority(HRTIM1_TIMA_IRQn, PWM_IRQ_PRIORITY_MODULATOR, 0);
  HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, PWM_IRQ_PRIORITY_ADC, 0);
  HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, PWM_IRQ_PRIORITY_ADC, 0);
  HAL_NVIC_SetPriority(EXTI1_IRQn, PWM_IRQ_PRIORITY_ADC, 0);
  HAL_NVIC_SetPriority(SPI2_IRQn, PWM_IRQ_PRIORITY_SPI, 0);
}

/* Programs both compares from a command directly, for use while the modulator
 * interrupt is not yet running. */
static void PWM_WriteCompares(const duty_command_t *command)
{
  hhrtim.Instance->sTimerxRegs[PWM_TIMER].CMP1xR = command->cmp_lead;
  hhrtim.Instance->sTimerxRegs[PWM_TIMER].CMP2xR = command->cmp_trail_base;
}

void PWM_Init(void)
{
  // Take the period from the HRTIM module rather than reading PERxR back.
  // HRTIM_ApplyBootConfig() runs before this and enables the compare preload
  // (PREEN), after which a read of PERxR returns the shadow register rather than
  // the active one - so a read-back here could silently scale every duty cycle.
  m_period_counts = HRTIM_GetTimebase()->period_counts;
  m_adc_divider   = HRTIM_GetTimebase()->adc_divider;

  PWM_ApplyInterruptPriorities();

  duty_modulator_reset(&m_modulator);
  m_periods_serviced  = 0u;
  m_periods_previous  = 0u;
  m_underruns         = 0u;
  m_accounting_primed = 0u;

  // Leave the compare registers holding the narrowest legal pulse rather than
  // the placeholder values MX_HRTIM_Init() wrote. Nothing switches on them until
  // PWM_EnableOutputs(), but if anything ever does, it should be a duty this
  // firmware chose. The modulator interrupt is not running yet, so the compares
  // are programmed directly here.
  duty_command_from_duty(m_period_counts, PWM_DUTY_MIN, &m_command[0]);
  m_command[1] = m_command[0];
  m_command_index = 0u;
  m_command_index_applied = 0u;
  PWM_WriteCompares(&m_command[0]);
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

  // Run the modulator from Timer A's repetition event. The repetition counter is
  // 0, so this fires once per PWM period.
  //
  // An interrupt rather than a DMA-fed pattern buffer: it costs more CPU on a
  // core that is otherwise idle, and buys a FIXED one-period actuation latency
  // instead of a variable multi-period one, no DMA stream, no refill race, and a
  // resolution that is not capped by a pattern length. See
  // docs/adr/0002-modulate-the-duty-in-an-interrupt-not-a-dma-pattern.md.
  //
  // Enabled here, in application code, rather than in the generated interrupt
  // file: the NVIC enable already lives in a user-code block in hrtim.c, and the
  // code generator produces no handler for this event.
  __HAL_HRTIM_TIMER_CLEAR_IT(&hhrtim, PWM_TIMER, HRTIM_TIM_IT_REP);
  __HAL_HRTIM_TIMER_ENABLE_IT(&hhrtim, PWM_TIMER, HRTIM_TIM_IT_REP);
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

void PWM_DisableOutputsFromIsr(void)
{
  // Not the HAL call: it does nothing if the interrupted code holds the lock.
  hhrtim.Instance->sCommonRegs.ODISR = HRTIM_OUTPUT_TA1 | HRTIM_OUTPUT_TA2;
}

void PWM_StopConvst(void)
{
  HAL_HRTIM_WaveformOutputStop(&hhrtim, HRTIM_OUTPUT_TB2);
}

void PWM_StartConvst(void)
{
  HAL_HRTIM_WaveformOutputStart(&hhrtim, HRTIM_OUTPUT_TB2);
}

void PWM_ResetModulator(void)
{
  // The modulator interrupt has been running since PWM_Start() - it does not
  // wait for the regulator - so it owns m_modulator and the period count while
  // it is enabled. Mask it rather than reset underneath it: a torn reset would
  // leave a stale residue, which is harmless for the excursion bound but means
  // the reset silently did not happen.
  //
  // Masking for the few instructions below costs at most one unmodulated PWM
  // period, and the buck outputs are still off at this point - Regulator_Enable()
  // turns them on after this returns.
  __HAL_HRTIM_TIMER_DISABLE_IT(&hhrtim, PWM_TIMER, HRTIM_TIM_IT_REP);

  duty_modulator_reset(&m_modulator);

  // Restart the underrun accounting with it. The count is per-run rather than
  // cumulative: what it is for is spotting a change that starts starving the
  // modulator, and a figure that carries across every enable/disable cycle since
  // boot makes that harder to see, not easier.
  m_periods_previous  = m_periods_serviced;
  m_underruns         = 0u;
  m_accounting_primed = 0u;
  m_divider_previous  = 0u;

  __HAL_HRTIM_TIMER_CLEAR_IT(&hhrtim, PWM_TIMER, HRTIM_TIM_IT_REP);
  __HAL_HRTIM_TIMER_ENABLE_IT(&hhrtim, PWM_TIMER, HRTIM_TIM_IT_REP);
}

uint32_t PWM_CheckModulatorProgress(uint32_t regulation_divider)
{
  uint32_t now     = m_periods_serviced;      // single atomic read
  uint32_t elapsed = now - m_periods_previous; // wrap-safe
  m_periods_previous = now;

  // Two iterations are exempt from the check, because in both the expected span
  // is genuinely not N x M and counting it would put a fabricated underrun into
  // the one number whose whole value is that it reads zero:
  //   - the first after a reset, which starts at an arbitrary point in the ADC
  //     window and so has no previous count to compare against;
  //   - the first after the operator changes M, which straddles the old value
  //     and the new one.
  uint32_t previous_divider = m_divider_previous;
  m_divider_previous = regulation_divider;

  if (!m_accounting_primed)
  {
    m_accounting_primed = 1u;
    return m_underruns;
  }
  if (regulation_divider != previous_divider)
  {
    return m_underruns;
  }

  // Otherwise one control iteration spans exactly N x M PWM periods: N per ADC
  // sample, M samples per iteration.
  uint32_t expected = m_adc_divider * regulation_divider;

  if (elapsed < expected)
  {
    m_underruns += (expected - elapsed);
  }
  return m_underruns;
}

void PWM1_SetDutyCycle(float dutyCycle)
{
  // Turn the commanded duty into the compare values and the modulator's
  // fractional input. The duty clamp - including the margin that keeps every
  // INDIVIDUAL pulse inside the limits rather than only their average - is
  // applied in here, at command time, so it costs the interrupt nothing.
  uint32_t next = 1u - m_command_index;

  duty_command_from_duty(m_period_counts, dutyCycle, &m_command[next]);

  // Publishing the index is the commit. Everything the modulator will read has
  // been written by the time this store lands.
  m_command_index = next;
}

/* ---------------------------------------------------------------------------
 * The modulator interrupt.
 *
 * Fires on Timer A's repetition event, once per PWM period, at the period
 * boundary - which is also the moment the preloaded compares transfer from the
 * shadow to the active registers. So what is written here takes effect at the
 * NEXT boundary: a fixed one-period actuation delay, 4.17 us at the default
 * switching frequency, known in advance rather than varying with when the
 * control loop happened to run.
 *
 * Defined here rather than in stm32h7xx_it.c because that file is generated and
 * the code generator produces no handler for this event.
 * ---------------------------------------------------------------------------*/
void HRTIM1_TIMA_IRQHandler(void)
{
  // Must stay the first two statements: the counter read measures how late this
  // handler started, so anything placed above it is counted as latency it did
  // not cause. Both compile away entirely when ENABLE_ISR_PROFILING is 0.
  uint32_t profile_latency = PWM_PROFILE_LATENCY_READ();
  uint32_t profile_entry   = isr_profile_mod_begin();

  hhrtim.Instance->sTimerxRegs[PWM_TIMER].TIMxICR = HRTIM_TIM_IT_REP;

  uint32_t index = m_command_index;             // single atomic read
  const duty_command_t *command = &m_command[index];

  if (index != m_command_index_applied)
  {
    m_command_index_applied = index;
    hhrtim.Instance->sTimerxRegs[PWM_TIMER].CMP1xR = command->cmp_lead;
  }

  // Only the trailing edge is modulated. That keeps the moving edge away from
  // the period boundary, which is where Timer B fires the ADC CONVST precisely
  // because it is the quiet zone between centre-aligned switching edges. The
  // cost is that the pulse centre wobbles by at most half a count.
  hhrtim.Instance->sTimerxRegs[PWM_TIMER].CMP2xR =
      duty_modulator_step(&m_modulator, command);

  m_periods_serviced++;

  // Records this invocation's self time and publishes the running cycle total
  // that every lower-priority handler subtracts to separate its own CPU cost
  // from time it merely spent preempted. See isr_profile.h.
  isr_profile_mod_end(profile_entry, profile_latency);
}
