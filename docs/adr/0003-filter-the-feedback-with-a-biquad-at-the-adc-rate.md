# 0003 — Filter the feedback with a biquad at the ADC rate

Status: accepted
Date: 2026-08-25
Supersedes: the boxcar sizing rationale on `REGULATOR_ADC_AVERAGE_SAMPLES` in
`regulator.c`

## Context

The filter on the voltage loop's feedback is an **anti-alias** filter, not a noise
filter, and that is what sets its length. The output LC (4.7 µH / 33.5 µF)
resonates at 12.7 kHz with a Q of about 12. The ADC samples at 7.5 kHz and the
loop decimates that by four to 1.875 kHz, so anything the filter leaves at the
resonance arrives in the control band as a disturbance the loop chases.

Today that filter is a 16-sample boxcar, computed in `read_ADC()` over the shared
ADC ring, twice per loop iteration. It costs 1.0 ms of group delay — about 36° at
a 100 Hz crossover — and phase is the scarcest thing this loop has.

There is also a biquad in the tree. `filter.c` implements a single-stage
transposed direct-form II section and `ADC.c` instantiates one per channel and
loads coefficients into it. **Nothing ever calls it.** It has never filtered a
sample. Alongside it, `m_biquad_coeffs` is defined and never referenced at all,
which `-Wall` has been reporting as `-Wunused-variable` for as long as it has
been there. The two initialisations do not even agree: the array takes the
1000 Hz coefficient set and the instances take the 100 Hz one.

### The alias arithmetic in the existing comment is wrong

`regulator.c` states that the 12.7 kHz resonance "folds to ~1450 Hz" at the
1875 Hz loop rate. 1450 Hz is above the 937.5 Hz loop Nyquist, so it cannot be an
alias frequency. The chain is:

```
12700 Hz sampled at 7500 Hz    ->  |12700 - 2*7500|  =  2300 Hz
 2300 Hz decimated to 1875 Hz  ->  |2300  - 1875|    =   425 Hz
```

425 Hz, not 1450 Hz. This strengthens the comment's conclusion rather than
weakening it — the disturbance lands nearer the crossover than was thought. Every
other figure in that block reproduces: the stated −14.1 / −16.5 / −33.6 / −32.6 dB
for N = 4 / 8 / 16 / 40 compute as −14.0 / −16.4 / −33.2 / −32.9 dB, and the group
delays are exact.

### The coefficient table was designed for a sample rate this board does not use

Every entry in `IIR_COEFFS_*` reproduces, to five significant figures, a bilinear
2nd-order Butterworth designed at **fs = 10 kHz**. The ADC runs at 7.5 kHz. Every
label is therefore 33% optimistic — the "100 Hz" set is a 75 Hz filter and the
"1000 Hz" set is a 750 Hz filter. Since `ADC_FREQ_DIVIDER` is settable from 1 to
128, putting a corner frequency in Hz into a compile-time constant is wrong by
construction, not merely stale. The `TODO` in `init_SPI_ADC()` is pointing at the
right problem.

## Decision

Replace the boxcar with a **second-order Butterworth biquad, run on every ADC
sample, in the ADC DMA-complete handler**, in float32, with its corner specified
as a **fraction of the ADC sample rate** taken from a five-entry table of
compile-time constants.

The default entry is `F_ADC/32`, which at the default dividers is 234.4 Hz and
holds the loop's phase budget exactly where the boxcar left it.

### What that buys, at matched phase

Held at the boxcar's 36° of lag at a 100 Hz crossover:

| filter | corner | droop @100 Hz | @12.7 kHz | worst fold-in | noise |
|---|---|---|---|---|---|
| boxcar N=16 (today) | — | −0.66 dB | −33.2 dB | **−20.1 dB** | −12.0 dB |
| **biquad, `F_ADC/32`** | 234.4 Hz | −0.14 dB | −46.6 dB | **−35.9 dB** | −11.6 dB |
| first-order | 126 Hz | −2.11 dB | −23.8 dB | −21.3 dB | −12.8 dB |

"Worst fold-in" is the largest gain over any band that aliases into DC–300 Hz on
the decimate-by-four, which is the honest anti-alias figure; the `@12.7 kHz`
column is the resonance tone specifically.

**15.8 dB more rejection for the same phase.** Read the other way, holding
rejection at the boxcar's −20.1 dB instead, the biquad needs only 14.0° of lag
against the boxcar's 36.0° — 22° of phase margin available to be spent on
crossover. This decision banks the benefit as rejection and leaves the phase
budget alone, so the change is verifiable against unchanged loop dynamics.

### Why the corner is a fraction of F_ADC and not a frequency in Hz

Because `fc/fs` is then a constant, and so are the coefficients. There is no
runtime design step, no `tanf()`, and no way for the coefficients to be correct
at one divider setting and wrong at another. Selecting a corner becomes an
integer table index rather than a computation.

> **Corrected during implementation.** This section originally went on to claim
> that the index being a single 32-bit store made selection atomic "on the same
> terms as every other cross-context field in this firmware". That does not
> follow. Making the corner a ratio removed the need to *compute* coefficients;
> it did not remove the need to *install* them. The section still has to end up
> holding five of them, so either the interrupt indexes the table on every
> sample — a load and a branch in the hot path, on every channel — or something
> outside the interrupt copies them in, which is five stores and needs the
> interrupt masked.
>
> The implementation takes the second: the coefficients live in the instance,
> and `ADC_SetFilterCorner()` masks `DMA1_Stream0_IRQn` for the few hundred
> nanoseconds it takes to install a new set and re-prime. The per-sample path
> costs nothing at all — the interrupt is byte-identical with the feature
> present — and the same mask was already there for priming.

The table is fifteen entries, `F_ADC/4` to `F_ADC/512`, spaced roughly half an
octave — alternating ×1.5 and ×1.333, the same series the reachable ADC divider
range already uses. It began as five, one per octave; it was widened when the
corner became operator-selectable, because a coarse grid an operator has to
choose from is a different thing from a fixed value firmware picks.

| entry | b0 = b2 | b1 | a1 | a2 | pole radius | Hz at default F_ADC |
|---|---|---|---|---|---|---|
| `F_ADC/4` | 0.292893219 | 0.585786438 | 0.000000000 | −0.171572875 | 0.4142 | 1875.0 |
| `F_ADC/6` | 0.155051026 | 0.310102051 | 0.620204103 | −0.240408206 | 0.4903 | 1250.0 |
| `F_ADC/8` | 0.0976310729 | 0.195262146 | 0.942809042 | −0.333333333 | 0.5774 | 937.5 |
| `F_ADC/12` | 0.0494899563 | 0.0989799125 | 1.27963242 | −0.47759225 | 0.6911 | 625.0 |
| `F_ADC/16` | 0.0299545822 | 0.0599091644 | 1.45424359 | −0.574061915 | 0.7577 | 468.8 |
| `F_ADC/24` | 0.0144014403 | 0.0288028807 | 1.63299316 | −0.690598923 | 0.8310 | 312.5 |
| **`F_ADC/32`** | 0.00844269293 | 0.0168853859 | 1.72377617 | −0.757546944 | 0.8704 | 234.4 |
| `F_ADC/48` | 0.00391612666 | 0.00783225332 | 1.81534108 | −0.831005589 | 0.9116 | 156.2 |
| `F_ADC/64` | 0.00225158266 | 0.00450316531 | 1.86136115 | −0.870367477 | 0.9329 | 117.2 |
| `F_ADC/96` | 0.00102321764 | 0.00204643528 | 1.90750163 | −0.911594497 | 0.9548 | 78.1 |
| `F_ADC/128` | 0.000582076134 | 0.00116415227 | 1.93060643 | −0.932934732 | 0.9659 | 58.6 |
| `F_ADC/192` | 0.000261652695 | 0.00052330539 | 1.95372795 | −0.95477456 | 0.9771 | 39.1 |
| `F_ADC/256` | 0.000148021987 | 0.000296043973 | 1.96529337 | −0.965885461 | 0.9828 | 29.3 |
| `F_ADC/384` | 6.61655435e-05 | 0.000132331087 | 1.976861 | −0.977125662 | 0.9885 | 19.5 |
| `F_ADC/512` | 3.73251989e-05 | 7.46503979e-05 | 1.98264542 | −0.982794719 | 0.9914 | 14.6 |

**Why it stops at `F_ADC/512`**, and this is a float32 limit rather than a
control one. The DC gain is `(b0+b1+b2)/(1−a1−a2)`, and that denominator is a
cancellation of coefficients approaching 2: 1.17 at `F_ADC/4`, 1.5e−04 at
`F_ADC/512`. A last-bit rounding of `a1` is divided by it on the way to the
gain, so the table's DC gain error runs from nothing to 6e−05 across the range —
still eighty times better than the AD7606C's own 0.5% gain error. One step
further, at `F_ADC/768`, it reaches 4e−04 and the worst case the rounding allows
exceeds the ADC's error outright. Going narrower honestly means storing the
section differently, which is its own piece of work with its own arithmetic to
prove.

The literals carry **nine significant digits**, not nine decimal places. float32
needs nine to round-trip, and `b0` at `F_ADC/512` is 3.7e−05: written to nine
decimal places it keeps five significant digits and lands two hundred ulps from
the design. The first draft of this table did exactly that, and the harness
caught it.

Pairing entry `F_ADC/(8M)` with the regulation divider M keeps the corner at
`F_LOOP/8` for every M, which holds both the phase budget and the decimation
margin constant as the loop rate moves:

| entry | M | lag at 0.053·F_LOOP | droop | worst fold-in | boxcar of equal lag |
|---|---|---|---|---|---|
| `F_ADC/8` | 1 | 34.7° | −0.12 dB | n/a (no decimation) | N ≈ 5 |
| `F_ADC/16` | 2 | 36.0° | −0.14 dB | −51.7 dB | N ≈ 9 |
| `F_ADC/32` | 4 | 36.3° | −0.14 dB | −35.9 dB | N ≈ 16 |
| `F_ADC/64` | 8 | 36.4° | −0.14 dB | −33.7 dB | N ≈ 31 |
| `F_ADC/128` | 16 | 36.4° | −0.14 dB | −33.3 dB | N ≈ 62 |

The corner moving in Hz when the operator changes `ADC_FREQ_DIVIDER` is not a
regression: the boxcar's 16 *samples* of memory is rate-relative in exactly the
same way. What is rate-relative is what has to be, and the physical resonance
rejection then varies with the sample rate — as it does for any digital filter on
a variable-rate stream, and as it already does today:

| ADC divider | F_ADC | image of 12.7 kHz | boxcar N=16 | biquad `F_ADC/32` |
|---|---|---|---|---|
| 16 | 15000 | 2300 Hz | −17.5 dB | −29.0 dB |
| **32** | **7500** | **2300 Hz** | **−33.2 dB** | **−46.6 dB** |
| 48 | 5000 | 2300 Hz | −24.9 dB | −76.2 dB |
| 64 | 3750 | 1450 Hz | −28.7 dB | −57.4 dB |
| 96 | 2500 | 200 Hz | −14.3 dB | −16.7 dB |
| 128 | 1875 | 425 Hz | −21.1 dB | −37.7 dB |

The biquad is ahead at every reachable setting.

## Alternatives rejected

**Keep the boxcar.** It is not bad, and two of its properties are genuinely good:
it has exact nulls at every multiple of the output rate, and its 16-sample memory
is rate-relative for free. Rejected because its headline −33.6 dB at 12.7 kHz is a
sinc null it happens to be sitting in, not a property it holds. Swept across the
L/C tolerance band the resonance can actually occupy — 10.6 to 15.9 kHz for ±20%
on each part — the boxcar's median rejection is **−24.0 dB** and the biquad's is
**−38.8 dB**. The boxcar's advantage evaporates the moment a real capacitor is
soldered on; the biquad's does not depend on luck.

The sweep is uniform in frequency over 10,583 to 15,875 Hz, and saying so matters
for this figure alone: the biquad's response is steep across that band, so
rounding the endpoints to 10.6k/15.9k moves its median by 0.31 dB, while the
boxcar's is flat there and reproduces to the digit however the sweep is set up.
The 14.7 dB gap between them is what the decision rests on, and that is not
sensitive to any of it. (This entry read −38.2 dB while the decision was being
written and was corrected to the harness's figure during implementation; it is
the only number in this ADR that moved.)

**A first-order IIR.** The obvious cheap answer, and the one this decision was
tested hardest against. At matched phase it beats the boxcar by 1.2 dB on worst
fold-in while adding **2.1 dB of in-band droop at the crossover** — a gain error
the PI then has to be retuned around. It is not worth a change to the measurement
chain to move a number by one decibel and acquire a new problem. Its real
advantages are elsewhere: one state word, trivial runtime redesign, and it stays
sane in fixed point. None of those is a constraint here, and none of them is worth
15 dB.

**A longer boxcar.** Reaching the biquad's −35.9 dB needs roughly N = 160, which
is 10.6 ms of group delay — 382° at 100 Hz. The loop does not have it.

**Designing coefficients at runtime from a corner in Hz.** The first design this
decision went through. It needs `tanf()` in the housekeeping path, a five-float
coefficient set published across contexts (so a two-slot ping-pong, as the duty
command uses), and a bump in the filter output whenever the operator changes the
corner. All of that disappears if the corner is a fraction of the sample rate,
and nothing is lost — the reachable corners are the table entries, and an operator
who wants a corner between them wants a different loop, not a different filter.

**Linking CMSIS-DSP and using the real `arm_biquad_cascade_df2T_f32`.** Would be
the right answer if this were a filtering-heavy application. It is not; the module
is thirty lines. Rejected mainly because the current file has already created the
hazard this would resolve badly: it defines the CMSIS *names* with a different
signature and a different struct layout, so linking the real library is a
duplicate-symbol trap and, worse, a silent-layout trap if it ever linked. The
names are being changed regardless of this decision.

**Leaning on the AD7606C's own oversampling.** Attractive because it filters
*before* the sampling that aliases, which is the only place a digital filter can
touch content above 3.75 kHz. It does not reach. From the `tconv_max` table in
`AD7606.c` the internal conversion rate works out to about 790 kHz, so the
configured OSR_4 gives −0.06 dB at 12.7 kHz and 20 dB would need OSR ≈ 256 — a
324 µs conversion inside a 133 µs sample period. Worth enabling for its SNR, which
is separate work; it is not the anti-alias answer. Note also that
`AD7606C_param.oversampling.os_ratio` is set to OSR_4 but `ad7606_init()` is
commented out, so no oversampling setting has ever reached the part.

**An analog pole at the ADC input.** Not rejected — deferred, and it is the only
thing that addresses the limitation below.

## Why this one is floating point, when ADR 0002 said fixed

ADR 0002 put the duty modulator in Q32 and made a point of the interrupt doing no
floating point. This decision does the opposite in a different interrupt, and the
difference is worth stating so it does not read as a contradiction.

The modulator fires 240,000 times a second. This filter runs in the ADC handler at
7,500, which is 32× slower, and that handler already executes floating point on
one invocation in four when it dispatches `Regulator_Update()` — so the lazy FPU
context save that ADR 0002 was avoiding is already being paid on this path. The
remaining cost is the actual register save on the three-in-four samples that
currently skip it, under 0.04% of the core.

The exactness argument also runs the other way here. The modulator's fixed-point
form was chosen because an arithmetic shift *is* `floor()` and the residue is
provably in `[0,1)`. A biquad has no such identity to gain. What it has instead is
a pole radius of 0.8704 at the default entry and 0.9659 at the narrowest, where a
fixed-point direct-form II section starts needing a wide accumulator and careful
scaling to avoid limit cycles, and float32's 24-bit mantissa needs neither.

The measured cost settles it. Compiled with the project's own flags for
cortex-m7 / fpv5-d16, the biquad across all eight channels is **148 instructions
per ADC sample** — against a 588-cycle handler and a 64,000-cycle deadline.

Per channel that is 18 instructions, fully unrolled with no loop overhead: eight
`vldr` for the five coefficients, two state words and the raw count; three `vstr`
for the two state words and the published output; one `vcvt.f32.s32`; and six
floating-point operations — three `vfma.f32`, two `vmul.f32` and one `vadd.f32` —
for five products and three sums.

(The figure was 131 while this decision was being written, counting the
arithmetic alone. The arithmetic came in at 132; the other 16 are the per-channel
`vcvt` and output store, which the estimate had not counted. Both figures are
from the real toolchain; the newer one is of the loop as `ADC.c` actually runs
it.)

## Consequences

- `read_ADC()` on CM7 stops averaging. The boxcar, `REGULATOR_ADC_AVERAGE_SAMPLES`
  and its rationale comment go away, and the corrected alias arithmetic is
  recorded in their place. CM4's own `read_ADC()` reads the shared ring directly
  and is untouched.
- The filter runs on **all** `ADC_CHANNELS`, not only the two the regulator uses.
  Eight channels cost 148 instructions and two cost about 40; both are noise
  against the handler's budget, and a per-channel enable would add a branch to the
  ISR and a configuration surface in exchange for nothing measurable.
- Filtered values are published to a **separate array**. They are not written back
  into `ADC_buff`: CM4 reads that ring for the datastream and the console, and
  `copy_ADC_sample()` feeds it verbatim. Raw stays raw.
- The filter state is written and read entirely inside `DMA1_Stream0_IRQHandler` —
  `Regulator_Update()` is dispatched from it — so there is no cross-context access
  at all, and therefore no `volatile` and no barrier on the state. The published
  output array is single-writer per the `ADC_data.h` convention.
- The filter needs priming when the regulator is enabled, alongside
  `controller_reset()` and `PWM_ResetModulator()`. Priming to the current sample
  rather than to zero is not optional: from zero state, a 234 Hz biquad presents
  Vout climbing from 0 V for about 10 ms, and the integrator winds against it.
- CPU cost: **148 instructions measured**, and an estimated 110–165 cycles per ADC
  sample — roughly +20% on the 588-cycle plain ADC interrupt and about 0.2% of the
  core. The instruction count is from the real toolchain at the real flags; the
  cycle range derived from it is **not measured**.
- The corner is **operator-selectable**, through `FEEDBACK_FILTER_DIVIDER` — the
  divisor of `F_ADC` the corner should sit at, snapped to the nearest table
  entry, with **0 meaning the automatic `F_ADC/(8M)` rule**. That rule remains
  the default and is what this decision's phase budget is sized around; the
  register exists so commissioning can move the corner against measurements
  rather than against a rebuild. `FEEDBACK_FILTER_FREQUENCY` reports what was
  actually applied, which is the only way to see the result of the snap, and it
  moves with `F_ADC` because the corner is a ratio.

  Changing it while the supply runs is **bump-free**: each section is re-primed
  from its own current output, so the value the loop reads is continuous and only
  its bandwidth moves. Narrow enough a corner will still destabilise the loop —
  the register is a commissioning tool, not a safe range. Against this, ~250 cycles of boxcar leave
  `Regulator_Update()`, so the total is expected to fall slightly. ADR 0002's
  experience with exactly this kind of instruction-count prediction — right to
  within 2%, for two offsetting reasons — is the reason this is labelled a
  prediction until the rig says otherwise.
- `filter.h`'s unpopped `#pragma GCC diagnostic push` goes away. Until it does,
  every translation unit that includes it — all of `ADC.c` — is compiling with
  `-Wconversion`, `-Wsign-conversion` and `-Wunused-parameter` silently disabled.
  Turning them back on may surface pre-existing warnings in `ADC.c`; that is a
  finding, not a regression.

  **Measured on removal: nothing surfaced, and that is worth recording.** The
  CM7 build line is `-Wall` only — none of the three suppressed warnings was
  enabled in the first place, and `-Wunused-parameter` needs `-Wextra`. So the
  pragma was disabling diagnostics nobody had asked for, which makes it a latent
  trap rather than an active one: harmless today, and silently destructive the
  first time somebody turns `-Wconversion` on to audit this file. Removing it
  changed no warning in any of the four CM7 configurations. The one warning that
  did go away is the `-Wunused-variable` on `m_biquad_coeffs`, which `-Wall` had
  been reporting all along.

## The weak part of this decision

**Nothing on the 7.5 kHz stream helps near a multiple of 7.5 kHz.** 15.0 kHz is
exactly 2·F_ADC, so a resonance landing there aliases to DC and appears as an
offset no digital filter can distinguish from a real one. The widths of that blind
spot — the band where rejection is worse than 20 dB — are 860 Hz for the boxcar,
1460 Hz for the biquad and 2660 Hz for the first-order. The biquad's is the wider
of the first two: it is better everywhere except that it is worse at being
uselessly close to the fold.

Nominal resonance is 12.7 kHz and the ±20% tolerance band reaches 15.9 kHz, so
this is not a hypothetical. If the assembled filter measures near 15 kHz, the
answer is an analog pole at the ADC input or a different F_ADC, and no choice made
in this ADR changes that. The same applies to the switching ripple: 240 kHz is
exactly 32·F_ADC, so it aliases to DC by construction, and it is the CONVST phase
within the switching period — not any filter — that decides what that offset is.

**And the Q it is all sized against is an estimate.** The 12.7 kHz resonance and
its Q ≈ 12 come from the same estimate ADR 0002 flagged as the least well known
figure in this design. The biquad's margin over the boxcar is large enough that
the ordering does not depend on it. The absolute adequacy of either does.
