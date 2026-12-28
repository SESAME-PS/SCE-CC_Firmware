# Spec: the PS task – state and safety of the power supply and the regulation

**Status:** draft 2026-12-28 (user request of the same day). The decisions PT1–PT16 are open. No target has started. **Safety.** This spec replaces [vps_signal_loss](../vps_signal_loss/vps_signal_loss.md): the detection of a lost V_PS signal is a part of it.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**CAUTION: until target S3 is finished, make sure that the V_PS wire is secure before you go to ON.** If the signal is lost, the firmware can give almost the full supply voltage at the output, with no interlock.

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
- Records: section 7.12 of [interlock_review](../Pending/interlock_review/interlock_review.md) and its `logs/pending_ana_lost_*`.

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

- [ ] **S0 – Confirm and plan. No firmware change.** Check the facts. Use the simulation results of F7 and F10; a board has not confirmed them. Present the plan and PT1–PT16 to the user.
- [ ] **S1 – Measure on master:** T5 to T10 "before", T18, the normal difference of PT5, and the time of each interlock. Propose the limits. *Accept:* the user approves the limits.
- [ ] **S2 – The PS task with its states.** It judges and reports, but it does not stop anything yet; the Supervisor protects as before. *Accept:* T3, T12 (state only), T13 (states).
- [ ] **S3 – The lost signal and the quick stop** (PT3, PT5, PT8, PT13). *Accept:* T4, T5, T6, T7, T8, T14, T19.
- [ ] **S3b – The setpoint limit** (PT14–PT16). It needs no other target, so it can come first. *Accept:* T20.
- [ ] **S4 – Move the present checks and the link to CM7** (PT2, PT9, PT10, PT11). In this step, the old and the new check run together first; remove the old one only after T9 passes. *Accept:* T9, T10, T11.
- [ ] **S5 – The Machine task uses only states.** Remove `supervisor_dc_link_ok()`. *Accept:* T1, T2; measure the stacks again.
- [ ] **S6 – Records:** tracker, `FEATURES.md`, the datasheet (states, status bits, interlocks, procedures), `REGRESSION.md`, the DSHub profile builder, the heap diagram, the memory map, IR13 in interlock_review. *Accept:* T13, T15, T16, T17.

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

(The spec session writes the before/after results, the findings and the open items here.)
