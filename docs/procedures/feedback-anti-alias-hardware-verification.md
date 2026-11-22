# Hardware verification — the feedback anti-alias filter

The host harness (`Documents_Tools/feedback_filter_test/`) proves the arithmetic:
the coefficient table is the filter it claims to be, the module implements the
transfer function it documents, priming is exact, and every figure in
`docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md` reproduces.
What it cannot tell you is whether the hardware agrees, and it cannot tell you
the one thing the whole decision is sized against — where the assembled output
filter actually resonates.

Six parts. **Part 0 comes before everything**, and **part 1 is a checkpoint**: it measures the
premise, and if the premise is wrong the rest of the numbers are answers to the
wrong question.

## Equipment

- Oscilloscope with FFT, or a network/spectrum analyser, for part 1. Resolving a
  resonance near 12.7 kHz to better than ±500 Hz is enough.
- A load step generator, or any switched resistive load, for parts 2 and 4.
- A low-noise differential probe on the buck output.
- The datastream interface, for `V_PS_MEAS`, `PWM_DUTY` and the loop telemetry
  CM7 publishes: `SHARED.vout_measured`, `SHARED.error`, `SHARED.integrator`.
- A debugger session with the CubeIDE **Live Expressions** view for part 3.

---

## Part 0 — Break the ground loop before you measure anything

**Do this first. It costs five minutes and it invalidated two days of analysis
when it was skipped.**

A scope and the target both plugged into the same PC share a ground path through
the mains and the USB shields. That path carries current, and the resulting
common-mode voltage appears at the probe tip as a signal that is real, stable,
and entirely manufactured by the measuring set-up.

On this rig it appeared as a **38 kHz component at 130 mV p-p** on the output —
ten times the buck's own predicted switching ripple. It was chased through a full
alias analysis, produced a ticket, and turned out to be a ground loop between the
PicoScope and the Portenta through the PC. It vanished when the Portenta was
powered from a different source.

### The tests that do NOT catch this

All three of these were run, all three gave the right answer to the question
asked, and none of them touches the actual problem:

| test | what it rules out | what it does not |
|---|---|---|
| Change the scope's sample rate; does the frequency move? | scope aliasing | a ground loop — the signal is genuinely at the probe tip |
| Confirm the scope samples far above the frequency (80 MHz here) | scope aliasing | same |
| Change `ADC_FREQ_DIVIDER` and see whether the component follows F_ADC | the controller generating it | anything outside the controller, including the measurement path |

The third is the seductive one: it correctly proves "not ours", and it is very
easy to read that as "therefore on the DC bus".

### The test that does

**Change the power and ground topology, and see whether the component survives.**

- Power the target from a supply that does not share a ground with the scope — a
  bench supply on a separate outlet, or a battery.
- Or use a battery-powered / mains-isolated scope.
- Or use a differential probe with the ground lead disconnected.

Any one of these. If the component disappears, it was never there.

### While you are at it

- Keep the probe ground lead short. A long lead is a loop antenna, and at tens of
  kHz it will pick up the switching currents you are trying to measure around.
- Probe the DC bus and the output with the same technique, so a component present
  on both is not an artefact common to both measurements.
- Record which power/ground arrangement each capture was taken with. A trace
  without that note cannot be compared against one taken later.

---

## Part 1 — Checkpoint: where does the output filter actually resonate?

**Everything in ADR 0003 is sized against 12.7 kHz and Q ≈ 12, and both are
estimates.** They came from the same estimate ADR 0002 flagged as the least well
known figure in this design. This part is the only place either becomes a
measurement.

### 1.1 The resonance

With the regulator **disabled** and the outputs off, excite the output LC — a
small step into the node, or a swept source — and measure the ringing frequency
at the buck output.

Expect **12.7 kHz**, and expect it to be somewhere in **10.6–15.9 kHz** given
±20% on each of the 4.7 µH and the 33.5 µF.

Record the measured frequency. Then read off what the filter does with it, from
the harness's `chain_foldin.csv` or by running `./ff` and reading the chain
table.

> **If the measured resonance is within about 700 Hz of 15.0 kHz, stop and
> re-read ADR 0003 before believing anything below.** 15.0 kHz is exactly
> 2 × F_ADC. Content there aliases to **DC**, where no digital filter on this
> stream can distinguish it from a real offset — not this biquad, not the boxcar
> it replaced, not a longer one. The band where rejection is worse than 20 dB is
> about 1460 Hz wide for the biquad and 860 Hz for the boxcar; the biquad is
> better everywhere except at being close to the fold, where both are useless.
>
> The fix is then an analog pole at the ADC input or a different F_ADC, and it is
> a different piece of work. Note that a resonance there would have been just as
> invisible before this change.

### 1.2 The Q

From the same ringdown, count cycles to 1/e of the initial amplitude:
Q ≈ π × (cycles to 1/e).

Expect **around 12**. The ordering between the biquad and the boxcar does not
depend on this — the margin is 15.8 dB and no plausible error in Q reverses it —
but whether *either* is sufficient does.

---

## Part 2 — The loop dynamics must not have moved

This is the claim the whole "gains unchanged" framing rests on, and it is the one
most worth trying to disprove.

The corner was chosen so the feedback filter's phase lag at a 100 Hz crossover is
36.3°, against the 16-sample boxcar's 36.0°. The entire improvement was banked as
rejection. **So the step response should look the same before and after.** If it
does not, something is wrong with the change rather than with the tuning.

### 2.1 Before

Flash *Remove the ADC semaphore that was stalling the control loop* (`929a4d9`)
— the commit before this work.

At a fixed DC link and a fixed load, command a setpoint step of 10–20% and
capture the output. Record:

- rise time, 10–90%
- overshoot, %
- settling time to 1%
- the period of any visible ringing on the settling edge

Repeat at two loads, at least one of them light — the resonance is least damped
there.

### 2.2 After

Flash this change. Repeat 2.1 identically.

Every one of the four figures should match within measurement noise. In-band
droop at the crossover improves slightly — from −0.66 dB to −0.14 dB — so if
anything moves, expect a marginally *faster* response, not a slower one.

**A slower response, more overshoot, or new ringing means the phase budget did
move**, and the most likely reason is that the corner in force is not the one
intended. Check both things that set it:

- `FEEDBACK_FILTER_DIVIDER` must read **0**, the automatic `F_ADC/(8M)` rule.
  Anything else is an operator override and none of this part's expectations
  apply to it — that is part 5.
- `REGULATION_FREQUENCY` must read 1875, i.e. M = 4.

`FEEDBACK_FILTER_FREQUENCY` should read **234.4 Hz**. That single register
settles the question directly, and it is the first thing to look at.

### 2.2b The phase budget holds as the loop rate moves

With `FEEDBACK_FILTER_DIVIDER` at 0, repeat 2.1/2.2 at one other regulation
divider — M = 2 or M = 8 is enough. The `F_ADC/(8M)` rule exists so the crossover
lag stays near 36° at any M (34.7 / 36.0 / 36.3 / 36.4 / 36.4 degrees for
M = 1 / 2 / 4 / 8 / 16), which means the step response at the new loop rate
should scale with the rate and not change shape.

`FEEDBACK_FILTER_FREQUENCY` should halve when M doubles. If it does not move, the
rule is not being applied; if it moves but the step response changes shape, the
rule is being applied and the premise behind it is wrong.

### 2.3 Enabling the regulator produces no startup transient

Watch the output and `SHARED.integrator` across a regulator enable, from a state
where the output is already sitting at some non-zero voltage.

The filter is **primed** on enable, so the first loop iteration reads the true
output rather than the start of a settling curve. Expect no initial excursion and
no integrator wind-up at enable.

From an unprimed filter this would show as roughly 10 ms of the loop acting on a
Vout that appears to be climbing from 0 V, with the integrator chasing it into
the anti-windup clamp. If you see that, `ADC_PrimeFilters()` is not being called
or is being called after `m_enabled` is set.

---

## Part 3 — What it cost, and what it gave back

Set `ENABLE_ISR_PROFILING` to 1 in `Common/header/application_config.h` and build
**Release**. Debug is `-Og` and its numbers mean nothing. Read the statistics in
Live Expressions by typing the prefix `g_prof_`.

Check `g_prof_dwt_ok` first. A dead cycle counter makes every statistic read zero,
which looks exactly like a firmware bug.

### 3.1 The four sites

Take a run of at least a minute at a fixed setpoint under load, before and after
this change. Record `count`, `last`, `max` and `sum/count` for:

| site | rate | what to expect |
|---|---|---|
| `g_prof_adc_filter` | 7.5 kHz | **new.** 148 instructions of unrolled float, estimated 110–165 cycles |
| `g_prof_sample_publish` | 7.5 kHz | unchanged. One volatile load was hoisted out of its loop; anything larger than that needs explaining |
| `g_prof_regulator` | 1.875 kHz | **about 250 cycles lower.** The boxcar left here |
| `g_prof_dma1_s0` | 7.5 kHz | roughly unchanged: ~130 instructions arrive on every sample, ~250 cycles leave one sample in four |

`g_prof_adc_filter`, `g_prof_sample_publish` and `g_prof_regulator` are all
*inside* `g_prof_dma1_s0`. Do not add them to it when totalling.

The instruction counts are measured — from the project's own toolchain at the
project's own flags, reproducible with `objdump -d`. **The cycle figures derived
from them are estimates.** ADR 0002 is the cautionary tale: its prediction came
within 2% of the rig, but only because an over-estimate of the body and an
under-estimate of exception entry happened to cancel.

**Two things the instruction count does not include, and one of them the DWT
brackets cannot see either.** This handler now executes floating point on *every*
invocation; before the change it did so only on one in M, when it dispatched
`Regulator_Update()`. So the Cortex-M7's lazy FP context save — 17 registers plus
FPSCR — is now paid on all 7.5 kHz entries rather than on 1,875 of them.

- The **push** happens at the first FP instruction, which is inside the filter
  loop, so it lands inside both `g_prof_adc_filter` and `g_prof_dma1_s0`. Expect
  `g_prof_adc_filter` to read perhaps 20–30 cycles above what 148 instructions
  alone would suggest. That is the stacking, not the biquad.
- The **pop** happens on exception return, after every bracket has closed. No DWT
  site can see it.

This is why 3.2 matters rather than being a formality: the idle counter is
outside all of it and catches both. ADR 0003 budgeted this at under 0.04% of the
core; 3.2 is where that gets confirmed.

### 3.2 The cross-check that perturbs nothing

Capture `g_prof_idle_rate` with the regulator disabled and the modulator
interrupt not yet enabled — that is the baseline — then under load:

    utilisation = 1 - (g_prof_idle_rate / idle_baseline)

Do this before and after. The difference between the two utilisations is the true
cost of this change, and it should agree with `mean × rate` summed over the sites
above to within a few percent. **A large gap means real CPU cost that nothing is
instrumenting**, and the per-site numbers should not be trusted until it is
explained.

Clear statistics with `isr_profile_reset()` rather than zeroing fields by hand.

Set `ENABLE_ISR_PROFILING` back to 0 before committing.

### 3.3 Was filtering all eight channels the right call?

Filtering only the regulator's two would cost about 40 instructions instead of
148. Both are noise against a 64,000-cycle deadline, which is why all eight are
filtered and why there is no per-channel enable — it would add a branch to the
interrupt and a configuration surface for nothing measurable.

3.1 and 3.2 are what would revisit that. If `g_prof_adc_filter` comes in far
above the estimate, the difference is now a measured number rather than an
argument.

---

## Part 4 — The disturbance this exists to remove

The most direct demonstration, and the reason for the whole change.

The output resonance reaches the loop through two folds:

    12700 Hz sampled at 7500 Hz    ->  |12700 - 2*7500|  =  2300 Hz
     2300 Hz decimated to 1875 Hz  ->  |2300  - 1875|    =   425 Hz

**425 Hz**, four times the crossover — recompute this with *your* measured
resonance from part 1. (The comment that used to stand in `regulator.c` said
1450 Hz, which is above the 937.5 Hz loop Nyquist and cannot be an alias
frequency at all. Its conclusion was right and understated.)

### 4.1 The residual, before and after

Log `SHARED.vout_measured` and `SHARED.error` at the loop rate through a load
step, before and after, at the same load and DC link. Take an FFT of the settled
portion of each.

Expect a line at the folded frequency from part 1 — 425 Hz at nominal — and
expect it to drop by **about 13 dB**: worst-case fold-in goes from −20.1 dB to
−35.9 dB, and the tone at the nominal resonance specifically from −33.2 dB to
−46.6 dB.

This is the measurement that demonstrates the point directly. If the line does
not move, either it was not the resonance to begin with, or part 1 found a
resonance in the blind band.

### 4.2 Watching the filter do its job directly

In Live Expressions, watch `m_filtered_counts[1]` against `read_ADC_raw_count(1)`
— the filtered and the raw value for the same channel, in the same units (raw
counts, before scaling and calibration).

Under a steady load the two should agree to within the ripple. Excite the output
resonance as in part 1 and the raw value should show it while the filtered value
should not; that difference, at the frequency part 1 measured, is the whole
change made visible in one view.

This is also the check that the corner in force is the one intended: the filtered
value's settling time after a setpoint step should be about 33 ADC samples at
`F_ADC/32`, doubling for each step narrower.

### 4.3 Ripple at the output

Confirm the output ripple is not worse. Nothing in this change touches the
actuator, so it should be identical; a difference means the loop is behaving
differently, which sends you back to part 2.

---

---

## Part 5 - The corner register

`FEEDBACK_FILTER_DIVIDER` asks for a feedback filter corner at
`ADC_FREQUENCY / divisor`. It is snapped to the nearest of fifteen table entries
- 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512 - and
**0 selects the automatic `F_ADC/(8M)` rule**, which is what everything in
parts 2 and 4 was measured against.

Everything below is done **at low output and light load**. A corner far from the
automatic one changes the loop's phase margin, and the point of this part is to
find out how much.

### 5.1 The snap and the read-back

With the regulator running, write each of these and read `FEEDBACK_FILTER_FREQUENCY`:

| write | expect at the default 7500 Hz F_ADC |
|---|---|
| 0 | 234.4 Hz (automatic, M = 4) |
| 32 | 234.4 Hz |
| 100 | 78.1 Hz - snapped to 96, not 128, because the grid is geometric |
| 1 | 1875.0 Hz - clamped to the widest entry, fs/4 |
| 99999 | 14.6 Hz - clamped to the narrowest, fs/512 |

The read-back is the only way to see the result of the snap. If it does not move,
the 100 Hz housekeeping poll is not reaching `ADC_SetFilterCorner()`.

### 5.2 The change is bump-free

Watch `SHARED.vout_measured` and the output on a scope while stepping the
register between adjacent entries - 32, 48, 32, 24 - with the loop closed and
regulating.

**Expect no step in the measurement.** Each section is re-primed from its own
current output, so the value the loop reads is continuous; what changes is how
quickly it moves. A visible step at the moment of the change means the re-prime
is not happening and the coefficients are being swapped under a state scaled for
the old ones.

### 5.3 Where it stops being usable

Walk the corner narrower one entry at a time, watching the step response from
part 2 at each. Record the entry at which overshoot or ringing first becomes
unacceptable.

That entry is the practical limit of this register on this hardware, and it is
worth writing down next to the automatic value: the table reaches `fs/512` for
arithmetic reasons, not because anything down there is a sensible place to run a
loop crossing over at 100 Hz. Restore the register to 0 afterwards.

---

## What to record

Enter measured values against the predictions above, with the load and DC-link
conditions for each. Two figures are open and this procedure is the only thing
that closes them:

1. **The output filter's actual resonance and Q** (part 1). Everything in
   ADR 0003 is sized against estimates of both.
2. **The real CPU cost of the filter step** (part 3), which is currently an
   estimate derived from a measured instruction count.

The phase margin this change makes available — about 22° at equal rejection — is
deliberately **unspent**. Spending it means moving the crossover, which means new
gains on both cores and a fresh stability argument against a measured plant. That
conversation should start from parts 1 and 2 of this document and not before.
