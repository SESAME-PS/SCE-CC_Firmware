# Spec: complete history of faults, interlocks and warnings

**Status:** draft 2026-12-29 (user request of the same day). The decisions HI1–HI9 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**Start it after `ps_task` and `control_release` are in master.** Both change the interlocks, the warnings and the Supervisor.

## 1. Problem

**User request:** keep a complete history of all faults, warnings and interlocks with their time stamps. A list stays in RAM until the Reset. Then the list moves to the flash. The history is not necessary on datastream: only a command and the TCP control panel show it.

### Findings

Facts from the code (master 2512cb8), not tested on a board. T1 confirms them.

- **F1: a Reset deletes the only record.** `supervisorResetAction()` (`supervisor.c`) writes 0 to `INTERLOCKS`, `WARNINGS`, `FIRST_INTERLOCK`, `SECOND_INTERLOCK` and their times. After that, nothing on the board shows what occurred.
- **F2: only two interlocks have a time.** `storeInterlockOrder()` keeps the first and the second interlock. A third one has no time and no order.
- **F3: a warning has no time.** The board shows only that the bit is set.
- **F4: a restart or a power loss deletes the bits too.** Only a crash stays: the crash log in the QSPI flash keeps the newest 32 to 64 records (`FW:CRASH`).
- **F5: the time stamp has a resolution of 1 s.** The interlocks use `SHARED.rtc_unix_s`. Two events in the same second need a sequence number or milliseconds.
- **F6: many places set the bits.** On this master, interlocks go through `setInterlock()`, but `supervisor.c`, `ana_board.c`, `fw_update.c`, `flash_store.c`, `control_panel.c` and `crash_log.c` write `WARNINGS` directly. `ps_task` adds `setWarning()` for some of them.

### Facts that help

- **One bit is one event.** The firmware only sets the bits, and only the Reset clears them. So a list has at most 64 events between two Resets (32 interlocks and 32 warnings). It has a fixed size and needs no heap.
- **The flash has space.** The QSPI flash is free from 0x31_2000 to 0xE0_0000, about 11 MB. A new area does not move the parameter store, the crash log or the update area.
- **A ring in the flash exists already.** `crash_log.c` has a ring with a sequence number, a CRC and a check after each write. The Flash store task does all flash work.
- **Wear is no problem.** Example: 64 KB with records of 32 B is a ring of 2048 events. A sector permits 100 000 erase cycles, so the ring permits about 200 million events.
- **SRAM4 keeps its content in a restart**, but not in a power loss. The crash record uses 0x500 bytes of its 64 KB.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Each change of an interlock or warning bit from 0 to 1 gives one event: type, bit number, time, sequence number. |
| R2 | The current list stays in RAM until the operator Reset. The Reset moves it to the flash. |
| R3 | No event is lost if it comes at the same time as the Reset, or while the flash is busy with a parameter save or a firmware update. |
| R4 | If the RTC has no valid time, the event has the uptime, and the text shows this clearly. |
| R5 | The history never delays the stop of the outputs. The record of an event waits for no lock and no flash. |
| R6 | The history changes no rule of the interlocks: the bits, the latch and the Reset work as before. A flash fault does not block a Reset. |
| R7 | The flash area is a ring: the newest events replace the oldest. A power loss during a write damages at most the record of that write. |
| R8 | A console command (USB and TCP) and the control panel show the current list and the history, newest first, with the names of `interlock_text.c`. |
| R9 | No new register, parameter or datastream command, and no change of the DSHub profile. |
| R10 | The history stays after a firmware update and a rollback. |

## 3. Decisions (open: the spec session presents them with its plan)

| ID | Subject | Options |
|---|---|---|
| HI1 | A power loss before the Reset | An operator often switches the power off after a fault. (a) **The list stays in RAM until the Reset, and the flash also gets a copy of each event at once, in the background** (proposed: only this is complete after a power loss). (b) Move only at the Reset, as in the request, with the list in SRAM4: a restart keeps it, a power loss deletes it. (c) Move only at the Reset, with the list in normal RAM: a restart also deletes it. |
| HI2 | Where an event is found | (a) **The Supervisor compares the bits with the last poll, and one time more directly before the Reset clears them** (proposed: one place, finds each source of F6). Events of the same poll get the same time. (b) Each function that sets a bit writes the event: exact order, but many places, and a new one can be forgotten. |
| HI3 | A cause that comes again before the Reset | The bit is already set, so it gives no new event. (a) **One event for each bit until the Reset** (proposed: simple, fixed size). (b) Also a count and the time of the last occurrence: this needs a change at each source. |
| HI4 | "Faults": which more events | (a) **Interlocks, warnings, Resets, starts of the board, and one line for each crash that points to `FW:CRASH`** (proposed). (b) Only interlocks and warnings. (c) Also state changes and commands: much more data. |
| HI5 | Data in each event | (a) **Type, bit, time, uptime, machine state and PS state** (proposed). (b) Also V_PS, DC link and setpoint at the event: more help for the search of a cause, larger records. (c) Only type, bit and time. |
| HI6 | Size of the ring | (a) **64 KB, about 2000 events** (proposed). (b) 1 MB, about 32 000 events: a slower search at the start. |
| HI7 | Command | (a) **`STATE:HISTORY [n]` for the current list and the newest n events** (proposed: it agrees with `STATE:GENERAL`). (b) A new name, for example `HISTORY`. |
| HI8 | Delete the history | (a) **No delete command** (proposed: a complete history, and the ring limits the size). (b) A `CLR` command, as `FW:CRASH CLR`, which writes one event "history deleted". |
| HI9 | Interlocks that `INTERLOCKS_MASK` disables | (a) **Not in the history** (proposed: they do not trip, and warning "Interlock disabled" shows the mask). (b) In the history with the mark "disabled". |

## 4. Tests

Use the board with the ANA board. T1 to T7 run with the outputs off. An interlock comes from a live limit or from the soft interlock, with no Save.

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | Set three interlocks and one warning at different times. Read all outputs of the board. Send the Reset and read again | the third interlock and the warning have no time, and after the Reset nothing remains (F1–F3) | all four events and the Reset are in the history, with time and order |
| T2 | Restart the board with a set interlock, before the Reset | the interlock is gone (F4) | as HI1 |
| T3 | Switch the power off with a set interlock, before the Reset. The user does this step | the interlock is gone (F4) | as HI1 |
| T4 | Set a warning and send the Reset at the same time, 1000 times | — | no event is lost, and none is there two times (R3) |
| T5 | Send the Reset during a parameter save, and during a firmware download | — | the save and the download are correct, and the events come to the flash after them |
| T6 | RTC with no valid time, then set the clock | — | R4: uptime first, then the UTC time |
| T7 | Fill the ring past its end. Cut a write with a reset at different points, with a test build | — | the newest events stay, the oldest go, and at most one record is damaged (R7) |
| T8 | Time from an over-voltage to the outputs off (`mb_test.py mb4`), in ON | gives the value of master | not slower than master (R5) |
| T9 | Simulate a flash fault, then send the Reset | — | the Reset works, and the command shows the fault (R6) |
| T10 | Panel: open the history, move through all events, with an event during the view | — | correct text, the panel stays fast, and the stack has at least 25 % free |
| T11 | The command on the USB console and the TCP CLI at the same time, with a full ring | — | two complete lists, no mixed text |
| T12 | Update to the new build, then rollback, then update again | — | the history stays (R10) |
| T13 | REGRESSION: Base, "Console and CLI", "Machine states and system commands", "Parameters", "Failure handling", and the panel tests | — | pass |

## 5. Targets

- [ ] **C0 – Check, no code change.** Check the facts on the latest master: all places that set or clear the bits, and the names of the new bits. Run T1 to T3 and T8 on master. Make a text mock of the command output and of the panel page. Present the plan, the mocks and HI1–HI9 to the user.
- [ ] **C1 – Events and the RAM list.** *Accept:* T4, T6, T8.
- [ ] **C2 – The ring in the flash.** Share the ring code with the crash log if this does not change the crash log. *Accept:* T2, T3, T5, T7, T9, T12.
- [ ] **C3 – The command.** *Accept:* T1, T11.
- [ ] **C4 – The panel page.** *Accept:* T10.
- [ ] **C5 – Records:** tracker, `FEATURES.md`, the datasheet (command, panel page, Reset), `REGRESSION.md`, the memory map (QSPI, RAM), the heap diagram if a stack changes. *Accept:* T13.

## 6. Files

- **New:** `CM4/application/source/event_history.c` and its header, or a shared ring module.
- **Changed:** `supervisor.c`, `flash_store.c` and its header (a new request for the Flash store task), `interlock_text.c`, `application_commands.c`, `control_panel.c`, `application_config.h` (area and sizes). With HI1 (a) or (b), possibly the CM4 linker scripts for SRAM4.
- **Not permitted without a new decision:** the registers, the parameters, the DSHub profile, the crash record, the parameter store layout, the CM7 code.

**CAUTION:** the Flash store task has a low priority (idle + 1) and a stack of only 192 words. Measure its stack in C2.

**Other specs**
- `ps_task` (active) and `control_release` (done): they add and rename bits. Start after `ps_task`.
- `sd_logger` (draft): its log on the SD card can also contain events. The history in the flash must work with no SD card.
- `core_supervision` (draft): a watchdog restart is one more cause for the event "start of the board".
- `usb_console` (draft): the two consoles share one command interpreter with no lock (T11).

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
