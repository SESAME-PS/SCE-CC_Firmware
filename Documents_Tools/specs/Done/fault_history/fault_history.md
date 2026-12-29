# Spec: complete history of faults, interlocks and warnings

**Status:** done 2026-12-30. C0 to C5 are implemented and all tests pass. The user accepted a stop command that is 3.1 µs later in the Supervisor path (T8).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**Start it after `ps_task` and `control_release` are in master.** Both change the interlocks, the warnings and the Supervisor.

## 1. Problem

**User request:** keep a complete history of all faults, warnings and interlocks with their time stamps. A list stays in RAM until the Reset. Then the list moves to the flash. The history is not necessary on datastream: only a command and the TCP control panel show it.

### Findings

Facts from the code, checked again on master e118122. T1 to T3 confirm F1 to F4 on the board (section 7).

- **F1: a Reset deletes the only record.** `supervisorResetAction()` (`supervisor.c`) writes 0 to `INTERLOCKS`, `WARNINGS`, `FIRST_INTERLOCK`, `SECOND_INTERLOCK` and their times. After that, nothing on the board shows what occurred.
- **F2: only two interlocks have a time.** `storeInterlockOrder()` keeps the first and the second interlock. A third one has no time and no order.
- **F3: a warning has no time.** The board shows only that the bit is set. The control panel also shows no time for a warning, and none for a third interlock.
- **F4: a restart or a power loss deletes the bits too.** Only a crash stays: the crash log in the QSPI flash keeps the newest 32 to 64 records (`FW:CRASH`).
- **F5: the time stamp has a resolution of 1 s.** The interlocks use `SHARED.rtc_unix_s`. Two events in the same second need a sequence number or milliseconds.
- **F6: many places set the bits.** Only the Supervisor sets interlocks (`setInterlock()`). Warnings go through `setWarning()` in `supervisor.c`, `ps.c` and `application_commands.c`. `ana_board.c`, `fw_update.c`, `flash_store.c`, `crash_log.c` and `registers.c` (boot and Load) write `WARNINGS` directly. After the boot, only the Supervisor clears the bits: in the Reset, and `INTERLOCKS` one time at its start.
- **F7: the Reset clears `WARNINGS` with no lock** (`supervisorResetAction()`). A warning that another task sets between a last look and the clear would be lost. The event and its bit, and the clear and its event, must each be in one critical section (R3).
- **F8: both consoles share one command interpreter with no lock** (`usb_console`, F-H). It keeps the command in progress in a static variable. A list in more than one part can mix, or go to the wrong console (HI10, T11).
- **F9: two paths stop the loop.** The PS task stops it in its own poll for the electrical faults, before the Supervisor sets the interlock. For the other interlocks, the Supervisor stops it after `checkInterlocks()`. The history can only delay the second path. `mb_test.py mb4` reads over the network, so it cannot show a small delay: T8 also needs `stop_time.py`.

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

## 3. Decisions (all made by the user, 2026-12-29)

The user selected the proposed option (a) for HI1 and HI3 to HI10. HI2 is the rule of the user.

| ID | Subject | Options |
|---|---|---|
| HI1 | A power loss before the Reset | An operator often switches the power off after a fault. (a) **The list stays in RAM until the Reset, and the flash also gets a copy of each event at once, in the background** (proposed: only this is complete after a power loss). (b) Move only at the Reset, as in the request, with the list in SRAM4: a restart keeps it, a power loss deletes it. (c) Move only at the Reset, with the list in normal RAM: a restart also deletes it. |
| HI2 | Where an event is found | **Decided 2026-12-29 (user): one function sets the warnings and the interlocks, and all code calls it. The implementation must be as simple as possible.** The same function writes the event, so no comparison is necessary. Earlier options: (a) The Supervisor compares the bits with the last poll, and one time more directly before the Reset clears them (one place, finds each source of F6). Events of the same poll get the same time. (b) Each function that sets a bit writes the event: exact order, but many places, and a new one can be forgotten. |
| HI3 | A cause that comes again before the Reset | The bit is already set, so it gives no new event. (a) **One event for each bit until the Reset** (proposed: simple, fixed size). (b) Also a count and the time of the last occurrence: this needs a change at each source. |
| HI4 | "Faults": which more events | (a) **Interlocks, warnings, Resets and starts of the board** (proposed: a crash needs no line of its own, because the warning "Crash at last run" gives an event at the next start). (b) Only interlocks and warnings. (c) Also state changes and commands: much more data. |
| HI5 | Data in each event | (a) **Type, bit, time, uptime, machine state and PS state** (proposed). (b) Also V_PS, DC link and setpoint at the event: more help for the search of a cause, larger records. (c) Only type, bit and time. |
| HI6 | Size of the ring | (a) **64 KB, about 2000 events** (proposed). (b) 1 MB, about 32 000 events: a slower search at the start. |
| HI7 | Command | (a) **`STATE:HISTORY [n]` for the current list and the newest n events** (proposed: it agrees with `STATE:GENERAL`). (b) A new name, for example `HISTORY`. |
| HI8 | Delete the history | (a) **No delete command** (proposed: a complete history, and the ring limits the size). (b) A `CLR` command, as `FW:CRASH CLR`, which writes one event "history deleted". |
| HI9 | Interlocks that `INTERLOCKS_MASK` disables | (a) **Not in the history** (proposed: they do not trip, and warning "Interlock disabled" shows the mask). (b) In the history with the mark "disabled". |
| HI10 | Two consoles at the same time (F8) | (a) **`STATE:HISTORY` gives its complete reply in one part: the newest events that fit in one reply buffer, and a number to go to older events** (proposed: no static state, and no change of the interpreter). (b) One lock for the interpreter (`usb_console`, UC4) in this spec. (c) A list in more than one part with no lock; T11 waits for `usb_console`. |

## 4. Tests

T1 to T3: `history_test.py t1`, `restart` and `power` in `Documents_Tools/test_scripts/`.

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
| T8 | Time from an over-voltage to the outputs off (`mb_test.py mb4`), in ON. Exact time to the stop command: `stop_time.py` with the test build of `stop_time.patch` | gives the value of master | not slower than master (R5) |
| T9 | Simulate a flash fault, then send the Reset | — | the Reset works, and the command shows the fault (R6) |
| T10 | Panel: open the history, move through all events, with an event during the view | — | correct text, the panel stays fast, and the stack has at least 25 % free |
| T11 | The command on the USB console and the TCP CLI at the same time, with a full ring | — | two complete lists, no mixed text |
| T12 | Update to the new build, then rollback, then update again | — | the history stays (R10) |
| T13 | REGRESSION: Base, "Console and CLI", "Machine states and system commands", "Parameters", "Failure handling", and the panel tests | — | pass |

## 5. Targets

- [x] **C0 – Check, no code change.** Check the facts on the latest master: all places that set or clear the bits, and the names of the new bits. Run T1 to T3 and T8 on master. Make a text mock of the command output and of the panel page. Present the plan, the mocks and HI1–HI9 to the user. T3 on master was not repeated: the final T3 shows the result of the new version.
- [x] **C1 – Events and the RAM list.** *Accept:* T4, T6, T8.
- [x] **C2 – The ring in the flash.** Share the ring code with the crash log if this does not change the crash log. *Accept:* T2, T3, T5, T7, T9, T12.
- [x] **C3 – The command.** *Accept:* T1, T11.
- [x] **C4 – The panel page.** *Accept:* T10.
- [x] **C5 – Records:** tracker, `FEATURES.md`, the datasheet (command, panel page, Reset), `REGRESSION.md`, the memory map (QSPI, RAM), the heap diagram if a stack changes. *Accept:* T13.

## 6. Files

- **New:** `CM4/application/source/event_history.c` and its header, or a shared ring module.
- **Changed:** `supervisor.c`, `flash_store.c` and its header (a new request for the Flash store task), `interlock_text.c`, `application_commands.c`, `control_panel.c`, `application_config.h` (area and sizes). With HI1 (a) or (b), possibly the CM4 linker scripts for SRAM4.
- **Not permitted without a new decision:** the registers, the parameters, the DSHub profile, the crash record, the parameter store layout, the CM7 code.

**CAUTION:** the Flash store task has a low priority (idle + 1) and a stack of only 192 words. Measure its stack in C2.

**Other specs**
- `ps_task` and `control_release` (both done): they added and renamed bits.
- `sd_logger` (draft): its log on the SD card can also contain events. The history in the flash must work with no SD card.
- `core_supervision` (draft): a watchdog restart is one more cause for the event "start of the board".
- `usb_console` (draft): the two consoles share one command interpreter with no lock (T11).

## 7. Results

### C0, master e118122 (version 0.2, md5 2b2bec07ec9abaeac9c22b4d7bf8a661)

The clean build gives this md5, with 2 warnings (CM7) and 39 warnings (CM4). The interlock and warning names agree in `apptypes.h`, the firmware table and the DSHub builder (16 and 16, `check_bit_names.py`).

| Test | Result on master (2026-12-29) | Finding |
|---|---|---|
| T1 | The soft interlock and the V_PS interlock have a time. The third interlock (I_PS) and the warning (ANA temp high) have no time in any output. After the Reset, none of the four events is in any output | F1, F2, F3 confirmed |
| T2 | After the restart (command 255), the set interlock is gone from all outputs | F4 confirmed for a restart |
| T3 | **Open.** The first try is not valid: the PC slept while the script waited, and then a different board answered. The record is deleted, and the script now finds both cases. Do T3 again on the board with the ANA board | |
| T8, `mb4`, 20 runs | INTERLOCK is seen 3 to 9 ms after the write of the limit, median 4 ms (with the read time) | value of master |
| T8, exact, 20 runs | PS task, start of its poll to the stop command: 14.08 / 14.09 / 14.43 µs (minimum / median / maximum). Supervisor, start of its poll to its stop command, with a new interlock: 4.55 / 4.55 / 4.89 µs | value of master, F9 |

Records: `logs/history_20261229_153044.txt` (T1, T2), `logs/mb_test_mb4_*.txt`, `logs/mb_test_stop_time_*.txt`, and `logs/state_before_c0.txt` (the board before the first Reset, with one crash record from before this spec).

The records `history_20261229_152848.txt` and `_152922.txt` have empty console replies. Another session read the board from about 15:27 to 15:29 (+03), and a new client replaces the present client of the TCP console. This is the probable cause for both records. The script now checks that the replies are complete. The repeated run at 15:30 had complete replies and gives the results above.

### C1 to C4, the code (no board yet)

- `setAlarm(type, bits)` in the new `event_history.c` sets all interlocks and warnings, and `clearAlarms(interlocks)` clears them. No other line of the CM4 code changes these two registers. `setInterlock()`, `setWarning()`, `raise_warning()` and `storeInterlockOrder()` are removed.
- `setAlarm()` does no flash work and has no lock wait. It wakes the Flash store task (priority idle + 1, the Supervisor has idle + 7), so the flash work cannot delay the stop. T8 confirms this for the flash work (2026-12-30). The event itself costs 3.1 µs in the Supervisor path.
- Each request of the parameter store and of the firmware update has its own flag. Thus the message for a new event cannot remove one of them.
- The history does not use the ring code of the crash log: the crash log does not change.
- Area: 64 KB at 0x320000 of the QSPI, 2048 records of 32 bytes. RAM: 4 KB for the newest 128 events.
- The clean build on version 0.3 (master 141bd11) has 2 warnings (CM7) and 38 (CM4). On 0.2 it had 39 (CM4), the same as master 0.2. Build md5 `d428befecfefa2053b200c76efc80097`. The two host tests below pass on both.

| Test with no board | Result (2026-12-29) |
|---|---|
| `history_host_test.sh`: the real `event_history.c` on a simulated flash | All 15 checks pass. 1210 power cuts at different points: no event before the cut is lost, and the number jumps by at most 128. After 6000 events the newest 2042 are readable. With a flash fault, the Reset works. This is a first part of T7 and T9 |
| `panel_host_history.py`: the page on the PC harness | Pass: colours, pages, a new event during the view, a flash fault |
| The old harness tests `_t2`, `_t3`, `_tp8`, `_p3c` | Pass, 125 checks |

Records: `logs/host_ring_*.txt` and `logs/host_panel_*.txt`. A harness is not a proof for the board.

### Board with no ANA board, output off (2026-12-29, build d428befe… on version 0.3)

Interlocks 16 to 18 are always set on this board. The Machine task then waits up to 200 ms after each Reset, and drops another Reset in that time. This is the behaviour of master, so the test sends one Reset each 230 ms or more.

| Test | Result |
|---|---|
| T4 | Pass. 1000 Resets while the PS task and the ANA board task set warnings: all 1000 Resets are in the history, 6000 events, no gap, no double event, no lost setpoint warning. `logs/history_20261229_232439.txt` |
| T6 | Pass. With no valid clock, the events show the time since the start (`up 14.568 s`). After the clock is set, they show the UTC time. `logs/home_T6.txt` |
| T7 | Pass. After 6426 events the ring had the newest 1946, with no gap (build d428befe…). Then 20 restarts at different times after new events (build fe4374aa…): no older event changed or lost, 20 starts, no crash. `logs/history_20261229_233314.txt`. The power cuts during a write are in the host test |
| T2 | Pass. After a restart with a set soft interlock, the interlock is in `STATE:HISTORY` with its time. `logs/history_20261229_233807.txt` |
| T5, download | Pass. 31 Resets during a download: the download is good and takes 7.6 s, the same as with no Resets, and all Resets are in the history |
| T5, Save | Pass. 24 Resets during two Saves of the active set (KD + 0.000001, then the old KD; the user said yes): both Saves are good, no gap in the history, and all 137 parameters are the same after a restart. `logs/home_T5_save.txt` |
| T3, first try | Pass. The user switched the power off for about 20 s. The soft interlock is there with its time, and all 1986 older events are there. The clock had no cell, so the start event shows `up 0.000 s`. `logs/history_20261229_234310.txt`, `logs/home_T3_compare.txt` |
| T9 | Pass, with a test build (`logs/T9_test_build.diff`): the write of event 15 fails. The Reset works, the events stay in RAM, and the command and the panel show "FLASH FAULT, only RAM". `logs/home_T9.txt` |
| T10 | Pass (`history_panel.py`). All 1954 events on 123 pages agree with the command. A page change takes 24 ms (median), 29 ms (maximum). 20 Resets during the view show with no key. `logs/home_T10_panel.txt` |
| T11 | Pass. 20 times the command on the USB console and the TCP console at the same time: 40 complete replies |
| T12 | Pass. Update, rollback, update: no event changed or lost. Another build with no history ran between two of them. `logs/home_T12_update.txt` |
| T13, parts | Pass: B2, C2, C3, C5 (`keys`, `lost 30`, `values`, `fuzz 60`), N1 (port 22008), P2, P4 (`list`), P5. `logs/home_T13_1.txt` |
| T13, B3 and N5 | Pass. 30 minutes of network load: 0 errors, 357 944 of 357 944 pings, minimum free heap 113 672 B, no new crash record. `logs/home_T13_N5.txt`, `logs/home_T13_stackrun.txt` |
| T8, exact, 20 runs (2026-12-30, board with the ANA board) | **Slower on one path, accepted by the user (2026-12-30).** PS task: 14.03 / 14.16 / 14.54 µs (master 14.08 / 14.09 / 14.43). Supervisor: 7.14 / 7.65 / 7.67 µs (master 4.55 / 4.55 / 4.89), 3.1 µs slower at the median: `setAlarm()` writes the event before the stop command. The Supervisor checks each 10 ms, so 3.1 µs is about 0.03 % of that time. No code change. If a later change must remove it: call `ps_stop_loop()` in `setAlarm()` before the event. `logs/mb_test_stop_time_20261230_075210.txt` |
| T8, `mb4` (2026-12-30) | Pass. New version against master 0.31, 100 runs each in alternate blocks, random start: median 7 / 6 ms, mean difference 0.51 ± 0.90 ms (95 %). No measurable difference. A first block of 20 runs gave 7.5 ms against 4.5 ms on master: the time depends on the start in the 10 ms poll period, and 20 runs are too few. `logs/work_T8_mb4_compare.txt` |
| T1, original form (2026-12-30) | Pass. The three interlocks and the warning have their time, before and after the Reset. `logs/history_20261230_080638.txt` |
| T3, final (2026-12-30) | Pass. Real power cut: 427 of 427 old events unchanged, the soft interlock is there with its time, 137 parameters the same. `logs/history_20261230_084850.txt`, `logs/work_T3_compare.txt` |
| T13, S1 to S5 (2026-12-30) | Pass. `logs/work_T13_S1_S5.txt` |
| T13, C4, C5 with control, S7, S8, S9 (2026-12-30) | Pass. 20 starts and 20 Resets with no false interlock; 600 s in ON at 1.0 V with no trip; after a stop of the PS task, the Supervisor, CM4 or CM7, the outputs are off in 93.2 to 99.5 ms. The panel tests had no `--on`: a load was connected. `logs/work_T13_S7_S9.txt` |
| T13, P1, P3 (2026-12-30) | Pass, with one Save into set 7 (user approval). Set 7 of that board now holds a test copy: `I_PS_INTERLOCK_VAL` 7.75 A in place of 7.5 A. `logs/work_T13_P1_P3.txt` |
| T13, S6 (2026-12-30) | Pass. Missing ANA board: 12 checks; ANA board connected again: 5 checks; supply on again: 5 checks. The history has all events with no gap. `logs/mb_test_ana_20261230_*.txt`, `logs/mb_test_ana_end_20261230_*.txt` |

T4, T6 and the first part of T7 ran on version 0.3 (build d428befe…). All other tests ran on version 0.31 (master 97773ce), build md5 `fe4374aa789fe5e8c006e4a31e23e1ca`. The difference is the master and the version text of the start event.

Free stack after `stackrun.py` (all steps but the Save T3d, and T3i, T3j) and N5: every task has at least 25 % free. Lowest of the tasks that this spec changes (words): USB CLI 85 of 320 (27 %), TCP CLI 136 of 352 (39 %), Supervisor 49 of 128 (38 %), Flash store 75 of 192 (39 %), PS 51 of 128 (40 %), Panel 157 of 384 (41 %). No stack size changes. `logs/fault_history.csv`

### Open tests

None. One option was not used: the panel tests with `--on`, because they need an output with nothing connected. The same state changes with the output on pass over datastream (`mt_test.py t3`, `stop_test.py`, `ps_state.py`).
