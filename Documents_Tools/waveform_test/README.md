# Waveform generator host test harness

Runs the CM7 setpoint function generator natively so its numbers can be measured
rather than reasoned about.

It compiles **the real firmware module** — `CM7/application/source/waveform.c` — not
a copy and not a reimplementation. Everything it checks against is derived
independently, in double precision, from the mathematical definition of each shape.

## Running it

From WSL or any Linux/macOS shell with gcc or clang:

```sh
./build.sh          # build all four variants, run everything
./build.sh clean    # remove binaries and the generated CSV
CC=clang ./build.sh # use a different compiler
```

Exit status is 0 only if every check passes, so it works as a regression gate.

Four binaries are built so the module's *compile-time* parameters are under test too,
not just their default values:

| binary | configuration |
|---|---|
| `tw` | defaults: 512-entry sine table, trapezoid ramp fraction 0.25 |
| `tw_ramp50` | ramp 0.5 — must collapse exactly onto the triangle |
| `tw_tbl256` / `tw_tbl1024` | 256 / 1024-entry tables — LUT error must scale as 1/N² |

## What it produces

1. **Worked example** — a per-sample trace of how one sine point is computed
   (`idx = acc >> 23`, `frac`, the two table entries, the interpolation) for a 2 Hz
   sine on a 3662 Hz loop.
2. **One complete cycle** — a readable slice of the 1831 samples.
3. **ASCII plots** of all six shapes.
4. **`waveform_cycle.csv`** — every sample of one cycle × six shapes, plus the exact
   sine and the error column, for plotting.
5. **Check families F1–F13**, ~1970 cases over a sweep matrix of seven regulation
   rates × a log/linear frequency spread × six shapes × amplitude/offset/phase sweeps.

## The check families

| | |
|---|---|
| **F1** | Frequency fidelity — increment matches the ideal rounded to nearest; realized frequency within half an increment LSB either side; measured period matches `ceil(2³²/inc)` |
| **F2** | Bounds — every sample inside `[offset−\|A\|, offset+\|A\|]` |
| **F3** | Shape identity — min/max/mean/RMS vs analytic values (sine `A/√2`, square `A`, triangle & saw `A/√3`, trapezoid `A·√(1−4r/3)`) |
| **F4** | Continuity — discontinuities occur only at phase events, in the right number; ramp slopes within analytic bounds |
| **F5** | Sine LUT accuracy — dense sweep of all table intervals against `h²/8` |
| **F6** | Phase semantics — round-trip, start value, latch-on-start, wrapping |
| **F7** | Mode semantics — OFF, restart on change, no restart on republish, bogus modes |
| **F8** | Degenerate inputs — `A=0`, `f=0`, negative amplitude, NaN/Inf/negative |
| **F9** | Exact accumulation — `phase == n·inc mod 2³²` over a simulated hour |
| **F10** | Q32 vs float32 accumulator drift, and the float32 stall floor |
| **F11** | Increment precision, double vs float32 |
| **F12** | Determinism — identical parameters give a bit-identical sequence |
| **F13** | Trapezoid segment structure |

## Two things to know when reading failures

Both bit the first version of this harness, and both were bugs in the *test*, not the
firmware:

- **Compare against the float32 value, not the double you typed.** The module is
  handed floats — that is all the datastream register interface carries. `rate/3` at
  915.5 Hz is 305.16666667 as a double but 305.16665649 as a float32; comparing
  against the double shows a spurious 1e−5 Hz "error".
- **The period is `ceil(2³²/inc)`, not `rate/f`.** They coincide only when the
  increment divides 2³² near-exactly. A window sized from `rate/f` can stop just
  before the wrap, and then the sawtooth appears never to snap back. Count the phase
  events instead of assuming a period.

`F5` can also measure a fraction of a percent *above* `h²/8`: that bound covers linear
interpolation alone, while the table entries and the interpolation are float32, which
adds roughly 1e−7.

## Requirements

C99, a libm, and nothing else. No POSIX, no platform headers. The module's one
target-specific line — the `dmb` memory barrier — is guarded with
`#if defined(__ARM_ARCH)` and degrades to a plain compiler barrier on the host, which
is all that is needed when publisher and consumer are on the same core.
