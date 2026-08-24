# CM7 interrupt timing — measured

On-rig cycle measurements of every interrupt on the CM7 fast path, taken with
the DWT instrumentation in `CM7/application/source/isr_profile.c`.

Until these were taken, nothing on this core had ever been timed. The only
figure that existed was ADR 0002's estimate for the modulator interrupt —
~160 ns per PWM period, roughly 4% of the core — derived from an instruction
count and labelled in the ADR itself as *"an instruction count, not a
measurement"*. `docs/procedures/duty-resolution-hardware-verification.md` §2.7
carried the measurement as an open action item. This closes it.

Unlike the other two folders here, there is no host harness: these numbers can
only come from the part. §2.7 of the procedure document is how to retake them.

## Conditions

| | |
|---|---|
| Build | CM7 **Release**, `-O3`, `ENABLE_ISR_PROFILING 1`, `-g3` added for symbol visibility |
| Core | 480 MHz, I-cache and D-cache **disabled**, `.text` in ITCM (zero wait states) |
| Time base | 240.000 kHz PWM, N = 32 → 7.500 kHz ADC, M = 4 → 1.875 kHz control loop |
| Readout | CubeIDE Live Expressions on `g_isr_profile[]` |
| Run length | 268,161,723 modulator interrupts = **1117 s (18.6 min)**, free-running, no halts |

One cycle is 2.0833 ns.

The run length is worth stating because two of these numbers are tail
statistics, and one of them had not converged.

## The numbers

Self time is CPU actually burned; elapsed includes being preempted by the
modulator. For the modulator itself, at NVIC priority 0, the two are identical
by construction.

| | | mean | worst | budget | worst / budget |
|---|---|---|---|---|---|
| `[0]` | modulator body | 33.29 cyc — **69.4 ns** | 57 cyc — 118.8 ns | 4.167 µs | 2.9% |
| `[1]` | modulator entry latency | 33.88 cyc — **70.6 ns** | 54 cyc — 112.5 ns | — | — |
| `[2]` | DMA1_S0 (ADC complete) self | 890.5 cyc — 1.855 µs | 29,731 cyc — **61.9 µs** | 133.3 µs | **46%** |
| `[3]` | └ HSEM_ADC spin | 35.06 cyc — 73.0 ns | 29,198 cyc — **60.8 µs** | — | — |
| `[4]` | └ `Regulator_Update` | 1080.1 cyc — 2.250 µs | 1114 cyc — 2.321 µs | 533.3 µs | 0.4% |
| `[5]` | EXTI1 (ADC BUSY) | 293.7 cyc — 612 ns | 332 cyc — 692 ns | 133.3 µs | 0.5% |
| `[6]` | DMA1_S1 (SPI2 TX) | 205.5 cyc — 428 ns | 257 cyc — 535 ns | 133.3 µs | 0.4% |

`[3]` and `[4]` are **nested inside** `[2]` — its 890.5 already contains both.
Adding them separately double-counts. The nesting checks out arithmetically: if
the regulator's 1080 runs on every 4th ADC sample, the mean is
(3 × 620 + 1699) / 4 = 890, against 890.5 measured.

### Load

| source | rate | mean cost | core |
|---|---|---|---|
| modulator | 240 kHz | 78.2 cyc | **3.91%** |
| ADC chain (`[2]`, incl. `[3]` + `[4]`) | 7.5 kHz | 890.5 cyc | 1.39% |
| EXTI1 | 7.5 kHz | 293.7 cyc | 0.46% |
| DMA1_S1 | 7.5 kHz | 205.5 cyc | 0.32% |
| | | | **≈ 6.1%** |

TIM5 (HAL tick, 1 kHz, priority 15) is not instrumented and is negligible.

## What the numbers say

**ADR 0002's estimate was right.** The modulator body alone is only 33 cycles —
cheaper than 48 instructions implies, because the M7 dual-issues out of
zero-wait ITCM. But the cost that matters is entry + body + exit:

```
  33.88  entry latency          measured, from HRTIM CNTxR
  33.29  body                   measured, from DWT CYCCNT
 ~11     exception exit         not directly measurable
 ------
 ~78.2 cycles = 163 ns per PWM period = 3.91% of the core
```

The ADR guessed ~160 ns and ~4%. **Replace the estimate with 163 ns / 3.9%.**

There is an independent confirmation of this in the same data set, arrived at
from the opposite direction. `[2].interference_max / preempts_max` =
1738 / 22 = **79.0 cycles per preemption** — the modulator's full round-trip
cost as measured by its *victim* rather than by itself. Two unrelated
measurements, one from the modulator's own bracket and one from the ADC
handler's, agree to within a cycle.

**The three fast handlers are boring, which is the desired result.** EXTI1,
DMA1_S1 and `Regulator_Update` all sit under 0.5% of their budgets with a 3–13%
spread between mean and worst case. The float PI loop in particular — the thing
most likely to be expensive, and the one deliberately *not* written FP-free —
costs 2.25 µs against a 533 µs period. It is not a problem and does not need to
become one.

**The modulator's entry latency is bounded and small**: mean 33.9, worst 54
counts. See the first gotcha below — an earlier run said 1082, and that was an
artefact, not a measurement.

## The one real finding: the HSEM spin is unbounded

`CM7/application/source/ADC.c:106`, inside the priority-1 ADC interrupt:

```c
while (HAL_HSEM_FastTake(HSEM_ADC) == 1){}
```

Uncontended it costs 35 cycles — 73 ns, nothing. The tail is the problem:

| observation window | `[3].max` |
|---|---|
| 82 s | 24,928 cyc — 51.9 µs |
| **1117 s** | **29,198 cyc — 60.8 µs** |

A 13× longer window produced a 17% higher maximum. A bound imposed by a
deterministic critical section would have plateaued; this has not.

It is also worse than that table shows. `preempts_max` and `interference_max`
were not cleared between the two runs, so they preserve the worst event seen
across both: `[2].preempts_max` = **22**, meaning one ADC interrupt was
preempted by the modulator 22 times, which requires 22 × 4.167 µs ≈ **92 µs** of
elapsed time — 69% of the 133.3 µs ADC deadline. (`interference_max` 1738
corroborates it: 1738 − 22 × 33 = 1012, ÷ 22 = 46, the overhead constant.)

`[2].max` 29,731 ≈ `[3].max` 29,198 + ~530 of real work. **The ADC handler's
worst case is the semaphore wait, essentially in its entirety.**

### How often

The floor is 35 cycles, so a run of 8,380,265 samples with no contention would
sum to 293,309,275. The measured `sum` is 293,813,944 — an excess of ~504,700
cycles. At ~29,000 cycles per contended event that is **roughly 17 events in
18.6 minutes, about one a minute**, each stealing 50–90 µs from the control
loop.

### Why it matters, and why it is not urgent

It does **not** cause modulator underruns: the modulator is priority 0 and
preempts straight through the spin. `SHARED.modulator_underruns` stayed at 0.

The exposure is the ADC deadline. `DMA1_S0` must finish inside 133.3 µs or the
next sample's DMA completion is missed. The worst observed is ~92 µs, leaving
31% margin — against a maximum that rises with observation time. CM4 takes the
same semaphore from task context, and nothing bounds how long it holds it.

The next question is what CM4 is doing while it holds `HSEM_ADC` — the SD-card
logger and the datastream tasks both touch `ADC_buff` under it.

## Five things to know when reading these numbers

- **Halting the debugger destroys the entry-latency reading.** An earlier run
  reported `[1].max` = 1082 counts (2.25 µs). It is an artefact: the HRTIM
  counter keeps running while the core is stopped, so the first interrupt after
  a resume reads a huge `CNTxR`. Free-running for 13× as long produced 54. DWT
  deltas do *not* suffer from this — `CYCCNT` stops with the core — so only
  slot `[1]` is affected. **Take latency numbers from an uninterrupted run.**

- **The instrumentation more than doubles the handler it measures.** The bracket
  takes `HRTIM1_TIMA_IRQHandler` from 32 instructions to 76 on Release `-O3`.
  It sits *outside* the measured span, so the 33-cycle body figure is clean —
  but the instrumented build burns ~5.1% of the core on the modulator where
  production burns 3.91%.

- **`g_isr_profile_overhead_cycles` defaults too low.** Its boot calibration
  assumes 22 cycles for exception entry *and* exit, but entry alone measures
  33.88. The default lands at 46; it should be ~69 (24 bracket + 34 entry + ~11
  exit). Preemption is therefore under-charged, which makes `self` for slots
  `[2]`–`[6]` slightly **over**-stated. It is writable at runtime — correct it
  in Live Expressions, no rebuild. The means above are unaffected at the quoted
  precision; `[2].max` would fall by roughly 22 × 23 ≈ 500 cycles (1 µs).

- **Live Expressions reads are neither atomic nor simultaneous.** The 64-bit
  `sum` can tear across its two words — re-read if a mean looks absurd. Slots
  read in different screenshots are from different instants: here `[0]`–`[3]`
  are 14.6 s older than `[4]`–`[6]`. Ratios only hold within one capture. Within
  a capture they are exact: `[0].count / [2].count` = 32.00 (= N) and
  `[5].count / [4].count` = 4.00 (= M).

- **Clear the statistics with `isr_profile_reset()`, not by hand.** Zeroing
  fields individually in Live Expressions leaves them covering different
  windows. It shows in this data: `[0].max` = 57 against `[0].elapsed_max` = 51,
  although both are written from the same value on the same line — a 57-cycle
  event landed between the two manual writes.

## Reproducing

`docs/procedures/duty-resolution-hardware-verification.md` §2.7 is the
procedure. In short: set `ENABLE_ISR_PROFILING` to 1 in
`Common/header/application_config.h`, add `-g3` to the Release configuration
(Project Properties → C/C++ Build → Settings → **Configuration: Release** →
MCU/MPU GCC Compiler → Debugging → Maximum), build and flash Release with a
downloading launch configuration, then watch `g_isr_profile` in Live
Expressions.

**Check `g_isr_profile_dwt_ok == 1` before reading anything.** `TRCENA` alone
does not always start the DWT counter on Cortex-M7; if it did not start, every
field reads zero and it looks exactly like a firmware bug.

Confirm the readout is real before trusting it: `[0].count` and `[1].count` are
incremented on adjacent lines and must track each other, and `elapsed_max` can
never fall below `elapsed_last`. If either fails, the symbols do not match the
image on the chip.

Set `ENABLE_ISR_PROFILING` back to 0 before committing.

## Appendix — raw capture

1117 s run, `[0]`–`[3]` and `[4]`–`[6]` captured 14.6 s apart.

| field | `[0]` mod | `[1]` lat | `[2]` S0 | `[3]` hsem | `[4]` reg | `[5]` exti | `[6]` S1 |
|---|---|---|---|---|---|---|---|
| `count` | 268,161,723 | 268,163,894 | 8,380,200 | 8,380,265 | 2,122,478 | 8,489,956 | 8,489,989 |
| `last` | 33 | 34 | 589 | 35 | 1080 | 300 | 195 |
| `max` | 57 | 54 | 29,731 | 29,198 | 1114 | 332 | 257 |
| `sum` | 8,927,519,298 | 9,084,883,936 | 7,462,210,495 | 293,813,944 | 2,292,542,223 | 2,493,821,831 | 1,744,981,945 |
| `elapsed_last` | 33 | 0 | 1825 | 35 | 1080 | 284 | 207 |
| `elapsed_max` | 51 | 0 | 30,995 | 30,383 | 1114 | 332 | 257 |
| `interference` | 0 | 0 | 79 | 0 | 0 | 0 | 0 |
| `interference_max` | 0 | 0 | 1738 | 1659 | 79 | 0 | 79 |
| `preempts_max` | 0 | 0 | 22 | 21 | 1 | 0 | 1 |

Zeros in `[0]` and `[1]` for the preemption fields are by design: nothing
preempts priority 0, and elapsed/interference are meaningless for a latency
reading. `interference_max` and `preempts_max` were not cleared before this run
and carry the worst event from the preceding 82 s run.

Earlier 82 s run, for the tail comparison in the HSEM section:

| | `[2]` S0 | `[3]` hsem |
|---|---|---|
| `count` | 416,783 | 611,748 |
| `max` | 26,114 | 24,928 |
| `elapsed_max` | 27,220 | 25,955 |
| `sum` | 371,764,602 | 21,461,022 |
| `preempts_max` | 14 | 13 |
