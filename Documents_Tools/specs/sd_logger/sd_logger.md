# Spec: SD card logger (real data and safe error handling, or removal)

**Status:** draft 2026-12-24. Decisions SD1–SD7 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change. **Decision SD1 comes first: if the user selects the removal, only the target S6 applies.**

## 1. Problem

Found in the code review of 2026-12-24. All facts are from reading the code of master 2b8aca2. No test with an SD card was done: no card was available (see also `rtc_timestamps` T2 and T3).

- **F1: the logger writes no data.** Each 2 s it writes the time and the fixed text "new log entry data..." (`generateLogEntry()`, `CM4/application/source/sdcard_logger.c:60`).
- **F2: the header line is from another product.** It names freezer temperatures, refrigerant pressures and a defrost heater, in Japanese (`headerString`, `sdcard_logger.c:25`).
- **F3: an error stops nothing.** `open_file()` and `write_line_to_file()` try again for ever. The task has the highest priority (`configMAX_PRIORITIES - 1`, `application_config.h:421`), above the Supervisor. A card that fails or is removed can take CPU time and fill the debug log. The wait of 100 ticks after each close limits the rate. `interlock_review` (IR12) gives the task a lower priority.
- **F4: a card that is inserted later is not used.** With no card 5 s after the boot, the task suspends itself for ever. The two timers continue to notify it each 2 s and each 2 h.
- **F5: a new file gets its first line two times.** `sdcard_logger_message_new_file` has no `break` after its first line, and the next case writes a line again (the comment calls the missing `break` intended).
- **F6: no space check.** Nothing checks the free space of the card or deletes old files.
- **F7: cost today.** The task holds a stack of 608 words (2432 bytes), also with no card.
- **F8: the card start can stop the board (misc_issues M22).** CM4 starts the card before the scheduler (`main.c`, `MX_SDMMC2_SD_Init_User()`). On 2026-12-27, a card that did not become ready held CM4 for about 37 s. CM7 waits only 10 s, then calls `Error_Handler()`: a reset loop. The board of this test is defective (M27), so the cause of the card fault is not sure. The long wait is in the code for each board.
- **Goal:** the SD card gives useful records of the operation with no risk for the control, or the firmware does not contain the logger.

## 2. Requirements (if the logger stays)

| ID | Requirement |
|---|---|
| R1 | Each line contains the UTC time and the real values of SD2. The header names each column with its unit, in English and ASCII. |
| R2 | A missing, full, slow, damaged or removed card never delays the Supervisor, the Machine task, the network or a parameter Save. |
| R3 | After an error, the logger tries again a limited number of times with a growing wait. Then it reports the error one time and stops until a card is inserted. |
| R4 | A card that is inserted during operation is used in less than 10 s. A card can be removed after a stop command with no lost line. |
| R5 | A power loss loses at most the lines of the last sync time (SD4), and the file system stays readable. |
| R6 | The logger keeps a minimum of free space (SD5). |
| R7 | The operator can read the state of the logger: off, no card, running, error, full. |
| R8 | An interlock writes a line at once, with the names of the interlocks. |
| R9 | A card that does not become ready never delays the start of the board. It gives only a warning. |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| SD1 | Keep the logger? | (a) **Keep it and make it useful, if the hardware of the product has an SD card socket** (recommended only in this case). (b) Remove the task and its timers: frees at least 2.4 KB of heap. FatFs also goes if the file commands of the CLI (`filemanager.c`) go too. (c) Keep the code, but do not create the task without a build switch. |
| SD2 | Columns | (a) **Machine state, interlocks, warnings, setpoint, V_PS, I_PS, V_DC_LINK, duty, temperature** (recommended start list). (b) The user gives a list. (c) The registers that a parameter selects. |
| SD3 | Interval | (a) **A parameter, default 2 s; 0 turns the logger off** (recommended; it changes the stored layout). (b) Fixed 2 s. |
| SD4 | Sync | (a) **Each 10 s and at each interlock** (recommended: fewer writes to the card). (b) After each line, as today. |
| SD5 | Full card | (a) **Delete the oldest log file of this logger** (recommended). (b) Stop and report. The logger never deletes other files. |
| SD6 | New file | (a) **Each day at 00:00 UTC and at each boot** (recommended). (b) Each 2 h, as today. |
| SD7 | Reading the files | (a) **Remove the card and read it on a computer** (recommended). (b) Also over the network: a separate spec. |

## 4. Tests

All tests need a board with an SD card socket and a FAT32 card.

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Run for 10 minutes, read the card on a computer | "new log entry data..." and the old header | the real values; they agree with `dsreg.py` at the same time |
| T2 | Boot with no card, then insert one | no file | a file with lines in 10 s |
| T3 | Remove the card during a write; insert it again | error loop in the debug log; CPU time of the task | one error report, then R3 and R4; the 100 Hz Supervisor rate does not change |
| T4 | A card with write protection, a full card, a card with no file system | — | the state of R7; no loop |
| T5 | Cut the power 20 times during the log | — | the file system is readable; at most the time of SD4 is lost |
| T6 | A soft interlock during the log | no line at the interlock | a line with the name and the time |
| T7 | N5 and a Save of a set with the logger on | — | 0 errors; the stack keeps at least 25 % free |
| T8 | RS1–RS3 from `rtc_timestamps` (section "Tests from other specs") | — | pass; record the result in that spec too |
| T9 | REGRESSION Base, Machine states, Parameters, RTC | — | pass |
| T10 | Start the board with a card that does not become ready (a bad card, or a forced answer in a test build), with a good card and with no card. Use a good board | the board does not start (seen one time on a defective board, M22) | the board starts in the normal time in each case; the bad card gives a warning |

**Tests from other specs**

Moved here from [rtc_timestamps](../Done/rtc_timestamps/rtc_timestamps.md) by the user on 2026-12-27. That spec wrote the code (its target S2f), but no test with a card was done. All three tests need an SD card that starts (misc_issues M22). RS1 and RS2 also need a board with a working RTC. The shared script `test_scripts/rtc_stamps.py` has no SD step yet.

| ID | Source | Test | Passes if |
|---|---|---|---|
| RS1 | T2 | Write a new file, read its date on a computer | the FAT date agrees with the UTC time, ± 2 s |
| RS2 | T3 | Read a new log line and the file name | the time in each line is correct, ± 1 s; the file name is `YYYYMMDD_HHMMSS.csv` |
| RS3 | T7, SD part | The same files with the time not set | the file name is `NOTSET_<uptime>.csv`, each line starts with `NOTSET +<uptime>`, the FAT date is 0 (1980-01-01) |

Moved here from [interlock_review](../Pending/interlock_review/interlock_review.md) by the user on 2026-12-28. That spec gave the logger task a priority below the Supervisor (IR12, commit `903b73b`), but no test with a card was done. The test needs an SD card that starts (misc_issues M22).

| ID | Source | Test | Passes if |
|---|---|---|---|
| RS4 | N4, IR12 | Make an SD card fault while the logger writes (for example, remove the card). During the fault, set the soft interlock. Do this on the build before `903b73b` (task priority 12) and on master | before: the Supervisor stops during the wait of the SD driver, and the interlock comes late or not at all. Master: the Supervisor stays at 100 Hz, and the interlock stops the outputs as fast as without the fault |

**CAUTION:** do RS4 with the power supply off. On the build before `903b73b`, a card fault can stop the interlock checks.

If a decision of this spec changes the file name or the line format (SD2, SD6), change the limits of RS2 and RS3 too.

## 5. Targets

- [ ] **S0 – Confirm.** Check the facts on the latest master. Ask the user for SD1 and for a board with a card. Run T1–T4 on master.
- [ ] **S1 – Plan and decisions** SD1–SD7, with the user.
- [ ] **S2 – Error handling and card detection.** Start the card in the logger task, after the scheduler, with a time limit (F8). *Accept:* T2, T3, T4, T10, RS4.
- [ ] **S3 – Data, header and files.** *Accept:* T1, T5, T6, T8.
- [ ] **S4 – State for the operator** (R7). *Accept:* T4.
- [ ] **S5 – Records.** Tracker, `FEATURES.md`, the datasheet, `REGRESSION.md`, the heap diagram. *Accept:* T7, T9.
- [ ] **S6 – Removal** (only for SD1 b). Remove the task, the timers and the start of the card in `main.c` (F8), and FatFs with the SDMMC set-up if the user also removes the file commands (`filemanager.c`); correct the documents and `rtc_timestamps` and `interlock_review` (RS1–RS4 no longer apply). *Accept:* a clean build, T9, T10, and the heap gain is measured. If the file commands stay, their card start needs a time limit too.

## 6. Files

`CM4/application/source/sdcard_logger.c`, `CM4/application/header/sdcard_logger.h`, `CM4/application/source/FreeRTOSTimer.c`, `filemanager.c`, `registers.c` (R7), `Common/header/application_config.h`, `CM4/FATFS/`, `CM4/Core/Src/main.c`, `Documents_Tools/heap_diagram/heap_section.py`, the records of S5.

**Other specs:** `interlock_review` changes the priority of the task (IR12): start after its merge. `log_dump_source` is about the log dumps on the TCP CLI, not about the SD card.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
