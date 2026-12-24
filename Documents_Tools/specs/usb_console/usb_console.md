# Spec: consoles (USB deadlock, shared command interpreter, lost input)

**Status:** draft 2026-12-15, extended 2026-12-24 with the findings F-H to F-K of the code review. Decisions UC1–UC6 are open. No target has started.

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

## 3. Decisions (open)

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

## 5. Targets

- [ ] **U0 – Confirm.** Run T1, T3, T5, T7 and T8 on master. Record the results.
- [ ] **U1 – Plan and decisions** UC1–UC6, with the user.
- [ ] **U2 – Live page stop (UC1)** and the mutex time limit (UC2). *Accept:* T1, T2.
- [ ] **U3 – F-G** (UC3). *Accept:* T3.
- [ ] **U4 – Shared interpreter** (UC4). *Accept:* T5, T6.
- [ ] **U5 – Input path and line length** (UC5, UC6). *Accept:* T7, T8.
- [ ] **U6 – Records.** REGRESSION C, the tracker, `FEATURES.md` (if the console behaviour changes). *Accept:* T4.

## 6. Files

`CM4/application/source/console.c`, `CM4/application/header/console.h`, `CM4/application/source/TCPConsole.c`, `CM4/USB_DEVICE/App/usbd_cdc_if.c` (F-J), `CM4/application/source/taskstats.c` (counter), the USB device files only if U3 needs it (`CM4/USB_DEVICE/`), `Documents_Tools/specs/REGRESSION.md`, `Documents_Tools/features/FEATURES.md`. Scripts and `logs/` in this folder.

**Other specs:** `ps_commands` adds commands to the same interpreter. A changed stack or a new buffer also needs the heap diagram. Test switch: `USB_CONSOLE_TEST` in `Common/header/application_config.h`.
