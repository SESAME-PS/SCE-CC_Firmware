# Hardware verification — time base and duty modulator

Two procedures. The first is a **checkpoint** and must be done before the second:
it tests an inference about reserved silicon that everything after it rests on.
The second characterises the modulator and confirms the resolution claim.

Everything here is measurement on the rig. The host harness
(`Documents_Tools/duty_resolution_test/`) already proves the arithmetic; what it
cannot tell you is whether the hardware agrees.

## Equipment

- Oscilloscope, ≥ 200 MHz, with a timebase good to ~1 ns and persistence /
  histogram on pulse width. A 100 MHz scope will not resolve a single 2.08 ns
  count and will make step 1.4 unreadable.
- Probe on PC6 (`PS_PWM_OUT1A`, HRTIM TA1) and on PA8 (`ADC_CONVST`, HRTIM TB2).
- A high-resolution DMM or a low-noise differential probe on the buck output for
  part 2 — the effects being measured are hundreds of microvolts.
- The datastream interface, for `PWM_FREQUENCY`, `ADC_FREQUENCY`,
  `REGULATION_FREQUENCY`, `PWM_DUTY`, `V_PS_MEAS` and `MODULATOR_UNDERRUNS`.

---

## Part 1 — Checkpoint: the time base is unchanged

Flash through *Hold the buck outputs off until the regulator enables them*
(`a7f4766`) and nothing after it. This part exists to test one claim: that
`CKPSC = 0` with 64000 period counts and `CKPSC = 5` with 2000 period counts are
the same hardware behaviour.

> **Do not flash the time-base commit alone.** `b6f89c8` cuts the period from
> 64000 counts to 2000 without gating the buck outputs, and CubeMX's generated
> startup compare values — CMP1 = 1000, CMP2 = 1400 — go from a 0.6% duty in the
> old period to a **20% duty** in the new one, applied to the power stage before
> the regulator has run. The output gating in `a7f4766` removes that transient,
> and it cannot affect anything measured below: every measurement here is taken
> with the regulator enabled and the outputs therefore live.
>
> The two commits are in the wrong order — the gating was meant to land first,
> precisely so the time-base flash would not carry an unverified transient.

If any of these fail, stop. The inference in
`docs/adr/0001-express-the-hrtim-time-base-in-divider-settings-that-exist.md` is
wrong and the modulator must not be layered on top of it.

### 1.1 Switching frequency — must be unchanged

Scope PC6. Expect **240.000 kHz**, period 4.1667 µs.

The single most likely failure is 7.5 kHz (240 kHz ÷ 32), which means the count
clock is not what the ADR claims and the period is now 32x too long. The second
most likely is 7.68 MHz, meaning it is 32x too short.

Confirm against `PWM_FREQUENCY` on the datastream — it should read 240000. Note
that this register is *computed*, not measured, so agreement between the register
and the scope is the actual check; the register alone proves nothing.

### 1.2 Sample rate and CONVST phase lock — must be unchanged

Scope PA8. Expect a **7.500 kHz** pulse train, high time **1.0 µs**.

The high time is the one intentional change in this commit — it was 2.08 µs
before, because it used to be specified as a count rather than as a time. The
AD7606C samples on the rising edge, so this must not matter; if the ADC readings
change, something else is wrong.

With both probes and CONVST as trigger, check the phase lock: the CONVST rising
edge must land on a PWM period boundary — in the gap between the centre-aligned
pulses — and it must **not drift** relative to the PWM over minutes. Set infinite
persistence and leave it for five minutes. Any visible walk means the two timers'
period ends are not coincident, which is the property the ADC divider was moved
onto Timer B's period register to guarantee.

Confirm `ADC_FREQUENCY` reads 7500 and `REGULATION_FREQUENCY` reads 1875.

### 1.3 Duty limits — must still hold

Command setpoints that drive the loop to each rail. Measure the pulse width at
both extremes.

- At the ceiling: on-time ≤ **3.958 µs** (95% of 4.1667 µs).
- At the floor: on-time ≥ **0.208 µs** (5%), to within half a count.

### 1.4 Duty quantum — the point of the exercise

Command a slow ramp across the middle of the duty range and capture pulse width
with a histogram or persistence.

Expect the width to move in steps of **one count = 2.083 ns**, giving 2000
distinct duties across the range.

Before this commit the same measurement would have shown steps of 32 counts of
the *claimed* 64000 — the same 2.083 ns in absolute terms. **The absolute step
size should be identical before and after.** That is the whole claim: the
configuration changed, the hardware did not.

### 1.5 Fallback behaviour

Set `PWM_PERIOD_COUNTS` to something out of range (say 50, below the 140 count
minimum) and reboot. The controller must come up on the defaults —
`PWM_FREQUENCY` reads 240000 — rather than failing to start. Restore it
afterwards.

---

## Part 2 — The modulator

Flash through *Add a duty modulator so the commanded duty stops being a
staircase*.

### 2.1 The modulator is running at all

`MODULATOR_UNDERRUNS` must read **0** and stay there. Watch it for several
minutes under load and through a few regulator enable/disable cycles.

A value that grows means the modulator interrupt is being starved. It is the only
symptom that will ever appear — the converter keeps working, slightly worse.

### 2.2 Pulse width now varies period to period

Scope PC6 at a fixed setpoint, with the loop closed and persistence on. Trigger
on the rising edge.

Expect the trailing edge to occupy a **band a few counts wide** — up to three
counts either side of the mean, which is the modulator's excursion bound — rather
than a single sharp line. The leading edge should stay sharp: only the trailing
edge is modulated.

If both edges move, the wrong thing is being modulated. If neither moves, the
modulator interrupt is not firing (check 2.1 first).

### 2.3 Sub-count resolution — the claim being tested

This is the measurement that says whether the work achieved anything.

Open-loop is cleaner than closed-loop here. With the regulator disabled and a
fixed duty commanded, step the commanded duty in increments of **1/10 of a
count** (5e-5 in duty) across a few counts around 50%, and measure the mean
output voltage at each point with the DMM, averaging for at least a second.

- Expect the output to follow the command **monotonically and continuously** —
  roughly 250 µV per 1/10-count step at the 5 V DC link.
- Before this change the same sweep would have produced a **staircase**: no
  change at all for nine steps, then a 2.5 mV jump.

A staircase means the modulator is not affecting the mean, and the most likely
cause is the fractional part being discarded somewhere between the duty command
and `duty_command_from_duty()`.

### 2.4 Added ripple, and the Q the harness could not know

The harness reports ripple as a function of the output filter's Q because **Q is
an estimate** — about 12 once real DCR and ESR are counted, and higher at light
load. The added ripple scales linearly with it, so this is the number that has to
come from the rig.

With the loop closed at a fixed setpoint, measure output ripple with the scope
AC-coupled, bandwidth-limited, differential across the output capacitor.

The modulator's contribution sits around the **LC resonance, 12.7 kHz**, not at
the switching frequency. Measured on the harness, worst case across the duty
range, for the shipped second-order dithered modulator:

| Q | worst amplified tone | as output ripple |
|---:|---|---|
| 6 | 3.74e-3 counts² | 153 µV RMS |
| 12 (estimated) | 1.24e-2 counts² | 278 µV RMS |
| 24 | 4.77e-2 counts² | 546 µV RMS |
| 48 | 1.66e-1 counts² | 1019 µV RMS |

It scales linearly in Q, as amplification at a resonance does. **Take the
measurement at light load as well as at full load** — light load is where Q is
highest and this is worst.

### This is where the budget can run out

The harness holds the modulator to a quarter of a duty quantum RMS — 625 µV — and
at the estimated Q of 12 it passes with 2.2x margin. That margin is gone by
**Q ≈ 27**, and at Q = 48 the modulator alone exceeds the budget.

So this measurement is not just a characterisation, it is a decision point:

- **Q below ~27** — as designed, nothing to do.
- **Q between ~27 and ~40** — turn the dither off (`-DDUTY_MODULATOR_DITHER=0`).
  That drops the amplified tone by 2.2x and moves the limit to Q ≈ 40, and by
  every other measure it is an improvement too — see
  `docs/adr/0002-modulate-the-duty-in-an-interrupt-not-a-dma-pattern.md`.
- **Q above ~40** — the filter is more lightly damped than this design assumed.
  Damp it, or re-size the loop's anti-alias boxcar, before relying on the
  resolution the modulator provides.

Compare against the same measurement with the modulator effectively off (build
with `DUTY_MODULATOR_ORDER=1` and `DUTY_MODULATOR_DITHER=0`) to separate the
modulator's contribution from the ripple that was always there.

### 2.5 Settling — what an operator will actually notice

Command a fixed setpoint and log `V_PS_MEAS` for several minutes.

Expect the output to **settle** rather than wander. Before this change the
integrator hunted between two adjacent duties at control-loop speed, producing a
few-millivolt oscillation at somewhere below the loop rate that no amount of PI
tuning removed.

### 2.6 Outputs off means off

- With the regulator disabled, PC6 and PC7 must both be **static low**. Before
  this change the buck kept switching open-loop at its last commanded duty.
- At boot, before the regulator is enabled, they must also be static low. CONVST
  on PA8 must be running regardless, in both cases.

### 2.7 Modulator CPU cost

**This has been measured. The result is 163 ns per PWM period, 3.91% of the
core** — see `Documents_Tools/isr_profiling/README.md` for the full run and
`docs/adr/0002-modulate-the-duty-in-an-interrupt-not-a-dma-pattern.md` for what
it replaced. The ADR's original ~160 ns was an instruction count; it turned out
to be right to within 2%.

What follows is therefore no longer an open action item but a **regression
check**: how to retake the measurement after a change to the handler, the time
base, or anything that shares the bus with it.

The instrumentation for this is in the tree: set `ENABLE_ISR_PROFILING` to 1 in
`Common/header/application_config.h` and build **Release**. Debug is `-Og` and
its numbers mean nothing. Read everything below in the CubeIDE live-expression
view — none of it reaches shared memory or the datastream registers. The design
and the meaning of each field are in `CM7/application/header/isr_profile.h`.

> A note on an earlier version of this section, which proposed toggling a spare
> GPIO and scoping the high time "because it includes the interrupt entry cost,
> which is the figure that matters". The entry cost is real and does matter, but
> it does not need a pin. The modulator fires on Timer A's repetition event with
> the repetition counter at 0, so the event coincides with the counter rolling
> over — reading `CNTxR` as the first statement of the handler returns the ticks
> between the hardware event and the first instruction directly. That is what
> `g_prof_mod_latency` records. No pin, no scope, and no dependency on
> which pads happen to be routed on this board.

**Before reading anything, check `g_prof_dwt_ok == 1`.** `TRCENA` alone
does not always start the DWT counter on Cortex-M7. If it is 0 the counter never
ran, every statistic below reads zero, and it looks exactly like a firmware bug.

#### 2.7.1 Baseline the idle counter

With the regulator disabled and before `PWM_Start()`, record `g_prof_idle_rate`
(latched at 1 Hz). This is the zero-load reference for everything in 2.7.3.

#### 2.7.2 Per-interrupt cost

Enable the regulator and let it settle. For each of the `g_prof_*` statistics:

| Field | Read it as |
|---|---|
| `count` | invocations. `g_prof_modulator` must advance at 240 kHz |
| `max` | worst-case **self** time, cycles. The CPU budget number |
| `sum / count` | mean self time, cycles |
| `elapsed_max` | worst case **including** preemption. The deadline number |
| `interference_max` | worst case stolen by the modulator |
| `preempts_max` | modulator preemptions in one invocation |

At 480 MHz, 1 cycle = 2.083 ns. **Compare against the measured baseline** —
these are from the 823 s reference run, after the ADC semaphore removal, not
predictions:

| statistic | mean | worst | f max |
|---|---|---|---|
| `g_prof_modulator` | 33.43 cyc / 69.6 ns | 51 cyc | 9.41 MHz |
| `g_prof_mod_latency` | 34.00 cyc / 70.8 ns | 54 cyc | — |
| `g_prof_dma1_s0` | 860.5 cyc / 1.79 us | 2,080 cyc / 4.33 us | 231 kHz |
| `g_prof_sample_publish` | 286.3 cyc / 597 ns | 578 cyc / 1.20 us | 830 kHz |
| `g_prof_regulator` | 1093.2 cyc / 2.28 us | 1,234 cyc / 2.57 us | 389 kHz |
| `g_prof_exti1` | 300.1 cyc / 625 ns | 331 cyc / 690 ns | 1.45 MHz |
| `g_prof_dma1_s1` | 193.5 cyc / 403 ns | 244 cyc / 508 ns | 1.97 MHz |

Total core load 6.04%. Full analysis, including what the `f max` column does and
does not account for, is in `Documents_Tools/isr_profiling/README.md`.

Reading them:

- `g_prof_modulator` is the **body only**. Production cost is body + entry
  latency + ~11 cycles of exception exit = 78.4 cycles = 163 ns = 3.92% of the
  core. The bracket sits outside the measured span so this needs no correction,
  but the instrumented build burns ~5.1% where production burns 3.92%.
- `g_prof_mod_latency` is in Timer A counts; at the default clock divider power
  `p = 0` one count is one core cycle. It saturates at `period_counts` (2000).
  **Take it only from a run with no debugger halts** - the HRTIM counter keeps
  running while the core is stopped, so the first interrupt after a resume reads
  a spurious large value. An early run reported 1082 for exactly this reason;
  every free-running run since has read 54.
- `g_prof_dma1_s0` **contains** `g_prof_sample_publish` and `g_prof_regulator` -
  do not add them when totalling. It must stay well inside 133.3 us
  (64,000 cyc); the regulator inside 533.3 us (256,000 cyc).
- `g_prof_dma1_s0`'s worst case is now its own scheduled work: a plain call
  (~588) plus the regulator iteration (~1093) plus one modulator preemption
  (79) = ~1760, against 2,001 measured. It read **2,001 at both 240 s and
  823 s** - it has plateaued. A value that starts growing with observation time
  again means something external has re-entered the path.
- `SHARED.modulator_underruns` must stay at 0 throughout. If the instrumentation
  itself pushes the modulator past its period, this is where it shows.

#### 2.7.3 Total CPU, and correcting the overhead constant

Read `g_prof_idle_rate` under load. Utilisation is `1 - (loaded / baseline)`.

This also gives the complete per-invocation modulator cost, exception entry and
exit included — which is what `g_prof_overhead_cycles` needs in order to
be right. Toggle the modulator interrupt off and on, and:

```
total_cycles_per_invocation = utilisation_delta * 480e6 / 240e3
overhead                    = total_cycles_per_invocation
                              - (g_prof_modulator sum / count)
```

Write that into `g_prof_overhead_cycles` from the debugger; every
self-time computed afterwards uses the corrected value, with no rebuild.

The compiled-in default is a boot-time calibration plus a 22-cycle estimate for
exception entry and exit, and it is the weakest number in the chain. **It is
known to be too low.** It lands at 46, but entry alone measures 33.88, so it
should be roughly 69 (24 bracket + 34 entry + ~11 exit). Preemption is therefore
under-charged and the `self` figures for the preempted slots are slightly
over-stated — by about 500 cycles (1 µs) on `g_prof_dma1_s0`'s worst case.
Correct it before quoting self-times to better than a microsecond.

#### 2.7.4 Cross-check, and what would invalidate all of it

Sum `mean x rate` over every slot and compare against 2.7.3's utilisation. They
should agree to a few percent. **A large gap means real CPU cost that nothing
here is instrumenting** — HAL flag scans, DMA bus contention, or an interrupt
not on the list — and the per-slot numbers should not be trusted until it is
explained. The idle counter is the honest one: it perturbs nothing.

Finally, soak for several minutes at a fixed setpoint and confirm the `max`
fields stop growing.

Record the results in `Documents_Tools/isr_profiling/README.md` alongside the
reference run, noting the run length — two of these are tail statistics and a
short window understates them.

Clear the statistics with `isr_profile_reset()` rather than zeroing fields by
hand in Live Expressions: individual writes leave the fields covering different
windows, which shows up as `max` and `elapsed_max` disagreeing even though both
are written from the same value on the same line.

Set `ENABLE_ISR_PROFILING` back to 0 before committing.

---

## What to record

Enter the measured values against the predictions above, and note the load and
DC-link conditions for each.

Section 2.7 (modulator CPU cost) is **closed** — measured at 163 ns per period,
3.91% of the core, recorded in `Documents_Tools/isr_profiling/README.md`. It
remains here as a regression check. The two figures the harness explicitly could
not supply are still open:

1. **The output filter's Q** (section 2.4), which sets the added ripple.
2. **The ADC's effective noise floor after the loop's averaging**, assumed at
   roughly a third of an LSB. It determines how much of the new resolution is
   actually usable, and 2.3 is where it shows up — as the step size at which the
   output stops following the command.
