# Sub-count PWM duty resolution via a duty modulator

Status: ready-for-agent
Branch: regulator/loop-tuning

## Problem Statement

An operator sets an output voltage and the converter will not hold it. The output
wanders slowly around the setpoint instead of settling on it, and no amount of PI
tuning removes the wander, because the cause is not in the tuning.

The smallest change the buck can make to its output is one duty quantum, which is
2.5 mV at the 5 V DC link. The ADC that measures the output resolves 76.3 uV. The
actuator's smallest step is therefore about 33 times coarser than the measurement.
There is no reachable duty that zeroes the error, so the integrator cannot settle -
it is forced to hunt between two adjacent applied duties, and it does so at
control-loop speed, which puts the resulting wander squarely inside the band the
loop is supposed to regulate.

Underneath this sits a second problem that hides the first. The PWM time base is
configured with a clock divider value that does not exist on this part. The
configuration claims a period of 64000 counts, which reads as 64000 duty steps, and
a comment asserts the setting is deliberate. In reality the low five bits of every
compare value are inert, so the converter has 2000 usable duty steps, not 64000.
Anyone reasoning about duty resolution from the configuration is reasoning from a
number that is wrong by a factor of 32, and the one place that records this - a
comment - actively instructs the reader not to change it.

## Solution

Two changes, in that order.

First, express the time base in the terms the hardware actually implements. The
clock divider parameter becomes a small exponent whose zero value selects the
correct setting, so an unset or zeroed parameter lands on the right answer instead
of a reserved one. The period counts value becomes the true number of duty steps.
The ADC divider moves off the clock divider - where it was constrained to powers of
two and was about to become unusable - and onto the CONVST timer's own period, where
it becomes any integer. None of this changes what the converter does: the switching
frequency, the sample rate and the achievable duties are all identical afterwards.
It only makes the configuration describe them honestly.

Second, add a duty modulator. The voltage loop keeps commanding a duty as a real
number. Rather than rounding that number and discarding the remainder, the modulator
carries the remainder forward and varies the applied duty from one PWM period to the
next so that their average equals the commanded duty. The rounding error does not
disappear - it is moved, deliberately, to frequencies far above the output filter's
corner, where the filter removes it.

From the operator's point of view the commanded duty stops being a staircase and
becomes continuous, the integrator can settle, and the output holds its setpoint
instead of wandering. From the control engineer's point of view the actuator stops
being the accuracy floor.

## User Stories

### Holding a setpoint

1. As a machine operator, I want the output voltage to settle on the setpoint rather
   than wander around it, so that the beam conditions I set are the conditions I get.
2. As a machine operator, I want the smallest commandable change in output to be
   below what the instrumentation can resolve, so that setpoint resolution is never
   the thing limiting me.
3. As a control engineer, I want the actuator's quantization to stop being the
   dominant error term, so that when I tune the loop I am tuning against real
   dynamics rather than against a staircase.
4. As a control engineer, I want the residual quantization error placed at
   frequencies the output filter attenuates, so that improving DC accuracy does not
   cost me output ripple in the control band.
5. As a control engineer, I want the modulator to sit outside the control loop and
   behind the existing duty-setting interface, so that the regulator, its gains and
   its tuning are untouched by this change.
6. As a machine operator, I want the improvement to hold across the whole duty range
   rather than only near mid-scale, so that behaviour does not change as the DC link
   or the setpoint moves.

### Trusting the configuration

7. As a firmware developer, I want the period counts value to equal the number of
   duty steps the converter actually has, so that I can reason about resolution from
   the configuration without measuring the hardware.
8. As a firmware developer, I want the clock divider parameter to only be able to
   express settings the part implements, so that a reserved value cannot be
   configured at all.
9. As a commissioning engineer, I want a zeroed or never-configured clock divider
   parameter to select the correct setting, so that an uninitialised parameter block
   is safe rather than dangerous.
10. As a firmware developer, I want the compare and period bounds to match the values
    the reference manual states for this part, so that the limits protecting the
    power stage are real limits rather than inherited ones.
11. As a firmware developer, I want the assertion that the reserved divider setting is
    deliberate to be removed and replaced by a recorded decision explaining the
    reversal, so that nobody restores it.
12. As a control engineer, I want the ADC divider expressed as the plain number of PWM
    periods per conversion, so that it means what it says and is not restricted to
    powers of two by a constraint that no longer exists.
13. As a commissioning engineer, I want the achieved switching, sample and loop
    frequencies published back after configuration, so that I can see what was applied
    rather than what was asked for.
14. As a commissioning engineer, I want an out-of-range configuration to fall back to
    known-good defaults and boot, so that a bad stored parameter cannot leave the
    controller unable to start.

### Protecting the power stage

15. As a machine operator, I want the duty limits to bound every individual switching
    pulse rather than only their average, so that the protection they provide is a
    guarantee rather than a statistical one.
16. As a control engineer, I want the amount of duty range held back for the modulator
    to be derived from the modulator's own excursion bound, so that the reservation is
    provably sufficient rather than a guessed margin.
17. As a machine operator, I want the buck outputs to stay inactive until the regulator
    is enabled, so that the power stage is never switching under a duty nobody chose.
18. As a machine operator, I want disabling the regulator to actually stop the power
    stage, so that "off" means off rather than "frozen at the last duty".
19. As a commissioning engineer, I want the ADC sampling to run before the buck
    outputs are enabled, so that the loop has fresh measurements the moment it starts.
20. As a control engineer, I want the modulator to be stable by construction with no
    saturation or overload case, so that there is no operating point at which it can
    misbehave.
21. As a control engineer, I want the modulator's state reset when the regulator is
    enabled, so that a restart does not inherit residue from the previous run.

### Knowing it is working

22. As a commissioning engineer, I want a count of modulator underruns published, so
    that a modulator silently failing to keep up is visible rather than showing up as
    unexplained resolution loss.
23. As a firmware developer, I want the modulator to be the highest-priority interrupt,
    so that the control loop cannot starve it.
24. As a control engineer, I want to know the actuation delay the modulator adds and
    that it is fixed rather than variable, so that I can account for it in the loop's
    phase budget.
25. As a firmware developer, I want the CPU cost of the modulator stated as a measured
    figure, so that future work on this core can be planned against a real number.

### Verification and documentation

26. As a firmware developer, I want the modulator and the time-base derivation
    compiled and exercised on a host, so that their behaviour can be measured rather
    than argued about.
27. As a firmware developer, I want the harness to compile the same source the firmware
    compiles, so that what is tested cannot drift from what runs.
28. As a firmware developer, I want the harness to derive its expected values
    independently rather than from the module under test, so that a shared mistake
    cannot pass.
29. As a firmware developer, I want the harness to exit non-zero on any failure, so
    that it works as a regression gate.
30. As a firmware developer, I want the harness to build variants with different
    compile-time parameters, so that the module's configurability is under test and
    not just its defaults.
31. As a control engineer, I want the harness to report the achieved resolution, the
    added ripple and where in the spectrum it lands, so that the claimed improvement
    is quantified.
32. As a commissioning engineer, I want a written on-rig procedure for confirming the
    improvement, so that the host results can be checked against real hardware.
33. As a firmware developer, I want the time-base change to be verifiable as producing
    no behavioural change at all, so that a mistake in it is caught before the
    modulator is layered on top.
34. As a firmware developer, I want the hard-to-reverse decisions recorded with their
    rejected alternatives, so that they are not relitigated or accidentally undone.
35. As a team member without a checkout, I want the resolution and cost analysis in a
    shareable form, so that I can read the outcome without building the firmware.

## Implementation Decisions

### Time base

- The clock divider parameter becomes an exponent in the range 0 to 2, mapped onto the
  three clock divider settings the part implements. Zero selects the undivided count
  clock, which is the correct setting for every realistic switching frequency here.
  The reserved settings become unreachable rather than merely rejected.
- The parameter keeps its position and type in the parameter list, so parameter indices
  over the datastream are unchanged. It is renamed to reflect the new meaning.
- The period counts default is restated so that the switching frequency is unchanged.
  Because the previous configuration's low compare bits were inert, this is a
  re-expression and not a behavioural change - the count clock, switching frequency,
  sample rate and set of achievable duties are all identical before and after.
- The compare grid is removed entirely. Every count is now a real tick, so the code
  that snapped widths, the pulse centre and the upper duty bound onto a 32-tick grid
  goes away, along with the technique of splitting the on-time asymmetrically by a
  whole grid step to reach odd multiples. The one-tick asymmetric split about the
  centre survives, because odd widths still need it; its cost falls from sixteen ticks
  of centre offset to half a tick.
- Compare and period minimum and maximum bounds are corrected to the values the
  reference manual gives for the implemented divider settings. The previous minimum was
  the value appropriate to the reserved setting's scaling.
- The minimum legal period, which is derived from the compare minimum and the duty
  clamp, falls accordingly.

### ADC divider

- The ADC divider becomes a plain integer count of PWM periods per conversion, replacing
  the exponent. It keeps its position and type in the parameter list; only its meaning
  and name change. This is free to do now because parameter persistence to flash is not
  yet enabled, and would require a migration once it is.
- The division moves from the CONVST timer's clock divider onto its period register.
  The CONVST timer carries a period equal to the ADC divider times the PWM timer's
  period, optionally shifted down by additional clock divider steps when that product
  would not fit the period register. Both timers start in a single register write, and
  their period ends coincide exactly, which is what keeps CONVST phase-locked to the
  switching edges rather than merely close to them.
- The number of additional clock divider steps available to the CONVST timer is bounded
  by what is left of the divider field after the PWM timer has taken its share. The
  derivation searches for the smallest number of steps that makes the period fit, and
  reports failure by falling back to defaults.
- The reachable range of the ADC divider is 1 to 128 at the default clock divider, and
  narrows as the clock divider exponent rises.
- The CONVST pulse width is specified in nanoseconds and converted to counts using the
  CONVST timer's actual clock, because that clock now varies with the number of divider
  steps the search chose.

### Duty modulator

- The modulator is a second-order error-feedback structure with dither, running once per
  PWM period. It is unconditionally stable by construction: the residues remain in the
  unit interval by induction, so no overload case exists and no saturation logic is
  required. The recurrence, which encodes the excursion bound the clamp margin depends
  on, is:

      u  = frac + 2*e1 - e2 + dither
      y  = floor(u)
      e2 = e1
      e1 = u - y

  With frac in [0,1), e1 and e2 in [0,1), and dither in [-1/2, 1/2), u lies in
  (-3/2, 7/2) and therefore y lies in {-2,-1,0,1,2,3}. The excursion is three counts
  either side of the commanded duty.

- The modulator moves one edge only. The leading compare is fixed for the whole control
  period and the trailing compare carries the modulation. This halves the register
  traffic in the interrupt and keeps the moving edge away from the period boundary,
  which is where CONVST fires precisely because it is the quiet zone between switching
  edges. The cost is that the pulse centre wobbles by at most half a count.
- The modulator runs from the PWM timer's repetition event, configured to fire every
  period, as an interrupt rather than a DMA request. This was chosen over a DMA-fed
  pattern buffer because it gives a fixed one-period actuation latency instead of a
  variable multi-period one, consumes no DMA stream, has no refill race, and is not
  limited in resolution by a pattern length. The DMA alternative is roughly five times
  cheaper on CPU, which does not matter on a core that is otherwise idle.
- Dither is included specifically to break up idle tones. A first-order modulator with
  a constant input emits a strictly periodic pattern; at certain commanded duties that
  pattern's fundamental lands on the output filter's lightly damped resonance and is
  amplified by its Q. Second order plus dither disperses these into a noise floor and
  places it further from the resonance.
- The interrupt handler is defined in the application PWM module rather than the
  generated interrupt file, because the interrupt's enable already lives inside a
  user-code block and the code generator would not produce a handler for it.

### Duty command

- The commanded duty is clamped so that every individual applied pulse honours the duty
  limits, not merely their average. The clamp reserves the modulator's excursion bound
  at both ends, at command time rather than in the interrupt, so it costs nothing per
  period. The reserved range is three counts at each end.
- The integer part of the commanded on-time becomes the base compare values and the
  fractional part becomes the modulator's input. The residue that the previous
  implementation rounded away is now the mechanism.
- The command is handed from the control loop to the modulator through a two-slot
  ping-pong with a single index store, so the handoff is atomic without disabling
  interrupts.

### Scheduling and safety

- The modulator interrupt takes the highest preemption priority. The ADC DMA and
  ADC-busy interrupts move down one level and the SPI interrupt moves down one level
  behind them, preserving their existing relative order. This is required because the
  control loop's interrupt currently occupies the top priority and runs for a
  significant fraction of a PWM period.
- The modulator counts the periods it has serviced. The control loop checks that this
  count advanced by exactly the expected number since its last iteration and publishes
  a running underrun count. A missed period costs a fraction of a duty quantum and does
  not accumulate, but would otherwise be invisible.
- Starting the PWM starts both timers and the CONVST output only. The buck outputs are
  enabled when the regulator is enabled and disabled when it is disabled. This removes
  a boot transient that the period change would otherwise have multiplied by 32, and it
  corrects existing behaviour in which disabling the regulator left the power stage
  switching open-loop at its last duty indefinitely.
- The modulator's state is reset when the regulator is enabled, alongside the existing
  controller reset.

### Module structure

- Two new modules, both free of any hardware abstraction layer dependency, alongside the
  existing pure application modules.
  - A time-base module turning the operator's clock divider exponent, period counts, ADC
    divider and regulation divider into the register values for both timers, the CONVST
    compare, and the achieved switching, sample and loop frequencies - applying the
    validation and fallback rules, and reporting which inputs were rejected.
  - A modulator module turning the period counts and a commanded duty into the base
    compare values and the modulator input, and stepping the modulator.
- The HRTIM and PWM modules become adapters: they call these, program registers with
  what comes back, and publish the frequencies. All arithmetic, validation and fallback
  logic moves out of them.

### Sequencing

- Four changes, landed in order, with a hardware checkpoint after the first.
  1. The time-base re-expression, including the parameter renames on both cores. This is
     behaviour-neutral and is flashed and verified before anything is layered on it.
  2. Holding the buck outputs off until the regulator enables them.
  3. The modulator and its module, the interrupt, the priority restructure and the
     underrun counting.
  4. The harness, the recorded decisions and the analysis.
- The modulator module and the harness are developed together and test-first, before the
  interrupt wiring, so the excursion bound and the spectral behaviour are established
  before interrupt priorities are restructured on a live power controller.

## Testing Decisions

### What makes a good test here

A good test exercises a module through its public interface and checks a property of the
result, never an internal variable or an intermediate step. Expected values are derived
independently - in double precision, from the mathematical definition - rather than
taken from the module under test, so that a shared misunderstanding cannot pass. Where
the firmware sees a float because that is what the parameter interface carries, the test
compares against the float value, not the double that was typed.

Tests are properties over swept ranges rather than a handful of hand-picked cases. The
harness returns non-zero on any failure so it functions as a regression gate.

### Prior art

The waveform generator harness is the model and should be followed closely. It compiles
the real firmware module rather than a copy, builds several binaries so that the
module's compile-time parameters are themselves under test rather than only their
defaults, organises roughly two thousand cases into numbered check families, emits a CSV
for plotting alongside human-readable traces and ASCII plots, and requires nothing but
C99 and a libm. Its README also records the mistakes the harness itself made, which is a
convention worth continuing.

### Modules under test

Both new modules, through one harness, built to the same conventions.

The time-base module is tested for: correct register values for valid inputs; the
achieved frequencies matching an independent derivation; the divider search choosing the
smallest number of steps that fits; exhaustive rejection behaviour over the full input
space including every out-of-range and boundary value; the guarantee that a fallback
always produces a bootable configuration; the reachable ADC divider range at each clock
divider exponent; and the invariant that the CONVST timer's period end coincides exactly
with a PWM period end.

The modulator module is tested for: the excursion bound holding over the entire duty and
fractional range, exhaustively rather than statistically; the residues remaining in the
unit interval; the mean applied duty converging to the commanded duty and the rate of
that convergence against window length; monotonicity of the mean under sub-count changes
in commanded duty; every individual applied duty honouring the duty limits when the
clamp margin is applied; determinism for identical inputs; the spectral distribution of
the applied duty sequence, in particular the energy at the output filter's resonance
and within the control band; the same figures after passing the sequence through models
of the output filter and of the loop's sampling and averaging, which is what determines
what the loop actually sees; and the absence of idle tones under constant commanded
duty, checked against the first-order undithered case to demonstrate what the dither and
the second order buy.

Compile-time variants should at minimum cover the modulator order and the presence of
dither, so that the claimed benefit of each is measured rather than asserted.

### Hardware verification

A written procedure, not code. It covers what to expect at the checkpoint after the
first change - unchanged switching frequency, sample rate and duty behaviour - and, after
the modulator lands, how to confirm sub-count resolution and characterise the added
ripple on the rig.

## Out of Scope

- Any change to the voltage loop itself: gains, structure, anti-windup, the feedback
  averaging length, or the setpoint generator.
- Any change to the power stage, its component values, or its deadtime configuration.
- Enabling parameter persistence to flash. The parameter meaning changes here are free
  precisely because it is not enabled; enabling it is separate work that must then carry
  a migration.
- Adding an on-target duty sweep command to the operator interface. This was considered
  as a stronger form of hardware proof and deliberately deferred in favour of a written
  procedure.
- Changing the switching frequency, the ADC sample rate, or the loop rate. Their values
  are held constant across this work specifically so that the time-base change can be
  verified as behaviour-neutral.
- Making the clock divider exponent useful above zero. The range is implemented and
  validated, but no configuration in scope uses a divided count clock.
- Multi-phase or interleaved operation, and any use of the remaining HRTIM timers.
- Retuning the loop to exploit the improved resolution.

## Further Notes

### Two figures are estimates, not measurements

The output filter's Q is an estimate of about 12, and the source that records it notes it
is higher at light load. The added ripple attributable to the modulator scales linearly
with Q, so the figure the harness produces should be reported as a function of Q rather
than as a single number, and confirmed on the rig.

The ADC's effective noise floor after the loop's averaging determines how much of the
new resolution is usable. It has been assumed at roughly a third of an LSB and should be
measured.

### The first change rests on an inference

That the previous and new time-base configurations are behaviourally identical follows
from the reference manual's clock formula extended to the reserved setting, combined with
the earlier measurement that the fine compare bits are inert on this part. It is
consistent with the switching frequency that was measured, but it is inference about
reserved silicon rather than a documented guarantee. The checkpoint after the first
change exists to test exactly this, and it is the reason the change is sequenced first
and alone.

### A comment is being reversed

The configuration currently asserts in strong terms that the reserved divider setting is
deliberate and must not be corrected. That assertion was right about the consequence -
changing the divider alone would divide every frequency in the system by 32, because the
period has to change with it - and wrong about the conclusion. Removing it quietly is not
sufficient; the reversal needs recording with its reasoning, or it will be restored.

### The underrun counter is the honest part

The modulator degrades gracefully and invisibly. A missed period costs about 16 parts per
million of mean duty over one ADC window and does not accumulate, so nothing observable
happens until many are missed. Without the counter, a future change that lengthens a
critical section or adds interrupt work would erode the resolution this spec delivers
with no symptom to trace.
