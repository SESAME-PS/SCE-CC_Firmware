# Spec: review of the interlocks and the warnings (what to add, what to remove)

**Status:** Done (decision of the user, 2026-12-29). V0 to V6 are implemented and merged (`903b73b`, 2026-12-25). The tests with the ANA board ran on 2026-12-27 and 2026-12-29 (sections 7.12 and 7.13). Decisions IR1–IR14 are in section 3.4. Section 7.11 shows where the items that this spec does not solve continue. The spec `interlock_print` is merged (`057652c`). It added the table of bit names (`interlock_text.c`) that this spec changes.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. **The first target is an analysis with no code change.** When the spec starts, the spec session checks the facts below on the latest master and completes the analysis. Then it presents the final list of interlocks and warnings, its plan and the decisions to the user, and waits for approval. The lists in section 3 are proposals, not decisions.

## 1. Problem

All facts are from the code of master 9f0f939. V0 checked them on master 04c6792: section 7.1 has the corrections, and section 7.4 has the test results.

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

### 3.4 Decisions of the user (2026-12-24)
The user accepted all recommendations, with two changes: the current channel is selectable, and the limits are parameters.

| ID | Decision |
|---|---|
| IR1 | (a) The rule of 3.1. |
| IR2 | (a) 3 s as the start value. The measurement in N5 stays open (no ANA board). |
| IR3 | (a) One interlock "ANA board", two warnings "ANA board I2C" and "ANA temperature sensor". |
| IR4 | (a) CM7 turns its outputs off by itself; CM4 sets the interlock. ON is refused with no readings. |
| IR5 | (a) `V_PS_MEAS` and `V_DC_LINK` in all states. The checks ignore them during a calibration and while `ADC_INPUT_SETTLING` is set. misc_issues M7 moves into this spec. |
| IR6 | **Changed by the user:** the operator selects the current channel. The firmware does not check the selection, the same as for the voltage channels: the user makes sure that the channel is correct (user, second decision of 2026-12-24). |
| IR7 | **Changed by the user:** limits in parameters, in this spec. |
| IR8 | (a) A heartbeat in both directions. CM4 also turns the outputs off directly if CM7 does not obey (N3). |
| IR9 | (a) Interlock at the boot with default parameters. One Reset accepts the defaults. |
| IR10 | (a) Remove the dead bits, new bits above 15. External and PS fault stay reserved. |
| IR11 | `INTERLOCKS_MASK` can disable each interlock. A new warning shows that an interlock is disabled. |
| IR12 | The SD logger task gets a lower priority than the Supervisor (N4). |
| IR13 | A lost V_PS signal and the regulation error stay open until a supply with a safe load is available. |
| IR14 | ADC settings not valid: interlock. PWM or ADC timing refused: warning. Clock monitor and brown-out: a separate spec. |

**Stored sets, common layout with the spec parameter_set_names (2026-12-24):** the branch `params/set-names` makes the loader accept a shorter set of the same layout version. Rules for V4 and V5:
1. `PARAMETERS_LAYOUT_VERSION` stays 1. All new parameters go at the end of `ds_parameters_t`, after word 124.
2. Do not remove, move or retype a parameter. The limits of removed bits (`RESISTANCE_*_INTERLOCK_VAL`) stay as reserved.
3. An old set gets the values of `dsInitializeParameters()` for the new parameters. Give each one a safe default there.
4. Merge order: `params/set-names` first, then V4. If not, all stored sets read as empty, and IR9 gives an interlock.
5. **Caution:** a set that the V4 build saved reads as empty after a rollback to an earlier build. The board then starts on the defaults, also the default IP address. Tell the user before the first Save with the V4 build.
6. Parameters that exist keep their stored values. `I_PS_ADC_CH` is 0 in old sets. Channel 0 is the DC link, so `I_PS_MEAS` then shows the DC link: the user selects the correct channel. Do not use interlock bit 9 again: the stored masks disable it.
7. New float parameters go into the finite check of `value_check.c`.

**Default limits for V4 (2026-12-24):**
| Limit | Warning | Interlock | Source |
|---|---|---|---|
| DC link high | 6.5 V | 7 V | 7 V: the user. Warning: proposal, 0.5 V before the interlock |
| DC link low (only in ON) | 5.5 V | 5 V | 5 V: the user. Warning: proposal, 0.5 V before the interlock |
| ANA board temperature | 60 °C | 70 °C | Start values. The user measured about 43 °C in use and asked for values from it: 17 °C and 27 °C above it |

**Confirmed (user, 2026-12-24):** the normal DC link voltage is about 6 V, so the limits stay as in the table. The comments in `regulator.c` that name a 5 V DC link are old: V4 corrects them.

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

- [x] **V0 – Analysis (no code change).** *Part A finished 2026-12-24 (section 7); Part B needs the ANA board.* Check the facts of section 1 on the latest master. List all fault conditions of both cores (each error status, each time-out, each limit). Measure the I2C errors in N5 (`ANA_I2C_ERRORS`, `ANA_I2C_RECOVERIES`; misc_issues M5 and M6), so that IR2 has a measured basis. Run the "before" part of the tests that need no new code. *Part B finished 2026-12-27 (section 7.12).*
- [x] **V1 – Decisions** IR1–IR14 and the final list, with the user (2026-12-24, section 3.4).
- [x] **V2 – ANA board and I2C:** the interlock, the time limit, the start rule. *Accept:* T1–T4. *T1 passes 2026-12-24 (section 7.5); T2–T4 are open: they need the ANA board.* *T2–T4 pass 2026-12-27 (section 7.12).*
- [x] **V3 – ADC and measurements:** stopped ADC, failed set-up, NaN, old values, over-current. *Accept:* T5–T8. *T5, T6 and T7 pass 2026-12-24 with simulated readings or without the ANA board (section 7.6); T8 and the tests with real signals are open: they need the ANA board.* *T8 and the tests with real signals pass 2026-12-27 (section 7.12); a real NaN signal is not possible.*
- [x] **V4 – New limits and the heartbeat** (IR7, IR8, IR9), as decided. *Accept:* T9. *T9 passes 2026-12-25 with simulated readings (sections 7.9 and 7.10). Open: the limits with real signals.* *Limits with real signals pass 2026-12-27 (section 7.12).*
- [x] **V5 – Remove the dead bits** and their names. *Accept:* T10, T11. *T10 passes 2026-12-25; T11 passes for all bits but warning 12, which needs the ANA board (section 7.10).* *Warning 12 seen 2026-12-27 (section 7.12).*
- [x] **V6 – Records.** *Accept:* T12, T13. *Pass 2026-12-25 without the ANA board (section 7.10); the ADC configuration, the calibration, A4 worst case and A5 with real readings are open.* *The remaining checks ran 2026-12-27 and 2026-12-29 (sections 7.12 and 7.13). B3 is below its stack limit: misc_issues M3 and M4.*

## 6. Files

`Common/header/apptypes.h`, `Common/header/shared_data.h`, `CM4/application/source/supervisor.c`, `machine.c`, `ana_board.c`, `parameters.c`, `registers.c`, the name table of `interlock_print`, `CM7/application/source/ADC.c`, `regulator.c`, `Documents_Tools/dshub/sce2_profile.rs`, the register and parameter headers if IR7 adds limits, a test script in `Documents_Tools/test_scripts/`, the tracker, `FEATURES.md`, the datasheet, `REGRESSION.md`.

**Notes for the plan:**
- `setInterlock()` changes `INTERLOCKS` with no lock. Today only the Supervisor task calls it. Keep one writer: another task gives its state, and the Supervisor sets the bit.
- No wait and no lock in the interlock path before the loop stops (rtc_timestamps F5).
- A new parameter changes the stored parameter layout. Check how old sets load.

**Other specs:** `interlock_print` (the name table; must be merged first), `ps_commands` (the state commands show why a state is refused), misc_issues M5, M6 and M7, `Done/i2c_bus_recovery` (its remaining test R8 in a running state is T3 here), `Done/machine_task`.

## 7. Results

### 7.1 V0: check of section 1 on master 04c6792 (code)
Section 1 is correct, with these corrections:
1. **NaN:** no path was found that makes `V_PS_MEAS` a NaN. The ADC counts are integers, the filter constants are fixed, and `value_check.c` refuses a gain or an offset that is not finite. A check stays a cheap protection (R5).
2. **I_PS over-current:** the check runs, but `I_PS_MEAS` stays 0. The default `I_PS_ADC_CH` is 0, and CM7 uses ADC0 for the DC link. The line in the comment (`supervisor.c:434`) would compare the wrong signal.
3. **Regulation error:** section 1.4 names it, but the list in 3.2 does not contain it. Section 7.3 adds it.
4. **T5 and T6 "before":** they need no test build. A board without the ANA board has no readings and an ID mismatch.

### 7.2 Findings (from the code; the test column gives the state)
| ID | Finding | Test |
|---|---|---|
| N1 | ON with no ADC readings turns the outputs on at the minimum duty (5 %), with no regulation: `Regulator_Enable()` does not check for readings. | **Confirmed** (Part A step 2) |
| N2 | After an over-voltage trip in ON, the old high `V_PS_MEAS` stays, because the loop is off. It can set the bit again after each Reset, until a reboot. | Part B, open (ANA board) |
| N3 | Only the CM7 main loop reads `regulator_enable`. If it hangs, the ADC interrupt continues to regulate, and no interlock can stop the outputs. | **Confirmed for a halted CM7** (Part A step 4). A hang of the main loop alone, with the interrupts alive, needs a test build: open |
| N4 | The SD logger task has priority 12, the Supervisor 7. The SD driver waits in a busy loop, up to 30 s for each wait (`sd_diskio.c`), and the task tries again without end. An SD card fault can stop the Supervisor while the loop stays on. | Moved to [sd_logger](../../sd_logger/sd_logger.md) (RS4) by the user on 2026-12-28 |
| N5 | A lost V_PS signal reads about 0 V. The loop then drives the duty to its 95 % limit, and the over-voltage interlock does not see it. | Open: needs a supply with a safe load |
| N6 | After an ANA board power loss, the result of the new ADC set-up is not used (`(void)apply()` in `adc_cal.c`). If it fails, `ANA_I2C_STATUS` shows OK; only `ADC_CONFIG_STATUS` shows the fault. | Open: ANA board |

**Notes for the decisions:**
- IR2: the ADC does not use I2C, and the expander keeps its outputs during an I2C fault. If IR4 detects a lost board, 3 s for the I2C fault is not a risk for the regulation.
- IR5: with `V_PS_MEAS` published in OFF, a calibration puts 0 V or 2.5 V on all channels. The limit check must ignore the channel during a calibration and while `ADC_INPUT_SETTLING` is set (R9).
- IR7: a new parameter changes the stored layout. All stored sets are then ignored, and the board starts on defaults, also the IP address. With IR9 (a), this gives an interlock after the update.
- IR10: the default `INTERLOCKS_MASK` has bits 16–31 set, so new bits above 15 are active in a set with the default mask. The DSHub interlock matrix shows 16 bits and must become wider.

### 7.3 All fault conditions, with the proposed class (decision in V1)
| Condition | Today | Proposal |
|---|---|---|
| ANA board absent, or I2C fault with no recovery | warning 8 | Interlock (user direction) |
| Short I2C error; temperature sensor only | warning 8 | Warning, separate bits |
| ANA board power came back, set-up pending | warning 8 | Interlock |
| ADC readings stop (also SPI, DMA or CONVST faults) | none | Interlock; CM7 stops its outputs |
| ADC set-up failed: SPI, ID, verify | register | Interlock |
| ADC settings not valid, defaults in use | register | Decision |
| V_PS over-voltage | interlock 2 | Keep; correct the old value |
| I_PS over-current | cannot trip | IR6 |
| Measurement not finite | none | Interlock |
| Output does not follow the setpoint; duty at its limit | none | Warning, then interlock after a time |
| DC link low or high; ANA board temperature high | none | IR7 |
| CM4 or its Supervisor stops; the CM7 main loop stops | none | Interlock and outputs off (IR8) |
| Crash of a core | outputs off, warning 10 | Keep |
| Default parameters | warning 6 | IR9 |
| Parameters restored or store fault; firmware install; malloc | warnings 5, 7, 9, 11 | Keep |
| PWM/ADC timing parameters refused, defaults in use | not reported | Warning |
| `MODULATOR_UNDERRUNS`; ADC chip diagnostics | register | Register only |
| ADC store drops; RTC; calibration result; network link; SD error | register, console or log | Register only |
| HSE clock stops; supply brown-out | none | Decision: no clock monitor is on |
| Soft interlock | interlock 15 | Keep |
| External, PS fault | compiled out | Reserve |
| Resistance, PS timeout | cannot trip | IR10 |
| Interlocks 5–8 and warnings 0–4 | never set | Remove |

### 7.4 V0 "before" tests (build 71b86c7a, a board without the ANA board, no SD card)
| Test | Result | Record |
|---|---|---|
| Part A step 1: state in OFF | Machine OFF, only warning 8. `ADC_CONFIG_STATUS` 3 (ID mismatch), `ANA_I2C_STATUS` 1. `live_count` 0 after 6 129 s: no readings, and no false ones. `ANA_I2C_ERRORS` 11 641 (about 1.9 each second), 0 recoveries. | `logs/a1_state.txt` |
| Part A step 3: limits 1 below the measured value, in OFF | Both measurements are 0. Interlocks 2 and 1 trip, `FIRST_INTERLOCK` is correct, INTERLOCK, and the Reset gives OFF. Limits written back and read back (6.0 V, 8.5 A). **The interlock path works; only the measurements are dead or old.** | `logs/mb_test_lim_20261224_185119.txt` |
| T1, T5, T6, N1 (Part A step 2): commands 2 and 3 with no ANA board, nothing connected to the outputs (user) | **Problem confirmed.** STANDBY and ON are accepted with only warning 8, `ADC_CONFIG_STATUS` 3 and `live_count` 0. In ON, `OENR` 0x08 → 0x0B: both outputs switch at 103/2000 counts = 5.15 % duty with no regulation, and `PWM_DUTY` shows 0. Command 1 gives `OENR` 0x08. The soft interlock works. The one FAIL of `mt_test.py t3` is correct: the missing board sets warning 8 again after the Reset. | `logs/a2_on_without_ana.txt`, `logs/mt_test_t3_tcp_20261224_185236.txt` |
| T9, first half (Part A step 4): CM4 halted for 4 s in ON (J-Link) | **Problem confirmed.** `OENR` stays 0x0B and `regulator_enable` stays 1 for the whole time; the CM7 heartbeat LED continues. After the release, the machine is in ON with no new bit. | `logs/a4_core_halted.txt` |
| T9, second half, N3: CM7 halted in ON, then the soft interlock (4) | **Problem confirmed.** The machine shows INTERLOCK and `regulator_enable` is 0, but `OENR` stays 0x0B: the outputs stay on until CM7 runs again. Only `REGULATOR_STATE` 3 shows it. | `logs/a4_core_halted.txt` |
| Part B (IR2 in N5, N2, T2–T4, T7) | Open: no board with the ANA board is available (user, 2026-12-24) | — |

**Open items of V0:** Part B (ANA board), N4 (SD card), N5 (supply with a safe load), N6 (ANA board), T8 (current channel), N3 with only the main loop stopped (test build).

### 7.5 V2: ANA board and I2C
- **Interlock 16 "ANA board":** the expander does not answer, or the bus is stuck, for 3 s (`ANA_FAULT_INTERLOCK_MS`); or the board lost its power (at once, until its ADC setup is requested). The expander is checked once a second, so the time from the loss is at most about 4 s. The faster detection is IR4 (V3).
- **Warnings:** bit 8 for the I2C, the new bit 12 "ANA temp sensor" when only the TMP117 does not answer.
- **Start rule:** STANDBY and ON are refused at once while the board has a fault, not only after 3 s. If `INTERLOCKS_MASK` disables bit 16, the start is permitted.
- One writer stays: the ANA board task gives its state, and only the Supervisor sets the interlock, with no wait and no lock.
- Build fa7ab697: CM7 2, CM4 41 warnings (same as master). `check_bit_names.py` PASS, `check_notify.py` 0.

| Test | Before | After |
|---|---|---|
| T1 | STANDBY and ON accepted with only warning 8 (section 7.4) | **Pass**, 9/9: INTERLOCK with bit 16, `FIRST_INTERLOCK` "ANA board"; 2 and 3 refused; a Reset gives it again; with the mask bit off, OFF and STANDBY are possible. `logs/mb_test_ana_20261224_211146.txt`, `logs/v2_t1_boot.txt` |
| T2, T3, T4 | Open: needs the ANA board | Open: needs the ANA board |

### 7.6 V3: ADC and measurements
- **Stopped readings, CM7:** the 1 kHz tick interrupt checks `live_count`. No new reading for about 3–4 ms (4 sample periods at a low ADC rate) stops the loop and turns the outputs off with one register write. This also works while the CM7 main loop is blocked. The loop does not start again until CM4 takes the request back.
- **Stopped readings, CM4:** the Supervisor checks `live_count` in all states: 50 ms, or 1 s at the boot and while CM7 programs the chip. Interlock 17 "ADC readings stopped".
- **Start rule:** ON is refused with no readings, also when the mask disables the interlocks. CM7 refuses it too (N1).
- **Interlock 18 "ADC setup":** setup failed, settings not valid (IR14), or a failed setup after an ANA board power loss (N6).
- **Interlock 19 "Measurement invalid":** `V_PS_MEAS`, `V_DC_LINK` or `I_PS_MEAS` not finite.
- **Live measurements (IR5, N2):** CM7 publishes `V_PS_MEAS` and `V_DC_LINK` with the loop off too. The V_PS and I_PS checks ignore a channel during a calibration or while it settles, but never in ON.
- **Over-current (IR6):** `I_PS_ADC_CH` selects the channel. The builds of V3 used 0 as "no channel"; V5 removed this rule (section 7.7). The limit applies in both directions. New finding: `init_ADC()` was never called, so the old scale was 0; the scale now comes from `I_PS_MAX` directly.
- **Warning 13 "Timing refused":** CM7 replaced a PWM or ADC timing parameter by its default.
- **Limit of the detection:** `ADC_BUSY` has no pull resistor. Noise on it without the ANA board could look like readings. V0 found 0 in 6129 s. The "ANA board" interlock is the backup.
- Build 12cace78: CM7 2, CM4 41 warnings (same as master). Test build with `ILK_TEST` 1 (simulated readings, for T5 and T7 on a board without the ANA board); the switch is 0 in the source.

Tests of V3, 2026-12-24, on a board without the ANA board and with nothing connected to the outputs (user). T5 and T7 use the test build ea2fa6e0; the others use the release build 12cace78. "Before" is section 7.4, or the code where no test ran.

| Test | Before | After |
|---|---|---|
| T1 again, T6 (setup failed: ID mismatch) | ON accepted | **Pass**, 10/10: interlocks 16, 17 and 18; ON refused with no readings also with the mask bits off. `logs/mb_test_ana_20261224_211220.txt` |
| T5: readings stopped in ON | V0: ON with no readings, 5.15 % duty. A stop during ON: confirmed on 2026-12-25 (section 7.9) | **Pass:** 10 ms after the stop, `OENR` 0x0B → 0x08; interlock 17; the loop stays off when the readings return |
| T7: 8 V on V_PS in OFF, and in ON | Confirmed on 2026-12-25 (section 7.9): no interlock in OFF | **Pass:** interlock 2 in both states, outputs off |
| N2: Reset after the voltage is gone | Confirmed on 2026-12-25 (section 7.9): the Reset does not work | **Pass** after a trip in OFF and in ON |
| T7: not a number | By code: no check | **Pass:** interlock 19 |
| IR5: V_PS live in OFF | misc_issues M7 | **Pass:** 1.000 V shown for 1 V simulated |
| IR6: limit −1 A | Trips on a value of 0 with no sensor | **Pass:** no trip with channel 0 (the rule of V3, removed in V5); interlock 1 with channel 2 selected |

Records of T5, T7, N2 and IR5: `logs/mb_test_ilk_20261224_211309.txt`. Limits: `logs/v3_no_output.txt`. Board before and after: `logs/v23_a_before.txt`, `logs/v23_z_after.txt` (no new crash record, 125 parameters equal, no Save).

**Open items of V2 and V3:**
- With the ANA board: T2, T3, T4, T8, T5 and T7 with real signals, the false-trip test during a calibration and an ADC configure (T12).
- The stop of the outputs with the CM7 main loop blocked: with V4 (test build).
- "Before" of T5, T7 and N2 on master: needs a master build with simulated readings. To do in the V4 rig slot.
- Warning 13 "Timing refused" and `ADC setup` after a power loss (N6) not caused yet (T11).

### 7.7 V5: dead bits and the "disabled" warning
- **Removed:** interlocks 5, 6, 7, 8 (gun and emission), 9 (Resistance), 11 (PS timeout); warnings 0–4. Their numbers are not used again. External (0) and PS fault (13) stay reserved. The PS task, which is not created, now sets PS fault for a time-out.
- **Stay as reserved parameters:** `RESISTANCE_HIGH_INTERLOCK_VAL` and `RESISTANCE_LOW_INTERLOCK_VAL` (common parameter layout, section 3.4). The default `INTERLOCKS_MASK` is now 0xFFFFFFFF; stored sets keep bit 9 off, with no effect.
- **Warning 14 "Interlock disabled" (IR11):** set while the mask disables an interlock that the firmware checks. `STATE:GENERAL:S` names it in the line "Disabled".
- **Current channel (user, 2026-12-24):** no special check. `I_PS_MEAS` always comes from `I_PS_ADC_CH`, and the current limit is always active, the same as for the voltage channels. The rule "0 = no current channel", its text line and its part of warning 14 are removed. With the default channel 0, `I_PS_MEAS` shows the DC link: 6 V gives 4.8 A with `I_PS_MAX` 8.
- **Finding, corrected:** 10 V at the input is `I_PS_MAX` (8 A by default). The old default limit of 8.5 A is 10.6 V, but the ±10 V range ends at 10 V, so the over-current interlock could not trip. The new default is 7.5 A, which is 9.4 V (user, 2026-12-24). Stored sets keep 8.5 A until the user changes them and does a Save. **Open:** a trip above 7.5 A with a real signal (T8, ANA board).
- Build 20a6e0a7: CM7 2, CM4 41 warnings (same as master). `check_bit_names.py`: 9 interlocks, 10 warnings, PASS. The DSHub profile is generated again with V4 (section 7.9).
- **Tests, 2026-12-25, release build 5e3c9c89, no ANA board:** `mb_test.py ana` 10/10 (`logs/mb_test_ana_20261225_002042.txt`). `mb_test.py lim` 6/6: the current limit now trips also with channel 0 (`logs/mb_test_lim_20261225_002050.txt`). Warning 14: 0 after a Reset with the mask 0xFFFFFDFF, 1 with the bits 16–18 off, 0 again after the mask is back and a Reset. The line "Disabled" names the three interlocks (`logs/v5_no_output.txt`).
- `state_text.py` (REGRESSION C4) and warning 13 (T11): pass, section 7.10.

### 7.8 One function publishes the values of the regulator (user, 2026-12-24)
- `Regulator_OnAdcSample()` and `Regulator_Update()` both published vin and vout. Now `Regulator_ValuesUpdate()` publishes all values. It runs after `Regulator_Update()`, for each ADC sample.
- **Each sample:** `SHARED.vin_measured` and `SHARED.vout_measured` (before: each M-th sample). **Only on a regulation sample:** the loop values and the ADC store row terms.
- `Regulator_OnAdcSample()` still reads vin and vout one time, before the loop, because the loop needs them.
- The next setpoint is now calculated after `Regulator_ValuesUpdate()`, so the published reference stays the one of the same iteration.
- Build 5e3c9c89: CM7 2 warnings (same as master); no CM4 source changed.
- **T5, T7, N2, IR5 again, 2026-12-25, test build d73a15a4:** 11/11 pass, nothing connected to the outputs (user). `logs/mb_test_ilk_20261225_002232.txt`
- **Time of the ADC sample path in ON** (`ilk_prof.py`, 10 s, simulated readings at 1 kHz; the two builds are different only in this function):

| Site | Old, cycles | New, cycles |
|---|---|---|
| Complete sample | 668.3 | 684.8 (+16.5, 34 ns) |
| `Regulator_Update` (each 4th sample) | 246.0 | 138.2 (the publication is no longer in it) |

Records: `logs/mb_test_prof_20261225_002518.txt` (old), `logs/mb_test_prof_20261225_002544.txt` (new). Three earlier runs are deleted: in two the cycle counter was stopped (the J-Link clears `TRCENA` when it disconnects), one had an incorrect check. The complete time with the real ADC interrupt is open: it needs the ANA board.

Board before and after: `logs/v5_a_before.txt`, `logs/v5_z_after.txt` (no new crash record, 125 parameters equal, no Save). Each flash was compared with its hex file.

### 7.9 V4: limits, heartbeat, default parameters
Rebased onto master 732944f (parameter_set_names is in it) on 2026-12-25. All tests of sections 7.5 to 7.8 ran before the rebase. The rebased branch without V4 is build 0084d604.

- **Seven new parameters** at the end of the layout, words 125 to 131; `PARAMETERS_LAYOUT_VERSION` stays 1. A stored set of 125 words loads with the defaults of section 3.4 for the new words, so the new limits work at once. A limit of 0 is off. `ANA_FAULT_TIME` accepts 0.5 s to 60 s.
- **DC link:** interlocks 20 (low) and 21 (high), warnings 15 and 16. The low limit works only in ON, and ON is refused below it.
- **ANA board temperature:** interlock 22, warning 17. No interlock without a sensor value: that fault has warning 12.
- **CM4 stops (IR8):** the CM7 tick interrupt sees no `cm4_heartbeat` for 100 ms, stops the loop and turns the outputs off. Interlock 24 when CM4 runs again.
- **CM7 stops (IR8):** the Supervisor sees no `cm7_heartbeat` for 100 ms (interlock 23), or the outputs stay on 50 ms after the stop command. It then turns the outputs off directly (HRTIM `ODISR`). The mask does not disable this stop. With interlock 23 disabled, the loop stays off until the machine leaves ON.
- **Default parameters (IR9):** interlock 25 one time at the start. One Reset accepts them.
- **SD logger (IR12):** its task priority changes from the highest to 1, below the Supervisor (7).
- `check_bit_names.py`: 15 interlocks, 13 warnings, PASS. `ab_host_test.sh`: 0 checks failed.
- Build eb03eca2: CM7 2, CM4 41 warnings (same as master). Test build 338813fe (`ILK_TEST` 1). DSHub profile: 104 registers, 132 parameters, all on a dashboard; not looked at in DSHub yet.
- **Caution:** a Save with this build writes 132 words. An earlier build reads that set as empty after a rollback, and starts on its defaults, also the default IP address.

**Tests of 2026-12-25** (no ANA board, nothing connected to the outputs, no Save). "Before" is master 7af6b88 with only the simulated readings added (test build 7dc04537). "After" is the test build 338813fe, or the release build eb03eca2 where the table says so.

| Test | Before (master) | After (V4) |
|---|---|---|
| IR5: 1 V at the input in OFF | `V_PS_MEAS` 0.000 V | 1.000 V |
| T7: 8 V on V_PS in OFF, limit 6 V | no interlock | interlock 2 |
| T5: readings stopped in ON | after 0.5 s still ON, `OENR` 0x0B, no interlock | interlock 17, `OENR` 0x08; stays off when the readings return |
| N2: Reset after the over-voltage is gone | the value stays 8.235 V, the Reset does not work | the Reset works |
| T9: CM4 halted in ON | V0: outputs on for the whole 4 s | outputs off at the check after 0.3 s; interlock 24 |
| T9: CM7 main loop blocked in ON | not tested | outputs off at the check after 0.3 s; interlock 23; the loop stays off after it |
| T9: CM7 halted in ON | V0: outputs stay on in INTERLOCK | outputs off at the check after 0.3 s; interlocks 23 and 17 |
| T9: the same block, interlock 23 disabled | not tested | outputs off; no start by itself |
| DC link 6.7 V / 7.2 V in ON | no such limit | warning 16 / interlock 21, outputs off |
| DC link 5.3 V / 4.8 V in ON | no such limit | warning 15 / interlock 20, outputs off |
| DC link 4.8 V in OFF and STANDBY | no such limit | no interlock; ON refused |
| Temperature 65 / 75 degC (value written into the register) | no such limit | warning 17 / interlock 22 |
| T1 and limits in OFF (release build) | section 7.4 | `mb_test.py ana` 10/10, `lim` 6/6 |
| Stored 125-word set (release build) | - | 125 values equal, the 7 new ones have their defaults |
| Values out of range (release build) | - | `ANA_FAULT_TIME` 0.1, 61, NaN and a DC link limit NaN refused |

- Records: `mb_test_ilk_20261225_005734` (before, 7/7), `_005756` (v4, 27/27), `_005830` (v3 again, 11/11), `v4_no_output.txt`.
- The time from the stop of a core to the outputs off: section 7.10.
- Master 7af6b88 on the board for the first time: start in OFF, `PARS:LIST` on USB and TCP, one link loss of 1.85 s seen, 125 parameters equal. Pass.
- The crash list is the same before and after (4 old records). Board at the end: master b3a8284a, OFF, `OENR` 0x08.

### 7.10 V6: false trips, regression (2026-12-25)
Release build eb03eca2, no ANA board. The test code is not in the firmware: it is `test_scripts/ilk_test.patch`. The build without it is equal to the build of section 7.9. Test builds with the patch: 34e42a0b (simulated readings), df0c2c5b (start on defaults), 9f58ecfc (profiling). Nothing was connected to the outputs.

| Test | Result |
|---|---|
| T12: 20 starts, 20 Resets | **Pass:** only the interlocks 16 to 18 and warning 8 of the missing board |
| T12: N5, 30 minutes | **Pass:** 0 errors, 0 lost RX frames, no new interlock or warning. Free heap 148 640 B at 9 s after the boot, minimum 120 672 B |
| T12: one Save into the empty set 2 | **Pass:** no interlock; 132 values equal after a restart (P1); sets 1, 7 and 8 equal before and after; set 8 active again |
| T12: firmware update, two times | **Pass:** no interlock; each bank equal to the image; bank 2 active again |
| T12: ADC configuration, calibration | **Open:** the firmware refuses them without the ANA board |
| T10: stored set of master (125 words, mask 0xFFFFFDFF) | **Pass:** the interlocks 16 to 25 are active; the 7 new parameters have their defaults |
| T11, IR9: start on default parameters | **Pass:** interlock 25, warnings 6 and 13 (a wrong PWM period from the test build); STANDBY refused; one Reset accepts the defaults |
| T9: time from the stop of a core to the outputs off, 5 times each | CM4 halted 90–102 ms; CM7 main loop blocked 94–109 ms; CM7 halted 90–98 ms |
| S1, S2, S6; S3, S4, S5 with simulated readings | **Pass** |
| P2, P4 (`list` only), P5 | **Pass** |
| C2, C3, C4 | **Pass.** C2 failed one time while the dashboard polled the same console (3 of 3 pass with `[nopoll]`); C4 failed one time because the RTC was not set |
| B2, B6 | 100 of 100 pings; tick ratio 1.0002 |
| B3: stacks after `stackrun.py` (not T3d, T3e, T3g) and N5 | **Pass:** the lowest free stack is 25.4 % (IP-task). Supervisor 63 words free at boot, 49 after N5. Main stack 592 of 1 536 B free |
| A5 with simulated readings: 600 s in ON | **Pass:** no trip, no new warning |
| A4: mean time of one ADC sample | 660 cycles; earlier builds of this branch 668 and 685. Master was not measured this way |

- **T11, evidence for each bit.** Caused in this spec: interlocks 1, 2, 15 to 25; warnings 6, 8, 13 to 17. Caused in earlier specs, code not changed here: warnings 5 and 7 (parameter_sets_qspi), 9 (firmware_update T9), 10 and 11 (failure_hooks). Interlocks 0 and 13 are reserved. Open: warning 12.
- **Finding in the test, corrected:** the first run of `ilk_test.py time` gave 10 ms for a halted core. While a core is halted, the J-Link gives cached RAM values, so a counter in RAM is not a clock. The script now uses the sub-second counter of the RTC.
- **Result:** 13 of the 15 interlocks can trip now. Before this spec, 2 of 11 could.
- **One FAIL in the log of the Save test, a script error:** the first compare after the restart (`mb_test_save_20261225_015020.txt`) did not load set 2. Set 8 was active, so the script compared the wrong set. The second run loaded set 2: 132 values equal (`mb_test_save_20261225_015110.txt`).
- Records: `v6_*.txt`, `v6_stack.csv`, `mb_test_*_20261225_01*`, `mb_test_prof_20261225_020656.txt`.
- Board at the end: master b3a8284a in bank 2, OFF, 125 parameters equal, the same 4 crash records. Bank 1 contains the V4 build. Set 2 contains 132 words: master reads it as empty.

### 7.11 Items at the end of the spec
| Test | Needs |
|---|---|
| N4, IR12: an SD card fault does not stop the interlock checks | **Moved** to [sd_logger](../../sd_logger/sd_logger.md) (RS4) by the user on 2026-12-28. No longer a condition of this spec. |
| IR13: a lost V_PS signal is not detected (confirmed, section 7.12) | corrected in [ps_task](../../ps_task/ps_task.md) (2026-12-29): interlock 26 stops the output after 2.9 ms at 1.7 V |
| B3: two tasks have less than 25 % free stack (section 7.12) | continues in [misc_issues](../../misc_issues/misc_issues.md) M3 and M4 |
| A4: the longer ADC interrupt (section 7.13) | **Accepted** by the user on 2026-12-29, with a new limit: worst case 1 500 cycles in a profiling build. No fix in this spec |
| T7: a value that is not a number, with a real signal | not possible with a real signal; passed with simulated readings (section 7.6) |

### 7.12 Tests with the ANA board, 2026-12-27
Build: master eb03eca2, flash compared with the hex file (246 392 bytes, 0 different). Supply 6.0 V, load connected. Firmware not changed. The user approved the plan, each step with the output on, and the Saves into parameter set 4.

| Test | Result | Record in `logs/` |
|---|---|---|
| T2: ANA board cable removed in ON (1.0 V) | **Pass.** INTERLOCK, `FIRST_INTERLOCK` 0x100000 (DC link low), then 17 and 16. `OENR` 0x0B → 0x08. The first Reset of the script came during a second loss of contact and gave interlock 17 again. The Reset with the cable connected gave OFF | `mb_test_ana_loss_T2_cable_*`, `pending_ana_t2_reset.txt` |
| T3, and R8 of i2c_bus_recovery: ANA board power removed in ON | **Pass.** INTERLOCK (0x100000 first), `OENR` 0x08. The ADC setup ran in INTERLOCK (`ADC_CONFIG_COUNT` 3 → 4). After the return, the Reset gave OFF. A new setup (command 18) did not change the readings | `mb_test_ana_loss_T3_power_*`, `pending_ana_t3_adc_after.txt` |
| T3, the loop at 48 kHz | The readings were wrong before they stopped. The loop was off 4.3 ms after the first change. In this time the duty was between 0.05 and 0.95 (0.95 for 2 samples) | `pending_ana_t3_loop.csv` |
| T4: I2C fault, output off | **Pass.** 2.15 s: warning 8 only. 5.3 s: warning 8 at once, interlock 16 after 3.00 s. Difference from section 6: PB6 and PB7 lost the I2C function over SWD, so the lines stayed high (SDA was not low). In the first run the short fault (0.8 s) fell between two checks of the board and was not seen | `mb_test_i2c_fault_*` |
| T5: readings stop in ON, real signals | **Pass** in T2 and T3: interlock 17, the loop stays off when the readings return | as T2, T3 |
| T7 (over-voltage), T8, DC link high, ANA temperature, output off | **Pass.** Each limit was set below the real value: interlocks 2, 1, 21, 22 and warnings 16, 17 in 10 ms or less | `mb_test_lim_real_*` |
| DC link low in ON | **Pass.** Warning 15 after 5 ms (still ON). Interlock 20 after 3 ms, output 0.0002 V | `mb_test_lim_on_*` |
| MB4 with the supply on | **Pass.** INTERLOCK 4 ms after the limit change, the loop stopped | `mb_test_mb4_20261227_*` |
| N6: the ADC setup fails after a power loss | **Pass.** The ADC data pin PC2 was blocked over SWD. `ADC_CONFIG_STATUS` 3 and interlock 18. A Reset does not clear it while the setup is bad. After command 18 and a Reset: OFF | `mb_test_n6_*` |
| T12, A2: ADC setup and calibration, ADC7 at codes 3 and 9 | **Pass.** Commands 18, 10 and 11: no interlock, no warning, `ANA_GPIO_APPLIED` the same | `after_t7.txt`, `pending_ana_after_stackrun.txt` |
| A1 | ADC0 and ADC1 within 1 mV of the earlier build on the board. The other inputs are open and were not compared | `pending_ana_final.txt` |
| A5: 10 minutes at 1.0 V, stream for 3 minutes | **Pass.** Mean 1.00002 V, sd 0.135 mV, 0.99949 to 1.00051 V, no interlock. Stream: 0 lost, 0 gaps. `MODULATOR_UNDERRUNS` 1, in the same second as `ADC:STORE` (misc_issues M11) | `pending_ana_a5*` |
| A4: profiling build (never committed), 60 s at 1.0 V | Mean / worst cycles: `sample_publish` 162.2/212, `adc_filter` 128.0/159, `regulator` 149.0/149, `dma1_s0` 940.2/1392, `exti1` 327.3/384. Master of 2026-12-23 (before this spec): `dma1_s0` 871.6/1367. **The interrupt is 69 cycles longer (mean).** The profiling build counted 150 206 underruns in about 60 s, see M11 | `pending_ana_a4.txt` |
| B3: full `stackrun.py` (with T3d, T3e, T3g), then N5 | All steps ran. N5: 30 minutes, 0 errors, 0 of 355 910 pings lost, minimum free heap 123 888 B. **Two tasks are below 25 %:** `[DS] TCP` 35 of 192 words (18.2 %, after N5) and `[A] ADC Cal` 47 of 192 (24.5 %, after T3e). See M3 and M4 | `pending_ana_stack*`, `pending_ana_n5*` |
| IR2: I2C errors in N5 | 1 failed transfer in 36 minutes (the temperature sensor), no expander fault. So 3 s gave no false interlock in this run | `pending_ana_after_n5.txt` |
| Warning 12 | **Seen.** The one failed read of the sensor in N5 set it. It stayed until the Reset | `pending_ana_after_n5.txt` |
| P1, P3 (TCP CLI), P4 (names), T3d | **Pass.** `pset.py save` refuses a set with data, so the same steps ran by command. Set 4 has its old content again (132 values equal) | `pending_ana_p1_p3_p4.txt`, `pending_ana_p3.txt`, `pset_names_*` |
| N5 (finding), IR13: V_PS signal lost in ON | **Finding confirmed.** The V_PS wire was open for 23 s: no interlock and no warning. The open input read 1.1 to 1.5 V, above the setpoint, so the duty went to 5 %. With a setpoint above the value of the open input, the loop would go to 95 % duty (by reasoning, not tested) | `pending_ana_lost_vps_ch1.txt`, `mb_test_lost_vps_hand_*` |
| DC link signal lost in ON (not planned) | Interlock 20 stopped the loop 8.5 ms after the first change. Before that, the output went from 1.0 V to 2.55 V, because the loop uses the DC link value | `mb_test_lost_dc_link_*`, `pending_ana_lost_dc_link_loop.csv` |

- **Scripts for these tests:** `ana_loss.py`, `n6_setup.py`, `lost_vps.py`, `i2c_fault.py`, `lim_real.py`, `lim_on.py`, `stream_loss.py` in this folder.
- **Board at the end:** master eb03eca2, OFF, live parameters equal to the values before the tests, no new crash record, the other bank not changed. The master image is staged in the QSPI (T3g), not installed.

### 7.13 A4: why the ADC interrupt is longer, 2026-12-29

The two values of section 7.12 are not directly comparable. The mean contains the samples with the loop off, and the loop ran in 28.7 % of the samples on 2026-12-23 and in 43.3 % on 2026-12-27 (site `regulator`). A new test counts each type of sample separately.

- **Builds (profiling, never committed):** all from the master before the control panel (`51df9d1`); only `regulator.c` differs. "Old": `Regulator_Update()` and `Regulator_OnAdcSample()` in the form before this spec. "New": the present code. "Experiment": the present code, with the modulator check directly after the duty command.
- **Conditions:** the same board with the ANA board and a resistive load, 1.0 V, DC link 5.95 V, 48 kHz, M = 2. Each run: about 4 s, about 98 000 samples of each type.

| Build | No regulation, mean / worst | Regulation, mean / worst | PWM timer count at the modulator check (period 2 000) |
|---|---|---|---|
| Old, run 1 | 776.2 / 829 | 1182.0 / 1406 | 1902 to 1970 |
| Old, run 2 | 776.2 / 837 | 1182.0 / 1406 | 1902 to 1974 |
| New, run 1 | 778.5 / 835 | 1213.9 / 1434 | 2 to 1998 (it crosses the period boundary) |
| New, run 2 | 778.5 / 839 | 1215.3 / 1439 | 2 to 1998 |
| Experiment, one run | 774.2 / 831 | 1217.4 / 1440 | 1874 to 1974 |

- **Cost of the code of this spec:** 32 to 33 cycles in a sample with regulation and 2 cycles in the other samples. This is 18 cycles in the mean at M = 2, not 69. It agrees with the 16.5 cycles measured in section 7.8.
- **The remaining part of the 69 cycles:** the different loop share is the probable cause. It is not proved, because the earlier records do not give the mean time with the loop off.
- **Worst case:** 1 406 → 1 439 cycles (+2.3 %). This is 14.4 % of the time between two ADC samples (10 000 cycles).
- **The modulator check:** the present code does the check about 30 cycles later. In the profiling build this is at the boundary of the PWM period. That can explain the false underruns of 2026-12-27 (misc_issues M11). In these short runs, no build counted a missing or a surplus period, so the false count did not occur again and the explanation is not proved.
- **The experiment** moves the check away from the boundary, but it does not make the interrupt shorter. The planned spec `isr_order` changes this sequence.
- **Decision of the user, 2026-12-29:** the longer time is accepted. The new limit of A4 is a worst case of 1 500 cycles in a profiling build (REGRESSION A4).
- **Limit of the test:** it does not measure the control panel or other changes of master.
- **Finding, default ADC range:** the board had no stored parameter set. The default range code 3 (single ended) does not agree with the differential wiring: V_PS read −1.05 V and the DC link 4.9 V with the output off, with 50 Hz ripple. With range code 9 and command 18: −0.0002 V and 5.953 V. The interlock "Default parameters" was set, but one Reset accepts it. The user permitted a Save into set 1: range code 9, oversampling 3, M = 2, all other values are defaults.
- **Records:** `a4_short_2026-12-29.txt`, `mb_test_a4_20261229_*`. Script: `a4_short.py`.
- **Board at the end:** master 1b04775d, compared with the hex file, OFF, no interlock, no warning, no crash record, live parameters equal to set 1.
