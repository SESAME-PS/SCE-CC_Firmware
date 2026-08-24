# 0002 — Modulate the duty in an interrupt, not a DMA pattern buffer

Status: accepted
Date: 2026-08-21

## Context

The buck's actuator is 33 times coarser than its sensor. One duty quantum is
2.5 mV at the 5 V DC link; the AD7606C resolves 76.3 µV. There is no reachable
duty that zeroes the error, so the integrator hunts between two adjacent applied
duties at control-loop speed, and the wander lands inside the band the loop is
supposed to regulate.

The fix is to stop discarding the rounding remainder and instead vary the applied
duty from one PWM period to the next so their average is the commanded duty,
shaping the residual error to frequencies the output LC removes. That needs
something to write a new trailing compare **every PWM period** — 240,000 times a
second — while the control loop runs at 1.875 kHz.

Two mechanisms can do that on this part.

## Decision

Run the modulator from HRTIM Timer A's repetition event as an **interrupt**, at
the top preemption priority, writing one compare register per period.

Second-order error feedback with dither, per the spec. Only the trailing compare
is modulated; the leading one is fixed for the whole control period.

## Alternatives rejected

**A DMA-fed pattern buffer.** The control loop precomputes a block of applied
duties and a DMA stream feeds them to the compare register on the repetition
event, with no CPU involvement per period.

Roughly five times cheaper on CPU. Rejected anyway, on four counts:

- *Actuation latency becomes variable.* A new duty command can only take effect
  when the DMA reaches the end of the current block, so the delay between the
  loop commanding a duty and the converter applying it varies from one period to
  a whole block. Phase budget is what the loop has least of here — the feedback
  boxcar already spends 1.0 ms of group delay, about 36° at a 100 Hz crossover.
  A variable delay cannot be compensated; a fixed one can. The interrupt gives a
  fixed one-period delay, 4.17 µs, which is negligible and known.
- *A refill race.* The loop has to write the next block while DMA reads the
  current one, with correctness resting on the loop always winning. It usually
  would. The failure mode when it does not is a stale block of duties applied to
  a live power stage, and it would be load-dependent and hard to reproduce.
- *It consumes a DMA stream.* Two are already spent on the ADC's SPI transfer.
- *Resolution capped by pattern length.* The achievable sub-count resolution
  becomes 1/(block length) rather than something the modulator's own arithmetic
  sets.

The CPU cost that the DMA option would have saved does not matter. CM7 runs the
ADC transfer and the voltage loop and is otherwise idle; CM4 owns everything
operator-facing. Spending a few percent of an idle core to make the actuation
delay deterministic is the right way round.

This has since been measured rather than assumed: the modulator costs 3.91% of
the core and the entire CM7 fast path — modulator, ADC chain, control loop and
both DMA interrupts — comes to about 6.1%. The core is 94% idle. See
`Documents_Tools/isr_profiling/README.md`.

**First-order error feedback instead of second.** Simpler, and the excursion
bound falls from three counts to two, which would shrink the clamp margin. The
harness measures the cost of the simplification: an undithered first-order
modulator holding certain constant duties parks an idle tone on the LC resonance,
where the filter's Q amplifies rather than removes it — 0.476 counts² after the
filter, against 0.0057 for second order. Second order is 83x better on exactly
the metric that matters.

**Modulating both edges.** Would keep the pulse perfectly centred. Rejected
because it walks the switching transition towards the period boundary, and the
period boundary is where Timer B fires the ADC CONVST **precisely because** it is
the quiet zone between centre-aligned switching edges. Moving one edge costs half
a count of centre wobble and keeps the sample instant clean.

## Fixed point, and why the interrupt does no floating point

The recurrence runs in Q32: the fractional input and both residues are unsigned
32-bit fractions of a count, and the accumulator is 64-bit signed.

The obvious reason is cost. This interrupt fires 240,000 times a second, and on
Cortex-M7 a single floating-point instruction in a handler pulls in the lazy FPU
context save — seventeen words stacked on entry and unstacked on exit — on top of
the arithmetic. The first implementation was float32 and cost an estimated 285 ns
a period; in fixed point it **measures 163 ns**, and `duty_modulator_step` fell
from 33 instructions to 22 with no branches left in it. Only the fixed-point
figure has been measured — the float32 one was never run on the rig, so the
saving is a comparison of an estimate against a measurement.

The better reason is exactness. In Q32 an arithmetic right shift by 32 **is**
`floor(u)`, for negative `u` as well as positive, and the low 32 bits **are**
`u - floor(u)`. So the residue is exact and provably in the half-open [0,1), with
no rounding step anywhere in the loop. The float32 version could round a residue
a hair below one up to exactly one, which forced the stability argument to be
made over the closed interval [0,1] instead — harmless, since the excursion bound
comes out the same, but it was a claim about the arithmetic rather than about the
mathematics. The fixed-point version does not need the caveat.

`duty_command_from_duty()` still uses floating point. It runs once per control
iteration, in the control loop, not in the interrupt.

## Why the duty limits bound every pulse, not their average

A modulated duty is only meaningful as an average, so it would have been natural
to let the duty limits be a statement about the average too. They are not: every
individual pulse honours them.

The limits protect the power stage. A limit that holds on average permits an
individual pulse outside it, and the power stage is exposed to individual pulses,
not to their average — so an average-only guarantee would protect nothing that
needs protecting. The alternative, clamping inside the interrupt, would put the
comparison in the one place that runs 240,000 times a second.

Instead the excursion bound does the work. Because the recurrence bounds a single
applied duty to `DUTY_MODULATOR_EXCURSION` counts either side of the commanded
one — three, for second order with dither — reserving exactly that at each end of
the range at command time makes the per-pulse guarantee fall out for free. The
reservation is provably sufficient rather than a guessed margin, and it costs the
interrupt nothing.

What it costs instead is duty range: three counts at each end of a 2000-count
period, so the commandable duty narrows from 5.00%–95.00% to 5.15%–94.85%. That
is 0.3% of duty, about 15 mV of output range at the 5 V DC link, and it is 0.33%
of the range the regulator previously had. Turning the dither off would return a
third of it, since the excursion falls from three counts to two.

## Consequences

- The modulator interrupt takes priority 0. The ADC DMA and ADC-busy interrupts
  move to 1 and SPI2 to 2, preserving their relative order. This was necessary,
  not cosmetic: the control loop previously occupied the top priority and runs
  for a significant fraction of a PWM period, so it could have starved the thing
  doing its actuating.
- All four priorities are now set in `PWM_ApplyInterruptPriorities()` rather than
  in four CubeMX-generated files, so a regeneration cannot silently reshuffle the
  control path.
- The handler is defined in `pwm.c`, not in the generated `stm32h7xx_it.c`: the
  code generator produces no handler for this event, and the NVIC enable already
  lives in a user-code block.
- CPU cost, **measured on the rig**: **163 ns per PWM period, 3.91% of the core**
  at a 4.17 µs period. From an 18.6 minute Release run at 480 MHz — 33.88 cycles
  of exception entry latency, a 33.29 cycle body, and ~11 cycles of exception
  exit, 78.2 in total. Confirmed independently from the preempted side: one
  modulator preemption costs the ADC interrupt 79.0 cycles, measured by a
  different handler through a different mechanism. Full results and method in
  `Documents_Tools/isr_profiling/README.md`.

  The prediction this replaces came from the release build's disassembly: 26
  instructions in the handler (23 on the 127 periods out of 128 where the leading
  compare does not change) plus 22 in `duty_modulator_step`, integer throughout,
  branch-free, no libm call, which with Cortex-M7 exception entry and exit gave
  an estimated ~77 cycles and ~160 ns. The measurement matched it to within 2% —
  but for partly offsetting reasons, which is worth knowing before trusting the
  same method again. The body is *cheaper* than 48 instructions implies, because
  the M7 dual-issues out of zero-wait ITCM; exception entry is *dearer* than the
  usual ~12–14 cycle figure, measuring 33.88. The two errors happened to cancel.
- Because the modulator degrades silently, the periods it services are counted
  and the control loop checks that count advanced by exactly N × M. A running
  underrun total is published as `MODULATOR_UNDERRUNS`.

## The dither is the weak part of this decision

The spec called for dither, on the grounds that a modulator with a constant input
emits a strictly periodic pattern and that pattern can land on the LC resonance.
Against the first-order baseline the harness confirms it: dither takes the worst
amplified tone from 0.476 counts² to 0.0184, a factor of 26.

But second order **alone** does better than dither does, and adding dither on top
of second order makes every measured figure worse:

| order | dither | worst in-band tone | worst amplified tone | seen by the loop |
|---:|---|---|---|---|
| 1 | off | 2.98e-08 | 4.760e-01 | 0.0215 |
| 1 | on | 9.11e-05 | 1.835e-02 | 0.0637 |
| 2 | off | 8.48e-09 | 5.721e-03 | 0.0092 |
| 2 | **on** (shipped) | 8.83e-05 | 1.239e-02 | 0.0620 |

Units are counts²; the last column is counts RMS. Once the second integrator is
present, the dither's broadband noise floor costs more than the tones it
suppresses — 2.2x worse at the resonance and 6.7x worse in what the loop sees.

There is also a headroom argument. The amplified tone scales linearly with the
output filter's Q, and Q is an estimate — about 12, higher at light load. Holding
the modulator to a quarter of a duty quantum of added ripple, the shipped
configuration exhausts that budget at **Q ≈ 27**; without the dither it holds to
**Q ≈ 40**. The dither is spending margin against the one figure in this design
that is least well known.

The spec's configuration ships, because reversing a documented design decision on
the strength of a simulation is not a call to make inside the commit that
implements it. Turning the dither off is `-DDUTY_MODULATOR_DITHER=0` and nothing
else. The numbers above, and the rig measurement the procedure calls for, are
what that decision should rest on.
