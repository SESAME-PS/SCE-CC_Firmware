# Spec: USB console deadlock and no answer after a flash

**Status:** draft 2026-12-15. Decisions UC1–UC3 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

Found in [failure_hooks](../Done/failure_hooks/failure_hooks.md), section 7 (findings F-F and F-G). Both are in master b10c9df.

- **F-F: deadlock after an empty line.**
  - An empty line on the USB console calls `task_app_usb_info_pause()` (`CM4/application/source/console.c:81`), which calls `vTaskSuspend(xCreatedAppUSBInfoTask)`. A second empty line calls `vTaskResume`.
  - The USB Info task (`prvAppUSBInfoTask`, `console.c:247`) takes `UART_mutex` once each second, prints the live information page, then gives the mutex.
  - If the suspend comes while the USB Info task holds the mutex, the mutex stays taken. The USB CLI then waits for it with no time limit (`UART_mutex_take()`: `xSemaphoreTake(UART_mutex, ~0)`, `console.c:268`).
  - Result: the USB console is dead until a reset. `task-stats` showed USB Info "S" (suspended) and USB CLI "B" (blocked) (`failure_hooks/logs/t7_console_params.log`). The TCP CLI continues to work.
- **F-G: no answer after a flash (2026-12-15).** The USB console did not answer after a flash, with the failure_hooks build and with the master build. The TCP CLI worked (`failure_hooks/logs/usb_console_check.log`). The cause is not known: the host, the USB enumeration after the ST-LINK reset, or F-F. It was seen on one day only.
- **Goal:** no sequence of console input can stop the USB console, and the USB console answers after each flash and each reset.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | No task is suspended while it can hold `UART_mutex` or another mutex. |
| R2 | The USB CLI never waits with no time limit for a resource that another task holds. A time-out is counted and visible (`sys-stats` or the debug log). |
| R3 | The empty-line pause and resume of the live page work as today, as the operator sees them. |
| R4 | After a flash with the ST-LINK, after a system reset and after a power cycle, the USB console answers within 5 s of the USB enumeration (F-G). |
| R5 | REGRESSION C (console) gets a test for R1–R4. |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| UC1 | How the live page stops | (a) **A flag or a task notification. The USB Info task checks it after it gives the mutex, and then waits** (recommended: the task never stops while it holds the mutex). (b) Keep `vTaskSuspend`, but take `UART_mutex` before the suspend. (c) Remove the live page. |
| UC2 | Mutex wait in the USB CLI | (a) **A time limit (for example 2 s), then a count and a message "console busy"** (recommended). (b) No change after UC1 (a). |
| UC3 | F-G | (a) **First a test that repeats it (T3), then a fix in this spec if the cause is in the firmware** (recommended). (b) A separate spec. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | USB console: send empty lines at random times for 10 minutes (a script; many of them while the page prints), then `task-stats` | the USB console stops answering; USB Info "S" and USB CLI "B" | the console answers each time; no task blocked on `UART_mutex` |
| T2 | Hold the mutex in a test build (`USB_CONSOLE_TEST` 1), then send a command on the USB console | the CLI waits for ever | the CLI gives "console busy" within the UC2 limit, and the counter goes up |
| T3 | 20 flashes with the ST-LINK, 20 system resets (`FW:RESET`) and 10 power cycles; after each one, send `help` on the USB console | at least one has no answer within 5 s | each one answers within 5 s |
| T4 | REGRESSION Base, Console (C1, C2) and the TCP CLI | — | pass |

## 5. Targets

- [ ] **U0 – Confirm.** Run T1 and T3 on master. Record the results.
- [ ] **U1 – Decisions** UC1–UC3.
- [ ] **U2 – Live page stop (UC1)** and the mutex time limit (UC2). *Accept:* T1, T2.
- [ ] **U3 – F-G** (UC3). *Accept:* T3.
- [ ] **U4 – Records.** REGRESSION C, the tracker, `FEATURES.md` (if the console behaviour changes). *Accept:* T4.

## 6. Files

`CM4/application/source/console.c`, `CM4/application/header/console.h`, `CM4/application/source/taskstats.c` (counter), the USB device files only if U3 needs it (`CM4/USB_DEVICE/`), `Documents_Tools/specs/REGRESSION.md`, `Documents_Tools/features/FEATURES.md`. Scripts and `logs/` in this folder.

**Shared files:** `Common/header/application_config.h` (the `USB_CONSOLE_TEST` switch). Ask the orchestrator before a change.
