# Spec: supervision of the two cores (watchdog, reset cause, NMI, automatic rollback)

**Status:** draft 2026-12-24. Decisions CS1–CS8 are open. No target has started. **Safety.** The issues M9, M23 and M26 of `misc_issues` are in this spec now (user, 2026-12-28).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change. `interlock_review` is in master; its heartbeat (IR8) is the base of the watchdog.

## 1. Problem

Found in the code review of 2026-12-24 (master 2b8aca2), in the specs `failure_hooks`, `firmware_update` and `link_loss_detection`, and in misc_issues M9. F1–F6 are from reading the code; F7 and F8 were seen on a board.

- **F1: no hardware watchdog.** No code uses the IWDG or the WWDG. If a core hangs with no fault, nothing restarts it. The heartbeat of `interlock_review` (IR8) turns the outputs off, but it does not restart a core, and it cannot act if both cores stop.
- **F2: the NMI handler is an empty loop on both cores** (`CM4/Core/Src/stm32h7xx_it.c:80`, `CM7/Core/Src/stm32h7xx_it.c:82`). It writes no crash record and does not turn the outputs off. This does not agree with R1 of `failure_hooks`.
- **F3: a create failure in the datastream library is a silent loop.** `dsTCP.c:55`, `dsUDP.c:60`, `dsStream.c:804` and `dsCLI.c:71` (folder `CM4/Middlewares/Third_Party/datastream/src/`) loop for ever if `xTaskCreate()` fails. No crash record is written.
- **F4: three crashes stop the board until a power cycle.** After `CRASH_LOOP_LIMIT` (3) crashes, the core halts (`Common/Src/crash_record.c:253`). There is no network, so no remote firmware update and no rollback is possible.
- **F5: a bad update does not roll back by itself.** `firmware_update` decision U5 selected the manual rollback, and left the automatic rollback with the IWDG for a later spec. The rollback command needs a firmware that runs and a network that works.
- **F6: no clock monitor and no brown-out setting.** `interlock_review` decision IR14 left both for a separate spec: this one. No code enables the clock security system of the HSE, and the brown-out level of the option bytes is not recorded.
- **F7: a restart with no known cause (misc_issues M9).** On 2026-12-17 the board restarted with no crash record. The firmware does not read the reset flags (`RCC_RSR`), so the cause is not known.
- **F8: one failed start after a J-Link flash (`link_loss_detection` OI4).** The CM4 firmware did not reach the network start in 7 s. The next flash run started it. The core state was not read. It is not known if a power-on can fail in the same way.
- **F9: a failed RTC set-up stops the start (misc_issues M23).** `HAL_RTC_Init()` failed one time on 2026-12-27, and `MX_RTC_Init()` called `Error_Handler()` (`CM4/Core/Src/rtc.c`). The firmware can run without the RTC. The board of this test is defective (M27): repeat the "before" test on a good board.
- **F10: a crash record does not show its build (misc_issues M26).** It also does not show if a test command made it. The user approved the repair on 2026-12-28: use the two reserved words of the record (`crash_record.h`).
- **Goal:** each hang of a core ends in a safe restart with a recorded cause. A bad update returns to the old image by itself. The board shows why it started.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | If a core, or a task that the safety needs, stops for longer than the time of CS2, the outputs go off and the board restarts in OFF. |
| R2 | The watchdog works from an independent clock, and it works if both cores hang. |
| R3 | The watchdog gives no false reset: not in N5, a flash save, a firmware update, a calibration or a bank swap, and not with the debugger halted. |
| R4 | Each boot records the reset cause (power-on, brown-out, pin, software, watchdog of each core). The operator can read it. |
| R5 | Each NMI and each create failure uses the fatal path of `failure_hooks`: outputs off, crash record, restart. |
| R6 | If a new image does not prove that it works in the time of CS5, the board swaps back to the old image and reports it. A good image never swaps back by itself. |
| R7 | After a crash loop, the board stays reachable, or it returns to the old image (CS6). The outputs stay off. |
| R8 | A rollback never starts two times in a row between two bad images. |
| R9 | A failed RTC set-up does not stop the start. `RTC_STATUS` shows the fault. |
| R10 | Each crash record shows the identity of its build, and if `FAULT:TEST` made it. The size does not change. The record version increases, and old records still read, with "build not known". |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| CS1 | Which watchdog | (a) **IWDG1 for CM7 and IWDG2 for CM4** (recommended: independent LSI clock, one for each core). (b) One IWDG that one core refreshes for both, with the heartbeat. (c) WWDG also, for a loop that runs too fast. |
| CS2 | Time-out | (a) **About 1 s for CM7 and 2 s for CM4 as start values; the session measures the longest normal gap first** (recommended). (b) Values of the user. |
| CS3 | Who refreshes the CM4 watchdog | (a) **One task that refreshes only if the Supervisor, the Machine task and the timer task gave a sign of life** (recommended). (b) The idle task. It also finds a task that uses all the CPU time, but heavy load can give a false reset. |
| CS4 | Reset-cause output | (a) **A read-only register, the boot line of the debug log and `FW:CRASH`** (recommended). (b) Register only. A new register moves the index of the later registers. |
| CS5 | When an update is good | (a) **After 60 s with no crash, the network up and the Supervisor running** (recommended start value). (b) Only after a confirm command from the operator, else a rollback after a time. (c) After the first boot with no crash. |
| CS6 | Crash loop (F4) | (a) **After an update that is not confirmed: rollback. Else: a safe mode with outputs off, the network and the firmware update only** (recommended; the safe mode is the larger part of the work). (b) Rollback, else halt as today. (c) Halt as today. |
| CS7 | Clock monitor and brown-out | (a) **Enable the HSE clock security system (its NMI uses the fatal path), and set and record the brown-out level** (recommended). (b) Record only. The option bytes change one time; the user approves the write. |
| CS8 | Debugger | (a) **Freeze both watchdogs while a core is halted (DBGMCU)** (recommended). (b) No watchdog in a build for the debugger. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Test build: stop each core in an endless loop, interrupts off, in ON with nothing connected; then both cores | no restart | outputs off and a restart in OFF in the time of CS2; the cause names the core |
| T2 | Test build: suspend the Supervisor, then the Machine task | no restart | restart, with the cause |
| T3 | Cause an NMI on each core (test build, `SCB->ICSR` NMIPENDSET) | the core hangs, with no record | crash record with cause NMI, outputs off, restart |
| T4 | Force a create failure in each datastream create function (test build) | a silent hang | crash record with the file and the line |
| T5 | Power cycle, pin reset, command 255, crash, watchdog, supply dip (if the user can make one) | the board shows no difference | each start shows its own cause |
| T6 | Install an image that crashes at the boot, one that hangs, and one with no network (test images) | the board stays dead or needs a manual rollback | the old image runs again with no user action; the record says why |
| T7 | T6 with a bad image also in the other bank | — | no endless swap; the state of CS6 |
| T8 | Install a good image, then power cycles before and after the time of CS5 | — | no rollback of a good image, or as decided in CS5 |
| T9 | N5, Save of each set, a calibration, a firmware update with apply and rollback, a card or log dump, all with the watchdog on | — | 0 watchdog resets; the longest refresh gap is recorded and is below half of the time-out |
| T10 | Many starts: 50 power cycles or relay cycles without a debugger, and 100 flash and reset cycles with one. At a failed start, read DHCSR, PC and the fault registers of both cores before the next reset | a start fails (F8) | 0 failed starts, or each failed start recovers by itself and shows its cause |
| T11 | REGRESSION Base, Failure handling, Machine states, Network N1–N5, RTC | — | pass |
| T12 | Force a failure of `HAL_RTC_Init()` (test build) | the board does not start | it starts, and `RTC_STATUS` shows the fault |
| T13 | `FAULT:TEST ASSERT` on two test builds, then `FW:CRASH`; also read an old record | no build is shown (confirmed) | two different builds and the test flag; the old record still reads correctly |

## 5. Targets

- [ ] **C0 – Confirm.** Check the facts on the latest master. Run T1 to T5 and T10 on master. Record the results.
- [ ] **C1 – Plan and decisions** CS1–CS8, with the user.
- [ ] **C2 – Reset cause** (CS4) **and NMI, create failures, clock monitor** (CS7). Also the RTC start (F9) and the build in the crash record (F10). *Accept:* T3, T4, T5, T12, T13. This closes misc_issues M9, M23 and M26.
- [ ] **C3 – Watchdogs** (CS1–CS3, CS8). *Accept:* T1, T2, T9.
- [ ] **C4 – Automatic rollback and crash loop** (CS5, CS6). *Accept:* T6, T7, T8.
- [ ] **C5 – Records.** Tracker, `FEATURES.md`, the datasheet, `REGRESSION.md`, the memory map and the heap diagram (a new task or stack). *Accept:* T10, T11.

## 6. Files

`Common/Src/crash_record.c`, `Common/header/crash_record.h`, `Common/header/shared_data.h`, `CM4/Core/Src/stm32h7xx_it.c`, `CM7/Core/Src/stm32h7xx_it.c`, the two `main.c`, `CM4/Core/Src/rtc.c` (F9), `CM4/application/source/supervisor.c`, `machine.c`, `fw_update.c`, `registers.c`, the datastream submodule (F3: a branch in the submodule, with the ESP32 build check), the HAL configuration of both cores (IWDG), the records of C5.

**Other specs:** `interlock_review` V4 (heartbeat, IR8) comes first. T6 must also use the update tests of `Done/firmware_update` (move a script to `test_scripts/` before its use).

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
