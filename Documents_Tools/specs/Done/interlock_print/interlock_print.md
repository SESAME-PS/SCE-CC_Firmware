# Spec: interlocks and warnings by name on the console and the CLI

**Status:** Closed by the user on 2026-12-24, with the remaining tests of section 7 left open. Merged as `057652c`. The user made the decisions IP1–IP5 and approved the plan on 2026-12-24.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change.

## 1. Problem

- **Facts (checked on master 170b3ed):**
  - The periodic USB info page (`_os_show_statistics()`, `CM4/application/source/console.c`) prints the interlocks and the warnings only as decimal numbers: `Interlocks: %lu` and `Warnings: %lu`. The operator must decode the bits by hand.
  - The info page does not show `FIRST_INTERLOCK`, `SECOND_INTERLOCK` (`ds_sce2_cc_registers.h:40-41`, set in `storeInterlockOrder()`, `supervisor.c`) or the parameter `INTERLOCKS_MASK` (`ds_sce2_cc_parameters.h:43`).
  - The bit names exist only as `#define` lines in `Common/header/apptypes.h:155-180`: 11 interlock bits (0, 1, 2, 5, 6, 7, 8, 9, 11, 13, 15) and 12 warning bits (0–11). No table of names is in the firmware. The DSHub builder `Documents_Tools/dshub/sce2_profile.rs` has its own copy of the names.
  - No CLI command reads the interlocks or the warnings. `STATE:GENERAL` and `STATE:GENERAL:S` (`application_commands.c:149-165`) give only the states of the tasks.
  - The help text of `STATE:GENERAL` says "a hex number", but the output is 5 decimal numbers (`application_commands.c`, `prvGeneralStateReadCommand`). The datasheet repeats the wrong text.
  - The USB console (`console.c`) and the TCP CLI on port 2008 (`TCPConsole.c`) use the same FreeRTOS+CLI command list. A change to a command applies to both.
  - No script parses the output of `STATE:GENERAL` or `STATE:GENERAL:S`. `test_scripts/stackrun.py:298` only sends them.
  - `setInterlock()` (`supervisor.c`) applies `INTERLOCKS_MASK` before it sets a bit. Thus a masked interlock does not get into `INTERLOCKS`, `FIRST_INTERLOCK` or `SECOND_INTERLOCK`.
  - Both consoles give the CLI a buffer of 2048 characters (`cmdUART_MAX_OUTPUT_SIZE`, `cmdMAX_OUTPUT_SIZE`). `configCOMMAND_INT_MAX_OUTPUT_SIZE` (400) sets only the internal buffer of FreeRTOS+CLI, which no code uses. One reply can hold the full text.
  - The USB driver sends directly from the caller's buffer (`CDC_Transmit_HS`). A buffer must not change until the next write is accepted.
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

## 3. Decisions (made by the user, 2026-12-24)

| ID | Subject | Decision |
|---|---|---|
| IP1 | Format of the text | The hex value, then one line for each active bit with its number and name. The "masked" mark of the draft is removed, because a masked interlock does not get into `INTERLOCKS`. |
| IP2 | Content | `INTERLOCKS`, `WARNINGS`, the first and second interlock with their UTC times, and one line `Disabled:` with the names of the interlocks that `INTERLOCKS_MASK` disables. |
| IP3 | Commands | `STATE:GENERAL` adds `INTERLOCKS`, `WARNINGS`, `FIRST_INTERLOCK` and `SECOND_INTERLOCK` as hex values after the 5 state numbers. `STATE:GENERAL:S` adds the text of IP1 and IP2. No new command (user direction). |
| IP4 | Name table | One table in a new CM4 file, used by the info page and the CLI. The names are the DSHub names (`sce2_profile.rs`). |
| IP5 | A set bit with no name | Show the bit number and "(unknown)". |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | USB info page with one interlock and one warning active | it shows only `Interlocks: <decimal>` and `Warnings: <decimal>` | it shows the names (IP1), and the first and second interlock with their times (IP2) |
| T2 | `STATE:GENERAL` and `STATE:GENERAL:S` on the USB console and on the TCP CLI: no interlock, one, two; then the Reset (command 5) | the commands give no interlock or warning | the same text on both interfaces; the values agree with the registers; after the Reset, no bit and no first or second interlock |
| T3 | A script compares the name table with `apptypes.h` and `sce2_profile.rs` | — (new table) | each bit of `apptypes.h` is in the table with its macro, and its name is the name in `sce2_profile.rs` |
| T4 | `stackrun.py` and `task-stats` after the boot and after N5 | — | the USB info, USB CLI and TCP CLI tasks keep more than 25 % free |
| T5 | REGRESSION C1, B2, N5 | — | pass, as on master |
| T6 | `help` shows the text of `STATE:GENERAL` | it says "a hex number" for decimal output | the text agrees with the output |

**Tests from other specs**

| From | Test (part of T2) | Pass |
|---|---|---|
| rtc_timestamps OI4 | Command 4 gives the first interlock. Some seconds later, write `V_PS_INTERLOCK_VAL` below `V_PS_MEAS` (live, no Save) for the second one. The supervisor checks the limits in its states ON (from the boot) and INTERLOCK, so the machine can stay in OFF. Write the old limit back before the Reset. | `SECOND_INTERLOCK_TIME` within 1 s of the host; both times stay; command 5 clears both |

## 5. Targets

- [x] **I0 – Confirm.** Run T1, T2 and T6 on master. Record the results. (2026-12-24)
- [x] **I1 – Decisions** IP1–IP5, with the user. (2026-12-24)
- [x] **I2 – Name table and state commands.** *Accept:* T2, T3, T6. (2026-12-24)
- [x] **I3 – USB info page.** *Accept:* T1, T4. (2026-12-24)
- [x] **I4 – Records.** Tracker, `FEATURES.md`, the datasheet (console table and command help), `REGRESSION.md` (console area), the heap diagram if a stack changes. *Accept:* T5.

## 6. Files

`CM4/application/source/console.c`, `CM4/application/source/application_commands.c`, the new files `interlock_text.c` and `interlock_text.h` on CM4 (add `interlock_text.c` to the generated makefiles in `CM4/Release_Combined` and tell the orchestrator), `Documents_Tools/dshub/sce2_profile.rs` only if T3 finds a different name, test scripts in `Documents_Tools/test_scripts/`, the records of I4. Spec-only scripts and `logs/` in this folder.

**Other specs:** the draft spec `usb_console` also changes `console.c` (a deadlock of the info task). The orchestrator repairs a conflict at the rebase.

## 7. Results

Board: no ANA board and no SD card. Before: build 8d18b477 (the firmware code of master 170b3ed). After: build 71b86c7a (md5 of the CM4 hex).

| Test | Before | After |
|---|---|---|
| T1 info page | `Interlocks: 32772`, `Warnings: 256`: no names, no order, no times (0 of 46 pages agree) | names, order, times and disabled interlocks agree with the registers on each page (34 of 34). **PASS** |
| T2 commands | `20 0 0 0 20` and the 5 task states: no interlock or warning | the same text on USB and TCP, equal to the registers, with no, one and two interlocks and after the Reset. **PASS** (two runs) |
| T3 names | no table | 11 interlock and 12 warning bits, the same in the three places. **PASS** |
| T6 help | "Get a hex number", output decimal | the help gives the fields and their format. **PASS** |
| rtc_timestamps OI4 | `SECOND_INTERLOCK_TIME` +0.225 s from the host; it stays; command 5 clears both times. **PASS** | −0.091 s; the same. **PASS** |
| Host test | — | a bit with no name, no and all disabled interlocks, each buffer size from 1. The longest text now possible has 875 characters. **PASS** (ASan, UBSan) |
| T4 stacks | N5 of earlier specs (heap diagram): USB CLI 85 of 320 words free (26.6 %), TCP CLI 146 of 352 (41 %), USB Info 139 of 384 (36 %) | after `stackrun.py` and N5: USB CLI 85 (26.6 %), TCP CLI 129 (36.6 %), USB Info 131 (34.1 %). Each task has at least 25 % free (lowest: IP-task 25.4 %, as before). **PASS** |
| T5 C1, C2, B2, N5 | — | C1: complete output, no "not recognised". C2: `emptyline` and `longline` pass. B2: 100 of 100. N5: 0 errors, ping loss 0 % of 342 343, 4 209 of 4 209 UDP bursts full, minimum free heap 122 152 B. No new crash record. **PASS** |
| Build (B1) | warnings CM7 2, CM4 41; CM4 text 238 660 B | warnings the same; text 240 284 B (+1 624 B); data and bss the same. After the rebase to master 2809244 (comments only) the CM4 binary is the same, byte for byte. **PASS** |

The V_PS interlock came from a live write of `V_PS_INTERLOCK_VAL` (6.0 V → −1.0 V, no Save). The script wrote 6.0 V back and read it again.

**Remaining tests**
- `stackrun.py` T3d (Save and Load), T3e (ADC calibration) and T3g (firmware download) were not run: no Save was approved, there is no ANA board for the calibration, and a download was not in the plan. The changed code does not run in these steps.
- Interlocks other than the soft and the V_PS interlock did not trip on the board (no source). The host test and T3 check their names. The test T11 of the spec `interlock_review` causes each interlock that stays.

**Findings**
- **F1 – Not confirmed: damaged lines on the info page.** `_os_show_statistics()` writes the UTC time line into the buffer that the USB driver possibly still sends. On master, 0 of 46 pages had a lost or double line. No change. (The same case for the `Warnings` line is gone, because the new text uses the other buffer.)
- **F2 – The test dashboard can take the TCP CLI session over** (the same host replaces its old session). Two replies were empty in I0. `state_text.py` now runs the step again if a TCP reply is empty.

Records in `logs/`: `state_text_20261224_171122.txt` (before), `state_text_20261224_171345.txt` and `state_text_20261224_171747.txt` (after), `host_test_interlock_text.txt`, `build_71b86c7a.csv` and `stack_table.txt` (stacks), `n5_netstress.txt`, `c1_consoles.txt`, `b2_ping.txt`. The host test is in `host_test/` (`bash run.sh`).
