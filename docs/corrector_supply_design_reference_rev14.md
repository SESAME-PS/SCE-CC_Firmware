# Modular Corrector Magnet Power Supply — Design Document

**Status:** Living design document — Rev 14. Updated as design decisions are made.
**Scope:** Complete electrical design of a modular, four-quadrant, precision current source for accelerator corrector magnets: DC bus and input filter, GaN H-bridge power stage, output filter, current sensing, fully digital control on an STM32H747, protection, synchronization, precision budget and calibration. Every alternative that was considered is recorded in §12 together with the reason it was adopted or dropped.

**Document conventions**
- Numbered section hierarchy. §1 introduces the use case and topology, §2 states the final design, §3–§11 design each part with the formulas needed to compute values and cutoff frequencies, §12 records alternatives and decision rationale, §13 (always last) consolidates open items.
- **Locked** decisions are marked `[LOCKED]`; exploratory or unresolved items are marked `[OPEN]`.
- Every edit to this file gets a line in the revision log, no exceptions. Errors are corrected in the open, not silently.
- Worked examples use the **baseline parameter set** of §1.4 unless stated otherwise.

---

## Revision Log

| Date | Change |
|---|---|
| Rev 0 | Initial document. ADC/DAC finalized as AD7606C-18 / MAX5318. |
| Rev 1 | Added §4.1.1 triangle-generator design procedure (TI SLAU508/TIPD108, ADI/Maxim MAX9000): set the 0.1% resistor-tolerance requirement and the op-amp bandwidth/precision tradeoff. |
| Rev 2 | Added §9 Power Stage Design: bipolar 2-level switching, LMG2100R026 (corrected from R044), DC bus sharing, current sensing left open, output filter confirmed, protection split, thermal/EMC posture. Renumbered Open Questions to §10. |
| Rev 3 | Added §11 analog average-current-mode inner-loop topology: INA241 sensing, negative-CM fix (floating bias + INA149), compensator, PWM comparator table, RC/diode dead-time. Renumbered Open Questions to §12. |
| Rev 4 | Expanded §11.1.4 into a full compensation-network design: triangular- vs sawtooth-carrier modulator model, Type-II compensator procedure, summing-junction circuit, anti-windup. |
| Rev 5 | Added §11.2 sigma-delta modulator topology: method of operation, OSR/SNR sample data showing this platform's low-OSR regime, idle-tone concern at the zero crossing, pros/cons. |
| Rev 6 | Ground-up restructure into a proper design document after dropping the analog inner loop for direct STM32H747 timer PWM. §1 use case, §2 final design/decision register, §3–§11 per-part design, §12 alternatives and rationale, §13 open items. |
| Rev 7 | Added DCCT as a parallel current-sensing candidate (§6.7): principle of operation, transducer options, multi-turn-primary sizing, burden design, error budget. §6.1 reframed as shunt-baseline/DCCT-candidate. |
| Rev 8 | Changed baseline switching frequency from 250 kHz to 240 kHz (§1.2, §1.4) and recalculated all downstream worked examples (§3.2–§3.4, §4.6, §5.2–§5.4, §7.2, §10.2, §11.1). Added §5.2 derivation of L_f from a 15 %-of-I_max worst-case ripple-current ratio, confirming the existing 47 µH choice with ~14.2 % margin. **Flagged unresolved conflict**: 240 kHz is not an integer multiple of the 50 kHz control/ADC rate required by the `[LOCKED]` rule in §4.5 (240/50 = 4.8, vs. 5×/6×/8× for 250/300/400 kHz) — carried to §13 as a new open item rather than silently resolved. |
| Rev 9 | Split the single 50 kHz control/ADC rate into two distinct rates: ADC sampling f_ADC = 48 kHz, current-loop regulation f_loop = 8 kHz (decimation ratio N = 6). This **resolves** the Rev 8 open item — f_sw/f_ADC = 240/48 = 5 and f_sw/f_loop = 240/8 = 30, both exact integers, restoring the fixed-carrier-phase assumption of §4.5. It also **opens a new critical item**: the loop's delay budget (§7.5) and its dependence on how the 6 ADC samples per loop period are combined (§7.3) mean the previously locked 3–5 kHz current-loop crossover is very likely no longer achievable with adequate phase margin at an 8 kHz update rate; §7.5–§7.6 reworked with a delay-budget/phase-margin analysis across architecture choices and a provisional ≈0.5–2 kHz crossover range, downgraded from `[LOCKED]` to `[OPEN]` pending a decision on the sample-combination architecture and bench-measured T_d. §1.2, §1.4, §2.4 (D13), §7.1, §7.3, §7.5–§7.7, §9, §13 updated accordingly. |
| Rev 10 | §5.3 output-filter procedure inverted: instead of assuming C_f and computing f_f, now target f_f directly and derive C_f = 1/[(2π·f_f)²·L_f], with L_f = 47 µH fixed from §5.2.1. Target moved to f_f ≈ 11 kHz (down from 23.2 kHz); exact C_f = 4.45 µF rounds to standard **4.7 µF**, giving actual f_f = 10.7 kHz. Recalculated ΔV_C,pp, magnet ripple current, and attenuation (§5.3), and Z_0/R_d/C_d/damping power (§5.4) for the new C_f. Added explicit statement that the ΔV_C,pp formula (§5.3) applies specifically to a triangular ripple-current waveform, with the 1/8 coefficient derived from first principles; added the ωL≫R justification for the magnet-ripple-current approximation; added the general 2nd-order-rolloff attenuation-in-dB formula. |
| Rev 11 | **Joint open item raised from the firmware timing reference (`Firmware_regulation-and-timing-reference_rev2.md`, §13.3, §16.8).** That document's digital anti-alias biquad (stepped at F_ADC=48 kHz ahead of the M=6 loop decimation) has an automatic corner-selection rule that, at this design's actual crossover candidates (0.5–2 kHz, §7.5–7.6), costs 28–112° of phase — a term this document's phase-margin budget (§7.5) has never included. Added to §13 open items below; §7.5–7.6's crossover/K_p/K_i cannot be finally locked until this term is added to the PM calculation and reconciled with the firmware document's recommended anti-alias corner override (fs/8 or fs/6). |
| Rev 12 | Added §6.5.1: first-order RC analog anti-alias filter between the INA149 output and the AD7606C-18 input (as-built hardware, documented here for the first time). Sized to R = 1 kΩ, C = 10 nF (f_c = 15.9 kHz) from the same crossover-vs-Nyquist trade-off used for the digital biquad (§13.3 of the firmware document). Confirmed against the AD7606C-18 datasheet that its ≥1 MΩ input buffer impedance is why a passive RC needs no driver op-amp, and flagged the ADC's high-bandwidth-mode setting as a related open item in §7.3. This is a **third** phase-lag contributor (1.8–7.2° across the candidate crossover range) that must be added to §7.5's budget alongside T_d and the firmware document's digital biquad — §13 open items updated with the combined three-way figure. |
| Rev 13 | Added §7.5.1: explored running the current-loop regulation rate at the ADC rate itself (M=1, F_loop=48 kHz instead of M=6/8 kHz) — a live, no-reset firmware parameter, not a hardware change. Three things resolve simultaneously: the digital biquad's automatic corner becomes correct (F_ADC/8=6 kHz) without needing the fs/8 override Rev 11 required; the §7.3 ADC-sample-combination open item becomes moot (N_dec=1, nothing to decimate); and the delay budget's worst case improves from ≈532 Hz usable crossover to ≈1.23 kHz, since the "wait a full loop period" penalty shrinks from 125 µs to 20.83 µs. Best case is unchanged (≈1.66 kHz either way), so the real effect is removing the design's fragility to the still-unconfirmed same-period-vs-next-period-write hardware question, not raising the ceiling. Recommended M=1 as the new provisional design point (§1.2, §1.4, §7.6, §7.7); flagged CPU-load re-measurement at the 6×-more-frequent PI rate as a new open item. Not yet `[LOCKED]` pending that measurement and the existing T_d confirmation. |
| Rev 14 | **M=1 (F_loop=F_ADC=48 kHz) locked**, superseding the Rev 13 provisional status. Updated §1.2, §1.4, §7.5.1, §7.6 status tags to `[LOCKED]`; added D17 to the decision register and narrowed D16's crossover estimate to ≈1.2–1.7 kHz now that M is fixed. §13 open items updated: the sample-combination question and the biquad-override question are marked resolved by this lock (not independently re-verified); the CPU-load re-measurement and the T_d same-period-vs-next-period question remain open as verification steps against a now-fixed parameter, not as open design choices. |

**Logging policy:** every edit to this document — content, table, or open-item change — gets a corresponding line in this log, no exceptions.

---

## 1. Introduction

### 1.1 Use case

The supply is a **precision bipolar current source** for accelerator corrector magnets. The load is an electromagnet — a few mH for correctors, hundreds of mH for the future higher-power class — driven in all four quadrants (bipolar current, bipolar voltage) with a primary waveform of 3 Hz sinusoid and a waveform capability of ~200 Hz. The controlling requirement is precision: 500 ppm absolute current accuracy and <0.1 % tracking between units, in an environment near critical/sensitive systems (stringent EMC) with natural-convection cooling only.

The supply must work with **many different loads**, mostly inductive. The control design therefore has to be robust to a wide range of magnet inductance and resistance without hardware retuning: the same controller board, the same firmware, per-load parameters only.

### 1.2 Requirements `[LOCKED]`

| Parameter | Value | Notes |
|---|---|---|
| DC bus | 48 V total, **±24 V rails around the analog/system ground** | Shared across channels, non-isolated |
| Per-channel output current | ±15 A peak (platform class 20 A) | See §13 reconciliation item |
| Per-channel output voltage | up to 40 V commanded (48 V theoretical) | Modulation index limited for headroom, §7.2 |
| Quadrants | 4 | Bipolar I, bipolar V |
| Waveform | 3 Hz sinusoid primary; ~200 Hz capability | |
| Absolute current accuracy | 500 ppm of full scale | 10 mA at 20 A |
| Cross-unit tracking | < 0.1 % | |
| Load | Electromagnet, 5–10 mH (corrector) to hundreds of mH (future class), ~1 Ω class | Many different loads |
| Switching frequency | 240–400 kHz (GaN), baseline 240 kHz | Thermal-budget constrained, §11. f_sw/f_ADC = 5, f_sw/f_loop = 30 (both integer, §4.5) |
| Cooling | Natural convection only | Hard constraint |
| EMC | Near critical systems — stringent | Input and output DM + CM filtering required |
| Controller | STM32H747 (Cortex-M7 480 MHz + M4 240 MHz) | Runs the current loop and generates PWM directly |
| Feedback ADC | AD7606C-18, 18-bit simultaneous sampling | `[LOCKED]` |
| ADC sample rate | 48 kHz, synchronized to a shared sync pulse | §7.3, §9 |
| Current-loop regulation rate | **48 kHz (M=1, no decimation)** `[LOCKED, Rev 14]` — was 8 kHz (M=6) at Rev 9 | See §7.5.1 |
| Scalability | Same control architecture for the 500 A / 2 kV class | |

### 1.3 General topology

```
 shared ±24 V bus ──► input filter (DM + CM, damped) ──► GaN H-bridge (2 × LMG2100R026)
                                                                │  bipolar 2-level PWM
                                                                ▼
                                             output filter (DM LC damped + CM) ──► magnet
                                                                │
                                              in-line shunt ─► INA241 ─► INA149 ─► AD7606C-18
                                                                                       │
                     STM32H747: PI + feedforward current loop ◄────────────────────────┘
                     HRTIM/TIM1 PWM with dead-time ─► digital isolators ─► gate inputs
                     fast analog OC/OV trip ─► timer fault input (hardware PWM kill)
                     48 kHz sync pulse ─► timer + ADC trigger + phase accumulator reset
                     8 kHz current-loop PI update (every 6th ADC sample)
```

The analog and digital ground is the **bus centre**. Two other reference domains exist and are handled explicitly (§2.3): the negative-rail-referenced gate-driver/sense domain, and chassis/protective earth for the CM filters.

### 1.4 Baseline parameter set for worked examples

| Symbol | Value | Meaning |
|---|---|---|
| V_bus | 48 V | Total bus (+24 V / −24 V) |
| I_max | 15 A | Per-channel peak current |
| f_sw | 240 kHz | Baseline switching frequency (range 240–400 kHz); f_sw/f_ADC = 5, f_sw/f_loop = 30 (both integer, §4.5 resolved) |
| f_ADC | 48 kHz | ADC sampling / CONVST rate |
| f_loop | 48 kHz (M=1) | Current-loop PI regulation rate `[LOCKED, Rev 14]` (was 8 kHz/M=6 at Rev 9) — N_dec = f_ADC/f_loop = 1, no decimation (§7.5.1). CPU-load re-measurement and the T_d architecture question (§13) remain open, but M itself is fixed |
| L_m, R_m | 5 mH, 1 Ω | Example corrector magnet |
| L_f, C_f | 47 µH, 4.7 µF | Output DM filter, f_f ≈ 10.7 kHz (§5.2.1, §5.3.1) |
| C_d, R_d | 4.7 µF, 4.2 Ω | Output filter damping branch (§5) |
| R_sh | 2 mΩ | Shunt (§6) |
| G_INA241 | 50 V/V | Current-sense gain (§6) |
| f_c | 3–5 kHz | Current-loop crossover target (§7) |

---

## 2. Final Design Overview

### 2.1 Architecture statement `[LOCKED]`

The supply is a **fully digital, feedforward-assisted current-mode source**: the STM32H747 measures magnet current through an 18-bit ADC sampled at 48 kHz, runs a discrete PI + feedforward controller updated at 8 kHz (§7.1, §7.3), and writes the duty cycle directly to a hardware PWM timer that drives the GaN H-bridge through digital isolators. There is **no analog inner loop and no analog modulator** — the decision and its rationale are in §12.1–§12.4. Precision is obtained from (i) the 18-bit feedback path, (ii) 2.1 ns timer edge resolution plus dithered PWM, (iii) per-unit calibration, and (iv) feedforward from identified magnet parameters.

Why this is the right fit for the use case, in one paragraph: the magnet's own electrical corner (R/L ≈ 16–32 Hz for a corrector, ~0.3 Hz for the 500 mH class) and the 3 Hz waveform are two to three orders of magnitude below what even a conservative digital loop (3–5 kHz crossover) delivers. Extra analog bandwidth buys nothing; it only adds drifting components into the accuracy chain. Meanwhile the things that *do* limit precision — sensor drift, quantization, per-unit parameter spread — are exactly what a digital loop with calibration and feedforward handles best.

### 2.2 Block diagram and signal chain

```
                          ┌──────────────────── negative-rail-referenced 5 V domain ────────────────────┐
                          │                                                                              │
   ±24 V bus ─► DM/CM     │   ┌──────────┐ HI_A/LI_A   ┌────────────┐                                    │
   input filter ─────────►│──►│ LMG2100  │◄────────────│ 4-ch       │◄── HRTIM/TIM1 (bus-centre domain)  │
   (damped LC + CM choke) │   │ leg A    │             │ digital    │◄── PWM_A, /PWM_A, PWM_B, /PWM_B    │
                          │   └────┬─────┘             │ isolator   │    with hardware dead-time         │
                          │   ┌────┴─────┐ HI_B/LI_B   └────────────┘                                    │
                          │   │ LMG2100  │◄────────────                                                  │
                          │   │ leg B    │                                                               │
                          │   └────┬─────┘   SW_A ──L_f──┬──────── R_sh ──── magnet ──── L_f ── SW_B      │
                          │        │                     │ C_f ‖ (R_d+C_d)   │                           │
                          │        │                     │ + CM choke/Y-caps │                           │
                          │  ┌─────┴──────┐              └───────────────────┘                           │
                          │  │ INA241B2   │◄── Kelvin sense across R_sh                                  │
                          │  │ (GND=−24V) │──► INA149 (subtracts live −24 V node) ──► AD7606C-18 ──► MCU │
                          └──┴────────────┴──────────────────────────────────────────────────────────────┘
```

### 2.3 Reference domains `[LOCKED]`

| Domain | Reference | Members |
|---|---|---|
| System / analog / digital ground | Bus centre (0 V, midway between +24 V and −24 V) | STM32H747, AD7606C-18, INA149 output side, all control electronics, sync interface |
| Negative-rail-referenced domain | −24 V rail (low-side source of both LMG2100R026) | LMG2100R026 VCC/logic, isolator secondary side, INA241 (local floating 5 V) |
| Chassis / PE | Enclosure | CM filter Y-capacitors, shields |

The negative-rail domain exists because the LMG2100R026's logic inputs are referenced to its low-side source (the −24 V rail) and because the INA241's common-mode range is referenced to its own GND pin (§6.3). One small isolated 5 V bias supply (1–2 W class, output negative tied to the −24 V rail) powers this whole domain; galvanic isolation is used only as a convenient level shift, the system remains non-isolated.

### 2.4 Decision register

| # | Decision | Status | Chosen | Why (details in the referenced section) |
|---|---|---|---|---|
| D1 | Control architecture | LOCKED | Fully digital PI + feedforward, direct timer PWM | Magnet dynamics ≪ digital loop bandwidth; fewer drifting parts; one firmware for many loads (§2.1, §12.1–12.4) |
| D2 | Modulator | LOCKED | HRTIM1 (or TIM1/TIM8) centre-aligned PWM with dithering | Zero-drift 2.1 ns edges replace the 0.1 %-resistor triangle generator (§7.2, §12.2) |
| D3 | Switching scheme | LOCKED | Bipolar 2-level | One duty command, symmetric legs → inherently low CM at the output, no zero-crossing dead zone (§4.1, §12.9) |
| D4 | Power device | LOCKED | 2 × TI LMG2100R026 per channel | 2.6 mΩ, 93 V, integrated driver; natural-convection margin (§4.2) |
| D5 | Dead-time generation | LOCKED | Timer dead-time generator (HRTIM pair / TIM1 DTG) | Programmable, temperature-stable; LMG2100 has no internal dead-time (§4.3, §12.8) |
| D6 | Gate-drive interface | LOCKED | 4-channel digital isolator per bridge, default-low outputs | 24 V level shift bus-centre → −24 V domain; fail-safe (§4.4) |
| D7 | Current sense | BASELINE shunt; DCCT parallel candidate | A: in-line shunt on the magnet side of the output filter, INA241B2 + INA149 (§6.2–6.6). B: zero-flux DCCT with foil burden resistor (§6.7) | Both measure true magnet current post-filter. A is small and cheap but shunt self-heating × TCR dominates the budget; B removes that term and the negative-CM chain at higher cost/size. Decided on the prototype against the §10 budget (§6.1, §12.10) |
| D8 | Feedback ADC | LOCKED | AD7606C-18 | 18-bit, simultaneous sampling, bipolar inputs match the bus-centre ground (§7.3) |
| D9 | Command DAC MAX5318 | SUPERSEDED | — | No analog command path remains (§12.6) |
| D10 | Input filter | LOCKED (topology) | Damped LC (DM) + CM choke with Y-caps | Bipolar switching draws full-load ripple from the bus (§3) |
| D11 | Output filter | LOCKED (topology) | Damped LC (DM) + CM choke with Y-caps | Undamped LC resonance would be seen by the loop; EMC (§5) |
| D12 | Protection | LOCKED | Split: analog fast trip → timer fault input; digital supervision | Hardware PWM kill needs no CPU (§8) |
| D13 | Synchronization | LOCKED | Distribute one 48 kHz edge (ADC trigger); PI executes on every 6th edge (8 kHz), compute locally | Avoids bus jitter/interpolation error in the tracking budget (§9) |
| D14 | Sigma-delta modulation as the modulator | REJECTED | — | Low OSR at 250–400 kHz; idle tones at zero crossing (§12.4) |
| D15 | DCCT | DEFERRED alternative | — | Re-evaluate for the 500 A class or if shunt TCR budget fails (§6.6, §12.10) |
| D16 | Current-loop crossover f_c | **OPEN (was LOCKED at 3–5 kHz)** | Provisional ≈1.2–1.7 kHz pending T_d architecture confirmation | M=1 locked (D17) narrows the achievable range from the earlier 0.5–2 kHz estimate; delay budget still cannot support 3–5 kHz with adequate phase margin (§7.5–7.6) |
| D17 | Regulation divider M | **LOCKED at M=1** (F_loop=F_ADC=48 kHz) | — | Explored in §7.5.1: removes the §7.3 sample-combination question, makes the digital biquad's automatic corner correct without an override, and de-risks the worst-case T_d architecture from ≈532 Hz to ≈1.23 kHz usable crossover (Rev 13–14) |

---

## 3. DC Bus and Input Filter

### 3.1 Bus definition

The bus is a shared, non-isolated 48 V source with its midpoint tied to system ground: +24 V and −24 V rails. Each channel's H-bridge sits directly across the rails; the load floats between the two switch nodes.

### 3.2 What the H-bridge draws from the bus

With bipolar 2-level switching the bridge input current is a square wave: +I_o while the diagonal (Q1/Q4) conducts (duration D·T_sw), −I_o while the other diagonal (Q2/Q3) conducts, where I_o is the (slowly varying) output current and D is the duty of the +V_bus state. Hence

```
mean bus current:        I_in,avg = (2D − 1)·I_o
ripple (AC RMS):         I_in,ac  = 2·I_o·√(D(1−D))              at f_sw and harmonics
worst case at D = 0.5:   I_in,ac  = I_o
```

For an inductive load at 3 Hz the voltage is essentially I·R_m, so D ≈ 0.5 + I_o·R_m/(2·V_bus). At I_o = 15 A, R_m = 1 Ω: D = 0.656 and **I_in,ac = 2·15·√(0.656·0.344) = 14.2 A RMS** (this figure is independent of f_sw; only its harmonic content sits at 240 kHz and multiples). This is the defining fact of the input filter: the local capacitor bank must carry essentially the full load current as switching-frequency ripple, and the shared bus must see as little of it as possible.

### 3.3 Local decoupling capacitance (C_in)

The bank directly across the bridge supplies the ripple. Its voltage ripple is

```
ΔV_in ≈ 2·I_o·D(1−D) / (f_sw·C_in)   +   ESR·2·I_o
```

Example: I_o = 15 A, D = 0.656, f_sw = 240 kHz, C_in = 100 µF → ΔV_in = 2·15·0.226 / (240 × 10³ · 100 × 10⁻⁶) = **0.28 V**, plus the ESR term (2·I_o·ESR = 30 mV per mΩ of ESR, so the bank ESR must be in the low-mΩ range). Use a low-ESR, low-ESL bank (ceramic C0G/X7R + film) rated for ≥ 15 A RMS at 240 kHz, placed at the bridge with minimum loop area. Electrolytics are not used here for ripple; they appear only in the damping branch (§3.4).

### 3.4 Differential-mode filter with damping `[LOCKED topology, OPEN values]`

Topology: series inductor L_in from the bus to the local bank C_in, with an R_d–C_d damping branch across C_in (Erickson/Middlebrook parallel-RC damping).

```
cutoff:                  f_in = 1 / (2π·√(L_in·C_in))
characteristic Z:        Z_0  = √(L_in / C_in)
damping branch:          C_d  = n·C_in     (n = 4 is the usual optimum)
optimum damping R:       R_d  = Z_0 · √( (2+n)(4+3n) / (2·n²·(4+n)) )   → R_d ≈ 0.61·Z_0 for n = 4
attenuation at f_sw:     ≈ (f_in / f_sw)²  (−40 dB/decade above f_in, with the damping branch flattening the peak)
```

Design rules:
1. Choose f_in ≥ 10 × the current-loop crossover so the filter does not enter the loop dynamics, and ≤ f_sw/20 for ≥ 26 dB attenuation of the fundamental (more for harmonics).
2. Stability with the converter (Middlebrook criterion): the filter output impedance must stay well below the converter input impedance at all frequencies; the damping branch caps |Z_out| at resonance to roughly R_d.
3. The damping capacitor C_d may be an electrolytic whose ESR *is* R_d; it does not carry switching ripple (blocked by R_d).

Example: L_in = 4.7 µH, C_in = 100 µF → f_in = 7.3 kHz, Z_0 = 0.22 Ω, C_d = 400 µF (470 µF electrolytic), R_d ≈ 0.13 Ω (ESR of the electrolytic or a discrete resistor). Attenuation at 240 kHz ≈ (7.3/240)² → **−61 dB** (essentially unchanged from the 250 kHz case — f_in sits nearly two decades below either); the shared bus then sees ≈ 14.2 A × 10⁻³ ≈ 13 mA RMS from this channel.

### 3.5 Common-mode input filter `[LOCKED topology, OPEN values]`

CM current is injected into the bus by dV/dt at the switch nodes through parasitic capacitance to chassis. Filter: CM choke L_cm on the ±24 V pair, Y-capacitors C_y from each rail to chassis.

```
f_cm = 1 / (2π·√(L_cm · 2·C_y))
```

Example: L_cm = 1 mH, C_y = 4.7 nF each → f_cm ≈ 52 kHz; ≈ −27 dB at 240 kHz (essentially unchanged from the 250 kHz case) and −40 dB/decade beyond. Y-capacitor value is bounded by the facility's allowable leakage current to PE (an EMC open item, §13). Keep the CM choke on the bus side of the DM stage so the DM capacitor bank does not shunt CM noise into the bus.

### 3.6 Multi-channel bus sizing `[OPEN]`

Bulk capacitance for the *shared* bus is sized against the worst-case sum of channel average-current transients (3 Hz sinusoids at various phases) rather than switching ripple, which the per-channel filters absorb. Needs the maximum number of channels per bus; item carried in §13.

---

## 4. Power Stage

### 4.1 Switching scheme — bipolar 2-level `[LOCKED]`

Diagonal pairs switch complementarily; the differential output swings the full ±V_bus every cycle. With modulation index m ∈ [−1, +1] and duty D = (1 + m)/2 of the +V_bus state:

```
v_o,avg = m · V_bus = (2D − 1) · V_bus          →  gain dv_o/dm = V_bus = 48 V
```

Consequences used elsewhere: one duty command per channel (§7); leg B is the exact complement of leg A, so one dead-time-inserted pair, mirrored, drives both legs (§4.3); the two switch nodes move symmetrically, so the **output common-mode voltage is ideally constant** — CM emissions arise only from timing asymmetry (§5.4); full-load ripple is drawn from the bus (§3.2); no dead zone at zero current (important for the bipolar zero crossing every half cycle of the 3 Hz waveform). Trade-off accepted: higher output ripple and switching loss than unipolar switching (§12.9).

### 4.2 Power devices — TI LMG2100R026 `[LOCKED]`

| Spec | Value |
|---|---|
| Voltage rating | 93 V continuous / 100 V pulsed |
| Current rating | 53 A continuous |
| R_DS(on) per FET | 2.6 mΩ (R026; R044 = 4.4 mΩ variant) |
| Logic inputs HI/LI | Independent, TTL-compatible, 3.3 V or 5 V, referenced to the low-side source |
| Protection | UVLO, bootstrap overvoltage clamp; **no internal dead-time / overlap protection** |
| HI/LI propagation-delay mismatch | < 10 ns |

Margins: 48 V bus vs 93 V (1.9×); 15 A vs 53 A (3.5×). Two devices per channel, one per leg. Because there is no internal overlap protection, dead-time is a system responsibility (§4.3).

### 4.3 Dead-time generation — timer hardware `[LOCKED]`

The PWM timer inserts dead-time; the analog RC/diode network of the earlier analog design is dropped (§12.8).

- **HRTIM1**: outputs coupled in pairs for dead-time insertion; kernel clock 480 MHz → 2.08 ns dead-time granularity.
- **TIM1/TIM8** (fallback): programmable dead-time generator (DTG) at up to 240 MHz → 4.17 ns granularity.

Target dead-time is the GaN-appropriate 8–10 ns used on TI's own LMG2100 evaluation board, **plus the isolator channel-to-channel skew** (§4.4), i.e. set t_dead = 10 ns + skew_max and verify on the bench that no shoot-through or excessive body-diode-equivalent conduction occurs. Dead-time is a duty-cycle error source (≈ 2·t_dead·f_sw of full scale: 2·10 ns·240 kHz = 0.48 %) that is *identical in both directions* under bipolar switching and is absorbed by the closed loop; its temperature stability is what matters, and a timer-generated value is constant.

### 4.4 Gate-drive interface and level shifting `[LOCKED]`

The STM32 outputs are bus-centre-referenced; the LMG2100 inputs are −24 V-referenced. A **4-channel digital isolator** per bridge (HI_A, LI_A, HI_B, LI_B) provides the level shift; the secondary side is powered by the negative-rail-referenced 5 V domain (§2.3).

Selection criteria: propagation delay ~10–20 ns (a fixed delay is harmless — it is common to all four channels — but it adds to the control latency budget in §7.5); channel-to-channel skew ≤ 2–3 ns (adds directly to dead-time, §4.3); **outputs default LOW** when the MCU-side supply is absent so the bridge idles with all switches off; CMTI ≥ 50 kV/µs (the whole secondary domain does not move, so CMTI is not stressed here, but the rating is free). Candidates: TI ISO774x (default-low "F" variants), Skyworks Si86xx, ADI ADuM series — `[OPEN]` down-select against measured skew.

Alternatives rejected: discrete transistor level shifters (tolerance-driven skew), referencing the MCU to the −24 V rail (violates the bus-centre ground definition), driving the MCU's 3.3 V outputs through a series capacitor (no DC path, unsafe idle state).

### 4.5 Switching frequency selection `[LOCKED]`

f_sw ∈ [240, 400] kHz, chosen as an integer multiple of the ADC sample rate f_ADC so the ADC samples at a fixed carrier phase every cycle (§7.3). Higher f_sw shrinks filters (§3, §5) and raises PWM ripple frequency but costs switching loss (natural convection, §11) and PWM resolution (§7.2).

**Rev 9 status — resolved.** With f_ADC = 48 kHz (Rev 9, was the combined 50 kHz control/ADC rate), f_sw/f_ADC = 240/48 = **5**, an exact integer, so the fixed-carrier-phase assumption holds and this section is re-locked. As a bonus, f_sw/f_loop = 240/8 = **30** is also an exact integer, so the PWM period boundary aligns cleanly with the slower 8 kHz current-loop update as well — useful if compare-register writes are gated to loop-period boundaries (§7.5).

### 4.6 Losses (for the thermal design, §11)

```
Conduction (both diagonals, two FETs in series):  P_cond = I_o,rms² · 2·R_DS(on) = 15² · 5.2 mΩ ≈ 1.2 W at 15 A
Switching (per device, approx.):                    P_sw ≈ ½·V_bus·I_o·(t_r + t_f)·f_sw + Q_oss-related term
Gate/driver:                                        P_g = Q_g·V_drv·f_sw per FET (small for GaN)
```

Switching energy figures come from the LMG2100R026 datasheet; at 240 kHz and 48 V the total is expected in the low single-digit watts per bridge (marginally lower than at the previous 250 kHz baseline, since P_sw scales linearly with f_sw). Carried as an open item for the die-temperature estimate (§13).

---

## 5. Output Filter

### 5.1 Purpose

Between the bridge and the magnet: (i) keep switching ripple out of the magnet and out of the current measurement, (ii) present a well-damped, load-independent impedance to the control loop, (iii) contain DM and CM emissions on the output cable. The magnet itself is a huge low-pass (5 mH at 240 kHz ≈ 7.5 kΩ), so the filter's job is mostly EMC and measurement cleanliness, not current ripple.

### 5.2 Ripple current in the filter inductor

With bipolar switching, the inductor voltage alternates between (V_bus − v_o) and −(V_bus + v_o):

```
ΔI_L,pp = 2·V_bus·D(1−D) / (L_f·f_sw)          maximum at D = 0.5:   ΔI_L,pp,max = V_bus / (2·L_f·f_sw)
```

This worst case at D = 0.5 (zero commanded output) is the governing design point — it occurs regardless of load, since D depends only on the commanded voltage, not on magnet R or L (§5.1). This ripple flows almost entirely into C_f because the magnet impedance is orders of magnitude higher at f_sw.

#### 5.2.1 Sizing L_f from a worst-case ripple-current ratio `[LOCKED procedure]`

Define the ripple ratio k = ΔI_L,pp,max / I_max, evaluated at the worst-case duty D = 0.5. Solving the expression above for L_f:

```
L_f = V_bus / (2·f_sw·ΔI_L,pp,max) = V_bus / (2·f_sw·k·I_max)
```

**Design point:** k = 15 %, I_max = 15 A → ΔI_L,pp,target = 0.15 × 15 A = **2.25 A pp**. With V_bus = 48 V and f_sw = 240 kHz (§1.4):

```
L_f,min = V_bus / (2·f_sw·ΔI_L,pp,target) = 48 / (2 · 240×10³ · 2.25) = 48 / 1.08×10⁶ = 44.4 µH
```

Rounding up to the nearest E12 standard value gives **L_f = 47 µH** — which is also the value already carried as the baseline throughout §5.3–§5.6, so no other section changes. Re-evaluating the actual ripple at this standard value:

```
ΔI_L,pp = V_bus / (2·L_f·f_sw) = 48 / (2 · 47×10⁻⁶ · 240×10³) = 48 / 22.56 = 2.13 A pp
ratio    = 2.13 / 15 = 14.2 %           (≈ 0.61 A RMS triangular)
```

14.2 % sits just under the 15 % target, i.e. 47 µH gives a small conservative margin rather than under-sizing the inductor. Had the arithmetic instead required a value between standard steps with no margin (or negative margin), the next standard value up (56 µH) would be the correct choice — always round up from L_f,min, never down, since rounding down increases ripple above the target ratio.

**Notes on the target ratio:** 15 % of I_max is on the higher end of common buck-derived practice (10–30 %) but was chosen deliberately over a lower value (e.g. 5–10 %) because, for a fixed ripple *ratio*, L_f scales inversely with k — a tighter ratio pushes L_f up, increasing inductor size/cost and adding series resistance without materially helping the accuracy budget, since C_f (§5.3) already attenuates this ripple by another ~41 dB before it reaches the magnet. If the §6.6 shunt-thermal or §10 precision budget later shows the residual ripple current at the sense point is a problem, tightening k and re-running this procedure is a one-line change.

### 5.3 Differential-mode LC design `[LOCKED topology and procedure; LOCKED values]`

```
cutoff:                    f_f = 1 / (2π·√(L_f·C_f))
capacitor from target f_f: C_f = 1 / [(2π·f_f)² · L_f]                    (§5.3.1, new Rev 10)
ripple voltage on C_f:     ΔV_C,pp ≈ ΔI_L,pp / (8·f_sw·C_f)                (triangular ripple current only, §5.3.2)
ripple current in magnet:  I_m,ripple,pk ≈ ΔV_C,pk / (2π·f_sw·L_m)         (valid for ωL_m ≫ R_m, §5.3.3)
attenuation, 2nd-order LC:  ratio ≈ (f_f/f_sw)²  →  dB = 20·log₁₀[(f_f/f_sw)²] = 40·log₁₀(f_f/f_sw)   (§5.3.4)
```

Placement rule for f_f: **above** the current-loop crossover by ≥ 5× (so the filter's double pole contributes little phase lag at f_c, §7.5) and **below** f_sw by ≥ 10×. With the Rev 9 crossover target of f_c ≈ 0.5–2 kHz (§7.6) and f_sw = 240 kHz, the valid window is roughly 2.5–24 kHz.

#### 5.3.1 Deriving C_f from a target f_f, instead of assuming C_f

With L_f = 47 µH fixed by the ripple-ratio sizing of §5.2.1, solving f_f = 1/(2π√(L_f·C_f)) for C_f gives:

```
C_f = 1 / [(2π·f_f)² · L_f]
```

**Target f_f ≈ 11 kHz** (chosen to sit comfortably inside the placement window, with more margin below f_sw than the previous 23.2 kHz choice, which sat right at the 10× floor when f_sw was 250 kHz):

```
C_f = 1 / [(2π × 11,000)² × 47×10⁻⁶] = 4.45 µF
```

Rounding to the nearest E12 standard value gives **C_f = 4.7 µF**. Re-evaluating the actual corner at this standard value:

```
f_f = 1 / (2π·√(47×10⁻⁶ × 4.7×10⁻⁶)) = 10.7 kHz
```

10.7 kHz clears both placement bounds with margin: f_f/f_c ≈ 10.7× the provisional 1 kHz crossover (≥5× required) and f_sw/f_f ≈ 22.4× (≥10× required, versus only ≈10.3× in the old 23.2 kHz/250 kHz design — that older value sat right at the edge of its own rule).

#### 5.3.2 Ripple voltage on C_f — triangular-waveform result, derived

`ΔV_C,pp ≈ ΔI_L,pp/(8·f_sw·C_f)` applies **specifically to a triangular current ripple** (the shape established in §5.2, since the inductor sees a constant ±voltage each half-switching-cycle). The coefficient 8 comes directly from integrating that triangle: the AC ripple current into C_f swings symmetrically between −ΔI_L,pp/2 and +ΔI_L,pp/2, and the charge delivered while it's positive — the area of the "positive lobe," a smaller triangle spanning half the switching period (T_sw/2) at half the peak amplitude (ΔI_L,pp/2) — is

```
ΔQ = ½ · (T_sw/2) · (ΔI_L,pp/2) = T_sw·ΔI_L,pp / 8
```

so ΔV_C,pp = ΔQ/C_f = ΔI_L,pp/(8·f_sw·C_f). A different ripple-current shape (e.g. sinusoidal) would give a different coefficient.

#### 5.3.3 Magnet ripple current — the ωL ≫ R approximation

The exact magnet impedance at f_sw is |Z_m| = √(R_m² + (2πf_sw·L_m)²); the formula above drops the R_m² term, valid when (2πf_sw·L_m)² ≫ R_m². At the baseline point (R_m = 1 Ω, L_m = 5 mH, f_sw = 240 kHz): 2πf_sw·L_m ≈ 7,540 Ω vs. R_m = 1 Ω — a ratio of ~7,540, so the correction from including R_m is only (R_m/ωL_m)²/2 ≈ 9×10⁻⁹, negligible to many more digits than the rest of the budget needs. This holds for the whole magnet family (§1.1): even the 500 mH class only pushes ωL_m higher, strengthening the approximation.

#### 5.3.4 Attenuation — second-order rolloff

The output filter is a two-pole (LC) network, so its magnitude response above f_f falls at **−40 dB/decade**, not −20 dB/decade — hence the squared ratio (f_f/f_sw)² rather than a simple ratio. In dB:

```
Attenuation (dB) = 20·log₁₀[(f_f/f_sw)²] = 40·log₁₀(f_f/f_sw)
```

This is the ideal-asymptote result (far above f_f, damping-branch-independent); the exact response including R_d, C_d only matters near f_f itself (§5.4).

#### 5.3.5 Worked example at the Rev 10 design point

L_f = 47 µH, C_f = 4.7 µF (§5.3.1) → f_f = 10.7 kHz. Using ΔI_L,pp = 2.13 A pp (§5.2.1):

```
ΔV_C,pp = 2.13/(8·240,000·4.7×10⁻⁶) = 0.236 V pp
magnet ripple current ≈ 0.118 V/(2π·240,000·0.005) = 15.7 µA pk ≈ 0.78 ppm of 20 A
attenuation = 40·log₁₀(10.7/240) = −54.0 dB
```

Both the ripple-on-the-magnet term and the switching-frequency attenuation improve substantially versus the old 23.2 kHz/1 µF design (which gave 74 µA pk ≈ 3.7 ppm and −41 dB) — a direct consequence of the larger C_f now used.

### 5.4 Damping `[LOCKED topology]`

At f_f the magnet looks open (2π·10.7 kHz·5 mH ≈ 336 Ω ≫ Z_0), so the L_f–C_f resonance is essentially undamped and would appear as a high-Q double pole in the plant. A parallel R_d–C_d branch across C_f damps it (same formulas as §3.4):

```
Z_0 = √(L_f/C_f);   C_d = n·C_f (n = 4);   R_d ≈ 0.61·Z_0   → resulting Q ≈ 1 (peaking < 1 dB)
```

Example: Z_0 = √(47 µ/4.7 µ) = 3.16 Ω → R_d = 1.93 Ω, C_d = 4×4.7 µF = 18.8 µF. Power in R_d ≈ (ΔV_C,rms)²/R_d ≈ (0.068 V)²/1.93 Ω ≈ 2.4 mW (using the 0.236 V pp triangular ripple from §5.3.5 at C_f = 4.7 µF; ΔV_C,rms = ΔV_C,pp/(2√3)) — an order of magnitude lower than the 24 mW of the earlier 1 µF design, since the larger C_f both lowers Z_0 and lowers the ripple voltage it has to damp. Use a film C_d and a low-inductance R_d. Alternative (R_d ‖ L_f, i.e. a resistor bypassing the inductor) is rejected because it passes switching ripple around L_f.

### 5.5 Common-mode output filter `[LOCKED topology, OPEN values]`

Bipolar switching makes the two switch nodes move symmetrically, so the ideal output CM voltage is constant; residual CM comes from dead-time asymmetry, isolator skew and layout mismatch (sub-10 ns edges at 48 V). A CM choke on the two output leads plus Y-capacitors to chassis on the magnet side: f_cm = 1/(2π·√(L_cm·2C_y)), placed in the 50–100 kHz range. The current-sense shunt sits **after** the DM stage and **inside** the CM choke (§6.2) so the shunt's common-mode is quiet.

### 5.6 Interaction with the control loop

Below f_f the plant seen by the controller is simply the magnet in series with L_f: G(s) = 1/(R_m + s(L_m + L_f)); L_f = 47 µH is negligible next to 5 mH. Above f_f the filter adds a damped double pole; with f_f ≥ 5·f_c its phase lag at f_c is a few degrees and is included in the z-domain model (§7.5) rather than ignored.

---

## 6. Current Sensing

### 6.1 Method — two candidates `[BASELINE: shunt; DCCT documented as parallel candidate]`

Two sensing methods are carried in this section and are to be compared on the prototype:

- **Option A — in-line shunt** (§6.2–§6.6): one 4-terminal Kelvin shunt in series with the magnet, read by an INA241 current-sense amplifier and re-referenced to system ground by an INA149 difference amplifier, feeding the AD7606C-18. Baseline because it is small, cheap and already worked out; its weak point is shunt self-heating × TCR (§6.6).
- **Option B — zero-flux DCCT** (§6.7): a closed-loop fluxgate current transducer whose isolated current output is read across a low-power burden resistor directly by the AD7606C-18. Removes the negative-common-mode problem and the self-heating term entirely, at higher cost, size and supply burden.

The decision criterion is the §10 error budget as measured on the prototype: if Option A cannot meet 500 ppm with a foil shunt and TCR correction, Option B becomes the baseline. Option B is in any case the expected choice for the 500 A class (§12.10).

### 6.2 Location `[LOCKED]`

In series with the magnet, **on the magnet side of the output DM filter and inside the CM choke**, adjacent to one output terminal. Reasons: (i) it measures the true magnet current — a pre-filter shunt would read filter-inductor current including the 2 A pp ripple that C_f diverts; (ii) the bus-return location is unusable because the bus is shared across channels; (iii) post-filter, the shunt's common-mode voltage is a slowly varying ±24 V (3 Hz), not a 240 kHz square wave, which relaxes the PWM-rejection burden on the amplifier. Kelvin traces leave the shunt pads as a short guarded pair.

### 6.3 The negative common-mode problem and its resolution `[LOCKED]`

With the bus-centre ground, the shunt node sits at v_node ≈ m·24 V, i.e. anywhere from −24 V to +24 V. The INA241's −5 V to +110 V common-mode range is **referenced to its own GND pin**; tied to system ground it would be violated by ~19 V at the negative end. Resolution, two stages:

1. **Local floating bias.** INA241 GND is tied to the −24 V rail and its VCC to the negative-rail-referenced 5 V domain (§2.3). Relative to that ground the shunt node spans 0–48 V, inside the rated range, with full accuracy and no external CM dividers (which would have degraded CMRR through resistor matching).
2. **INA149 subtraction of the *live* rail.** The INA241 output rides on a pedestal (≈ −24 V + VCC/2 ≈ −21.5 V). An INA149 (unity-gain difference amplifier, ±275 V common-mode range, 500 kHz bandwidth, 0.001 % nonlinearity, factory-trimmed internal resistor network) outputs V_INA241 − V(−24 V rail), referenced to system ground. The reference input must be driven from the **same physical node** the INA241 ground is tied to, so rail ripple, droop and tolerance cancel as common-mode rather than becoming a fixed, uncalibratable error.

INA149 offset (hundreds of µV class) and gain error appear after 50 V/V of gain and are handled by calibration (§10); its noise is the one item to check against the 18-bit LSB (§13).

### 6.4 Amplifier selection — INA241 `[LOCKED]`

INA241 is TI's fastest current-sense amplifier that keeps the enhanced-PWM-rejection front end (1.1 MHz bandwidth at all gains, ±10 µV max offset, ±0.01 % max gain error, 166 dB typ DC CMRR, gains 10/20/50/100/200 V/V, REF1/REF2 mid-scale configuration for bipolar current). INA296 is as fast but drops PWM rejection and is meant for high-side sensing away from switching nodes; with the shunt now post-filter, PWM rejection is less critical than in the earlier pre-filter placement, but INA241's offset and gain specs remain the reason to keep it (§12.10).

### 6.5 Shunt value and gain — worked for 15 A `[LOCKED starting point]`

Target ±1.5 V swing at ±15 A around the INA241 mid-scale reference (5 V local supply → ±2.5 V available, 1 V headroom each side), matching the AD7606C-18 ±2.5 V input range after the INA149 (unity):

```
G·R_sh = V_target / I_max = 1.5 V / 15 A = 0.1 V/A
```

| R_sh | INA241 gain | Swing at 15 A | P_sh at 15 A |
|---|---|---|---|
| **2 mΩ** | **50 V/V (B2)** | ±1.5 V | 0.45 W |
| 5 mΩ | 20 V/V (B1) | ±1.5 V | 1.13 W |
| 1 mΩ | 100 V/V (B3) | ±1.5 V | 0.23 W |

Selected: **2 mΩ, INA241B2, sense gain K_i = 0.1 V/A**, ADC LSB = 5 V/2¹⁸ = 19 µV ≙ 0.19 mA ≙ ~10 ppm of 20 A. Shunt: 4-terminal, low-TCR alloy (manganin or foil), ≥ 3 W package for thermal margin (see §6.6), 0.1 % or better, Vishay WSK/WSL, Isabellenhütte, Susumu KRL, Bourns CSS class.

### 6.5.1 Analog anti-alias RC filter (INA149 output → AD7606C-18 input) `[AS-BUILT, documented Rev 12]`

A first-order RC low-pass sits between the INA149 output and each AD7606C-18 input pin. This is a genuine **pre-sampling** anti-alias stage — distinct from, and necessary in addition to, the digital biquad of the firmware document (§12 there), which only operates on already-sampled data and therefore cannot remove anything that aliased *before* the ADC's own sample instant. Any wideband noise or RF pickup on the INA149 output that isn't synchronized to the PWM carrier will alias unpredictably into the loop band if nothing removes it ahead of the sample; the digital filter can only clean up what was already correctly captured.

**Sizing trade-off.** For a single pole, f_c = 1/(2πRC):

```
Placement rule (same form as §5.3, §5.3.1): ≥5× above the current-loop crossover
(so it doesn't dominate the phase budget) and comfortably below F_ADC/2 = 24 kHz
(so it provides real rejection before the sample).
```

A first-order filter's weak −20 dB/decade rolloff makes these two pulls compete directly: pushing f_c down for better Nyquist rejection costs disproportionate phase at the loop crossover, and pushing it up for phase headroom leaves little real attenuation by 24 kHz. **Target f_c ≈ 15 kHz** — a compromise consistent with the corresponding trade-off already made for the firmware document's digital biquad (§13.3 there recommends an explicit corner in the 6–8 kHz range for the same reason).

**Component values**: R = 1 kΩ, C = 10 nF (both E12 standard) →

```
f_c = 1/(2π × 1,000 × 10×10⁻⁹) = 15.9 kHz
```

Phase cost across the design reference's candidate crossover range (§7.6):

| f_c (loop crossover) | 500 Hz | 800 Hz | 1000 Hz | 1500 Hz | 2000 Hz |
|---|---|---|---|---|---|
| RC filter phase lag | −1.8° | −2.9° | −3.6° | −5.4° | −7.2° |

Attenuation: −5.2 dB at F_ADC/2 = 24 kHz (modest, as expected for a single pole this close to Nyquist), −23.6 dB at the 240 kHz switching fundamental, and only −1.6 dB at the 10.7 kHz output-filter resonance (§5.3.1) — deliberately left nearly unattenuated there, since that resonance is real plant information the loop needs to see, not noise to be removed.

**ADC loading and driving — confirmed compatible with a passive RC.** The AD7606C-18 datasheet specifies a minimum 1 MΩ input buffer impedance per channel, and states that the combination of single-supply operation, on-chip filtering and high input impedance eliminates the need for an external driver op-amp. This is exactly why a simple passive RC — not an active anti-alias stage — is the right topology here: the 1 kΩ source resistance forms a divider with the ≥1 MΩ input impedance of only ~0.1% (833 ppm), which is systematic and absorbed by the same per-unit gain calibration already used for the INA241/INA149 chain (§10), not a random error term.

**Open item, cross-referenced to §7.3**: the AD7606C-18 datasheet lists a per-channel selectable high-bandwidth mode (220 kHz internal bandwidth) alongside the default low-bandwidth mode, with full-scale step settling times of 15 µs and 80 µs respectively. At F_ADC = 48 kHz (20.83 µs period, §1.4), the 80 µs low-bandwidth-mode settling figure would exceed the available sample period; the 15 µs high-bandwidth-mode figure fits with some margin. **Confirm the high-bandwidth mode is selected** before relying on the 48 kHz sample rate — folded into the existing §7.3 oversampling/filter-mode open item rather than treated as new.

### 6.6 Shunt thermal and TCR budget — the dominant precision risk `[OPEN]`

At 15 A the shunt dissipates 0.45 W. In a 2512/3 W package in still air (θ_JA ~ 30–50 K/W) that is ΔT ≈ 15–25 K. Gain error = TCR·ΔT:

| TCR | ΔT = 20 K | vs 500 ppm target |
|---|---|---|
| 50 ppm/K (generic alloy) | 1000 ppm | fails |
| 20 ppm/K (manganin, typical) | 400 ppm | consumes most of the budget |
| ≤ 5 ppm/K (metal foil) | 100 ppm | acceptable |

Mitigations, in order of preference: (i) foil shunt with ≤ 5 ppm/K; (ii) larger element/copper area to cut ΔT; (iii) temperature sensor on the shunt with software correction of the calibrated TCR; (iv) DCCT (§12.10). Since the primary waveform is a 3 Hz sinusoid, the *thermal* time constant of the shunt (seconds) is slow compared to the waveform — self-heating tracks RMS, not instantaneous, current, which makes correction (iii) tractable.

### 6.7 Option B — zero-flux DCCT `[CANDIDATE]`

#### 6.7.1 Principle of operation

A DCCT (direct-current current transformer, zero-flux or fluxgate type) is a closed-loop transducer: the primary conductor passes through a toroidal core; a fluxgate detector senses any residual flux; an amplifier drives a secondary winding of N_s turns with exactly the current needed to cancel the primary ampere-turns. The secondary current is therefore an exact scaled copy of the primary current, DC included:

```
I_s = I_p · N_p / N_s                    (N_p = number of primary passes through the aperture)
V_M = I_s · R_M                          (burden / measuring resistor, referenced to system ground)
```

Gain is set by the turns ratio (a winding count, essentially perfect) and by R_M; the transducer's own contribution is an offset current, its drift, and a linearity term. Because the secondary is galvanically isolated from the primary, the burden resistor and everything after it sit in the bus-centre ground domain — **the negative-common-mode problem of §6.3 does not exist**, and no INA241, no INA149 and no floating bias are needed in the measurement path.

#### 6.7.2 Candidate transducers

| Transducer | I_PN | Ratio / I_s | Offset (of I_PN) | Offset TC | Linearity | BW | Supply | Notes |
|---|---|---|---|---|---|---|---|---|
| **LEM IT 60-S ULTRASTAB** | 60 A | 1:600 / 100 mA | < 250 ppm (incl. earth field) | < 2.5 ppm/K (10–50 °C) | 20 ppm | DC–500 kHz (±1 dB), 800 kHz (±3 dB), t_r < 1 µs | ±15 V, 80 mA + I_s | Smallest of the IT family; R_M 0–60 Ω; D-sub 9; status/OK opto output; offset stability 2.5 ppm/month |
| Danfysik ULTRASTAB 867 series (20 A rating) | 20 A class | verify | verify | verify | verify | verify | ±15 V | Properly scaled to this platform — `[OPEN]` confirm availability and datasheet |
| LEM IT 200-S / ITN family | 200 A + | — | — | — | — | — | ±15 V | For the 500 A class (§12.10); IT 600-S: offset < 20 ppm, TC < 0.2 ppm/K, linearity ≤ 1 ppm |

All ppm figures are **referred to I_PN of the transducer**, not to this platform's full scale. Using a 60 A device at 15 A multiplies every relative error by 4. Two remedies: pick a 20 A-class device, or **pass the conductor N_p = 4 times through the IT 60-S aperture** — the effective I_PN becomes 15 A and the ratio 1:150 (100 mA at 15 A), so the datasheet ppm figures then refer to 15 A directly. The multi-turn primary is standard practice and costs only aperture space (four passes of a 15 A conductor fit easily).

#### 6.7.3 Burden resistor design

The burden resistor is now the precision element. With the IT 60-S and N_p = 4 (I_s = 100 mA at 15 A):

```
V_M(full scale) = I_s,max · R_M           choose R_M so that V_M matches the ADC range
P_M = I_s,max² · R_M
```

| R_M | V_M at 15 A | P_M at 15 A | ADC range |
|---|---|---|---|
| 15 Ω | 1.5 V | 150 mW | ±2.5 V |
| 25 Ω | 2.5 V | 250 mW | ±2.5 V (full) |
| 47 Ω | 4.7 V | 470 mW | ±5 V |

R_M must stay below the datasheet's maximum measuring resistance for the operating primary current (60 Ω limit for the IT 60-S, derated at high I_p and temperature — check the R_M-vs-I_p graph). Select **R_M = 15 Ω, metal foil, ≤ 2 ppm/K, 0.01 %** (Vishay VPR/Z-foil, Alpha Electronics), 4-terminal, in a package with ≥ 10× power margin so that self-heating stays below 1 K: with a Z-foil resistor at ~0.2 ppm/K the burden contributes < 5 ppm over the whole ambient range. Compare with the shunt (§6.6): 0.45 W dissipated in the measuring element becomes 150 mW dissipated in a resistor whose TCR is 10–100× lower — this is the DCCT's decisive advantage for the 500 ppm budget.

With N_p = 1 (single pass) I_s is only 25 mA at 15 A: R_M = 60 Ω gives 1.5 V and 37 mW, but offset and drift are referred to 60 A (four times worse relative to 15 A). Prefer N_p = 4.

#### 6.7.4 Interface to the ADC and supplies

```
DCCT secondary (+) ──┬── R_M (15 Ω, foil, 4-terminal) ──┬── DCCT secondary (−) = system ground
                     │                                    │
                     └── RC anti-alias (e.g. 1 kΩ / 10 nF, f = 16 kHz) ──► AD7606C-18 IN± (±2.5 V range)
DCCT status opto ──► MCU GPIO (transducer OK / saturation → §8 supervision)
DCCT supply ±15 V (bus-centre referenced), 80 mA + I_s ≈ 180 mA per channel
```

- The AD7606C-18 input impedance (MΩ class) does not load R_M; no buffer amplifier is needed — the signal chain is transducer → resistor → ADC, with nothing to calibrate but the burden value and the transducer offset.
- The transducer needs a bipolar ±15 V rail in the bus-centre domain (≈ 3 W per channel for the IT 60-S); the negative-rail-referenced 5 V domain (§2.3) is then used only by the gate-drive isolators and LMG2100 devices.
- Location: same as §6.2 — on the magnet side of the output DM filter, inside the CM choke. Since the DCCT has no insertion loss and no node-voltage dependence, it can equally clamp around the output cable at the enclosure wall, which also keeps it out of the power-stage magnetic field; keep it > 50 mm from the filter inductors (external-field immunity is high but not infinite, and the earth-field term is already inside the offset spec).
- Fault handling: the transducer's status output flags saturation or supply loss; treat it as a fault input (§8). The 300 A / 100 ms overload rating covers any transient this bridge can produce.

#### 6.7.5 Error budget for Option B (IT 60-S, N_p = 4, foil burden)

| Term | Referred to 15 A | Correctable? |
|---|---|---|
| Transducer offset (incl. earth field) | < 250 ppm | Yes — zero-current calibration at power-up |
| Offset temperature drift | < 2.5 ppm/K → 50 ppm over 20 K | Partly (temperature sensor) — usually left uncorrected |
| Offset stability | < 2.5 ppm/month | Recalibrate on schedule |
| Linearity | 20 ppm | No — but within budget |
| Turns-ratio gain error | ≈ 0 | — |
| Burden R_M tolerance / TCR | calibrated / < 5 ppm | Yes / marginal |
| ADC, reference | as §10.2 | Yes |
| **Uncorrected total (drift + linearity + burden)** | **≈ 75 ppm** | vs 500 ppm target |

Against Option A's dominant 100–1000 ppm shunt term (§6.6), Option B leaves ~85 % of the budget untouched.

#### 6.7.6 Pros and cons summary

**Pros**: gain fixed by turns ratio; measuring element dissipates ~150 mW instead of 0.45 W and uses a resistor with 10–100× lower TCR; galvanic isolation eliminates the negative-CM chain (INA241 floating bias, INA149) and its offset/noise terms; DC–500 kHz bandwidth and < 1 µs response are far beyond loop needs; built-in status output; the same part family scales to the 500 A class; no insertion loss.

**Cons**: cost (an order of magnitude above shunt + two ICs) and size (panel/board module with D-sub connector) per channel; needs a ±15 V, ~180 mA supply per channel (≈ 3 W, relevant for natural convection); ppm specs referred to I_PN require a 20 A-class device or a multi-turn primary; operating temperature range specified 10–50 °C for the IT family — verify against the installation environment; sensitive to strong external fields if mounted next to the filter inductors; offset needs a zero-current calibration point (easy: bridge disabled).

#### 6.7.7 What changes in the rest of the design if Option B is adopted

- §6.3–§6.5 (INA241/INA149 chain) are removed from the measurement path; the fast analog overcurrent comparator of §8 then takes its input from V_M directly (still bus-centre referenced, still fast).
- §2.3: the negative-rail-referenced 5 V domain shrinks to gate-drive only; add a ±15 V analog rail.
- §10.2: replace the shunt rows with the §6.7.5 table; the ADC reference and burden resistor become the dominant terms.
- §13: shunt thermal items close; add transducer-placement and ±15 V-supply items.

---

## 7. Digital Control

### 7.1 Overview `[LOCKED]`

```
i*(t) from phase accumulator ─►(+)─► PI ─►(+)─► m ─► dither ─► HRTIM duty ─► bridge
                              (−)          (+)
                               │            └── feedforward m_ff = (R_m·i* + L_m·di*/dt)/V_bus
                               └── i_meas from AD7606C-18 (48 kHz ADC, mid-pulse trigger;
                                    PI update runs at 8 kHz, §7.3)
```

Two nested rates on the same Cortex-M7 (Rev 9, replacing the single 50 kHz rate of earlier revisions): a **48 kHz ADC interrupt** (20.8 µs period, ~10 000 cycles at 480 MHz — same order as before) handles acquisition, and the **8 kHz PI + feedforward update** (125 µs period, ~60 000 cycles — ample) runs on every 6th ADC interrupt. The M4 core is free for communication, supervision and the R/L identification routine, which can still use the full 48 kHz ADC stream regardless of the slower loop rate (§7.8).

### 7.2 PWM generation and resolution `[LOCKED: HRTIM1 preferred, TIM1/TIM8 fallback]`

**Centre-aligned (up/down counting) mode** is used: it is the digital equivalent of the triangular carrier — double-edge modulation, symmetric pulses, and the counter peak/valley give natural mid-pulse ADC trigger points. (Edge-aligned mode = sawtooth carrier, single-edge.)

Resolution: with timer clock f_tim, the number of duty steps per period is N = f_tim/f_sw (edge-aligned) or N = f_tim/(2·f_sw) (centre-aligned). One step of m is Δm = 2/N; the output-voltage LSB is ΔV = V_bus·Δm.

| Timer | f_tim | f_sw | N (edge / centre) | ΔV = LSB (centre) | LSB as ppm of 48 V |
|---|---|---|---|---|---|
| HRTIM1 | 480 MHz | 240 kHz | 2000 / 1000 | 96 mV | 2 000 ppm |
| HRTIM1 | 480 MHz | 400 kHz | 1200 / 600 | 160 mV | 3 300 ppm |
| TIM1/TIM8 | 240 MHz | 240 kHz | 1000 / 500 | 192 mV | 4 000 ppm |

**The raw PWM LSB is coarser than the accuracy target** (and coarser than the ADC by ~8 bits). In a digital loop this produces limit cycling unless the DPWM resolution is finer than the ADC resolution referred to the output (Peterchev & Sanders, IEEE TPEL 2003). The remedy is **dithered PWM**: a first-order sigma-delta accumulator on the fractional part of the duty command, updated every PWM period, so that the *average* duty over a few periods carries the fine resolution. This is where the sigma-delta analysis of §12.4 is retained as a useful technique — applied to the timer's LSB, not as the modulator itself.

Why dithering works so well here: the LSB toggling produces a voltage pattern at f_sw/M (M = dither period) of amplitude ΔV; the resulting magnet current is

```
I_dither,pk ≈ ΔV / (2π·f_pattern·L_m)      e.g. 96 mV / (2π·10 kHz·5 mH) = 0.31 mA ≈ 15 ppm
```

and it is further reduced by the output filter and by the loop. The magnet is, in effect, the decimation filter. With a 32-bit accumulator the average duty resolution is limited by the loop, not the timer.

### 7.3 ADC acquisition — AD7606C-18 `[LOCKED trigger/input; sample-combination method OPEN — new, Rev 9]`

- **Trigger**: hardware, from the PWM timer at the counter peak or valley (centre-aligned mode), i.e. mid-pulse, once every PWM sub-multiple; f_sw = 5·f_ADC guarantees a fixed carrier phase at every ADC sample (§4.5, resolved Rev 9). The same trigger is aligned to the shared 48 kHz sync pulse (§9).
- **Input**: ±2.5 V range (INA149 output, ±1.5 V at ±15 A); true bipolar input around the bus-centre ground, no level shifting.
- **Second channel**: magnet terminal voltage (divided), sampled simultaneously, for the R/L identification (§7.8) and for the bus-voltage feedforward term.
- **Oversampling/digital filter**: configured to the highest noise-free resolution compatible with 48 kSPS throughput; latency of the chosen filter mode enters the delay budget (§7.5). `[OPEN]` This must also select the AD7606C-18's **high-bandwidth mode** (220 kHz internal bandwidth, 15 µs full-scale settling) rather than the default low-bandwidth mode (80 µs settling) — the latter would exceed the 20.83 µs sample period at F_ADC = 48 kHz (§6.5.1).

**New in Rev 9 — sample-combination method for the 8 kHz PI update `[OPEN]`.** Because the ADC now runs 6× faster than the loop (N_dec = f_ADC/f_loop = 6, not to be confused with the PWM-resolution N of §7.2), each loop update has 6 fresh ADC samples available rather than 1, and how they are used materially changes the delay budget (§7.5):

- **(a) Latest-sample.** The PI update at each 8 kHz tick simply uses the most recent of the 6 ADC samples (the other 5 are discarded, or used only by the R/L identification routine at full rate). Minimum delay; no noise-averaging benefit.
- **(b) Decimated/averaged.** A boxcar or low-pass decimator combines the 6 samples per loop period, giving ≈√6 ≈ 2.4× noise reduction (relevant to the §10.2 ADC-noise term) at the cost of ≈(N_dec−1)/2 · T_ADC ≈ 52 µs of added group delay.

This decision must be made before §7.5–§7.6 can be finally locked; both cases are carried through the delay-budget analysis below so the trade-off is visible.

### 7.4 Plant model

Below the output-filter cutoff (§5.6):

```
G(s) = I(s)/V_o(s) = 1 / (R_m + s·L)         with L = L_m + L_f ≈ L_m
V_o = m·V_bus                                 (bipolar bridge, §4.1)
```

so the control-to-current transfer is V_bus/(R_m + sL): a single real pole at f_p = R_m/(2πL) = 32 Hz for the baseline magnet (0.3 Hz for the 500 mH class). Above f_p the plant is an integrator with gain V_bus/L.

### 7.5 Delay budget `[OPEN — was LOCKED; Rev 9 reopened]`

```
T_d ≈ [decimation group delay, if (b) chosen: (N_dec−1)/2 · T_ADC ≈ 52 µs]
      + ADC conversion + filter latency (2–5 µs) + transfer/compute (<5 µs)
      + PWM hold (T_sw/4 centre-aligned, ≈1 µs)
      + one loop period if the result is applied at the next period boundary (up to T_loop = 125 µs)
```

The dominant term is now **T_loop = 125 µs** (8 kHz), not the ADC period — a 12.5× increase over the old 50 kHz loop's 20 µs. This directly attacks the phase margin at any given crossover, so the four combinations of the two `[OPEN]` architecture choices (§7.3 sample-combination; same-period vs. next-period register write) are tabulated instead of collapsed to one number:

| Case | T_d | PM at 1 kHz | PM at 2 kHz | PM at 3 kHz | PM at 5 kHz |
|---|---|---|---|---|---|
| (a) latest sample, same-period write | ≈10 µs | 81° | 78° | 74° | 67° |
| (a) latest sample, next-period write | ≈135 µs | 36° | −12° | −61° | −158° |
| (b) decimated, same-period write | ≈62 µs | 63° | 40° | 18° | −27° |
| (b) decimated, next-period write | ≈187 µs | 18° | −50° | −117° | −252° |

(PM = 90° − 360°·f_c·T_d − 5° filter margin, per §7.6.) **The previously locked 3–5 kHz crossover is only viable in the best case** (latest-sample, same-period write) and fails phase margin (PM ≥ 55° target) in every other combination at f_c ≥ 2–3 kHz. Since the M7 has ~60 000 cycles per 125 µs loop period (§7.1) — vastly more than the acquisition-to-compute chain needs — same-period register writes should be achievable by design, making case (a)-best the working assumption; but this is a firmware/timer implementation detail that must be verified on hardware, not merely assumed. Recommend locking §7.3's sample-combination method to **(a) latest-sample** unless the §10.2 noise budget specifically requires (b)'s averaging, given how much phase margin (b) costs.

**Provisional design value:** T_d ≈ 10 µs if case (a)-best is confirmed on the bench; carry T_d ≈ 135 µs as the conservative fallback bound until confirmed. §7.6's crossover choice is written against both.

**Rev 12 update — combining with the two anti-alias phase terms found since.** The digital biquad (firmware document §13.3) and the analog RC pre-filter (§6.5.1) each add phase that §7.5's table above didn't yet include. With the biquad on its recommended `fs/8` override (6 kHz, since the automatic rule at M=6 gives an unusable 1.5 kHz) and the RC filter at 15.9 kHz, the three-term combination (T_d + biquad + RC) closes with PM ≥ 55° only up to **≈1.66 kHz at best-case T_d**, and only **≈532 Hz at worst-case T_d** — i.e. the crossover ceiling is now set almost entirely by *which* T_d case is real, and the worst case is uncomfortably close to the loop doing almost nothing useful above the magnet's own 32 Hz corner.

### 7.5.1 M = 1 (F_REG = F_ADC = 48 kHz) `[LOCKED, Rev 14]`

Prompted by how exposed the design is to the unconfirmed T_d architecture question above, it's worth checking what running the regulation loop at the ADC rate itself — `M = 1` in the firmware document's terms, eliminating the decimation between F_ADC and F_loop entirely — does to every number in this section. `M` is a live, no-reset-required firmware parameter (firmware document §6), so this isn't a hardware change, only a different value of one already-tunable knob.

**Three things resolve simultaneously, not independently:**

1. **The digital biquad's automatic corner becomes correct rather than broken.** M=1 rounds down to 1 (already a power of two, firmware document §12.3), so the automatic `F_ADC/(8M)` rule gives F_ADC/8 = **6 kHz** — exactly the value that otherwise had to be manually overridden at M=6. No `FEEDBACK_FILTER_DIVIDER` override is needed; the firmware's default behavior is simply right at this M.
2. **The §7.3 sample-combination open item is no longer a decision to make.** Decimation ratio N_dec = F_ADC/F_loop = 48/1 = 1 — there is exactly one ADC sample per loop update, so "latest sample vs. decimated/averaged" has no second option to choose between. That open item is moot, not resolved by picking a side.
3. **T_loop drops from 125 µs to 20.83 µs**, which shrinks the delay budget's dominant term by 6×. Re-running §7.5's table with T_loop = 20.83 µs, the same fs/8-equivalent (now automatic) biquad corner, and the RC filter:

| Delay case | T_d | PM ≥ 55° up to |
|---|---|---|
| Best case (same-period write) | ≈10 µs | **1.66 kHz** — identical to M=6, since best-case T_d is dominated by ADC/compute/PWM terms that don't depend on the loop period |
| Worst case (next-period write) | ≈30.8 µs | **1.23 kHz** — more than double the ≈532 Hz M=6 gave, because the "wait a full loop period" penalty is now only 20.83 µs instead of 125 µs |

The best case is unchanged (it was never limited by the loop period), but **the worst case — the outcome still pending hardware confirmation — stops being the fragile part of the design.** At M=6, whether the design works at all above ~500 Hz hinged entirely on confirming same-period register writes. At M=1, both outcomes give a usable crossover comfortably above the magnet's 32 Hz corner and the ~200 Hz bandwidth requirement (§1.2), so the open item in §13 becomes lower-stakes rather than load-bearing.

**What this costs.** The PI iteration (§10.2 of the firmware document, inside the ADC DMA-complete interrupt) now runs on every ADC sample instead of one in six — a ~6× increase in how often the "small" float-PI-plus-telemetry cost is paid, which needs re-measuring on the rig rather than assumed (the firmware document's §9.2 CPU budget table covers the fixed-rate modulator and ADC ISR costs but not this term explicitly). The waveform generator's bandwidth cap (`0.25·F_REG`, firmware §10.5) also rises from 2 kHz to 12 kHz — pure headroom gain, not a cost, since the actual requirement is ~200 Hz. Discretization (§7.7) improves too: f_c/F_loop drops to ~2.5–3.5% at the M=1 crossovers above, a better margin for the backward-Euler approximation than the ~15–21% ratio M=6 gave.

**Decision (Rev 14): M = 1 is locked**, superseding M=6. This doesn't fully close the crossover question — the worst-case ceiling is still ≈1.23 kHz, below the old 3–5 kHz ambition — but it removes the dependency on which T_d architecture case turns out to be true, which was the more urgent risk. The CPU-load re-measurement at the faster PI rate and the T_d architecture question itself remain open (§13) and should be checked against hardware, but they are now verification steps against a fixed parameter rather than open questions that could still change which M is used.

### 7.6 Controller design — PI + feedforward `[OPEN — crossover/gains not yet locked; M=1 is locked, §7.5.1]`

**PI with pole-zero cancellation** (the standard current-loop design for R–L plants):

```
C(s) = K_p + K_i/s,   with   K_i/K_p = R_m/L      (zero cancels the plant pole)

loop gain:   T(s) = C(s)·V_bus·G(s)·e^(−sT_d) = (K_p·V_bus/L) · (1/s) · e^(−sT_d)

crossover:   ω_c = K_p·V_bus/L   →   K_p = ω_c·L/V_bus,    K_i = ω_c·R_m/V_bus
phase margin: PM = 90° − 360°·f_c·T_d − φ_filter(f_c)
```

**Revised crossover target: f_c ≈ 0.5–1.2 kHz at M=1** (down from the 0.5–2 kHz range set before the two anti-alias phase terms were combined in, and further down from the 3–5 kHz locked prior to Rev 9), with the upper end set by the worst-case T_d row of §7.5.1's table — still pending hardware confirmation. Worked example at **f_c = 1 kHz** (illustrative — re-lock once T_d is measured), L = 5 mH, V_bus = 48 V:

```
K_p = ω_c·L/V_bus = 2π·1000·0.005/48 = 0.65 (per A)
K_i = ω_c·R_m/V_bus = 2π·1000·1/48   = 131 s⁻¹
```

At M=1, PM at f_c = 1 kHz is 61.7° in the worst-case delay architecture and 69.2° in the best case (§7.5.1) — both clear the ≥55° target, unlike at M=6 where only the best case cleared it. Compare to the old baseline (f_c = 5 kHz: K_p = 3.27, K_i = 654) — both gains scale linearly with f_c, so relocking is a one-line change once the architecture and measured T_d are confirmed. Loop gain at the 3 Hz waveform is now |T| ≈ f_c/f ≈ 333 at f_c = 1 kHz (50 dB) — down from the old 1000–1700, but still enormous relative to the magnet's own 32 Hz corner (§7.4): feedforward error is still suppressed by more than two orders of magnitude.

**Feedforward** (computed from the commanded profile, so it is causal and noise-free):

```
m_ff = (R_m·i* + L·di*/dt) / V_bus_measured
```

using per-unit identified R_m, L (§7.8) and the measured bus voltage (which also removes bus droop from the loop's burden). For the 500 mH class the L·di/dt term dominates and the closed loop mainly corrects parameter error — the reason the same architecture scales. This part of the design is unaffected by the loop-rate change: feedforward is open-loop and carries no delay-budget dependency.

**Load robustness ("many different loads")**: the loop crossover ω_c = K_p·V_bus/L scales inversely with L. Gains are set from the identified L of the connected magnet (gain scheduling from the identification routine), so every load runs at the same designed crossover and phase margin; a wrong (too large) L estimate only lowers the crossover, it never destabilizes. R_m enters only the zero location and the feedforward. This robustness property is independent of the absolute f_c value and survives the Rev 9 downward revision unchanged.

### 7.7 Discretization and implementation

Tustin (bilinear) at T_s = T_loop = 20.83 µs (48 kHz, Rev 13's M=1 recommendation — was 125 µs at M=6, and 20 µs at the original 50 kHz single-rate design); because f_c ≪ f_loop holds comfortably at the revised target (~1 kHz vs 48 kHz, a ratio of ~48 — better margin than either the old 5 kHz/50 kHz ≈10 or the M=6 case's ~8) the simpler backward-Euler form remains adequate:

```
e[n]   = i*[n] − i_meas[n]
x[n]   = x[n−1] + K_i·T_s·e[n]                       (integrator state, clamped)
m[n]   = sat( K_p·e[n] + x[n] + m_ff[n] , ±m_max )
duty[n]= dither( (1 + m[n])/2 · N )                  (fractional accumulator, §7.2)
```

- **Anti-windup**: clamp x[n] so that K_p·e + x stays within ±m_max, and stop integrating when the output is saturated (conditional integration). Needed at current-slew limits and during faults.
- **m_max**: ≈ 0.83 for a 40 V command on a 48 V bus, leaving headroom for feedforward peaks and dead-time.
- **Arithmetic**: 32-bit float on the M7 (double where the accumulator is concerned); the fractional-duty accumulator in fixed point.
- **Update timing**: compute in the loop-rate (8 kHz) interrupt and write the compare/preload registers before the next PWM period boundary. Achieving the ≈10 µs best-case delay budget of §7.5 requires this write to land within the *same* 125 µs loop period rather than being deferred to the next one — confirm on hardware (§7.5's open item) before locking §7.6's gains.

### 7.8 Per-unit R/L identification `[LOCKED requirement, OPEN procedure]`

At commissioning (and on demand): apply a small DC current step, fit R_m from the steady-state voltage/current ratio and L from the exponential rise (or from a sine sweep using the simultaneous voltage/current channels of the AD7606C-18). Store R_m, L per unit/load; use them for feedforward and gain scheduling (§7.6). Copper resistance drifts with magnet temperature (≈ 0.4 %/K) — the loop absorbs this at 60 dB, but re-identification of R_m on a slow schedule keeps the feedforward honest.

---

## 8. Protection `[LOCKED architecture]`

Split between a fast analog layer that works without the CPU and a digital supervisory layer.

**Analog fast trip** (independent of the loop and of firmware):
- Overcurrent: window comparator on the INA149 output (thresholds ≈ ±1.2× I_max) → **HRTIM1 fault input** (or TIM1/TIM8 BKIN), which forces all PWM outputs to their idle state in hardware within one clock; simultaneously de-asserts the isolator enable so the gate inputs go low regardless of the MCU.
- Bus over-/under-voltage: comparator on a divided bus voltage → second fault input.
- Thermal: NTC at the LMG2100 devices (die temperature is not exposed) → third fault input via comparator; slower.
- Comparator class: TLV3501 / LTC6752 / ADCMP600 (the fast-comparator candidates evaluated in Rev 3, §12.5, are reused here where speed matters; a precision-threshold part is fine for OV/UV/thermal).

**Digital supervision**: current limiting in the controller, slew-rate limiting, sequencing (bus present → bias present → isolators enabled → PWM enabled), fault latching and reporting, watchdog on both cores, and a "PWM heartbeat" check. Fault trips latch; re-arm only by command.

Idle state definition: all four gate inputs low (both legs off, magnet current freewheels through the GaN reverse conduction / bus). `[OPEN]` verify the energy path for a 15 A, 5 mH magnet on trip (½·L·I² = 0.56 J) — bus capacitors absorb it; check the 500 mH class separately.

---

## 9. Synchronization `[LOCKED]`

Principle: **distribute time, not data.** One 48 kHz sync edge (the ADC rate, Rev 9 — was the combined 50 kHz control/ADC rate) is fanned out to all channels (LVDS or RS-485 pulse line, fan-out topology and skew characterization `[OPEN]`). In each channel it: (i) triggers/phase-locks the PWM timer (external trigger reset of the master counter, so all carriers are in phase and mutual EMI is deterministic), (ii) triggers the AD7606C-18 CONVST, (iii) resets the waveform phase accumulator. The 8 kHz current-loop PI update executes locally on every 6th edge (§7.1, §7.3) — no separate slower sync line is needed, since every channel counts the same distributed 48 kHz edges and so reaches its 6th edge simultaneously. Waveform *parameters* (amplitude, phase, frequency) travel over a normal bus at a slow rate; instantaneous samples never do. Skew between channels consumes tracking budget: 1 µs of skew on a 3 Hz, 15 A sinusoid is a phase error of 0.001° — negligible — so the sync line's job is really to align sampling and carriers, not to guarantee sub-µs simultaneity.

---

## 10. Precision Budget and Calibration

### 10.1 What 500 ppm means

500 ppm × 20 A = 10 mA. Every term below is compared to this.

### 10.2 Error budget

| Source | Type | Estimate / status |
|---|---|---|
| ADC AD7606C-18 noise-free resolution at 48 kSPS | random | LSB 10 ppm; effective bits after OS `[OPEN]`; ≈2.4× improvement available if the §7.3 decimated/averaged sample-combination is adopted, traded against loop phase margin (§7.5) |
| ADC gain/offset drift | drift | datasheet, calibrated per unit `[OPEN]` |
| ADC reference | drift | external precision reference recommended `[OPEN]` |
| INA241B2 gain error / drift | gain | ±100 ppm max; drift datasheet `[OPEN]` — calibrated |
| INA241 offset | offset | 10 µV / 0.1 V/A = 0.1 mA ≈ 5 ppm |
| INA149 gain, offset, noise | gain/offset/random | calibrated; noise `[OPEN]` |
| Shunt TCR × self-heating | gain, slow | 100–1000 ppm depending on alloy — **dominant term** (§6.6) |
| Shunt initial tolerance | gain | calibrated out |
| PWM quantization (dithered) | limit cycle | ≈ 15 ppm ripple, zero mean (§7.2) |
| Dead-time | duty offset | symmetric, absorbed by loop |
| Feedforward model error | dynamic | reduced by loop gain ≈ 1000 at 3 Hz (§7.6) |
| Sync skew | tracking | negligible at 3 Hz (§9) |

### 10.3 Calibration `[LOCKED requirement]`

- **Precision current injection** at production/commissioning to characterize the whole shunt→INA241→INA149→ADC chain; stores gain and offset per unit.
- **Temperature monitoring** at the shunt and at the ADC reference; TCR correction of the shunt in software.
- **R/L identification** per unit and per load (§7.8).
- Coefficients in MCU flash with CRC; recalibration triggered by time, temperature excursion or command. `[OPEN]` procedure and fixture.

---

## 11. Thermal and EMC

### 11.1 Thermal (natural convection only) `[LOCKED constraint]`

Heat sources per channel at 15 A: bridge conduction ≈ 1.2 W, bridge switching (low single-digit W at 240 kHz, datasheet-dependent), shunt 0.45 W, filter inductor copper and core loss, damping resistors (tens of mW), bias supply. PCB copper area and thermal vias under the LMG2100 packages are first-class design constraints. `[OPEN]` die-temperature estimate at 15 A continuous and worst-case ambient; this also decides whether 240 or 400 kHz is affordable.

### 11.2 EMC (near critical systems) `[LOCKED posture]`

- Bipolar switching with symmetric legs minimizes output CM at the source (§4.1); timing asymmetry is the residual CM generator, so isolator skew and layout symmetry matter for EMC as well as for dead-time.
- DM: input and output damped LC stages (§3.4, §5.3); fixed, sync-locked carrier gives a known, avoidable emission comb (a fixed carrier was one reason to reject the variable-frequency self-oscillating modulator, §12.4).
- CM: chokes and Y-capacitors on both ports (§3.5, §5.5), shielded output cable, shield bonded to chassis at the supply end.
- Switch-node snubbers: evaluated after the first layout (§13).
- `[OPEN]` quantify "critical systems nearby": frequency bands, distances, facility conducted/radiated limits, permissible PE leakage current (sets C_y).

---

## 12. Alternatives Considered — and Why Each Was Adopted or Let Go

This section preserves everything learned in Rev 0–5 that is no longer part of the design, so that no decision has to be re-derived and no finding is lost.

### 12.1 Architecture A — analog inner voltage loop + digital outer current loop (Rev 0) — REJECTED

Analog error amplifier, PWM comparator and triangle carrier regulating the bridge voltage at 20–50 kHz bandwidth, with the STM32 closing the current loop outside. Attractions: bandwidth independent of MCU timing, a fail-safe analog hold state. Why it was let go: the magnet corner (16–32 Hz) and the 3 Hz waveform never need that bandwidth; two loops to compensate; an analog compensation network per power stage defeats "one controller, many loads"; and every added analog part (carrier, comparator, error amplifier) is a drift and tolerance term in the accuracy chain. Retained lesson: if a future class ever needs it, it fits as an optional daughter stage — but the 500 A / 500 mH class is *feedforward*-limited, not bandwidth-limited (§7.6), so the need is not expected.

### 12.2 Architecture B with DAC + analog comparator + triangle carrier (Rev 0–2) — SUPERSEDED by direct timer PWM

Rev 0 recommended a digital loop whose duty command left the MCU through the MAX5318 DAC and was compared against an analog triangle carrier in a fast comparator. Rev 1 worked out that carrier in detail; the findings are kept because they generalize:

- **Triangle generator (op-amp integrator + Schmitt comparator)**, from TI Precision Design SLAU508/TIPD108 and the ADI/Maxim MAX9000 note: f = V₁/(2·R·C·ΔV); charging current ≥ 40× op-amp bias current; op-amp GBW ≥ 19× the carrier (≥ 7.6 MHz at 400 kHz, so OPA2376-class precision parts are too slow and OPA2365-class fast parts have 200 µV offset); push-pull comparator mandatory (open-drain distorts symmetry); NP0/C0G capacitors mandatory; and **1 % resistors gave ±4.5 % gain and ±2.3 % offset spread across units in TI's Monte Carlo — 0.1 % or better was the minimum** for the <0.1 % tracking spec.
- **Triangular vs sawtooth carrier**: double-edge modulation halves the modulator's sampling phase lag and improves harmonic content; the digital design keeps this benefit through centre-aligned counting (§7.2).

Why superseded: with the loop already digital, the DAC–comparator–carrier chain adds three drifting precision stages to produce what the HRTIM produces with 2.1 ns zero-drift edges. The only thing the analog chain did better — continuous amplitude resolution — is recovered by dithering (§7.2). Fewer parts, no 0.1 % resistor networks, no calibration of the modulator.

### 12.3 Topology 1 — analog average-current-mode inner loop (Rev 3–4) — REJECTED

A fully worked analog inner loop: in-line shunt → INA241 → INA149 → Type-II compensator with three-input summing junction (current feedback, reference, L·di/dt feedforward) and anti-windup clamp → fast comparator vs triangle → RC/diode dead-time → LMG2100 pair. Design procedure that remains valid if ever needed: plant V_bus/(sL); compensator zero at f_c/5–f_c/10 to cancel the second origin pole; high-frequency pole near f_sw/2; crossover f_sw/10–f_sw/5; modulator gain 1/V_ramp,pp. Why let go: no benefit for the use case (§2.1) — the digital loop is already ~100× faster than the load requires — while the analog loop added the negative-common-mode complication in the *fast* path, four precision analog stages, and an analog dead-time network. What survived: the current-sense chain and its CM solution (§6), the comparator evaluation (§12.5, reused for protection), the feedforward concept (now digital).

### 12.4 Topology 2 — sigma-delta modulator as the PWM generator (Rev 5) — REJECTED as modulator, RETAINED as dithering technique

Analysis result: sigma-delta SNR improves by ≈ (6L+3) dB per octave of oversampling ratio (9 dB first order, 15 dB second order). The platform's oversampling ratio is OSR = f_sw/(2·f_loop) ≈ 5–20 because switching is thermally limited to 250–400 kHz while the loop needs tens of kHz — nothing like the OSR of hundreds where ΣΔ shines. At OSR 5–10 a first-order modulator's quantization floor was >3 000 ppm, second order ≈ 300–1 600 ppm, only third order comfortably below 500 ppm — and higher-order single-bit loops bring stability burdens. Self-oscillating variants have signal-dependent switching frequency (conflicts with the sync architecture and with fixed-frequency EMC avoidance) and produce **idle tones**, worst near zero input — exactly the bipolar zero crossing every half cycle of the 3 Hz waveform. Kept: the first-order fractional-duty accumulator that dithers the timer LSB (§7.2), where the magnet's own low-pass makes the low OSR irrelevant.

### 12.5 PWM comparator evaluation (Rev 3) — REPURPOSED for the protection layer

| Part | Prop. delay | Output | Supply | Note |
|---|---|---|---|---|
| LTC6752 | 2.9 ns | CMOS, within 200 mV of rail | 2.45–5.25 V | fastest; complementary option |
| ADCMP600/601/602 | 3.5 ns | TTL/CMOS | 2.5–5.5 V | pin-programmable hysteresis |
| TLV3501 | 4.5 ns | push-pull rail-to-rail | 2.7–5.5 V | beyond-rail inputs |
| LT1719 | 4.5 ns | push-pull | 3 / 5 V | |
| ~~LT1716~~ | ~3 µs | — | — | micropower precision comparator, wrong class — listed in error in Rev 2 chat and corrected in Rev 3 |

### 12.6 MAX5318 command DAC — SUPERSEDED

Finalized in Rev 0 for the analog command path. With direct timer PWM there is no analog command; the part is removed from the accuracy chain. `[OPEN]` decide whether to keep a DAC purely as an analog monitor output; if so, an ordinary 12–16-bit part suffices.

### 12.7 0–5 V / 2.5 V-centred signal convention (Rev 0 §4.3) — SUPERSEDED

Existed to keep the analog modulator single-supply. With the bus-centre ground and the AD7606C-18's true bipolar inputs, signals are bipolar around 0 V; the only mid-scale reference left is inside the INA241's local domain (§6.3).

### 12.8 Analog RC/diode dead-time network (Rev 3) — SUPERSEDED

TI's LMG2100 EVM approach (8–10 ns from R–C–diode pairs). Replaced by the timer's dead-time generator: programmable, temperature-stable, and it also has to absorb isolator skew, which a fixed RC cannot be tuned for without rework (§4.3).

### 12.9 Unipolar (3-level) switching — REJECTED

Lower output ripple and less bus ripple current than bipolar, but: two independent leg commands, a dead zone / distortion at the zero crossing that the 3 Hz bipolar waveform hits twice per cycle, and a switching output common-mode voltage (the legs no longer move symmetrically) — the opposite of what the CM filter and EMC posture want. Bipolar's costs (ripple, bus current) are handled by the filters (§3, §5).

### 12.10 Current sensing alternatives

- **DCCT** (Rev 0 baseline; fully designed in Rev 7 as Option B, §6.7): gain fixed by turns ratio, isolated, no CM problem, measuring element dissipates ~150 mW in a foil resistor; larger, costlier, needs ±15 V. Carried as a parallel candidate to the shunt, decided on the prototype; expected choice for the 500 A class.
- **Shunt in the bus return**: unusable, bus shared across channels.
- **Shunt pre-filter at the switch node** (Rev 3 placement): reads inductor current with ripple and sits on a 250 kHz, 48 V common-mode square wave; moved to the post-filter position (§6.2).
- **INA240**: same family, lower bandwidth, gain-dependent; **INA296**: same speed as INA241 but no PWM rejection; **isolated amplifier (AMC1200/1300 class)**: solves CM elegantly but adds an isolated bias supply and delay — not needed once the INA241 local-bias + INA149 scheme was established.
- **CM range extension by resistor dividers** on the INA241 inputs: rejected, external resistor matching would set the CMRR.

### 12.11 Gate-drive interface alternatives — see §4.4.

---

## 13. Open Items (consolidated — kept last)

**Requirements / system**
- [x] **(Rev 8 conflict, resolved Rev 9)** Baseline f_sw = 240 kHz vs. the control/ADC-rate integer-multiple rule: resolved by splitting the rate into f_ADC = 48 kHz (f_sw/f_ADC = 5) and f_loop = 8 kHz (f_sw/f_loop = 30), both exact integers (§4.5).
- [ ] Reconcile the 15 A per-channel peak against the 20 A platform class and the 40 V command against the 48 V bus (headroom, m_max) (§1.2, §7.7).
- [ ] Maximum channels per shared bus → shared bulk capacitance sizing (§3.6).
- [ ] Quantify the EMC requirement: bands, distances, facility limits, permissible PE leakage (sets C_y) (§11.2).

**Input filter**
- [ ] Final L_in, C_in, C_d, R_d values and parts; verify Middlebrook margin against the bridge input impedance (§3.4).
- [ ] CM choke and Y-capacitor values/parts (§3.5).

**Power stage**
- [ ] Confirm R026 vs R044 device variant (§4.2).
- [ ] Digital isolator down-select; measure channel skew; set t_dead (§4.3, §4.4).
- [ ] Negative-rail-referenced 5 V bias supply part (isolated module, 1–2 W) (§2.3).
- [ ] Switching-loss figures from the datasheet → die-temperature estimate at 15 A, natural convection; decide 250 vs 300/400 kHz (§4.6, §11.1).
- [ ] Snubber evaluation after first layout (§11.2).

**Output filter**
- [x] **(Rev 10)** L_f, C_f, C_d, R_d values derived: L_f = 47 µH (§5.2.1, 15% ripple-ratio sizing), C_f = 4.7 µF (§5.3.1, from f_f ≈ 11 kHz target), C_d = 18.8 µF, R_d = 1.93 Ω (§5.4).
- [ ] Select physical parts for L_f, C_f, C_d, R_d against the Rev 10 values; inductor saturation at 15 A + ripple, core loss at 240 kHz (§5.3–5.4).
- [ ] CM choke and Y-capacitor values/parts; cable shield strategy (§5.5).

**Current sensing**
- [ ] Shunt part: foil vs manganin, package, measured ΔT at 15 A; decide on TCR software correction; confirm the budget in §6.6 or fall back to DCCT (§6.6, §12.10).
- [ ] INA149 noise and offset against the 18-bit LSB; consider a lower-noise high-CM alternative if needed (§6.3).
- [ ] Confirm AD7606C-18 ±2.5 V range use and the INA241B2 gain tap (§6.5, §7.3).
- [ ] DCCT option: confirm a 20 A-class transducer (Danfysik 867 series) or adopt IT 60-S with N_p = 4; verify R_M-vs-I_p derating, operating-temperature range vs installation, ±15 V budget under natural convection, placement distance from filter inductors (§6.7).
- [ ] Prototype comparison shunt vs DCCT against the §10 budget → close D7 (§6.1).

**Digital control**
- [ ] HRTIM1 vs TIM1/TIM8 final choice; confirm HRTIM resolution/DLL behaviour on the H747 in RM0399 (§7.2).
- [ ] Implement and verify the fractional-duty dither; measure limit-cycle amplitude (§7.2).
- [ ] **(Rev 14, new)** M=1 is locked (§7.5.1); the remaining verification steps are (i) re-measure CPU load with the PI iteration running at 48 kHz instead of 8 kHz (firmware document §9.2's table doesn't cover this term explicitly), and (ii) the same T_d architecture question below, now de-risked (worst case moved from ≈532 Hz to ≈1.23 kHz usable crossover, §7.5.1) but not eliminated. Confirm the firmware document's §16.8/§16.9 chosen design point reflects M=1 as locked, not provisional.
- [x] **(Rev 9 item, resolved by locking M=1, Rev 14)** The ADC-sample-combination method (§7.3: latest-sample vs. decimated/averaged) is moot at M=1 — decimation ratio N_dec=1 means there is nothing to combine, one ADC sample per loop update. The remaining half of this item — same-period vs. next-period register write — is carried forward above, now lower-stakes since both outcomes give a usable crossover at M=1.
- [ ] **(Rev 12, new, critical)** The §7.5 phase-margin budget now has **three** independent lag contributors that have never been combined into one PM calculation: (i) ADC/compute/PWM delay T_d (§7.5, 10–31 µs at the now-locked M=1, §7.5.1), (ii) the firmware document's digital anti-alias biquad (§13.3 there, now automatically correct at 6 kHz with M=1 locked, §7.5.1), and (iii) this document's analog RC pre-filter (§6.5.1, 1.8–7.2° across the candidate crossover range). Combined result at M=1: PM ≥ 55° holds to ≈1.66 kHz (best-case T_d) / ≈1.23 kHz (worst-case T_d) — see §7.5.1. The crossover cannot be finally locked until all three terms are combined properly (a real z-domain/Bode model, not summed degree estimates) and checked against the actual T_d architecture.
- [x] **(Rev 11 item, resolved by locking M=1, Rev 14)** The digital anti-alias biquad's automatic corner rule now gives the correct 6 kHz at M=1 without needing a `FEEDBACK_FILTER_DIVIDER` override — see §7.5.1. The firmware document's §16.8 record of the M=6/fs-8-override case is retained as historical context, not the active design point.
- [ ] **(Rev 9, new, critical)** Confirm on hardware whether the 48 kHz PI update (M=1, locked) writes its compare register within the same loop period or the next one — this determines T_d and therefore which crossover in the ≈1.23–1.66 kHz range (§7.5.1, §7.5–7.6) is actually achievable with PM ≥ 55°. Until measured, treat f_c, K_p, K_i as `[OPEN]`, not locked.
- [ ] AD7606C-18 oversampling/filter mode vs latency and noise-free bits at 48 kSPS (§7.3).
- [ ] Build the z-domain loop model with measured T_d and the output-filter double pole at the revised 8 kHz loop rate; finalize f_c, K_p, K_i (§7.5–7.6).
- [ ] R/L identification procedure and storage; gain-scheduling rules (§7.8).
- [ ] Decide whether any analog monitor DAC is wanted after removing the MAX5318 (§12.6).

**Protection / sync / calibration**
- [ ] Trip thresholds, fault-input mapping, latch/re-arm policy, idle-state energy path check for large-L magnets (§8).
- [ ] Sync distribution hardware and skew characterization (§9).
- [ ] ADC reference choice (external precision reference) (§10.2).
- [ ] Calibration fixture, procedure, coefficient storage and recalibration policy (§10.3).
