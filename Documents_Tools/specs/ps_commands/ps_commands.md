# Spec: commands to control the power supply (states and setpoints)

**Status:** draft 2026-12-24. Decisions PC1–PC7 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. **When the spec starts, the spec session first checks the facts below on the latest master, then presents its plan and decisions PC1–PC7 to the user, and waits for the approval before any file change** (user rule, 2026-12-24). The options below are proposals; the session can add or change options from what it finds.

## 1. Problem

- **Facts (master 9d2c0e0):**
  - **States are commands by number only.** The state commands are system commands 1 OFF, 2 STANDBY, 3 ON, 4 INTERLOCK, 5 RESET (`Common/header/apptypes.h:27-31`), handled in `dsProcessUserSysCommand()` (`CM4/application/source/application_commands.c:408-446`). The Machine task checks the rules (`machine_request()`, `m_rules[]` in `machine.c`). On the USB console and the TCP CLI the only way is `SYS:COM <number>` (`application_commands.c:94`).
  - **Setpoints have no command.** The live voltage setpoint is the read/write register `V_PS_SETPOINT` (`ds_sce2_cc_registers.h:159`); its start value is the parameter `V_PS_SETPOINT` and the limit is the parameter `V_PS_MAX` (`ds_sce2_cc_parameters.h:29-32`). The Supervisor copies it to CM7 (`supervisor.c:216`, `SHARED.vout_setpoint`). The registers `DAC_SETPOINT[4]` and `WAVEFORM_MODE`, `WAVEFORM_AMPLITUDE`, `WAVEFORM_OFFSET`, `WAVEFORM_FREQUENCY`, `WAVEFORM_PHASE` (`ds_sce2_cc_registers.h:161-166`) are other setpoint sources.
  - **On the CLI a setpoint needs a register number.** `REG:W <ADDRESS> <VALUE> <i|f>` (`registers.c:68`) takes the index of the register. The index moves when a register is added: +2 in rtc_enable, +6 in rtc_timestamps. A script or an operator that uses a fixed number writes the wrong register.
  - **The state read is not in words with the values.** `STATE:GENERAL` and `STATE:GENERAL:S` give the states of the tasks only (the draft spec `interlock_print` extends them with the interlocks and the warnings).
  - **Control rule.** Each write and each command needs the interface in control (`dsCheckTaskWritePermission()`; CLI `CONTROL`, datastream control). A command without control is refused (−6, "Not in Control").
  - **The external power supply task is not used.** `ps.c` has a PS task with the messages OFF, ON, REMOTE, LOCAL, INTERLOCK, RESET, POLL (`apptypes.h:302-311`), but `task_app_ps_create()` (`ps.c:44`) is never called, and no code sends a `ps_message_*` (the only one is commented out, `FreeRTOSTimer.c:179`). Its pins are not assigned: all are `LED_G_Pin`, with `PS_PINS_ASSIGNED 0` (`Common/header/application_pins.h:30-52`). Its DAC writes are TODO (`ps.c:71-74`, `regulator.c:36`).
- **Goal:** the operator and the scripts control the power supply with named commands: change the state, write and read the setpoints, on the USB console, the TCP CLI and datastream, with the same rules and checks as today.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Named commands change the state (OFF, STANDBY, ON, RESET, soft INTERLOCK). They use the same path as system commands 1–5 (`machine_request()` and the Supervisor), so the state rules stay in one place. |
| R2 | Named commands write and read the setpoints by name, not by register number. A write uses the same value check as a register write (`value_check.c`, `V_PS_MAX`). |
| R3 | Each command works on the USB console and on the TCP CLI (one FreeRTOS+CLI list). Datastream keeps its system commands and register writes; the spec adds a datastream command only if PC4 decides it. |
| R4 | Each command that changes something needs the interface in control. A refused command gives a clear reason (not in control, not permitted in this state, value out of range). |
| R5 | The commands never clear a WARNINGS or INTERLOCKS bit, except RESET, which is the operator Reset (command 5). |
| R6 | A read command gives the state, the setpoint source and the setpoint values, and the measured values, in one reply. |
| R7 | The help texts, the datasheet and the REGRESSION list agree with the commands. |

## 3. Decisions (open: the spec session presents them when the spec starts)

| ID | Subject | Options |
|---|---|---|
| PC1 | Scope: which power supply | (a) **The converter that this controller regulates (the Machine states and the CM7 voltage loop)** (proposed: it works on master). (b) Also the external power supply of `ps.c`: create its task and its commands (needs the pin assignment, `PS_PINS_ASSIGNED`, and the DAC: probably a separate spec). |
| PC2 | Command names | (a) **A family `PS:` — for example `PS:OFF`, `PS:STANDBY`, `PS:ON`, `PS:RESET`, `PS:INTERLOCK`, `PS:SET <volts>`, `PS:GET`** (proposed: one prefix, like `FW:` and `RTC:`). (b) Named words for `SYS:COM` (`SYS:COM ON`) plus `SET:`/`GET:` commands. (c) The session proposes other names. |
| PC3 | Which setpoints | (a) **`V_PS_SETPOINT` only** (proposed: the one live setpoint of the loop). (b) Also the waveform registers (`WAVEFORM_*`). (c) Also `DAC_SETPOINT[4]`. |
| PC4 | Interfaces | (a) **CLI (USB and TCP) only; datastream already has commands 1–5 and register writes by name in the DSHub profile** (proposed). (b) Also new datastream system commands. |
| PC5 | Write in which states | (a) **The same rules as a register write of `V_PS_SETPOINT` today** (proposed: no new rule). (b) A new rule, for example no setpoint change while ON. |
| PC6 | A generic register access by name | (a) **`REG:W` and `REG:R` also take a register name (`REG:W V_PS_SETPOINT 2.5`), the number stays permitted** (proposed: removes the moving-number problem for all registers). (b) No change to `REG:W` / `REG:R`. |
| PC7 | Reply format | (a) **One line `OK` or `ERROR <code> <reason>`; `PS:GET` gives `name=value` pairs, one for each line** (proposed: easy for scripts and people). (b) The session proposes another format. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | On master: change the state and the setpoint from the TCP CLI and the USB console with no register numbers | not possible: only `SYS:COM <n>` and `REG:W <index>` | the named commands do it on both interfaces |
| T2 | Each state command in each state (OFF, STANDBY, ON, INTERLOCK), with and without control | — | the result is the same as system commands 1–5 in the same state (accepted or refused); without control: refused with "not in control" |
| T3 | Setpoint write: a good value, a value above `V_PS_MAX`, NaN, a negative value | — | the good value is in `V_PS_SETPOINT` and `SHARED.vout_setpoint`; each bad value is refused and the value does not change (as REGRESSION P2) |
| T4 | The read command after each change | — | the values agree with the registers (`dsreg.py`) |
| T5 | RESET after a soft interlock | — | INTERLOCKS and WARNINGS clear only with RESET; no other command clears a bit |
| T6 | `REG:W` / `REG:R` by name (if PC6 a) | the name is refused on master | the name and the number give the same register |
| T7 | `stackrun.py`, REGRESSION C1, P2, B2, N5 | — | pass; the CLI task stacks keep more than 25 % free |

## 5. Targets

- [ ] **C0 – Confirm.** Check the facts on the latest master. Run T1. Record the results.
- [ ] **C1 – Plan and decisions** PC1–PC7, with the user.
- [ ] **C2 – State commands.** *Accept:* T2, T5.
- [ ] **C3 – Setpoint commands and the read command.** *Accept:* T3, T4 (and T6 if PC6 a).
- [ ] **C4 – Records.** Tracker, `FEATURES.md`, the datasheet (console table, commands, procedures), `REGRESSION.md` (console and machine areas), the heap diagram if a stack changes. *Accept:* T7.

## 6. Files

`CM4/application/source/application_commands.c`, `CM4/application/source/registers.c` (PC6), a new CM4 file for the commands if the session proposes one (add it to the generated makefiles in `CM4/Release_Combined` and tell the orchestrator), `Common/header/apptypes.h` only if PC4 (b), `ps.c` and `application_pins.h` only if PC1 (b), a test script in `Documents_Tools/test_scripts/`, the records of C4. Spec-only scripts and `logs/` in this folder.

**Other specs:** the spec `interlock_print` (merged, `057652c`) changed `STATE:GENERAL` and `STATE:GENERAL:S` in `application_commands.c`. The orchestrator repairs a conflict at the rebase.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
