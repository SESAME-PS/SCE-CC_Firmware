# Spec: register_parameter_duplicates

| Item | Value |
|---|---|
| Status | Done |
| Implemented | 2026-12-13 |
| Created | 2026-12-13 |
| Started | 2026-12-13 |
| Branch | `regs/parameter-duplicates` (base master `ee461b6`) |
| Request | 2026-12-13: "remove registers that duplicate a parameter … analyze, list, categorize and ask for actions before implementing" |

## 1. Purpose

Parameters are the configuration of the device. They stay from boot to boot (QSPI flash, 8 sets, A/B copies). Some read/write registers hold a copy of a parameter. The two values can then differ, and a write to the copy is lost at the next boot.

This spec finds all such registers, sorts them into categories, and gives an action for each category. The user selects the actions before a firmware file changes.

## 2. Terms

- **PARS**: the parameter table in CM4 RAM. A parameter write (`PAR:W`, datastream command 4) changes PARS at once. Only Save Parameters (command 9) writes PARS to the flash. Load Parameters (command 8) replaces PARS with a stored set.
- **REGS**: the register table in CM4 RAM. It is not stored.
- **Index**: the word index of a register (datastream address). Read-only registers are 0–75 (`DS_REGISTERS_READ_ONLY_COUNT` = 76). Read/write registers are 76–106.

## 3. How the copies work today (facts)

1. `dsInitializeRegisters()` (`registers.c:235–265`) copies 14 parameters into registers of the same name. It runs one time, at boot, after the parameter boot load.
2. Nothing copies a parameter into a register at a later time. `flash_store.c` `do_load()` (line 433) writes only PARS. Thus **Load Parameters has no effect on these 14 registers**.
3. Nothing copies a register back into a parameter. Save Parameters saves PARS (`flash_store_request_save(&PARS)`). Thus **a register value that the operator tuned is not saved**, and it is lost at the next boot.
4. The firmware reads the register, not the parameter, for 10 of the 14 values (supervisor, CM7 through `SHARED`). For the other 4, nothing reads the register or the parameter.
5. `value_check.c` checks the float registers and the float parameters for a finite value. The register spans name the duplicate fields by name (`m_reg_floats`).

## 4. List of duplicate registers

All 14 duplicates have the same name in the register table and in the parameter table.

| # | Register (index) | Parameter (index) | Copy | When | Firmware readers | Writers | Host side |
|---|---|---|---|---|---|---|---|
| 1 | `I_PS_INTERLOCK_VAL` (89) | 12 | PAR → REG | boot only | `supervisor.c:265` over-current check | DS, `REG:W` | DSHub Interlocks; P2 none |
| 2 | `V_PS_INTERLOCK_VAL` (90) | 13 | PAR → REG | boot only | `supervisor.c:270` over-voltage check; `supervisor.c:224` → `SHARED.vout_setpoint_max` → CM7 `regulator.c:491` waveform clamp | DS, `REG:W` | DSHub; **REGRESSION P2** writes it (`ds_p2.py`, `t11_params.py`) |
| 3 | `RESISTANCE_HIGH_INTERLOCK_VAL` (91) | 14 | PAR → REG | boot only | `supervisor.c:275` resistance check | DS, `REG:W` | DSHub |
| 4 | `RESISTANCE_LOW_INTERLOCK_VAL` (92) | 15 | PAR → REG | boot only | `supervisor.c:276` resistance check | DS, `REG:W` | DSHub |
| 5 | `INTERLOCKS_MASK` (93) | 16 | PAR → REG | boot only | `supervisor.c:89, 93, 322` (`setInterlock`, interlock order) | DS, `REG:W` | DSHub |
| 6 | `KP` (79) | 9 | PAR → REG | boot only | `supervisor.c:209` → `SHARED.kp` → CM7 `regulator.c:440` | DS, `REG:W` | DSHub "Gains (live)" |
| 7 | `KI` (80) | 10 | PAR → REG | boot only | `supervisor.c:210` → `SHARED.ki` → CM7 | DS, `REG:W` | DSHub "Gains (live)" |
| 8 | `FEEDFORWARD_GAIN` (78) | 8 | PAR → REG | boot only | `supervisor.c:214` → `SHARED.feedforward_gain` → CM7 | DS, `REG:W` | DSHub "Gains (live)" |
| 9 | `FEEDBACK_FILTER_DIVIDER` (103) | 76 | PAR → REG | boot only | `supervisor.c:231` → `SHARED.feedback_filter_divisor` → CM7 `regulator.c:245` | DS, `REG:W` | DSHub "Gains (live)" |
| 10 | `KD` (81) | 11 | PAR → REG | boot only | **none** (CM7 has no D term) | DS, `REG:W` | DSHub "Gains (live)" |
| 11 | `TRIG_PERIOD` (82) | 6 | PAR → REG | boot only | **none** | DS, `REG:W` | DSHub "Gains (live)" |
| 12 | `DI_DT_MAX` (83) | 7 | PAR → REG | boot only | **none** | DS, `REG:W` | DSHub "Gains (live)" |
| 13 | `I_PS_SETPOINT` (76) | 4 | PAR → REG | boot only | **none** | DS, `REG:W` | DSHub Operator page (a write box with no effect) |
| 14 | `V_PS_SETPOINT` (77) | 5 | PAR → REG | boot only | `supervisor.c:208` → `SHARED.vout_setpoint` → CM7 `regulator.c:432` (when `WAVEFORM_MODE` = off); `regulator.c:33` (dead code, the write is a comment) | DS, `REG:W` | DSHub Operator page setpoint |

"DS" = datastream command 2 (DSHub, scripts). No firmware code writes these registers after boot. No CM7 code reads REGS or PARS: CM7 gets the values only through `SHARED`.

### Risks for each register

| Risk | Registers |
|---|---|
| R1: The register and the parameter differ after a register write. DSHub shows two different "thresholds" or "gains". | 1–14 |
| R2: A register write is lost at the next boot. Save Parameters does not save it. | 1–14 |
| R3: A parameter write, or Load Parameters, has no effect until a reboot. The operator thinks that the new set is in force, but it is not. | 1–9, 14 |
| R4: Safety: a parameter set loaded with a lower interlock threshold or a different mask does not protect the device until a reboot. | 1–5 |
| R5: A write box or table row that has no effect on the device. | 10–13 |

### Not duplicates (checked, no action)

These registers are related to a parameter, but they show the value that the hardware or CM7 applied. They are status, not copies.

| Register | Parameter | Why it stays |
|---|---|---|
| `ADC_RANGE_APPLIED[8]` (RO) | `AD7606_RANGE[8]` | Range that the chip runs at; differs when the settings are not valid. |
| `FEEDBACK_FILTER_FREQUENCY` (RO) | `FEEDBACK_FILTER_DIVIDER` | Corner that CM7 applied, after the snap to its table. |
| `PWM_FREQUENCY`, `ADC_FREQUENCY`, `REGULATION_FREQUENCY` (RO) | timebase parameters | Values that CM7 calculated and applied at boot. |
| `PARAMS_SET`, `PARAMS_SET_ACTIVE` | none | Store control and status; not stored as a parameter. |
| `ANA_GPIO_OUTPUTS` | none | Run-time output; boots at a constant. |

## 5. Categories

| Cat. | Description | Registers | Count |
|---|---|---|---|
| A | Protection limits. Pure copy. The supervisor and CM7 read the register. | 1–5 | 5 |
| B | Loop tuning. Pure copy. CM7 reads it through `SHARED`. | 6–9 | 4 |
| C | Dead copy. No code reads the register or the parameter. | 10–13 | 4 |
| D | Run-time setpoint. The operator changes it often, without a save. | 14 | 1 |

### Category A — protection limits (5)

Options:
- **A1 (recommended): remove the registers.** The supervisor and `writeSharedData()` read `PARS.byName.*`. A parameter write is in force at once (PARS is live RAM), and Load Parameters puts the new limits in force at once. Save stores them.
- A2: keep the registers as read-only status, and copy PARS → REGS at boot, at each parameter write and at each load. This keeps one more copy, and the index shift is the same for the read/write registers.
- A3: keep the registers read/write, and also copy PARS → REGS on load and on a parameter write. Two writable copies stay; R1 and R2 stay.

Recommendation: A1. Reason: R4 is a safety risk. The parameter is the configuration, so it must be the only value. The rule for latched bits does not change: the firmware sets `INTERLOCKS` bits only; only the operator Reset clears them.

### Category B — loop tuning (4)

Options:
- **B1 (recommended): remove the registers.** `writeSharedData()` reads PARS. Tuning in DSHub then writes the parameters. This is still "tune without a save": a parameter write changes only RAM until Save Parameters. A good tune is kept with one Save.
- B2: keep the registers as the live tuning values. The parameters are the boot values. Add a copy PARS → REGS at Load. R1 and R2 stay.

Recommendation: B1. Reason: B2 gives no function that B1 does not give, because a parameter write is not stored until a Save.

### Category C — dead copies (4)

Options:
- **C1 (recommended): remove the registers. Keep the parameters.** A change to the parameter table changes the stored record layout (`flash_store.c`), and the stored sets on the boards. That is a separate decision (see Open items).
- C2: remove the registers and the parameters.
- C3: keep all; mark them "not used" in the descriptions.

Recommendation: C1.

### Category D — run-time setpoint `V_PS_SETPOINT` (1)

The operator changes the setpoint at run time, often during a test. Today the parameter is the boot value only.

Options:
- **D1 (recommended): keep the register as the live setpoint.** Rename nothing. The parameter stays the boot value. Also copy PARS → REGS at each Load Parameters, so that a loaded set starts at its own setpoint. State the rule in the descriptions: "the register is the live value; the parameter is the start value; Save does not store the register".
- D2: remove the register. Each setpoint change is a parameter write. A Save then also stores the last setpoint. The setpoint at the next boot is then the last saved value, and this can be a surprise.
- D3: keep the register and do not change anything (only the description).

Recommendation: D1. Reason: a setpoint is an operation value, not a configuration. The parameter is a safe start value.

## 6. Effects of the recommended actions (A1, B1, C1, D1)

### 6.1 Register index shift

13 read/write registers are removed. The read-only registers (0–75) do not move. All read/write registers after index 76 move:

| Register | Now | After |
|---|---|---|
| `V_PS_SETPOINT` | 77 | 76 |
| `DIG_OUTPUTS` | 84 | 77 |
| `DAC_SETPOINT[0..3]` | 85–88 | 78–81 |
| `WAVEFORM_MODE` … `WAVEFORM_PHASE` | 94–98 | 82–86 |
| `OSCILLOSCOPE_TRIG_CHANNEL` … `_POS` | 99–102 | 87–90 |
| `ANA_GPIO_OUTPUTS` | 104 | 91 |
| `REGULATOR_ENABLE` | 105 | 92 |
| `PARAMS_SET` | 106 | 93 |

The register table falls from 107 to 94 words. The parameter indices do not change. The stored parameter sets stay valid.

**Caution:** each host that uses a fixed register number breaks. Get all numbers from `ds_sce2_cc_registers.h` or from the new profile.

### 6.2 Files that the implementation changed

| File | Change |
|---|---|
| `CM4/application/header/ds_sce2_cc_registers.h` | 13 fields removed; the `V_PS_SETPOINT` comment states the rule of D1 |
| `CM4/application/header/ds_sce2_cc_parameters.h` | comment only: the description of `FEEDBACK_FILTER_DIVIDER` moved here from the removed register |
| `CM4/application/header/ds_sce2_cc_register_descriptions.csv` | 13 rows removed; new text for `V_PS_SETPOINT`. The 4 rows that were missing on master (`ANA_I2C_STATUS`, `ANA_I2C_ERRORS`, `ANA_I2C_RECOVERIES`, `ANA_GPIO_APPLIED`) added, so that T7 can compare the CSV with the header |
| `CM4/application/source/registers.c` | 13 boot copies removed. New function `registers_parameters_loaded(pars)`: it updates each register that starts from a parameter (now only `V_PS_SETPOINT`). The boot (`dsInitializeRegisters()`) and each Load call it (user request, 2026-12-13) |
| `CM4/application/header/registers.h` | declaration of `registers_parameters_loaded()` |
| `CM4/application/source/supervisor.c` | reads PARS for the A and B values (interlock check, interlock order, `writeSharedData()`) |
| `CM4/application/source/flash_store.c` | D1: `do_load()` calls `registers_parameters_loaded()` after the copy into PARS, in the same critical section. The function must stay short and must not block |
| `CM4/application/source/value_check.c` | new register float spans |
| `CM7/application/source/regulator.c` | comments only |
| `Documents_Tools/dshub/sce2_profile.rs` and `Documents_Tools/SCE2-CC_1.dshub-profile` | 13 register entries removed; "Gains" and "Interlock limits" tables bind the parameters; `I_PS_SETPOINT` write box removed; parameter descriptions and the Load Parameters text tell what is in force at once; the unused parameters are marked "not used" |
| `Documents_Tools/specs/REGRESSION.md` | P2 uses `p2.py` of this spec |
| `Documents_Tools/features/FEATURES.md` | "One parameter source" moved up; the claims for `KD` and `DI_DT_MAX` (no code uses them) and the current setpoint removed |

Not changed: the CM4 `regulator.c` (its dead `update_setpoints()` reads `V_PS_SETPOINT`, which stays), and the old `ds_p2.py` (history). No shared file changed. No task, stack, heap or memory region changed: the heap diagram and the memory map stay. `REGS` is 52 B smaller (428 → 376 B).

### 6.3 Note on the P2 script

`ds_p2.py` writes `REG = 83`. On master, 83 is `DI_DT_MAX`, not `V_PS_INTERLOCK_VAL` (90). The script is already out of date. `t11_params.py` gets the number by name and is correct. This spec replaces P2 with a script that gets each number by name.

## 7. Tests

Each finding has a test before the fix and the same test after the fix (rule 3). Scripts: `t_dup.py` (T1–T4, T6, on the rig), `t_static.py` (T5, T7), `p2.py` (REGRESSION P2). Logs: `logs/`. The "before" runs use a copy of each script in a master tree, so that it reads the master header.

**Change of the test method (T1, T2).** `SUPERVISOR_STATE` stays 999 (UNDEFINED) after the boot. Only command 5 (Reset) sets it to ON, and on these builds command 5 stops CM4 (machine_task fault A). Thus the interlock check does not run, and the `INTERLOCKS` bits cannot show a limit (first run: `logs/t_dup_before_run1_interlock_bits.log`). T1 and T2 read instead the values that CM4 gives CM7 in `SHARED` (0x2407B000), with the ST-LINK in HOTPLUG mode. The supervisor reads the same PARS fields for its interlock check (T5 shows that no register copy is left).

Rig: master build 582ad06 (= ee461b6 firmware) for "before"; this branch for "after". Set 7 is the spare set. The "after" logs are from the final build, with `registers_parameters_loaded()`. A boot check (`logs/boot_setpoint_after.log`) shows that the register `V_PS_SETPOINT` equals its parameter after the boot.

| Test | Finding | Procedure | Before (master) | After |
|---|---|---|---|---|
| T1 | R3, R4 (cat. A) | Write parameter 13 (`V_PS_INTERLOCK_VAL`) = 4.25. Read `SHARED.vout_setpoint_max` after 0.5 s. | FAIL: 6.0 → 6.0 | PASS: 6.0 → 4.25 |
| T2 | R3 (cat. B) | Write parameters `KP` +0.05, `KI` +1, `FEEDFORWARD_GAIN` = 0.9. Read `SHARED.kp`, `.ki`, `.feedforward_gain` after 0.5 s. | FAIL: (0.25, 20.0, 1.0) | PASS: (0.3, 21.0, 0.9) |
| T3 | R3 (cat. B) | Write parameter 76 (`FEEDBACK_FILTER_DIVIDER`) = 64, then back. Read `FEEDBACK_FILTER_FREQUENCY`. | FAIL: 1500 → 1500 → 1500 Hz | PASS: 1500 → 750 → 1500 Hz |
| T4 | R2 (cat. A, B) | Tune `KP` = 0.2 (master: the register; after: the parameter). Save into set 7, load set 7, read parameter `KP`. | FAIL: 0.25 (the tune is lost) | PASS: 0.2 |
| T5 | R5 (cat. C) | `t_static.py`: no register that copies a parameter, in the header and in the firmware code. | FAIL: 13 duplicates, 25 uses | PASS: none |
| T6 | D1 | Save `V_PS_SETPOINT` parameter = 0.5 into set 7, load set 7, read the register. | FAIL: 1.0 → 1.0 | PASS: 1.0 → 0.5 |
| T7 | index map | `t_static.py`: header, CSV and profile bindings agree. | FAIL: 4 CSV rows missing | PASS: 94 register words; all agree |

## 7.1 Merge check (REGRESSION Base and Parameters)

| # | Result |
|---|---|
| B1 | Clean builds of CM7 and CM4. Warnings: CM7 6, CM4 44, the same as master; none in a changed file. Size: CM4 text 222 324 → 222 268 B, bss 259 916 → 259 860 B; CM7 unchanged. |
| B2 | `ping -c 100`: 100 of 100 (`logs/b2_ping_after.log`). |
| B3 | `sys-stats`: 0 error counters. `task-stats`: **`[DS] TCP` has 7 free words of 128 (5 %) after one float parameter write over datastream. Master has the same value (41 or 51 → 7 after the same write).** Thus B3 fails on master too; this spec does not cause it. See section 9. (`logs/b3_stats_after.log`) |
| B4 | No test switch changed (`application_config.h` not touched). |
| P1, P3 | `t11_params.py` (with `WAVEFORM_AMPLITUDE` for its P2 part): all PASS (`logs/p1_p3_after.log`). |
| P2 | `p2.py`: all PASS on master and after (`logs/p2_before.log`, `logs/p2_after.log`). |
| Profile | The master builder gives the committed master profile again, except the widget IDs (they hold a time stamp). The new profile: 94 registers, 125 parameters. |

## 8. Decisions for the user

| # | Decision | Recommendation |
|---|---|---|
| Q1 | Category A (interlock limits and mask, 5 registers) | A1: remove, use the parameters |
| Q2 | Category B (`KP`, `KI`, `FEEDFORWARD_GAIN`, `FEEDBACK_FILTER_DIVIDER`) | B1: remove, use the parameters |
| Q3 | Category C (`KD`, `TRIG_PERIOD`, `DI_DT_MAX`, `I_PS_SETPOINT`) | C1: remove the registers, keep the parameters |
| Q4 | Category D (`V_PS_SETPOINT`) | D1: keep as the live setpoint; copy at each Load |

User decisions (2026-12-13): Q1 = A1, Q2 = B1, Q3 = C1, Q4 = D1 (all as recommended).

## 9. Open items and observations (out of scope)

- The parameters `KD`, `TRIG_PERIOD`, `DI_DT_MAX`, `I_PS_SETPOINT`, `I_PS_MIN`, `V_PS_MIN` have no reader. Removal changes the stored record layout. Make a separate spec if the user wants it.
- `dsInitializeParameters()` sets `I_PS_MAX` and `V_PS_MAX` two times (15 then 8; 20 then 6). The second value is in force.
- Hosts outside this repository (if any) that use fixed register numbers must change. The user must name them.
- **`[DS] TCP` stack (master too):** one float parameter write over datastream (command 4) takes the free stack of the `[DS] TCP` task from 41–51 to 7 words of 128. This is a risk of a stack overflow. The fix needs a change of the task stack size (a shared file). Make a separate spec.
- `REGRESSION.md` B3 and the old P2 notes give no rule for a supervisor in UNDEFINED. Interlock tests need command 5, which stops CM4 until machine_task fault A is fixed.

**machine_task MB4 (2026-12-17):** pass without the supply. With the Supervisor ON from boot, an interlock limit below the measured value sets its `INTERLOCKS` bit, the machine goes to INTERLOCK and the CM7 loop stops. To repeat with the supply on ([machine_task](../../Pending/machine_task/machine_task.md), 6.1).
