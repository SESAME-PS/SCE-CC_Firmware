# Spec: detection of a lost V_PS signal

**Status:** Replaced on 2026-12-28 by [ps_task](../Done/ps_task/ps_task.md) (user decision): the PS task gets the detection of a lost V_PS signal. No target started here. **Do not work from this file.** It stays as the source of the measured facts. The numbers of F3 are wrong (they use fallback gains); `ps_task` has the corrected numbers. **Safety.**

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**CAUTION: until this spec is finished, make sure that the V_PS wire is secure before you go to ON.** If the signal is lost, the firmware can give almost the full supply voltage at the output, with no interlock.

## 1. Problem

- **F1, measured on 2026-12-27** (master eb03eca2, supply 6.0 V, setpoint 1.0 V, load connected): the V_PS wire was open for 23 s in ON. There was no interlock and no warning. The open input read about 1.1 to 1.5 V, so the loop reduced the duty to its minimum of 5 % (about 0.3 V at the output, calculated). Records: `pending_ana_lost_vps_ch1.txt` in the `logs/` of interlock_review, section 7.12.
- **F2, from the code, not tested:** if the lost signal reads less than the setpoint, the loop increases the duty to its maximum of 95 %. With a 6 V supply, that is about 5.7 V at the output. A signal that is shorted to 0 V does this at each setpoint.
- **F3: the time is short.** With an error of 1 V, the integral gain (`REGULATOR_KI` 123) increases the duty by about 0.12 in each millisecond. The duty goes from 0.17 to 0.95 in about 4 ms (calculated: the proportional part is 0.3). The Supervisor on CM4 checks the limits each 10 ms.
- **F4: no present check sees the fault.** The over-voltage interlock compares `V_PS_MEAS`, which is the lost signal. The check for lost readings sees only a stop of the ADC. The NaN check sees only a value that is not a number (`checkInterlocks()` in `CM4/application/source/supervisor.c`).
- **F5, measured on 2026-12-27:** a lost DC link signal in ON trips interlock 20, 8.5 ms after the first change. Before that, the output went from 1.0 V to 2.55 V, because the loop calculates the feedforward from the DC link value. Records: `pending_ana_lost_dc_link_loop.csv` there.
- **F6: the two measurements and the duty agree in normal operation.** At 1.0 V: 0.1678 × 5.994 V = 1.006 V, against 1.000 V measured. At the maximum duty: 0.95 × 5.98 V = 5.68 V, against 5.65 V. So a comparison of `V_PS_MEAS` with duty × `V_DC_LINK` is possible. It is an idea and it is not tested.
- **F7: when the comparison is not exact:** a start of the loop, a fast setpoint change or waveform, a load step (the output filter resonates at about 12.7 kHz), a high load current (voltage drop in the switches and the inductor), a dead time (`power_stage_protection`), and an output that has a voltage before ON.
- **Goal:** a lost V_PS signal in ON turns the outputs off before the output voltage can become dangerous, and correct operation never gives a false trip.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | In ON, a V_PS signal that is open, shorted to 0 V, or stuck at one value turns the outputs off. The time and the largest output voltage are limits that the user gives (VS4). |
| R2 | The fault sets an interlock with its own name. `FIRST_INTERLOCK`, the UTC time and the texts show it as for the other interlocks. Only the operator Reset clears it. |
| R3 | No false trip: in a start, a setpoint change from the lowest to the highest value, each waveform type at its limits, a load step, a DC link that changes slowly, and 10 minutes in ON at a low and a high load current. |
| R4 | The spec records which cases the check cannot see, for example a signal that is lost while its last value is almost correct. |
| R5 | The check continues when the CM4 is slow or stopped, or the CM4 stop is quick enough by measurement (VS2). |
| R6 | The ADC interrupt does not become longer than the user permits. It already became 69 cycles longer in interlock_review (872 → 940 cycles, mean). |
| R7 | The mask, the limits and the default values follow the rules of the other interlocks. A stored parameter set of an older build still loads, and the check is then on. |
| R8 | The regulation in normal operation does not change. |

## 3. Decisions (open: the spec session presents them with its plan)

| ID | Subject | Options |
|---|---|---|
| VS1 | How to detect the fault | (a) **Compare `V_PS_MEAS` with duty × `V_DC_LINK`, with a tolerance and a time** (proposed: no hardware change). (b) A large regulation error, or the duty at a limit, for a time: simpler, but it does not see F1 quickly. (c) Both. (d) A second measurement of the output on a free ADC channel, or a resistor that pulls an open input to a known value: a hardware change. |
| VS2 | Where the check runs | (a) **CM7, in the 1 kHz tick interrupt, which already stops the loop for lost readings** (proposed: quick, and no cost in the ADC interrupt). (b) CM7, in the ADC interrupt: the quickest, but R6. (c) CM4, in the Supervisor each 10 ms: too slow for F3, by calculation. |
| VS3 | Reaction | (a) **Interlock, outputs off** (proposed). (b) A warning first, then the interlock after a longer time. |
| VS4 | Limits | The user gives the largest permitted output voltage and time for the load. The session measures the normal difference (P1) and proposes the tolerance and the time from it. |
| VS5 | Where the limits are stored | (a) **Parameters with safe defaults and a permitted range** (proposed: they depend on the load and the filter). (b) Constants in `application_config.h`. |
| VS6 | A check before ON | (a) **Refuse ON if `V_PS_MEAS` is above a small value while the outputs are off** (an open input can read more than 1 V). The user must say if an output can have a voltage before ON. (b) No check before ON. |
| VS7 | The DC link signal (F5) | (a) **Include it: the same comparison sees a wrong DC link value, probably earlier than interlock 20** (proposed). (b) Limit how quickly the feedforward can change. (c) A separate spec. |
| VS8 | Name and number of the interlock | Proposed: the next free bit, with one name for "the output voltage does not agree with the duty". The same bit also shows a short circuit of the output or a bridge that does not switch. |

## 4. Tests

**CAUTION: these tests switch the output on with the supply connected. The load must accept the full supply voltage. The user confirms the connections before each step.**

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | Setpoint 1.0 V in ON; open the V_PS wire | no interlock for 23 s (measured on 2026-12-27) | the new interlock trips, and the outputs are off in the time of VS4 |
| T2 | T1 with a setpoint above the value that the open input reads, supply at the lowest usable voltage | the duty goes to 95 %, no interlock | the interlock trips; the largest output voltage is below the limit of VS4 (measured at the output, not with the lost signal) |
| T3 | V_PS replaced by 0 V, and by a constant value (test build with simulated readings; nothing connected) | no interlock | the interlock trips in both cases, or R4 records the case |
| T4 | The V_PS wire open before ON | ON is accepted | as decided in VS6 |
| T5 | The DC link signal lost in ON | the output goes to 2.55 V before the stop (measured on 2026-12-27) | as decided in VS7, with the largest output voltage recorded |
| T6 | False trips: 20 starts, setpoint steps over the full range, each waveform type at its limits, load steps, a slow change of the supply, 10 minutes in ON at a low and a high load | — | no trip; the largest normal difference and the margin to the tolerance are recorded |
| T7 | Reset: with the wire still open, and with the wire connected | — | the machine goes to OFF only as the rules of the other interlocks say; no automatic start |
| T8 | A stored set of the present master is loaded by the new build | — | the set loads, and the check is on with its default limits |
| T9 | Profiling build, 60 s at 1.0 V (REGRESSION A4) | — | the limit of R6; the regulator and the filter are not slower |
| T10 | REGRESSION: Base, "ADC and CM7", "Machine states" (with S8), "Parameters" | — | pass |

Before T1 and T2, the ADC store or the stream records each loop value at 48 kHz. So P1 can test each proposed limit on the recorded data before a test with the fault.

## 5. Targets

- [ ] **P0 – Confirm and plan. No firmware change.** Check the facts on the latest master. Calculate F3 and the largest output voltage for each option of VS2. Present the plan and VS1–VS8 to the user.
- [ ] **P1 – Measure the normal difference** between `V_PS_MEAS` and duty × `V_DC_LINK` in the cases of T6, on master. Run T2, T3 and T4 on master. Propose the tolerance and the time. *Accept:* the user approves the limits.
- [ ] **P2 – The check, the interlock and its texts.** *Accept:* T1, T2, T3, T7, T9.
- [ ] **P3 – The check before ON and the DC link signal** (VS6, VS7). *Accept:* T4, T5.
- [ ] **P4 – No false trip.** *Accept:* T6.
- [ ] **P5 – Records:** tracker, `FEATURES.md`, the datasheet (interlock list, parameters, procedure), `REGRESSION.md`, the DSHub profile builder, IR13 in interlock_review. *Accept:* T8, T10.

## 6. Files

- **Probably:** `CM7/application/source/regulator.c/.h`, `CM4/application/source/supervisor.c`, `interlock_text.c`, `value_check.c`, `Common/header/apptypes.h`, `Common/header/application_config.h`, the shared data between the cores, the parameter header and its defaults, `Documents_Tools/dshub/sce2_profile.rs`, `Documents_Tools/test_scripts/`.
- `lost_vps.py` is in the interlock_review folder. To use it, move it to `Documents_Tools/test_scripts/` first (project rule).
- **Not permitted without a new decision:** the control law and its gains, the state rules in `machine.c`, the `.ioc`.

**Other specs**
- `interlock_review` (Pending): IR13 and its open test of a lost V_PS signal are closed by this spec.
- `power_stage_protection` (draft): its dead time changes the relation between duty and output (its R6), and its setpoint limit reduces F2 only a little. If both run, finish the dead time first or measure P1 again.
- `tcp_control_panel` (active): it uses warning bit 18. Its texts must show the new interlock name.
- `misc_issues` M11 (modulator underruns): the longer ADC interrupt.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
