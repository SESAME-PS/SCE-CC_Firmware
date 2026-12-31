# Communication between the tasks of CM4

This page gives the rule for each new task and each new command. The reasons and the measurements are in the spec `task_messages`. The code is in `CM4/application/source/task_message.c`.

## Which method

| You want to | Use | Example |
|---|---|---|
| tell a task to do something | **a message** in the queue of that task | START_LOOP, STOP_LOOP, RESET, SAVE_PARAMETERS, COPY_SETTINGS |
| show what a task is or measures | **a register with one writer** | `MACHINE_STATE`, `PS_STATE`, `V_PS_MEAS` |
| look at the hardware again and again | **a POLL message** from a timer | the 100 Hz check of the power supply |

Rules:

1. No command waits for a poll. A task that finds a command in a flag or a register in its poll is an error.
2. Only the PS task starts and stops the regulation, and only the PS task writes the settings for CM7. Other tasks send it a message.
3. A command that turns the output off has priority over a command that turns it on. Send it with `task_send_urgent()`.
4. All commands of the interfaces that have a rule for the machine state go to the Machine: `machine_command()`. The Machine gives each one to one task. It has one line for each command in one table (`m_rules[]` in `machine.c`), and it checks the line once, when it does the command. Then it answers the interface.
   Direct paths: the STOP_LOOP of the Supervisor to the PS task, the settings for CM7, and Save.
5. Data and hardware that must change together belong to one task. The ANA18b task has the I2C bus of the ANA board, its switches, the ADC setup and the calibration, so nothing moves a switch during a measurement.
6. Only one work at a time: an ADC calibration, an ADC setup, a Load, or an installation or a rollback. `check_no_work()` in `machine.c` is the one check for all of them, also for STANDBY and ON.
7. A register can be used for a check ("is this permitted now?"), but never as a command.

## How to send

| Function | Use it for |
|---|---|
| `task_send()` | a normal command |
| `task_send_urgent()` | STOP_LOOP and SUPERVISOR_INTERLOCK_SET. It can use the 2 places that the other messages cannot use. It makes each older START_LOOP invalid |
| `task_send_once()` | POLL, COPY_SETTINGS, SAVE_HISTORY, CLIENT_CONNECTED: a message that says "look again". Only one waits |

- No send function waits. Each one returns false if the message has no place. Do something with this result, or write in a comment why it cannot occur.
- Write the data first, then send the message. The receiver can run before the send function returns.
- Do not send from an interrupt. Do not use `xTaskNotify()` for a command: a second notification replaces the first one. The answer of the Machine is the only exception, because one interface waits for one answer.
- A receiver asks `task_message_is_old()` before it does a START_LOOP.

## How to get an answer

- **The sender has a queue:** the receiver sends a normal message with its own type, for example `PS_START_REFUSED` or `SUPERVISOR_RESET_DONE`. The sender continues to receive messages. It must stay safe if the message does not come or comes late: for example, the Machine sends a STOP_LOOP when it gets `PS_START_REFUSED`.
- **The sender has no queue** (a console or a network task): `machine_command()` sends the command and waits for the answer of the Machine, 100 ms at most (`MACHINE_ANSWER_MS`). The answer is "accepted" or the reason (`refusal_t` in `apptypes.h`). It is a task notification with index 1, which has no other use. It holds the number of the command, so a late answer does not count for a newer command.
  The datastream sends the number of the reason in the value field, and a console shows its text. "Accepted" is not "done": the result comes in a register, for example `MACHINE_STATE` or `ADC_CAL_STATUS`.
- **No answer (reason 15):** the Machine is late or hangs. The command can still occur later. Read `MACHINE_STATE` before a new command.
- **Only an interface calls `machine_command()`.** The PS task, the Supervisor and the Machine never wait for another task. A task that wants work from the Machine uses `task_send()` with the value 0: then the Machine sends no answer.
- A task never waits to send an answer.

## A new task

1. Add its number to `task_id_t` in `task_message.h`, and its message type to `apptypes.h`.
2. Call `task_queue_create()` in its create function, before `xTaskCreate()`. A queue takes about 170 bytes of the heap: update the heap diagram.
3. Wait only in `task_receive()`.
4. Make sure that the number of message types that can wait at the same time is at most 4 (`TASK_QUEUE_LENGTH` minus `TASK_QUEUE_URGENT`).

## Names

1. An order starts with a verb: `START_LOOP`, `LOAD_PARAMETERS`.
2. A report tells what occurred and names its task: `PS_START_REFUSED`, `SUPERVISOR_RESET_DONE`.
3. One action has one name in each task: `CONFIGURE_ADC` in the Machine and in the ANA18b task.
4. A state does not have the same name as an order: `ON` is only a state of the machine. The PS task is `RUNNING`, and the Supervisor is `OK` or `INTERLOCK`.

## A new command for an interface

1. Add its message to `machine_message_t`, before `machine_message_COMMANDS`.
2. Add its line to `m_rules[]`: the states, the check that gives the reason, and the action.
3. If the task has its own conditions or a status register, give it a start function that checks them, shows the work in the status register and sends the message (see `flash_store_start_load()`). A `refused` function shows a refusal in the register.
4. Add one line to `do_sys_command()` in `application_commands.c`.
5. Add it to `machine_rules_host_test.c`.

## A new setting for CM7

1. Add it to `write_cm7_settings()` in `ps.c`.
2. A write through the datastream, a console or the panel sends COPY_SETTINGS already. Other code that writes the register or the parameter calls `ps_settings_changed()` after the write.

## Exceptions

| Place | Reason |
|---|---|
| The direct stop in the Supervisor (`check_outputs_obey()`) | the last protection, if the PS task or CM7 does not obey a STOP_LOOP |
| The crash path (`outputs_off()`) | no task runs after a crash |
| `ad7606c_wait_configured()` looks each 5 ms | CM7 has no interrupt to CM4 for this answer |
| The ANA18b task waits in `ana18b_delay()` during a calibration | the wait continues the check of the ANA board each 100 ms. A message that comes in this time waits in the queue; the Machine sends no second one |
| CM7 reads a start and the settings at 100 Hz | CM7 has no RTOS. Only a stop uses an interrupt (hardware semaphore 1) |
| The SD card logger uses task notifications | not changed by the spec |

## Checks

- `Documents_Tools/test_scripts/check_ownership.py` (no board): writers of the regulation, polled commands, writers of a setting without a message. Each number must be 0.
- `task_message_host_test.sh` (no board): the message functions.
- `machine_rules_host_test.sh` (no board): each command in each state, the reasons, and what the Machine does with each message.
- `sys-stats`, line "Task Messages": refused messages. It must stay 0 in normal operation.
