# Anti-alias the feedback at the ADC rate instead of averaging at the loop rate

Status: implemented
On-rig procedure: `docs/procedures/feedback-anti-alias-hardware-verification.md`
Branch: regulator/loop-tuning
Depends on: `streaming-filter-module.md` — the module must exist and be tested first
Decision record: `docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md`

## Problem Statement

The voltage loop is paying 1.0 millisecond of group delay for 20 dB of alias
rejection, and it can have 36 dB for the same delay.

The filter on the loop's feedback is an anti-alias filter. The output LC
resonates at 12.7 kHz with a Q of about 12, the ADC samples at 7.5 kHz, and the
loop decimates that by four to 1.875 kHz. Whatever survives the filter at the
resonance arrives inside the band the loop regulates, and the loop chases it as
if it were real. Today that filter is a 16-sample boxcar, computed inside
`read_ADC()` over the shared ADC ring, twice per loop iteration.

The boxcar's cost is phase, and phase is what this loop has least of. One
millisecond of group delay is about 36° at a 100 Hz crossover — a large fraction
of the margin budget, and the number the current PI gains were chosen around.

Three things are wrong with the arrangement beyond its efficiency.

**The alias arithmetic that justifies it is wrong.** `regulator.c` states the
12.7 kHz resonance "folds to ~1450 Hz" at the 1875 Hz loop rate. 1450 Hz is above
the 937.5 Hz loop Nyquist and therefore cannot be an alias frequency. The
resonance folds to 2300 Hz in the 7.5 kHz stream and then to **425 Hz** at the
loop rate. The conclusion the comment draws is correct and in fact understated —
the disturbance lands nearer the crossover than the comment claims — but the
number is one somebody will eventually try to reason from.

**Its headline rejection is luck.** The −33.6 dB the comment records at 12.7 kHz
is a sinc null the nominal resonance happens to sit in. The comment says as much —
"sinc, so it is lumpy" — without drawing the consequence. Swept across the range
a real 4.7 µH / 33.5 µF filter can occupy at ±20% per part, 10.6 to 15.9 kHz, the
boxcar's median rejection is −24.0 dB, and the honest worst-case figure over every
band that folds into the control band is −20.1 dB. The design is sized against a
number it will not hold once a real capacitor is fitted.

**It is in the wrong place.** The averaging runs at the loop rate, inside
`read_ADC()`, re-walking sixteen rows of the shared ring on every call. That is
roughly 250 cycles inside a 1,093-cycle `Regulator_Update()`, spent recomputing a
result that could have been accumulated as the samples arrived. It also means the
filter's length is a caller's argument rather than a property of the measurement,
so two callers could disagree about what "the measurement" is.

## Solution

Move the filtering to the samples, where the samples are.

Every ADC channel gets a second-order Butterworth section, stepped once per
sample in the ADC DMA-complete interrupt, with its corner at `F_ADC/32`. The
filtered values are published to their own array. `read_ADC()` stops averaging
and becomes a read of the published value with the existing calibration applied.
The boxcar and its length parameter go away, and the corrected alias arithmetic
is recorded where the old comment was.

The corner is chosen so the loop's phase budget does not move. At the default
dividers `F_ADC/32` is 234.4 Hz and lags 36.3° at 100 Hz, against the boxcar's
36.0° — the entire benefit is taken as rejection, which goes from −20.1 dB to
−35.9 dB worst-case and from −33.2 dB to −46.6 dB at the nominal resonance. The
gains are not touched, so the change is verifiable as an improvement in
disturbance rejection against loop dynamics that should look the same on a scope.

Whether to spend some of that 15.8 dB back as crossover is a separate decision
with its own measurements, and it is deliberately not made here.

## User Stories

### Rejecting the disturbance

1. As a control engineer, I want the output resonance attenuated before the loop
   decimates its measurement, so that it does not arrive in the control band as a
   disturbance the loop chases.
2. As a control engineer, I want the rejection to hold across the component
   tolerance the output filter is actually built to, so that it is a property of
   the design rather than of one nominal resonance.
3. As a control engineer, I want the feedback filter's phase lag at the crossover
   to be unchanged by this work, so that the improvement can be attributed to
   rejection rather than confounded with a change in loop dynamics.
4. As a control engineer, I want the filter's in-band droop at the crossover
   stated, so that the small gain change it does introduce is known rather than
   discovered during tuning.
5. As a control engineer, I want the phase the new filter makes available recorded
   but not spent, so that retuning is a deliberate decision made against
   measurements rather than a side effect of this change.

### A measurement that means one thing

6. As a firmware developer, I want the filtered measurement to be a property of
   the ADC module rather than an argument the caller passes, so that two callers
   cannot disagree about what the measurement is.
7. As a firmware developer, I want the raw sample ring left exactly as it is, so
   that the datastream, the console and CM4's own reads are unaffected by a change
   to the control loop's feedback.
8. As a commissioning engineer, I want to be able to see both the raw and the
   filtered value for a channel, so that the filter's effect is observable rather
   than inferred.
9. As a firmware developer, I want the filtering applied to raw counts and the
   calibration applied afterwards, so that a gain or offset change published by
   CM4 cannot step the filter's state.

### Starting and stopping cleanly

10. As a machine operator, I want enabling the regulator to start the loop on a
    measurement of what the output is actually doing, so that the first iterations
    do not act on a filter that is still filling up.
11. As a control engineer, I want the filter primed rather than zeroed when
    regulation starts, so that the integrator is not wound against an output that
    only appears to be at zero volts.
12. As a firmware developer, I want the filter state reset alongside the existing
    controller and modulator resets, so that there is one place where "starting a
    run" is defined.

### Cost and headroom

13. As a firmware developer, I want the added cost in the ADC interrupt measured
    on the rig rather than predicted, so that future work on this core can be
    planned against a real number.
14. As a firmware developer, I want the cost removed from the control-loop
    iteration measured too, so that the net effect on the fast path is known in
    both directions.
15. As a firmware developer, I want the decision to filter every channel rather
    than only the two the loop uses supported by the measured difference, so that
    it can be revisited against evidence.

### Not being misled later

16. As a control engineer, I want the corrected alias arithmetic recorded where
    the incorrect version was, so that the wrong number does not survive the code
    that motivated it.
17. As a control engineer, I want the frequencies at which no digital filter can
    help documented, so that a resonance landing in one of them is diagnosed
    rather than blamed on the filter.
18. As a commissioning engineer, I want a written on-rig procedure for confirming
    the improvement, so that the host results can be checked against hardware.

## Implementation Decisions

### Where the filter runs and what it filters

- One section per channel, for all `ADC_CHANNELS`, stepped once per sample inside
  `ADC_DMA_RX_Complete_Callback()`. Filtering all eight costs 131 instructions and
  filtering only the regulator's two costs about 33; against a 588-cycle handler
  and a 64,000-cycle deadline neither is material, and a per-channel enable would
  add a branch to the interrupt and a configuration surface for no measurable
  saving. The measured figures are recorded so this can be revisited.
- The filter consumes **raw sign-extended counts**, the same values written into
  `ADC_buff`, and the gain and offset calibration stays where it is, applied on
  read. Filtering calibrated volts would let a gain change published by CM4 step
  the filter's state, which is a transient injected into the feedback by a
  housekeeping write.
- The step happens after the raw row is published, not before. The raw ring's
  publication is already bracketed and profiled as `g_prof_sample_publish` and
  its ordering guarantees to CM4 should not have new work interleaved into them.

### Publishing the result

- Filtered values go to a **separate CM7-local array**, not back into `ADC_buff`.
  CM4 reads that ring for the datastream and the console and `copy_ADC_sample()`
  forwards it verbatim; the loop changing its own feedback filter must not change
  what the operator's instrumentation shows.
- The filtered array is written and read entirely inside `DMA1_Stream0_IRQHandler`
  — `Regulator_OnAdcSample()` and therefore `Regulator_Update()` are dispatched
  from it — so there is no cross-context access, no `volatile`, and no barrier.
  This is worth stating in a comment precisely because the neighbouring code is
  full of both, for reasons that do not apply here.
- If a filtered channel is later wanted on CM4, it is published into `SHARED` as
  ordinary single-32-bit-store fields, the same as `vin_measured` and
  `vout_measured` already are. That is not done in this spec.

### `read_ADC()`

- CM7's `read_ADC()` loses its `average_samples` parameter and becomes a read of
  the filtered value for a channel with the existing scaling and calibration
  applied, including the unity-gain fallback for the uncalibrated boot window,
  which is load-bearing and stays exactly as it is.
- A separate accessor returns the newest raw count for a channel, so the raw value
  remains reachable from CM7 for diagnostics without going through the ring
  arithmetic by hand.
- CM4 has its own `read_ADC()` with its own averaging over the shared ring. It is
  a different function in a different project and is not touched. This is one of
  the places where the two cores genuinely do have same-named functions doing
  different jobs, and it stays that way.

### The regulator

- `REGULATOR_ADC_AVERAGE_SAMPLES` and its rationale comment go. In their place,
  a comment recording what the filter now is, the corrected fold arithmetic
  (12.7 kHz → 2300 Hz at F_ADC → 425 Hz at F_LOOP), the phase it costs at the
  crossover, and the fact that the phase budget is deliberately unchanged from the
  boxcar it replaced.
- `Regulator_Enable()` primes the filter, alongside `controller_reset()` and
  `PWM_ResetModulator()`, using the newest raw sample for each channel. Priming
  rather than zeroing is not a refinement: from zero state the section presents
  Vout climbing from 0 V for roughly 10 ms, and the anti-windup clamp will let the
  integrator chase it.
- Gains are not changed. `REGULATOR_KP` and `REGULATOR_KI`, and CM4's matching
  seeds in `dsInitializeParameters()`, stay as they are.
- The corner is selected in firmware from the table entry that pairs with the
  regulation divider under the `F_ADC/(8M)` rule, defaulting to `F_ADC/32` at the
  default M of 4. It is not an operator parameter in this spec.

### Profiling

- The filter step is bracketed as its own profiled site inside
  `DMA1_Stream0_IRQHandler`, following the existing nesting convention where
  `g_prof_sample_publish` and `g_prof_regulator` sit inside `g_prof_dma1_s0` and
  are documented as not to be added to it.
- Because the boxcar leaves `Regulator_Update()` at the same time, the before and
  after figures for `g_prof_regulator` are part of the result, not incidental.
  The expectation is that `g_prof_dma1_s0`'s mean is roughly unchanged: about 130
  instructions arrive on every sample and about 250 cycles leave one sample in
  four.

### Sequencing

- The filter module lands first, tested, called by nobody — that is the previous
  spec, and its checkpoint is a build with no behavioural change at all.
- Then this change, in one step: the interrupt-side filtering, the `read_ADC()`
  change, the boxcar removal, the prime on enable and the profiling bracket. These
  are not separable; a half-applied version has two definitions of the feedback.
- Then the on-rig procedure, and only then any conversation about spending the
  phase.

## Testing Decisions

### What the host harness already covers

The filter module's own harness, specified in `streaming-filter-module.md`, is
where the response, the stability, the priming exactness and the boxcar
comparison are proven. That harness produces the table in ADR 0003 and fails if
it does not reproduce it. This spec does not re-test the filter; it tests the
wiring.

### What this change adds to the harness

- A model of the full measurement chain — ADC sampling at F_ADC, the per-sample
  section, decimation by M — driven with a synthesised resonance at a swept
  frequency, reporting what reaches the loop. The same model run with the boxcar
  in place of the section, so the improvement is produced by one code path from
  two configurations rather than by two code paths.
- The chain model run across the reachable `ADC_FREQ_DIVIDER` and
  `REGULATION_DIVIDER` combinations, checking that the `F_ADC/(8M)` selection rule
  holds the phase at the crossover roughly constant and that the fold-in rejection
  never falls below the boxcar's at any reachable setting. ADR 0003 tabulates the
  expected values; the harness is what keeps that table honest.
- A priming check at the chain level: a filter primed from a steady raw count
  produces a first loop iteration whose error is the same as the boxcar would have
  produced from a full ring, so enabling the regulator does not step the
  integrator.

### What only hardware can answer

A written procedure in `docs/procedures/`, following
`duty-resolution-hardware-verification.md`, covering:

- The profiling figures, with `ENABLE_ISR_PROFILING` on and a Release build, for
  `g_prof_dma1_s0`, `g_prof_sample_publish` and `g_prof_regulator` before and
  after, plus the idle-counter cross-check that perturbs nothing.
- The step response of the loop before and after, confirming the phase budget did
  not move — this is the claim the whole "gains unchanged" framing rests on, and
  it is the one most worth disproving.
- The actual resonance of the assembled output filter, measured rather than
  assumed. Everything in ADR 0003 is sized against 12.7 kHz and Q ≈ 12, and both
  are estimates. If the measured resonance is near 15.0 kHz, this spec's premise
  needs revisiting before its results are believed.
- The residual at 425 Hz in the loop's own telemetry — `SHARED.error` and
  `SHARED.vout_measured` — under a load step, before and after. This is the
  disturbance the change exists to remove, and it is the one measurement that
  demonstrates the point directly.

## Out of Scope

- **Retuning the loop.** The 22° of phase margin the biquad makes available at
  equal rejection is real and deliberately unspent. Spending it means moving the
  crossover, which means new gains on both cores and a fresh stability argument
  against a measured plant. That is its own work and it should start from the rig
  measurements this spec produces.
- Any change to the controller's structure, its anti-windup, or the setpoint
  generator.
- Any change to CM4: no new parameter, no register-map change, no change to CM4's
  own `read_ADC()` or to what the datastream shows.
- Publishing filtered channels into shared memory. The loop's two are already
  published as `vin_measured` and `vout_measured` and those now carry the filtered
  values by construction; the other six stay CM7-local.
- ~~Making the corner operator-selectable. The table has five entries and firmware
  picks one; exposing that choice is a parameter-map change and should wait until
  there is a reason to make it.~~

  **Done subsequently, at the user's request, and no longer out of scope.** The
  corner is selectable through the `FEEDBACK_FILTER_DIVIDER` register, with 0
  keeping the `F_ADC/(8M)` rule this spec was written around, and the table was
  widened from five entries to fifteen so the choice is a half-octave grid rather
  than octaves. `FEEDBACK_FILTER_FREQUENCY` reports what was applied. See
  ADR 0003 and part 5 of the hardware procedure.
- Enabling the AD7606C's oversampling and `ad7606_init()`. Worth doing for SNR,
  and ADR 0003 records why it is not the anti-alias answer.
- An analog pole at the ADC input. This is the only fix for the fold blind spots
  and it is a hardware change.
- Changing F_PWM, F_ADC or F_LOOP. They are held constant so the change is
  attributable.

## Further Notes

### The phase budget being unchanged is the whole verification strategy

It would have been easy to pick a wider corner, take the 22°, and present one
change that improves rejection *and* crossover. It would also have been
unfalsifiable on a rig: two things moved, and any disappointing result could be
attributed to either. Holding the phase where the boxcar left it means the step
response should look the same afterwards, and if it does not, something is wrong
with the change rather than with the tuning. That is worth more than the 22°,
which is not going anywhere.

### There are frequencies where none of this helps

240 kHz is exactly 32·F_ADC, so the switching ripple aliases to DC by
construction; what that DC offset is depends on where CONVST falls within the
switching period, not on any filter. 15.0 kHz is exactly 2·F_ADC, so a resonance
landing there also aliases to DC. The band around it where rejection is worse than
20 dB is about 1460 Hz wide for the biquad and 860 Hz for the boxcar — the biquad
is better everywhere except at being close to the fold, where both are useless.

The nominal resonance is 12.7 kHz and the tolerance band reaches 15.9 kHz, so this
is not hypothetical, and it is why measuring the assembled filter's actual
resonance is in the hardware procedure rather than left as an assumption.

### Two figures everything rests on are estimates

The resonance at 12.7 kHz and its Q of about 12 are the same estimates ADR 0002
flagged as the least well known numbers in this design. The margin between the
biquad and the boxcar — 15.8 dB — is wide enough that no plausible error in either
reverses the ordering. Whether *either* is sufficient is a different question, and
only the rig answers it.

### The 250 cycles this frees are not the point

Removing the boxcar takes roughly 250 cycles out of a 1,093-cycle
`Regulator_Update()` on a core that is 94% idle. That is not a reason to do
anything. It is recorded because the net effect on the fast path should be stated
honestly in both directions, and because a future reader comparing profiling runs
across this change deserves to know that work moved rather than appeared.
