# Spec: one method for commands between tasks, and one owner of the regulation

**Status:** draft 2026-12-30 (user request of the same day). The decisions TM1–TM12 are open. No target has started. **Safety:** this spec changes the path that stops the output.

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

## 4. Decisions (open: the spec session presents them with its plan)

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
| T11 | M36 and M15, with their tests in `misc_issues` | as described there | as described there |
| T12 | ADC interrupt time and PWM underruns with 1000 stops and starts (TM4) | — | the interrupt time is not longer than its limit; 0 lost samples |
| T13 | Computer test of the message functions and of the PS start and stop rules, all sequences of 3 messages | — | R4 and R5 in each sequence |
| T14 | REGRESSION: Base, Machine states S1–S9, the calibration, the parameter store, the firmware update, N5; the stack and the heap of each task | — | pass; R14 |

## 6. Targets

- [ ] **S0 – Investigate and plan. No code change.** Make the interaction list again from the latest master. Run T1, T2, T3, T5, T6 and T10 on master (test builds only). Compare the options of TM1 with a small trial: time, memory, sequence. Present the plan and TM1–TM12 to the user.
- [ ] **S1 – The common message functions** and their computer test. *Accept:* T13.
- [ ] **S2 – The PS task is the only owner:** START, STOP, FAULT, RESET as messages; remove `ps_stop_loop()` and the flags; TM2, TM3, TM10. *Accept:* T1, T3, T4, T5, T6, T7, T8.
- [ ] **S3 – The path to CM7** (TM4, TM5) and the settings (TM6). *Accept:* T3, T9, T12.
- [ ] **S4 – The other tasks** (TM11, TM12). *Accept:* T2, T10, T11.
- [ ] **S5 – Records:** the tracker, the datasheet and `FEATURES.md` (only if a time or a feature changes for the user), `REGRESSION.md`, the memory map and the heap diagram, a page with the new communication rule for later specs. *Accept:* T14.

Each target must leave firmware that works. The session does not change the control path and the other tasks in the same step.

## 7. Files

- **CM4:** `ps.c/.h`, `machine.c/.h`, `supervisor.c/.h`, `application_commands.c`, `FreeRTOSTimer.c`, `adc_cal.c`, `ad7606c_params.c`, `ana_board.c`, `flash_store.c`, `fw_update.c`, `fw_update_tcp.c`, `control_panel.c`, one new file for the message functions.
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

(The spec session writes the before/after results, the findings and the open items here.)
