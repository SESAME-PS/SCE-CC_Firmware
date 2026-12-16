# Spec: CM4 machine task and system commands (fault A)

**Status:** draft 2026-12-03. Do this after [memory_layout.md](../Done/memory_layout/memory_layout.md) is finished. Decisions MT1 and MT2 (section 4) are open. No target has started.

This spec covers two CM4 task faults found in the memory layout work: the machine task (fault A, sections 1–3) and the low task stack margins (section 1.1).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem

Found in the M3 network stress test (memory_layout.md, section 10.2).

- **The tasks are never created.** These four tasks are compiled into CM4, but `main()` does not call their create functions:

  | Task | Create function | Handle |
  |---|---|---|
  | Machine (state machine) | `task_app_machine_create()` (`machine.c`) | `xCreatedMachineTask` |
  | PS (power supply) | `task_app_ps_create()` (`ps.c`) | `xCreatedPsTask` |
  | Logger | `task_app_logger_create()` (`logger.c`) | `xCreatedLoggerTask` |
  | CM4 regulator | `task_app_regulator_create()` (CM4 `regulator.c`) | `xCreatedRegulatorTask` |

- **The commands use the NULL handles.** `xTaskNotify()` with a NULL handle fails `configASSERT( xTaskToNotify )` in `tasks.c`, and `vAssertCalled()` stops CM4 with the interrupts off. These system commands (`SYS:COM n`, datastream type 0, or the console) do this:

  | Command | Number | Notifies |
  |---|---|---|
  | OFF, STANDBY, TRIGON, INTERLOCK, RESET | 1–5 | machine task |
  | START_LOGGER, STOP_LOGGER | 6, 7 | logger task |
  | CONTROL_REMOTE, CONTROL_LOCAL | 12, 13 | machine task, when `MACHINE_STATE` is OFF, INTERLOCK or LOCAL |
  | OSCILLOSCOPE_ENABLE / ARM / STOP / DISABLE | 14–17 | logger task |

- **What the user sees:** CM4 stops. There is no network, no console and no supervisor. CM7 continues to regulate, but nothing supervises it.
- **What is not affected:** the timers in `FreeRTOSTimer.c` have the machine, PS and regulator notifications commented out. The supervisor's machine notification (`supervisor.c:278`) is commented out too.
- **The machine task cannot be created alone.** 500 ms after it starts, it sends itself RESET, and RESET notifies the PS, logger, supervisor and regulator tasks. With only the machine task created, CM4 would stop at boot.
- **Not yet known:** whether these tasks were disabled on purpose, and whether their code still matches the current hardware and the CM7 regulator (the CM4 `regulator.c` is older than the CM7 voltage loop).

### 1.1 Low task stack margins

Seen after the M4 network stress test (memory_layout.md, section 10.3). `task-stats` shows the stack high-water mark (the fewest free words ever) of each task:

| Task | Stack size | Free words before the stress test | Free words after it |
|---|---|---|---|
| ANA Board | 128 words (`ANA_BOARD_TASK_STACK_SIZE` = 2 × `configMINIMAL_STACK_SIZE`) | 50 | **25** |
| `[DS] UDP` | 128 words (`DS_UDP_TASK_STACK_SIZE`, datastream default) | 43 | **25** |
| `[DS] TCP` | 128 words (`DS_TCP_TASK_STACK_SIZE`, datastream default) | 49 | **45** |
| Supervisor | 128 words (`SUPERVISOR_TASK_STACK_SIZE`) | 63 | **57** |

- 25 free words is 100 bytes. One deeper call path (an error branch, a `printf`, a nested interrupt frame with FPU state of 26 words on the task stack) can overflow it.
- `configCHECK_FOR_STACK_OVERFLOW` is 1 (`FreeRTOSConfig.h`): it checks only the stack pointer at a context switch, so it can miss an overflow that returns before the switch. `vApplicationStackOverflowHook()` is in `CM4/Core/Src/main.c`.
- The ANA Board task fell from 50 to 25 words during network load, which it does not take part in. This needs an explanation (an interrupt frame on its stack, a rare path such as an I2C error, or `printf`).
- Not checked: the other tasks under other loads (calibration, parameter save, SD card).
- **`[DS] TCP` fell to 17 free words** (2026-12-04, home Portenta) after binary-protocol tests on port 2009: writes refused with `VALUE_ERROR`, writes to read-only registers and control commands. After a reset, 1 000 reconnects, refusals and pipelined reads left 51 free words ([datastream_tcp.md](../Done/datastream_tcp/datastream_tcp.md), 6.3). So one of these packet paths (through `dsProcessPacket()` and the application callbacks) is deep. Find it in T4.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | No system command, from any interface, can stop CM4 through a NULL task handle. |
| R2 | A command whose task does not run is refused with `SYS_COMMAND_ERROR`, and the reason is visible (for example in `WARNINGS` or a log line). |
| R3 | If the state machine is brought back (decision MT1), it is reviewed against the current power stage, the CM7 voltage loop and the interlocks before it can drive outputs. |
| R4 | Every `xTaskNotify()` in CM4 application code goes to a task that exists, or is guarded. A build-time or start-time check finds a new unguarded case. |
| R5 | Every CM4 task keeps at least 25 % of its stack free (high-water mark) in the worst measured load: the M3 network stress test, ADC calibration, a parameter save and console use at the same time. |
| R6 | A stack overflow is detected reliably and reported (`configCHECK_FOR_STACK_OVERFLOW` 2, a hook that records the task name), not only on a context switch. |

## 3. Design options

| | A: guard and refuse | B: bring back the state machine |
|---|---|---|
| What | Each notify to these tasks checks the handle. A NULL handle gives `SYS_COMMAND_ERROR`. | Review and create the machine, PS, logger and regulator tasks. |
| Behaviour change | none, except no halt | large: the state machine drives `PS_STATE`, the PS outputs and the regulator |
| Risk | low | high; needs rig tests with the supply on |
| Effort | small | large; its own design review |

A helper such as `app_notify(TaskHandle_t, uint32_t)` that returns false for a NULL handle keeps option A short. It also gives one place to log or count refused commands.

## 4. Decisions for the user

| ID | Question | Recommendation |
|---|---|---|
| MT1 | Guard only (A), or bring back the state machine (B)? | A first; B as a separate design if the state machine is still wanted. |
| MT2 | Stack sizes: set each task from its measured worst case plus 25 %, or one larger default for all? Change the datastream defaults in the library, or override them in `ds_app_config.h`? | Per task from measurements; override in `ds_app_config.h`, and raise the library default in its next release. |

## 5. Targets

- [ ] **T0 – Decisions MT1 and MT2 recorded.**
- [ ] **T1 – Guard (option A):**
  - the notify helper, used by every notify in `application_commands.c` and `machine.c`;
  - refused commands give `SYS_COMMAND_ERROR`, plus a log line or a `WARNINGS` bit.
  - *Accept:* `SYS:COM 1` to `7` and `12` to `17`, from the console and from datastream TCP and UDP, each give `SYS_COMMAND_ERROR`; CM4 keeps running; `sys-stats` and ping work after each one.
- [ ] **T2 – Review of the state machine (only for option B):** a written review of `machine.c`, `ps.c`, `logger.c` and CM4 `regulator.c` against the current hardware and the CM7 loop. List what to keep, change or remove.
- [ ] **T3 – State machine running (only for option B):** create the reviewed tasks in `main()`.
  - *Accept:* boot, RESET, OFF → STANDBY → TRIGON → STANDBY → OFF and INTERLOCK on the rig with the supply on; the interlocks trip as before.
- [ ] **T4 – Stack margins (section 1.1):**
  - find the deep paths of the ANA Board, datastream UDP/TCP and Supervisor tasks (call-graph stack usage from `-fstack-usage`, and the high-water marks);
  - set `configCHECK_FOR_STACK_OVERFLOW` to 2 and make the hook record the task name (for example in a register or a log line) before it stops;
  - set the stack sizes per decision MT2.
  - *Accept:* every task has 25 % or more of its stack free after the worst measured load of R5; a test task that overflows on purpose is caught by the hook.
  - **Note (2026-12-14):** [task_stack_sizing](../Done/task_stack_sizing/task_stack_sizing.md) did most of T4 for the tasks that run today: method 2, a hook that halts with the task name, and sizes from measurements. What stays for this spec is test MB5.

## 6. Tests from other specs

Other specs could not run these tests, because the machine task does not run (fault A). Rule: a session reports a blocked test, and the orchestrator adds it here (`CLAUDE.md`, user rule 2026-12-14). Run each test when this spec makes its command work. Record the result here and in the spec it came from.

**Note for MT1:** option A (guard and refuse) makes the commands give `SYS_COMMAND_ERROR`, so MB1–MB4 still cannot pass with option A alone. They need RESET and the state commands to work (option B, or a minimal RESET path).

| ID | From spec | Test | Passes if |
|---|---|---|---|
| MB1 | [i2c_bus_recovery](../Done/i2c_bus_recovery/i2c_bus_recovery.md) | Make an ANA board I2C fault, so `ANA_I2C_WARNING_BIT` is set. Send the operator Reset (`SYS:COM 5`). | CM4 continues; the bit stays set until the Reset; the Reset clears it |
| MB2 | [failure_hooks](../Done/failure_hooks/failure_hooks.md) T6 | On a test build with `FAULT_TEST` 1, set `WARNINGS` bits 10 (crash) and 11 (malloc) with `FAULT:TEST ASSERT` and `FAULT:TEST MALLOC`. Read `WARNINGS`. Send the operator Reset. | the crash and malloc bits stay set until the Reset; the Reset clears them; the Reset itself makes no crash record |
| MB3 | [firmware_update](../Done/firmware_update/firmware_update.md) T8 | Send FW apply (command 20) and rollback (21) in STANDBY and TRIGGER ON; then in INTERLOCK | refused with the STATE status in STANDBY and TRIGGER ON; accepted in INTERLOCK (and in OFF, as today) |
| MB4 | [register_parameter_duplicates](../Done/register_parameter_duplicates/register_parameter_duplicates.md) T1, T2 | Send the Reset, so `SUPERVISOR_STATE` is ON. Set an interlock limit below the measured value. | the `INTERLOCKS` bit of that limit is set, and the supply stops |
| MB5 | [task_stack_sizing](../Done/task_stack_sizing/task_stack_sizing.md) | Run `stackrun.py` and N5 with the tasks that this spec creates (Machine, and PS, Logger, Regulator if MT1 is B) | each new task has at least 25 % of its stack free; sizes follow the task_stack_sizing rule |
| MB6 | [adc_input_range](../Done/adc_input_range/adc_input_range.md) T6 | Put the machine in STANDBY or TRIGGER ON (command 2 or 3), with the regulator on. Send command 18 (or Load a set) that changes the input mode of channel 0 or 1. | the change is refused while the regulator runs; CM4 continues; the channel mode and the ADC range do not change |
