# Spec: CM4 machine task and system commands (fault A)

**Status:** draft 2026-12-03. **Done 2026-12-27** (merged 2026-12-17), branch `machine/machine-task`. All targets pass; MB4 with the supply on passed on 2026-12-27. Decisions MT1–MT7 recorded 2026-12-16, MT8 2026-12-17 (section 4). Plan approved by the user 2026-12-16.

**Script move (2026-12-23):** `t_range.py` (from `Done/adc_input_range`) moved to `Documents_Tools/test_scripts/` (spec udp_streaming). Run the copy there; it writes its records into `logs/` of the current folder. The logs in this folder were made with the old copy.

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
  | OFF, STANDBY, TRIGON, RESET | 1, 2, 3, 5 | machine task |
  | INTERLOCK | 4 | Supervisor (`SOFT_INTERLOCK`); does not halt (corrected 2026-12-16) |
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
- **`[DS] TCP` fell to 17 free words** (2026-12-04, home Portenta) after binary-protocol tests on port 2009: writes refused with `VALUE_ERROR`, writes to read-only registers and control commands. After a reset, 1 000 reconnects, refusals and pipelined reads left 51 free words ([datastream_tcp.md](../../Done/datastream_tcp/datastream_tcp.md), 6.3). So one of these packet paths (through `dsProcessPacket()` and the application callbacks) is deep. Find it in T4.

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

Recorded 2026-12-16. The user also compared the AGPS machine task (a hub that takes requests from the other tasks and sends messages to them) before MT1.

| ID | Question | Decision |
|---|---|---|
| MT1 | Guard only (A), the old state machine (B), or a minimal state path (C)? | **C.** The guard (`app_notify()`), plus one small Machine task with the states OFF, STANDBY, ON and INTERLOCK (MT7). **No RAMPINGUP or RAMPINGDN.** The PS, Logger and CM4 Regulator tasks are not created. Their commands (6, 7, 12–17) give `SYS_COMMAND_ERROR`. |
| MT2 | Stack sizes | **Closed by [task_stack_sizing](../../Done/task_stack_sizing/task_stack_sizing.md):** per task, the larger of 25 % and 32 words over the measured worst case, rounded up to 32 words; datastream sizes in `ds_app_config.h`. The Machine task uses the same rule (MB5). |
| MT3 | `REGULATOR_ENABLE` | **Removed from the registers** (user, 2026-12-16; first decision: read-only). `MACHINE_STATE` takes its place: the Supervisor sets `SHARED.regulator_enable` only in ON (MT7), with no interlock and no calibration. `REGULATOR_STATE` shows what CM7 does. Register numbers: only `PARAMS_SET` moves, 95 → 94 (it was after `REGULATOR_ENABLE`); all others are the same as on master. The scripts that use `PARAMS_SET` (`fw_update.py`, `pset.py`, `t5_stage.py`, `t11_params.py`, `t_dup.py`, `t_range.py`) read it from the header. |
| MT4 | The PS and interlock pins are all `LED_G_Pin` | **Compile out** the pin-based interlocks (EXTERNAL, PS fault) and `readInputs()` with a switch in `application_pins.h`, until the CC board pins are assigned. |
| MT5 | State at boot | **OFF, with the Supervisor ON from boot.** The interlocks are checked from boot. WARNINGS and INTERLOCKS are not cleared at boot (only the operator Reset clears them). |
| MT6 | No lost INTERLOCK | **The Supervisor stops the CM7 loop directly and sends the INTERLOCK event to the Machine.** `FIRST_INTERLOCK` and `SECOND_INTERLOCK` keep the order. Backup: the Machine reads `SUPERVISOR_STATE` at its 10 Hz poll, so an event that a command overwrites still gives INTERLOCK within 100 ms. |
| MT7 | TRIGON (from AGPS; this is not a triggered system) | **TRIGON becomes ON** (state 4, command 3). **STANDBY means ready with the loop off**; only ON runs the CM7 loop. OFF → STANDBY → ON; ON → STANDBY stops the loop. |
| MT8 | Two copies of the state rules (the command reply in `application_commands.c` and the Machine task) | **One source of truth** (user, 2026-12-17, option 1 of 3): the rule table `m_rules[]` in `machine.c`. `machine_next_state()` decides; `machine_request()` (the system commands) and the task both use it. `machine_allows_config()` (OFF or INTERLOCK) replaces the copies of that check in `fw_update.c`, `flash_store.c`, `ana_board.c` and ADC configure. The ADC calibration stays stricter (OFF only). Not chosen: the task answers each request (blocks the caller), and the caller does the transition under a mutex. |

## 5. Targets

Targets for option C (MT1). The old T1–T4 of options A and B are replaced. Each finding has a test before the fix and the same test after it (`CLAUDE.md`).

| State | From | Command | The CM7 loop (`SHARED.regulator_enable`) |
|---|---|---|---|
| OFF | boot; STANDBY or ON (1); INTERLOCK and Reset (5) | 1 | off |
| STANDBY | OFF (2), only with the Supervisor ON (no interlock) and no ADC calibration; ON (2) | 2 | off |
| ON | STANDBY (3) | 3 | on |
| INTERLOCK | any: an interlock, or the soft interlock (4) | — | off; the Supervisor also stops the loop by itself while `INTERLOCKS` ≠ 0 |

A command in a state that does not permit it gives `SYS_COMMAND_ERROR`. Commands 6, 7 and 14–17 (no Logger task) and 12, 13 (no PS pins) give `SYS_COMMAND_ERROR`.

- [x] **T0 – Decisions MT1–MT7 recorded.** 2026-12-16.
- [x] **T1 – Guard.** 2026-12-16. `app_notify()` (`application_config.h`): it sends only to a task that exists. It is used by every notify in `application_commands.c`, `machine.c`, and the new notifies in `supervisor.c` and `FreeRTOSTimer.c`. `check_notify.py` is the R4 check.
  - *Test (R1):* `mt_test.py fault_a` on master: command 1 gives a crash record. After: `mt_test.py t1` over TCP and UDP, and `SYS:COM n` on the USB and TCP consoles, for commands 1–7 and 12–17: no crash, `CRASH_COUNT` stays the same, the board answers after each one.
  - *Result (R1), 2026-12-16:* before, master `a62fbb7` after a power-cycle: command 1 gave no reply, the board reset, `CRASH_COUNT` 7 → 8, new record `#8 CM4 ASSERT task=[DS] TCP tasks.c:7845`, WARNINGS bit 10 (`logs/fault_a_master_a62fbb7.txt`). After: all 13 commands over datastream TCP and UDP (`logs/t1_after_tcp.txt`, `logs/t1_after_udp.txt`), the USB console (`logs/t1_after_usb.txt`) and the TCP CLI (`logs/t1_after_tcpcli.txt`): no crash, `CRASH_COUNT` stays 8, the board answers after each command. Replies: 2, 3, 4, 5 OK (in the state sequence of the test); 1 (from OFF), 6, 7, 12–17 `SYS_COMMAND_ERROR`.
  - *R2:* the reason is the `SYS_COMMAND_ERROR` reply and `MACHINE_STATE`. No debug log line: its buffer would be on the `[DS] TCP` stack, which is near its limit (plan change, reported to the user).
  - *Test (R4):* `check_notify.py`. Master `a62fbb7`: **12** raw notifies to tasks that are not created (`logs/r4_check_master_a62fbb7.txt`). Branch: **0** (`logs/r4_check_after.txt`). 2026-12-16.
- [x] **T2 – Review of the old tasks.** See section 7. 2026-12-16.
- [x] **T3 – Minimal Machine task.** 2026-12-16. `machine.c` rewritten; created in `main()`. The Supervisor is ON from boot, stops the loop while `INTERLOCKS` ≠ 0, and sends INTERLOCK to the Machine. The 10 Hz timer sends POLL. The `REGULATOR_ENABLE` register is removed; the Supervisor starts the loop from `MACHINE_STATE`. The pin-based interlocks are compiled out (`PS_PINS_ASSIGNED` 0). DSHub profile: states OFF/STANDBY/ON/INTERLOCK, button "On", `REGULATOR_STATE` in place of the loop switch; commands 12 and 13 removed.
  - *Test before:* master `a62fbb7`: `SUPERVISOR_STATE` is UNDEFINED, an interlock limit below the measured value sets no bit (F3), `MACHINE_STATE` stays 0.
  - *Test after:* `mt_test.py t3`: the table above, the refusals, the soft interlock stops the loop (`REGULATOR_STATE` 0), the Reset goes to OFF and clears INTERLOCKS and WARNINGS.
  - *Result before (master `a62fbb7`, `logs/t3_before_master_a62fbb7.txt`):* `SUPERVISOR_STATE` 999 (UNDEFINED), `MACHINE_STATE` 0. Command 4 set `INTERLOCKS` 0x8000, and nothing reacted: the state stayed UNDEFINED and OFF.
  - *Result after (`logs/t3_after.txt`, 2026-12-16, no supply, PWM on with the user's OK):* 18 of 18 checks pass. Boot: OFF, Supervisor ON. Command 3 and 1 refused in OFF; 2 → STANDBY (loop off); 3 → ON (`REGULATOR_STATE` 3); 2 → STANDBY (loop off); 1 → OFF; 4 → INTERLOCK, `INTERLOCKS` 0x8000, loop off; 2 and 3 refused in INTERLOCK; 5 → OFF, `INTERLOCKS` and `WARNINGS` 0; 12 and 13 refused. The USB and TCP CLI runs of T1 show the same path.
- [x] **T4 – MB5.** 2026-12-17. Worst case 37 of 128 words used → **96 words** by the TS1/TS2 rule (`MACHINE_TASK_STACK_SIZE`). Final build, measured: 65 free at boot, 59 after the Machine paths (61 %); free heap 150 544 B at boot (`logs/final_build_boot.txt`). Heap diagram updated (`heap_section.py`, section 5 of `memory_map.html`).
- [x] **T5 – MB1–MB6** (section 6.1), recorded here and in each source spec. 2026-12-17. All pass. MB4 and MB6 ran without the supply: MB4 is to repeat with the supply on (the supply output stops).

Builds (2026-12-16, full: all objects deleted): CM7 2 warnings, CM4 40, the same warnings as master. `logs/build_warnings.txt`.

## 6. Tests from other specs

Other specs could not run these tests, because the machine task does not run (fault A). Rule: a session reports a blocked test, and the orchestrator adds it here (`CLAUDE.md`, user rule 2026-12-14). Run each test when this spec makes its command work. Record the result here and in the spec it came from.

**Note for MT1:** option A (guard and refuse) makes the commands give `SYS_COMMAND_ERROR`, so MB1–MB4 still cannot pass with option A alone. They need RESET and the state commands to work (option B, or a minimal RESET path).

| ID | From spec | Test | Passes if |
|---|---|---|---|
| MB1 | [i2c_bus_recovery](../i2c_bus_recovery/i2c_bus_recovery.md) | Make an ANA board I2C fault, so `ANA_I2C_WARNING_BIT` is set. Send the operator Reset (`SYS:COM 5`). | CM4 continues; the bit stays set until the Reset; the Reset clears it |
| MB2 | [failure_hooks](../../Done/failure_hooks/failure_hooks.md) T6 | On a test build with `FAULT_TEST` 1, set `WARNINGS` bits 10 (crash) and 11 (malloc) with `FAULT:TEST ASSERT` and `FAULT:TEST MALLOC`. Read `WARNINGS`. Send the operator Reset. | the crash and malloc bits stay set until the Reset; the Reset clears them; the Reset itself makes no crash record |
| MB3 | [firmware_update](../../Done/firmware_update/firmware_update.md) T8 | Send FW apply (command 20) and rollback (21) in STANDBY and ON; then in INTERLOCK | refused with the STATE status in STANDBY and ON; accepted in INTERLOCK (and in OFF, as today) |
| MB4 | [register_parameter_duplicates](../../Done/register_parameter_duplicates/register_parameter_duplicates.md) T1, T2 | Send the Reset, so `SUPERVISOR_STATE` is ON. Set an interlock limit below the measured value. | the `INTERLOCKS` bit of that limit is set, and the supply stops |
| MB5 | [task_stack_sizing](../../Done/task_stack_sizing/task_stack_sizing.md) | Run `stackrun.py` and N5 with the tasks that this spec creates (Machine, and PS, Logger, Regulator if MT1 is B) | each new task has at least 25 % of its stack free; sizes follow the task_stack_sizing rule |
| MB6 | [adc_input_range](../../Done/adc_input_range/adc_input_range.md) T6 | Put the machine in ON (commands 2, then 3), so the regulator runs. Send command 18 (or Load a set) that changes the input mode of channel 0 or 1. | the change is refused while the regulator runs; CM4 continues; the channel mode and the ADC range do not change |

### 6.1 Results (2026-12-16 and 2026-12-17, branch `machine/machine-task`, no supply; the PWM ran in ON with the user's OK)

| ID | Result | Log |
|---|---|---|
| MB1 | **Pass** (2026-12-17). SDA on GND by the user: WARNINGS bit 8 set at 31 s with `ANA_I2C_STATUS` 3 (bus stuck); after the release the status went back to 0 at 46 s and bit 8 stayed set until the Reset at 180 s; the Reset cleared it (0x100 → 0). CM4 kept running; `CRASH_COUNT` unchanged. | `logs/mb1.txt` |
| MB2 | **Pass** (2026-12-17). Test build `FAULT_TEST` 1, after a power-cycle: `FAULT:TEST ASSERT` → record #9 (`[A] USB CLI main.c:771`), restart, `CRASH_COUNT` 9, WARNINGS 0x400; `FAULT:TEST MALLOC` → 0xC00, the board continues; Reset → WARNINGS 0, `CRASH_COUNT` stays 9, the log stays at 9 records (the Reset makes no crash record). The first state read in the log failed: the board was not on the network yet. | `logs/mb2.txt` |
| MB3 | **Pass.** In STANDBY and ON, commands 20 and 21 are refused, `FW_UPDATE_ERROR` 19 (STATE). In INTERLOCK (soft interlock), command 20 is accepted (status 0): the staged image (this build, staged by stackrun T3g) was installed, the board started from the other bank (`FW_ACTIVE_BANK` 2 → 1), `FW_LAST_RESULT` 4 (INSTALLED), state OFF, `CRASH_COUNT` unchanged. Rollback (21) in INTERLOCK was not sent: it would swap the banks again (same gate as 20, code review). | `logs/mb3.txt`, `logs/mb3_interlock_install.txt` |
| MB4 | **Pass, without the supply.** In ON, `V_PS_INTERLOCK_VAL` (live, not saved) set 1 V below `V_PS_MEAS`: `INTERLOCKS` 0x4 (V_PS), `FIRST_INTERLOCK` 0x4, INTERLOCK about 5 ms after the write (with the read time), `REGULATOR_STATE` 0 (the CM7 loop stopped), ON refused; the old limit written back; Reset → OFF. To repeat with the supply on (the supply output stops). | `logs/mb4_no_supply.txt` |
| MB4, supply on | **Pass** (2026-12-27, master eb03eca2, 6.0 V, load connected). At 1.0 V: INTERLOCK 4 ms after the limit change, `REGULATOR_STATE` 0, ON refused, limit written back, Reset → OFF. The output after a trip was measured with the DC link limit: 0.0002 V. | [interlock_review](../../Pending/interlock_review/interlock_review.md) section 7.12 |
| MB5 | **Pass.** From a fresh boot: stackrun steps S0, T1, T2a, T3a–T3c, T3e, T3g, T3h (T3d not run: it saves into the selected set, which holds data), the Machine paths (`mt_test.py t3`, `mb_test.py mb4`, `mb6`), then N5 with the machine in ON. `[A] Machine` (128 words): 97 free at boot, 91 at the worst (37 used, 71 % free). New size by the TS1/TS2 rule: **96 words** (calculated: 59 free, 61 %). All other tasks ≥ 25 % free (lowest: `IP-task` 25.4 %, after N5). N5: 0 errors, 0 % ping loss (351 696 packets), 4 779 of 4 779 UDP bursts full, minimum free heap 120 824 B; MSP 660 of 1 536 B free. | `logs/mb5_stackrun_n5.csv`, `logs/mb5_n5_netstress.txt` |
| MB6 | **Pass, without the supply.** In ON (`REGULATOR_STATE` 3): ADC configure (18) and Load Parameters (8) refused; `ADC_RANGE_APPLIED` and `ADC_CONFIG_COUNT` unchanged; still ON. | `logs/mb6_no_supply.txt` |

**Retest after MT8 (one rule table), 2026-12-17,** final build (`FAULT_TEST` 0, Machine stack 96), flash bank 1, no supply: `mt_test.py t1 tcp` 13/13, `t1 udp` 13/13, `t3` 18/18, `mb_test.py mb3` 8/8, `mb6` 7/7, all pass. In mb3 nothing was staged, so command 20 ran in INTERLOCK: `FW_UPDATE_ERROR` 16 (NOT_STAGED), not 19: the state gate passes through `machine_allows_config()`. `CRASH_COUNT` stays 9. Build: CM7 2, CM4 40 warnings (same as master); `check_notify.py` 0. Logs: `logs/retest_*.txt`.

Findings during these tests:
- **F12:** WARNINGS bit 8 (ANA I2C) was set at the end of the stack run and N5, with no operator action. It stayed latched (correct). The cause is not known (misc_issues item).
- **F13:** `V_PS_MEAS` read exactly 2.000 V with no supply. CM7 publishes `vout_measured` only while the loop runs, so with the loop off the V_PS interlock compares an old value (misc_issues item; not changed here).

## 7. Review of the old tasks (T2, 2026-12-16)

The code before this spec (master `a62fbb7`). The Machine, PS, Logger and CM4 Regulator tasks were not created; `MACHINE_STATE` was never written.

| # | Finding | Effect on master | This spec |
|---|---|---|---|
| F1 | Commands 1, 2, 3, 5, 6, 7 and 12–17 notify NULL handles (`application_commands.c`). Command 4 goes to the Supervisor and does not crash. | crash record and reset (fault A) | `app_notify()` |
| F2 | Nothing writes `MACHINE_STATE`: it stays 0 = OFF. | every "OFF or INTERLOCK only" check passes always (FW apply, Load, ADC cal, ADC configure, ANA setup) | the Machine task owns it |
| F3 | Only the machine RESET sends `supervisor_message_RESET`, so `SUPERVISOR_STATE` stays UNDEFINED. | `checkInterlocks()` does nothing: no interlock is checked; WARNINGS can never be cleared | Supervisor ON from boot (MT5); the Reset works |
| F4 | An interlock does not stop the power stage (the machine notify was commented out; `regulator_enable` follows only `REGULATOR_ENABLE`). | the PWM continues after an interlock | Supervisor hard stop and INTERLOCK event (MT6) |
| F5 | All PS and interlock pins are `LED_G_Pin`, which the LED task toggles. | with the Supervisor ON, EXTERNAL and PS fault would trip at random | compiled out (MT4) |
| F6 | CM4 `regulator.c` is an empty shell (PI and DAC writes commented out); the Supervisor writes `REGULATOR_STATE` from CM7. | would conflict with the CM7 loop | not created; **remove** in a later clean-up |
| F7 | `logger.c` is a dead path; the ADC store replaces it. | — | not created; commands refused; **remove or replace** in the capture-engine work |
| F8 | The old machine task waits for PS `ON_mon` (an LED pin) and a CM4 regulator state that never changes; its POLL was commented out; its automatic RESET at boot would clear WARNINGS. | STANDBY never reached | replaced (no ramp states, no automatic Reset) |
| F9 | `REGULATOR_ENABLE` (RW) starts the PWM in any state. | MB6 cannot pass | removed; `MACHINE_STATE` ON drives the loop (MT3) |
| F10 | `ps.c`: keep for later. When the CC board pins exist, it becomes a partner of the Machine (ON/OFF, interlock, remote/local). | — | not created |
| F11 | One notification slot with overwrite: a command (priority 6) can overwrite an INTERLOCK event before the Machine (priority 4) runs. Found by code review. | — | the hard stop and the 10 Hz `SUPERVISOR_STATE` check (MT6); a Reset that overwrote an INTERLOCK first goes to INTERLOCK, then OFF |
