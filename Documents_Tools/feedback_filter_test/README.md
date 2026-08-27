# Feedback anti-alias filter host test harness

Runs the biquad module behind the voltage loop's feedback natively, so its
numbers can be measured rather than reasoned about.

It compiles **the real firmware module** — `CM7/application/source/biquad.c` —
against the **real configuration header**, `Common/header/timebase_config.h`. Not
a copy and not a reimplementation. What is checked against is derived
independently, in double precision, from the bilinear Butterworth definition and
from `H(z)` evaluated on the unit circle.

The reasoning it exists to keep honest is in
[`docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md`](../../docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md).
Every table in that ADR is reproduced here and gated: if somebody changes the
coefficient table, the crossover assumption or the control-band width, the ADR
stops being true and this stops passing on the same afternoon.

## Running it

From WSL or any Linux/macOS shell with gcc or clang:

```sh
./build.sh          # build every variant, run everything
./build.sh clean    # remove binaries and the generated CSVs
CC=clang ./build.sh # use a different compiler
```

Exit status is 0 only if every check passes, so it works as a regression gate.
A full run takes about a minute.

**Sixteen binaries** are built — `ff` at the shipped default plus `ff_fsN` for
every one of the fifteen table entries — so the module's *compile-time*
parameter, which entry is the default, is under test too and not just its
shipped value. Most families sweep the whole table regardless of the default;
what the variants exercise is each default's own reachability, the
`biquad_init()` fallback, and the `_Static_assert`s.

The two ends are the interesting ones. `ff_fs4` is the widest corner, a quarter
of the sample rate, where the bilinear pre-warp is 27% and the step response
overshoots 12%. `ff_fs512` is the narrowest, where the poles sit at 0.9914 and
the float32 conditioning families stop being a formality.

The harness needs C11 rather than C99, for `_Static_assert` — which is the whole
reason a filter order the module does not implement cannot be selected silently.
The firmware itself builds `-std=gnu11`.

## What it produces

1. **The coefficient table**, all fifteen rows, printed with each entry's design
   ratio, its corner in Hz at the default timing chain, its pole radius, its
   coefficient-sum residual and its DC gain error.
2. **Tables** — the measured response against `H(e^jω)` with the conditioning
   bound beside it; priming exactness against all four FMA contraction models;
   the step response against its own design and against the analog prototype;
   ADR 0003's matched-phase, `fs/(8M)` and ADC-divider tables; the component
   tolerance sweep; the blind-spot widths; the measurement chain in the time
   domain; all thirty reachable divider combinations; and what the first loop
   iteration reads on enable, primed and from reset.
3. **`filter_response.csv`** — magnitude and phase of every entry plus the
   16-sample boxcar, 2001 points from DC to Nyquist, for plotting.
4. **`chain_foldin.csv`** — nine tones through the full chain, with the image
   each produces at `F_ADC` and at `F_LOOP`.
5. **Check families B1–B18 and A0–A13**, about 23,700 cases.

## The check families

### The module

| | |
|---|---|
| **B1** | Every coefficient matches a bilinear Butterworth designed here, in double, at the entry's ratio — the check that catches a table designed for the wrong sample rate |
| **B2** | The measured −3 dB point lands on the ratio the enumerator names |
| **B3** | DC gain is unity to the bound float32 coefficients allow, and the five coefficients sum to one |
| **B4** | Both poles strictly inside the unit circle, for every entry |
| **B5** | The module's **measured** impulse response matches `H(e^jω)` across the band |
| **B6** | …and so does its phase, which is what actually catches a sign-convention error |
| **B7** | Primed, the first output is the input **bit for bit**, over every raw count the 18-bit ADC can produce |
| **B8** | The primed state is a steady state over 200,000 samples, against a bound derived from the DC gain error and the section's own conditioning |
| **B17** | Priming is exact under **both** FMA contractions the module allows — see below, this is the one that found something |
| **B9** | Reset starts from nothing and is measurably not a prime |
| **B10** | The step response matches the independently designed section, sample for sample |
| **B11** | …and that design behaves like the Butterworth it came from |
| **B12** | Bounded input gives bounded output, against the L1 norm of each entry's own impulse response |
| **B13** | Zero input decays below the smallest normal float — no limit cycle |
| **B14** | The divisor table is strictly increasing, in steps between 1.3× and 1.6× |
| **B15** | A requested divisor picks the **geometrically** nearest entry, and clamps at both ends |
| **B16** | The `fs/(8M)` rule maps the regulation divider to the paired entry, rounding non-powers-of-two down |
| **B18** | An out-of-range corner falls back to the default rather than reading off the end of the table |

### The filter's purpose

| | |
|---|---|
| **A0** | The nominal 12.7 kHz is the stated L and C, rounded |
| **A1** | ADR 0003's matched-phase table reproduces — five figures for each of three filters |
| **A2** | The 15.8 dB advantage at matched phase, and the 22° available at matched rejection |
| **A3** | The `fs/(8M)` rule holds the crossover phase as M moves |
| **A4** | Rejection across the six reachable ADC dividers reproduces |
| **A5** | The biquad is ahead of the boxcar at every one of them |
| **A6** | Median rejection across the component tolerance band |
| **A7** | The blind-spot widths around multiples of `F_ADC` |
| **A8** | The time-domain chain agrees with the frequency response |
| **A9** | A tone reaches the loop at the frequency the fold predicts — 12.7 kHz → 2300 Hz → 425 Hz |
| **A10** | The crossover lag stays near 36° for all thirty divider combinations |
| **A11** | Fold-in rejection never falls below the boxcar's at any of them |
| **A12** | Primed, the first loop iteration reads what the boxcar would |
| **A13** | From reset it does not, by a margin nobody could mistake for noise |

## Which figures are computed, which are measured, and to what tolerance

Nothing in this harness has been near hardware. Two words get used carefully in
consequence, and the distinction is not cosmetic — ADR 0002's cautionary tale is
a cycle prediction that came within 2% of the rig for two offsetting wrong
reasons.

| | |
|---|---|
| **Measured** | Obtained by *running* something. The module's impulse and step responses (running `biquad_step()`), the chain figures (running the module sample by sample in the time domain), the priming results, and the instruction counts (`objdump -d` on the real cross-toolchain at the project's own flags). |
| **Computed** | Evaluated from a closed form in double precision — `H(e^jω)` on the unit circle, a bilinear Butterworth design, a boxcar's DTFT. Every *expected* value is of this kind, derived independently rather than read back out of the module. |
| **Estimated** | Derived from a measured quantity by an argument that has not itself been checked. In this harness that is exactly one class of number: **cycle counts**, inferred from instruction counts. They are labelled as estimates everywhere they appear. |
| **Not established here** | The output filter's 12.7 kHz resonance and its Q ≈ 12. Both are estimates inherited from ADR 0002, and everything in ADR 0003 is sized against them. Only `docs/procedures/feedback-anti-alias-hardware-verification.md` closes that, and it has not been run. |

### Tolerance on each regenerated table, and why

Every ADR 0003 table is reproduced and gated. The tolerances are not uniform,
because the figures are not equally well conditioned:

| table | tolerance | why that number |
|---|---|---|
| Matched-phase comparison (A1) | 0.15 dB, 0.15° | The ADR quotes one decimal place, so half a unit in the last place is the most that can be asked. All fifteen figures land well inside it. |
| The 15.8 dB advantage (A2) | 0.2 dB | A difference of two figures each good to 0.15 dB. |
| Lag at matched rejection (A2) | 0.3° | Found by bisection on the corner, so it carries the tolerance of the fold-in figure it solves against. |
| `fs/(8M)` pairing (A3) | 0.15 dB, 0.15° | As A1. |
| Equal-lag boxcar length (A3) | ±0.6 taps | The ADR states these as `N ≈ 5 / 9 / 16 / 31 / 62`; a boxcar has no fractional length, so anything under a whole tap either way confirms the rounding. |
| ADC divider sweep (A4) | 0.15 dB | As A1. Sensitive to the resonance figure — see A0. |
| Tolerance-band median (A6) | 0.15 dB boxcar, **0.8 dB** biquad | The one asymmetric tolerance in the harness, and the one figure in ADR 0003 that had to be corrected. The biquad's response is steep across this band, so the median moves 0.31 dB on rounding the endpoints from 10583/15875 to 10.6k/15.9k alone; the boxcar's is flat there and reproduces to the digit. What is gated tightly instead is the **difference**, ≥ 14.0 dB, which is the claim the decision rests on and is not sensitive to any of it. |
| Blind-spot widths (A7) | ±25 Hz | Quoted in the ADR to two significant figures (860 / 1460 / 2660 Hz). |
| Chain vs frequency response (A8) | 0.05 dB | Two routes to the same quantity through the same coefficients; only float32 noise separates them, and the observed gap is far smaller. |
| Fold arithmetic (A9) | ±5 Hz at F_ADC and F_LOOP, ±1 Hz on the measured phase advance | The fold is exact arithmetic; the tolerance covers the rounding of 12.684 kHz to 12.7 kHz, which A0 pins separately. |
| Nominal resonance vs L and C (A0) | ±50 Hz | 4.7 µH and 33.5 µF resonate at 12,684 Hz and the ADR rounds to 12,700. The tolerance admits the rounding and nothing more — which matters, because 16 Hz at F_ADC moved ten of the twelve divider-sweep figures out of tolerance when the harness first used the unrounded value. |

Module-side tolerances are **derived per entry rather than chosen**, because a
flat number across a table spanning pole radii 0.41 to 0.99 would really be a
test of which entry it was applied to. Families B5, B8 and B10 all scale with
`1/(1−r)²`, the section's own conditioning — a factor of 3 at `fs/4` and 13,500
at `fs/512` — and B3's DC-gain bound scales with `1/(1−a1−a2)`. Each is printed
beside the measured value so the real margin is visible rather than hidden
behind the bound; the observed figures sit 20× to 500× inside them.

## What it cost

Measured from the project's own cross-toolchain at the project's own flags —
`arm-none-eabi-gcc 14.3.rel1`, `-mcpu=cortex-m7 -mfpu=fpv5-d16 -mfloat-abi=hard
-O3 -std=gnu11` — by counting instructions in `objdump -d`. Reproduce it by
compiling a translation unit that steps the filters the way `ADC.c` does and
disassembling it.

| | instructions |
|---|---|
| `biquad_step` on **one** channel, input converted from a raw count and output stored | 22 |
| `biquad_step` on **all eight** channels, per ADC sample | **148** |
| the whole ADC DMA-complete callback, publish and filter together | 191 |

The callback figure is the one to watch: it is **unchanged** by making the corner
operator-selectable. Installing a new corner happens outside the interrupt, under
a brief NVIC mask, so the per-sample path carries no branch and no table lookup.

Per channel the eight-channel loop is 18 instructions: 8 `vldr` (five
coefficients, two state words, one raw count), 3 `vstr` (two state words and the
published output), 1 `vcvt.f32.s32`, and 6 floating-point operations —
3 `vfma.f32`, 2 `vmul.f32`, 1 `vadd.f32` — for five products and three sums. GCC
unrolls it completely, so there is no loop overhead at all.

ADR 0003 predicted 131 instructions for eight channels. The 17 it did not count
are the `vcvt` that turns each raw count into a float and the store of each
filtered result; the arithmetic itself came in at 132, within one instruction of
the prediction. **The cycle figures derived from these are estimates, not
measurements** — ADR 0002 is the cautionary tale about the difference, and only
the profiling build on the rig settles it.

## Mistakes this harness made

Recorded because each one passed a plausible-looking test first, and because the
last one is the reason the module looks the way it does.

**Priming was exact for a reason nothing enforced.** This is the one worth
reading. Priming works because `b0*x` and `x - b0*x` cancel, and *how* they
cancel depends on whether each product is fused with the operation next to it —
one rounding or two. Written as ordinary C, that choice belongs to the optimiser,
and it can make it differently in `biquad_prime()` and `biquad_step()`, which sit
in different translation units and only ever meet by inlining. Three of the four
combinations are exact. The fourth — prime *not* fused while the step *is* —
returns the input off by one ulp for about one raw count in sixty.

Neither end of the toolchain could see it. An x86-64 host without FMA fuses
neither half, so the harness passed. Cortex-M7 at `-O3` fuses both, so the target
was correct. The property held on an agreement nothing was enforcing, and the
harness was reporting "exact, 655,360 of 655,360" the whole time. Family B17
models all four combinations explicitly with `fmaf()`; the module now names the
fused operation in both places, which on this target is the single `vfms.f32` and
`vfma.f32` the compiler was already emitting, so it costs nothing.

**The nominal resonance was taken from the L and C rather than from the ADR.**
4.7 µH and 33.5 µF resonate at 12,684 Hz; ADR 0003 rounds that to 12.7 kHz and
does its fold arithmetic there. Sixteen hertz. It moved ten of the twelve
divider-sweep figures out of tolerance, and at ADC divider 96 — where the image
lands at 200 Hz, right where both filters are near unity — it made the biquad
look *worse* than the boxcar and failed the ordering claim the whole decision
rests on. Family A0 now pins the rounding down so it stays a rounding.

**A bisection ran the wrong way.** Solving for the corner that matches the
boxcar's *rejection* rather than its phase, the comparison was inverted, so the
search converged on the narrowest corner in the interval instead of the matching
one. It reported that the biquad needed 3.4° of lag against the boxcar's 36°
rather than 14.0°. The failure mode is worth noting: it made the change look
*better* than it is, which is the direction a test is least likely to be
questioned in.

**Tolerances were derived from the wrong residual.** The first version bounded
DC behaviour by how far the five float32 coefficients sum from one. That is
2.7e-08 at the narrowest entry — but the DC gain is `(b0+b1+b2)/(1-a1-a2)`, and
that denominator is 0.0023 there, so a last-bit rounding of `a1` arrives at the
gain multiplied by 430. The real error is 1.2e-05. Two families failed against a
bound that was four hundred times too tight, and the fix was to derive the bound
from the section's own conditioning rather than to widen it.

**The step response was judged against the wrong reference.** A second-order
Butterworth overshoots `exp(-π)` = 4.32%, and the widest table entry overshoots
5.54%. Nothing is wrong with it: the bilinear transform preserves the *frequency*
response, not the step response, and at `fs/8` the pre-warp is large enough to
show. The module is now checked against the independently designed section run in
double — which is what it is supposed to be — and the prototype's figure is
printed beside it as the sanity check on the design.

**"Decays to exactly zero" was too strong.** Several of the entries settle
into a two-ulp cycle among the denormals, around 1e-45, because at that scale the
products quantise and the recurrence stops shrinking. That is 41 decades below
one ADC count. The property that matters is that no *normal* float survives, and
that is what B13 gates; the residue is printed rather than hidden.

**A table literal was written to too few significant digits.** The fifteen-row
table was generated with `%.9f` — nine decimal *places*, which for `b0` at
`fs/512` is 3.7e−05 written as `0.000037325`: five significant figures, and two
hundred float32 ulps from the design. float32 needs nine *significant* digits to
round-trip. Family B1 caught it on the first run of the new table, because it
recomputes the design in double rather than comparing the table to itself. The
generator now emits `%.9g`.

That one also produced a compile error worth remembering: `%g` renders an exact
zero as `0`, so `a1` at `fs/4` — which is identically zero, because
`K = tan(π/4) = 1` makes `1 − K²` vanish — came out as the literal `0f`, which is
an integer with an invalid suffix rather than a float.

## One figure in ADR 0003 was corrected

Fourteen of the fifteen figures in the ADR's tables reproduced without any
adjustment, which is good evidence the definitions here are the ones it used.
The exception is the biquad's **median rejection across the component tolerance
band**: the ADR said −38.2 dB and this measures −38.75 dB, sweeping the resonance
uniformly in frequency over 10,583–15,875 Hz.

The figure is genuinely sensitive to how the sweep is set up — the biquad's
response is steep across that band, and merely rounding the endpoints to
10.6k/15.9k moves it 0.31 dB. The boxcar's is flat there and reproduces to the
digit at −24.0 dB. The ADR now carries −38.8 dB and states the definition. What
is gated tightly is the **difference**, 14.7 dB in the biquad's favour, because
that is the claim the decision rests on and it is not sensitive to any of this.
