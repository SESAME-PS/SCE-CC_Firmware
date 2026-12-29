# Spec: the PS task – state and safety of the power supply and the regulation

**Status:** Closed by the user on 2026-12-29, with the open tests of section 9.16. They are misc_issues M29 to M34. When one of them is tested, the orchestrator opens this spec again. Active since 2026-12-28. The user approved the plan and made the decisions PT1–PT18 on that day (section 5.1). **Safety.** This spec replaces [vps_signal_loss](../vps_signal_loss/vps_signal_loss.md): the detection of a lost V_PS signal is a part of it.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**CAUTION (for master before this spec): make sure that the V_PS wire is secure before you go to ON.** If the signal is lost, the firmware can give almost the full supply voltage at the output, with no interlock.

## 1. The rule of the user (2026-12-28)

1. **The Machine task checks only the states of other tasks.** From these it decides if a change of the machine state is permitted. It checks no voltage, no current and no limit.
2. **The PS task is responsible for the power supply and the regulation.** It finds the state of the power supply and of the regulator, what occurs in the regulation, and how safe it is.
3. The detection of a lost V_PS signal is a part of the PS task.

## 2. Problem

Facts from the code of master 44c6422, not tested, if the text does not say "measured".

### 2.1 The tasks today
- **F1: the Machine task depends on a voltage.** The rule for ON calls `supervisor_dc_link_ok()`, which compares `V_DC_LINK` with a limit (`machine.c`, `machine_ready_for_on()`). It also calls `ADC_readings_ok()`, and it reads the parameter `INTERLOCKS_MASK` for the ANA board (`machine_ana_board_ok()`).
- **F2: these checks also run in the command tasks.** `machine_request()` uses the same rules before it sends the message, so the datastream and console tasks do them too. The float comparison costs 34 words of stack in each of these tasks. Measured on 2026-12-27: Machine task 65 → 31 of 96 words free at the first ON (misc_issues M24, recorded by `tcp_control_panel`).
- **F3: there is no PS task.** `ps.c` is old code of a different product: it switches the control pins of an external power supply, and these pins are not assigned. `main.c` does not create the task, and its poll is a comment (`FreeRTOSTimer.c`). The registers `PS_STATE` and `PS_STATUS` exist and stay at 0. DSHub and the console show them.
- **F4: the Supervisor does the work of the PS task.** Each 10 ms it copies the values of CM7 to the registers, checks the limits, gives CM7 the setpoint and the gains, and starts and stops the loop from `MACHINE_STATE`. The checks of the power supply are mixed with the checks of the ANA board, the ADC, the temperature and the cores (`checkInterlocks()`).
- **F5: nobody judges the regulation.** `REGULATOR_STATE` shows only if the loop runs, with the misleading name STANDBY for "runs". Nothing uses the regulation error, the duty at a limit or the comparison of the output with the duty. CM7 already has these values: `loop_values_t` with flags for the duty limits, and `SHARED.error`, `duty_applied`, `integrator`.

### 2.2 The lost V_PS signal
- **F6, measured on 2026-12-27** (supply 6.0 V, setpoint 1.0 V, load connected): the V_PS wire was open for 23 s in ON, with no interlock and no warning. The open input read 0.59 to 1.52 V (filtered).
- **F7, simulated:** if the lost signal reads less than the setpoint, the duty goes to 95 % (about 5.7 V at 6 V supply). A short to 0 V does this at each setpoint. At a setpoint of 1 V this takes 6.0 ms with the gains of the board in the test (KP 0.2, KI 100), and 34 ms with the default gains (0.1, 20). A fit of the recorded loop data confirms the gains of the board.
- **F7a, simulated:** the proportional part acts at once. In about 0.3 ms the output goes to about (1 + KP × `V_DC_LINK`) × setpoint: 2.2 × the setpoint at KP 0.2 and 6 V. **Above a setpoint of about 2.6 V, the output reaches almost the full supply before any check can act.**
- **F7b:** the over-voltage limit `V_PS_INTERLOCK_VAL` has the default 6.0 V. It cannot protect a load on a 6 V supply, and it uses the lost signal itself.
- **F8, measured on 2026-12-27:** a lost DC link signal in ON trips interlock 20 after 8.5 ms. Before that, the output went from 1.0 V to 2.55 V, because the feedforward uses the DC link value.
- **F9, measured:** in normal operation, duty × `V_DC_LINK` agrees with `V_PS_MEAS`: 1.006 V against 1.000 V, and 5.68 V against 5.65 V at the maximum duty. A comparison is possible, but it is not tested as a detector.
- Records: section 7.12 of [interlock_review](../Done/interlock_review/interlock_review.md) and its `logs/pending_ana_lost_*`.

### 2.3 Limits for the design
- **F10: a check on CM4 is too slow, and a quick check alone is not sufficient.** Simulated largest output voltage for a V_PS signal shorted to 0 V (supply 6 V, KP 0.2, KI 100, tolerance 0.5 V, averaged output filter, assumed load of 3.6 and 100 ohm):

| Setpoint | Check in the ADC interrupt (0.6 ms) | CM7 1 kHz tick (3.1–3.5 ms) | CM4 task (20 ms) |
|---|---|---|---|
| 0.5 V | 1.3 V | 2.0 V | 4.0 V |
| 1 V | 2.5 V | 3.9 V | 5.7 V |
| 2 V | 5.0 V | 5.7 V | 5.7 V |
| 3 V and more | 5.8–6.0 V | 5.9–6.0 V | 5.8–6.0 V |

  The 20 ms of CM4 are the 10 ms poll and up to 10 ms until the CM7 main loop follows. A direct stop of the outputs from CM4 removes the second part.
- **F10a, simulated: an upper limit on the duty bounds the output with no delay.** With a limit of (setpoint / `V_DC_LINK`) + 0.1, the largest output is 1.7 V at 1 V, 2.8 V at 2 V, 3.9 V at 3 V and 5.9 V at 5 V. The simulated setpoint steps were the same or better. Limit only upward: a limit in both directions makes a lost DC link signal worse (4.6 V, not 2.4 V, at 1 V). The margin must be larger than the real voltage drop at high current.
- **F10d, simulated: with the duty limit, the time of the check does not change the largest output for a shorted V_PS signal.** At 1 V it is 1.68 V for each check of the table, also for the 20 ms of CM4. So the PS task on CM4 can then find this fault itself. The limit does not help for a lost DC link signal: 2.39 V at 1 V and 3.80 V at 2 V, with the check of F10b.
- **F10b, simulated: a simple comparison gives false trips.** With quick waveforms, `V_PS_MEAS` and duty × `V_DC_LINK` differ by up to 5 V in normal operation. If duty × `V_DC_LINK` goes through the same filter as `V_PS_MEAS`, the 1 ms mean differs by 0.11 V at most (two means in sequence with the same sign). Estimated cost: about 30 of 940 cycles in the ADC interrupt. The same check on the recorded DC link fault trips after 3.0 to 3.5 ms at 1.8 to 2.0 V (today: 8.5 ms, 2.55 V).
- **F10c, simulated, a different finding:** a large setpoint step can make the output filter ring: 1.0 → 5.9 V gives a peak of 8 to 9 V. The feedback filter hides it. The raw ADC channel or an oscilloscope must confirm it (T18).
- **F11: `setInterlock()` is safe only in one task.** It changes `INTERLOCKS` with `|=` and no lock. If two tasks call it, one interlock can be lost.
- **F12: the heartbeat proves only the Supervisor.** `SHARED.cm4_heartbeat` counts after the checks and the commands of the Supervisor. CM7 turns the outputs off when it stops. If the checks move to a different task, a stop of that task must have the same result.
- **F13: the priority in `application_config.h` is too low for safety work.** `PS_TASK_PRIORITY` is 3, below the network tasks. The Supervisor has 7.

### 2.4 The setpoint limit
Moved here from [power_stage_protection](../power_stage_protection/power_stage_protection.md) by the user on 2026-12-28 (F3, R5, PP4–PP6, T6, P3 there).
- **F14: a fixed setpoint has no upper limit.** The value check of `V_PS_SETPOINT` accepts each finite number (`CM4/application/source/value_check.c`, `value_check_register()`). `V_PS_MAX` does not limit it. The Supervisor copies the value to `SHARED.vout_setpoint`, and CM7 applies it with no limit (`CM7/application/source/regulator.c:584`). Only the waveform generator has a limit (`SHARED.vout_setpoint_max`). The control panel has its own check. The duty limits still apply, and the over-voltage interlock acts after the output is already too high.
- The duty limit of PT13 uses the setpoint. So it protects nothing if the setpoint itself is too high.

**Goal:** each task has one clear job. The PS task gives one state that says what the power supply does and if it is safe, and the other tasks use only this state.

## 3. The jobs of the tasks (proposed)

| Task | Its question | Its inputs | Its output |
|---|---|---|---|
| **CM7** | Does the loop run correctly at this moment? | each ADC sample | the duty; a quick stop with its reason |
| **PS task** | What does the power supply do, and is it safe? | the values of CM7, the limits, the reason of a quick stop | `PS_STATE`, `PS_STATUS`, its interlocks and warnings |
| **ANA board, ADC calibration** | Is my part ready? | the I2C bus, the ADC | their own state |
| **Supervisor** | Is any part of the system in a fault? | the states of the tasks, both heartbeats, the software interlock | `INTERLOCKS`, the order and the time, the second stop of the outputs |
| **Machine task** | Is this change of state permitted? | **only states:** Supervisor, PS, ANA board, calibration | `MACHINE_STATE` |

Example: command 3 (ON) in STANDBY. Today the Machine task compares the DC link voltage. After this spec, it only asks: is the Supervisor ON, is the PS task READY, is the ANA board ready, does no calibration run?

### 3.1 States of the PS task (proposed, PT4)

| State | Meaning |
|---|---|
| NOT_READY | the outputs are off, and a start is not permitted: no valid readings, DC link too low, or a voltage at the output (PT8) |
| READY | the outputs are off, and all conditions for a start are correct |
| STARTING | the loop started, and the output did not reach the setpoint yet |
| REGULATING | the output follows the setpoint or the waveform |
| LIMITED | the loop runs, but it cannot follow: the duty is at a limit, or the error is too large for a time |
| FAULT | the measured values do not agree, or a limit was exceeded: outputs off, interlock |

`PS_STATUS` gives the details as bits: the loop runs, the outputs switch, the measurements are valid, the duty is at its minimum or maximum, the setpoint is reached, a waveform runs, V_PS does not agree with the duty, and a voltage at the output while it is off.

## 4. Requirements

| ID | Requirement |
|---|---|
| R1 | `machine.c` uses only states of tasks. It reads no measured value, no limit and no `INTERLOCKS_MASK`. A script checks this. |
| R2 | The PS task is the only task that judges `V_PS_MEAS`, `I_PS_MEAS`, `V_DC_LINK`, the duty and the regulation. |
| R3 | In ON, a V_PS signal that is open, shorted to 0 V or stuck at one value turns the outputs off. The largest output voltage and the time are limits that the user gives (PT6). |
| R4 | No protection becomes slower or gets lost: each present interlock trips at least as quickly as on master, with the same name and number. |
| R5 | A stop of the PS task, of the Supervisor or of a core turns the outputs off, at least as quickly as on master (90 to 109 ms, measured). |
| R6 | The stop of the outputs does not wait for the Machine task (as today). |
| R7 | No false trip and no false state: starts, setpoint steps over the full range, each waveform type at its limits, load steps, a slow change of the DC link, and 10 minutes in ON at a low and a high load. |
| R8 | A refused ON tells the operator the reason: the state of the PS task and its status bits, on the consoles and in DSHub. |
| R9 | The regulation does not change, except for a duty limit if the user approves PT13, and the ADC interrupt does not become longer than the user permits. |
| R10 | The firmware only sets `INTERLOCKS` and `WARNINGS`. Only the operator Reset clears them. Two tasks can set them with no loss (F11). |
| R11 | Stored parameter sets of the present master still load. New parameters go only at the end. |
| R12 | The spec records which faults the comparison cannot see, for example a signal that stays exactly at the setpoint, or an error below the tolerance. |
| R13 | A setpoint above the limit, or below 0, never reaches the voltage loop, from any source (register, parameter set, waveform). |

## 5. Decisions (open: the spec session presents them with its plan)

| ID | Subject | Options |
|---|---|---|
| PT1 | The old code in `ps.c` | (a) **Replace it: the PS task supervises the internal power stage** (proposed). Keep the old pin code only in git. (b) Keep the pin code beside the new code for a later external supply. The user must say if such a supply is planned. |
| PT2 | Which checks move from the Supervisor to the PS task | (a) **All electrical ones: V_PS (2), I_PS (1), invalid measurement (19), DC link low and high (20, 21), and the new ones** (proposed). The ANA board, the ADC, the temperature, the cores, the software interlock and the default parameters stay in the Supervisor. (b) Only the new checks go into the PS task. |
| PT3 | The quick stop (F10, F10d). It depends on PT13. | (a) CM7 does the check in its 1 kHz tick, with limits that the PS task gives. The PS task reads the reason, sets its state and the interlock. **Proposed if PT13 is no.** (b) The PS task does the check on CM4 with 1 ms means that CM7 gives, and turns the outputs off directly. **Proposed if PT13 is yes:** all detection is in the PS task, as the rule of section 1 says. S0 must first simulate a lost DC link signal with this option. (c) CM7 in the ADC interrupt: the quickest (0.6 ms), but R9. |
| PT4 | The states and status bits | (a) **The six states and the bits of section 3.1, in the present registers `PS_STATE` and `PS_STATUS`** (proposed: no register number moves). (b) A different list from the user. |
| PT5 | How to find a lost V_PS signal | (a) **Compare the 1 ms means of `V_PS_MEAS` and of duty × `V_DC_LINK` after the same filter, with a tolerance** (proposed, F10b). (b) Only a large regulation error or the duty at a limit, for a time: it does not see F6 quickly. (c) Both, where (b) gives the state LIMITED. (d) A second measurement or a pull resistor: a hardware change. |
| PT6 | Limits for the load | **The user gives** the largest permitted output voltage and its time. The session measures the normal difference and proposes the tolerance. |
| PT7 | The state LIMITED | (a) **A warning after a time, no stop** (proposed: a load can need the full duty for a short time). (b) An interlock after a longer time. (c) Only the state. |
| PT8 | A voltage at the output before ON | (a) **NOT_READY if `V_PS_MEAS` is above a small limit while the outputs are off** (proposed: it also finds an open input, but not a wire that reads 0 V). The user must say if a load can keep a voltage there. (b) No check. |
| PT9 | Who sets the interlock | (a) **The PS task sets its own interlocks through one locked function; the Supervisor stays the owner of the order, the time and the Reset** (proposed: no delay). (b) The PS task gives only its state, and the Supervisor sets the interlock at its next check: one owner, but up to 10 ms later. |
| PT10 | Who talks to CM7 | (a) **The PS task: values, setpoint, gains, start and stop. The Supervisor keeps the second, direct stop of the outputs** (proposed: the PS task then knows all of the regulation). (b) The Supervisor keeps it, and the PS task only reads. |
| PT11 | A stop of the PS task (F12) | (a) **The heartbeat to CM7 counts only if both the PS task and the Supervisor finished their checks** (proposed). (b) Two heartbeats. |
| PT12 | `REGULATOR_STATE` | (a) **Keep the register and its values for old clients; `PS_STATE` is the new source** (proposed). (b) Correct its names too: DSHub, the consoles and the scripts change. |
| PT13 | **An upper limit on the duty** (F10a). It changes the control law. | (a) **Yes: (setpoint / `V_DC_LINK`) + a margin, only upward** (proposed: no check is quick enough above a setpoint of about 2.6 V). S1 measures the margin at the highest current. (b) No limit: the user then accepts a short time at almost the full supply voltage (PT6). |
| PT14 | Setpoint limit value | (a) **The over-voltage interlock limit, the same value that limits the waveform (`SHARED.vout_setpoint_max`)** (recommended: one limit, no new parameter). (b) A new parameter for the maximum setpoint. |
| PT15 | Setpoint above the limit | (a) **CM4 refuses the write, and CM7 also limits the value** (recommended: the operator gets an error, and a parameter set or an old value is also safe). (b) CM7 limits it with no error. |
| PT16 | Setpoint below 0 | (a) **Refuse** (recommended: a buck converter cannot give it). (b) Limit to 0. |

### 5.1 Decisions of the user (2026-12-28)

The table above is the proposal. This table is in force. If the two do not agree, use this table.

| ID | Decision |
|---|---|
| PT1 | Replace the old code. An external supply comes at a later stage. |
| PT2 | All electrical checks move to the PS task (1, 2, 19, 20, 21 and the new one). |
| PT3 | The quick check runs in the CM7 1 kHz tick, with limits from the PS task. |
| PT4 | **Four states:** NOT_READY, READY, ON, FAULT. STARTING and LIMITED are status bits. |
| PT5 | Compare the 1 ms means of `V_PS_MEAS` and duty × `V_DC_LINK` (same filter). A long error or a duty at a limit gives the LIMITED bit. |
| PT6 | **The firmware must adapt to many loads, supplies and DC links.** The limits, tolerances and times are parameters. The code sets no maximum for a limit: the operator is responsible for it. |
| PT7 | LIMITED for a time (parameter) gives a warning. No stop. |
| PT8 | No check for a voltage before ON. The final hardware measures through a voltage divider, so an open wire reads 0 V. The loads are electromagnets and keep no voltage. |
| PT9 | **Only the Supervisor sets interlocks.** The PS task gives its state FAULT and the reason. |
| PT10 | The PS task talks to CM7 and can stop the loop at once. The Supervisor keeps the second, direct stop. |
| PT11 | One heartbeat, which counts only if both tasks finished their checks. |
| PT12 | **Remove `REGULATOR_STATE`.** Change the clients and the shared test scripts in the same commit. Decision of 2026-12-29: its place goes too, so each register number above 3 is one lower. |
| PT13 | **No duty limit.** The control law does not change. The user accepts that a lost signal can give almost the full supply voltage for a short time. |
| PT14 | **A new parameter** for the maximum setpoint. It limits the fixed setpoint and the waveform. |
| PT15 | CM4 refuses the write, and CM7 also limits the value. A Load of a set with a value outside the limits uses the limit and sets a new warning, "Setpoint limited". |
| PT16 | **A second new parameter** for the minimum setpoint (default 0 V), because a later supply can be bipolar. A value below it is refused. |
| PT17 | No maximum for `V_PS_INTERLOCK_VAL` (from PT6). |
| PT18 | The over-voltage interlock checks both directions (size of `V_PS_MEAS`). |

Results of these decisions:
- An open V_PS wire is always the worst case of F7: the signal is 0 V at each setpoint.
- R11 of the setpoint limits: a stored set of master has no such parameters, so it loads with their defaults.
- PT9 and R4: the PS task runs before the Supervisor in each 10 ms period. T9 measures the time.
- T8 is not applicable (PT8). T19 is not applicable (PT13).
- The requirement R13 means "outside the two limits", not "below 0".

If the detection gets its own interlock, bit 26 is free, and old stored masks have it on. Do not use bit 9: old masks have it off.

## 6. Tests

**CAUTION: the tests in ON switch the output on with the supply connected. The load must accept the full supply voltage, or nothing is connected. The user confirms the connections before each step.**

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | A script looks for measured values, limits and the mask in `machine.c` and in the functions that its rules call | they are found (F1) | 0 found |
| T2 | ON with a low DC link, with no readings, with the ANA board removed, during a calibration | refused, with no reason for the operator | refused, and the PS state and bits give the reason |
| T3 | `PS_STATE` and `PS_STATUS` in OFF, STANDBY, ON and INTERLOCK | always 0 (F3) | the states of section 3.1; the change agrees with the recorded loop values |
| T4 | Setpoint 1.0 V in ON; open the V_PS wire | no interlock for 23 s (measured on 2026-12-27) | FAULT, interlock, outputs off in the time of PT6 |
| T5 | T4 with a setpoint above the value that the open input reads, supply at its lowest usable voltage | the duty goes to 95 %, no interlock | the largest output voltage, measured at the output, is below the limit of PT6 |
| T6 | V_PS replaced by 0 V, and by a constant value (test build with simulated readings; nothing connected) | no interlock | the interlock trips, or R12 records the case |
| T7 | The DC link signal lost in ON | the output goes to 2.55 V before the stop (measured on 2026-12-27) | the same check stops it; the largest output voltage is recorded |
| T8 | The V_PS wire open before ON | ON is accepted | as decided in PT8 |
| T9 | Each present interlock of the power supply from a live limit: time from the fault to the outputs off, on master and on the new build | the time of master is recorded | not slower (R4); the same name, number, order and time stamp |
| T10 | Stop the PS task, the Supervisor, the CM7 main loop and the CM4, one at a time (test build, nothing connected) | no PS task on master; 90 to 109 ms for the cores | outputs off in each case, not slower (R5) |
| T11 | Two interlocks at the same time from the two tasks, 10 000 times (test build) | with `\|=` and no lock, one is lost | none is lost (R10) |
| T12 | A setpoint that the DC link cannot give (duty at 95 %) | no state, no warning | LIMITED, and as decided in PT7 |
| T13 | False trips and false states: the cases of R7 | — | none; the largest normal difference and the margin are recorded |
| T14 | Reset in FAULT, with the cause still there and with the cause gone | — | OFF only when the cause is gone; no automatic start |
| T15 | A set that master stored is loaded by the new build | — | it loads, and the new checks are on with safe defaults |
| T16 | Profiling build, 60 s in ON (REGRESSION A4) | — | as R9 |
| T17 | REGRESSION: Base, "ADC and CM7", "Machine states" (with S8), "Parameters", "Console and CLI", N5; the stacks of the PS, Machine, Supervisor and command tasks | — | pass; each stack has at least 25 % free |
| T18 | Setpoint step 1.0 → 5.9 V, raw ADC channel or oscilloscope at the output, nothing connected | a peak far above the setpoint (simulated: 8 to 9 V) | the peak is recorded; if it is real, the user decides (it can go to `power_stage_protection`) |
| T19 | T4 to T6 and setpoint steps at the highest current, with the duty limit (PT13) | — | the largest output agrees with F10a; the limit does not act in normal operation |
| T20 | Write `V_PS_SETPOINT` above the limit, below 0, and Load a set with such a value | the value is accepted and is in `SHARED.vout_setpoint` | refused or limited as PT15 and PT16; the active setpoint is never above the limit |

T1, T3 (without ON), T11 and T20 do not need the ANA board. T10 and T6 can perhaps run with simulated readings on a board without it. All other tests in ON need a board with the ANA board.

## 7. Targets

- [x] **S0 – Confirm and plan (2026-12-28). No firmware change.** Check the facts. Use the simulation results of F7 and F10; a board has not confirmed them. Present the plan and PT1–PT16 to the user.
- [x] **S1 – Measure on master** (2026-12-29, section 9.5; T10 "before" and a short of V_PS stay open)**:** T5 to T10 "before", T18, the normal difference of PT5, and the time of each interlock. Propose the limits. *Accept:* the user approves the limits.
- [x] **S2 – The PS task with its states** (2026-12-29, section 9.8)**.** It judges and reports, but it does not stop anything yet; the Supervisor protects as before. *Accept:* T3, T12 (state only), T13 (states).
- [x] **S3 – The lost signal and the quick stop** (2026-12-29, sections 9.8 and 9.15; T6 is open, section 9.16) (PT3, PT5, PT8, PT13). *Accept:* T4, T5, T6, T7, T8, T14, T19.
- [x] **S3b – The setpoint limit** (PT14–PT16; done 2026-12-29, sections 9.3 and 9.15). It needs no other target, so it can come first. *Accept:* T20.
- [x] **S4 – Move the present checks and the link to CM7** (PT2, PT9, PT10, PT11). In this step, the old and the new check run together first; remove the old one only after T9 passes. *Accept:* T9, T10, T11. *Done 2026-12-29: sections 9.11 and 9.12.*
- [x] **S5 – The Machine task uses only states.** Remove `supervisor_dc_link_ok()`. *Accept:* T1, T2; measure the stacks again. *Done 2026-12-29: sections 9.13 and 9.15.*
- [x] **S6 – Records (2026-12-29):** tracker, `FEATURES.md`, the datasheet (states, status bits, interlocks, procedures), `REGRESSION.md`, the DSHub profile builder, the heap diagram, the memory map, IR13 in interlock_review. *Accept:* T13, T15, T16, T17.

S3 comes before S4, so that the safety fault is corrected first.

## 8. Files

- **Probably:** `CM4/application/source/ps.c/.h` (new content), `machine.c/.h`, `supervisor.c/.h`, `interlock_text.c`, `value_check.c`, `FreeRTOSTimer.c`, `registers.c`, `console.c`, `application_commands.c`, `CM4/Core/Src/main.c` (create the task), `CM7/application/source/regulator.c/.h`, `controller.c/.h` (PT13), `Common/header/apptypes.h`, `application_config.h`, `shared_data.h`, the parameter header and its defaults, `Documents_Tools/dshub/sce2_profile.rs`, `Documents_Tools/heap_diagram/heap_section.py`, `Documents_Tools/test_scripts/`.
- Messages between the tasks use the project pattern: `<task>_message_t`, a union and `xTaskMessageWait`.
- `lost_vps.py` is in the interlock_review folder. To use it, move it to `Documents_Tools/test_scripts/` first (project rule).
- **Not permitted without a new decision:** the control law (except PT13) and its gains, the four machine states and their permitted changes, the `.ioc`.

**Other specs**
- `vps_signal_loss`: replaced by this spec. Its file stays as the source of the measured facts.
- `tcp_control_panel` (active): it changes `machine.c`, `machine.h`, `interlock_text.c` and `application_config.h`. **Start S2 only after it is in master.** The panel then can show the PS state.
- `interlock_review` (Pending): IR13 is closed by this spec. Its open measurement A4 gives the base for R9.
- `power_stage_protection` (draft): its dead time changes the relation of the duty and the output. If it comes first, S1 measures with it. If it comes later, it must measure the tolerance of PT5 again. Its hardware fault input becomes an input of the PS task.
- `core_supervision` (draft): the watchdog must also cover the PS task.
- `ps_commands` (draft): its status command shows the PS state. Its setpoint write must use the limit of PT14, not `V_PS_MAX`.
- `tcp_control_panel` TP12: when S3b is in master, the panel uses this limit, and its own check is removed.

## 9. Results

### 9.1 Simulation before the start (2026-12-28)

`sim/` has the programs, and `logs/sim_*` has their results. They use the real `controller.c` and `biquad.c` with a model of the output filter. The load is an assumption, and no board has confirmed the results.

- **Replay:** the recorded DC link fault gives the logged duty with a largest difference of 0.00001 (`sim_replay_dc_link.txt`, KP 0.2, KI 100).
- **File names:** V = model against the record. B and U = V_PS shorted. C = other faults. D and UD = normal operation. E = setpoint step and lost DC link signal. The number gives KP/KI: 0 = 0.1/20, 1 = 0.2/100, 2 = 0.3/123, 3 = 0.6/20.
- `sim4.c` limits the duty only upward (U, UD, `sim_E_only_upward.txt`). `sim3.c` limits it in both directions (the other files).
- **Build** from the root of the repository: `gcc -O3 -I CM7/application/header Documents_Tools/specs/ps_task/sim/sim4.c CM7/application/source/controller.c CM7/application/source/biquad.c -lm -o <folder outside the repository>/sim4`. Modes: `V FILE`, `B N`, `C`, `D N`, `E` (N = the number of the gains).

### 9.2 S0: check of the facts (2026-12-28, master d3cd2de)

F1 to F5 and F11 to F14 agree with the code. Additions:
- **F15:** a Load copies the setpoint of the set with no check (`flash_store.c`, `do_load()` and `registers_parameters_loaded()`).
- **F16:** the waveform clamp on CM7 changes a value that is not a number into the upper limit (`fminf()` ignores NaN).
- **F11 cannot occur on master:** only the Supervisor sets interlocks. With PT9 it stays so.
- `tcp_control_panel` is in master, so S2 can start.
- **Simulation of PT3 (b), a lost DC link signal** (`sim/sim_pt3b.c`, `logs/sim_pt3b_*.txt`, the number gives the gains of section 9.1): with a check on CM4, the output goes to 5.7 V at each setpoint, also with the duty limit of F10a. With a check in the CM7 tick it goes to 2.1 V at 1 V and 3.8 V at 2 V (KP 0.2). A duty limit that uses at least 5 V as the DC link value gives 1.8 V and 3.0 V with both checks. The user decided against a duty limit (PT13).
- **Limit of the simulation:** the fault time steps cover each phase of the 10 ms CM4 poll, but only two phases of the 1 ms mean. The CM7 times can be about 1 ms longer (F10 has 3.1 to 3.5 ms for a shorted V_PS signal). The load is a resistor, but the real loads are electromagnets.

### 9.3 S3b: the setpoint range (2026-12-28)

- Two new parameters at the end of the list: `V_PS_SETPOINT_MAX` (132, default 6.0 V) and `V_PS_SETPOINT_MIN` (133, default 0 V).
- CM4 refuses a write of `V_PS_SETPOINT` outside the range. A Load limits the value and sets warning 19, "Setpoint limited". The same warning comes if the range changes and the live setpoint is then outside it.
- CM7 limits each reference, setpoint and waveform, in one function. A value that is not a number gives the minimum. If the range is wrong (minimum above maximum), the maximum is used.
- The waveform now uses this range, not `V_PS_INTERLOCK_VAL`.
- Clean build: 2 warnings CM7, 41 CM4 (the same as master). `check_bit_names.py`: PASS. REGRESSION P5: 0 checks failed.
- Test: `Documents_Tools/test_scripts/setpoint_limit.py` (REGRESSION P6).
- **T20 on a board without the ANA board, machine in INTERLOCK, outputs off.** The reference is read from CM7 over the J-Link. Each flash was compared with its hex file: 0 bytes different.

| Step | Master 1b04775d | S3b build f2a28777 |
|---|---|---|
| Write 7 V (maximum 6 V) | accepted, CM7 reference 7.000 V | refused, reference stays 3.000 V |
| Write -1 V | accepted, CM7 reference -1.000 V | refused, reference stays 3.000 V |
| NaN, infinity | refused | refused |
| 0 V and 6 V (the limits) | accepted | accepted |
| Maximum to 5 V with the live setpoint 6 V | not applicable | reference 5.000 V, warning 19 until the Reset |
| Minimum to -2 V, then write -1 V and -2.5 V | not applicable | accepted, refused |
| Result | 2 failures (F14 confirmed) | 0 failures |

- P2 on the S3b build: 0 failures. A set that earlier firmware stored loads, and the new parameters have their defaults. CRASH_COUNT stayed 4.
- Records: `t20_off_*.txt`, `t20_flash_*.txt`, `p2_s3b.txt`.
- **Open parts of T20:** the Load of a set with a setpoint above the maximum (`load`, it needs a Save and the approval of the user), and the waveform at both limits (`wave`, it needs ON with the test build).
- For S6: the control panel still uses its own check with `V_PS_INTERLOCK_VAL` (TP12) and writes the register directly. CM7 limits that value too.

### 9.4 S2: the PS task with its states (code written 2026-12-28)

- The user decided on 2026-12-28 to write S2 before the measurements of S1.
- `ps.c` is new. The task runs at 100 Hz with the priority of the Supervisor, and before it. It has 128 words of stack (free words calculated, to be measured).
- It judges and reports only. The Supervisor makes its checks as before, so the limits are checked twice until S4.
- `PS_STATE`: 0 NOT_READY, 1 READY, 2 ON, 3 FAULT. The old numbers of `ps.c` had a different meaning, but the register was always 0.
- `PS_STATUS`: bits 0 to 9 show the present condition, and bits 16 to 20 are faults that stay until the operator Reset (`apptypes.h`).
- A fault whose interlock is off in `INTERLOCKS_MASK` gives no FAULT.
- The over-voltage check of the PS task is for both directions (PT18). The interlock of the Supervisor follows in S4.
- Two new parameters: `V_PS_ERROR_LIMIT` (134, default 0.1 V) and `V_PS_LIMITED_TIME` (135, default 1.0 s). 0 = off. S1 must confirm the defaults.
- New warning 20, "Regulation limited" (PT7). LIMITED needs two polls in sequence, so a setpoint step does not give it.
- **Limit:** with a waveform, the task does not judge if the loop follows. One sample in 10 ms cannot show it.
- `STATE:GENERAL` gives the PS state as its second number (before: always 0).
- `REGULATOR_STATE` stays until `control_release` is in master, because its removal (PT12) changes the same files.
- Clean build: 2 warnings CM7, 41 CM4, the same list as master. `check_bit_names.py` and `check_notify.py`: PASS.
- Test: `Documents_Tools/test_scripts/ps_state.py sim` with the test build. Open: T3 and T12 before and after, and the stacks.

### 9.5 S1: measurements on master, on a board with the ANA board (2026-12-29)

Script: `s1_measure.py` in this folder. It reads the MCU UID first and stops on a different board. Its analysis gives 2.555 V for the record of the lost DC link signal of 2026-12-27, as in F8.

| Step | Command | Output | Person at the board |
|---|---|---|---|
| 1 | `show` | off | none |
| 2 | `steady 0.5 1 2 3 5`: normal difference (PT5), noise | on | none |
| 3 | `trip 2.0 1.5`: time of the over-voltage interlock (T9) | on, about 2 V | none |
| 4 | `supply 20`: time of the DC link low and high interlocks (T9) | on, 1 V | moves the supply through 5 V, then through 7 V |
| 5 | `step 1 2`, `step 1 3`, `step 1 5.9` (T18) | on | none; an oscilloscope at the output if possible |
| 6 | `wire 1.0 5 CAP`: V_PS wire open (T4) | on | opens the V_PS wire |
| 7 | `wire 1.7 2 CAP`: V_PS wire open, setpoint above the value of the open input (T5; the input read 0.59 to 1.52 V) | on, **almost the full supply** | opens the V_PS wire |
| 8 | `wire 1.0 5 CAP`: DC link wire open (T7) | on, about 2.6 V before the stop | opens the DC link wire |

- The load is resistive and stays connected (user, 2026-12-29). So T18 shows the ring with this load, not the worst case with no load.
- The script refuses ON if the ADC range is not code 9, or if V_PS is not near 0 V in OFF (misc_issues M28).
- **Steps 6 and 7:** the supply is at 5.3 V, just above the DC link low limit of 5.0 V, so the output is 5.0 V at most (duty 95 %). Before each step, the user gets this value and gives the current limit of the supply.
- The OFF of the script does not use V_PS: it uses a time limit, and duty x DC link above CAP. If the network connection stops, the script cannot send OFF: the person then switches the supply off.
- **T10 "before" is not in this plan.** It needs the test build with simulated readings. Never flash that build on a board with a supply: the loop does not see the real output. The known times of master are 90 to 109 ms.
- T3 and T12 of S2 can run with real readings and the normal build (no simulation): T12 with a setpoint above the DC link voltage.

**Conditions:** master 1b04775d, MCU UID 00310017 3033510B 34323437, KP 0.1, KI 20, ADC 48 kHz, resistive load, supply 5.95 V (wire tests 5.26 V). No packet of the stream was lost, except in the first DC link low run, which is not used. The output is calculated as duty x `V_DC_LINK` when V_PS is lost.

| Test | Result on master |
|---|---|
| PT5, constant setpoint 0.5 to 5 V | duty x `V_DC_LINK` is 0.010 to 0.019 V above V_PS |
| T9, over-voltage (limit 1.5 V live, 3 runs) | off 9.8 ms after the crossing; `FIRST_INTERLOCK` 0x4 |
| T9, DC link high (limit 6.1 V live) | off after 7.0 ms; 0x200000 |
| T9, DC link low (5.0 V) | off after 6.5 ms; 0x100000 |
| T18, step 1 to 2 V, 1 to 3 V, 3 to 1 V | **ring confirmed (F10c).** Raw peaks 3.15 V, 5.25 V and -0.72 V; filtered 2.27 V, 3.55 V and 0.58 V. In 2 % after less than 1 ms. The over-voltage check uses the filtered value and does not see the peak |
| T4, V_PS open at 1.0 V | **No interlock and no warning.** The open input read 0.88 to 1.24 V (50 Hz hum). The output went down to about 0.3 V |
| T5, V_PS open at 1.7 V | **No interlock.** The output went from 1.7 to 4.1 V in 34 ms and was still rising when the script switched it off |
| T7, DC link signal open at 1.0 V | Interlock 20, off 10.4 ms after the last loss of contact. **V_PS reached 4.24 V** (2.55 V in F8, with a shorter time and other gains) |

**The planned check (PT3, PT5), calculated from the records** (`s1_same_filter.py`): duty x `V_DC_LINK` through the filter of V_PS (2nd order, 1500 Hz), 1 ms means, two in sequence with the same sign, 8 phases of the 1 ms period.
- Largest normal difference: 0.014 V at constant setpoint, 0.045 V with sine and square waveforms of 50 to 1500 Hz at 2 V +/- 0.5 V. Without the filter: 0.13 V. If it is proportional to the amplitude, it is 0.22 V at +/- 2.5 V (calculated).
- With a tolerance of 0.3 V: T5 found after 2.1 to 3.0 ms at 2.0 V. T7 found 5.7 to 6.5 ms after the first contact bounce, with V_PS at about 1.8 V. T4 found after 0.13 to 0.51 s, because the open input read almost the setpoint; the output was then not too high.
- With 0.5 V, T5 needs up to 7.3 ms. With 0.2 V, a large waveform could give a false trip.

**Limits, approved by the user on 2026-12-29:** tolerance 0.3 V as the default of a new parameter; two 1 ms means in sequence; `V_PS_ERROR_LIMIT` 0.1 V and `V_PS_LIMITED_TIME` 1.0 s as in S2.

**Other results:**
- **F17: `I_PS_MEAS` does not measure a current with the default parameters.** `I_PS_ADC_CH` is 0, the channel of the DC link, so it shows `V_DC_LINK` x 0.8 (4.763 A at 5.954 V). There is no over-current protection until a sensor has its own channel. The time of this interlock is not measured.
- Not done: the step 1 to 5.9 V (the ring is confirmed, and the peak is probably 9 to 10 V), a real short of V_PS to 0 V, and T10 (needs simulated readings).
- Records: `logs/mb_test_s1_*`, `logs/s1_*`. Largest parts of the stream records are not kept.

### 9.6 S3: the check for a lost signal (code written 2026-12-29)

- `CM7/application/header/signal_check.h`: the ADC interrupt adds the difference between the filtered duty x `V_DC_LINK` and V_PS of each sample. The 1 kHz tick compares the means. Two means in sequence outside the tolerance, in the same direction: the tick stops the outputs, as for lost readings.
- CM7 gives the reason in `SHARED.signal_mismatch`. The Supervisor sets the new interlock 26 "V_PS signal" (PT9), and the PS task sets FAULT with `PS_STATUS` bit 21.
- New parameter `V_PS_SIGNAL_TOLERANCE` (136, default 0.3 V, 0 = off). With interlock 26 disabled in `INTERLOCKS_MASK`, the check is off, so the outputs do not stop with no reason shown.
- The loop starts again only after CM4 took the request back, as for the other stops of CM7. The firmware does not check before ON (PT8).
- **Replay of the real code** on the S1 records (`sim/replay_check.py`, `logs/s3_replay_2026-12-29.txt`), tolerance 0.3 V, each of the 48 phases of the tick: 0 failures.

| Record | Master, measured | New check, replay |
|---|---|---|
| 14 full normal records and 7 short ones: starts, steps, waveforms, supply changes | - | no trip |
| V_PS open at 1.7 V (T5) | no stop; 4.1 V when the script switched off | stop after 2.0 to 3.0 ms, 2.03 V |
| DC link open at 1.0 V (T7) | V_PS 4.24 V | stop after 5.6 to 6.5 ms, 2.20 V |
| V_PS open at 1.0 V (T4) | no stop; output about 0.3 V | stop after 0.13 to 0.53 s; the output is never above 1.14 V |

- **Limit of the replay:** the output after the stop is not simulated, and only one record of each fault exists. A short of V_PS to 0 V has no record.
- **Limit of the check:** if the open input reads the setpoint exactly, there is no difference to find. The output is then almost correct.
- Clean build: 2 warnings CM7, 41 CM4. `check_bit_names.py`: PASS.
- The board results are in section 9.8.

### 9.7 Board test plan for S2 and S3, on a board with the ANA board (2026-12-29, approved by the user; results in section 9.8)

Build: the normal build of this branch (md5 2bc23411), never the build with simulated readings. No Save. The user gives a yes before each ON.

| Step | Test | Accept |
|---|---|---|
| 1 | Flash and compare; first boot (T15) | set 1 loads: gains, limits and range code 9 as before; the 5 new parameters have their defaults; no new warning |
| 2 | `setpoint_limit.py off` is not used (it needs a J-Link). Write 7 V and -1 V as the setpoint in OFF (T20) | refused |
| 3 | `ps_state.py real --on-approved` (T3, T12) | 0 failures |
| 4 | `s1_measure.py wave 2.0 0.5`, `step 1 2`, `step 1 3`, `trip 2.0 1.5` (T9, T13) | no false trip; over-voltage not slower than 9.8 ms + 1 ms |
| 5 | Supply 5.3 V, after step 7 (the lowest setpoint first): `wire 1.7 2 2.5`: V_PS open (T5) | stop by the board in 4 ms or less; interlock 26, PS FAULT with bit 21; output 2.3 V or less |
| 6 | Reset with the wire open, then ON at 1.7 V (T14) | OFF after the Reset, no automatic start; the ON gives interlock 26 again |
| 7 | `wire 1.0 5 2.5`: V_PS open (T4) | interlock 26 |
| 8 | `wire 1.0 5 2.5`: DC link signal open (T7) | the first interlock is 26 or 20; V_PS lower than the 4.24 V of master |
| 9 | `task-stats` after the tests | the stacks of the PS task and the Supervisor have 25 % free |
| 10 | Master back, compared; live parameters equal to set 1 | as before the tests |

- **T16, same session:** profiling build (`a4_prof.patch`), `a4_short.py run`: 1.0 V, 48 kHz, M = 2. Accept: the worst case is at most 1 500 cycles (master: 1 439). If it is longer, the user decides.
- **Flash banks:** read both banks before a write, and keep master in one of them.
- **Protection in the wire tests:** the user confirms the current limit of the supply. The OFF of the script does not use V_PS. The record shows if interlock 26 or the script stopped the output.
- **At the end:** the user confirms that both wires are connected.

### 9.8 Board results of S2 and S3, on a board with the ANA board (2026-12-29)

Supply 5.95 V (the user chose it, not 5.3 V), set 1, KP 0.1, KI 20, tolerance 0.3 V, resistive load. Current limit of the supply: not known. No Save. After the tests, the user confirmed that both measurement wires are connected. Two builds: the first version of S3 (2bc23411), and the final one with the faster check (1fc4506e).

| Test | Master | New build | Build |
|---|---|---|---|
| T15, first boot | - | set 1 loads: 132 old parameters equal, 5 new ones with defaults, no warning | both |
| T20, 7 V, -1 V and NaN written in OFF | accepted (section 9.3) | refused (-10), register unchanged | first |
| T3, T12, `ps_state.py real` | registers always 0 | 0 failures; warning 20 off at 0.4 s, on at 1.4 s, cleared by the Reset | first |
| T13, steps 1-2-1 V, 1-3-1 V, 12 waveforms, ON and OFF | - | no false trip | both |
| T9, over-voltage, 3 runs | 9.8 ms | 9.81 ms | first |
| T4, V_PS open at 1.0 V | no stop, no warning | off after 7.4 ms, interlock 26 | first |
| T5, V_PS open at 1.7 V | 4.1 V, OFF by the script | off after 2.9 ms at 2.07 V; final build 2.85 ms at 2.22 V, interlock 26 | both |
| T7, DC link signal open at 1.0 V | V_PS 4.24 V, off after 10.4 ms | off after 2.9 ms, V_PS 2.41 V; interlocks 26 and 20, first 20 | first |
| T14, Reset with V_PS open, then ON at 1.0 V | - | OFF, no automatic start; the ON stops after 3.0 ms with interlock 26 | first |
| T16, ADC interrupt, worst case with / without regulation | 1 439 / - | first version 1 512 / 902 (**failed**); final 1 464 and 1 466 / 983 and 1 015 (limit 1 500) | both |
| Free stack | - | PS task 63 of 128 words, Supervisor 57 words | first |

- **The faster check:** with M above 1, the interrupt of a regulation sample keeps its two values, and the next interrupt does the work (`signal_check_hold()`), about 21 us later. The replay of the 53 records gives the same trips within 0.05 ms (`logs/s3_replay_hold_2026-12-29.txt`). With M = 1 the work stays in the regulation interrupt; that time is not measured.
- **T14 and the open cause:** the Reset is accepted while the wire is still open, because the loop is off and the check has nothing to compare (PT8: no check before ON). The next ON stops at once.
- **Limits of these results:** each fault ran one time for each build in the table, at one supply voltage. T4, T7 and T14 did not run again with the final build; the replay covers them.
- One wire test at 10:46 has no result, because the wire was not opened. The time limit switched the output off.
- Open: T6, a short of V_PS to 0 V, T10, T20 (Load and waveform), and the ADC interrupt time with M = 1.

### 9.9 S4: the checks and the link to CM7 are in the PS task (code written 2026-12-29; board results in section 9.11)

- **PS task:** it reads the ADC values and the values of CM7, writes the registers, judges the electrical values, commands the loop and gives the settings to CM7. The fault check and the stop command are the first steps after the values, so an electrical fault stops the loop before the Supervisor runs.
- **Supervisor:** it sets the interlocks 1, 2, 19, 20, 21 and 26 from the faults of the PS task (PT9), in the same sequence as on master, so the first and the second interlock stay the same. The PS task runs first in each period, so there is no delay (R4).
- **Second stop (PT10):** with an interlock, the Supervisor writes the stop itself in the same period. The start command of the PS task is in a critical section, so it cannot write over that stop. The direct stop of the outputs stays in the Supervisor.
- **Heartbeat (PT11):** the Supervisor gives it at the end of its poll, and only if the PS task finished a poll since the last one. If one of the two tasks stops, CM7 turns its outputs off after 100 ms.
- **Over-voltage in both directions (PT18):** the interlock 2 follows the PS task, so it now also trips below minus the limit.
- The DC link warnings 15 and 16, and "Setpoint limited" (19), are in the PS task.
- **F18 (new, in the S2 code):** the Reset message to the PS task could be lost, because another message can write over it. The PS task would keep an old fault. It is a flag now. Not seen in a test; found when the code was read.
- **Comparison, temporary:** `PS_COMPARE_OLD_CHECKS` in `supervisor.c`. The old checks also run and count each fault that the PS task did not find (`g_ps_cmp_polls`, `g_ps_cmp_missed`, `g_ps_cmp_bits`). They set no interlock. Remove it after T9 passes, before the commit.
- **T11** does not apply: only the Supervisor sets interlocks. Two tasks set warnings, so `setWarning()` has a critical section.
- `ilk_test.patch` did not apply after S3. It has new context lines now, and the added lines are the same. `ps_state.py sim` has T6, and it checks the interlock of each fault.
- Clean build: 2 warnings CM7, 41 CM4.
- Open: T9 and T10 on a board (section 9.10), the stacks of both tasks, and the removal of the comparison.
- **Tested only on a computer, with the real code** (`sim/pc_tests.py`, `logs/s4_pc_tests_2026-12-29.txt`, 0 failures): V_PS shorted to 0 V stops the output after 1.3 to 2.4 ms (T6), and the over-voltage check trips above 6 V and below -6 V (PT18). **Not tested on a board.** The user decides about both at the end of the spec.

### 9.10 Board test plan for S4 (2026-12-29; results in section 9.11)

The user decided on 2026-12-29: all tests run on the board with the ANA board, with real readings. A board without it is used only when the user has no access to this one. So `ps_state.py sim` is not necessary for this spec.

| Step | Build | Test | Accept |
|---|---|---|---|
| 1 | test build (`stop_test.patch`) | `stop_test.py stop`: the time limit alone, then a stop of the PS task, the Supervisor, CM4 and the CM7 main loop, then a V_PS on CM4 that is not a number (T10) | the time limit works at 500 ms; each other stop is 130 ms or less and does not come from the time limit; interlock 24, 24, 24, 23, 19 |
| 2 | release | `stop_test.py limits`: interlocks 2, 1, 21, 20 from a live limit, and the soft interlock (T9) | 0 failures: the number, FAULT with its bit, the Reset with the cause there and gone |
| 3 | release | `s1_measure.py trip 2.0 1.5`, three times (T9) | not slower than 9.8 ms + 1 ms |
| 4 | release | `ps_state.py real`, `s1_measure.py step` and `wave` (T3, T13) | 0 failures, no false trip |
| 5 | release | `task-stats`; `g_ps_cmp_missed` | the stacks have 25 % free; 0 faults missed |
| 6 | release | `stop_test.py hold 600` (REGRESSION S8) | no interlock, no warning, V_PS at 1.0 V |
| 7 | release | `ilk_test.py boots 20 ana`, output off (S7) | no interlock and no warning |
| 8 | release | S6, missing ANA board: a person disconnects its power, with the output and the supply off | as REGRESSION S6; `PS_STATE` is not READY without readings |

The regression lines S6 to S9 changed on 2026-12-29 (user decision): they run on a board with the ANA board and real readings. The old form with simulated readings stays for the case that no such board is available. **Not covered by the new form:** ADC readings that stop in ON. The time limit of the test build needs the ADC interrupt, so it cannot protect that test. The last board result is the loss of the ANA power in ON (interlock_review, 2026-12-27).

Protection in step 1: the regulator, its checks and the time limit always use the real readings. The time limit is in the ADC interrupt of CM7, needs no other part, and is tested first. No wire is opened. Master stays in the other bank.

### 9.11 Board results of S4, on a board with the ANA board (2026-12-29)

Supply 5.95 V, set 1, KP 0.1, KI 20, no Save. Records: `logs/mb_test_stop_20261229_*`, `mb_test_ps_20261229_115019`, `s1_trip_1150*`, `s1_step_1150*`, `mb_test_s1_wave_20261229_115050`.

**Step 1, test build d584027e: 0 failures.**

| Stopped part | Outputs off after | Stopped by | First interlock |
|---|---|---|---|
| nothing (time limit alone) | 500.0 ms | the time limit | 17 |
| PS task | 94.8 ms | heartbeat | 24 |
| Supervisor | 95.9 ms | heartbeat | 24 |
| CM4 | 100.5 ms | heartbeat | 24 |
| CM7 main loop | 95.5 ms | Supervisor, direct stop | 23, then also 26 |
| V_PS on CM4 is not a number | 8.6 ms | PS task | 19 |

- **F19 (new, in the S3 code):** after the stop of the CM7 main loop, the interlock 26 (V_PS signal) came as a second interlock, but no signal was lost. The Supervisor turned the outputs off directly, V_PS fell, and the enable flag of CM7 was still set. So the lost-signal check compared V_PS with a duty that had no effect. **Correction:** the check runs only while the outputs are on (HRTIM OENR). *Before:* INTERLOCKS 0x4800000. *After:* not tested yet; repeat step 1 with the corrected test build.

**Steps 2 to 5, release build 6e89390d** (with the correction of F19 and still with the comparison):

- `stop_test.py limits`: the first run had 1 failure, and it was an error of the test. It expected that a Reset gives the over-voltage interlock again, but V_PS is 0 V after the stop, so the cause is gone. The script does not do this step for the interlock 2 now. Second run: 0 failures (interlocks 2, 1, 21, 20, 22 and 15).
- Over-voltage: the loop was off after 9.81 ms, three times. This is equal to the time before S4 (9.81 ms), so R4 is met.
- `ps_state.py real`: 0 failures. Steps 1 to 2 V and 1 to 3 V, and the waveforms: no false trip.
- Comparison with the old checks: 190 polls with a fault in step 1 and 0x167 (359) in the steps 2 to 4. The PS task missed 0.
- Stacks, free words of 128: PS task 51 (40 %), Supervisor 57 (45 %).

**The comparison is removed** after these results. Final builds: release 4489596f, test build 6a0f7156; clean build 2 warnings CM7 and 41 CM4. These two builds did not run on a board yet.

**Step 6, release build 6e89390d:** `stop_test.py hold 600`: 600 s in ON at 1.0 V, V_PS 0.9996 to 1.0006 V, no interlock and no warning.

### 9.12 Rebase onto master e050923 (control_release) and the tests with that build (2026-12-29)

- Conflicts, all simple: `interlock_text.c`, `apptypes.h`, `sce2_profile.rs`, `SPECS_TRACKER.md`, `ilk_test.py`. `application_commands.c` now sets warning 18 with `setWarning()`. Library datastream 5a2e4b3.
- Builds: release 5914a413 (clean, 2 warnings CM7, 41 CM4), test build d7e10268. `check_control.py`, `check_bit_names.py` and `check_notify.py` pass.

**Step 8 (S6), missing ANA board, release build, output off, supply off: 0 failures at the end.** Records `logs/mb_test_ana*_20261229_*`.

- No ANA power, after a restart: interlocks 16, 17 and 18, commands 2 and 3 refused, a Reset gives the interlock again. `PS_STATE` is NOT_READY (0). With the mask bits off, STANDBY is accepted and ON is refused. No crash.
- ANA power on: one Reset gives OFF with no interlock and no warning, range codes 9, V_PS 0.0001 V. `PS_STATE` stays NOT_READY, because the DC link is low.
- The first `ana_end off` failed on the DC link: 0.603 V, limit 0.5 V. This is the charge of the DC link capacitors, not a fault: the value fell from 0.56 to 0.36 V in 40 s. The script now waits for up to 90 s. Second run: pass (0.201 V).
- Supply on: DC link 5.954 V, V_PS -0.0002 V, `PS_STATE` READY.

**Step 7 (S7), release build:** 20 starts, 20 Resets and 3 ADC configurations: no interlock and no warning (`mb_test_ilk_20261229_120649`).

**Repeat with the output on, supply 5.95 V, no Save:** 0 failures.

| Test | Result |
|---|---|
| `mt_test.py t1`, `t3`; `mb_test.py mb3`, `mb4`, `mb6` (S2 to S5) | pass |
| `stop_test.py limits` | pass, 6 interlocks |
| `control_test.py onall --no-usb` (N8), with `watch.py` | 7 ways pass: warning 18 as expected, V_PS stays at 1.000 V, no stop by `watch.py` |
| `ps_state.py real` (S9) | 18 checks pass |
| Over-voltage time | 9.81 ms, the same as before S4 |
| `stop_test.py stop`, test build d7e10268 | time limit 500.0 ms; PS task 98.7, Supervisor 100.6, CM4 93.2, CM7 main loop 101.4, not a number 15.3 ms |
| T16, `a4_short.py run` (CM7 load) | regulation sample 1240 cycles mean, 1456 worst (limit 1500; before S4 1464) |
| Stacks, free words of 128 | PS task 63, Supervisor 63 (short run on the release build) |

- **F19 after the correction:** the stop of the CM7 main loop gives INTERLOCKS 0x800000, so only the interlock 23. Before: 0x4800000.
- **T16, modulator check:** it counted 1 missing and 1 surplus PWM period in 97986 checks; the three earlier runs had 0. The check reads the timer near the period boundary (count 2 to 1998), so one period moves from one check to the next (record `logs/mb_test_a4_20261229_121304.txt`). The two counts are equal, so no period is lost. This is the false underrun F1 (M11), which is now in the spec isr_order. It was seen in the profiling build; `MODULATOR_UNDERRUNS` of the release build was not read.

### 9.13 S5: the Machine task uses only states (code written 2026-12-29; board results in section 9.15)

- **T1, `test_scripts/check_machine_states.py`.** *Before* (master e050923): 4 findings: `INTERLOCKS_MASK` in `machine.c`, and the DC link, its limit and the mask in `supervisor_dc_link_ok()`. *After:* 0.
- **The rule for ON:** no interlock, the ANA board ready, no calibration, and `PS_STATE` is READY. The state ON is also accepted, because the PS task shows it for some ms after the command STANDBY.
- `supervisor_dc_link_ok()` is removed. The ANA board task includes the mask of its interlock in its own state, so a change of the mask is in force after 100 ms at most.
- **Changed behaviour:** ON is now also refused if V_PS or the DC link shows no valid input for a short time after a change of a range (ADC_INPUT_SETTLING), and in FAULT, also with the interlock of that fault disabled. A Reset clears the fault.
- **Refusal reasons:** `machine_refusal_PS` replaces the two reasons for the readings and the DC link. The control panel reads the details from `PS_STATE` and `PS_STATUS`.
- Computer tests: `panel_host_tp8`, `_t2`, `_t3` and `_p3c`: 0 failures. Clean build f47c15ef: 2 warnings CM7, 41 CM4.
- **Board test, open** (board with the ANA board): T2: ON with a DC link limit above the real value, during a calibration, and with no ANA power is refused, and the PS state and bits give the reason; ON is accepted after the cause is gone. `stop_test.py refuse` does this, without the calibration (computer test only, the PC harness) and the ANA power (S6 again). `stop_test.py range` is the waveform part of T20. Then `mt_test.py t3`, `mb_test.py mb3`, `mb4`, `mb6`, `ps_state.py real`, `control_test.py onall`, and the stacks.

### 9.14 PT12: `REGULATOR_STATE` is removed (2026-12-29; board results in section 9.15)

- **Register map:** 103 words, not 104. Each number above 3 is one lower: `INTERLOCKS` 7, `WARNINGS` 10, `V_PS_SETPOINT` 86, `PARAMS_SET` 101. `PS_STATE` (2) and `PS_STATUS` bit 0 (the loop runs) replace the register.
- **Dead code removed:** `CM4/application/source/regulator.c` and its header, a task that `main.c` did not create, with its messages and its state type. The makefile that the IDE generates for the build folder is not in git. Each checkout must generate it again, or remove the two `regulator` entries in `Release_Combined/application/source/subdir.mk` and `objects.list`.
- **Consoles:** `STATE:GENERAL` gives 4 state numbers, not 5. `STATE:GENERAL:S` and the USB page have no Regulator line.
- **Clients with fixed numbers must change:** a saved DSHub profile (import it again) and each program that does not read the header.
- **Tools:** `dsreg.py` accepts names (`w:V_PS_SETPOINT=1.0`). `fw_update.py` reads the update state from `FW:STATUS`, because an update between two firmwares can move the numbers. *Before:* it read the registers by number, so it would read the wrong ones after such an update. *After:* read against the old firmware with the new headers: correct.
- **Control panel (TP12):** the setpoint and the waveform use `V_PS_SETPOINT_MIN` to `V_PS_SETPOINT_MAX`, not the over-voltage limit. The fields take no negative value, so the panel starts at 0 V if the minimum is lower.
- **Checks:** first build b3d2d651 (replaced by 43a8627e, section 9.15): 2 warnings CM7, 39 CM4. `check_control`, `check_bit_names`, `check_notify`, `check_machine_states`, `panel_host_tp8`, `_t2`, `_t3` and `_p3c`: 0 failures. The three test patches apply. The DSHub builder compiles and gives a profile with 103 registers and 137 parameters. All numbers in the datasheet agree with the headers.

### 9.15 Board results of the final build, on a board with the ANA board (2026-12-29)

Supply 5.95 V, set 1, KP 0.1, KI 20, resistive load. **Final build 43a8627e** (clean: 2 warnings CM7, 39 CM4).

- **F20 (new, in the PT12 code): the setpoint could not be written.** `DS_REGISTERS_READ_ONLY_COUNT` was still 87. *Before* (b3d2d651): a write of `V_PS_SETPOINT` (86) gives -5. *After:* 2, and register 85 is refused with -5. The count is 86 now, and a `_Static_assert` in `registers.c` compares it with the register map. The computer tests did not find it.
- **F21 (new, in the changed `fw_update.py`):** after a rollback, port 2008 was not ready, and the tool read the registers with wrong numbers ("bank 0"). It now uses the registers only if the register map of the board agrees with the headers. Two rollbacks after it: correct. `mb_test.py`, `panel_test.py` and `watch.py` have the same check, and they refuse master.
- **Update between two register maps:** master (104 registers) to the final build (103) and back, with set 1 equal: 132 values, 0 different (`logs/fw_update_map_*`).

| Test | Result with the final build |
|---|---|
| Watchdog `watch.py` at 1.0 V | it stops the output 10 ms after a change of the setpoint |
| T5, V_PS wire open at 1.7 V | interlock 26, PS FAULT with bit 21; output at most 2.06 V in the fault (master: 4.1 V); V_PS was 0.1 V away from the setpoint 3.5 ms before the stop |
| T14, Reset with the wire open, then ON at 1.0 V | OFF, no automatic start; the ON stops with interlock 26 |
| S6, missing ANA board | pass: interlocks 16, 17, 18; commands 2 and 3 refused; `PS_STATE` 0. After the power is back: one Reset, V_PS 0.0002 V, DC link 5.954 V with the supply on |
| T2, `stop_test.py refuse` | pass: DC link below its limit: ON refused, `PS_STATE` 0, bit 9 |
| T20, `stop_test.py range` | pass: sine of 0 to 2 V in the range 0.8 to 1.2 V: V_PS 0.7988 to 1.2012 V |
| S2 to S5: `mt_test.py t1`, `t3`, `mb_test.py mb3`, `mb4`, `mb6` | pass |
| S8, `stop_test.py limits` | pass, 6 interlocks |
| S9, `ps_state.py real` | pass, 18 checks |
| T9, over-voltage time | 9.81 ms (master 9.8 ms) |
| T13, steps 1-3-1 V, sine and square of 50 to 1500 Hz | no false trip |
| N8, `control_test.py onall` with `watch.py` | 7 ways pass, V_PS stays at 1.000 V |
| S8, `stop_test.py hold 600` | pass: V_PS 0.9994 to 1.0007 V |
| T20, `setpoint_limit.py load` (user's permission, set 8) and `off` | pass: a saved setpoint of 7 V gives 6 V and warning 19 at the Load; set 1 equal at the end; set 8 holds a copy of set 1 |
| T10, `stop_test.py stop`, test build 0d068219 | time limit 500.0 ms; PS task 99.5, Supervisor 99.1, CM4 94.9, CM7 main loop 107.9 ms (interlock 23 only), not a number 6.8 ms |
| T16, `a4_short.py run`, profiling build 720fc887 | regulation sample 1233.5 cycles mean, 1446 worst (limit 1500); 0 missing and 0 surplus PWM periods in 99766 checks |
| T17, output off: ping, `p2.py`, `state_text.py help seq` (B2, P2, C1, C4) | 100 of 100; 9 and 39 checks pass; no crash record |
| S7, `ilk_test.py boots 20 ana` | 20 starts, 20 Resets, 3 ADC configurations: no interlock, no warning |
| B3, `stackrun.py` (record `logs/ps_task_final.csv`), smallest free stack | PS task 53 of 128 words (41 %), Supervisor 63 (49 %), Machine 91 (71 %), FW Update 35 (27 %); each task has at least 25 % |
| Free heap after the first client | 137432 B (master 138064 B): the PS task takes 632 B |
| After the short of the output (F22), 1 s in ON at 1.0 V | duty x `V_DC_LINK` minus V_PS 12.2 mV, as before the short (11.8 mV) |
| N5, `netstress.py 1800 1530 --usb` (`logs/n5_20261229.txt`) | 0 errors; 1 of 359 699 pings lost; smallest free heap 117728 B; 0 malloc failures; PS task 51 words (40 %), Supervisor 57 (45 %), the lowest task is IP-task with 25.4 % |

- After N5, warning 8 (ANA board I2C) was set: 1 failed transfer, bus status OK. This is the known effect of the flood (`udp_streaming` F-S2), and the Reset cleared it.
- At the end: machine OFF, supply on, master 1b04775d active in bank 2 and equal to its file, set 1 equal (132 values), final build in bank 1. Set 8 holds a copy of set 1.

- **F22 (new): a short of the output with some resistance is not detected.** The user shorted the power output in ON at 0.5 V, two times, for 2.3 s and 25 s (`logs/output_short_20261229.txt`). V_PS stayed at 0.483 to 0.513 V, because the wire and the contacts had some resistance. The loop increased the current: duty x `V_DC_LINK` minus V_PS went from 11.8 mV to at most 58 mV. `PS_STATE` stayed ON, with no interlock and no warning.
  - The lost-signal check cannot see this: the duty and V_PS agree. Only the over-current limit can, and the current input of this board is not connected (`I_PS_MEAS` is not valid).
  - The current limit of the DC link supply does not protect the output: at a duty of 9 %, 1 A at the input is about 10 A at the output.
  - This was not T6, because V_PS never went to 0 V.

### 9.16 Open tests (2026-12-29)

Decision of the user (2026-12-29): the spec is Closed. The tests below are in [misc_issues](../misc_issues/misc_issues.md) as M29 to M34. When one of them runs, the orchestrator opens this spec again.

| Item | Test | Reason | Risk if it stays open |
|---|---|---|---|
| M32 | T6: V_PS signal shorted to 0 V, or stuck at one value | computed only: stop after 1.3 to 2.4 ms. A board test needs 1 to 10 kohm in series in the V_PS wire and a short at the measurement input; the user decided not to do it now. **Do not short the power output** (F22) | low for a short: an open wire is the same case for the check, and it was tested. A value that is stuck near the setpoint is not found (R12) |
| M33 | PT18: over-voltage below minus the limit | a negative output voltage is not possible in a normal test; computed only | low now: a buck converter gives no negative voltage. Test it before a bipolar supply is used |
| M30 | ADC readings that stop in ON | the time limit of the test build needs the ADC interrupt; no safe test now | medium: the loop keeps the last duty until the stop. The last board result is the loss of the ANA power in ON (interlock_review, 2026-12-27) |
| M29 | F22: over-current protection in ON | the current input is not connected | **high: a short or an overload of the output does not stop the converter.** It needs the current sensor and its channel (`I_PS_ADC_CH`) |
| M31 | T16 with M = 1 | set 1 uses M = 2; not measured | medium for a set with M = 1: the interrupt can be longer than 1500 cycles, and a PWM period can be lost |
| M34 | T4 (V_PS wire open at 1.0 V) and T7 (DC link wire open) with the final build | they passed with an earlier build; T5 and T14 passed with the final build | low: the same check stops all of them |

Bank addresses: the flash bank that runs is always at 0x08100000 and the other one at 0x08000000, with or without SWAP_BANK. So the address does not give the bank number; `FW:STATUS` does.

(The spec session writes the before/after results, the findings and the open items here.)
