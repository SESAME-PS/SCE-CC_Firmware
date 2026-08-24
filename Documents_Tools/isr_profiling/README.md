# CM7 interrupt timing — measured

On-rig cycle measurements of every interrupt on the CM7 fast path, taken with
the DWT instrumentation in `CM7/application/source/isr_profile.c`.

Until these were taken, nothing on this core had ever been timed. The only
figure that existed was ADR 0002's estimate for the modulator interrupt —
~160 ns per PWM period, roughly 4% of the core — derived from an instruction
count and labelled in the ADR itself as *"an instruction count, not a
measurement"*. `docs/procedures/duty-resolution-hardware-verification.md` §2.7
carried the measurement as an open action item. This closes it.

It also found something nobody was looking for: an unbounded semaphore wait in
the ADC interrupt, which has since been removed. Both states are recorded below.

Unlike the other two folders here, there is no host harness: these numbers can
only come from the part. §2.7 of the procedure document is how to retake them.

## Conditions

| | |
|---|---|
| Build | CM7 **Release**, `-O3`, `ENABLE_ISR_PROFILING 1`, `-g3` for symbol visibility |
| Core | 480 MHz, I-cache and D-cache **disabled**, `.text` in ITCM (zero wait states) |
| Time base | 240.000 kHz PWM, N = 32 → 7.500 kHz ADC, M = 4 → 1.875 kHz control loop |
| Readout | CubeIDE Live Expressions on the `g_prof_*` globals |
| "before" run | 268,161,723 modulator interrupts = **1117 s (18.6 min)** |
| "after" run | 197,437,225 modulator interrupts = **823 s (13.7 min)** |

One cycle is **2.0833 ns**. Both runs free-running with no debugger halts.

Every run self-checks: `g_prof_modulator.count / g_prof_dma1_s0.count` = 32.00
(the ADC divider N) and `g_prof_dma1_s0.count / g_prof_regulator.count` = 4.00
(the regulation divider M). If either drifts, the readout is not what it claims.

---

## Before and after removing the ADC semaphore

`CM7/application/source/ADC.c` used to spin on hardware semaphore 1 around the
ADC buffer index, inside the priority-1 ADC interrupt, while CM4 could hold the
same semaphore from task context. It was removed — it guarded a single-writer,
single-copy-atomic index and excluded nothing. See `Common/header/ADC_data.h`.

| | before (1117 s) | after (823 s) | |
|---|---|---|---|
| **`g_prof_dma1_s0` worst (self)** | 29,731 cyc — **61.9 µs** | 2,001 cyc — **4.17 µs** | **14.9× better** |
| **`g_prof_dma1_s0` worst (elapsed)** | 30,995 cyc — 64.6 µs | 2,080 cyc — 4.33 µs | |
| ADC deadline used (133.3 µs) | 48.4% | **3.2%** | 51.6% → 96.8% margin |
| `preempts_max` | 22 | 1 | |
| `interference_max` | 1,738 cyc | 92 cyc | |
| `g_prof_dma1_s0` mean | 890.5 cyc | 860.5 cyc | the spin was rare |
| lock section mean † | 35.1 cyc | 286.3 cyc † | † different thing measured |
| lock section worst † | 29,198 cyc — 60.8 µs | 578 cyc — 1.20 µs | |
| `g_prof_modulator` mean | 33.29 cyc | 33.43 cyc | unchanged |
| `g_prof_mod_latency` mean / max | 33.88 / 54 | 34.00 / 54 | unchanged |
| `g_prof_regulator` mean | 1080.1 cyc | 1093.2 cyc | unchanged |
| `g_prof_exti1` mean | 293.7 cyc | 300.1 cyc | unchanged |
| `g_prof_dma1_s1` mean | 205.5 cyc | 193.5 cyc | unchanged |
| **total core load** | 6.08% | **6.04%** | |

† That slot was `ISR_PROFILE_HSEM_WAIT` before and measured **only the semaphore
spin**; it is now `g_prof_sample_publish` and brackets the whole shared-buffer
section — the 8-channel row copy, the barrier and the index publish. The means
are not comparable. The *worst cases* are, and that is the point: 60.8 µs of
waiting became 1.2 µs of work.

### The tail stopped growing, which is the actual result

The mean barely moved, because the spin was almost always trivial. What changed
is the shape of the worst case:

| observation window | worst case |
|---|---|
| **with the semaphore** | |
| 82 s | 26,114 cyc — 54.4 µs |
| 1117 s | 29,731 cyc — 61.9 µs |
| **without it** | |
| 106 s | 1,796 cyc — 3.74 µs |
| 240 s | 2,001 cyc — 4.17 µs |
| 823 s | **2,001 cyc — 4.17 µs** |

With the semaphore, a 13× longer window produced a 14% higher maximum — the
signature of a tail bounded by nothing. Without it, the maximum is **identical
at 240 s and 823 s**, to the cycle.

It has stopped growing because the worst case is now made of this core's own
scheduled work, and the arithmetic says exactly which work:

```
   588 cyc   a plain ADC interrupt (derived: mean 860.5 minus regulator/4)
 + 1093 cyc   the iteration that also runs the PI loop  -> 1681
 +   79 cyc   one modulator preemption                  -> 1760
                                          measured max:    2001
```

So the worst ADC interrupt is *"the one that ran the regulator and got preempted
once"*. `preempts_max` = 1 against an `elapsed_max` of 2,080 cycles — 1.04 PWM
periods — is consistent, and so are the nested sections. Nothing external is
involved any more, which is why it plateaus.

---

## Timing and headroom, per loop

Measured over the 823 s run. **Worst** is `elapsed_max` — wall-clock including
preemption, which is what has to fit inside the period.

| loop / section | rate | mean (cyc / µs) | worst (cyc / µs) | CPU | period used | f max | headroom |
|---|---|---|---|---|---|---|---|
| **Modulator** (HRTIM1_TIMA) | 240 kHz | 78 / 0.16 | 116 / 0.24 | 3.92% | 5.8% | **4.14 MHz** | 17× |
| └ entry latency | 240 kHz | 34 / 0.07 | 54 / 0.11 | 1.70% | 2.7% | 8.89 MHz | 37× |
| └ body | 240 kHz | 33 / 0.07 | 51 / 0.11 | 1.67% | 2.5% | 9.41 MHz | 39× |
| **ADC complete** (DMA1_S0) | 7.5 kHz | 860 / 1.79 | 2,080 / 4.33 | 1.34% | 3.2% | **231 kHz** | 31× |
| └ sample publish | 7.5 kHz | 286 / 0.60 | 578 / 1.20 | 0.45% | 0.9% | 830 kHz | 111× |
| └ `Regulator_Update` | 1.875 kHz | 1,093 / 2.28 | 1,234 / 2.57 | 0.43% | 0.5% | **389 kHz** | 207× |
| **ADC busy** (EXTI1) | 7.5 kHz | 300 / 0.63 | 331 / 0.69 | 0.47% | 0.5% | 1.45 MHz | 193× |
| **SPI2 TX DMA** (DMA1_S1) | 7.5 kHz | 194 / 0.40 | 244 / 0.51 | 0.30% | 0.4% | 1.97 MHz | 262× |
| | | | | **6.04%** | | | |

The core is **94% idle**.

The two indented rows under DMA1_S0 are **inside** it — its 860 already contains
both. Do not add them to the total.

### What "f max" means, and what it does not

`f max = 480 MHz / worst-case elapsed cycles`: the rate at which that handler's
worst case exactly fills its own period, leaving nothing. It is a **ceiling from
this core's timing alone**. Treat 70–80% of it as the usable figure.

**Three loops share the ADC rate.** EXTI1, DMA1_S0 and DMA1_S1 all fire once per
ADC sample, so raising F_ADC raises all three. The group is what binds:

| | worst per ADC sample | f max | at 80% |
|---|---|---|---|
| EXTI1 + DMA1_S0 + DMA1_S1 | 2,655 cyc — 5.53 µs | **181 kHz** | **145 kHz** |

So **the ADC chain could run about 24× faster than its current 7.5 kHz before
CPU timing became the limit** — but see the hardware caveats below, which bind
first.

**The regulator's 389 kHz is not reachable by itself.** It runs from the ADC
interrupt every M-th sample, so its ceiling is the ADC rate with M = 1, i.e.
7.5 kHz today and up to ~181 kHz if F_ADC were raised. The 389 kHz figure only
says the PI loop's own execution time is not what stops you.

**The modulator's 4.14 MHz is not reachable either, and CPU is not why.** F_PWM
= 480 MHz / `PWM_PERIOD_COUNTS`, and that same count *is* the duty resolution:

| F_PWM | period counts | duty quantum |
|---|---|---|
| 240 kHz (today) | 2000 | 0.05% |
| 480 kHz | 1000 | 0.10% |
| 3.43 MHz | 140 | 0.71% — the `timebase_period_counts_min()` floor |

The duty modulator recovers sub-count resolution, but the raw quantum still
halves every time the switching frequency doubles. **Resolution, not CPU, is the
constraint on F_PWM** — the CPU ceiling sits a factor of 17 above where you
would want to run anyway.

### Limits this measurement does not capture

`f max` is a CPU-and-deadline figure only. Before raising any rate, check:

1. **The SPI2 readout time — and this is the one that actually binds.** 8
   channels × 18 bits at SCK 3.75 MHz is **38.4 µs** per sample set, which caps
   F_ADC at about **26 ksps** regardless of how idle the core is. That is 7×
   below the 181 kHz CPU ceiling. Computed rather than measured; bracketing the
   gap between EXTI1 and DMA1_S0 would confirm it. See the 60 ksps estimate
   below for the arithmetic and the prescaler change that lifts it.
2. **The AD7606C conversion time.** The part is rated 800 kSPS
   (`CM7/application/header/AD7606.h`), but the CONVST high time and acquisition
   are set in `timebase.c` and do not scale automatically.
3. **`ADC_FREQ_DIVIDER_MAX` = 128** caps N, so F_ADC ≥ F_PWM/128 by construction.
4. **The control loop's anti-alias boxcar** (`REGULATOR_ADC_AVERAGE_SAMPLES`, 16)
   is sized against the 12.7 kHz LC resonance at the *current* rates. Changing
   F_ADC changes what it rejects — see the note in `regulator.c`.

### Estimate: PWM 240 kHz, ADC 60 ksps, control loop 15 kHz

Scaling the ADC chain 8× (7.5 → 60 ksps) and the loop 8× (1.875 → 15 kHz), with
the PWM left alone. N drops from 32 to 4; M stays at 4.

Costs are the measured per-invocation means from the 823 s run, re-weighted to
the new rates. Nothing here is extrapolated except the rates themselves — the
work per invocation does not change.

| | cost | today | **proposed** |
|---|---|---|---|
| Modulator | 78.4 cyc @ 240 kHz | 3.92% | **3.92%** |
| EXTI1 | 300.1 cyc @ F_ADC | 0.47% | **3.75%** |
| DMA1_S0 (contains the two below) | 860.5 cyc @ F_ADC | 1.34% | **10.76%** |
| └ sample publish | 286.3 cyc @ F_ADC | 0.45% | 3.58% |
| └ `Regulator_Update` | 1093.2 cyc @ F_REG | 0.43% | 3.42% |
| DMA1_S1 | 193.5 cyc @ F_ADC | 0.30% | **2.42%** |
| **total (mean)** | | **6.04%** | **20.85%** |
| **idle** | | 94.0% | **79.2%** |
| worst-case bound ‡ | | 9.8% | **38.0%** |

‡ Every ADC sample treated as the regulator iteration *and* every handler at its
worst case simultaneously. Genuinely pessimistic — the regulator runs on one
sample in four — but it is the number that has to be safe.

**Deadline check.** At 60 ksps the ADC period is 16.67 µs (8,000 cycles). The
worst-case chain (EXTI1 + DMA1_S0 + DMA1_S1 = 2,655 cycles, 5.53 µs) uses
**33% of it**, against 4% today. Comfortable.

**CPU is not what stops this.** 21% mean, 38% worst case, 79% idle.

### But the SPI2 readout does stop it, at about 26 ksps

This is the constraint listed as uninstrumented above. It can be computed:

```
HSE 25 MHz / M5 = 5 MHz x N72 = VCO 360 MHz / P3 = PLL2P = 120 MHz
SPI2 kernel = PLL2P = 120 MHz,  BAUDRATEPRESCALER_32  ->  SCK = 3.75 MHz
8 channels x 18 bits = 144 bits  ->  38.4 us per sample set
```

Plus inter-frame gaps, since `NSSPMode = SPI_NSS_PULSE_ENABLE`.

| | |
|---|---|
| transfer time at SCK 3.75 MHz | **38.4 µs** |
| ADC period at 60 ksps | 16.67 µs |
| | **2.3× too long** |
| **ceiling from SPI alone** | **~26 ksps** |

At today's 7.5 kHz the transfer occupies 29% of the 133 µs period, which is why
it has never been visible. At 60 ksps it does not fit at all.

`BaudRatePrescaler` in `CM7/Core/Src/spi.c` is what to change:

| prescaler | SCK | transfer | fits 16.67 µs? |
|---|---|---|---|
| /32 (today) | 3.75 MHz | 38.4 µs | no |
| /16 | 7.50 MHz | 19.2 µs | no |
| **/8** | **15.0 MHz** | **9.6 µs** | yes — 58% of the period |
| /4 | 30.0 MHz | 4.8 µs | yes, but check the part |

**/8 is the change to make**, and the AD7606C's maximum SCLK must be checked
against it in the datasheet before it goes anywhere near hardware. The transfer
time is a DMA background activity, so it costs no extra CPU — it only sets how
early the next conversion can start.

### Two knock-on effects worth thinking about before changing the rates

1. **The anti-alias picture improves, but not in the way the current filter
   assumes.** `REGULATOR_ADC_AVERAGE_SAMPLES` = 16 is sized in `regulator.c`
   against the 12.7 kHz LC resonance folding down at the 7.5 kHz sample rate. At
   60 ksps, Nyquist is 30 kHz and **12.7 kHz no longer aliases at all** — it
   stays out of band where the loop ignores it. The boxcar's attenuation at
   12.7 kHz drops from −33.6 dB to about −20.4 dB, which matters much less once
   the tone is not folding into the control band. Group delay falls from 1.0 ms
   to 133 µs, worth ~36° of phase margin back at a 100 Hz crossover.

2. **The PI gains need revisiting.** `controller_set_ts()` keeps Ts consistent,
   but an 8× faster loop with 8× less filter delay is a different plant from the
   controller's point of view. The existing KP/KI were chosen against the delay
   budget documented in `regulator.c`.

---

## What the numbers say

**ADR 0002's estimate was right.** The modulator body alone is only 33 cycles —
cheaper than 48 instructions implies, because the M7 dual-issues out of
zero-wait ITCM. But the cost that matters is entry + body + exit:

```
  34.00  entry latency          measured, from HRTIM CNTxR
  33.43  body                   measured, from DWT CYCCNT
 ~11     exception exit         not directly measurable
 ------
 ~78.4 cycles = 163 ns per PWM period = 3.92% of the core
```

The ADR guessed ~160 ns and ~4%. That is now the recorded figure.

It has been confirmed four ways. Across 55 s, 1117 s, 240 s and 823 s runs the
body mean has read 33.29 / 33.29 / 33.44 / 33.43 and `g_prof_mod_latency.max`
has read exactly **54 every time**. And independently, from the opposite
direction: `g_prof_dma1_s0.interference_max / preempts_max` = **79 cycles per
preemption** — the modulator's full round-trip cost as measured by its *victim*
rather than by itself.

**Everything except the semaphore was always fine.** EXTI1, DMA1_S1 and
`Regulator_Update` all sit under 1% of their budgets. The float PI loop in
particular — the thing most likely to be expensive, and the one deliberately
*not* written FP-free — costs 2.28 µs against a 533 µs period.

**The modulator's entry latency is bounded and small**: mean 34.0, worst 54
counts (112 ns). See the first gotcha below — an early run said 1082, and that
was an artefact.

---

## Five things to know when reading these numbers

- **Halting the debugger destroys the entry-latency reading.** An early run
  reported `g_prof_mod_latency.max` = 1082 counts (2.25 µs). It is an artefact:
  the HRTIM counter keeps running while the core is stopped, so the first
  interrupt after a resume reads a huge `CNTxR`. Every free-running run since
  has read 54. DWT deltas do *not* suffer from this — `CYCCNT` stops with the
  core — so only `g_prof_mod_latency` is affected. **Take latency numbers from
  an uninterrupted run.**

- **The instrumentation more than doubles the handler it measures.** The bracket
  takes `HRTIM1_TIMA_IRQHandler` from 32 instructions to 76 on Release `-O3`.
  It sits *outside* the measured span, so the 33-cycle body figure is clean —
  but the instrumented build burns ~5.1% of the core on the modulator where
  production burns 3.92%.

- **`g_prof_overhead_cycles` defaults too low.** Its boot calibration assumes 22
  cycles for exception entry *and* exit, but entry alone measures 34.0. The
  default lands at 46; it should be about 69 (24 bracket + 34 entry + ~11 exit).
  Preemption is therefore under-charged and the self times of the preempted
  sites are slightly over-stated — by roughly 23 cycles per preemption, so ~23
  cycles on `g_prof_dma1_s0`'s worst case. Writable at runtime.

- **Live Expressions reads are neither atomic nor simultaneous.** The 64-bit
  `sum` can tear across its two words — re-read if a mean looks absurd. Objects
  refresh independently, so two of them are from different instants: here the
  EXTI1/DMA1_S1 capture is 14 s newer than the rest, and `g_prof_modulator.count`
  and `g_prof_mod_latency.count` differ by 7,351 although the same line of code
  increments both. **This has produced a real false reading**: an earlier run
  showed `preempts_max` = 3 against an `elapsed_max` that could only hold 1,
  because a rare event landed between the two field reads. Ratios and
  cross-checks only hold *within* one capture.

- **Clear the statistics with `isr_profile_reset()`, not by hand.** Zeroing
  fields individually leaves them covering different windows. It showed in an
  earlier run as `max` = 57 against `elapsed_max` = 51, although both are written
  from the same value on the same line.

---

## Reproducing

`docs/procedures/duty-resolution-hardware-verification.md` §2.7 is the
procedure. In short: set `ENABLE_ISR_PROFILING` to 1 in
`Common/header/application_config.h`, ensure the Release configuration has
`-g3` (Project Properties → C/C++ Build → Settings → **Configuration: Release**
→ MCU/MPU GCC Compiler → Debugging → Maximum), build and flash Release with a
**downloading** launch configuration, then watch the `g_prof_*` globals in Live
Expressions. Typing `g_prof_` surfaces all twelve.

> `Release_Combined` is still at `-g0`. Profiling from that configuration gives
> no symbols and looks exactly like a firmware bug.

**Check `g_prof_dwt_ok == 1` before reading anything.** `TRCENA` alone does not
always start the DWT counter on Cortex-M7; if it did not start, every field
reads zero.

Then confirm the readout is real: `g_prof_modulator.count` and
`g_prof_mod_latency.count` are incremented on adjacent lines and must track each
other, and `elapsed_max` can never fall below `elapsed_last`. If either fails,
the symbols do not match the image on the chip.

Tail statistics need a long run. Set `ENABLE_ISR_PROFILING` back to 0 before
committing.

---

## Appendix — raw captures

### After the semaphore removal — 823 s

`modulator`/`mod_latency`/`dma1_s0`/`sample_publish`/`regulator` captured 14 s
before `exti1`/`dma1_s1`.

| field | `modulator` | `mod_latency` | `dma1_s0` | `sample_publish` | `regulator` | `exti1` | `dma1_s1` |
|---|---|---|---|---|---|---|---|
| `count` | 197,437,225 | 197,444,576 | 6,170,372 | 6,170,492 | 1,542,278 | 6,279,912 | 6,278,523 |
| `last` | 33 | 34 | 578 | 306 | 1,079 | 303 | 187 |
| `max` | 51 | 54 | 2,001 | 578 | 1,155 | 331 | 244 |
| `sum` | 6,601,235,078 | 6,712,977,678 | 5,309,524,857 | 1,766,554,812 | 1,686,051,163 | 1,884,318,011 | 1,215,009,293 |
| `elapsed_last` | 41 | 0 | 581 | 278 | 1,184 | 303 | 187 |
| `elapsed_max` | 51 | 0 | 2,080 | 578 | 1,234 | 331 | 244 |
| `interference` | 0 | 0 | 0 | 0 | 79 | 0 | 0 |
| `interference_max` | 0 | 0 | 92 | 79 | 92 | 0 | 0 |
| `preempts_max` | 0 | 0 | 1 | 1 | 1 | 0 | 0 |

### Before the removal — 1117 s

That slot was `ISR_PROFILE_HSEM_WAIT` and measured only the semaphore spin.

| field | `modulator` | `mod_latency` | `dma1_s0` | hsem wait | `regulator` | `exti1` | `dma1_s1` |
|---|---|---|---|---|---|---|---|
| `count` | 268,161,723 | 268,163,894 | 8,380,200 | 8,380,265 | 2,122,478 | 8,489,956 | 8,489,989 |
| `last` | 33 | 34 | 589 | 35 | 1,080 | 300 | 195 |
| `max` | 57 | 54 | 29,731 | 29,198 | 1,114 | 332 | 257 |
| `sum` | 8,927,519,298 | 9,084,883,936 | 7,462,210,495 | 293,813,944 | 2,292,542,223 | 2,493,821,831 | 1,744,981,945 |
| `elapsed_last` | 33 | 0 | 1,825 | 35 | 1,080 | 284 | 207 |
| `elapsed_max` | 51 | 0 | 30,995 | 30,383 | 1,114 | 332 | 257 |
| `interference_max` | 0 | 0 | 1,738 | 1,659 | 79 | 0 | 79 |
| `preempts_max` | 0 | 0 | 22 | 21 | 1 | 0 | 1 |

Zeros in `modulator` and `mod_latency` for the preemption fields are by design:
nothing preempts priority 0, and elapsed/interference are meaningless for a
latency reading.

### Intermediate runs, for the tail comparison

| | 82 s (HSEM) | 106 s | 240 s |
|---|---|---|---|
| `dma1_s0.max` | 26,114 | 1,796 | 2,001 |
| `dma1_s0.elapsed_max` | 27,220 | 1,875 | 2,080 |
| `dma1_s0` mean | 892.0 | 865.1 | 860.7 |
| `preempts_max` | 14 | 3 † | 1 |

† The 106 s run's `preempts_max` of 3 is the non-atomic-read artefact described
above, not a real event — three preemptions need ≥ 6,000 cycles of elapsed time
and that run's `elapsed_max` was 1,875.
