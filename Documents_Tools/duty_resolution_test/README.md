# Duty resolution host test harness

Runs the two pure modules behind the buck's duty resolution natively, so their
numbers can be measured rather than reasoned about.

It compiles **the real firmware modules** — `CM7/application/source/timebase.c`
and `duty_modulator.c` — against the **real configuration header**,
`Common/header/timebase_config.h`. Not copies and not reimplementations. What is
checked against is derived independently, in double precision, from the timing
chain and from RM0433's register limits.

## Running it

From WSL or any Linux/macOS shell with gcc or clang:

```sh
./build.sh          # build all six variants, run everything
./build.sh clean    # remove binaries and the generated CSV
CC=clang ./build.sh # use a different compiler
```

Exit status is 0 only if every check passes, so it works as a regression gate.
A full run takes about 35 seconds.

Six binaries are built so the modules' *compile-time* parameters are under test
too, not just their default values:

| binary | configuration |
|---|---|
| `dr` | defaults: clock divider power 0, 2000 period counts, second-order modulator with dither |
| `dr_div2` | clock divider power 1 — half the count clock |
| `dr_p1000` | 1000 period counts — half the duty steps |
| `dr_o1` | first-order modulator, dither on |
| `dr_nodither` | second-order modulator, dither off |
| `dr_o1_nodither` | first order, no dither — the baseline the other three are measured against |

The modulator variants gate on the **structural** families only — the excursion
bound, the residues, the duty limits and determinism must hold for every
configuration. Their **spectral** numbers are reported side by side rather than
gated: they are built to be worse, and that is the measurement, not a regression.

## What it produces

1. **Worked examples** — the default time base derived step by step from the four
   operator parameters to both timers' registers, and one duty command followed
   through sixteen PWM periods showing the applied width, the residue and the
   running mean converging on the commanded duty.
2. **Tables** — the reachable ADC divider range at each clock divider power, the
   period and compare minimums against a brute-forced bound, the mean duty error
   against averaging window, the error spectrum at seven duties, the worst idle
   tone over 129, and what the loop sees at four values of the filter's Q.
3. **`modulator_sequence.csv`** — 2048 periods at three fractional duties, applied
   width and running mean, for plotting.
4. **Check families T1–T8 and M1–M10**, about 2.5 million cases.

## The check families

### Time base

| | |
|---|---|
| **T1** | Register encoding — `CKPSC = 5 + p`, the periods, the CONVST compare, the compare minimum |
| **T2** | Achieved frequencies against an independent double-precision derivation |
| **T3** | The CONVST divider search takes the *fewest* steps that fit, and each step it takes is necessary |
| **T4** | A request is accepted exactly when the reference model says it is legal — every field swept over its full range, then boundary values crossed with each other |
| **T5** | Every outcome, fallback included, is a bootable configuration: every register in range, every frequency finite and positive |
| **T6** | The reachable ADC divider range at each clock divider power, and that it narrows as the power rises |
| **T7** | The CONVST period end coincides *exactly* with a PWM period end — `PERBR << steps == N × PERAR` |
| **T8** | The period minimum is sufficient for every duty the clamp allows, against a brute-forced bound |

### Duty modulator

| | |
|---|---|
| **M1** | No applied duty leaves the excursion bound, over the whole duty and fractional range |
| **M2** | The residues stay inside the unit interval |
| **M3** | The mean applied duty converges on the commanded duty, against a derived bound |
| **M4** | The mean follows sub-tick changes in the commanded duty — the property the integrator needs to settle |
| **M5** | Every *individual* pulse honours the duty limits, at six periods across the legal range |
| **M6** | Determinism, and agreement with an independently written recurrence |
| **M7** | The quantization error is shaped out of the control band |
| **M8** | What the loop sees, after the output LC and its own 16-sample boxcar, at four values of Q |
| **M9** | No idle tone survives inside the control band, and none is parked on the resonance |
| **M10** | The same, swept over 129 commanded duties spanning the whole fractional range |

## Four things to know when reading failures

All four bit this harness, and all four were bugs in the *test*, not the
firmware. The waveform harness's README records the same convention and its own
two; these are ours.

- **`static` state in a shared header gives every translation unit its own copy.**
  The family tally lived in `harness.h` at first. Checks accumulated in
  `test_timebase.c`'s private copy while `main.c` reported from its own empty
  one, so failures printed while the summary said zero. It lives in `harness.c`
  now.

- **Compare the recurrence in the module's own arithmetic, not in double.**
  Everything here is derived in double — except `ref_step()`, which is written in
  the same Q32 fixed point the module uses. A sequence of floors is chaotic: once
  a reference and the module differ in the last bit the two sequences diverge for
  good, and a step-by-step comparison reports thousands of spurious failures.
  This was a real compromise while the module was float32; now that both are
  fixed point the arithmetic is exact, so agreeing bit-for-bit over 200 steps is
  a genuine check on the recurrence rather than an accident of rounding.

- **The applied width is the duty measure; the leading compare is not part of
  it.** M4 walks the commanded duty up in 1/50-count steps and asserts the mean
  never falls. It failed at first because the mean was computed as the applied
  width *plus the leading compare* — and the leading compare steps *down* every
  time the whole-tick width grows, so the sum dropped by a count at every such
  step. The modulator was fine.

- **Pick duties that provoke the tone you are looking for, and look for it at
  every frequency.** M7's first duty set was round fractions — 1/2, 1/4, 1/8 —
  whose idle tones all sit above 20 kHz, where nothing cares. That made dither
  look like pure cost. The duties that matter are the ones whose pattern lands
  *in band* (1/2048, 1/1024, 1/256) or *on the LC resonance*. M10 then failed the
  same way in reverse: it read the single resonance bin, and a tone a few hundred
  hertz off resonance — still inside a peak 1057 Hz wide at Q = 12 — was missed
  entirely, which made the undithered variants look clean. It scans every bin
  now, weighted by the filter's gain.

## What the numbers say

At the defaults, with the shipped second-order dithered modulator and Q = 12:

- What the control loop actually sees, after the output filter and its own
  averaging: **0.062 counts RMS**, i.e. 31 ppm of duty against a duty quantum of
  500 ppm. The actuator is no longer the accuracy floor.
- Worst idle tone anywhere in the control band, over 129 duties: **0.0094 counts
  RMS**, about 23 µV at the 5 V DC link.
- Worst tone the output filter amplifies rather than removes: **0.111 counts
  RMS**, about 278 µV, at 12.74 kHz.

The `Q` column in the M8 table is there because Q is an estimate, not a
measurement — see `docs/procedures/duty-resolution-hardware-verification.md`,
section 2.4.

The variant comparison at the end of a run is worth reading: it shows dither
earning its keep against the first-order baseline (26x on the worst amplified
tone) and then costing more than it buys once the second integrator is present.
`docs/adr/0002-modulate-the-duty-in-an-interrupt-not-a-dma-pattern.md` has the
table and what to do about it.

## Requirements

C99, a libm, and nothing else. No POSIX, no platform headers. Both modules under
test are free of any hardware abstraction layer by construction, which is what
makes this possible — `timebase_config.h` includes nothing at all, precisely so
that the firmware and this harness cannot be compiled against different
constants.
