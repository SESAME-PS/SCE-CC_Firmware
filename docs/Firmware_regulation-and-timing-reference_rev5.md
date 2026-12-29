# SCE-CC — Regulation and Timing Reference

**Rev 5 — 2026-09-03**
File: `docs/regulation-and-timing-reference_rev5.md`
Revision history: §17.

A description of how the SCE-CC buck converter is regulated, and of the complete
space of timing configurations the firmware can be asked for, expressed in the
dividers that produce them.

## 0. Scope, and what this document deliberately does not say

This document describes **what is reachable**, not what is currently set.

**Two values are settled** for this power supply and are stated as such: the
480 MHz CM7 core clock (which is also the HRTIM kernel clock) and the 240 kHz
buck switching frequency. These are power-stage design decisions, not tuning
knobs. Section 16 states them and tabulates the complete option space they leave.

**Rev 2 note: three more values are now settled**, sourced from the corrector
supply design reference (`corrector_supply_design_reference_rev10.md`, §1.4,
§5.2.1, §7.5–7.6), not from the working tree: F_ADC = 48 kHz (N = 5) and
F_REG = 8 kHz (M = 6), and the output filter figures used in the aliasing
analysis (§13) now reflect the actual designed L_f/C_f rather than a prototype
placeholder. These are design decisions carried in from the sibling document,
not values discovered by tuning the rig — §16.8 states them and what they cost.
**The feedback-filter corner is explicitly left open** even now: §16.8 shows the
automatic `F_ADC/(8M)` rule is the wrong choice at this design point, and an
override value has not yet been locked pending resolution of the phase-budget
conflict it raises (§16.8, §13.3).

**Everything else downstream remains open**, and the general reachability-space
tables in §3–§13 and §16.1–§16.7 are retained unchanged as reference material —
they describe what the timebase can do in general, not what this design point
uses. Apart from the settled values above, every number in those sections is
either

- a hardware limit (register widths, count-clock choices, RM0433 minimums),
- a limit imposed by firmware validation (the ranges `timebase.c` accepts),
- a build-time constant that is not a divider (duty clamps, CONVST pulse width,
  modulator order, the filter's coefficient table), or
- a measured cost (interrupt cycle counts from the rig).

Where a build-time constant is needed to make a limit concrete — the duty clamp
sets the shortest legal period, the CONVST pulse width sets the highest sample
rate — the constant is named and its effect given as a formula, so the limit can
be recomputed if the constant moves.

The single definition of the timing chain in code is
`Common/header/timebase_config.h`. The arithmetic, validation and fallback rules
are `CM7/application/source/timebase.c`, which has no HAL or RTOS dependency and
is exercised by a host harness in `Documents_Tools/timebase_test/`.

---

## 1. System shape

Dual-core STM32H747 (Cortex-M7 + Cortex-M4) on a 25 MHz HSE.

| | CM7 | CM4 |
|---|---|---|
| Clock | 480 MHz core (PLL1: 25/5 × 192 / 2), 240 MHz HCLK | 240 MHz |
| Owns | PWM generation, ADC acquisition, the voltage loop, the duty modulator, the feedback filter, the setpoint generator | Parameters, datastream registers, networking, CLI, state machine, interlocks, logging |
| Runs | Bare-metal main loop + interrupts | FreeRTOS |

The two cores communicate through `SHARED` (`Common/header/shared_data.h`), a
lock-free block of naturally-aligned 32-bit registers in D2 SRAM, single-writer
per field, plus a separate ADC ring buffer (`Common/header/ADC_data.h`).

### 1.1 Where a timing value comes from, and when it takes effect

```
operator / datastream parameter (CM4, PARS)
        |
        +-- boot only --> SHARED --> CM7 HRTIM_ApplyBootConfig() --> HRTIM registers
        |                                     |
        |                                     +--> SHARED achieved frequencies --> CM4 registers
        |
        +-- runtime ----> SHARED --> CM7 Regulator_ApplyConfig() @ 100 Hz
```

**Boot path.** CM4 boots first. It zeroes `SHARED` *before* releasing CM7
(`HAL_RCCEx_EnableBootCore`), initialises its parameters, copies the four timing
parameters into `SHARED`, seeds the ADC calibration, then publishes the ready
magic. CM7 spins on that magic, calls `HRTIM_ApplyBootConfig()` once, and never
re-reads the boot fields. **The clock divider power, the period counts and the
ADC divider are boot-time only — changing them requires a reset.**

**Runtime path.** CM7's main loop calls `Regulator_ApplyConfig()` every 10 ms
(100 Hz). That is where the regulation divider M, the PI/feedforward gains, the
static setpoint, the waveform parameters and the feedback-filter corner are
picked up. CM4's supervisor task pushes them into `SHARED` from its own registers.

---

## 2. The timing chain

Four dividers stand between the HRTIM kernel clock and the control loop:

```
  HRTIM kernel clock (= CPU clock, RCC_HRTIM1CLK_CPUCLK)
        |
        |  / 2^p                    p  = clock divider power
        v
  count clock                       (what the HRTIM counters tick on)
        |
        |  / P                      P  = period counts   (HRTIM Timer A period register)
        v
  F_PWM        buck switching rate, and the duty-modulator interrupt rate
        |
        |  / N                      N  = ADC divider     (HRTIM Timer B period = N x Timer A)
        v
  F_ADC        AD7606C conversion rate, and the feedback-filter step rate
        |
        |  / M                      M  = regulation divider
        v
  F_REG        voltage-loop rate; Ts = M / F_ADC = M*N / F_PWM
```

Compactly:

```
count clock = HRTIM_KERNEL_CLOCK_HZ / 2^p
F_PWM       = count clock / P
F_ADC       = F_PWM / N
F_REG       = F_ADC / M
Ts          = 1 / F_REG
```

### 2.1 The four knobs at a glance

| Knob | Symbol | Datastream parameter (CM4) | `SHARED` field | Range | Applied |
|---|---|---|---|---|---|
| Clock divider power | `p` | `PWM_CLOCK_DIVIDER_POWER` | `pwm_clock_divider_power` | 0 … 2 | boot only |
| Period counts | `P` | `PWM_PERIOD_COUNTS` | `pwm_period_counts` | `P_min(p)` … 65533 | boot only |
| ADC divider | `N` | `ADC_FREQ_DIVIDER` | `adc_freq_divider` | 1 … 128 | boot only |
| Regulation divider | `M` | `REGULATION_FREQ_DIVIDER` | `regulation_divider` | 1 … 65535 | 100 Hz, live |

Read back what actually took effect:

| Achieved value | `SHARED` field | Datastream register (CM4) |
|---|---|---|
| F_PWM | `pwm_frequency` | `PWM_FREQUENCY` |
| F_ADC | `adc_frequency` | `ADC_FREQUENCY` |
| F_REG | `regulation_frequency` | `REGULATION_FREQUENCY` |
| Ts | `regulator_ts` | — |
| Feedback filter corner, Hz | `feedback_filter_frequency` | `FEEDBACK_FILTER_FREQUENCY` |

The achieved values are published by CM7 from the *derived* configuration, so
when a request was rejected they show the fallback that is really running, not
what was asked for.

For the option space that remains once the 480 MHz kernel clock and the 240 kHz
switching frequency are fixed, see **§16**, which tabulates every legal `(p, P)`,
every `N`, and the reachable loop rates and filter corners.

### 2.2 Two timers, one time base

Timer A carries the buck PWM. Timer B carries the AD7606C CONVST pulse. The ADC
divider lives on **Timer B's period register** (period = N × Timer A's), not on
Timer B's clock divider. Both counters start in a single register write, so the
two period ends coincide *exactly* and CONVST stays phase-locked to the switching
edges rather than merely close to them.

Two consequences follow, and they matter when choosing dividers:

- **N is any integer in 1…128**, not a power of two. It is a period register, not
  a prescaler.
- **N × P must fit Timer B's 16-bit period register.** When it does not, Timer B
  takes extra clock divider steps (it counts coarser than Timer A) and its period
  register is shifted down to match. The shift must be **exact** — a remainder
  would let the two timers walk apart, destroying the property the arrangement
  exists for — so a shift that leaves a remainder is not used. See §5.2.

CONVST is SET on Timer B's period end and RESET on its CMP1, so it rises at the
PWM period boundary. With centre-aligned PWM, that boundary is the quiet zone
between switching edges.

---

## 3. Knob 1 — clock divider power `p`

Selects the count clock:

| `p` | CKPSC (register) | Count clock | Compare/period minimum (RM0433) |
|---|---|---|---|
| 0 | 5 (DIV1) | kernel / 1 | 3 counts |
| 1 | 6 (DIV2) | kernel / 2 | 2 counts |
| 2 | 7 (DIV4) | kernel / 4 | 1 count |

`PWM_CLOCK_DIVIDER_POWER_MAX = 2`.

**Why an exponent rather than raw CKPSC.** CKPSC values 0…4 select DLL-multiplied
clocks on the F334/G4. The STM32H7 has no DLL — no `DLLCR` register exists on this
part — so those settings do not exist here. Expressing the parameter as `p` with
`CKPSC = 5 + p` makes the non-existent settings *unreachable* rather than merely
rejected, and makes a zeroed or unset parameter land on the undivided clock
instead of a reserved encoding. The full history is
`docs/adr/0001-express-the-hrtim-time-base-in-divider-settings-that-exist.md`.

**What `p` does and does not do.** It sets how coarse one counter tick is. It
does **not** set the frequency — `P` does. Raising `p` by one halves the count
clock, so holding F_PWM fixed means halving `P` too, which halves the number of
duty steps. `p` is therefore the knob for reaching **low** switching frequencies
that a 16-bit period register cannot otherwise express, at the cost of duty
resolution.

**`p` also spends Timer B's headroom.** Timer B may take up to `2 − p` additional
clock divider steps to fit `N × P` (§5.2). At `p = 2` it has none, so `N × P`
must fit the period register outright.

---

## 4. Knob 2 — period counts `P`

`P` is HRTIM Timer A's period register, in count-clock ticks. It is:

- the direct frequency knob: `F_PWM = count clock / P`;
- the number of duty steps the converter has, so the **duty quantum is `1/P`**;
- bounded below by the duty clamp and above by the register.

### 4.1 Upper bound

`TIMEBASE_PERIOD_COUNTS_MAX = 0xFFFD = 65533`. `0xFFFF` and `0x0000` are
forbidden by RM0433.

### 4.2 Lower bound — set by the duty clamp, not by the register

The duty command splits the on-time about the counter midpoint, so the smallest
leading compare it can emit at period `P` is
`floor(P/2) − floor(floor(P·duty_max)/2)`. Requiring that to stay at or above the
compare minimum gives the sufficient condition the firmware uses:

```
P_min(p) = ceil( (2 * compare_min(p) + 1) / (1 - PWM_DUTY_MAX) )
```

With the duty clamp as presently configured (`PWM_DUTY_MIN = 0.05`,
`PWM_DUTY_MAX = 0.95` — a build-time constant, not a divider):

| `p` | `compare_min` | `P_min` |
|---|---|---|
| 0 | 3 | 140 |
| 1 | 2 | 100 |
| 2 | 1 | 60 |

This is a bound, not the exact turning point — deliberately conservative, since
it protects a power stage. The host harness measures the true turning point and
gates that this bound stays above it. **If `PWM_DUTY_MAX` changes, these numbers
change.**

### 4.3 Reachable F_PWM

| `p` | Count clock | `P` range | F_PWM range |
|---|---|---|---|
| 0 | 480 MHz | 140 … 65533 | 7.325 kHz … 3.4286 MHz |
| 1 | 240 MHz | 100 … 65533 | 3.662 kHz … 2.4000 MHz |
| 2 | 120 MHz | 60 … 65533 | 1.831 kHz … 2.0000 MHz |

These are **register-level** limits. They are not statements about what the power
stage, the gate driver or the CPU can do — see §9.

Any F_PWM in those spans is reachable, but only on the grid `count clock / P` for
integer `P`. The grid is fine at long periods and coarse at short ones: near the
top of the `p = 0` span, consecutive `P` values are ~2.4% apart in frequency; at
`P` in the low thousands they are well under 0.1% apart. Exact frequencies
require `count clock / F_PWM` to be an integer.

### 4.4 `P` and duty resolution

The duty quantum is `1/P`. A larger `P` gives finer duty steps at a lower F_PWM;
raising F_PWM by shortening `P` costs resolution linearly. The duty modulator
(§11) makes the *achieved* resolution finer than the quantum, but the quantum is
still what sets the modulator's excursion in duty terms, and therefore the clamp
margin it must reserve:

```
usable commanded duty range = [ PWM_DUTY_MIN + E/P , PWM_DUTY_MAX - E/P ]
```

where `E = DUTY_MODULATOR_EXCURSION` (3 as presently built, §11.3). At short
periods this margin is significant — at `P = 140` it removes ~2.1% of duty at each
end; at `P` in the thousands it is negligible.

---

## 5. Knob 3 — ADC divider `N`

The AD7606C converts once every `N` PWM periods: `F_ADC = F_PWM / N`.

Firmware range: **1 … 128** (`ADC_FREQ_DIVIDER_MAX = 128`). Any integer in that
range, subject to the two combination constraints below.

### 5.1 What N controls

- The sample rate of the feedback, and with it the rate at which the anti-alias
  biquad is stepped (once per sample, on all 8 channels, in the ADC DMA-complete
  interrupt).
- Together with `M`, the control-loop period: `Ts = M·N / F_PWM`.
- The number of PWM periods the duty modulator gets per control command: `N·M`.
- Where switching ripple lands in the sampled signal. Because CONVST is locked to
  the PWM period boundary by construction, F_PWM is *exactly* `N × F_ADC` — so the
  switching ripple aliases to DC, always, at every `N`. What that DC offset is
  depends on where CONVST falls within the switching period, not on any filter.

### 5.2 Constraint A — the CONVST period must fit its register

Timer B's period is `N × P`, shifted right by `steps` extra clock divider steps:

```
convst_period = (N * P) >> steps
```

`steps` is the smallest value in `0 … (2 − p)` for which **all** of the following
hold:

1. `2^steps` divides `N * P` **exactly** (no remainder — the phase lock depends on it);
2. `convst_period <= 65533`;
3. `convst_period >= compare_min(p + steps)`.

If no such `steps` exists, the whole request is rejected (§8).

The practical consequence is a ceiling on `N` for a given `P`:

```
N <= 65533 * 2^steps / P ,  with 2^steps dividing N*P exactly,  steps <= 2 - p
```

Worked examples (the exact ranges the firmware accepts):

| `p` | `P` | F_PWM | accepted `N` | resulting F_ADC span |
|---|---|---|---|---|
| 0 | 140 | 3.4286 MHz | 4 … 128 | 26.79 kHz … 857.1 kHz |
| 0 | 200 | 2.4000 MHz | 3 … 128 | 18.75 kHz … 800.0 kHz |
| 0 | 500 | 960.00 kHz | 1 … 128 | 7.500 kHz … 960.0 kHz |
| 0 | 4000 | 120.00 kHz | 1 … 65 | 1.846 kHz … 120.0 kHz |
| 0 | 16000 | 30.000 kHz | 1 … 16 | 1.875 kHz … 30.00 kHz |
| 0 | 65533 | 7.3246 kHz | 1, 2, 4 only | 1.831 kHz … 7.325 kHz |
| 1 | 100 | 2.4000 MHz | 3 … 128 | 18.75 kHz … 800.0 kHz |
| 1 | 2000 | 120.00 kHz | 1 … 65 | 1.846 kHz … 120.0 kHz |
| 1 | 65533 | 3.6623 kHz | 1, 2 only | 1.831 kHz … 3.662 kHz |
| 2 | 60 | 2.0000 MHz | 3 … 128 | 15.63 kHz … 666.7 kHz |
| 2 | 1000 | 120.00 kHz | 1 … 65 | 1.846 kHz … 120.0 kHz |
| 2 | 65533 | 1.8311 kHz | 1 only | 1.831 kHz |

Note the gaps: at `P = 65533` (odd) only `N ∈ {1, 2, 4}` pass, because the exact
shift fails for every odd multiplier that would need one. **Even period counts
avoid this class of surprise entirely** — with `P` even, the divisibility
condition is satisfied for `steps = 1` automatically, and for `steps = 2` when `P`
is a multiple of 4.

### 5.3 Constraint B — the CONVST pulse must fit inside the ADC period

The convert-start pulse is specified in **time**, not counts, because Timer B's
count clock varies with the `steps` chosen above:

```
convst_pulse_counts = round( CONVST_PULSE_NS * kernel_clock / (1e9 * 2^(p+steps)) )
```

It must be a legal compare (`>= compare_min(p + steps)`) and must be **strictly
less** than `convst_period`, or CONVST would never be reset and the AD7606C would
see one long level instead of a convert-start edge per conversion.

This puts a hard ceiling on the sample rate:

```
F_ADC < 1 / CONVST_PULSE_NS
```

With `CONVST_PULSE_NS = 1000` (a build-time constant, not a divider), that is
**F_ADC < 1 MHz** — reached in practice at just under 998 kHz at `p = 0`. It also
forbids very short ADC periods generally: with `N = 1` at `p = 0`, `P` must exceed
480 counts for the pulse to fit.

### 5.4 The reachable F_ADC span

```
F_ADC_min = kernel / (4 * 65533) = 1831.1 Hz     (all p - the extra divider
                                                  steps make the floor identical)
F_ADC_max = just under 998 kHz                   (set by the CONVST pulse width)
```

These are register-level bounds. **The readout interface binds well below them —
far below on the prototype, less so at the intended production SPI rate. See §9.1.**

---

## 6. Knob 4 — regulation divider `M`

The voltage loop consumes one ADC sample in `M`: `F_REG = F_ADC / M`.

- Range **1 … 65535** (`REGULATION_DIVIDER_MAX`). This is a sanity limit, not a
  hardware one — at the top of the range the loop would run at ~0.1 Hz relative
  to the lowest reachable F_ADC.
- `0` in `SHARED.regulation_divider` means "use the firmware default", not "run at
  every sample".
- **`M` is the one timing knob that is live.** `Regulator_ApplyConfig()` picks it
  up at 100 Hz and installs it as a single 32-bit store; the ADC ISR reads it
  without a lock. Changing it also recomputes `Ts` for the integrator, republishes
  `regulator_ts`, and — unless the operator has overridden the corner — re-selects
  the feedback filter (§12.3).
- The ISR does no floating-point and no shared-memory work: it counts samples and
  dispatches. All the conversion work is in the 100 Hz housekeeping call.

`Ts` is computed from the **achieved** ADC rate CM7 published at boot, not from
the requested dividers:

```
Ts = M / SHARED.adc_frequency        (falling back to a compile-time value only
                                      before the boot config has landed)
```

---

## 7. The combined reachable space

| Quantity | Lower bound | Upper bound | Set by |
|---|---|---|---|
| Count clock | kernel / 4 | kernel / 1 | `p` in 0…2 |
| `P` | 60 / 100 / 140 (at `p` = 2 / 1 / 0) | 65533 | duty clamp; 16-bit register |
| F_PWM | 1.831 kHz (`p=2`) | 3.4286 MHz (`p=0`) | count clock / `P` |
| `N` | 1 | 128, further limited by `65533*2^(2-p)/P` | `ADC_FREQ_DIVIDER_MAX`; Timer B register |
| F_ADC | 1831.1 Hz | just under 1 MHz | Timer B register; CONVST pulse width |
| `M` | 1 | 65535 | sanity limit |
| F_REG | ~0.028 Hz | = F_ADC (at `M = 1`) | F_ADC / `M` |
| Duty quantum | 1/65533 | 1/60 | `1/P` |
| PWM periods per control command | 1 | 8 388 480 | `N * M` |

Useful identities when picking a set:

```
F_PWM / F_REG = N * M              PWM periods per control iteration
F_PWM / F_ADC = N                  PWM periods per conversion (exact, by construction)
Ts            = M * N * P * 2^p / kernel
duty quantum  = 1 / P
```

---

## 8. Validation, rejection and fallback

`timebase_derive()` **always** produces a usable configuration. A parameter that
cannot be honoured is replaced by its compile-time default rather than refused,
because these values originate in operator-set parameters and a bad one must not
be able to leave the controller unable to start. What actually took is visible in
the published achieved frequencies.

| Flag | Meaning | Recovery |
|---|---|---|
| `TIMEBASE_REJECT_CLOCK_DIVIDER_POWER` | `p > 2` | that field → default |
| `TIMEBASE_REJECT_PERIOD_COUNTS` | `P < P_min(p)` or `P > 65533` | that field → default |
| `TIMEBASE_REJECT_ADC_DIVIDER` | `N < 1` or `N > 128` | that field → default |
| `TIMEBASE_REJECT_REGULATION_DIVIDER` | `M < 1` or `M > 65535` | that field → default |
| `TIMEBASE_REJECT_CONVST_FIT` | no `steps` fits, or the CONVST pulse does not fit inside the period | **the whole set** → defaults |

Two details worth knowing:

- `P` is validated against the **accepted** `p`, not the requested one, because
  `P_min` derives from it.
- `TIMEBASE_REJECT_CONVST_FIT` is a property of the *combination*, so no single
  field owns it and there is no single field to replace. Everything reverts.

`rejected` is a CM7-local field on the derived `timebase_t`; the operator-visible
evidence is the achieved-frequency registers not matching what was asked for.

---

## 9. Constraints the timebase does **not** enforce

`timebase.c` validates the HRTIM registers. It knows nothing about the ADC
interface, the CPU budget or the power stage. These four limits are real and must
be checked by hand when choosing dividers.

### 9.1 ADC readout budget — the binding limit on F_ADC *on the prototype*

Each conversion is read over SPI2 by DMA: `ADC_CHANNELS = 8` words of 18 bits.
Conversion and transfer are **serial**, not overlapped — CONVST starts the
conversion, the AD7606C's BUSY falling edge raises EXTI1, and only then does the
DMA transfer start. So the requirement is

```
ADC period  >  t_conv(OSR)  +  transfer time  +  interrupt overhead
```

#### On the prototype

SPI2 is presently clocked from PLL2P (25/5 × 72 / 3 = 120 MHz) with
`BaudRatePrescaler = 32`, so **SCK = 3.75 MHz** and the transfer alone is

```
8 * 18 bits / 3.75 MHz = 38.4 us   ->   ~26 kHz absolute ceiling on F_ADC
```

On top of that sits the AD7606C's own conversion time, which scales with the
configured oversampling ratio (`AD7606_OSR_4` at present) and must be taken from
the datasheet for the ratio actually used.

So the *practical* F_ADC ceiling on the prototype is on the order of **20 kHz**,
roughly fifty times below the ~1 MHz the timebase would accept. Nothing in the
firmware checks this: ask for an F_ADC the interface cannot service and CONVST
will simply fire again before the previous readout has finished.

#### On the production design — SCK is expected to be 50–60 MHz

**The 3.75 MHz figure is a prototype value and is not what this converter will
ship with.** The intended SPI signalling rate is **50–60 MHz**, which changes the
picture completely:

| SCK | Transfer of 8 × 18 bits | Ceiling from the transfer alone | Smallest `N` the transfer allows at 240 kHz |
|---|---|---|---|
| 3.75 MHz (prototype) | 38.40 µs | ~26 kHz | 10 |
| 50 MHz (target) | 2.88 µs | ~347 kHz | 1 |
| 60 MHz (target) | 2.40 µs | ~417 kHz | 1 |

That is a 13–16× reduction, and it takes the transfer **out of the binding
position entirely**: at 240 kHz switching, a 2.4 µs transfer fits inside even a
single PWM period. The ceiling then reverts to whichever of these is tightest —

1. `t_conv(OSR)`, the AD7606C's conversion time, which becomes the dominant term;
2. the interrupt overhead of servicing one conversion (~588 cycles ≈ 1.23 µs, §9.2);
3. the CONVST pulse width, `F_ADC < 1 / CONVST_PULSE_NS` (§5.3);
4. the HRTIM register limits themselves (§5.2).

**60 MHz costs only a prescaler change** — the SPI baud divider's minimum is 2,
and 120 MHz / 2 = 60 MHz exactly, so the existing PLL2P kernel already reaches it
with `SPI_BAUDRATEPRESCALER_2`. **50 MHz does not**: the prescaler is
powers-of-two only, so it needs a 100 MHz kernel (a different PLL2 configuration)
divided by 2.

Two things must be confirmed before relying on either rate, and neither is
answerable from this repository:

- **The AD7606C-18's own maximum SCLK** for the read mode in use. 50–60 MHz is
  aggressive for this device family, and the `AD7606_1_DOUT` single-data-line
  configuration is the slowest of the available read modes — spreading the read
  across more DOUT lines is the other way to shorten it.
- **The STM32H7's f_SCK limit and the board's signal integrity** at that rate,
  including GPIO speed settings on the SCK/MISO pins.

If the target rate turns out not to be reachable, the remaining knobs for a
higher sample rate are the channel count, the AD7606C oversampling ratio and the
number of DOUT lines — not the HRTIM dividers.

### 9.2 CPU budget

Three interrupt rates come straight off the timing chain. Measured on the rig,
Release `-O3`, 480 MHz core:

| Site | Rate | Measured cost | Load |
|---|---|---|---|
| Duty modulator (`HRTIM1_TIMA`, NVIC prio 0) | **F_PWM** | 78.2 cycles total (33.88 entry latency + 33.29 body + ~11 exit) = 163 ns | `F_PWM × 163 ns` |
| ADC DMA complete (`DMA1_Stream0`, prio 1) — publish + 8-channel biquad + loop dispatch | **F_ADC** | ~588 cycles ≈ 1.23 µs | `F_ADC × 1.23 µs` |
| PI iteration (inside the above) | **F_REG** | float PI + telemetry | small |

The modulator is the one that scales alarmingly, because it runs every PWM period
and must never be starved — it holds the top priority for that reason:

| F_PWM | Modulator load on the core |
|---|---|
| 100 kHz | 1.6% |
| 250 kHz | 4.1% |
| 500 kHz | 8.1% |
| 1 MHz | 16.3% |
| 2 MHz | 32.6% |
| 3.43 MHz (register maximum) | 55.9% |

A PWM period the modulator does not get to service is a **modulator underrun**:
the hardware repeats the previous applied duty, costing a fraction of a duty
quantum. It does not accumulate, so nothing is observable until many are missed —
which is why they are counted. `PWM_CheckModulatorProgress()` checks the serviced
count advanced by exactly `N·M` per control iteration and publishes the running
total in `SHARED.modulator_underruns` / register `MODULATOR_UNDERRUNS`. **Zero is
the only reassuring value.** A non-zero, growing count is the symptom that F_PWM
has been pushed past what the core can service.

Total utilisation can be cross-checked without instrumenting any interrupt: the
CM7 main loop only runs on cycles the interrupts left behind, so its iteration
rate is proportional to spare capacity (`ISR_PROFILE_IDLE_TICK`, behind
`ENABLE_ISR_PROFILING`).

### 9.3 Actuation latency

Measurement-to-actuation delay has three terms, all divider-dependent:

1. **Conversion + transfer**, independent of the dividers (§9.1) — dominated by
   the SPI transfer on the prototype, and by the AD7606C's conversion time once
   SCK reaches the intended 50–60 MHz. Either way the control loop runs at an
   arbitrary point inside some later PWM period.
2. **Compare preload**, up to one PWM period (`1/F_PWM`). Timer A's compares are
   preloaded and transfer on counter reset, so a duty written mid-period takes
   effect at the next boundary. This is deliberate: without it, an unpreloaded
   write landing while the output is high, with the new trailing compare already
   behind the counter, loses the reset event and runs the pulse ~1.5× long into
   the buck.
3. **Sample age**, up to `Ts` before the next loop iteration acts.

At low F_PWM term 2 stops being negligible; at high F_ADC term 1 dominates. Both
are phase at crossover.

### 9.4 Power stage

Not modelled anywhere in firmware, and not checked:

- Switching losses scale with F_PWM.
- **Dead time is presently configured as zero** in the HRTIM Timer A dead-time
  block (insertion enabled, rising and falling values 0). Any real synchronous
  buck needs this set before the dividers are finalised, and dead time consumes
  duty range at high F_PWM.
- The output LC's resonance interacts with the sample rate — see §13.

---

## 10. The regulation loop

`CM7/application/header/controller.h` (pure control math) driven by
`CM7/application/header/regulator.h` (hardware adaptation).

### 10.1 Control law

Voltage-mode PI with input-voltage feedforward:

```
duty_ff  = Kff * Vout_ref / Vin              ideal buck duty, scaled
duty_p   = Kp * e                            e = Vout_ref - Vout
duty_i   = trapezoidal integral of Ki * e
duty     = clamp( duty_ff + duty_p + duty_i , duty_min , duty_max )
```

- **Feedforward** rejects DC-link disturbance directly, so the PI does not have to
  track it. `Kff = 1` applies the full ideal duty open-loop; `Kff = 0` leaves a
  pure PI loop. Sanitised on CM7: NaN and negatives become 0, and it is capped at
  `REGULATOR_FEEDFORWARD_GAIN_MAX = 2.0`.
- **Integrator**: positional form, trapezoidal (Tustin) integration using `Ts`.
- **Anti-windup**: the integrator is dynamically clamped to the duty headroom left
  after the feedforward and proportional terms, so it can never drive the output
  past the limits and never winds up while saturated.
- **Gain changes are bumpless** for Kp/Ki (state is kept). A change in `Kff` does
  step the output; the integrator absorbs it over the next few iterations.

### 10.2 Where the loop runs

Inside the ADC DMA-complete interrupt. `Regulator_OnAdcSample()` is called once
per completed conversion, counts to `M`, and calls `Regulator_Update()`. There is
no RTOS on CM7 and no task involved in the fast path.

Interrupt priorities, all set in one place (`PWM_ApplyInterruptPriorities()`) so a
CubeMX regeneration cannot reshuffle the control path:

| Priority | Interrupt | Rate |
|---|---|---|
| 0 | HRTIM Timer A repetition — the duty modulator | F_PWM |
| 1 | ADC DMA complete, ADC BUSY — the control loop | F_ADC |
| 2 | SPI2 | F_ADC |

### 10.3 Duty limits — two independent layers

1. **Controller limits** (`REGULATOR_DUTY_MIN` / `REGULATOR_DUTY_MAX`) bound the
   commanded duty and shape the anti-windup clamp.
2. **PWM limits** (`PWM_DUTY_MIN` / `PWM_DUTY_MAX`) are applied inside
   `duty_command_from_duty()` with the modulator's excursion reserved at each end,
   which makes them a promise about **every individual pulse** rather than about
   their average.

`SHARED.duty_min` / `SHARED.duty_max` exist in the shared block but are **not
currently read by CM7** — the limits come from the compile-time constants.

### 10.4 Enable / disable semantics

`Regulator_Enable()`, in order: reset the controller state → reset the duty
modulator residues → **prime** (not zero) the feedback filters from the newest raw
counts → restart the waveform from its configured starting phase → generate the
first reference → command the narrowest legal pulse → set enabled → **only then**
enable the buck outputs.

Priming rather than zeroing matters: from zero state the filter presents Vout
climbing from 0 V while the anti-windup clamp lets the integrator chase it — a
startup transient invented by the measurement rather than by the plant.

`Regulator_Disable()` stops the loop first, then turns the outputs off, so "off"
means the power stage has stopped rather than frozen at its last duty. The ADC
keeps sampling either way — it is started by `PWM_Start()` and is never gated on
the regulator, so the loop always has fresh measurements the moment it starts.

### 10.5 Setpoint sources

Exactly one owns the setpoint at a time:

- **Static setpoint** (`SHARED.vout_setpoint`, register `V_PS_SETPOINT`), applied
  by the 100 Hz housekeeping call. Default.
- **Setpoint function generator** (`waveform.h`), which takes over as soon as
  `waveform_mode` is non-zero, and while it runs the housekeeping call stops
  writing the setpoint.

Either way the reference in force is published in `SHARED.vout_setpoint_active`
(register `ACTIVE_SETPOINT`).

The generator produces one reference sample **per control-loop iteration**, so its
frequency is bounded by the loop rate:

```
waveform frequency <= REGULATOR_WAVEFORM_MAX_FREQ_RATIO * F_REG      (= 0.25 * F_REG)
```

Anything above half the loop rate would alias; a quarter leaves margin and still
resolves the shape. For a recognisable square or trapezoid edge, stay near or
below a tenth of the loop rate. Requests above the limit are **clamped, not
aliased**. Shapes: off / sine / square / triangle / saw up / saw down / trapezoid.
Phase is a Q32 accumulator, so the wrap is exact regardless of run length. The
static setpoint and the generated reference are both clamped to
`[SHARED.vout_setpoint_min, SHARED.vout_setpoint_max]`, which CM4 mirrors from
the parameters `V_PS_SETPOINT_MIN` and `V_PS_SETPOINT_MAX`.

Each point is generated at the **end** of the previous iteration, after the duty
has been applied, so the generator stays out of the ADC-to-PWM path.

### 10.6 Telemetry published every iteration

`vin_measured`, `vout_measured`, `duty_applied`, `error`, `feedforward`,
`proportional`, `integrator`, `vout_setpoint_active`, `modulator_underruns` — each
a single 32-bit store to shared memory, no lock.

---

## 11. The duty modulator

`CM7/application/header/duty_modulator.h`.
Decision: `docs/adr/0002-modulate-the-duty-in-an-interrupt-not-a-dma-pattern.md`.

### 11.1 Why it exists

A single PWM period can only express a whole number of ticks, so the smallest
change the converter can make is one duty quantum, `1/P`. The AD7606C-18 resolves
20 V / 2^18 = 76 µV. Whenever the actuator is coarser than the measurement there
is no reachable duty that zeroes the error, and the integrator cannot settle: it
hunts between two adjacent applied duties at control-loop speed, putting the
resulting wander inside the band the loop is supposed to regulate.

### 11.2 What it does

The commanded duty stays a real number. The rounding remainder is carried forward
in Q32 fixed point and the applied duty is varied from one PWM period to the next
so their **average** equals the command. The error is not removed — it is moved to
frequencies far above the output filter's corner, where the filter removes it.

It sits **outside** the control loop, behind the duty-setting interface: the
regulator, its gains and its tuning are untouched.

Unconditionally stable by construction: residues start at zero and the recurrence
keeps them in `[0,1)` by induction. An arithmetic right shift by 32 *is* floor and
the low 32 bits *are* the remainder, so there is no rounding step that could push
a residue to one, no overload case and no saturation logic.

### 11.3 Excursion and clamp margin

A single applied duty may sit up to `DUTY_MODULATOR_EXCURSION` ticks either side
of the commanded duty. This follows from the recurrence, not from measurement:

```
DUTY_MODULATOR_EXCURSION = 1 + (order >= 2 ? 1 : 0) + (dither ? 1 : 0)
```

As built (`DUTY_MODULATOR_ORDER = 2`, `DUTY_MODULATOR_DITHER = 1`) that is **3
ticks**. `duty_command_from_duty()` reserves exactly that much at each end of the
duty range, which is what turns the duty limits into a per-pulse promise (§10.3,
§4.4).

Only the **trailing** compare is modulated; the leading compare is fixed for the
whole control command. That keeps the moving edge away from the period boundary —
and the period boundary is where CONVST fires.

Second order shapes quantization error away from DC more steeply than first, which
keeps it out of the control band. Dither disperses idle tones that would otherwise
land on the output filter's lightly damped resonance. Note ADR 0002 records that
the harness measures second-order-plus-dither as *worse* than second order alone
on every figure; the dither is retained pending rig measurement, and turning it
off is `-DDUTY_MODULATOR_DITHER=0` and nothing else.

### 11.4 Timing relationship

The modulator steps once per PWM period, in the priority-0 HRTIM interrupt,
integer arithmetic only — a single floating-point instruction there would cost the
Cortex-M7's lazy FPU context save (seventeen words stacked and unstacked) on every
period. All the floating point is in `duty_command_from_duty()`, which runs in the
control loop.

The control loop hands commands over through a two-slot buffer committed by a
single 32-bit index store — no critical section, so the control loop never has to
disable the interrupt doing its actuating. Two slots suffice because the writer
cannot lap the reader: control iterations are `N·M` PWM periods apart.

---

## 12. The feedback anti-alias filter

`CM7/application/header/biquad.h`.
Decision: `docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md`.
Procedure: `docs/procedures/feedback-anti-alias-hardware-verification.md`.

### 12.1 What it is and where it runs

One second-order Butterworth section per ADC channel, stepped **once per ADC
sample** in the DMA-complete interrupt, on all 8 channels. It is an *anti-alias*
filter, not a noise filter, and that is what sizes it: the loop consumes one
sample in `M`, so anything left above the loop's Nyquist folds into the regulated
band and is chased as if it were real.

It replaced a 16-sample boxcar averaged at the loop rate. Raw counts in, filtered
counts out — calibration stays in `read_ADC()`, so a gain coefficient CM4
publishes cannot step the filter state.

**Rev 3 — this is the second of two anti-alias stages, not the only one.** A
first-order RC low-pass sits in hardware ahead of every AD7606C-18 input pin
(R = 1 kΩ, C = 10 nF, f_c ≈ 15.9 kHz — see the corrector supply design reference
§6.5.1). This biquad runs on already-sampled data and cannot remove anything
that aliased *before* the ADC's sample instant; the analog RC is what does that
job. Neither stage is optional given the other: the analog stage catches what
would otherwise alias unrecoverably, and the digital stage does the sharper,
tunable rejection the analog stage's weak first-order rolloff cannot. The analog
stage's own phase contribution (1.8–7.2° across the 0.5–2 kHz crossover
candidates) is a real, separate addition to whatever corner is chosen here —
folded into the combined budget in §13.3.

### 12.2 The corner is a ratio of F_ADC, not a frequency in Hz

The coefficients are compile-time constants designed against `fc/fs`, so they are
correct at **every** sample rate the timing chain can produce. What moves when the
dividers move is the corner in Hz — which is why CM7 publishes
`feedback_filter_frequency` rather than expecting anyone to compute it.

Fifteen selectable entries, each named for its divisor, roughly half an octave
apart (alternating ×1.5 and ×1.333, matching the way the reachable ADC divider
range steps):

```
fs/4   fs/6   fs/8   fs/12  fs/16  fs/24  fs/32  fs/48
fs/64  fs/96  fs/128 fs/192 fs/256 fs/384 fs/512
```

**Why it stops at fs/512** — not because narrower filters are useless, but because
float32 stops being able to describe them. The DC gain is `(b0+b1+b2)/(1-a1-a2)`,
and that denominator is a cancellation of coefficients approaching 2: ~1.17 at
fs/4, ~1.5e-04 at fs/512. Table DC-gain error grows to 6e-05 at fs/512 — still
eighty times better than the AD7606C's own ~0.5% gain error — and one step further
it would exceed the ADC's error outright. The host harness measures the DC gain
error of every row and gates it.

### 12.3 Selecting a corner

`SHARED.feedback_filter_divisor` (register `FEEDBACK_FILTER_DIVIDER`):

- **`0` = automatic.** Uses the `F_ADC/(8M)` rule — one eighth of the loop rate
  left after the loop takes one sample in `M`. `M` is rounded **down** to a power
  of two first, because a wider corner rejects less rather than delaying more, and
  phase is the scarcer resource. `8M` outside the table clamps to its ends.
- **Non-zero = an explicit request**, snapped to the **geometrically** nearest
  table entry (the midpoint between fs/32 and fs/48 is fs/39.2, not fs/40 —
  arithmetic rounding would bias every request towards the narrower entry).
  Requests outside the table clamp to its ends.

The automatic rule is what holds the crossover phase lag near constant whatever
`M` is, and it is what the loop's phase budget was sized around:

| entry | `M` | lag at 0.053·F_REG | in-band droop | worst fold-in |
|---|---|---|---|---|
| `F_ADC/8` | 1 | 34.7° | −0.12 dB | n/a (no decimation) |
| `F_ADC/16` | 2 | 36.0° | −0.14 dB | −51.7 dB |
| `F_ADC/32` | 4 | 36.3° | −0.14 dB | −35.9 dB |
| `F_ADC/64` | 8 | 36.4° | −0.14 dB | −33.7 dB |
| `F_ADC/128` | 16 | 36.4° | −0.14 dB | −33.3 dB |

**An override invalidates every figure above.** A wider corner costs less phase
and rejects less; a narrower one costs more phase and rejects more, and enough of
it will take the loop's margin away entirely. The register exists so commissioning
can move the corner against measurements instead of against a rebuild; it is not a
range that has been shown to be safe, and no gains were chosen for any of it.

### 12.4 When a corner change is applied

Only at points where the ADC interrupt is not mid-sample: when the regulator
starts a run, and at the 100 Hz housekeeping poll. Never underneath the ADC
interrupt. A change while running is **bump-free** — each section is re-primed
from its own current output, so the feedback the loop reads is continuous and only
its bandwidth moves. Swapping coefficients under state scaled for the old ones
would put a step into the feedback of a live control loop.

---

## 13. Aliasing: what to check when choosing dividers

There are **two** decimation stages, and a disturbance folds through both.

```
disturbance  --sampled at F_ADC-->  image  --decimated by M-->  image in the loop band
```

Worked shape of the calculation (substitute your own dividers):

```
f_1 = | f_disturbance  -  round(f_disturbance / F_ADC) * F_ADC |
f_2 = | f_1            -  round(f_1 / F_REG)           * F_REG |
```

**Rev 2 — using the corrector supply's actual output filter**, not the earlier
prototype placeholder: L_f = 47 µH, C_f = 4.7 µF (design reference §5.2.1, §5.3.1),
resonating at f_f ≈ **10.7 kHz**. Unlike a lightly-damped prototype filter, this one
is deliberately damped to **Q ≈ 1** by the R_d–C_d branch (design reference §5.4,
R_d = 1.93 Ω, C_d = 18.8 µF) — a resonance this heavily damped is much less likely
to be strongly excited in the first place, which softens (but does not eliminate)
the concern below.

At the Rev 2 design point (F_ADC = 48 kHz, F_REG = 8 kHz, §16.8):

```
f_1 = |10,708 − round(10,708/48,000)×48,000| = |10,708 − 0| = 10,708 Hz   (below F_ADC/2 = 24 kHz — not aliased by sampling)
f_2 = |10,708 − round(10,708/8,000)×8,000|   = |10,708 − 8,000| = 2,708 Hz  (folds into the loop band)
```

The resonance itself is not aliased to DC (it sits comfortably below F_ADC/2 =
24 kHz, satisfying the §13.2 rule of thumb), but its image after the second
decimation stage lands at **≈2.7 kHz inside the loop band** — worth checking
against whatever the anti-alias filter's actual rejection is at 10.7 kHz once
that corner is chosen (§16.8, §13.3), since a heavily damped Q≈1 resonance is a
much smaller disturbance than the prototype's Q≈12 case, but is not zero.

### 13.1 Degenerate cases no filter can fix

- **A resonance at an exact integer multiple of F_ADC aliases to DC.** No digital
  filter on this stream can tell it from a real offset. This is not hypothetical:
  the ±20% band the output LC can actually occupy is wide, so **measure the
  assembled filter's resonance** before choosing `N`.
- **Switching ripple always aliases to DC.** F_PWM is exactly `N × F_ADC` by
  construction (that is the whole point of the phase lock), so the ripple folds to
  DC at every `N`. The resulting offset depends on where CONVST falls within the
  switching period — which is at the period boundary, the quiet zone between
  centre-aligned edges — not on any filter.
- **A disturbance near an integer multiple of F_REG** folds to DC in the second
  stage even if the first stage passed it cleanly.

### 13.2 Rules of thumb when picking `N` and `M`

- Keep `F_ADC/2` comfortably above the LC resonance if you want the section to
  work on it, or place `F_ADC` so the resonance's image lands far from the
  crossover if you cannot.
- Avoid `F_ADC` and `F_REG` values that put an integer multiple on or near the
  measured resonance.
- Larger `M` buys a slower loop and, under the automatic rule, a proportionally
  narrower filter corner that holds the phase cost constant **relative to
  F_REG** — not relative to a fixed crossover frequency chosen independently of
  `M`. **Rev 2 correction:** if the crossover is set from an external delay
  budget (as in the corrector design reference, not from `0.053·F_REG`), the
  automatic rule's phase cost can be far larger than the §12.3 table implies —
  see §13.3.
- Remember the waveform generator is sampled at `F_REG` too (§10.5).

### 13.3 The automatic filter-corner rule against an externally-set crossover (Rev 2–3)

§12.3's phase table quotes the automatic rule's cost at a fixed *reference
ratio* (0.053·F_REG) for every `M`, which is what makes the "≈36°, roughly
constant" claim true — but that reference ratio is not the corrector design's
actual crossover. The design reference (§7.5–7.6) sets its current-loop
crossover from an independent delay-budget analysis (provisional 0.5–2 kHz),
not from a fraction of F_REG. At `M = 6` (auto corner = F_ADC/32 = 1.5 kHz,
§16.8), evaluating the *same* filter at the design reference's actual candidate
crossovers gives:

| f_c | Anti-alias filter phase lag |
|---|---|
| 500 Hz | −27.9° |
| 800 Hz | −46.5° |
| 1000 Hz | −59.5° |
| 1500 Hz | −90.0° |
| 2000 Hz | −112.4° |

**This is a phase-lag source the design reference's phase-margin budget (§7.5 of
that document) does not currently include.** At 1 kHz alone it exceeds the
design reference's ≥55° phase-margin target on its own, before the ADC/compute/
PWM delay T_d is even added. The automatic rule is the wrong tool at this design
point specifically because it was sized to hold phase constant against `M`, and
the corrector design's crossover is set by a different, external criterion.

**An explicit override** (`FEEDBACK_FILTER_DIVIDER` non-zero, §12.3) to a wider
table entry than the automatic F_ADC/32 fixes this at the cost of the alias
rejection the narrower corner would have given:

| Override | Corner | Phase lag @ 500 Hz | @ 1000 Hz | @ 1500 Hz | @ 2000 Hz |
|---|---|---|---|---|---|
| `fs/8` | 6.0 kHz | −6.8° | −13.6° | −20.7° | −27.9° |
| `fs/6` | 8.0 kHz | −5.1° | −10.2° | −15.4° | −20.7° |

Both leave comfortable phase headroom across the whole 0.5–2 kHz candidate
range. `fs/8` also still sits well below the 10.7 kHz output-filter resonance
(§13), so it keeps meaningful attenuation there, though less than the automatic
1.5 kHz corner would.

**Rev 3 — a third term belongs in this budget.** The analog RC pre-filter ahead
of the ADC (§12.1, design reference §6.5.1: R=1kΩ, C=10nF, f_c≈15.9 kHz) adds
its own phase, smaller than either of the above but not zero:

| f_c | RC pre-filter phase lag |
|---|---|
| 500 Hz | −1.8° |
| 800 Hz | −2.9° |
| 1000 Hz | −3.6° |
| 1500 Hz | −5.4° |
| 2000 Hz | −7.2° |

Combining the three terms — T_d = 10 µs (best case, §7.5 of the design
reference), the `fs/8` biquad override, and this RC filter — at the most
favorable architecture choice available:

| f_c | T_d (10 µs) | biquad (fs/8) | RC filter | **Total lag** | **PM (90° − total)** |
|---|---|---|---|---|---|
| 500 Hz | −1.8° | −6.8° | −1.8° | −10.4° | 79.6° |
| 1000 Hz | −3.6° | −13.6° | −3.6° | −20.8° | 69.2° |
| 1500 Hz | −5.4° | −20.7° | −5.4° | −31.5° | 58.5° |
| 2000 Hz | −7.2° | −27.9° | −7.2° | −42.3° | 47.7° |

Even in this best case, **2 kHz fails the ≥55° target** — the usable top of the
design reference's provisional 0.5–2 kHz range is closer to 1.5 kHz, and every
other T_d architecture in §7.5's table there is worse than this one. **This is
now a joint open item between the two documents**: the design reference's
§7.5–7.6 phase-margin analysis needs to be re-run with all three terms combined
properly (a real z-domain/Bode model, not summed degree estimates), and this
document's `FEEDBACK_FILTER_DIVIDER` choice needs to be locked once that re-run
picks a final crossover — see §16.8 and the design reference's own open items
(§13, new).

---

## 14. File map

| Concern | File |
|---|---|
| The timing chain: constants, defaults, limits | `Common/header/timebase_config.h` |
| Derivation, validation, fallback (no HAL, host-testable) | `CM7/application/{header,source}/timebase.{h,c}` |
| HRTIM adapter: programs registers, publishes achieved rates | `CM7/Core/Src/hrtim.c` |
| PWM outputs, modulator interrupt, underrun accounting, IRQ priorities | `CM7/application/source/pwm.c` |
| Sub-count duty resolution (no HAL, host-testable) | `CM7/application/{header,source}/duty_modulator.{h,c}` |
| PI + feedforward control law (pure math) | `CM7/application/{header,source}/controller.{h,c}` |
| Loop wiring: ADC → controller → PWM, config application | `CM7/application/{header,source}/regulator.{h,c}` |
| Anti-alias section and its coefficient table (no HAL, host-testable) | `CM7/application/{header,source}/biquad.{h,c}` |
| ADC acquisition, filter stepping, filter corner installation | `CM7/application/source/ADC.c` |
| Setpoint function generator | `CM7/application/{header,source}/waveform.{h,c}` |
| Cross-core register block | `Common/header/shared_data.h` |
| ADC ring buffer | `Common/header/ADC_data.h` |
| Interrupt cycle instrumentation | `CM7/application/header/isr_profile.h` |
| Parameter seeding, boot handoff (CM4) | `CM4/application/source/parameters.c`, `CM4/Core/Src/main.c` |
| 100 Hz push of runtime config (CM4) | `CM4/application/source/supervisor.c` |
| Datastream parameter / register maps (CM4) | `CM4/application/header/ds_sce2_cc_{parameters,registers}.h` |
| Host harnesses | `Documents_Tools/{timebase_test,duty_resolution_test,feedback_filter_test,waveform_test,isr_profiling}/` |

Decision records and specs:

- `docs/adr/0001-express-the-hrtim-time-base-in-divider-settings-that-exist.md`
- `docs/adr/0002-modulate-the-duty-in-an-interrupt-not-a-dma-pattern.md`
- `docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md`
- `docs/specs/pwm-duty-resolution.md`
- `docs/specs/feedback-anti-alias-filter.md`
- `docs/specs/streaming-filter-module.md`
- `docs/procedures/duty-resolution-hardware-verification.md`
- `docs/procedures/feedback-anti-alias-hardware-verification.md`

---

## 15. Checklist for choosing a divider set

1. **Pick F_PWM** from the power stage — switching losses, magnetics, gate driver,
   dead time. Then pick `p` and `P` to reach it. Prefer `p = 0` and let `P` be as
   large as the target allows: `P` *is* the duty step count. Use `p > 0` only to
   reach frequencies a 16-bit period register cannot express at the undivided
   clock.
2. **Check the duty quantum** `1/P` against the resolution the loop needs, and
   check the clamp margin `E/P` still leaves the duty range you require (§4.4).
3. **Check the modulator's CPU load** at that F_PWM (§9.2). It runs every period.
4. **Pick F_ADC** — and check it against the SPI readout budget and the AD7606C
   conversion time first (§9.1), because that limit is far tighter than the one
   the firmware enforces (about fifty times tighter at the prototype's 3.75 MHz
   SCK; much less so at the intended 50–60 MHz, where the AD7606C's conversion
   time takes over as the binding term). Then set `N = F_PWM / F_ADC`, integer,
   1…128.
5. **Verify the CONVST fit** for `(p, P, N)`: `N·P` reducible to ≤ 65533 by an
   exact right shift of at most `2 − p` steps, and the CONVST pulse shorter than
   the resulting period (§5.2, §5.3). An even `P` avoids most of the trouble.
6. **Measure the assembled output LC's resonance**, then check where it folds
   through `F_ADC` and then `F_REG` (§13). Adjust `N` if it lands near the
   crossover or on DC.
7. **Pick `M`** for the loop rate you want, and remember it is the one knob you
   can move without a reset.
8. **Decide the filter corner**: leave `FEEDBACK_FILTER_DIVIDER` at 0 unless there
   is a measured reason to override, since the automatic rule is what the phase
   budget was sized around (§12.3).
9. **Flash, then read back** `PWM_FREQUENCY`, `ADC_FREQUENCY`,
   `REGULATION_FREQUENCY` and `FEEDBACK_FILTER_FREQUENCY`. If any differs from
   what you asked for, something was rejected and you are running a fallback (§8).
10. **Watch `MODULATOR_UNDERRUNS`.** It should be zero and stay zero. A growing
    count means the core cannot service the modulator at that F_PWM (§9.2).
11. **Re-tune.** Kp, Ki and the feedforward gain were chosen against a particular
    `Ts` and a particular phase budget. Changing the dividers changes both.

---

## 16. Option tables for the fixed 480 MHz / 240 kHz design point

Everything above describes the whole space the firmware can be asked for. This
section narrows it to the two values that are **settled for this power supply**
and tabulates what is left.

### 16.1 The two fixed values

| Quantity | Value | Consequence |
|---|---|---|
| CM7 core clock = HRTIM kernel clock | **480 MHz** (HSE 25 MHz, PLL1 = 25/5 x 192 / 2) | `HRTIM_KERNEL_CLOCK_HZ`; also the DWT cycle rate, so 1 cycle = 2.083 ns |
| Buck switching frequency F_PWM | **240 kHz** | PWM period 4.1667 us; the duty-modulator interrupt rate |

These are design decisions about the power stage, not tuning knobs. Everything
below follows from them. `p`, `P`, `N`, `M` and the filter divisor are still open.

### 16.2 Reaching 240 kHz: the three `(p, P)` pairs

240 kHz divides the count clock exactly at all three clock divider powers, so
there are exactly three ways to express it. All three accept the **full**
`N = 1…128` range, so `p` does not trade against the sample rate at all — it
trades only against duty resolution:

| `p` | Count clock | `P` | Duty quantum | Clamp margin `3/P` each end | Usable duty span | Accepted `N` |
|---|---|---|---|---|---|---|
| **0** | 480 MHz | **2000** | 1/2000 = 0.050% | 0.15% | 5.15% … 94.85% | 1 … 128 |
| 1 | 240 MHz | 1000 | 1/1000 = 0.100% | 0.30% | 5.30% … 94.70% | 1 … 128 |
| 2 | 120 MHz | 500 | 1/500 = 0.200% | 0.60% | 5.60% … 94.40% | 1 … 128 |

**`p = 0` is strictly better here.** It gives the finest duty quantum and the
smallest clamp margin, costs nothing in sample-rate range, and leaves Timer B the
most divider headroom. `p = 1` and `p = 2` reach the same 240 kHz but halve and
quarter the duty resolution for no compensating gain. They are listed because
they are legal, not because there is a reason to pick them.

At `p = 0`, one duty quantum on a 5 V DC link is 2.5 mV, against the AD7606C's
76.3 uV resolution — which is the gap the duty modulator exists to close (§11).

### 16.3 Every ADC divider at 240 kHz

`F_ADC = 240 kHz / N`, and every `N` in 1…128 passes the CONVST fit at all three
clock divider powers. What eliminates the low end is not the HRTIM — it is the
readout (§9.1).

**The readout budget.** Conversion and transfer are **serial**, not overlapped:
CONVST starts the conversion, the AD7606C's BUSY falling edge raises EXTI1, and
only then does the SPI2 DMA transfer start. So

```
ADC period  >  t_conv(OSR)  +  38.4 us  +  interrupt overhead
```

The 38.4 us is exact and computed, not estimated: `TSIZE = 8` frames of 18 bits
at SCK = 3.75 MHz (SPI2 kernel = PLL2P = 120 MHz, `BaudRatePrescaler = 32`).
`t_conv` must come from the AD7606C-18 datasheet for the oversampling ratio in
use — it is not a fixed number, and at `AD7606_OSR_4` it is several times the
un-oversampled figure.

> **Discrepancy worth resolving on the rig.** A comment in `hrtim.c` puts the
> CONVST-to-DMA-complete latency at ~15–20 us. That cannot be reconciled with a
> 38.4 us transfer time, so one of the two is wrong. The 38.4 us is arithmetic
> from the configured registers; the 15–20 us appears to be an estimate. Measure
> it before trusting either, because the whole "verdict" column below moves with
> it.

The verdict column is deliberately conservative: `N <= 9` cannot work because the
transfer alone overruns the ADC period; `N` in 10…15 clears the transfer but
leaves under 25 us for conversion and interrupt overhead, so it needs measuring;
`N >= 16` leaves at least 28 us of headroom.

> **The verdict column is a PROTOTYPE constraint, not a property of the design.**
> It is entirely an artefact of the 3.75 MHz prototype SPI clock. The production
> SPI signalling rate is expected to be **50–60 MHz** (§9.1), where the same
> transfer takes 2.88 µs or 2.40 µs instead of 38.4 µs — short enough to fit
> inside a single 4.1667 µs PWM period. **At the target rate every `N` in the
> table clears the transfer**, and the binding term becomes the AD7606C's own
> conversion time at the oversampling ratio in use, plus the ~1.23 µs interrupt
> cost. Recompute the last two columns as
>
> ```
> headroom = N * 4.1667 us  -  t_conv(OSR)  -  transfer  -  1.23 us
> ```
>
> once the SPI rate and `t_conv` are both settled. The `F_ADC` column is
> unaffected — it depends only on the HRTIM dividers.

| `N` | F_ADC | ADC period | headroom over the 38.4 us prototype transfer | verdict (prototype SPI) |
|---|---|---|---|---|
| 1 | 240.000 kHz | 4.17 us | -34.2 us | **impossible** - transfer alone overruns |
| 2 | 120.000 kHz | 8.33 us | -30.1 us | **impossible** - transfer alone overruns |
| 3 | 80.000 kHz | 12.50 us | -25.9 us | **impossible** - transfer alone overruns |
| 4 | 60.000 kHz | 16.67 us | -21.7 us | **impossible** - transfer alone overruns |
| 5 | 48.000 kHz | 20.83 us | -17.6 us | **impossible** - transfer alone overruns |
| 6 | 40.000 kHz | 25.00 us | -13.4 us | **impossible** - transfer alone overruns |
| 7 | 34.286 kHz | 29.17 us | -9.2 us | **impossible** - transfer alone overruns |
| 8 | 30.000 kHz | 33.33 us | -5.1 us | **impossible** - transfer alone overruns |
| 9 | 26.667 kHz | 37.50 us | -0.9 us | **impossible** - transfer alone overruns |
| 10 | 24.000 kHz | 41.67 us | +3.3 us | marginal - verify t_conv on the rig |
| 11 | 21.818 kHz | 45.83 us | +7.4 us | marginal - verify t_conv on the rig |
| 12 | 20.000 kHz | 50.00 us | +11.6 us | marginal - verify t_conv on the rig |
| 13 | 18.462 kHz | 54.17 us | +15.8 us | marginal - verify t_conv on the rig |
| 14 | 17.143 kHz | 58.33 us | +19.9 us | marginal - verify t_conv on the rig |
| 15 | 16.000 kHz | 62.50 us | +24.1 us | marginal - verify t_conv on the rig |
| 16 | 15.000 kHz | 66.67 us | +28.3 us | usable |
| 17 | 14.118 kHz | 70.83 us | +32.4 us | usable |
| 18 | 13.333 kHz | 75.00 us | +36.6 us | usable |
| 19 | 12.632 kHz | 79.17 us | +40.8 us | usable |
| 20 | 12.000 kHz | 83.33 us | +44.9 us | usable |
| 21 | 11.429 kHz | 87.50 us | +49.1 us | usable |
| 22 | 10.909 kHz | 91.67 us | +53.3 us | usable |
| 23 | 10.435 kHz | 95.83 us | +57.4 us | usable |
| 24 | 10.000 kHz | 100.00 us | +61.6 us | usable |
| 25 | 9.600 kHz | 104.17 us | +65.8 us | usable |
| 26 | 9.231 kHz | 108.33 us | +69.9 us | usable |
| 27 | 8.889 kHz | 112.50 us | +74.1 us | usable |
| 28 | 8.571 kHz | 116.67 us | +78.3 us | usable |
| 29 | 8.276 kHz | 120.83 us | +82.4 us | usable |
| 30 | 8.000 kHz | 125.00 us | +86.6 us | usable |
| 31 | 7.742 kHz | 129.17 us | +90.8 us | usable |
| 32 | 7.500 kHz | 133.33 us | +94.9 us | usable |
| 33 | 7.273 kHz | 137.50 us | +99.1 us | usable |
| 34 | 7.059 kHz | 141.67 us | +103.3 us | usable |
| 35 | 6.857 kHz | 145.83 us | +107.4 us | usable |
| 36 | 6.667 kHz | 150.00 us | +111.6 us | usable |
| 37 | 6.486 kHz | 154.17 us | +115.8 us | usable |
| 38 | 6.316 kHz | 158.33 us | +119.9 us | usable |
| 39 | 6.154 kHz | 162.50 us | +124.1 us | usable |
| 40 | 6.000 kHz | 166.67 us | +128.3 us | usable |
| 41 | 5.854 kHz | 170.83 us | +132.4 us | usable |
| 42 | 5.714 kHz | 175.00 us | +136.6 us | usable |
| 43 | 5.581 kHz | 179.17 us | +140.8 us | usable |
| 44 | 5.455 kHz | 183.33 us | +144.9 us | usable |
| 45 | 5.333 kHz | 187.50 us | +149.1 us | usable |
| 46 | 5.217 kHz | 191.67 us | +153.3 us | usable |
| 47 | 5.106 kHz | 195.83 us | +157.4 us | usable |
| 48 | 5.000 kHz | 200.00 us | +161.6 us | usable |
| 49 | 4.898 kHz | 204.17 us | +165.8 us | usable |
| 50 | 4.800 kHz | 208.33 us | +169.9 us | usable |
| 51 | 4.706 kHz | 212.50 us | +174.1 us | usable |
| 52 | 4.615 kHz | 216.67 us | +178.3 us | usable |
| 53 | 4.528 kHz | 220.83 us | +182.4 us | usable |
| 54 | 4.444 kHz | 225.00 us | +186.6 us | usable |
| 55 | 4.364 kHz | 229.17 us | +190.8 us | usable |
| 56 | 4.286 kHz | 233.33 us | +194.9 us | usable |
| 57 | 4.211 kHz | 237.50 us | +199.1 us | usable |
| 58 | 4.138 kHz | 241.67 us | +203.3 us | usable |
| 59 | 4.068 kHz | 245.83 us | +207.4 us | usable |
| 60 | 4.000 kHz | 250.00 us | +211.6 us | usable |
| 61 | 3.934 kHz | 254.17 us | +215.8 us | usable |
| 62 | 3.871 kHz | 258.33 us | +219.9 us | usable |
| 63 | 3.810 kHz | 262.50 us | +224.1 us | usable |
| 64 | 3.750 kHz | 266.67 us | +228.3 us | usable |
| 65 | 3.692 kHz | 270.83 us | +232.4 us | usable |
| 66 | 3.636 kHz | 275.00 us | +236.6 us | usable |
| 67 | 3.582 kHz | 279.17 us | +240.8 us | usable |
| 68 | 3.529 kHz | 283.33 us | +244.9 us | usable |
| 69 | 3.478 kHz | 287.50 us | +249.1 us | usable |
| 70 | 3.429 kHz | 291.67 us | +253.3 us | usable |
| 71 | 3.380 kHz | 295.83 us | +257.4 us | usable |
| 72 | 3.333 kHz | 300.00 us | +261.6 us | usable |
| 73 | 3.288 kHz | 304.17 us | +265.8 us | usable |
| 74 | 3.243 kHz | 308.33 us | +269.9 us | usable |
| 75 | 3.200 kHz | 312.50 us | +274.1 us | usable |
| 76 | 3.158 kHz | 316.67 us | +278.3 us | usable |
| 77 | 3.117 kHz | 320.83 us | +282.4 us | usable |
| 78 | 3.077 kHz | 325.00 us | +286.6 us | usable |
| 79 | 3.038 kHz | 329.17 us | +290.8 us | usable |
| 80 | 3.000 kHz | 333.33 us | +294.9 us | usable |
| 81 | 2.963 kHz | 337.50 us | +299.1 us | usable |
| 82 | 2.927 kHz | 341.67 us | +303.3 us | usable |
| 83 | 2.892 kHz | 345.83 us | +307.4 us | usable |
| 84 | 2.857 kHz | 350.00 us | +311.6 us | usable |
| 85 | 2.824 kHz | 354.17 us | +315.8 us | usable |
| 86 | 2.791 kHz | 358.33 us | +319.9 us | usable |
| 87 | 2.759 kHz | 362.50 us | +324.1 us | usable |
| 88 | 2.727 kHz | 366.67 us | +328.3 us | usable |
| 89 | 2.697 kHz | 370.83 us | +332.4 us | usable |
| 90 | 2.667 kHz | 375.00 us | +336.6 us | usable |
| 91 | 2.637 kHz | 379.17 us | +340.8 us | usable |
| 92 | 2.609 kHz | 383.33 us | +344.9 us | usable |
| 93 | 2.581 kHz | 387.50 us | +349.1 us | usable |
| 94 | 2.553 kHz | 391.67 us | +353.3 us | usable |
| 95 | 2.526 kHz | 395.83 us | +357.4 us | usable |
| 96 | 2.500 kHz | 400.00 us | +361.6 us | usable |
| 97 | 2.474 kHz | 404.17 us | +365.8 us | usable |
| 98 | 2.449 kHz | 408.33 us | +369.9 us | usable |
| 99 | 2.424 kHz | 412.50 us | +374.1 us | usable |
| 100 | 2.400 kHz | 416.67 us | +378.3 us | usable |
| 101 | 2.376 kHz | 420.83 us | +382.4 us | usable |
| 102 | 2.353 kHz | 425.00 us | +386.6 us | usable |
| 103 | 2.330 kHz | 429.17 us | +390.8 us | usable |
| 104 | 2.308 kHz | 433.33 us | +394.9 us | usable |
| 105 | 2.286 kHz | 437.50 us | +399.1 us | usable |
| 106 | 2.264 kHz | 441.67 us | +403.3 us | usable |
| 107 | 2.243 kHz | 445.83 us | +407.4 us | usable |
| 108 | 2.222 kHz | 450.00 us | +411.6 us | usable |
| 109 | 2.202 kHz | 454.17 us | +415.8 us | usable |
| 110 | 2.182 kHz | 458.33 us | +419.9 us | usable |
| 111 | 2.162 kHz | 462.50 us | +424.1 us | usable |
| 112 | 2.143 kHz | 466.67 us | +428.3 us | usable |
| 113 | 2.124 kHz | 470.83 us | +432.4 us | usable |
| 114 | 2.105 kHz | 475.00 us | +436.6 us | usable |
| 115 | 2.087 kHz | 479.17 us | +440.8 us | usable |
| 116 | 2.069 kHz | 483.33 us | +444.9 us | usable |
| 117 | 2.051 kHz | 487.50 us | +449.1 us | usable |
| 118 | 2.034 kHz | 491.67 us | +453.3 us | usable |
| 119 | 2.017 kHz | 495.83 us | +457.4 us | usable |
| 120 | 2.000 kHz | 500.00 us | +461.6 us | usable |
| 121 | 1.983 kHz | 504.17 us | +465.8 us | usable |
| 122 | 1.967 kHz | 508.33 us | +469.9 us | usable |
| 123 | 1.951 kHz | 512.50 us | +474.1 us | usable |
| 124 | 1.935 kHz | 516.67 us | +478.3 us | usable |
| 125 | 1.920 kHz | 520.83 us | +482.4 us | usable |
| 126 | 1.905 kHz | 525.00 us | +486.6 us | usable |
| 127 | 1.890 kHz | 529.17 us | +490.8 us | usable |
| 128 | 1.875 kHz | 533.33 us | +494.9 us | usable |

### 16.4 Control-loop rate: `F_REG = F_ADC / M`

`M` is any integer 1…65535 and is the one knob that can be changed while
running. `Ts = M / F_ADC`. The reachable loop rates for the usable `N` values:

| `N` | F_ADC | M=1 | M=2 | M=4 | M=8 | M=16 | M=32 | M=64 |
|---|---|---|---|---|---|---|---|---|
| 16 | 15.000 kHz | 15.000 kHz | 7.500 kHz | 3.750 kHz | 1.875 kHz | 937.5 Hz | 468.8 Hz | 234.4 Hz |
| 20 | 12.000 kHz | 12.000 kHz | 6.000 kHz | 3.000 kHz | 1.500 kHz | 750.0 Hz | 375.0 Hz | 187.5 Hz |
| 24 | 10.000 kHz | 10.000 kHz | 5.000 kHz | 2.500 kHz | 1.250 kHz | 625.0 Hz | 312.5 Hz | 156.2 Hz |
| 32 | 7.500 kHz | 7.500 kHz | 3.750 kHz | 1.875 kHz | 937.5 Hz | 468.8 Hz | 234.4 Hz | 117.2 Hz |
| 40 | 6.000 kHz | 6.000 kHz | 3.000 kHz | 1.500 kHz | 750.0 Hz | 375.0 Hz | 187.5 Hz | 93.8 Hz |
| 48 | 5.000 kHz | 5.000 kHz | 2.500 kHz | 1.250 kHz | 625.0 Hz | 312.5 Hz | 156.2 Hz | 78.1 Hz |
| 60 | 4.000 kHz | 4.000 kHz | 2.000 kHz | 1.000 kHz | 500.0 Hz | 250.0 Hz | 125.0 Hz | 62.5 Hz |
| 64 | 3.750 kHz | 3.750 kHz | 1.875 kHz | 937.5 Hz | 468.8 Hz | 234.4 Hz | 117.2 Hz | 58.6 Hz |
| 80 | 3.000 kHz | 3.000 kHz | 1.500 kHz | 750.0 Hz | 375.0 Hz | 187.5 Hz | 93.8 Hz | 46.9 Hz |
| 96 | 2.500 kHz | 2.500 kHz | 1.250 kHz | 625.0 Hz | 312.5 Hz | 156.2 Hz | 78.1 Hz | 39.1 Hz |
| 120 | 2.000 kHz | 2.000 kHz | 1.000 kHz | 500.0 Hz | 250.0 Hz | 125.0 Hz | 62.5 Hz | 31.2 Hz |
| 128 | 1.875 kHz | 1.875 kHz | 937.5 Hz | 468.8 Hz | 234.4 Hz | 117.2 Hz | 58.6 Hz | 29.3 Hz |

Below `M = 1` there is nothing — the loop cannot run faster than the ADC. Above
the right-hand column the loop keeps slowing linearly; `M = 65535` at `N = 128`
would put F_REG at 0.029 Hz, which is a sanity limit rather than a useful
setting.

Two things move when `M` moves, both automatically:

- `Ts` is recomputed from the achieved `F_ADC` and republished in
  `regulator_ts`, so the PI integrator stays correct.
- Unless `FEEDBACK_FILTER_DIVIDER` is non-zero, the anti-alias corner is
  re-selected under the `F_ADC/(8M)` rule — see §16.5.

The waveform generator is capped at `0.25 x F_REG` (§10.5), so the right-hand
columns are also the setpoint-generator bandwidth.

### 16.5 Feedback filter corner selected automatically

With `FEEDBACK_FILTER_DIVIDER = 0` the corner follows `F_ADC/(8M)` with `M`
rounded **down** to a power of two, which is why non-power-of-two `M` values
share a row with the power of two below them:

| `M` | auto divisor | corner at N=16 (15.000 kHz) | corner at N=32 (7.500 kHz) | corner at N=64 (3.750 kHz) | corner at N=128 (1.875 kHz) |
|---|---|---|---|---|---|
| 1 | `F_ADC/8` | 1875.0 Hz | 937.5 Hz | 468.8 Hz | 234.4 Hz |
| 2 | `F_ADC/16` | 937.5 Hz | 468.8 Hz | 234.4 Hz | 117.2 Hz |
| 3 | `F_ADC/16` | 937.5 Hz | 468.8 Hz | 234.4 Hz | 117.2 Hz |
| 4 | `F_ADC/32` | 468.8 Hz | 234.4 Hz | 117.2 Hz | 58.6 Hz |
| 6 | `F_ADC/32` | 468.8 Hz | 234.4 Hz | 117.2 Hz | 58.6 Hz |
| 8 | `F_ADC/64` | 234.4 Hz | 117.2 Hz | 58.6 Hz | 29.3 Hz |
| 12 | `F_ADC/64` | 234.4 Hz | 117.2 Hz | 58.6 Hz | 29.3 Hz |
| 16 | `F_ADC/128` | 117.2 Hz | 58.6 Hz | 29.3 Hz | 14.6 Hz |
| 24 | `F_ADC/128` | 117.2 Hz | 58.6 Hz | 29.3 Hz | 14.6 Hz |
| 32 | `F_ADC/256` | 58.6 Hz | 29.3 Hz | 14.6 Hz | 7.3 Hz |
| 48 | `F_ADC/256` | 58.6 Hz | 29.3 Hz | 14.6 Hz | 7.3 Hz |
| 64 | `F_ADC/512` | 29.3 Hz | 14.6 Hz | 7.3 Hz | 3.7 Hz |
| 128 | `F_ADC/512` | 29.3 Hz | 14.6 Hz | 7.3 Hz | 3.7 Hz |

For any power-of-two `M` up to 64 the corner lands exactly on `F_REG/8` — that is
the whole point of the rule, and it is what holds the crossover phase lag near
36 degrees down the table (§12.3). **Above `M = 64` the rule runs out of table**:
`8M` would exceed `F_ADC/512`, the narrowest entry float32 can describe (§12.2),
so it clamps there and the corner stops tracking the loop rate. At `M = 128` the
filter is twice as wide relative to the loop as the rule intends, and wider still
beyond — so the constant-phase claim does not extend past `M = 64`.

An operator override replaces all of this with `F_ADC/divisor` snapped to the
nearest table entry, and invalidates the phase figures.

### 16.6 What does not change with any of this

Fixed by the 480 MHz / 240 kHz pair regardless of `N` and `M`:

| Quantity | Value | Source |
|---|---|---|
| PWM period | 4.1667 us | 1 / F_PWM |
| Duty-modulator interrupt rate | 240 kHz | one step per PWM period |
| Duty-modulator CPU load | 78.2 cycles x 240 kHz = **3.91%** of the core | measured, §9.2 |
| Compare-preload actuation delay | up to 4.1667 us | §9.3 |
| Switching-ripple alias | DC, always | F_PWM is exactly `N x F_ADC`, §13.1 |
| Duty quantum at `p = 0` | 1/2000 = 0.05% (2.5 mV on a 5 V link) | §16.2 |
| Modulator excursion | 3 ticks = 0.15% duty | §11.3 |

The ADC-interrupt load does scale, but stays small: at ~588 cycles per conversion
it is 1.8% of the core at `N = 16` (15 kHz), 0.9% at `N = 32` (7.5 kHz) and 0.23%
at `N = 128` (1.875 kHz). Added to the modulator's fixed 3.91%, the fast path
costs under 6% of the core at every `N` in the usable range.

### 16.7 Picking a set

With F_PWM settled, the remaining decisions collapse to three:

1. **`p = 0`, `P = 2000`.** §16.2 — no reason to choose otherwise.
2. **`N`** from the readout budget and the aliasing map. On the prototype's
   3.75 MHz SPI that means `N >= 16` for headroom; at the intended 50–60 MHz SPI
   the transfer stops binding and the floor is set by `t_conv(OSR)` instead
   (§9.1), so re-derive it rather than carrying `N >= 16` forward. Either way,
   check where the measured output-LC resonance folds through `F_ADC` and then
   `F_REG` (§13), and avoid any `N` that puts an integer multiple of `F_ADC` on
   that resonance — those alias to DC and no filter can recover them.
3. **`M`** for the loop bandwidth, remembering it is live and that the filter
   corner tracks it.

Then flash, read back the four achieved-value registers to confirm nothing was
rejected (§8), and watch `MODULATOR_UNDERRUNS` stay at zero (§9.2).

### 16.8 Rev 2 — the corrector supply's design point at M=6 (superseded by §16.9, Rev 5)

**Superseded.** `M` is now locked at 1, not 6 — see §16.9. This subsection is
retained as the historical record of the design point active between Rev 2 and
Rev 4, since the corrector design reference's own revision log references it.

Sourced from the corrector supply design reference (Rev 9–10), not derived
within this document:

| Knob | Value | Source |
|---|---|---|
| `p`, `P` | 0, 2000 | §16.2 — unchanged, still the strictly-better choice |
| `N` | **5** | F_ADC = F_PWM/N = 48 kHz, design reference §1.4 |
| `M` | **6** | F_REG = F_ADC/M = 8 kHz, design reference §1.4, §7.1 |
| `FEEDBACK_FILTER_DIVIDER` | **not yet locked** | see conflict below |

**CONVST fit**: passes. `N·P = 10,000`, exact at `steps = 0`, `convst_period =
10,000 ≤ 65,533`, comfortably clear of `compare_min(0) = 3`.

**Readout budget — fails on the prototype, requires the production SPI target.**
F_ADC = 48 kHz gives a 20.83 µs ADC period. The prototype's SPI2 transfer alone
takes 38.4 µs (§9.1) — almost twice the available period. Nothing in the
firmware will reject this (§8 only validates HRTIM registers, §9 constraints
are not enforced in code), so on the current rig this design point will silently
fail to keep up, not refuse to boot. **This design point requires the 50–60 MHz
production SPI target** (§9.1), where the transfer drops to 2.4–2.9 µs and the
ceiling reverts to `t_conv(OSR)` — still to be confirmed against the AD7606C-18
datasheet for the oversampling ratio in use. This also means `N = 5` conflicts
with §16.7's general prototype guidance of `N ≥ 16` for readout headroom — that
guidance assumes the 3.75 MHz prototype SPI and does not apply once the
production SPI is in place.

**Anti-alias filter corner — open, not automatic.** `M = 6` rounds down to 4
under the automatic rule, giving a corner of F_ADC/32 = 1.5 kHz. §13.3 shows
this costs 28–112° of phase across the design reference's 0.5–2 kHz crossover
candidates — enough to threaten the loop's entire phase-margin budget on its
own. **Do not leave this on automatic for this design point.** An explicit
override to `fs/8` (6.0 kHz) or `fs/6` (8.0 kHz) keeps the phase cost to
7–28° across the same crossover range (§13.3) at some loss of alias rejection
at the 10.7 kHz output-filter resonance (§13). Locking the exact override, and
re-running the design reference's §7.5–7.6 phase-margin analysis with this term
included, is carried as a joint open item between the two documents.

**Aliasing**: the 10.7 kHz output-filter resonance sits below `F_ADC/2 = 24 kHz`
(not aliased by sampling) but folds through the `M = 6` decimation stage to
≈2.7 kHz inside the loop band (§13). The filter's own damping (Q≈1, design
reference §5.4) makes this a smaller concern than a lightly-damped resonance
would be, but it has not been measured on assembled hardware, which is what §13
recommends before treating any of this as final.

### 16.9 `M = 1` (F_REG = F_ADC = 48 kHz) `[LOCKED, Rev 5]`

The design reference's §7.5.1 explored, and its Rev 14 locked, running the
regulation divider at `M = 1` instead of `M = 6`, prompted by how much of
§16.8's picture hinged on the still-unconfirmed same-period-vs-next-period
register-write question. `M` is the one knob in this whole chain that is live
(§6) — this was a single `SHARED.regulation_divider` write, not a reset.

**What changed, mechanically:**

| Quantity | At `M = 6` (§16.8, superseded) | At `M = 1` (locked) |
|---|---|---|
| F_REG | 8 kHz | **48 kHz** |
| `Ts` | 125 µs | **20.83 µs** |
| Decimation ratio (§13.3, design reference §7.3) | 6:1 | **1:1 — no decimation** |
| Auto anti-alias corner (`F_ADC/(8·M_rounded)`) | M rounds to 4 → F_ADC/32 = 1.5 kHz (**wrong for this crossover**, §13.3) | M rounds to 1 (already a power of two) → F_ADC/8 = **6.0 kHz — the value §13.3 otherwise had to override to manually** |
| `FEEDBACK_FILTER_DIVIDER` | must be overridden (`fs/8` or `fs/6`) | **`0` (automatic) — locked, correct at this M** |
| Waveform generator cap (`0.25·F_REG`, §10.5) | 2 kHz | 12 kHz (headroom only; the design needs ~200 Hz) |

**Three consequences worth separating**, since they don't all move for the same reason:

1. **The automatic anti-alias rule stops being a trap.** At `M = 6` the default (`FEEDBACK_FILTER_DIVIDER = 0`) silently selects a corner that would break the loop's phase margin (§13.3) — a configuration that looks unremarkable in `SHARED` but is quietly wrong. At `M = 1` the default is correct, because the rule's "hold phase constant relative to F_REG" design intent (§12.3) actually applies when the crossover is a reasonable fraction of F_REG, which is true again once F_REG is 48 kHz instead of 8 kHz.
2. **§13.3's "sample-combination method" question (design reference §7.3) stops being a question.** With `Ts = 1/F_ADC`, every ADC sample *is* a loop iteration; there is no averaging window to choose an architecture for.
3. **The delay budget's worst case — not its best case — improves sharply.** The "wait for the next loop period" term in T_d shrinks from `T_loop = 125 µs` to `20.83 µs`, a 6× reduction that lands entirely on the case that was already the risk (next-period register writes). The best case (same-period writes, ≈10 µs) doesn't move, because it was never bounded by the loop period to begin with. The design reference's combined three-term phase budget (T_d + this biquad + the analog RC pre-filter, §13.3) at this locked M: PM ≥ 55° holds to ≈1.66 kHz best-case (unchanged) and **≈1.23 kHz worst-case (up from ≈532 Hz)**.

**What this doesn't do**: it doesn't raise the achievable crossover ceiling in the best case, and it doesn't answer the same-period-vs-next-period question — it just makes the answer to that question much less consequential. If a future measurement shows next-period writes are what the hardware actually does, `M = 1` is the difference between a loop that's barely usable above 500 Hz and one that comfortably covers the 200 Hz bandwidth this supply actually needs.

**Still open, independent of the M=1 lock**: the PI iteration inside the ADC DMA-complete interrupt (§10.2) now runs on every conversion instead of one in six — the "small" cost quoted in §9.2's CPU budget table needs re-measuring at this rate, not assumed to still be small. Locking `M` doesn't remove the need to check this; it fixes the parameter the check is run against. See the design reference's own Rev 14 open item.

---

## 17. Document revision history

The revision is carried in the **filename** as well as in the header above, so a
copy of this document is always self-identifying once it has been detached from
the repository — pasted into a ticket, attached to an email, or uploaded as
project context.

Revisions are numbered: `_rev1`, `_rev2`, `_rev3`, … Every issue of this document
gets the next number, whether the change is a corrected figure or a full
restructure — the number says *which* issue, not how big the change was. That is
what the renumbering note at the end of each Change cell is for (Rev 2 — see the
table below): it is the one distinction that matters to anything citing this
document, because a restructure is where external cross-references break.

| Rev | Change |
|---|---|
| Rev 1 | Initial issue. Covers: the system shape and boot-time versus runtime split for every timing value (§1), and the four-divider chain from the HRTIM kernel clock to the control loop (§2). Each knob in turn — clock divider power, period counts, ADC divider, regulation divider — with its range, what it actually controls, and the reachable frequency spans (§3–§6), gathered into a single reachable-space summary (§7). The CONVST fit and exact-shift constraints that couple the ADC divider to the period counts, with the accepted-`N` ranges they produce (§5.2), and the CONVST pulse width that caps the sample rate (§5.3). The validation, rejection and fallback rules, including why a CONVST-fit failure reverts the whole set rather than one field (§8). The three classes of constraint the timebase does not enforce: the ADC readout budget, the CPU budget, and actuation latency (§9). The control law, duty-limit layering, enable ordering, setpoint sources and telemetry (§10); the duty modulator's excursion and clamp margin (§11); and the feedback anti-alias filter's ratio table and automatic corner rule (§12). The two-stage aliasing map and the degenerate cases no filter can fix (§13). A file map (§14), a divider-selection checklist (§15), and the full option tables for the fixed 480 MHz / 240 kHz design point (§16). Deliberately omits every default value for the ADC divider, the regulation divider and the filter corner, because the values in the tree are test settings (§0). No sections renumbered. |
| Rev 2 | Filled in the corrector supply's chosen design point — N=5, M=6, F_ADC=48 kHz, F_REG=8 kHz — sourced from the corrector supply design reference (Rev 9–10), not derived here (§0, §16.8). Flagged that N=5 fails the prototype's readout budget and requires the production SPI target (§16.8, §9.1). Replaced §13's placeholder output-filter figures with the corrector design's actual L_f=47 µH / C_f=4.7 µF / f_f=10.7 kHz, Q≈1, and redid the alias fold-through (§13). Added §13.3: the automatic anti-alias filter corner rule, evaluated at the design reference's actual candidate crossovers rather than its own reference ratio, costs far more phase than previously apparent — a new joint open item with the design reference's §7.5–7.6 phase-margin budget. Corrected the §13.2 rule-of-thumb bullet that implied the automatic corner's phase cost is crossover-independent. No sections renumbered. |
| Rev 3 | Documented the as-built analog RC pre-filter (R=1kΩ, C=10nF, f_c≈15.9 kHz) ahead of every AD7606C-18 input — the first anti-alias stage, upstream of the digital biquad (§12.1), sized in the corrector supply design reference §6.5.1. Extended §13.3's combined phase-budget table to a third term: even in the best-case combination (T_d=10µs, biquad on `fs/8` override, plus this RC filter), phase margin fails the ≥55° target at 2 kHz (47.7°) and the usable crossover ceiling is closer to 1.5 kHz. No sections renumbered. |
| Rev 4 | Added §16.9: explored `M=1` (F_REG=F_ADC=48 kHz) against the corrector design reference's §7.5.1. Three effects, not independent: the automatic anti-alias corner rule becomes correct rather than a silent trap (F_ADC/8=6 kHz without an override); the sample-combination question (§13.3, design reference §7.3) becomes moot since decimation ratio is 1:1; and the delay budget's worst case (next-period register write) improves from ≈532 Hz to ≈1.23 kHz usable crossover, while the best case is unchanged. Flagged that the ADC-interrupt PI iteration now runs 6× more often, needing CPU-load re-measurement (§9.2) rather than assumption. §16.8 kept as the Rev 2 historical record; §16.9 does not yet supersede it as `[LOCKED]`. No sections renumbered. |
| Rev 5 | **`M=1` locked**, per the corrector supply design reference's Rev 14. §16.8 retitled to mark it superseded/historical; §16.9 retitled `[LOCKED]` and its closing note updated — the CPU-load re-measurement and the same-period-vs-next-period write question remain open, but now as verification against a fixed parameter rather than as inputs to which `M` gets chosen. No sections renumbered. |

### Rev 1 — 2026-09-03

First issue. Covers:

- The system shape and the boot-time versus runtime split for every timing value
  (§1), and the four-divider chain from the HRTIM kernel clock to the control
  loop (§2).
- Each knob in turn — clock divider power, period counts, ADC divider, regulation
  divider — with its range, what it actually controls, and the reachable
  frequency spans (§3–§6), gathered into a single reachable-space summary (§7).
- The CONVST fit and exact-shift constraints that couple the ADC divider to the
  period counts, with the accepted-`N` ranges they produce (§5.2), and the CONVST
  pulse width that caps the sample rate (§5.3).
- The validation, rejection and fallback rules, including why a CONVST-fit
  failure reverts the whole set rather than one field (§8).
- The three classes of constraint the timebase does **not** enforce: the ADC
  readout budget, the CPU budget, and actuation latency (§9).
- The control law, duty-limit layering, enable ordering, setpoint sources and
  telemetry (§10); the duty modulator's excursion and clamp margin (§11); and the
  feedback anti-alias filter's ratio table and automatic corner rule (§12).
- The two-stage aliasing map and the degenerate cases no filter can fix (§13).
- A file map (§14), a divider-selection checklist (§15), and the full option
  tables for the fixed 480 MHz / 240 kHz design point (§16).

Deliberately omits every default value for the ADC divider, the regulation
divider and the filter corner, because the values in the tree are test settings —
see §0.

### Rev 2 — 2026-09-03

Brings this document's open knobs into line with the corrector supply design
reference (Rev 9–10 of `corrector_supply_design_reference_rev10.md`), which had
by that point settled F_ADC = 48 kHz and F_REG = 8 kHz for reasons specific to
that design (ADC/loop rate split, current-loop delay budget). This is the first
point at which "the final design" mentioned throughout §0 actually exists, so
§0, §13 and §16 now state it — while §3–§12 and §16.1–§16.7's general
reachability tables are left exactly as issued in Rev 1, since they describe
firmware capability, not this design point.

Two things came out of actually working the numbers rather than leaving them
open:

- **N = 5 does not survive contact with the prototype's readout budget.** The
  general guidance in §16.7 (`N ≥ 16` on the prototype SPI) existed for exactly
  this reason, and this design point needs the production 50–60 MHz SPI to be
  real, not a future nice-to-have (§16.8).
- **The automatic anti-alias filter corner rule is the wrong tool for a
  crossover set by an external delay budget.** §12.3's "≈36°, roughly constant"
  claim is true only at its own reference ratio (0.053·F_REG); at the design
  reference's actual 0.5–2 kHz crossover candidates, the same M=6 auto corner
  costs 28–112° — a phase-budget hole neither document had priced in until now
  (§13.3, §16.8). This is left as an explicit joint open item rather than
  silently picking an override value, since the right choice depends on
  wherever the design reference's own re-run of §7.5–7.6 lands.

### Revising this document

1. Advance the revision number by one — Rev 1 becomes Rev 2, and so on. There is
   no separate major/minor step: any issue that leaves the repository takes the
   next number.
2. Rename the file to `regulation-and-timing-reference_rev<n>.md`, and update both
   the header block and the `File:` line to match.
3. Add a row to the table above and a subsection describing the change — say what
   moved and why, not only that something did.
4. **State whether any sections were renumbered, honestly, inside the Change
   cell.** (Rev 2 moved the revision log to a single two-column table, matching
   the corrector supply design reference's style — there is no longer a separate
   column for this.) Because the revision number alone does not distinguish a
   typo fix from a restructure, this is the only warning a reader gets that a
   `§n` reference they hold elsewhere — in a ticket, a commit message, a code
   comment — no longer points where it did. State it even when the answer is
   "no sections renumbered," as Rev 1 and Rev 2 both do above, so its absence is
   never ambiguous with an oversight.
5. **When re-uploading to a Claude project, remove the previous revision first.**
   A numbered filename adds a document rather than replacing one, so leaving the
   old copy in place gives the project two revisions that contradict each other,
   with nothing to indicate which is current. Note that `_rev2` does not sort or
   display next to `_rev1` in any way that makes the stale one obvious — deleting
   it is the only reliable step.

