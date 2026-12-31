# Spec: one method for commands between tasks, and one owner of the regulation

**Status:** pending since 2027-01-01. The code is in master (version 0.33). The user accepted the merge without the last tests of S7 and S8 with the ANA board and a real output voltage. The end of section 8.12 has the list. Active from 2026-12-30 (user request of the same day). The user approved the plan of S0 on 2026-12-30. The user decided TM1–TM16 on 2026-12-30 (section 4.1). **Safety:** this spec changes the path that stops the output.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**`fault_history` is in master since version 0.32.** It changed `supervisor.c`, `ps.c`, `machine.c` and `flash_store.c`, and the function that sets each interlock. The line numbers below are from version 0.31.

## 1. Problem

The user finds the communication between the tasks chaotic. The user gave these rules:

- **U1:** only the PS task controls the regulation loop.
- **U2:** a task that wants to enable or disable the loop sends a message to the PS task. Examples are the Machine and the Supervisor.
- **U3:** a command does not wait for the poll of a task. The sender sends it directly, as a message.

Facts from the code (master 97773ce, version 0.31). They are from reading the code; only F11 has a board result. In the table, "poll" is the wait until the receiver looks.

| ID | Command or event | How it goes today | Rule | Longest wait by design |
|---|---|---|---|---|
| F1 | ON, STANDBY, OFF to the regulation | the Machine writes `MACHINE_STATE`; the PS task reads it (`ps.c:250`) | U2, U3 | 10 ms (PS poll) |
| F2 | Stop at an interlock | the Supervisor calls `ps_stop_loop()` (`supervisor.c:506`), which writes `SHARED.regulator_enable` in the Supervisor task. The value has two writers | U1, U2 | none |
| F3 | Stop if CM7 does not obey | the Supervisor writes the HRTIM outputs directly (`supervisor.c:211`) | U1 | 5 polls (50 ms) |
| F4 | Soft interlock (command 4) | a message sets the bit (`supervisor.c:458`), but the stop waits for the next poll | U3 | 10 ms |
| F5 | Reset of the PS faults | the Supervisor sets a flag, `ps_reset_faults()` (`supervisor.c:80`) | U3 | 10 ms |
| F6 | End of the Reset | the Machine reads `SUPERVISOR_STATE` each 10 ms, 200 ms at most (`machine.c:247`) | U3 | 10 ms after the state change |
| F7 | A new fault in the PS task | the Supervisor reads `ps_faults()` in its own poll, directly after the PS poll | U3 | less than 1 ms, but only because of the task sequence |
| F8 | Firmware apply and rollback | a message, but the FW Update task looks for it only between its TCP waits (`fw_update.c:950`) | U3 | about 500 ms |
| F9 | "The switches are set", "the ADC is configured" | the sender reads a flag or a counter in a loop (`ana_board_wait_applied()`, `adc_config_handled`) | U3 | one step of the loop |
| F10 | Start, stop and settings to CM7 | shared memory; the CM7 main loop reads it at 100 Hz (`Regulator_FollowEnable()`) | U3, but there is no RTOS on CM7 | 10 ms |

More facts:

- **F11: a stop needs some milliseconds.** The time from the limit to "output off" had a median of 6 ms (test `mb4`, 100 runs on master 0.31, reported by the session of `fault_history`, 2026-12-30).
- **F12: a message can be lost.** Each task has one notification value. Most senders overwrite it. A RESET that comes directly after a SOFT_INTERLOCK removes it, if the Supervisor did not read it yet. The Machine has a backup poll for a lost INTERLOCK (`machine.c`, MT6).
- **F13: each task has a different repair for F12.** The Flash store has a flag for each request, the ADC Cal task has `m_running`, and the PS and the Supervisor use flags.
- **F14: no command has an answer.** The client gets "OK" when the message is sent, not when the task did the work.
- **F15: the PS task and the Supervisor have the same priority (7).** A message from the Supervisor to the PS task does not interrupt the Supervisor. The PS task runs when the Supervisor waits again.
- **F16: a stop by message needs a PS task that works.** If this task hangs, it does not read the message. Today, F2 and F3 stop the output without it. The heartbeat to CM7 also stops the output, after 100 ms.
- **F17: CM7 stops the output by itself** for lost ADC readings, a lost V_PS or DC link signal, and a lost CM4 heartbeat (1 kHz tick). The crash path of both cores also stops it. These paths cannot use a message.

The complete list of all interactions is in the task interaction map of 2026-12-30. The spec session makes it again from the latest master (target S0).

- **Goal:** one method for all commands between tasks, with no lost command. Only the PS task commands the regulation. A stop is never slower than today.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | In normal operation, only the PS task writes the start, the stop and the settings of the regulation. The exceptions are the protections that the user approves in TM2. |
| R2 | A task that wants a start or a stop sends a message to the PS task. The PS task checks its own conditions and can refuse a start. It never refuses a stop. |
| R3 | No command waits for a periodic poll. The receiver wakes when the message comes. |
| R4 | No command is lost or replaced without a sign. If a message cannot be sent, the sender knows it. |
| R5 | If a start and a stop wait at the same time, the stop wins. An old start never starts the loop after a newer stop. |
| R6 | A stop is not slower than on master, for each cause: OFF, soft interlock, each fault, each interlock. This includes the longest time, not only the median. |
| R7 | If the PS task hangs, the output still goes off, at the latest in the time of today (heartbeat, 100 ms). |
| R8 | All protections of CM7 and the crash path stay (F17). |
| R9 | One common function sends, and one receives. All tasks use the same message type, an enumeration for each task. No raw numbers. |
| R10 | Each shared state value has one writer. Its name and its comment say who writes it. |
| R11 | No two tasks can wait for each other for ever. Each wait for an answer has a time limit. |
| R12 | The Machine still checks only the states of other tasks. The PS task judges the voltages. Only the operator Reset clears interlocks and warnings. |
| R13 | The registers, the system commands, the machine states and their permitted changes do not change, except if TM8 decides it. |
| R14 | Each task keeps at least 25 % free stack. The additional heap is measured and is in the memory map. |

## 3. The proposed rule (to investigate)

Three classes of communication, each with one method:

| Class | Example | Method |
|---|---|---|
| **Command or event:** a task must do something | START, STOP, RESET, FAULT, SAVE | A message. The receiver wakes at once. |
| **State:** a task shows what it is | `MACHINE_STATE`, `PS_STATE`, measurements | A register with one writer. Readers use it for display and for a permission check, never as a command. |
| **Periodic work:** a task looks at the hardware | read the ADC, check the limits, blink an LED | A timer message (POLL). A poll finds faults, but it never carries a command. |

Proposed path for the regulation:

1. The Machine gets ON, checks the states, and sends **START** to the PS task.
2. The PS task checks its conditions and commands CM7. It sends **STARTED** or **REFUSED** back.
3. Each stop is a **STOP** message to the PS task, from the Machine or the Supervisor, with the cause.
4. The PS task finds an electrical fault, stops the loop at once, and sends **FAULT** to the Supervisor.
5. The Supervisor sets the interlock and sends **INTERLOCK** to the Machine.

## 4. Decisions (options; the result is in section 4.1)

| ID | Subject | Options |
|---|---|---|
| TM1 | The transport | (a) **One FreeRTOS queue for each task, with a small message (type, sender, value)** (proposed: keeps the sequence, can hold more than one message, and can carry a value). A STOP goes to the front. (b) Notification bits, one bit for each command: no additional memory, and nothing is overwritten, but no sequence and no value. A fixed rule then says that the stop wins. (c) Keep the present single value and repair each case. |
| TM2 | **Safety:** stops that do not go through the PS task | (a) **CM7 protections, crash path, heartbeat, and the direct stop of the Supervisor (F3) stay as the last protection. The Supervisor uses F3 only if the output is still on some ms after its STOP message** (proposed: covers F16). (b) F3 goes away too. CAUTION: if the PS task hangs, only the heartbeat stops the output, after 100 ms. (c) F2 also stays: this does not agree with U1. |
| TM3 | Time until the Supervisor uses F3 | The session measures the normal stop time first, then proposes a value. Today it is 5 polls (50 ms). |
| TM4 | CM4 to CM7 | (a) **The PS task writes the shared memory and then releases a hardware semaphore, which makes an interrupt on CM7** (proposed: U3 is then true to the output). The present 100 Hz check stays as the backup. (b) The 1 kHz tick of CM7 looks for a stop: simple, at most 1 ms. (c) As today, 100 Hz. The interrupt must not disturb the ADC interrupt and the PWM modulator. |
| TM5 | What the interrupt of TM4 does | (a) **Only the stop; the start stays in the main loop** (proposed: a start resets the controller and the filters). (b) Stop and start. |
| TM6 | Setpoint and waveform | (a) **A write sends the message SETTINGS to the PS task, which checks and copies the values** (proposed: one path, U3). (b) They stay values that the PS task copies at 100 Hz. Datastream writes many registers in sequence, so (a) must not make one message for each register if this is too slow. |
| TM7 | The answer to a command | (a) **Between tasks: an answer message with a time limit, where the sender needs the result (Reset, start, ADC setup)** (proposed). (b) No answers; the sender reads the state. |
| TM8 | The reply to the client | (a) **As today: "OK" means accepted** (proposed: clients do not change). (b) Wait for the result, then reply. The client then waits longer, and the task of the client stops for this time. |
| TM9 | POLL messages | (a) **They stay timer messages in the same queue; a POLL is not sent if one waits already** (proposed: one receive point for each task). (b) Each task makes its own period with the time limit of the receive function. The fixed sequence PS, then Supervisor, must stay or must not be necessary any more. |
| TM10 | The backup poll of the Machine for a lost INTERLOCK (MT6) | (a) **Keep it, and count each use: the count must stay 0** (proposed: safety). (b) Remove it. |
| TM11 | Which tasks change | (a) **All tasks, in steps: first the control tasks (PS, Supervisor, Machine), then ADC Cal, ANA board, Flash store and FW Update** (proposed). (b) Only the control tasks. The network driver, the USB interrupt and the datastream library do not change in this spec. |
| TM12 | misc_issues M36 and M15 (two claims of the ADC Cal task; Save during a calibration) | (a) **Repair them here: the ADC Cal task gets all requests as messages and refuses a second one itself** (proposed). (b) They stay in misc_issues. |
| TM13 | A soft interlock that comes after a Reset (F20) | **Solved by TM15:** both go through the Machine, in sequence. A SOFT_INTERLOCK or an INTERLOCK that comes during a Reset ends the Reset, and the machine stays in INTERLOCK. |
| TM14 | Sequence of the steps | (a) **The stop interrupt of CM7 (TM4) before the messages of S2** (proposed: no step makes a stop slower than on master, R6). (b) S2, then S3. |
| TM15 | Who distributes the commands | **Decided by the user, 2026-12-30: the Machine distributes OFF, STANDBY, ON, Reset and the soft interlock.** For the Reset, the Machine sends RESET to the PS task and waits for the answer, then sends RESET to the Supervisor and waits for the answer, then goes to OFF. If an answer does not come in time, it stays in INTERLOCK. The Machine receives other messages while it waits. After it clears, the Supervisor checks the PS faults again. The interlock STOP (Supervisor → PS) and FAULT (PS → Supervisor) stay direct: they do not depend on the Machine. |
| TM16 | **Safety:** the Machine task hangs (follows from TM15) | Today no heartbeat watches the Machine. In ON, OFF then does not work, but the soft interlock works. With TM15, both do not work. (a) **The Supervisor watches the poll count of the Machine (10 Hz). If it does not change for 300 ms, the Supervisor sends the STOP and sets interlock 24** (proposed). (b) No check: the other interlocks still work, but no command stops the output. |

### 4.1 Decided by the user, 2026-12-30

| ID | Decision |
|---|---|
| TM1 | One queue for each task, with **6 messages** of 12 bytes. 4 places are for all messages, and 2 places are only for a STOP or an INTERLOCK. A newer STOP makes an older START invalid (F21). |
| TM2 | (a) The CM7 protections, the crash path, the heartbeat and the direct stop of the Supervisor stay as the last protection. |
| TM3 | The Supervisor uses the direct stop if the outputs are still on **20 ms** after its STOP (2 polls, now 5). |
| TM4 | (a) An interrupt on CM7 from hardware semaphore 1. The 100 Hz check stays as the backup. |
| TM5 | (a) The interrupt does only the stop. |
| TM6 | (a) The message SETTINGS. Only one waits at a time. |
| TM7 | (a) An answer with a time limit (100 ms) for Reset, START and the ADC setup. The answer is a normal message with the number of the command. The sender continues to receive while it waits, and it ignores an old number. A task never waits to send an answer. |
| TM8 | (a) "OK" means accepted, as today. |
| TM9 | (a) The timer sends POLL into the same queue, not if one waits. |
| TM10 | The backup poll and its counter stay for the tests. **After the tests, S5 removes them, if the counter is 0 in all tests.** |
| TM11 | (a) All tasks, in steps. |
| TM12 | (b) M36 and M15 stay in `misc_issues`. |
| TM13 | Solved by TM15. |
| TM14 | (a) The stop interrupt of CM7 before the messages. |
| TM15 | The Machine distributes OFF, STANDBY, ON, Reset and the soft interlock. |
| TM16 | (a) The Supervisor watches the poll count of the Machine: no change for 300 ms gives a STOP and interlock 24. |
| Reset | The wait of 50 ms in the Reset goes away. The power supply does not need it. |
| Lost setting (S5) | Keep a mark for a SETTINGS message that had no place. The next poll of the PS task then copies the settings. |
| ADC commands (S6) | Commands 10, 11 and 18, and the ADC setup after a power loss of the ANA board, go through the Machine. |
| One task (S6) | The tasks "ADC Cal" and "ANA Board" become one task, `[A] ANA18b`, in the files `ana18b.c` (task and board) and `ana18b_cal.c` (setup and calibration). |
| Refused commands (S7) | The interface checks first and gives the reason. The Machine checks again and drops a command that is not permitted any more. |
| Save (S7) | It stays direct to the Flash store: no state rule, and it copies the parameters at the request. |
| Names (user, 2026-12-31) | An order starts with a verb, a report names its task, one action has one name, and a state is not named as an order (section 8.10). The numbers do not change. |

## 5. Tests

T3 to T9 need the state ON. Use the rules for the state ON in `REGRESSION.md`. **CAUTION: do not short or overload the output. No over-current protection exists (misc_issues M29).**

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | A script lists each write to `regulator_enable`, to the settings in `SHARED` and to the HRTIM outputs, with the task | two tasks write (F2, F3) | only the PS task, and the exceptions of TM2 |
| T2 | A script lists each flag or register that one task writes as a command and another task polls | F1, F4–F9 are in the list | the list is empty; each permitted state value has one writer |
| T3 | Time from the command to `regulator_enable` and to "outputs off": OFF, soft interlock, Reset. 100 runs each, random start. Record the median and the longest | the wait of a poll is visible, up to 10 ms on CM4 | on CM4 less than 1 ms, or the value that the session proposes with TM1; never longer than before |
| T4 | T3 for each fault that can be made safely: live limits of V_PS and the DC link, lost V_PS signal | — | not longer than before (R6); the same interlock bits and the same first cause |
| T5 | Test build: send two commands before the receiver runs (SOFT_INTERLOCK then RESET, ON then OFF, OFF then ON) | a command is lost (F12) | both are done in sequence, or as R5 |
| T6 | Test build: the PS task hangs in ON | record the stop time of today | the output goes off, as TM2, and in not more than 100 ms (R7); the correct interlock |
| T7 | Test build: the Supervisor hangs in ON; then CM7 does not obey a stop | record the stop times of today | the same protections, not slower |
| T8 | Fill the queue of each task (test build) | — | the sender gets an error; a STOP still arrives (R4) |
| T9 | ON and OFF, setpoint steps and a waveform for 10 minutes with commands from TCP, UDP, the console and the panel together | — | no lost command, no stopped task, the backup count of TM10 is 0 |
| T10 | Apply a firmware image: time from the command to the start of the work | up to about 500 ms (F8) | less than 50 ms |
| T11 | M36 (S6): a power loss of the ANA board during a calibration, simulated with the ST-LINK. (M15 stays in `misc_issues`, TM12) | — | the ADC setup waits until the calibration ends; STANDBY is refused until then |
| T12 | ADC interrupt time and PWM underruns with 1000 stops and starts (TM4) | — | the interrupt time is not longer than its limit; 0 lost samples |
| T13 | Computer test of the message functions and of the PS start and stop rules, all sequences of 3 messages | — | R4 and R5 in each sequence |
| T14 | REGRESSION: Base, Machine states S1–S9, the calibration, the parameter store, the firmware update, N5; the stack and the heap of each task | — | pass; R14 |
| T15 | Test build: the Machine task hangs in ON (TM16) | no reaction: the output stays on | as TM16 decides |
| T16 | Reset: the PS task does not answer; a soft interlock or a PS fault comes during the Reset | — | a new cause during the Reset: the machine stays in INTERLOCK, and the cause is in INTERLOCKS (TM15). Since S8: if the PS task hangs, the Reset can end in OFF, but the outputs stay off, also with STANDBY and ON, and also after the PS task runs again |
| T17 | Test build: a stop at 1000 different moments of a start on CM7; a stop with a new start directly after it | a stop during a start waits for the 100 Hz check | the outputs go off each time |
| T18 | Test build: CM4 does not release the semaphore | — | the 100 Hz check stops the outputs in 10 ms |
| T19 | Command 18, 10 or 11 together with STANDBY in one TCP segment, in both sequences (S6) | both are accepted, or the second one is lost | the first one wins, and the machine never leaves OFF during ADC work |
| T20 | The I2C of the ANA board fails during a calibration (S6; the ST-LINK stops the I2C clock) | — | as before the change: the fault shows during the calibration, `ADC_CAL_STATUS` 6, interlock after `ANA_FAULT_TIME` |
| T21 | Load and STANDBY in one TCP segment, in both sequences (S7) | both are accepted: the parameters can change in STANDBY (from the code; confirm it with the S6 build) | only one of them occurs |
| T22 | The reason of a refused command: datastream, console, panel (S7) | the value field is 0, the console shows "Command error" | the number in the value field, the text on the console and the panel |
| T23 | Each command in each state with each condition, on the computer: `machine_rules_host_test.sh` (S7) | 1024 cases with the S6 code: 0 different from the rules | the same 1024 cases: 0 different |
| T24 | Free stack of `[DS] TCP` and `[DS] UDP` after 200 times command 18 on each of the two (S7, R14) | S5: TCP 34 words (18 %); S4: UDP 38 words (20 %) | 48 words (25 %) or more |
| T25 | Installation (20) in one TCP segment after a calibration (10, 11) or after a Load (8) (S8, `tasks_test.py one`) | S7 build: accepted during a calibration (from the code; confirm it) | refused, reason 4 or 6; no installation starts |
| T26 | The status register directly after the reply to command 10, 11 or 8 (S8); STANDBY during a full installation | S7 build: `ADC_CAL_STATUS` can show the old value (from the code; confirm it); STANDBY is accepted during the copy | RUNNING or BUSY at once; STANDBY is refused with reason 7 until the restart |
| T27 | Test build: a command while the Machine hangs (S8, `stop_test.py stop ELF 14`) | "accepted", and nothing occurs | reason 15 after 100 ms, the output goes off, no late ON |
| T28 | Time from a fault to the interlock, and the stop times of T3 and T4 (S8) | S7 build | the stop is not longer (R6); the interlock not more than 10 ms later |

## 6. Targets

The sequence follows TM14: S1, S3a, S2, S3b, S4, S5. The user added S6 during S5, S7 after S6, and S8 after S7.

- [x] **S0 – Investigate and plan. No code change.** Done 2026-12-30 (section 8.1). The user decided TM1–TM16.
- [x] **S1 – The common message functions** and their computer test. No task uses them. *Accept:* T13. Done 2026-12-30 (section 8.2).
- [x] **S3a – The stop interrupt of CM7** (TM4, TM5). *Accept:* T3, T4, T6, T7, T12, T17, T18. Done 2026-12-30 (section 8.3).
- [x] **S2 – The PS task is the only owner:** START, STOP, FAULT, RESET as messages; the Machine distributes the commands; remove `ps_stop_loop()`, the flags and the Reset wait; TM2, TM3, TM15, TM16. *Accept:* T1, T3, T4, T5, T6, T7, T8, T15, T16. Done 2026-12-30 (section 8.4).
- [x] **S3b – The settings** (TM6). *Accept:* T3, T9. Done 2026-12-30 (section 8.5).
- [x] **S4 – The other tasks** (TM11). *Accept:* T2, T10. Done 2026-12-30 (section 8.6).
- [ ] **S5 – Remove the backup poll** (TM10), if its counter is 0 in all tests. Then the records: the tracker, the datasheet and `FEATURES.md` (only if a time or a feature changes for the user), `REGRESSION.md`, the memory map and the heap diagram, a page with the new communication rule for later specs. *Accept:* T5 and T14 on the final build.
- [ ] **S6 – The ADC work through the Machine, in one ANA18b task.** The Machine has the rules for the ADC setup and the two calibrations. The ANA18b task does them and the periodic work of the ANA board. *Accept:* T11, T19, T20, and T14 on the final build.
- [ ] **S7 – One entry for all commands (user, 2026-12-30).** `machine_command()` checks a command, gives the reason if it is refused, and sends it to the Machine. Load, install and rollback also go through the Machine. The answers between the tasks are normal messages. Status: code done; tests passed without the ANA board (8.12); the tests with the ANA board are open.
- [ ] **S8 – Simpler paths between the tasks (user, 2026-12-31).** Parts S8a, S8c, S8d and S8e of section 8.11. *Accept:* T16, T21, T22, T24 to T28, and T14 on the final build. Status: code done; tests passed without the ANA board (8.12); the tests with the ANA board are open. **S8b** (remove the POLL of the Machine and its 10 Hz timer) waits: decision of the user.

Each target must leave firmware that works. The session does not change the control path and the other tasks in the same step.

## 7. Files

- **CM4:** `ps.c/.h`, `machine.c/.h`, `supervisor.c/.h`, `application_commands.c`, `FreeRTOSTimer.c`, `ana18b_cal.c` (before: `adc_cal.c`), `ad7606c_params.c`, `ana18b.c` (before: `ana_board.c`), `flash_store.c`, `fw_update.c`, `fw_update_tcp.c`, `control_panel.c`, one new file for the message functions.
- **Common:** `application_config.h` (`xTaskMessageWait`), `apptypes.h` (the message enumerations), `shared_data.h`.
- **CM7 (TM4):** `regulator.c/.h`, `main.c`, the interrupt of the hardware semaphore. HSEM 0 (boot) and HSEM 2 (ADC block) are in use.
- **Not permitted without a new decision:** the control law, the interlock limits, the protections of F17, the `.ioc`, the datastream library, the network driver.

**Other specs**
- `ps_task` (closed): this spec changes its decision PT10, in which the Supervisor keeps the second, direct stop. PT11 (one heartbeat for both tasks) stays.
- `interlock_review` (done): IR8 (heartbeat, direct stop) is part of TM2.
- `machine_task` (done): MT6, the stop that does not wait for the Machine, and the backup poll (TM10).
- `fault_history` (done): its function `setAlarm()` is the only setter of the interlocks. The time of its Supervisor path is part of T4.
- `ps_commands` (draft): its commands are easier after this spec. Start it after this one.
- `core_supervision` (draft): the watchdog uses the signs of life of the tasks. Do not run both specs at the same time.

## 8. Results

### 8.1 S0 on version 0.32 (master 599ec7d), 2026-12-30

A board with the ANA board, output at 1.0 V, DC link 5.95 V. The clean build is equal to the master build (md5 `068b5afa…`), with 2 (CM7) and 38 (CM4) warnings. The test build of `msg_time.patch` adds time stamps from TIM3 (2 µs, read by both cores; the check gives 50 000 counts in 100 ms on each core). It does not change the control path.

**T1 and T2** (`check_ownership.py`, `logs/s0_ownership_master_0.32.txt`): **problem confirmed.** In normal operation, only F2 and F3 write to the regulation outside the PS task. The list of T2 has 8 polled commands: F1, F4 to F8, and two for F9.

**T3 and T4**, 100 runs each, in ms (`logs/mb_test_msg_stops_20261230_091649.txt`, `logs/mb_test_msg_faults_20261230_091931.txt`):

| Cause | Command or limit → stop value, median / max | → outputs off, median / max | Stop value written by |
|---|---|---|---|
| OFF | 5.4 / 9.9 | 10.4 / 14.9 | PS task |
| Soft interlock | 4.6 / 10.0 | 9.6 / 15.0 | PS task |
| V_PS high | 5.1 / 9.9 | 10.1 / 14.9 | PS task |
| DC link high | 6.0 / 9.9 | 11.0 / 14.9 | PS task |
| DC link low | 5.5 / 10.0 | 10.5 / 15.0 | PS task |
| Temperature | 5.1 / 9.8 | 10.1 / 14.8 | Supervisor |
| Lost signal (limit 0.5 mV) | after the outputs | 6.2 / 11.9 | CM7 stops first |
| ON (→ start value, → outputs on) | 5.4 / 10.1 | 10.5 / 15.1 | PS task |
| Reset (→ Supervisor ON, → machine OFF) | 49.5 / 50.1 | 49.6 / 50.1 | — |

- **F18: the polls of the two cores keep a fixed offset.** The time from the stop value to "outputs off" was 4.96 to 5.06 ms in all runs, also after 10 restarts. A different build can have a different offset. By design, a stop takes at most 20 ms (10 ms on each core). A comparison of two builds must use the two parts, not only the sum.
- **F19: the rest of the Supervisor poll after its stop is short:** 2.2 µs at most. A STOP message to the PS task waits for this time (F15).

**T5** (`logs/mb_test_msg_order_*.txt`, `logs/mb_test_msg_short_*.txt`), all commands got "OK":

| State | Commands | Result |
|---|---|---|
| STANDBY | OFF, then ON, with no wait | **the machine is in ON and the loop runs: 100 of 100** (two UDP datagrams), 3 of 3 (one TCP segment) |
| STANDBY | ON, then OFF | OFF: 100 of 100 (and 3 of 3) |
| ON | STANDBY, then ON after 0 to 15 ms | **the outputs stay on in 29 of 100:** the PS task did not see the change |
| ON | soft interlock, then RESET | outputs off in 100 of 100; INTERLOCK in 98, OFF in 2 |
| INTERLOCK | RESET, then soft interlock | OFF with no interlock: 100 of 100 (and 3 of 3). The older Reset clears the newer soft interlock (F20) |

- **F12 is confirmed, but its example is not correct.** The Supervisor has a higher priority than the command tasks, so it reads SOFT_INTERLOCK before RESET can replace it. The lost message is in the Machine.
- **F20:** the soft interlock goes directly to the Supervisor, and the Reset goes through the Machine. So the newer command is done first. The outputs are off in both cases.

**T6 and T7** (`logs/mb_test_stop_20261230_092437.txt`), outputs off after a stop of: the PS task 96.0 ms, the Supervisor 100.5 ms, CM4 101.7 ms (interlock 24), the CM7 main loop 99.7 ms (interlock 23). A V_PS that is not a number: 5.4 ms. These values are the limits for R7, one run each.

**T10** (`logs/mb_test_msg_fw_*.txt`): 1 / 231 / 476 ms (min / median / max, 60 runs). **F8 is confirmed.**

**Trial for TM1** (`logs/mb_test_msg_trial_*.txt`), CM4 at 240 MHz, 500 messages each:

| | Present value | Bits | Queue (8 × 12 bytes) |
|---|---|---|---|
| Time to a task with a higher priority, mean / max | 3.2 / 4.7 µs | 3.3 / 4.9 µs | 5.2 / 6.0 µs |
| Time to a task with the same priority, with a yield | 3.5 / 5.0 µs | 3.6 / 4.8 µs | 5.5 / 6.3 µs |
| Heap for each task | 0 | 0 | 192 bytes |
| START, STOP, RESET sent before the receiver runs | only RESET | all, no sequence | all, in sequence |
| 9 STARTs, then a STOP | only the STOP | START and STOP, no sequence | **the full queue refuses the STOP**, also at the front |

- **F21: a STOP at the front of a queue is not sufficient.** An older START stays behind it (R5), and a full queue refuses it (R4). A queue needs reserved places for a STOP, and a START needs a number that a newer STOP makes invalid.

**Not done in S0:**
- 100 runs of the pairs in one TCP segment: a different client held the port. 3 runs of each pair are done.
- T7, second part: a stop command while CM7 does not obey. The present test build cannot do it, because the heartbeat stops the output first. S2 needs this test, with its value on master.

**Test build fault:** the first version of the test build stopped CM4 two times (it read the chip ID, which CM4 cannot read). The output was off. The board has two crash records from it (2026-12-30, 06:14 UTC).

### 8.2 S1: the common message functions, 2026-12-30

`CM4/application/source/task_message.c` and its header: 719 bytes of code. No task uses them yet.

- **T13** (`task_message_host_test.sh`, `logs/s1_host_test.txt`): 61 checks, 0 failed. It has all 125 sequences of 3 messages, each with 8 different moments of the receiver. Five faults that were put into the code on purpose made the test fail each time.
- **Build:** 2 (CM7) and 38 (CM4) warnings, as before. The image is identical to 0.32 (md5 `068b5afa…`), because no task calls the functions.
- A STOP keeps its place in the sequence. At the front, a new INTERLOCK could come before an older Reset, which would then clear it (F20).
- A STOP that has no place also makes the older STARTs invalid.

### 8.3 S3a: the stop interrupt of CM7, 2026-12-30

A board with the ANA board, 1.0 V. `stop_cm7()` in `ps.c` writes the stop value and releases hardware semaphore 1. `HSEM1_IRQHandler()` in `regulator.c` stops the loop and the outputs. Its priority is 2, below the PWM modulator (0) and the ADC (1).

**T3 and T4**, 100 runs each, in ms (`logs/mb_test_msg_stops_20261230_1043*`, `logs/mb_test_msg_faults_20261230_1043*`):

| Cause | → outputs off, median / max, before | after | Stop value → outputs off, before | after |
|---|---|---|---|---|
| OFF | 10.4 / 14.9 | 4.5 / 9.8 | 5.0 | 0.002 |
| Soft interlock | 9.6 / 15.0 | 6.6 / 9.9 | 5.0 | 0.002 |
| V_PS high | 10.1 / 14.9 | 4.2 / 9.9 | 5.0 | 0.002 |
| DC link high | 11.0 / 14.9 | 5.3 / 9.9 | 5.0 | 0.002 |
| DC link low | 10.5 / 15.0 | 4.8 / 9.9 | 5.0 | 0.002 |
| Temperature | 10.1 / 14.8 | 5.7 / 9.9 | 5.0 | 0.004 |
| Lost signal | 6.2 / 11.9 | 7.3 / 12.0 | — | — (CM7 stops by itself) |

A start did not change (9.2 / 15.1 ms). The time that remains is the poll of the PS task or the Supervisor.

**T12 and T17** (`logs/mb_test_msg_load_*`, `_race_*`, `_again_*`). `MSG_SWITCH` turns parts of the new code off in the test build:

| Test | Without the part | With the final code |
|---|---|---|
| A stop during a start of CM7 | 12 of 1000 had no effect (no second read of the command) | 0 of 1000 |
| A new START directly after a STOP | 1 of 200 stops lost (interrupt that reads the command) | 0 of 1000 |
| 1000 starts and stops: longest ADC interrupt | 2.99 µs (old path) | 2.95 µs |
| Lost ADC samples | 0 | 0 |

The stop interrupt needs 0.2 µs normally and 2.1 µs at most. Thus it always stops the loop and does not read the command.

- **T18:** with no semaphore release, the 100 Hz check stopped the outputs in 200 of 200 runs, in 9.0 ms at most.
- **T6 and T7**, 5 runs on each build (`logs/mb_test_stop_*`): 92.4 to 104.6 ms (0.32: 93.3 to 104.3 ms). No change. One run is not sufficient to compare two builds, because the time depends on the moment of the hang against the polls.
- **Final code with no test code** (`logs/mb_test_s3a_product_*`): 200 of 200 ON and OFF cycles correct, 0 modulator underruns, ADC stream with no gap. The test build shows modulator underruns, also with the old path, because it measures the interrupt times.
- `regulator_status` could stay at 1 for up to 10 ms after a stop interrupt. The code now writes 0 again. From the code, no test.
- STANDBY and then ON in 15 ms: still 28 of 100 lost. This is for S2.

### 8.4 S2: the commands as messages, 2026-12-30

A board with the ANA board, 1.0 V. "Before" is version 0.32, or S3a where the table says it.

**How it works now**

- The Machine gets OFF, STANDBY, ON, Reset and the soft interlock. It sends START, STOP and RESET to the PS task, and RESET and SOFT_INTERLOCK to the Supervisor. It does not wait in one place for an answer.
- Only the PS task starts and stops the loop. It refuses a START with a fault, an interlock or a calibration, or if a newer STOP came. The machine then goes back to STANDBY.
- The Supervisor sends STOP to the PS task and INTERLOCK to the Machine. A message with no place stays marked, and the next poll sends it again.
- Backup checks (TM10): the PS task stops the loop if the machine is not in ON; the Machine goes to INTERLOCK if the Supervisor is in INTERLOCK at two polls. `sys-stats` shows the count of both and of the refused messages.

**T1 and T2** (`logs/s2_ownership.txt`): 0 writes outside the PS task and the exceptions of TM2 (before: 2). 3 polled commands remain (before: 8), all for S4.

**T3 and T4**, 100 runs each, command → outputs off, median / max in ms (`logs/mb_test_msg_stops_20261230_111753.txt`, `logs/mb_test_msg_faults_20261230_1121*`, `_1122*`):

| Cause | 0.32 | S3a | S2 |
|---|---|---|---|
| OFF | 10.4 / 14.9 | 4.5 / 9.8 | 0.08 / 0.16 |
| Soft interlock | 9.6 / 15.0 | 6.6 / 9.9 | 0.10 / 0.17 |
| V_PS high | 10.1 / 14.9 | 4.2 / 9.9 | 4.6 / 9.9 |
| DC link high | 11.0 / 14.9 | 5.3 / 9.9 | 5.5 / 9.9 |
| DC link low | 10.5 / 15.0 | 4.8 / 9.9 | 5.0 / 10.0 |
| Temperature | 10.1 / 14.8 | 5.7 / 9.9 | 4.4 / 10.0 |
| Lost signal | 6.2 / 11.9 | 7.3 / 12.0 | 6.9 / 11.9 |
| Reset → OFF (max) | 231 | — | 0.20 |
| ON → outputs on | 9.2 / 15.1 | 9.2 / 15.1 | 4.5 / 10.0 |

The faults wait for the 100 Hz measurement of the PS task. That is not a wait for a command.

**With network load** (`netstress.py` with its UDP flood, the UDP stream and an open panel; approved by the user as an addition), 100 runs each, median / max in ms (`logs/mb_test_msg_stops_20261230_113234.txt`, `_113356.txt`, `_113509.txt`):

| Command → outputs off | S3a | S2, run 1 | S2, run 2 |
|---|---|---|---|
| OFF | 6.8 / 17.3 | 0.19 / 10.6 | 0.24 / 11.8 |
| Soft interlock | 5.0 / 9.9 | 0.24 / 13.8 | 0.28 / 12.0 |

- The longest time of the soft interlock is higher than in S3a, and below the 15.0 ms that 0.32 needs without load. The cause: it goes through the Machine (priority 4), and the network tasks have priority 6. **Decision of the user: the Machine keeps priority 4.**
- The longest time between two polls of the Machine was 116 ms (nominal 100 ms, limit of TM16 300 ms). The value of 98 ms in run 1 is not valid, because the script cleared it before it read it.

**T5** (`logs/mb_test_msg_short_20261230_111830.txt`, `logs/mb_test_msg_order_20261230_111843.txt`), two datagrams directly after each other, all commands got "OK":

| Commands | Before | Now |
|---|---|---|
| STANDBY, then ON in 0 to 15 ms (in ON) | 28 of 100 STANDBY lost | 0 of 100 lost |
| OFF + ON (in STANDBY) | ends in ON, 100 of 100 | ends in OFF, 50 of 50 |
| Reset + soft interlock (in INTERLOCK) | ends in OFF, 100 of 100 | ends in INTERLOCK, 50 of 50 |
| Soft interlock + Reset (in ON) | INTERLOCK | INTERLOCK 49, OFF 1. The INTERLOCK message ends a Reset that already waits. This is the safe side |

**T6, T7, T8, T15, T16** (`logs/mb_test_stop_20261230_110930.txt` before; `_111448.txt` and later after). Time to outputs off in ms:

| Case | Before (S3a) | Now |
|---|---|---|
| The PS task, the Supervisor, CM4 or the CM7 main loop hangs | 92 to 105 | 92 to 102 |
| CM7 does not obey an OFF | 40.0 | 30.0 |
| **The Machine hangs in ON** (T15) | no reaction: only the time limit of the test, 500 ms, stopped it | 219 to 305, interlock 24 |
| A soft interlock while the PS task hangs | 0.0 | 20.0. **Slower than before:** only the direct stop is left (TM2, TM3) |
| A soft interlock with full queues (T8) | — | 0.1. A Reset gets an error, the STOP has a place |

- **T16:** a Reset while the PS task hangs, a Reset with the cause still there, a soft interlock during a Reset, and the two gaps below: the machine stays in INTERLOCK each time.
- **Two gaps, found in the review of the diff, confirmed on the board, then repaired** (`logs/mb_test_stop_20261230_111120.txt` before, `_111448.txt` after, parts 12 and 13):
  - An INTERLOCK had no place in the Machine queue, and a Reset came directly after it: the machine stayed in ON with the loop off. Now the Supervisor keeps the mark, and sends it before its answer.
  - A cause came and went while the Reset waited: the Reset cleared it. Now RESET holds the count of the interlocks at the time of the Reset (`event_interlock_count()`). If the count is different, the Supervisor refuses it.
- **Interlock disabled in `INTERLOCKS_MASK`:** the PS task sees no fault, and the loop continues, also after a Reset. The same as before (`stop_test.py masked`).
- **Counters:** refused 0, backup interlocks 0, backup stops 0 in all tests of the product build and the timing build. In the stop test build, "backup interlocks" rises by 1 for each run in which the Machine hangs: the INTERLOCK waits behind old polls. **For TM10:** this is not a lost message.
- **Stack**, lowest free words of 128: PS task 53, Supervisor 44, Machine 66. Free heap 132 632 B, lowest 129 512 B (product build, no load).
- **Product build** (`logs/mb_test_s2_states_*`, `logs/mb_test_stop_20261230_1113*`): all states, refusals and live limits pass. No new crash record. Repeat of T12 and T17, 1000 runs each: 0 stops without effect, 0 lost samples, longest ADC interrupt 2.96 µs.
- **A refused START** gives no own message to the operator (decision of the user). A fault or an interlock shows its reason in the registers. A calibration that starts in the same 0.1 ms does not.
- `logs/mb_test_msg_faults_20261230_111938.txt` is not complete: a time limit stopped the script. The two scripts now also switch off and write the limits back when they are stopped from outside.

### 8.5 S3b: the settings as a message, 2026-12-30

A board with the ANA board, 1.0 V. "Before" is S2.

**How it works now**

- Each write of a register or a parameter, a Load and an ADC calibration send SETTINGS to the PS task, after the write. Only one SETTINGS waits in the queue. The PS task copies the values to the shared memory at once.
- CM7 does not change: its main loop reads the settings at 100 Hz (TM5).
- Backup check (TM10): the 100 Hz poll of the PS task also copies the settings. If a value is different at two polls and no SETTINGS came between them, the counter "backup settings" in `sys-stats` rises by 1. Thus a value gets to CM7 also when SETTINGS has no place.
- `check_ownership.py` now finds each writer of a setting that does not send SETTINGS after it. Result: 0. It takes the list of settings from `write_cm7_settings()`, so a new setting is in the check.

**T3**, a write of `V_PS_SETPOINT`, 100 runs each, median / max in ms (`logs/mb_test_msg_settings_20261230_115610.txt` before, `_115813.txt` after):

| Path | S2 | S3b |
|---|---|---|
| Write → value in the shared memory | 5.4 / 9.8 | 0.008 / 0.010 |
| Write → CM7 uses it | 10.4 / 14.7 | 5.1 / 9.9 |

**T3 and T4 again**, command → outputs off, max in ms (100 runs for the commands, 50 for the faults; `logs/mb_test_msg_stops_20261230_115840.txt`, `logs/mb_test_msg_faults_20261230_115917.txt`):

| Cause | S2 | S3b |
|---|---|---|
| OFF / soft interlock | 0.16 / 0.17 | 0.09 / 0.11 |
| V_PS high, DC link high, DC link low, temperature | 9.9 to 10.0 | 9.9 |
| Lost signal | 11.9 | 2.0. The test writes a live limit, and this limit now gets to CM7 sooner. The detection itself did not change |

T5 again: 0 of 100 STANDBY lost (`logs/mb_test_msg_short_20261230_120024.txt`).

**Writers** (`logs/mb_test_msg_writers_20261230_115837.txt`): 200 setpoints and 200 parameter writes by the datastream, a setpoint and a parameter by the console, the ADC calibration (command 11) and the Load of the active set 0. "backup settings" stayed at 0. After the Load, all parameters had the value from before the calibration, so no live value was lost.

**Full queue** (same record): the queue of the PS task was full, so SETTINGS had no place. The poll copied the value, CM7 used it after 13.3 ms, and "backup settings" rose by 1. **For S5:** without the poll, this value does not get to CM7. The poll must stay, or a refused SETTINGS needs a mark that the PS task finds later.

**With the output on** (`logs/mb_test_mix_20261230_120259.txt`): `V_PS_SETPOINT_MAX` 0.8 V moved V_PS from 1.0 V to 0.8 V. Interlock 26 disabled in `INTERLOCKS_MASK` gave `signal_tolerance` 0. Both were live and are written back.

**T9** (`logs/mb_test_mix_20261230_120259.txt`, seed 1798621379, product build), 10 minutes of random commands from datastream TCP, datastream UDP, the console and the panel in turn, while two more UDP clients read registers:

- 1739 commands, each one with the correct state and V_PS after it: 0 lost. No stopped task, no new crash record, 485 474 reads with no lost reply.
- 26 comparisons of all settings in the shared memory with their registers and parameters: 0 differences.
- Refused messages, backup interlocks, backup stops and backup settings: 0.
- Stack after T9, free words of 128: PS task 45, Supervisor 43, Machine 62. Free heap 132 632 B, lowest 117 056 B with the clients connected (`logs/s3b_stats_after_t9.txt`).

**T5 in one TCP segment** (`logs/mb_test_msg_order_20261230_121351.txt`): OFF + ON and ON + OFF end in OFF, 100 of 100 each. A time limit stopped the script before the two pairs with the soft interlock and the Reset. The other two pairs over TCP: section 8.6.

Records that are not valid: `logs/mb_test_mix_20261230_120105.txt` and `_120140.txt` (the script read the wrong addresses in the shared memory), and the check of the full queue in `logs/mb_test_msg_writers_20261230_115809.txt` (it read `ACTIVE_SETPOINT`, which is 0 with the output off).

### 8.6 S4: the other tasks, 2026-12-30

A board with the ANA board. "Before" is S3b.

**How it works now**

- **FW Update:** the task waits on its queue for APPLY, ROLLBACK or CLIENT. The IP task sends CLIENT when a client connects (`ipconfigSOCKET_HAS_USER_WAKE_CALLBACK`, only on the listen socket: the library does not copy the function to the client sockets).
- **Flash store:** SAVE, LOAD, FW and HISTORY are messages. The flags for a request that another one replaced are gone.
- **ADC Cal:** the commands are messages. Both request functions claim the task in one function with a critical section. This is the repair of M36, **from the code only**: the test needs a power cut of the ANA board during a request.
- **ANA board:** UPDATE is a message. The task wakes a task that waits for the switches, with a semaphore.
- **Exception, approved by the user:** `ad7606c_wait_configured()` still looks each 5 ms for the answer of CM7. CM7 has no interrupt to CM4 for it.
- **Difference from TM7:** the ADC setup after a power loss gives no answer message. The ANA board task has no use for it: the Supervisor sets the interlock if the setup fails.

**T2** (`check_ownership.py`): 0 polled commands (before: 3). T1: 0. TM6: 0.

**T10**, from the message to the start of the work, 40 runs (`logs/mb_test_msg_fw_20261230_122639.txt` before, `_123139.txt` after):

| Case | Before | Now |
|---|---|---|
| Median / max | 212 / 496 ms | 0 / 1 ms |
| A client on the update port that sends nothing | 10.7 s | 10.7 s. **Not changed:** the task serves this client until its time limit |

**The other tests** (output off, `tasks_test.py`), the same results before and after (`logs/mb_test_tasks_*_20261230_1229*` before, `_1230*` after):

- Update port: 30 clients one after the other (reply after 9.5 ms), a second client that takes the session, two clients at the same time, a client that comes and goes during a download, and a download that stops. The port serves the next client each time. Download time 6.6 s before, 6.6 to 6.7 s now.
- 100 soft interlocks, each one with a Load at the same time, while a console reads the crash log and the history (81 times each): all done.
- One Save of set 0 with its present values (permission of the user). Before it, the 137 parameters in RAM were the same as in the flash. After the tests and a new start they were the same again.
- 50 ADC configures, both calibrations. A second calibration request during a run is refused.
- Apply and rollback (`logs/s4_history_1.txt`). The START event of each start is in the history after the next start.

**T3 again** (`logs/mb_test_msg_stops_20261230_123200.txt`), 50 runs each, command → outputs off, max: OFF 0.18 ms, soft interlock 0.19 ms.

**T5 in one TCP segment** (`logs/mb_test_msg_order_20261230_123219.txt`), 60 runs each: OFF + ON and ON + OFF end in OFF, soft interlock + Reset and Reset + soft interlock end in INTERLOCK, 60 of 60 each.

**Counters:** refused messages, backup interlocks, backup stops and backup settings 0 in all tests.

**Lowest free stack** after the same tests, in words (`logs/s4_stats_before.txt`, `logs/s4_stats_after.txt`):

| Task | Before | Now |
|---|---|---|
| IP task (288) | 142 | 123 |
| Flash store | 29 | 27 |
| FW Update (128) | 35 | 35 |
| ADC Cal | 39 | 39 |
| ANA board | 61 | 57 |

Free heap: 132 616 B before, 131 704 B now (4 queues, 2 semaphores).

**Finding, not from this spec:** at two of the bank swaps, the history has the interlocks "ADC readings stopped" and "CM7 stopped" directly before the start (events 7625 and 7626 with the build before S4, 8611 and 8612 with S4). Both times the timing build ran. The interlock does not stay after the start. Cause not known.

`logs/mb_test_tasks_store_20261230_122756.txt` and the two records `_122818.txt` have failures of the test script: it stopped the second client too soon, it sent an ADC configure before CM7 finished the last one, and it did not expect the refusal of a client directly after a session (the build before S4 refuses it too).

### 8.7 S5: the backup polls are gone, 2026-12-30

A board with the ANA board, output on at 1.0 V. Records: `logs/s5_*.txt` and `logs/mb_test_*_20261230_12*` to `_1351*`.

**What changed**

- The three backup checks of TM10 and their counters are gone (Machine, PS task, settings), because the counters were 0 in all tests of S2 to S4. `sys-stats` shows only the refused messages. The heartbeat and the direct stop of the Supervisor stay (TM2).
- **A SETTINGS message with no place** (full queue of the PS task). Without a repair, the value did not reach CM7: FAIL (`logs/mb_test_msg_writers_*_125024.txt`). The user decided to keep a mark: the next poll copies the settings: PASS (`_125055`).
- **A silent client on the update port** no longer stops an apply. From command 20 to the start of the install: 10.0 s before, 1.05 s now. The client gets the reply BUSY (`tasks_test.py silent`, a real install each time).

**Results of the S5 build**

- Command → outputs off, max of 100 runs: OFF 0.11 ms, soft interlock 0.19 ms. ON → outputs on: median 5.3 ms, max 10.1 ms.
- Fault → outputs off, max of 20 runs: V_PS high 9.6 ms, DC link high 8.7 ms, DC link low 9.9 ms, temperature 9.0 ms, V_PS signal lost 2.0 ms.
- Hang tests, time to outputs off: PS task 92 ms, Supervisor 101 ms, CM4 102 ms, CM7 main loop 100 ms, Machine 213 ms (interlock 24), CM7 does not obey a STOP 30 ms.
- Settings after a start with no write: 15 settings, 0 different from CM7.
- 10 minutes of mixed commands from four clients (T9): 0 failures, 0 refused messages.
- 610 s in ON at 1.0 V: V_PS 0.9990 to 1.0012 V. At the same time the stream: 1 287 254 packets, 0 lost, 0 gaps.
- S9 (with the permission of the user, output up to 95 % of the DC link): 0 failures.

`logs/s5_mix_invalid.txt` and `logs/s5_st4.txt` are not valid: two test clients used the same port, and the board serves one client there.

**Finding, not from this spec:** "ADC readings stopped" and "CM7 stopped" directly before a bank swap came again at 1 of 5 swaps (events 8617 and 8618), again from the timing build. Cause not known.

### 8.8 S6: the ADC work through the Machine, one ANA18b task, 2026-12-30

A board with the ANA board. Records: `logs/s6_*.txt`. The list of tests is not complete: the connection to the board was lost at 14:01:21 (`logs/s6_chain.txt`).

**What changed:** the Machine has the rules for the commands 10, 11 and 18, and for the ADC setup after a power loss of the ANA board. The tasks "ADC Cal" and "ANA Board" are one task, `[A] ANA18b`. The ADC setup does not run in the task of the client any more.

**Results**

- T19, ADC setup and STANDBY in one TCP segment, 50 times in each sequence: only the first command was done, each time. The same for both calibrations.
- T11, power loss made with the ST-LINK: one ADC setup in OFF and in STANDBY. During a calibration the setup waits, STANDBY is refused, and the setup comes after the calibration (misc_issues M36). A real power cut is open.
- T20, I2C fault during a calibration: the fault shows after 0.27 s while the calibration runs, the calibration fails after 0.76 s, the interlock comes after 3.28 s.
- Command 18: reply after 0.5 ms (median), 1.0 ms (max). Chip calibration 4.1 s, firmware calibration 1.6 s.
- Hang tests, time to outputs off: PS task 91 ms, Supervisor 98 ms, CM4 93 ms, CM7 main loop 93 ms, Machine 237 ms, CM7 does not obey a STOP 30 ms, soft interlock while the PS task hangs 20 ms, soft interlock with full queues 0.1 ms.
- Also 0 failures: S2 to S5, the limits, refused and masked parts of S8, stop times, writers, settings, faults, command sequences.
- Free heap 132 320 B at the start (S5: 131 456 B with clients). Stack of `[A] ANA18b`: 84 of 288 words free (29 %) after both calibrations.

**Did not run:** the setpoint range, S9, the update port, the store, the network, console and control lists, C1, C5, P6, B6, `stackrun.py`, N5. The build of S7 replaces this build, so all of them run on S7.

### 8.9 S7: one entry for all commands, 2026-12-31 (tests on a board in 8.12)

**Reason:** the rules were written twice (`m_rules[]` and `machine_refusal()`), Load, install and rollback had their own state checks, and the command handler had 233 lines. A Load checked the state only at the request, and STANDBY did not look for a Load.

**Change:**
- `machine_command()` is the only entry for a command with a state rule. It returns `refusal_NONE` or the reason (`refusal_t`, 14 reasons). Each line of `m_rules[]` has the states, the check and the action.
- Load, install and rollback go through the Machine. STANDBY, ON and new ADC work are refused during a Load and during the bank swap.
- The reply of a refused command has the number of the reason in the value field. The status does not change. The consoles and the panel show the text. The datastream library does not change.
- `task_answer()`, the message numbers and the time limits are gone. The messages are START_REFUSED, PS_RESET_DONE and RESET_DONE. The Machine sends a STOP before it goes from ON to STANDBY because of START_REFUSED, so a late message cannot leave the loop on. If START_REFUSED has no place, the PS task sends it again at its next poll.
- Removed: `machine_request()`, `machine_next_state()`, `machine_refusal()`, `ana18b_work_possible()`, `flash_store_request_load()`, `fw_update_request_*()`, the `TESTING` code, `app_notify()`, and types with no user. `logger.c` stays.

**Sizes (lines):** `machine.c` 498 to 409, `supervisor.c` 574 to 487, `application_commands.c` 674 to 492, `task_message.c` 184 to 148. All files with their headers: 443 lines less.

**Tests without a board:**

| Test | Result |
|---|---|
| T23 with the S6 code | 1024 cases, 414 permitted, 0 different from the rules |
| T23 with the S7 code | the same 1024 cases, 414 permitted, 0 different |
| New rules, reasons, requests, messages of the Machine | 3647 checks, 0 failures. Five wrong versions of `machine.c`: each one found |
| `task_message_host_test.sh` | 49 checks, 0 failures |
| Control panel on the computer (`panel_host`, five parts) | all pass. The test did not build since S2; it uses the queues now |
| `history_host_test.sh` | 0 failures. It did not build since the queues came; repaired |
| Static checks (ownership, machine states, notify, control) | pass. `check_machine_states.py` now also looks at the functions in the rule table |
| Build: product, timing and hang test | no new warnings in our files |

**Stack of the datastream tasks (R14), found in the records on 2026-12-31:** the S4 and S5 builds had less than the limit of 25 %: `[DS] TCP` 34 free of 192 words (18 %, `logs/s5_stats_end.txt`), `[DS] UDP` 38 (20 %, `logs/s4_stats_after.txt`).
- Cause, from the call depth in the binary: command 18 ran the ADC setup in the task of the client, with 208 bytes of local data. S6 moved this work to the ANA18b task. Measured with S6: `[DS] TCP` 66 free (34 %).
- Remaining: `ana18b_accept()` checks the ADC settings in the task of the client, with 200 bytes of local data. Calculated for `[DS] UDP`: 115 words, plus 17 to 51 words for a task switch, so 26 to 60 of 192 words stay free (14 to 31 %). T24 measures it before a change.

**Test script:** `tasks_test.py load` does T21, and T22 for the datastream and a console. The results are in 8.12.

### 8.10 New names of the messages and two states, 2026-12-31

The user selected these names. Sections 8.1 to 8.9 and the logs use the old names.

| Task | Old name | New name |
|---|---|---|
| Machine | OFF, STANDBY, ON | GO_TO_OFF, GO_TO_STANDBY, GO_TO_ON |
| Machine, Supervisor | SOFT_INTERLOCK | SET_SOFT_INTERLOCK |
| Machine, ANA18b | CALIBRATE_CHIP, CHIP | CALIBRATE_ADC_CHIP |
| Machine, ANA18b | CALIBRATE_FIRMWARE, FIRMWARE | CALIBRATE_ADC_FIRMWARE |
| Machine, ANA18b | ADC_SETUP | CONFIGURE_ADC |
| Machine, Flash store | LOAD | LOAD_PARAMETERS |
| Machine, FW Update | FW_APPLY, APPLY | INSTALL_FIRMWARE |
| Machine, FW Update | FW_ROLLBACK, ROLLBACK | ROLL_BACK_FIRMWARE |
| Machine | INTERLOCK, START_REFUSED, RESET_DONE | SUPERVISOR_INTERLOCK_SET, PS_START_REFUSED, SUPERVISOR_RESET_DONE |
| Supervisor | FAULT | PS_FAULT_FOUND |
| PS | START, STOP, SETTINGS | START_LOOP, STOP_LOOP, COPY_SETTINGS |
| Flash store | SAVE, HISTORY, FW | SAVE_PARAMETERS, SAVE_HISTORY, DO_FIRMWARE_REQUEST |
| FW Update | CLIENT | CLIENT_CONNECTED |
| State of the PS task | ON (2) | RUNNING (2) |
| State of the Supervisor | ON (1) | OK (1) |

- **Messages:** the CM4 program is byte for byte identical before and after the change.
- **States:** only the text on the consoles, in the history and in the DSHub profile changes. The numbers in `PS_STATE` and `SUPERVISOR_STATE` stay.

### 8.11 S8: simpler paths between the tasks, 2026-12-31 (tests on a board in 8.12)

**Findings (from the code; T25 and T26 confirmed A and B on a board, 8.12):**

- **A.** The rule of the installation had no condition for other work. A command 20 during an ADC calibration was accepted, and the restart cut the calibration.
- **B.** The reply to a calibration could come before `ADC_CAL_STATUS` showed RUNNING. A client that reads the register directly after the reply could see the result of an older calibration. S6 caused this; version 0.32 set the register first.
- **C.** The Soft interlock button of the control panel was always grey: the change of the names (8.10) gave it the number of a report and not of the command. The command itself worked. Repaired. The panel test failed before the repair and passes now.

**Change:**

| Part | Before | After |
|---|---|---|
| S8a | The PS task sends PS_FAULT_FOUND, and the Supervisor also reads the faults in its poll | Only the poll. It comes directly after the poll of the PS task. The PS task still stops the loop itself |
| S8b | The Machine gets a POLL from a 10 Hz timer | Not changed: the user left it for later |
| S8c | Reset: PS task, PS_RESET_DONE, Supervisor, SUPERVISOR_RESET_DONE. The Machine keeps two values | The Machine sends RESET to the PS task and directly to the Supervisor. The PS task has a higher priority, so it is finished first. No values |
| S8d | Different conditions for each work. STANDBY was refused only in the last step of an installation | One check, `check_no_work()`: only one of calibration, ADC setup, Load, installation and rollback. STANDBY is refused during the full installation (user, 2026-12-31) |
| S8e | The task of the interface checks a command, the Machine checks it again, and the interface does not know the second result | The Machine checks it once, starts the work and answers. The interface waits 100 ms at most, then reason 15 |

- An installation cannot stop before the bank swap because of a STANDBY any more. The state INSTALL_READY stays for a reset between the copy and the swap.
- The check of the ADC settings (200 bytes of local data) runs in the Machine and not in the network tasks (R14, T24). The stack of the Machine is 192 words in place of 128. Calculated: at most 120 words in use.
- Heap: 432 bytes less (calculated): 256 bytes for the stack, and 8 bytes in each of the 22 tasks for the second notification.
- Known effect of S8c: if the PS task hangs while the loop is off, a Reset can end in OFF. The loop cannot start then (T16).
- The number of lines does not change much (190 new, 188 removed). The benefit is fewer paths: 33 message types in place of 35, one check for each command, one condition for all work.

**Tests without a board:**

| Test | Result |
|---|---|
| T23, the rule table with the conditions of before | 1024 cases, 414 permitted, 0 different |
| `machine_rules_host_test.sh`: new rules, answers, no answer, a late answer, Reset with a simulated Supervisor | 4187 checks, 0 failures. Eight wrong versions of `machine.c`: each one found |
| `task_message_host_test.sh`, `history_host_test.sh` | 0 failures |
| Control panel on the computer (`panel_host`, five parts) | all pass, with two new checks: the grey buttons, and a Machine that does not answer |
| Static checks (ownership, machine states, notify, control, ports) | pass |
| Build: product, timing and hang test | no new warnings in our files |

**Test scripts for a board:** `tasks_test.py one` (T25, T26), `stop_test.py` parts 11 (T16) and 14 (T27). The results are in 8.12.

### 8.12 Tests of S7 and S8 on a board without the ANA board, 2027-01-01

**The board:** no ANA board, nothing connected to the output pins. Two groups of builds:

- **Simulated readings:** `ilk_test.patch` with the simulated ANA board (`swd_probe.py sim on`): 1000 readings each second, DC link 6 V, V_PS = the active setpoint. The outputs switch, but the loop does not control a real voltage. Interlock 26 is off.
- **Product build**, output off.

The times below are for this board. Compare only S7 with S8, not with section 8.1 (48 000 readings each second).

**The problem before, the same test after:**

| Test | S6 | S7 | S8 |
|---|---|---|---|
| T21: STANDBY, then Load, 50 times | both accepted, 50 of 50: STANDBY with new parameters | both accepted, 50 of 50: STANDBY lost, the machine is in OFF | 0 of 50: Load refused with reason 1 |
| T21: Load, then STANDBY, 50 times | both accepted, 50 of 50 | refused, reason 6 | refused, reason 6 |
| T21: ADC setup, then Load, 15 times (S7: 50) | not measured | both accepted, 50 of 50 | refused, reason 4 |
| T22: the reason of a refused command | always 0 | correct | correct, 17 commands, OFF, STANDBY and INTERLOCK, both consoles |
| T25 (A): installation during a calibration | not tested | **accepted**, the restart cut the calibration | refused, reason 4 |
| T26 (B): `ADC_CAL_STATUS` directly after the reply | not tested | 6, the result of the calibration before | 1 (RUNNING) |

A calibration and an ADC setup run on this board, but they end with a failure after 0.5 to 1 s, because no ADC answers. This time is sufficient for T21, T25 and T26.

**Times** (`logs/sim_mt_s7_*.txt`, `logs/sim_mt_s8_*.txt`), median / max of 60 runs (T28):

| From the command to | S7 | S8 |
|---|---|---|
| OFF: outputs off | 0.098 / 0.168 ms | 0.020 / 0.022 ms |
| Soft interlock: outputs off | 0.120 / 0.180 ms | 0.042 / 0.044 ms |
| Reset: machine in OFF | 0.148 / 0.210 ms | 0.150 / 0.152 ms |
| A limit fault: outputs off (V_PS, DC link; 20 runs each) | max 9.92 ms | max 9.73 ms |

- **No stop is slower than in S7 (R6).** 60 of 60 accepted STANDBY commands stopped the outputs.
- Commands with no wait between them: S8 completes each command before its reply. Soft interlock, then Reset: S7 ends in INTERLOCK (the accepted Reset is lost), S8 ends in OFF. OFF, then ON: S7 accepts the ON and does nothing, S8 refuses it.
- The parts `temperature` and `signal` of `msg_time.py faults` fail with S7 and with S8: they need the ANA board and interlock 26.

**Hung tasks** (`stop_test.py stop`, S8): outputs off after a stop of

| Part | ms | | Part | ms |
|---|---|---|---|---|
| PS task | 94 | | the Machine (T27) | 239 (limit 300) |
| Supervisor | 94 | | CM7 does not obey an OFF | 21 |
| CM4 | 99 | | soft interlock, PS task hangs | 21 |
| V_PS not a number | 5 | | soft interlock, full queues | 1 |

- T16: the PS task hangs. Reset, STANDBY and ON do not switch the outputs on, also not after it.
- T27: the Machine hangs. OFF and ON get reason 15 after 100 to 101 ms, the Reset gets reason 13 (its queue is full) after 1 ms.
- The CM7 main loop is not tested here: it also makes the simulated readings.

**Mixed commands, 10 minutes, four clients** (`mix_test.py 600`): 1846 commands, 0 not correct, 0 refused messages, 26 comparisons of all settings with 0 differences, 0 lost replies of 438 161 reads, no crash record.

**Other parts with simulated readings:** `mt_test.py t1` and `t3`, `mb_test.py mb3`, `mb4` and `mb6`, `tasks_test.py port` and `store`, `stop_test.py refuse`, `masked`, `range` (0.797 to 1.203 V with a range of 0.8 to 1.2 V) and `hold 60`: 0 failures.

**Changes to the tests:** the first runs of `load`, `range` and `hold` had failures. The cause was the test: a wait that was too short for the failed ADC setup, a sine 48 times slower at 1000 readings each second, and warning 8 of the missing board. The three parts now know the simulated board. On a board with the ANA board they do the same as before, except for the expected reason of (2, 8) in `load`.

**Product build, output off:**

| List | Result |
|---|---|
| `ilk_test.py boots 20` | 20 starts, 20 Resets, 3 ADC configurations: only the interlocks 16 to 18 and warning 8 of the missing board |
| Update port: `tasks_test.py silent` and `port` | all checks pass, except the end check: it expects OFF, and this board stays in INTERLOCK |
| N1 to N4 | 300 of 300 first connections; ping 0 of 100 lost; 1822 single reads/s; pipelined 89 161 reads/s |
| Control: `leave 3`, `release`, `dshub`, `owner 200`, `race 120` | 0 failures |
| Panel: `keys`, `lost 30`, `values`, `fuzz 60` | PASS |
| `history_test.py list`, `history_panel.py`, `state_text.py help cmds page` | PASS |
| `p2.py`, `pset_names.py list`, `setpoint_limit.py off`, `check_interfaces.py` | 0 failures |

The first run of `setpoint_limit.py` had two failures. A history test before it was stopped by its time limit and left a live limit of 0.99 V. After a restart, the same test had 0 failures.

**History, stack and load, product build:**

| Test | Result |
|---|---|
| `history_test.py race cut two download` | 1000 Resets, 20 starts and 31 Resets during a download: all in the history, no gap |
| `stackrun.py` (no Save step), then N5 | each stack has at least 25 % free. T24: `[DS] TCP` 71 and `[DS] UDP` 57 of 192 words. The Machine: 143 words in N5, 92 after ADC setups (3900 commands on each interface) |
| N5, 30 minutes, with an open panel | 0 errors, 4780 of 4780 UDP bursts complete, 1 of 359 783 pings lost, 0 refused messages, no crash record |
| Free heap | 144 128 bytes after the boot (calculated 144 304), 114 264 lowest in N5 |

**Control panel and history, simulated readings:** `panel_test.py states --on`, `entry`, `wave` and `limits` with control: PASS (26, 50, 80 and 102 checks). `history_test.py t1`: the three interlocks pass. The temperature warning needs the sensor of the ANA board, so its three checks fail here.

**End:** version 0.32 is in both banks, the parameters are as before the tests, nothing was saved, and there is no new crash record.

**Open: these tests need a board with the ANA board, a DC link and a real output voltage:**

- The real stop times of T3, T4, T6 and T28 with S8, and the CM7 main loop (part 4 of `stop_test.py`).
- The faults `temperature` and `signal` (interlock 26) of `msg_time.py faults`, and the temperature warning of `history_test.py t1`.
- S8 (`limits`, `range`, `hold 600`), S9 up to 95 % of the DC link, and S10 with a real output.
- `tasks_test.py adc`, `i2c` and `loss`, and T25 with a calibration that is successful.
- S7 (`boots 20 ana`), the ADC and stream lists, and a real power cut during a write to the history (misc_issues M36).
