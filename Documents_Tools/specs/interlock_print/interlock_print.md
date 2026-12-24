# Spec: interlocks and warnings by name on the console and the CLI

**Status:** draft 2026-12-24. Decisions IP1–IP5 are open. No target has started. **Starts after the spec `rtc_timestamps` is merged:** it adds `FIRST_INTERLOCK_TIME` and `SECOND_INTERLOCK_TIME` and changes `console.c`.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change. **When the spec starts, put decisions IP1–IP5 to the user first** (user rule, 2026-12-24). The recommendations below are proposals, not decisions.

## 1. Problem

- **Facts (master 9d2c0e0):**
  - The periodic USB info page (`_os_show_statistics()`, `CM4/application/source/console.c:321`) prints the interlocks and the warnings only as decimal numbers: `Interlocks: %lu` (`console.c:424`) and `Warnings: %lu` (`console.c:427`). The operator must decode the bits by hand.
  - The info page does not show `FIRST_INTERLOCK`, `SECOND_INTERLOCK` (`ds_sce2_cc_registers.h:40-41`, set in `supervisor.c:86-95`) or the parameter `INTERLOCKS_MASK` (`ds_sce2_cc_parameters.h:43`).
  - The bit names exist only as `#define` lines in `Common/header/apptypes.h:155-180`: 11 interlock bits (0, 1, 2, 5, 6, 7, 8, 9, 11, 13, 15) and 12 warning bits (0–11). No table of names is in the firmware. The DSHub builder `Documents_Tools/dshub/sce2_profile.rs` has its own copy of the names.
  - No CLI command reads the interlocks or the warnings. `STATE:GENERAL` and `STATE:GENERAL:S` (`application_commands.c:149-165`) give only the states of the tasks.
  - The help text of `STATE:GENERAL` says "a hex number", but the output is 5 decimal numbers (`application_commands.c`, `prvGeneralStateReadCommand`). The datasheet repeats the wrong text.
  - The USB console (`console.c`) and the TCP CLI on port 2008 (`TCPConsole.c`) use the same FreeRTOS+CLI command list. A change to a command applies to both.
  - No script parses the output of `STATE:GENERAL` or `STATE:GENERAL:S`. `test_scripts/stackrun.py:298` only sends them.
- **Goal:** the operator reads the active interlocks and warnings by name, on the periodic USB info page and with the state commands over USB and over the network.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | The periodic USB info page shows the interlocks and the warnings by name, and the first and second interlock with their UTC times. |
| R2 | `STATE:GENERAL` and `STATE:GENERAL:S` also give the interlocks and the warnings. The text is the same on the USB console and on the TCP CLI. No new command. |
| R3 | One table of bit names serves the info page and the CLI. A test checks the table against `apptypes.h` and `sce2_profile.rs`. |
| R4 | The print and the commands only read. The firmware never clears a WARNINGS or INTERLOCKS bit; only the operator Reset (command 5) clears them. |
| R5 | The help text of `STATE:GENERAL` and the datasheet agree with the output. |
| R6 | The stacks of the USB info task, the USB CLI task and the TCP CLI task stay above 25 % free after REGRESSION N5. |

## 3. Decisions (open: ask the user when the spec starts)

| ID | Subject | Options |
|---|---|---|
| IP1 | Format of the text | (a) **The hex value, then one line for each active bit with its name; "masked" for a bit that `INTERLOCKS_MASK` masks** (recommended: short, and the operator sees only what is active). (b) The names only. (c) A full table of all bits, 0 or 1. |
| IP2 | Content | (a) **`INTERLOCKS`, `WARNINGS`, the first and second interlock with their UTC times, and `INTERLOCKS_MASK`** (recommended: the order of the interlocks shows the cause). (b) `INTERLOCKS` and `WARNINGS` only. |
| IP3 | Commands (user direction 2026-12-24: extend the state commands, no new command) | (a) **`STATE:GENERAL` adds `INTERLOCKS`, `WARNINGS`, `FIRST_INTERLOCK` and `SECOND_INTERLOCK` as hex values after the 5 state numbers; `STATE:GENERAL:S` adds the name lines of IP1** (recommended: one line for scripts, one text for people). (b) Only `STATE:GENERAL:S` changes. |
| IP4 | Name table | (a) **One table in a new CM4 file (name, bit, interlock or warning), used by the info page and the CLI** (recommended: one place to change). (b) A string array in `console.c` only. |
| IP5 | A set bit with no name | (a) **Show "bit n"** (recommended: no bit is hidden). (b) Do not show it. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | USB info page with one interlock and one warning active | it shows only `Interlocks: <decimal>` and `Warnings: <decimal>` | it shows the names (IP1), and the first and second interlock with their times (IP2) |
| T2 | `STATE:GENERAL` and `STATE:GENERAL:S` on the USB console and on the TCP CLI: no interlock, one, two; then the Reset (command 5) | the commands give no interlock or warning | the same text on both interfaces; the values agree with the registers; after the Reset, no bit and no first or second interlock |
| T3 | A script compares the name table with `apptypes.h` and `sce2_profile.rs` | — (new table) | each bit has the same name in the three places |
| T4 | `stackrun.py` and `task-stats` after the boot and after N5 | — | the USB info, USB CLI and TCP CLI tasks keep more than 25 % free |
| T5 | REGRESSION C1, B2, N5 | — | pass, as on master |
| T6 | `help` shows the text of `STATE:GENERAL` | it says "a hex number" for decimal output | the text agrees with the output |

## 5. Targets

- [ ] **I0 – Confirm.** Run T1, T2 and T6 on master. Record the results.
- [ ] **I1 – Decisions** IP1–IP5, with the user.
- [ ] **I2 – Name table and state commands.** *Accept:* T2, T3, T6.
- [ ] **I3 – USB info page.** *Accept:* T1, T4.
- [ ] **I4 – Records.** Tracker, `FEATURES.md`, the datasheet (console table and command help), `REGRESSION.md` (console area), the heap diagram if a stack changes. *Accept:* T5.

## 6. Files

`CM4/application/source/console.c`, `CM4/application/source/application_commands.c`, a new CM4 file and header for the name table (add it to the generated makefiles in `CM4/Release_Combined` and tell the orchestrator), `Documents_Tools/dshub/sce2_profile.rs` only if T3 finds a different name, a test script in `Documents_Tools/test_scripts/`, the records of I4. Spec-only scripts and `logs/` in this folder.

**Other specs:** the draft spec `usb_console` also changes `console.c` (a deadlock of the info task). The orchestrator repairs a conflict at the rebase.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
