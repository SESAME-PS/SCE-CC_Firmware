# Spec: simple source files for the application tasks

**Status:** Draft, 2026-12-31. No code changed.
**Can start now:** `task_messages` changed most of these files, and it is in master since 2027-01-01. Its remaining tests with a real output voltage are open (Pending).

**Request of the user:** "create a draft spec to really simplify the implementation of the various applications tasks. [...] not the tasks, rather the files containing the tasks."

**In scope:** the source files that contain the tasks of CM4.
**Not in scope:** the tasks themselves. Their number, names, priorities, stacks, messages and behaviour stay the same.

## 1. Problem

A reader who wants to know what one task does must read too much, and must look in too many places.

The numbers are from the branch of `task_messages` on 2026-12-31, before its merge. S0 measures them again on master. Since version 0.34 (spec `usb_console`), `console.c` is only the common part of both consoles (about 80 lines), and the USB console is in `usb_console.c` (about 740 lines). Where this spec names `console.c` with the USB tasks, read `usb_console.c`. "Code" has no comments and no empty lines. "Public" is the number of functions that are not `static`.

| File | Lines | Code | Functions | Public | Own includes | Test code (lines) |
|---|---|---|---|---|---|---|
| `control_panel.c` | 2934 | 2509 | 110 | 1 | 19 | 0 |
| `flash_store.c` | 1231 | 983 | 61 | 25 | 20 | 301 |
| `fw_update.c` | 964 | 746 | 46 | 16 | 16 | 127 |
| `ana18b.c` | 874 | 596 | 40 | 18 | 16 | 0 |
| `console.c` | 635 | 445 | 15 | 3 | 22 | 11 |
| `ps.c` | 572 | 379 | 23 | 8 | 14 | 0 |
| `logger.c` | 531 | 416 | 10 | 4 | 12 | 0 |
| `supervisor.c` | 487 | 335 | 17 | 4 | 21 | 27 |
| `machine.c` | 409 | 297 | 31 | 9 | 11 | 0 |
| `TCPConsole.c` | 371 | 171 | 3 | 2 | 12 | 0 |
| `TCPDebugLog.c` | 312 | 147 | 4 | 3 | 13 | 34 |
| `sdcard_logger.c` | 295 | 213 | 8 | 1 | 8 | 0 |
| `LED.c` | 109 | 77 | 5 | 3 | 6 | 0 |
| **All 13 files** | **9724** | **7314** | | | | **500** |

### Facts

From the code only. S0 confirms each one before a change.

- **F1 – One file has many jobs.**
  - `control_panel.c`: key input, screen output, control rights, commands, value fields, dialogs, drawing of the pages, and the TCP session.
  - `flash_store.c`: the load at the boot, Save and Load, names of the sets, the flash requests of the firmware update, and test commands.
  - `fw_update.c`: the download protocol, the install, the bank swap, the check at the boot, console commands, and test commands.
  - `ana18b.c`: the I2C pins and their recovery, two chip drivers, the switch logic, and the task.
  - `usb_console.c` (`console.c` before 0.34): the USB console task, the USB info task, the UART output, the statistics page, and its own `sprintf()`.
- **F2 – Test code is mixed with product code.** 500 lines in `flash_store.c`, `fw_update.c`, `supervisor.c`, `usb_console.c` and `TCPDebugLog.c` are in test switches. In `flash_store.c`, this is 24 % of the file.
- **F3 – Some functions are too long to read at once.** Lines of code: `prvLogDumpTask()` 215, `prvTCPCommandInterpreterTask()` 128, `_os_show_statistics()` 109, `ana18b_pass()` 94, `prvAppUSBCLITask()` 86, `input_byte()` 84, `serve()` 82, `prvSupervisorTask()` 80.
- **F4 – Code that does not run.**
  - `prvLoggerTask()` (94 lines of code) in `logger.c`: nothing calls `task_app_logger_create()`.
  - `readInputs()` in `supervisor.c`: its contents are off (`PS_PINS_ASSIGNED`).
  - 14 `.bak` files are in git, three of them next to the task files (misc_issues M19).
- **F5 – No common sequence in a file.** The task function is near the end in most files, but at the start of `logger.c` and `LED.c`. In `machine.c` and `supervisor.c`, some functions for other tasks come after it.
- **F6 – The work of a message is in different places.** `machine.c` has one function for each message. In `prvSupervisorTask()`, the full 100 Hz check is inside the `switch`. In `prvPSTask()`, the Reset is.
- **F7 – The same code is there more than once.** `above()` is in `ps.c` and in `supervisor.c`. Three tasks have the same functions for their state and its text. Each create function has the same steps.
- **F8 – The state of a task is in many separate variables.** `flash_store.c` has 23 variables at file level that are not constant, and `ana18b.c` has 13. A reader cannot see which ones other tasks read.
- **F9 – Comments tell the history.** Many comments name a spec and a decision number, for example "(TM16)" or "(IR8)". The reader must open a different document to understand them.

## 2. Requirements

- **R1** The behaviour stays the same: states, times, replies, registers, parameters, console texts, ports, data in the flash.
- **R2** A reader finds the work of a task in one file, and can read the task function on one screen.
- **R3** All task files have the same sequence (section 3).
- **R4** The code gets smaller or stays the same. A split alone is not a simplification.
- **R5** No new layer: no framework, no task class, no macro that hides a function or a `switch`.
- **R6** The safety functions do not become slower: stop times, heartbeat, direct stop of the Supervisor, crash path.
- **R7** No stack goes below 25 % free. The flash and the RAM do not grow by more than 1 KB in total.
- **R8** The history of each function stays readable in git: one step moves code, and a different step changes it.

## 3. Proposed layout of a task file (decision TF1)

1. **Head comment, 15 lines at most:** the job of the task, what wakes it, what it owns.
2. Includes, only those that the file uses.
3. Constants.
4. **State of the task:** one `static` structure `m`. The values that other tasks read are in a separate part with a comment.
5. The work, one function for each message, in the sequence of the `switch`.
6. **The task function:** the start, then `task_receive()` and a `switch` with one call for each message.
7. The create function.
8. The functions for the other tasks, all in one place.

Limits for new and changed code: about 500 lines in a file, about 60 lines of code in a function. A table can be longer. These are guides, not a reason to cut a clear function into pieces.

## 4. Proposed files

| Now | Proposed | Contents |
|---|---|---|
| `control_panel.c` | `control_panel.c` | TCP session, control rights, commands, task |
| | `panel_input.c` | bytes → keys |
| | `panel_screen.c` | cells, boxes, output to the client |
| | `panel_fields.c` | the value fields: read, check, write |
| | `panel_pages.c` | the pages and the dialogs |
| `flash_store.c` | `flash_store.c` | boot load, Save, Load, names, task |
| | `flash_store_fw.c` | the flash requests of the firmware update, the crash log and the history |
| | `flash_store_test.c` | the test commands (see TF3) |
| `fw_update.c` | `fw_update.c` | state, apply, rollback, boot check, task |
| | `fw_download.c` | the protocol and the checks of the image |
| | `fw_install.c` | erase, program and check of the other bank |
| | `fw_update_test.c` | the test commands (see TF3) |
| `ana18b.c` | `ana18b.c` | switches, state of the board, task |
| | `ana18b_i2c.c` | pins, bus recovery, TCA9555, TMP117 |
| `supervisor.c`, `ps.c`, `machine.c`, `LED.c` | the same file | only the layout, F6 and F7 |
| `TCPConsole.c`, `TCPDebugLog.c` | the same file | layout, shorter task function |
| `usb_console.c`, `logger.c`, `sdcard_logger.c` | see TF5 | other specs change them (`usb_console` is finished) |

## 5. Decisions (options, recommendation first)

| No. | Question | Options |
|---|---|---|
| **TF1** | One layout for all task files? | (a) **Yes, as in section 3.** (b) Only the split of the large files. |
| **TF2** | How far does the simplification go? | (a) **Move, delete, and simplify inside a file, with the same behaviour.** (b) Only move and delete: the smallest risk, but the long functions stay. (c) Also new behaviour: not recommended, it needs its own specs. |
| **TF3** | Test code in the product files? | (a) **Into separate `*_test.c` files. The product file has at most one line that calls it.** (b) Delete it, and take it from git when a test needs it. (c) Into patches, as `stop_test.patch`: a patch breaks when the code changes. |
| **TF4** | Folders? | (a) **Keep all files in `source/`.** (b) One folder for each task: clearer, but the CubeIDE project, the build folders and the check scripts must change. |
| **TF5** | Files of other draft specs: `logger.c` (`log_dump_source`), `sdcard_logger.c` (`sd_logger`), `usb_console.c` (the spec `usb_console` is finished, so this file can be in this spec now) | (a) **Leave them out. Each of these specs uses the layout when it runs.** (b) Do them here, and change these drafts. |
| **TF6** | Same small functions in more than one file (F7)? | (a) **One place for `above()` and `below()`, and one for the state texts.** (b) Leave them. |
| **TF7** | Numbers of specs in the comments (F9)? | (a) **Write the reason in the comment, and name the spec only in the head comment.** (b) Leave them. |
| **TF8** | Commits? The rule is one commit for each finished spec. | (a) **One commit for the moves and one for the changes (R8). This needs the permission of the user.** (b) One commit: `git blame` then shows this spec for each moved line. |
| **TF9** | The `.bak` files (M19)? | (a) **Delete all 14 here.** (b) Leave them in misc_issues. |

## 6. Tests

| Test | What | Pass |
|---|---|---|
| **T1** | Measure the table of section 1, F1 to F9 and the image size on master. Put the counter into `Documents_Tools/test_scripts/` as `check_task_files.py` | the facts are confirmed or corrected |
| **T2** | After each step that only moves code: compare the program before and after, function by function (disassembly without addresses) | only differences with an explanation, for example a function that is not `inline` any more |
| **T3** | Clean build of both cores, and one build with each test switch on | no new warnings; each test build still compiles |
| **T4** | The computer tests: Machine rules, messages, history, control panel | the same results as before |
| **T5** | The static checks: ownership, notify, machine states, bit names, ports, control. Correct the file names in them | pass. Each script still finds an error that is put in on purpose |
| **T6** | Stop times and hang tests on a board, 1.0 V, 100 runs before and after | not slower than before (R6) |
| **T7** | The control panel on a board: each page, field and dialog, compared with pictures from before | the same pictures |
| **T8** | Firmware update: download, apply, rollback, a download that stops, two clients | pass |
| **T9** | Save, Load, names, load at the boot, a power cut during a Save | pass; the stored sets of the old build still load |
| **T10** | ANA board: I2C fault, power loss, both calibrations | the same behaviour and times |
| **T11** | The REGRESSION lists of the changed areas, then N5 (30 minutes) with stacks and heap | pass; R7 |

T2 is the main protection: it finds a mistake in a move without a board.

## 7. Targets

Each target ends with T2 to T5, and with its board tests.

- [ ] **S0 – Measure and plan:** T1, the pictures for T7, the times before for T6. The user decides TF1 to TF9.
- [ ] **S1 – Delete and separate:** test code (TF3), code that does not run, `.bak` files. *Accept:* T2, T3.
- [ ] **S2 – `control_panel.c`:** the largest file and no safety function, so it is the first split. *Accept:* T7.
- [ ] **S3 – `flash_store.c` and `fw_update.c`.** *Accept:* T8, T9.
- [ ] **S4 – `ana18b.c`, `TCPConsole.c`, `TCPDebugLog.c`, `LED.c`.** *Accept:* T10.
- [ ] **S5 – `supervisor.c`, `ps.c`, `machine.c`:** the safety files are last, with small changes only. *Accept:* T6.
- [ ] **S6 – Close:** T11, the layout as a rule in `Documents_Tools/task_communication.md` ("A new task"), all records.

**Stop rule:** if a target does not make its file easier to read, or if T2 shows a difference with no explanation, take the change back.

## 8. Risks

| Risk | Protection |
|---|---|
| A mistake in a safety function | S5 is last; T2 and T6 |
| Static data becomes visible to other files after a split | one private header for the files of one task; the public header does not change |
| Conflicts with other specs in the same files | do not run `client_control`, `core_supervision` or `ps_commands` at the same time |
| A new or renamed source file is not in the build | one line for each file in `CM4/sources.list`, in the sequence of CubeIDE (by folder, then by file name); then `scripts/check_all.sh --ide` |
| Check scripts and documents name the old files | T5; search for each old file name at the end |

## 9. Files

- **Code:** the task files of section 4 and their headers, new files as proposed, `.bak` files.
- **Tests and scripts:** `Documents_Tools/test_scripts/` (names of files, `check_task_files.py`), `REGRESSION.md` if a name changes.
- **Documents:** `Documents_Tools/task_communication.md` (it comes to master with task_messages), tracker, misc_issues (M19). The memory map only if the layout changes. The feature list and the datasheet need no change, because the behaviour stays.
