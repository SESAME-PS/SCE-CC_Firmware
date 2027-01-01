# Spec: consoles (USB deadlock, shared command interpreter, lost input)

**Status:** Done 2027-01-01. Draft 2026-12-15, extended 2026-12-24 with the findings F-H to F-K of the code review. Started from master `4503114` (version 0.33).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

F-F and F-G were found in [failure_hooks](../Done/failure_hooks/failure_hooks.md), section 7, in master b10c9df. F-H to F-K come from reading the code of master 2b8aca2 (2026-12-24); they are not confirmed on a board.

- **F-F: deadlock after an empty line.**
  - An empty line on the USB console calls `task_app_usb_info_pause()` (`CM4/application/source/console.c:81`), which calls `vTaskSuspend(xCreatedAppUSBInfoTask)`. A second empty line calls `vTaskResume`.
  - The USB Info task (`prvAppUSBInfoTask`, `console.c:247`) takes `UART_mutex` once each second, prints the live information page, then gives the mutex.
  - If the suspend comes while the USB Info task holds the mutex, the mutex stays taken. The USB CLI then waits for it with no time limit (`UART_mutex_take()`: `xSemaphoreTake(UART_mutex, ~0)`, `console.c:268`).
  - Result: the USB console is dead until a reset. `task-stats` showed USB Info "S" (suspended) and USB CLI "B" (blocked) (`failure_hooks/logs/t7_console_params.log`). The TCP CLI continues to work.
- **F-G: no answer after a flash (2026-12-15).** The USB console did not answer after a flash, with the failure_hooks build and with the master build. The TCP CLI worked (`failure_hooks/logs/usb_console_check.log`). The cause is not known: the host, the USB enumeration after the ST-LINK reset, or F-F. It was seen on one day only.
- **F-H: two consoles share one command interpreter with no lock.** The USB CLI (`console.c:178`) and the TCP CLI (`TCPConsole.c:266`) both call `FreeRTOS_CLIProcessCommand()`. This function keeps the command in progress in a static variable (`FreeRTOS_CLI.c:163`), so it is not safe for two tasks. Two commands at the same time can mix: one console can get the output of the other, or the next part of a command that it did not send. Commands with many output parts (`help`) have the largest risk.
- **F-I: a line of 60 characters has no end byte.** The USB input buffer has 60 bytes (`cmdUART_MAX_INPUT_SIZE`, `console.c:45`), and the check permits 60 characters (`console.c:215`). A full line has no zero at its end, so the interpreter reads past the buffer. The rest of a longer line is dropped with no message.
- **F-J: fast USB input loses characters.** `CDC_Receive_HS()` (`CM4/USB_DEVICE/App/usbd_cdc_if.c:276`) sends only the first byte of a USB packet, as a pointer to one static variable, in a notification that can be overwritten. A pasted command or a script that sends a line in one packet gives one character. The shared script `scripts/con.py` sends one character each 10 ms, so the tests do not show the fault.
- **F-K: the USB CLI waits for ever for the mutex, and the mutex is held during a complete command.** Each command output on the USB blocks the info page, and the reverse (see F-F).
- **Code review on master `4503114` (2027-01-01):**
  - **F-F, the cause above is not possible.** The USB CLI holds `UART_mutex` when it suspends the USB Info task (`console.c:160`, `console.c:183`), so the USB Info task cannot hold it then. The code in b10c9df was the same. USB Info "S" and USB CLI "B" is also the normal state with the page off and no input. The console did stop, so the cause is a different one.
  - **F-G, two candidates:** the CLI discards all input in the first 5 s after the start of the scheduler (`console.c:137`). A USB suspend stops the PHY clock (`usbd_conf.c:314`), and no code starts it again on a resume.
  - **F-H, one more effect:** a TCP client that leaves during an output keeps its command open. The next command on either console continues the old output.
  - **F-I:** the byte after the USB input buffer is the first byte of the output buffer, which is cleared before each command. A line of 60 characters can thus show no fault in this build. The TCP CLI already refuses a line of more than 59 characters.
  - **F-L (new): the USB output waits with no time limit.** If the host has the port open and does not read, the USB CLI waits for ever in `str_write()` and holds the mutex.
  - **F-M (new): the output buffer is used again before the USB has sent it.** `CDC_Transmit_HS()` keeps only a pointer. The next part of a command can overwrite the text that is not sent yet.
  - **F-N (new): CR and LF.** When F-J is corrected, a line with CR and LF gives an extra empty line, which switches the live page on.
  - **F-O (new, from the merge review and from me): a line is lost after "Console busy".** This fault was in the first version of the fix, not on master. Section 8.1.
- **Goal:** no sequence of console input can stop a console, lose input with no message, or change the output of the other console. The USB console answers after each flash and each reset.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | No task is suspended while it can hold `UART_mutex` or another mutex. |
| R2 | The USB CLI never waits with no time limit for a resource that another task holds. A time-out is counted and visible (`sys-stats` or the debug log). |
| R3 | The empty-line pause and resume of the live page work as today, as the operator sees them. |
| R4 | After a flash with the ST-LINK, after a system reset and after a power cycle, the USB console answers within 5 s of the USB enumeration (F-G). |
| R5 | REGRESSION C (console) gets a test for R1–R4 and R6–R8. |
| R6 | A command on one console never changes the output or the action of a command on the other console. |
| R7 | A line that is too long is refused with a message. No read or write goes past the input buffer (USB and TCP CLI). |
| R8 | A line that arrives in one USB packet, or at full USB speed, is read completely, or refused with a message. |

## 3. Decisions

**Made by the user on 2027-01-01, after the U0 results:**

| ID | Decision |
|---|---|
| UC1 | **(b)** Keep `vTaskSuspend`, always with `UART_mutex` taken first. If the CLI does not get the mutex, it does not switch the page. |
| UC2 | **(a), extended:** a limit of 2 s for the mutex ("console busy") and for the USB output (the rest of that output is dropped). `sys-stats` counts each time-out. |
| UC3 | F-G is closed as not repeated. Remove the 5 s at the start in which the CLI discards its input. T3 goes into the regression list. |
| UC4 | **(a)** One mutex for the interpreter, for the complete command. If a client is lost, the command runs to its end with no output. |
| UC5 | **(a)** A stream buffer. The next packet is accepted only when there is space. CR LF is one line end. |
| UC6 | **(a)** 59 characters on both consoles, and the message "Line too long". |

The options before the decision:

| ID | Subject | Options |
|---|---|---|
| UC1 | How the live page stops | (a) **A flag or a task notification. The USB Info task checks it after it gives the mutex, and then waits** (recommended: the task never stops while it holds the mutex). (b) Keep `vTaskSuspend`, but take `UART_mutex` before the suspend. (c) Remove the live page. |
| UC2 | Mutex wait in the USB CLI | (a) **A time limit (for example 2 s), then a count and a message "console busy"** (recommended). (b) No change after UC1 (a). |
| UC3 | F-G | (a) **First a test that repeats it (T3), then a fix in this spec if the cause is in the firmware** (recommended). (b) A separate spec. |
| UC4 | F-H, the lock | (a) **One mutex for the interpreter, held from the first part of a command to its last part, with a time limit and the message "console busy"** (recommended: small change). The TCP CLI must also release it when its client is lost in the middle of an output. (b) One task runs all commands from a queue. (c) A changed interpreter with its state in each console. |
| UC5 | F-J, the input path | (a) **A stream buffer from the USB interrupt to the CLI task, for all bytes of a packet; the next packet is accepted only when there is space** (recommended). (b) A larger static buffer with a counter. |
| UC6 | F-I, line length | (a) **The same maximum length on USB and TCP, and the message "line too long"** (recommended). (b) Only correct the end byte. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | USB console: send empty lines at random times for 10 minutes (a script; many of them while the page prints), then `task-stats` | the USB console stops answering; USB Info "S" and USB CLI "B" | the console answers each time; no task blocked on `UART_mutex` |
| T2 | Hold the mutex in a test build (`USB_CONSOLE_TEST` 1), then send a command on the USB console | the CLI waits for ever | the CLI gives "console busy" within the UC2 limit, and the counter goes up |
| T3 | 20 flashes with the ST-LINK, 20 system resets (`FW:RESET`) and 10 power cycles; after each one, send `help` on the USB console | at least one has no answer within 5 s | each one answers within 5 s |
| T4 | REGRESSION Base, Console (C1, C2) and the TCP CLI | — | pass |
| T5 | `help` in a loop on the USB console and on the TCP CLI at the same time, 5 minutes; compare each answer with the answer of one console alone | mixed or missing text | each answer is complete and correct, or "console busy" |
| T6 | T5, and the TCP client disconnects in the middle of the output, 50 times | — | the USB console still answers; the lock is free |
| T7 | Lines of 59, 60, 61 and 200 characters on both consoles | 60 characters: text past the buffer is read; longer: no message | 59 or the maximum works; longer: refused with a message |
| T8 | Send 200 different commands on the USB console, each line in one write | characters are missing | 200 correct answers |
| T9 | F-L: open the USB port, send `help` some times, do not read for 60 s; then read again. Examine the TCP CLI during this time. Then the same for a TCP client that does not read | the USB CLI blocks while the host does not read | both consoles answer after it, and the TCP CLI answers during it |
| T10 | F-G: USB suspend and resume from the host (autosuspend), then `help` | no answer after the resume | an answer after each resume |
| T11 | F-O: a test build. The TCP console holds the locks. On the USB console: a line, an empty line and three lines, each with CR, LF and CR LF; the LF of a CR LF alone; a part of a line. Then the next line | the next line has no answer | each line gets one answer or one "Console busy"; the next line has one answer |

T3 on a board with a J-Link uses the J-Link in place of the ST-LINK.

## 5. Targets

- [x] **U0 – Confirm.** Run T1, T3, T5, T7 and T8 on master. Record the results. (2027-01-01, section 7)
- [x] **U1 – Plan and decisions** UC1–UC6, with the user. (2027-01-01, section 3)
- [x] **U2 – Live page stop (UC1)** and the mutex time limit (UC2). *Accept:* T1, T2. (2027-01-01, section 8)
- [x] **U3 – F-G** (UC3). *Accept:* T3. (2027-01-01, section 8)
- [x] **U4 – Shared interpreter** (UC4). *Accept:* T5, T6. (2027-01-01, section 8)
- [x] **U5 – Input path and line length** (UC5, UC6). *Accept:* T7, T8. (2027-01-01, section 8)
- [x] **U6 – Records.** REGRESSION C, the tracker, `FEATURES.md` (if the console behaviour changes). *Accept:* T4. (2027-01-01, section 8)

## 6. Files

`console.c/.h` (the common part of both consoles), `usb_console.c/.h` (new, 2027-01-01, decision of the user: the USB console, moved out of `console.c`), `TCPConsole.c` (all in `CM4/application/`), `CM4/Core/Src/main.c` (start), `CM4/USB_DEVICE/App/usbd_cdc_if.c` (F-J), `CM4/application/source/taskstats.c` (counter), the USB device files only if U3 needs it (`CM4/USB_DEVICE/`), `Documents_Tools/specs/REGRESSION.md`, `Documents_Tools/features/FEATURES.md`. Scripts and `logs/` in this folder.

**Other specs:** `ps_commands` adds commands to the same interpreter. A changed stack or a new buffer also needs the heap diagram. Test switch: `USB_CONSOLE_TEST` in `Common/header/application_config.h`.

## 7. U0 results: before the fix (2027-01-01)

Master `4503114`, version 0.33 (clean build: CM7 2 and CM4 38 warnings), a board without the ANA board (UID 002E0025 3033510B 34323437), J-Link. Script: `test_scripts/usb_console_test.py`. No new crash record in any test.

| Test | Result | Finding | Log |
|---|---|---|---|
| T1 | 1320 empty lines in 10 min: the console answered all 282 checks. 487 more tries were necessary, because characters get lost while the page prints. Two failures at the end came from the script (corrected, then 135 empty lines in 60 s with 0 failures) | F-F not seen | `usb_empty_20270101_032146.txt`, `_033243.txt` |
| T2 | Test build of version 0.33 with the command `CON:HOLD`. The USB CLI waited for the full 10 s with no message and lost characters. The TCP CLI sent `REG:R 0 i`, and the board ran the `CON:HOLD` of the USB console in its place | **R2 fails; F-H is worse than expected:** a console can run the command of the other console | `usb_hold_20270101_115511.txt` |
| T3, reset | 20 of 20 answers, 4.86 to 4.88 s after the USB enumeration | F-G not seen | `usb_reset_20270101_033349.txt` |
| T3, flash | 20 of 20 answers with the correct version (0.32 and 0.33 in turn), 4.86 to 4.88 s | F-G not seen | `usb_flash_20270101_033726.txt` |
| T3, power | 7 of 7 measured cycles with an answer. 6 of them: 4.85 to 4.87 s. Cycle 7: 14.3 s, because the power was cut again after 4 s; about 4.9 s after the last enumeration. Only 7 of the 10 cycles were measured: the others were too short | F-G not seen | `usb_power_20270101_041910.txt` |
| T5 | 300 s: USB 893 correct and 1 wrong, TCP 1180 correct and 3 wrong (help text of the other console) | **F-H confirmed** | `usb_both_20270101_031641.txt` |
| T6 | 50 lost TCP clients: 4 of 50 next commands on the USB console and 5 of 50 on the TCP CLI gave the rest of the old `help` | **F-H confirmed** | `usb_lost_20270101_031331.txt` |
| T7 | USB: 60, 61 and 200 characters have no message; the CLI runs the first 60 characters. TCP: refused with a message. 60 characters showed no read past the buffer | **F-I confirmed** (no message, a cut line runs) | `usb_lines_20270101_031155.txt` |
| T8 | 0 of 200 correct answers for lines in one write, with CR and also with CR LF | **F-J confirmed** | `usb_packets_20270101_031209.txt` |
| T9 | 60 s with no read: the output waited 68 s. 3 of 30 `help` lines were answered. The TCP CLI stayed correct, and the USB console answered after the read | **F-L confirmed** | `usb_stall_20270101_031459.txt` |
| T10 | 10 of 10 answers after a USB suspend | the PHY clock is not the cause of F-G | `usb_resume_20270101_034857.txt` |

- **F-F:** not possible as written (section 1), and not seen.
- **F-G:** not seen in 47 restarts. The cause of 2026-12-15 stays unknown. The USB CLI discards all input for about 4.9 s after the enumeration.
- **F-K:** confirmed by the code and by T9 (the mutex is held while the output waits). T2 confirms it with a test build.
- **F-M, F-N:** from the code. F-N can only occur after the F-J fix.

## 8. Results after the fix (2027-01-01)

The same board and the same script as in section 7. CM7 2 and CM4 37 warnings (38 before). Two builds: **S** has the USB CLI stack of 320 words, **F** is the final build with 352 words. Nothing else is different between them.

| Test | Before | After | Build | Log |
|---|---|---|---|---|
| T1 | 282 checks answered, 487 more tries | 1908 empty lines in 10 min: 406 of 406 checks answered, 0 more tries. F: 60 s, 43 of 43 | S, F | `usb_empty_20270101_122827.txt`, `_135618.txt` |
| T2 | no message, a wait of 10 s | "Console busy" after 2.1 s (USB) and 2.0 s (TCP); the counter goes up; both consoles answer after it | S (test switch 1) | `usb_hold_20270101_121743.txt` |
| T3, reset | 20 of 20, 4.9 s | 20 of 20, 0.20 to 0.21 s. F: 5 of 5 | S, F | `usb_reset_20270101_123834.txt`, `_135720.txt` |
| T3, flash | 20 of 20, 4.9 s | 20 of 20, 0.20 to 0.21 s (S and F in turn) | S, F | `usb_flash_20270101_134746.txt` |
| T3, power | 7 of 7, 4.9 s | 10 of 10, 0.20 s. The first line of the log is a time-out of the script: no power cycle came in 30 minutes | F | `usb_power_20270101_143157.txt`, `_153133.txt` |
| T5 | 4 wrong answers in 300 s | 0 wrong in 300 s. F: 0 wrong in 60 s | S, F | `usb_both_20270101_122322.txt`, `_135512.txt` |
| T6 | 91 of 100 correct | 100 of 100 correct | S, F | `usb_lost_20270101_122001.txt`, `_135222.txt` |
| T7 | USB: no message | 59 characters run; 60, 61 and 200 are refused on both consoles | S, F | `usb_lines_20270101_121837.txt`, `_135056.txt` |
| T8 | 0 of 200 | 200 of 200 with CR, with CR LF, and in one paste of 2375 bytes | S, F | `usb_packets_20270101_121851.txt`, `_135111.txt` |
| T9, USB | the output waited 68 s | the rest of the output is dropped after 2 s; both consoles answer | S, F | `usb_stall_20270101_122129.txt`, `_135350.txt` |
| T9, TCP | not run | a TCP client that does not read: the USB console answers each command | S, F | `usb_stalltcp_20270101_122258.txt`, `_135449.txt` |
| T10 | 10 of 10 | 10 of 10 | F | `usb_resume_20270101_152902.txt` |

**One flash run failed for a tool fault** (`usb_flash_20270101_124036.txt`, 19 of 20): the J-Link did not connect to the core, so the image was not loaded, and version 0.32 answered. The script now finds this case and tries again.

**T4, regression:**
- C1, C2, `state_text.py help cmds page` (C4) and `history_test.py list` (C6): pass (S).
- `control_test.py usbtime`: the control is free after 899 s with no character (S).
- Ping 100 of 100 (S). N5 on F: 30 min, 0 errors, 0 of 357 470 pings lost, minimum free heap 113 856 B.
- `check_notify.py`: 0 faults. No new crash record.
- **Not run on this board:** the ADC calibrations, `SDRAM:TEST`, the change of the machine state and `state_text.py seq`. They need the ANA board or the state OFF. The parameter Save (`stackrun.py` T3d) needs the approval of the user. This spec does not change these functions.

**Stack:** N5 on S gave 71 of 320 words free for the USB CLI (22.2 %, the limit is 25 %). The user approved 352 words. On F: 103 of 352 words free (29.3 %). All other tasks are also above 25 %. Records: `stack_320_words.csv`, `stack_final.csv`, `n5.txt`, `boot_stats.txt`, `after_n5.txt`.

**Heap:** 672 B less at boot (144 128 → 143 456 B): the input buffer of 512 B, one mutex and the larger stack.

### 8.1 F-O: a line is lost after "Console busy"

- **Cause:** when the USB CLI did not get `UART_mutex`, it refused the input and then ignored all characters up to the next line end. If the refused input had no line end left, it ignored the **next** line, with no message. This is against R8.
- **When:** (1) a line with CR LF in one packet, with a hold of more than about 4 s; (2) the LF of a CR LF alone, with a hold of more than 2 s; (3) a part of a line, with a hold of more than 2 s.
- **Fix (`usb_console.c`, build G):** the LF of a CR LF is removed before the lock. Without the lock, the line keeps its characters, and only a complete line is refused. The state "ignore the rest of this line" is removed. After a first time-out in a line, the next wait is 200 ms.
- **What the operator sees:** characters that come while the console is busy can have no echo.

| Test | Before the fix (code of build F) | After the fix (build G) | Log |
|---|---|---|---|
| T11 | 8 checks failed: CR LF gave two "busy" and the next line was lost; the same for an empty line with CR LF, the LF alone, and a part of a line. CR and LF: pass | 0 checks failed | `usb_busy_20270101_164701.txt`, `_165057.txt` |
| T2 | 2.1 s (USB), 2.0 s (TCP) | 2.3 s (USB), 2.0 s (TCP) | `usb_hold_20270101_165307.txt` |
| T1, 60 s | 43 of 43 | 43 of 43 | `usb_empty_20270101_165821.txt` |
| T3, 5 resets | 0.2 s | 0.2 s | `usb_reset_20270101_165959.txt` |
| T5, 60 s | 0 wrong | 0 wrong | `usb_both_20270101_165715.txt` |
| T6 | 100 of 100 | 40 of 40 | `usb_lost_20270101_165923.txt` |
| T7 | pass | pass | `usb_lines_20270101_165356.txt` |
| T8 | 200 of 200 with CR and CR LF | 200 of 200 with CR, CR LF and LF; an empty line with LF switches the live page | `usb_packets_20270101_165411.txt` |
| T9 | pass | pass | `usb_stall_20270101_165553.txt`, `usb_stalltcp_20270101_165652.txt` |
| N5, 30 min | 0 errors, 0 pings lost | 0 errors, 0 of 359 238 pings lost, minimum free heap 115 288 B | `n5_line_fix.txt`, `after_n5_line_fix.txt` |
| Stack of the USB CLI | 103 of 352 words free (29.3 %) | 101 of 352 words free (28.7 %) | `stack_line_fix.csv` |

Not repeated on build G: the flash series, the power cycles, T10 and the control time-out. The fix does not change the USB start.

## 9. What a later change must keep

- Only a complete line can be refused. No state can make the console ignore later input (F-O).
- A task suspends the USB Info task only while it holds `UART_mutex` (UC1).
- All commands go through `console_run()` (`console.c`). A command with many output parts must always come to its end, also when the client is lost.
- `console.c` is the common part. `usb_console.c` and `TCPConsole.c` do not use each other.

## 10. Merge check

- **New source file:** `CM4/application/source/usb_console.c`. Add it to the CubeIDE build lists of the main checkout (`CM4/Release_Combined/objects.list` and `application/source/subdir.mk`), or let CubeIDE make them again.
- **Version:** not changed. A script that sends a line of more than 59 characters to the USB console now gets "Line too long".
- **Published copies to refresh:** the datasheet and the memory map (section 5).
- `task_files` names `console.c` in its tables: change these lines to the new files.
- Test switch `USB_CONSOLE_TEST` is 0.
