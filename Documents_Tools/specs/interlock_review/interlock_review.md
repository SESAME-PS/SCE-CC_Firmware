# Spec: review of the interlocks and the warnings (what to add, what to remove)

**Status:** draft 2026-12-24. Decisions IR1–IR10 are open. No target has started. The spec `interlock_print` is merged (`057652c`). It added the table of bit names (`interlock_text.c`) that this spec changes.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. **The first target is an analysis with no code change.** When the spec starts, the spec session checks the facts below on the latest master and completes the analysis. Then it presents the final list of interlocks and warnings, its plan and the decisions to the user, and waits for approval. The lists in section 3 are proposals, not decisions.

## 1. Problem

All facts are from the code of master 9f0f939. No fact in this section is tested on a board yet (target V0).

### 1.1 How it works today
- **Interlock:** `setInterlock()` (`supervisor.c:350`) applies `INTERLOCKS_MASK`, latches the bit and stores the first and the second interlock with their times. The Supervisor checks the limits each 10 ms (`checkInterlocks()`, `supervisor.c:273`). An interlock stops the CM7 loop in the same poll (`writeSharedData()`), and the machine goes to INTERLOCK.
- **Warning:** a bit in `WARNINGS`. It has no effect on the machine state.
- **Reset:** only the operator Reset (command 5) clears both (`supervisorResetAction()`, `supervisor.c:58`). A cause that is still present sets its bit again.
- **Start rule:** `machine_ready_to_run()` (`machine.c`) checks only that the Supervisor is ON and that no calibration runs. It does not check the ADC, the ANA board or a warning.

### 1.2 Interlocks: only 2 of the 11 bits can trip
| Bit | Name | State today |
|---|---|---|
| 0 | External | Compiled out: `PS_PINS_ASSIGNED` is 0 (`application_pins.h:36`) |
| 1 | I_PS over-current | **Checked, but it can never trip.** Nothing writes `I_PS_MEAS`: the line in `supervisor.c:434` is a comment. |
| 2 | V_PS over-voltage | Works while the loop is on. With the loop off, `V_PS_MEAS` is an old value (misc_issues M7). |
| 5, 6, 7, 8 | Gun sparks, I_GUN, Standby emission, Trig-on emission | Never set. They come from another product (an electron gun supply). |
| 9 | Resistance | Cannot trip: `PS_STATE` and `RESISTANCE` have no writer that runs (`ps.c` and the CM4 `regulator.c` tasks are not created). The default mask also disables it. |
| 11 | PS timeout | Cannot trip: only `ps.c` sets it. |
| 13 | PS fault | Compiled out, as bit 0 |
| 15 | Soft interlock | Works (command 4) |

### 1.3 Warnings: 7 of the 12 bits are in use
| Bit | Name | State today |
|---|---|---|
| 0–4 | DAC timeout, Gun sparks, Standby trigger, No trigger, dI/dt limited | Never set (other product, or a task that is not created) |
| 5, 6, 7 | Params restored, Params defaults, Params store fault | In use (`flash_store.c`) |
| 8 | ANA board I2C | In use. One bit for all causes: a short error, a missing board, a stuck bus, or only the temperature sensor (`ana_board.c:534`). |
| 9, 10, 11 | Firmware install, Crash at last run, Malloc failed | In use |

### 1.4 Faults that have no interlock or no bit
- **ANA board absent.** The board has the ADC, so the loop has no feedback without it. Today the only sign is warning bit 8, and the commands STANDBY and ON are accepted.
- **ANA board power loss while the machine is ON.** The AD7606C goes back to its reset ranges, but CM7 keeps the old scale. The new set-up waits for OFF or INTERLOCK (`ANA_I2C_STATUS` 4), and nothing forces that state. The loop can regulate on wrong values.
- **The ADC stops (no new readings).** The loop runs only from the ADC interrupt (`Regulator_OnAdcSample()`). If the readings stop while the machine is ON, no code changes the duty again, and no code detects it: `V_PS_MEAS` keeps its last value, so the over-voltage interlock does not see a change.
- **ADC set-up failed.** `ADC_CONFIG_STATUS` can be SPI error, ID mismatch or verify failed. It is only a register. The machine can go to ON.
- **A value that is not a number.** `NaN > limit` is false, so a NaN measurement does not trip a limit.
- **Temperature.** `ANA_TEMPERATURE` has no limit. `CC_TEMPERATURE` has no writer.
- **DC link voltage.** `V_DC_LINK` has no low or high limit, and it is also old while the loop is off.
- **One core stops with no crash record.** No watchdog is on. If CM4 hangs without a fault, CM7 keeps the loop on with the last setpoint, and no interlock can act. If CM7 hangs, CM4 does not see it.
- **Regulation error.** No bit shows that the output does not follow the setpoint, or that the duty stays at its limit.

### 1.5 Goal
Each condition that makes the supply unsafe, or that makes regulation impossible, gives an interlock. Each condition that needs attention, but permits safe operation, gives a warning. No bit stays that cannot occur.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | The spec has one complete list of all fault conditions of both cores. Each one has a class: interlock, warning, or register only, with the reason. |
| R2 | Each interlock and each warning in the firmware can occur, and a test proves it. Bits of the other product are removed. |
| R3 | A missing ANA board is an interlock (user direction, 2026-12-24). |
| R4 | A short I2C error that the bus recovery corrects is a warning. An I2C fault that is not corrected in a set time becomes an interlock (user direction, 2026-12-24). |
| R5 | A stopped ADC, a failed ADC set-up or a measurement that is not a number cannot leave the loop on. |
| R6 | A limit compares a present measurement, not an old one, in each machine state where the check is active. |
| R7 | The machine cannot go to STANDBY or ON while the cause of an interlock is present. |
| R8 | The firmware never clears an interlock or a warning. Only the operator Reset (command 5) clears them. A cause that is still present sets the bit again. |
| R9 | No false interlock in normal work: boot, Reset, ADC configure, calibration, firmware update, N5. |
| R10 | The names are the same in the firmware, the CLI, DSHub and the datasheet. A stored `INTERLOCKS_MASK` of an earlier firmware does not disable a new interlock without a sign to the operator. |

## 3. Decisions (open: the session presents them with its analysis)

### 3.1 Proposed rule for the class (IR1)
1. Can the output be unsafe, or is regulation impossible? → **Interlock.**
2. Is the operation safe, but does the operator need to act or know? → **Warning.**
3. Does a warning continue past its time limit, and does it then agree with rule 1? → **The warning becomes an interlock.**
4. Is it only information? → **Register only.**

### 3.2 Proposed list
| Condition | Today | Proposal |
|---|---|---|
| ANA board absent (the expander does not answer for the time of IR2) | warning 8 | **Interlock (new)** |
| I2C bus stuck after the recoveries, for the time of IR2 | warning 8 | **Interlock (new, or the same bit)** |
| I2C error that the recovery corrects | warning 8 | Warning |
| Only the TMP117 temperature sensor does not answer | warning 8 | Warning (its own bit, IR3) |
| ANA board power came back, ADC set-up pending | warning 8 | **Interlock:** the ranges are wrong, and INTERLOCK also lets the set-up run |
| ADC readings stop | none | **Interlock (new);** CM7 also stops its outputs (IR4) |
| ADC set-up failed | register | **Interlock (new)** |
| Measurement is not a number | none | **Interlock (new)** |
| Over-voltage V_PS | interlock 2 | Keep, and correct the old value (IR5) |
| Over-current I_PS | interlock 1, dead | Keep, and make it work, when the current channel is known (IR6) |
| DC link out of its limits | none | Decision IR7 |
| ANA board temperature high | none | Decision IR7 |
| CM4 or CM7 stops with no crash record | none | Decision IR8 |
| Running on default parameters; no usable parameter set | warning 6 | Decision IR9 |
| Parameter store fault, parameters restored, firmware install, malloc failed | warnings | Keep |
| Crash at the last run | warning 10 | Keep (the machine starts in OFF) |
| Soft interlock | interlock 15 | Keep |
| External, PS fault | compiled out | Keep reserved, until the CC board pins are assigned |
| Resistance, PS timeout | cannot trip | Remove, or reserve them with the PS task (IR10) |
| Gun sparks, I_GUN, Standby emission, Trig-on emission | never set | **Remove** |
| DAC timeout, Gun sparks, Standby trigger, No trigger, dI/dt limited (warnings) | never set | **Remove** |

### 3.3 Decisions
| ID | Subject | Options |
|---|---|---|
| IR1 | Rule for the class | (a) **The rule of 3.1** (recommended). (b) Another rule of the user. |
| IR2 | Time until an I2C fault becomes an interlock | (a) **A fixed time of 3 s, which gives about 3 recoveries at the rate of one each second** (recommended start value; V0 measures the real errors first). (b) A parameter. (c) At once. In ON, a shorter time can be necessary, because the ADC is on the same board. |
| IR3 | Bits for the ANA board | (a) **One interlock "ANA board" and two warnings "ANA board I2C" and "ANA temperature sensor"; `ANA_I2C_STATUS` gives the detail** (recommended). (b) One interlock bit for each cause. |
| IR4 | Who detects a stopped ADC | (a) **CM7 turns the outputs off by itself after some missed readings and reports it; CM4 also checks that `live_count` moves, and sets the interlock** (recommended: CM7 is fast, and CM4 is a second check). (b) CM4 only: up to about 10–20 ms with a fixed duty. |
| IR5 | Old measurements (misc_issues M7) | (a) **CM7 publishes `V_PS_MEAS` and `V_DC_LINK` also with the loop off; M7 moves into this spec** (recommended: safety). (b) M7 stays separate. |
| IR6 | Over-current interlock | (a) **Connect the current measurement now, if the hardware has a current channel** (the user gives the channel and the scale). (b) Remove the bit and its limit until the hardware has it, so that the operator does not trust it. |
| IR7 | New limits: DC link low and high, ANA board temperature | (a) **Warnings with limits in parameters; interlock only at a second, higher limit** (recommended). (b) Interlock only. (c) Not in this spec. The user gives the values. |
| IR8 | A core that stops | (a) **A heartbeat in the shared data: CM7 turns the outputs off if CM4 stops, and CM4 sets an interlock if CM7 stops** (recommended). (b) The hardware watchdog (IWDG) also. (c) A separate spec. |
| IR9 | Default parameters at the boot | (a) **Interlock, until the operator loads a set or accepts with a Reset** (safe: the limits and the gains can be wrong for the hardware). (b) Warning, as today. A new board always starts with defaults. |
| IR10 | Old bits and the mask | (a) **Remove the dead bits, but keep the numbers of the bits that stay; new bits get free numbers above 15, so no old number gets a new meaning** (recommended). (b) A new order for all bits. For both: can `INTERLOCKS_MASK` disable each interlock, or are the ANA board and ADC interlocks always active? Tests on a board without the ANA board need a way to disable them. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Board without the ANA board: boot, then commands 2 and 3 | the machine goes to STANDBY and ON with only warning 8 | INTERLOCK "ANA board" from the boot; 2 and 3 are refused; a Reset gives the interlock again |
| T2 | Disconnect the ANA board in ON, with a current-limited supply | the machine stays in ON | the outputs are off in the time of IR4, and INTERLOCK |
| T3 | Remove and return the ANA board power in ON | ON continues, `ANA_I2C_STATUS` 4 | INTERLOCK; the ADC set-up runs; the Reset works after it |
| T4 | One short I2C fault (SDA low for less than the time of IR2), then a long one | both give only warning 8 | the short one: warning only. The long one: warning, then the interlock at the time of IR2 |
| T5 | Stop the ADC readings (test build) in ON | the duty stays and no bit is set | the outputs are off in the time of IR4, and the interlock |
| T6 | ADC set-up failure (test build: wrong chip ID) | ON is accepted | interlock; ON is refused |
| T7 | Loop off: put a voltage above the limit on the V_PS channel; NaN by a test build | no interlock | the interlock in 20 ms |
| T8 | Over-current: a limit below the measured current (IR6 a) | no interlock | interlock 1 |
| T9 | CM4 stopped, then CM7 stopped (test build) in ON (IR8) | the loop continues, or no bit | the outputs are off, and the interlock or a crash record |
| T10 | A stored parameter set of the present master: `INTERLOCKS_MASK` after the update | — | the new interlocks are active, or the operator sees that they are disabled |
| T11 | Each interlock and warning that stays: cause it once, on a board or with a test build | the dead bits cannot occur | each bit occurs, with the correct first and second interlock, and the Reset clears it |
| T12 | No false trip: 20 boots, 20 Resets, ADC configure, calibration, firmware update, N5 for 30 minutes | — | no interlock and no new warning |
| T13 | REGRESSION Base, S1–S5, A4, A5; the name table check of `interlock_print` | — | pass; the names agree |

T2–T8 need a board with the ANA board. T1 needs a board without it.

## 5. Targets

- [ ] **V0 – Analysis (no code change).** Check the facts of section 1 on the latest master. List all fault conditions of both cores (each error status, each time-out, each limit). Measure the I2C errors in N5 (`ANA_I2C_ERRORS`, `ANA_I2C_RECOVERIES`; misc_issues M5 and M6), so that IR2 has a measured basis. Run the "before" part of the tests that need no new code.
- [ ] **V1 – Decisions** IR1–IR10 and the final list, with the user.
- [ ] **V2 – ANA board and I2C:** the interlock, the time limit, the start rule. *Accept:* T1–T4.
- [ ] **V3 – ADC and measurements:** stopped ADC, failed set-up, NaN, old values, over-current. *Accept:* T5–T8.
- [ ] **V4 – New limits and the heartbeat** (IR7, IR8, IR9), as decided. *Accept:* T9.
- [ ] **V5 – Remove the dead bits** and their names. *Accept:* T10, T11.
- [ ] **V6 – Records.** *Accept:* T12, T13.

## 6. Files

`Common/header/apptypes.h`, `Common/header/shared_data.h`, `CM4/application/source/supervisor.c`, `machine.c`, `ana_board.c`, `parameters.c`, `registers.c`, the name table of `interlock_print`, `CM7/application/source/ADC.c`, `regulator.c`, `Documents_Tools/dshub/sce2_profile.rs`, the register and parameter headers if IR7 adds limits, a test script in `Documents_Tools/test_scripts/`, the tracker, `FEATURES.md`, the datasheet, `REGRESSION.md`.

**Notes for the plan:**
- `setInterlock()` changes `INTERLOCKS` with no lock. Today only the Supervisor task calls it. Keep one writer: another task gives its state, and the Supervisor sets the bit.
- No wait and no lock in the interlock path before the loop stops (rtc_timestamps F5).
- A new parameter changes the stored parameter layout. Check how old sets load.

**Other specs:** `interlock_print` (the name table; must be merged first), `ps_commands` (the state commands show why a state is refused), misc_issues M5, M6 and M7, `Pending/i2c_bus_recovery` (its remaining test R8 in a running state is T3 here), `Pending/machine_task`.

## 7. Results

(The spec session writes the analysis, the before/after results, the findings and the open items here.)
