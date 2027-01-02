# Spec tracker

One line for each spec, then a short record. Read the spec itself for the details.

**Rule:** update this file each time a spec is created, changes status or is finished (see the "Spec tracker" rule in `CLAUDE.md` at the top of the repository).

**Status words:** Draft (written, not started) · Active (work started) · Pending (merged, but tests remain; folder `Pending/`) · Done (all targets pass) · Closed (the user closed it with an item left open) · Replaced (a different spec has its work). Only the user decides that a spec with remaining tests is Closed.

## Overview

| Spec | Status | Created | Implemented | Main result |
|---|---|---|---|---|
| [parameter_sets_qspi](Done/parameter_sets_qspi/parameter_sets_qspi.md) | Done | 2026-12-01 | 2026-12-04 | 8 parameter sets in QSPI flash, with A/B copies |
| [memory_layout](Done/memory_layout/memory_layout.md) | Done | 2026-12-03 | 2026-12-03 | 488 KB AXI SRAM freed; ADC interrupt worst case 7.8 % lower |
| [datastream_tcp](Done/datastream_tcp/datastream_tcp.md) | Done | 2026-12-03 | 2026-12-04 | Reconnect always works; pipelined reads about 70 × faster |
| [tcp_servers](Done/tcp_servers/tcp_servers.md) | Done | 2026-12-04 | 2026-12-05 | No more port lock-out on the TCP servers |
| [network_interface](Done/network_interface/network_interface.md) | Done | 2026-12-04 | 2026-12-05 | FreeRTOS+TCP V4.4.2; 13 driver defects fixed |
| [dump_cable_stall](Done/dump_cable_stall/dump_cable_stall.md) | Done | 2026-12-05 | 2026-12-05 | No 60 s TCP stall after a cable pull during a log dump; dumps 8–68 × faster |
| [adc_sdram_storage](Done/adc_sdram_storage/adc_sdram_storage.md) | Done | 2026-12-02 | 2026-12-17 | Every ADC reading kept for 4.0 s in SDRAM; 0 drops; regulation unchanged |
| [udp_streaming](Done/udp_streaming/udp_streaming.md) | Done | 2026-12-02 | 2026-12-23 | 16 channels (ADC + loop values) streamed at 48 kHz on UDP 2012 with 0 loss; the control loop is not disturbed |
| [i2c_bus_recovery](Done/i2c_bus_recovery/i2c_bus_recovery.md) | Done | 2026-12-03 | 2026-12-06 | ANA board I2C faults recovered and reported; ADC programmed again after a board power loss |
| [isr_order](isr_order/isr_order.md) | Draft | 2026-12-03 | — | — |
| [machine_task](Done/machine_task/machine_task.md) | Done | 2026-12-03 | 2026-12-17 | No system command can stop CM4; states OFF/STANDBY/ON/INTERLOCK drive the CM7 loop; interlocks checked from boot |
| [firmware_download](Done/firmware_download/firmware_download.md) | Done | 2026-12-04 | 2026-12-07 | Unused TCP download server removed (FD1 = A); binaries unchanged |
| [network_driver_unified](network_driver_unified/network_driver_unified.md) | Draft | 2026-12-05 | — | — |
| [udp_request_bursts](Done/udp_request_bursts/udp_request_bursts.md) | Done | 2026-12-05 | 2026-12-05 | Client rule (100 µs gap): all UDP replies, 0 frames lost |
| [datastream_reply_batching](Done/datastream_reply_batching/datastream_reply_batching.md) | Done | 2026-12-05 | 2026-12-06 | One TCP segment for 96 replies; a lost client no longer stops other TCP sockets |
| [link_loss_detection](Done/link_loss_detection/link_loss_detection.md) | Done | 2026-12-05 | 2026-12-24 | Each link loss longer than 1.1 s is seen (before: 11 of 40); LED1 shows the link state again after a loss |
| [log_dump_source](log_dump_source/log_dump_source.md) | Draft | 2026-12-05 | — | — |
| [udp_multi_request](udp_multi_request/udp_multi_request.md) | Draft | 2026-12-05 | — | — |
| [firmware_update](Done/firmware_update/firmware_update.md) | Closed | 2026-12-07 | 2026-12-13 (INTERLOCK cases passed in machine_task, 2026-12-17) | Firmware update over Ethernet in about 25 s; a power cut at any step leaves a bootable image |
| [task_stats_overflow](Done/task_stats_overflow/task_stats_overflow.md) | Done | 2026-12-08 | 2026-12-08 | 19 tasks no longer stop CM4; stats output never passes its buffer |
| [register_parameter_duplicates](Done/register_parameter_duplicates/register_parameter_duplicates.md) | Done | 2026-12-13 | 2026-12-13 | 13 registers that copied a parameter removed; a parameter write or Load is in force in < 0.5 s |
| [task_stack_sizing](Done/task_stack_sizing/task_stack_sizing.md) | Done | 2026-12-13 | 2026-12-14 | Each stack from its measured worst case: all ≥ 25 % free; overflow halts with the task name; +7.5 KB heap |
| [parameter_set_names](Done/parameter_set_names/parameter_set_names.md) | Closed | 2026-12-13 | 2026-12-25 | A name for each stored parameter set, on USB and TCP; stored sets still load when the firmware gets new parameters |
| [failure_hooks](Done/failure_hooks/failure_hooks.md) | Closed | 2026-12-14 | 2026-12-15 (Reset part of T6 passed in machine_task, 2026-12-17) | Each failure on either core: PWM off, crash record kept in QSPI (`FW:CRASH`), restart in OFF |
| [usb_console](Done/usb_console/usb_console.md) | Done | 2026-12-15 | 2027-01-01 | Both consoles work at the same time with no mixed answers; fast USB input 0 → 200 of 200 correct; first answer 4.9 → 0.2 s after the USB enumeration |
| [cm7_hal_tick](Done/cm7_hal_tick/cm7_hal_tick.md) | Done | 2026-12-15 | 2026-12-17 | CM7 HAL tick 1 ms (ratio to CM4 3.75 → 1.000); CM7 starts only after the clock set-up |
| [misc_issues](misc_issues/misc_issues.md) | Draft (open list) | 2026-12-15 | — | — |
| [adc_input_range](Done/adc_input_range/adc_input_range.md) | Done | 2026-12-16 | 2026-12-16 (T6 passed in machine_task, 2026-12-17) | The range code sets the input switch; the inputs are on the ADC after each boot; calibration in each range |
| [regulation_store](Done/regulation_store/regulation_store.md) | Done | 2026-12-20 | 2026-12-22 | The voltage-loop values and flags are stored with each ADC reading (2.5 s of history); the store code is smaller than before |
| [rtc_enable](Done/rtc_enable/rtc_enable.md) | Done | 2026-12-23 | 2026-12-24 | RTC on the LSE (bypass), +4.8 ppm; time kept through resets and updates; set/read on all interfaces; time kept through a power cut with a cell on VBAT |
| [rtc_timestamps](Done/rtc_timestamps/rtc_timestamps.md) | Done | 2026-12-23 | 2026-12-24 | UTC time in the crash records, interlock, Save and update registers and the debug log; ADC anchor error below 2.4 ms |
| [interlock_print](Done/interlock_print/interlock_print.md) | Closed | 2026-12-24 | 2026-12-24 | The active interlocks and warnings by name, with the order and the UTC times, on the USB info page and in `STATE:GENERAL:S` |
| [ps_commands](ps_commands/ps_commands.md) | Draft | 2026-12-24 | — | — |
| [interlock_review](Done/interlock_review/interlock_review.md) | Done | 2026-12-24 | 2026-12-25 | 13 of 15 interlocks can trip (before: 2 of 11); outputs off about 0.1 s after a core stops |
| [power_stage_protection](power_stage_protection/power_stage_protection.md) | Draft | 2026-12-24 | — | — |
| [core_supervision](core_supervision/core_supervision.md) | Draft | 2026-12-24 | — | — |
| [network_identity](network_identity/network_identity.md) | Draft | 2026-12-24 | — | — |
| [network_recovery](network_recovery/network_recovery.md) | Draft | 2026-12-24 | — | — |
| [sd_logger](sd_logger/sd_logger.md) | Draft | 2026-12-24 | — | — |
| [tcp_control_panel](Done/tcp_control_panel/tcp_control_panel.md) | Done | 2026-12-26 | 2026-12-28 | Live screen and control in a text terminal on TCP 2030; N5 with an open panel: 0 errors |
| [vps_signal_loss](vps_signal_loss/vps_signal_loss.md) | Replaced | 2026-12-27 | — | Now a part of ps_task (2026-12-28) |
| [control_release](Done/control_release/control_release.md) | Done | 2026-12-27 | 2026-12-29 | Each interface can release the write control; it does not stay after its TCP client leaves or is lost |
| [ps_task](Done/ps_task/ps_task.md) | Closed | 2026-12-28 | 2026-12-29 | A lost V_PS or DC link signal stops the output in some ms; one task judges the power supply; setpoint range |
| [client_control](client_control/client_control.md) | Draft | 2026-12-28 | — | — |
| [network_ports](Done/network_ports/network_ports.md) | Done | 2026-12-28 | 2026-12-29 | All services in one free range, 22008–22030; the build stops at a double number |
| [fault_history](Done/fault_history/fault_history.md) | Done | 2026-12-29 | 2026-12-30 | All interlocks, warnings, Resets and starts stay in flash with their times, also after a power loss |
| [task_messages](Pending/task_messages/task_messages.md) | Pending | 2026-12-30 | 2027-01-01 | One method for all commands between tasks: no lost command, OFF in 0.2 ms, a reason for each refusal |
| [task_files](task_files/task_files.md) | Draft | 2026-12-31 | — | — |
| [build_and_checks](Done/build_and_checks/build_and_checks.md) | Done | 2027-01-01 | 2027-01-02 | One command builds the firmware from a new clone, with the same image as STM32CubeIDE; one script runs 18 checks with no board |

## Pending specs

These specs are merged. They wait for the remaining tests, or for the decision of the user to close them.

### task_messages (safety) — Pending since 2027-01-01
- **Brief:** all commands go through the Machine as messages, and only the PS task controls the regulation. The rule for new tasks and commands is in `Documents_Tools/task_communication.md`.
- **Benefits:**
  - OFF, and then ON directly after it, in STANDBY: the OFF was lost 100 of 100 times → no command is lost (1846 mixed commands from four interfaces).
  - Command to outputs off: 14.9 ms at most → 0.2 ms (S6 build, with the ANA board). A limit: 15.0 ms at most → 10 ms.
  - A refused command gives its reason, 1 to 15. Before: no reason.
  - STANDBY and a Load at the same time: both accepted, 50 of 50 → 0 of 50. An installation during a calibration: accepted → refused.
  - A firmware command starts after 1 ms (before: 476 ms at most).
- **Remaining tests (the user accepted the merge without them, 2027-01-01):** S7 and S8 with the ANA board, a DC link and a real output voltage: the real stop times (R6), the faults `temperature` and `signal`, the CM7 main loop, the setpoint range up to 95 % of the DC link, ADC setup and calibration, 20 starts, the ADC and stream lists, and a real power cut of the ANA board (`misc_issues` M36). Section 8.12 has the list.
- **Open decision:** S8b, remove the POLL of the Machine.

## Finished specs

### fault_history — Done 2026-12-30
- **Brief:** a complete history of all interlocks, warnings, Resets and starts of the board, in a 64 KB ring in the flash. `STATE:HISTORY` and the key H of the control panel show it.
- **Benefits:**
  - After a Reset or a power loss: nothing remained → all events remain, about 2000 (427 of 427 after a power cut).
  - A third interlock and each warning had no time → each event has its time and the states of the machine and the power supply.
  - 1000 Resets while other tasks set warnings: 6000 events, none lost, none double.
  - One function, `setAlarm()`, sets all interlocks and warnings, in place of four functions and five direct writes.
- **Tests:** none remains. The user accepted a stop command that is 3.1 µs later in the Supervisor path (4.55 → 7.65 µs). The over-voltage path has no measurable difference.

### network_ports — Done 2026-12-29
- **Brief:** all network services have new port numbers in one range (22008–22030), from version 0.31. Datastream library 0.5.1.0 has the same defaults.
- **Benefits:**
  - The old numbers were registered for other services. The new range has no registered service, and one firewall rule is enough.
  - Two services with the same number: not found before → the build stops and names the port.
  - Port numbers in the documents: 6 differences → 0, with a check script. All scripts take the ports from the firmware headers.
  - The investigation found the CM4 restart by a name question (`misc_issues` M35, corrected in 0.3).
- **Follow-up (DSHub repository):** search and connect on the new numbers (`dshub_prompt.md`).

### ps_task — Closed 2026-12-29
- **Brief:** the PS task judges the power supply, the regulation and their safety, and gives `PS_STATE` and `PS_STATUS`. The Machine task uses only the states of other tasks. `REGULATOR_STATE` is removed: register numbers above 3 are one lower.
- **Benefits:**
  - V_PS wire open at 1.7 V: the output went to 4.1 V with no stop → stop by the board, at most 2.06 V in the fault, interlock 26.
  - V_PS wire open at 1.0 V: 23 s with no sign → off after 7.4 ms.
  - Setpoint outside its range: accepted → refused or limited to `V_PS_SETPOINT_MIN` to `V_PS_SETPOINT_MAX`, also for a waveform and a loaded set.
  - A refused ON: no reason → the power supply state and its bits give the reason.
  - No protection is slower: over-voltage stop 9.8 ms → 9.81 ms; a stop of the PS task or the Supervisor turns the outputs off in about 0.1 s.
- **Open (misc_issues M29 to M34; the orchestrator opens this spec again when one of them is tested):** over-current protection (no current sensor: a short of the output does not stop the converter); ADC readings that stop in ON; ADC interrupt time with M = 1; V_PS shorted to 0 V or stuck; negative over-voltage; two wire tests with the final build.

### control_release — Done 2026-12-29
- **Brief:** the write control belongs to one known interface. Each interface can take it and release it (datastream type 5 with a value, `CONTROL 0`, the panel key). Library 0.5.0.0.
- **Benefits:**
  - The next client writes without a request after a TCP client leaves: 12 of 12 times → 0 of 12; the control is free.
  - A TCP client that is lost with no sign: it kept the control for 85 s and more → free after 60 s at most.
  - A client in control that is lost in ON: a sign only for the panel → warning 18 for each TCP interface and USB; the machine stays ON, and the output changes by 0.0001 V at most.
  - A task that is not registered cannot take the write permission: 4 of 19 checks failed → 49 of 49 pass.
  - N5 (30 min): 0 errors, 0 of 358 482 pings lost.
- **Caution:** a client that sends value 0 to take the control now releases it. An older `fw_update.py` cannot start an update of this firmware.
- **Tests:** none remains.

### build_and_checks — Done 2027-01-02
- **Brief:** A makefile with a source list in Git builds both cores, and one script runs all checks that need no board.
- **Benefits:**
  - A new clone builds with one command, 40 s (before: no build without the IDE or copied folders). In a worktree, no file of the main checkout is used (before: 238 compile lines).
  - A new source file: one line in `sources.list` (before: changes by hand in files that are not in Git).
  - STM32CubeIDE builds master again, and its images are equal to the images of the makefile. `check_all.sh --ide` checks this.
  - Objects that stay after a clean: 44 → 0. The count of warnings is correct (misc_issues M2).
  - `check_all.sh`: 11 quick checks in 3 s, all 18 in 80 s. A debug session with the J-Link uses the correct core.

### usb_console — Done 2027-01-01
- **Brief:** One lock for the commands of both consoles, a complete USB input path, and time limits for a client that does not read.
- **Benefits:**
  - Two consoles at the same time: 4 wrong answers in 5 minutes → 0. After a lost TCP client: 91 → 100 of 100 correct answers.
  - Lines that arrive in one USB packet: 0 → 200 of 200 correct answers. A paste of 200 commands works.
  - A line of more than 59 characters on the USB console is refused with a message (before: a cut command ran).
  - The USB console answers 0.2 s after the USB enumeration (before: 4.9 s).
  - A client that does not read no longer stops a console; `sys-stats` counts the time-outs.
- **Closed as not repeated:** the console that did not answer after a flash (F-G): 0 of 47 restarts before the fix, 0 of 55 with the final build or the build before its stack change.

### tcp_control_panel — Done 2026-12-29 (merged 2026-12-28)
- **Brief:** a control panel in a text terminal over TCP (port 2030), with arrow keys and entry fields: states, setpoint, parameter sets, waveform and limits.
- **Benefits:**
  - Live state and control on one screen with no installed program: none → `telnet`, PuTTY or `nc`, 4 pictures each second.
  - A refused command tells the reason and the next step (before: only "refused").
  - A client with the control that is lost in ON: no sign → a warning until the operator Reset; the control is free.
  - No load on the network: N5 (30 min) with an open panel has 0 errors, 0 of 350 138 pings lost and 113 128 bytes minimum free heap.
  - Found and repaired: the Machine stack had 31 of 96 words free after the first ON → 63 of 128 (misc_issues M24).
- **Tests:** none remains. The last tests passed on 2026-12-29: S2 to S5 in ON, `SDRAM:TEST`, two cable pulls (one in ON), and the ANA board I2C data (8 errors in 10 rounds with the panel, 8 without).

### interlock_review — Done 2026-12-29 (merged 2026-12-25)
- **Brief:** a review of all fault conditions. New interlocks for the ANA board, the ADC, the DC link, the temperature, a stopped core and the default parameters; dead bits removed.
- **Benefits:**
  - Interlocks that can trip: 2 of 11 → 13 of 15.
  - ADC readings stop in ON: the outputs stayed on → outputs off, interlock.
  - A core stops in ON: the outputs stayed on → outputs off in 90 to 109 ms.
  - `V_PS_MEAS` and `V_DC_LINK` are live in all states: an over-voltage in OFF trips, and the Reset works after it is gone.
  - No false trip in 20 starts, 20 Resets, N5 (30 min), one Save, two firmware updates and 10 minutes in ON.
- **Tests:** the interlock tests with the ANA board pass (2026-12-27). A4: this spec adds 33 cycles to the worst case of the ADC interrupt (1 406 → 1 439). The user accepted it with a new limit of 1 500 (2026-12-29).
- **Continues in other specs:** the SD card fault test (`sd_logger` RS4); the stack of `[DS] TCP` and `[A] ADC Cal` (misc_issues M3 and M4).
- **Corrected later:** a lost V_PS signal (IR13) stops the output since `ps_task` (2026-12-29).
- **Note:** stored sets keep the old current limit of 8.5 A, which cannot trip (the range ends at 8 A). Set `I_PS_INTERLOCK_VAL` to 7.5 A and do a Save.

### rtc_enable — Done 2026-12-27 (merged 2026-12-24)
The CM4 runs the RTC from the external 32.768 kHz oscillator of the Portenta (LSE in bypass mode) and gives the UTC time: registers `RTC_TIME`, `RTC_STATUS`, `RTC_SET_TIME`, command 22, console `RTC:GET` and `RTC:SET`. One time function `rtc_time_get()` for the spec rtc_timestamps.
- RTC rate: no RTC → **+4.8 ppm** against the HSE over 41 min.
- Time through a pin reset, command 255, `FW:RESET` and a firmware update with a bank swap: changed by **≤ 3 ms**.
- A failed LSE no longer stops the boot (the CubeMX code would call `Error_Handler` and reset in a loop): the board runs on and `RTC_STATUS` shows it (F3 fixed a hang of the wait).
- Findings: the LSE is an oscillator, so bypass mode (F2); one board has no clock on PC14 (hardware); an SWD debugger adds RTC counts (F4); a full CubeMX generation of master breaks the build (F1, misc_issues M12).
- Time through a power cut: with a 3 V cell on VBAT, changed by **≤ 2 ms** (cuts of 12 s and 16 s); without a cell it shows "not set", never a false date.
- **Last tests:** T4, and RT1/RT2 on a third board, passed on 2026-12-27. **Not tested:** a long power cut.

### rtc_timestamps — Done 2026-12-27 (merged 2026-12-24)
- **Brief:** the RTC time (UTC) in the records of the firmware: crash records of both cores, six new registers (the first and second interlock, the last Save, the last update step, an ADC time anchor), `FW:CRASH`, `FW:STATUS`, the debug log, the USB info page and the SD card. "Not set" is 0 or the uptime, never a false date.
- **Benefits:**
  - Crash records: uptime only → the UTC second of the crash (CM4 and CM7, T1 within 1 s); old records still read, as "time not known".
  - Interlock, Save and update times: none → registers within 1 s; the Save and update times survive a reboot (stored in the A/B header, no layout change).
  - Debug log lines: no time → ISO UTC with ms.
  - Findings fixed: a false ADC anchor without readings (F1); a float in the timer task took Tmr Svc to 7 of 96 words free (F2; now 40, 35 after N5); the update record at the boot had no time (F3); the debug log time took the SD logger stack to 23.6 % free (F4; stack 576 → 608 words, now 27.6 %); a wait for the RTC lock could delay the interlock stop (F5; now a lock-free read).
- **Last tests:** T6 (ADC anchor) passed on 2026-12-27: error −2.3 to −1.4 ms, limit 10 ms. T2 and T3 (SD card) moved to `sd_logger` on 2026-12-27 (user). `stackrun.py` and A1/A4/A5 ran on 2026-12-27.

### regulation_store — Done 2026-12-27 (merged 2026-12-22)
- **Brief:** one row in SDRAM for each ADC reading: the 8 ADC counts, the values of the voltage loop at that reading, and flags. The history is 2.5 s (before: 4.0 s, ADC only).
- **Benefits:**
  - Each regulation sample is recorded (before: a reader saw 1 in 252), at each M (tested at 1, 2 and 4).
  - Exact time alignment: the filter computed again from the ADC counts gives the stored values bit for bit, in 114 749 of 114 749 rows.
  - No mixed values (before: 9.1 % of the register sets). Flags show the regulation samples, the duty limits and the source of the setpoint.
  - Less code: `adc_store_cm7.c` 251 → 104 lines. The regulator takes 248 cycles (before 297); the whole ADC interrupt 91 cycles more.
- **Open:** finding F1, false modulator underruns, is misc_issues M11.
- **Last tests:** REGRESSION A6 passed on 2026-12-27 on input ADC8. The duty-maximum flag, the block copy time and `stackrun.py` T3d/T3g passed on 2026-12-27.

### udp_streaming — Done 2026-12-27 (merged 2026-12-23)
- **Brief:** a data stream in the datastream library (v0.4.0.0, protocol v1, UDP 2012, one subscriber with a lease, PICK or MEAN decimation). The SCE source sends each row of the ADC store: 8 ADC counts, 7 loop values and the flags, at 48 kHz. The stream reads the live ring of 8 blocks in AXI SRAM (D16).
- **Benefits:**
  - Every ADC reading and every loop value can be seen live on a host (before: about 1 600 register reads/s, 1 iteration in 252). 16 channels for 600 s: 0 lost packets; the stream equals the SDRAM ring bit for bit.
  - The control loop is not disturbed: ADC interrupt 872.0 against 871.6 cycles on master, 0 underruns, regulation 1.00000 V ± 0.4 mV with the stream and a flood.
  - Gaps under a UDP flood 12 % → 0 (live ring of 8 blocks); ANA I2C errors under a flood +33 → about 0 (stream priority 1).
  - Found and recorded: false modulator underruns (M11), the slow SDRAM read path, and a client and a test dashboard for all specs.
- **Open:** O7, ANA I2C errors +0 to +4 under heavy load (mostly also on master, misc M5/M6); the DSHub receiver (planned in the DSHub repository).
- **Last tests:** REGRESSION A6 passed on 2026-12-27 on input ADC8. `stackrun.py` T3d/T3g ran on 2026-12-27.

### machine_task — Done 2026-12-27 (merged 2026-12-17)

- A minimal CM4 Machine task (OFF, STANDBY, ON, INTERLOCK; ON was TRIGON) and a guard on each task message. The Supervisor checks the interlocks from boot and stops the CM7 loop by itself. `REGULATOR_ENABLE` removed: the loop runs only in ON (commands 2, then 3). Register numbers: only `PARAMS_SET` moves, 95 → 94.
- Benefits:
  - No system command stops CM4 (before: commands 1–3, 5–7, 12–17 crashed the board; after: 0 crashes in 52 commands over 4 interfaces). Raw notifies to tasks that do not exist: 12 → 0 (`check_notify.py`).
  - Interlocks work (before: not checked at all, the Supervisor stayed UNDEFINED). An interlock puts the machine in INTERLOCK in about 5 ms and stops the CM7 loop.
  - The state gates work (before: `MACHINE_STATE` was always OFF): firmware install, Load, ADC configure and calibration are refused while the loop runs.
  - The operator Reset works and is the only way to clear the latched warnings (MB1, MB2).
  - Blocked tests MB1–MB6 of five specs ran and pass.
- **Open:** Follow-ups: WARNINGS bit 8 set once during the stack run and N5 with no operator action (F12, misc_issues M6); `V_PS_MEAS` is old while the loop is off, so the V_PS interlock then compares an old value (F13, misc_issues M7, safety; corrected in interlock_review); the pin-based interlocks wait for the CC board pins (`PS_PINS_ASSIGNED` 0).
- **Last tests:** MB4 with the supply on passed on 2026-12-27.

### i2c_bus_recovery — Done 2026-12-27 (merged 2026-12-06)
- **Brief:** recover the ANA board I2C1 bus at boot and at run time, report the I2C state, and program the AD7606C again after a board power loss.
- **Benefits:**
  - A slave-held SDA clears at once (master: about 5 s with no report); at boot it clears before the first transfer (1 recovery, 0 failed transfers).
  - New registers `ANA_I2C_STATUS`, `_ERRORS`, `_RECOVERIES`, `ANA_GPIO_APPLIED` and `WARNINGS` bit 8 show the faults (master: `WARNINGS` 0).
  - A calibration on a stuck bus ends with FAILED_I2C in less than 0.5 s and keeps the trims (master: DONE_LIMITS, all trims −128).
  - After a board power loss, CM4 pulses ADC_RST and CM7 programs the AD7606C again (master: the chip stays at its power-on defaults).
- **Open:** The ANA Board task stack got +32 words after the merge (160 words; the N5 margin is calculated, not measured). The I2C warning latches (user rule); the operator Reset works since machine_task (MB1, 2026-12-17).
- **Last tests:** The board power loss in ON passed on 2026-12-27: it gives INTERLOCK now, so the set-up runs at once.

### link_loss_detection — Done 2026-12-27 (merged 2026-12-24)
The board sees short Ethernet link losses (PHY check each 1 s, before 15 s), and it does not cut a good link again.
- **Benefits:**
  - Losses of 2 to 15 s seen while the link is out: 11 of 40 → 40 of 40, 1.0 s or less after the loss. Two pulls by hand: 0 of 2 → 2 of 2.
  - False `link down` events after a loss: 5 of 20 → 0 of 20 (no traffic).
  - Extra cut of the good link after a seen loss or a flash: 1.6 s → none.
  - LED1 shows "connected" again after a loss; before, only a reset corrected it.
- **Cost:** UDP replies 2.0 s (mean) after the link return, because each loss is now seen (before: 0.03–1.9 s for most losses that were not seen).
- **Last tests:** The stream after a cable pull and the full `stackrun.py` ran on 2026-12-27 and pass for this spec.
- **Open items:** 1 of 40 losses gave two events, both true; about 0.02 ms/s more idle CPU time in the EMAC task; one start of master failed after a J-Link flash, cause not known (OI4).

### parameter_set_names — Closed 2026-12-25
- **Brief:** a text name of up to 31 characters for each of the 8 parameter sets, stored with its set. The consoles show and change it (`PARS:LIST`, `PARS:NAME`).
- **Benefits:**
  - The operator sees what each set is for: names of sets 0 → 8, the same list on USB and TCP.
  - The name and its set are one write: 24 resets during a write on the board, 0 sets lost or mixed.
  - New parameters no longer make the stored sets unreadable: newest set lost at 50 of 51 cut points → 0 of 51 (host test).
  - The earlier firmware still loads a named set. Heap the same; +2.5 KB flash, +0.9 KB static RAM.
- **Open:** a real power cut during a write (only MCU resets on the board); T1, T2, T4, T6 and T9 not repeated after the stack correction; Load of sets 1 and 7; rename of a set with a real save time on the board; `stackrun.py` T3e and T3g, and B6; the new profile not opened in DSHub.

### interlock_print — Closed 2026-12-24
- **Brief:** the interlocks and warnings by name on the USB info page and in `STATE:GENERAL` / `STATE:GENERAL:S` (USB and TCP CLI).
- **Benefits:**
  - The operator reads names, not bits: `Interlocks: 32772` → "V_PS over-voltage" and "Soft interlock", the same names as in DSHub.
  - The first and second interlock with their UTC times, and the interlocks that the mask disables: none → on the info page and in `STATE:GENERAL:S`.
  - State commands with interlocks and warnings: 0 → 2, with the same text on USB and TCP. One name table in the firmware, checked by a script.
  - No stack or RAM change (+1.6 KB flash); all stacks at least 25 % free after N5. `SECOND_INTERLOCK_TIME` tested on the board (rtc_timestamps OI4).
- **Open:** `stackrun.py` T3d, T3e and T3g not run (the new code does not run in them); interlocks other than the soft and the V_PS interlock did not trip on the board (interlock_review T11).

### cm7_hal_tick — Done 2026-12-17
- **Brief:** the CM7 HAL tick ran 3.75 times too fast. Cause: CM7 left its STOP wait early (`SEVONPEND` and the CM4 TIM4 interrupt) and ran `HAL_Init()` before CM4 set the PLL. Fix: CM7 waits for the HSEM 0 flag.
- **Benefits:**
  - CM7/CM4 tick ratio 3.7507 → 1.0001; TIM5 prescaler 63 → 239; `SystemCoreClock` / `SystemD2Clock` 64 / 64 → 480 / 240 MHz.
  - Each CM7 delay and time-out has its real value: the housekeeping runs at 100 Hz (before 375 Hz), the shared-data fault net is 10 s (before 2.7 s).
  - The CM7 crash uptime is in ms (T4: 26.15 s at about 26.3 s real; before: 3.75 × too large).
  - CM7 no longer writes `RCC->CFGR` (HRTIM clock select) at the same time as the CM4 clock set-up.
  - New regression check B6 (`cm7tick.sh`).

### adc_sdram_storage — Done 2026-12-17
- **Brief:** store every ADC reading (48 kHz, 8 channels) in a 4.0 s ring in the external SDRAM, through MDMA, with a header for each 250-reading block.
- **Benefits:**
  - The last 4.0 s of all 8 channels are available for the scope, post-mortem and streaming specs. 0 blocks dropped in 68 minutes and in a 10-minute regulation run.
  - The filter cost for each sample fell from 285 to 159 cycles; the block copy takes 60–333 µs of 5.2 ms, by MDMA, not by the CPU.
  - A dropped block is counted and flagged in the next header (forced test: 4 overruns → 4 drops, 4 flags).
  - Regulation is the same: 1.0 V setpoint, mean 1.00001 V, 0.64 mV std. dev., peak error 0.18 %.

### adc_input_range — Done 2026-12-17
- **Brief:** `AD7606_RANGE` (codes 0–7 single ended, 8–11 differential) is the one source: the ANA board task sets each input switch from it, in a safe sequence. No register can write the ANA board lines (`ANA_GPIO_OUTPUTS` removed). New RO register `ADC_INPUT_SETTLING`. No new parameter.
- **Benefits:**
  - After each boot the channels measure their inputs (before: all 8 read the 2.50 V calibration line).
  - The range and the switch always agree, and come back from the set at each boot. Example: a 5.05 V differential input in code 9 read 2.00 V with the switch on AGND; now 5.05 V.
  - Calibration of a differential channel: DONE, ADC7 5.047 V for 5.048 V (before: DONE_LIMITS, trims at their limits, +5.4 %).
  - The switch follows a range change within 6–9 ms, and the reading is marked not valid until it settles.
  - Cost: CM4 code +592 B, RAM +76 B; the RO registers after `ANA_GPIO_APPLIED` and the RW registers before `REGULATOR_ENABLE` move up by 1.
- **Open:** none. T6 passed in machine_task MB6 (2026-12-17). The stack follow-ups are misc_issues M3 and M4.

### failure_hooks — Closed 2026-12-15
- **Brief:** asserts, stack overflow, the 4 CPU faults and `Error_Handler` on both cores, and failed create calls, run one fatal path: PWM outputs TA1/TA2 off, a 128 B record in SRAM4, then a reset (a halt with a debugger, or after 3 crashes with no copy). At boot the Flash store task copies the record to a QSPI log (newest 32–64). Malloc failures are counted and continue.
- **Benefits:**
  - A CM7 fault turns the PWM off (before: TA1/TA2 stayed on with the last duty and no regulation, `OENR` 0x0B → 0x08).
  - No dead board: every failure restarts the board in OFF (before: halt or lockup until a power cycle).
  - Each crash is recorded with cause, core, task, file/line, PC and fault registers, and stays after a power loss (before: nothing). It already caught a master bug: a system command 1–7 crashes the board (machine_task fault A).
  - Malloc failures are counted with the task and size, WARNINGS bit 11 (before: silent).
  - Cost: CM4 code +6 KB, RAM +1.1 KB, CM7 code +1.3 KB, 1.25 KB of SRAM4, 8 KB of QSPI; 2 new RO registers (`CRASH_COUNT`, `CRASH_CAUSE`) move the RW registers by 2.
- **Open:** none for T6: machine_task MB2 passed (2026-12-17). Follow-ups: the CM7 HAL tick runs 3.75× too fast; the USB console can deadlock on the info page toggle (F-F); the 5 create calls in the datastream library are not checked.

### firmware_update — Closed 2026-12-13
- **Brief:** update the CM4+CM7 firmware over TCP port 2025 (`Documents_Tools/scripts/fw_update.py`): the image (header with CRC-32) is staged in the QSPI, copied into the inactive flash bank, checked, and started with a `SWAP_BANK` swap (commands 20 apply, 21 rollback; OFF or INTERLOCK only). One binary; no loader; no linker change.
- **Benefits:**
  - Firmware update without a probe: about 25 s from the start of the download to the new image (before: probe only).
  - A reset at each of the 6 steps and two real power cuts (during the erase, before the swap) leave a bootable image every time; the running bank is never written.
  - Rollback is a swap back to the old image, with no copy; a failed copy or a bad image sets `FW_UPDATE_WARNING_BIT` and never swaps.
  - Cost: CM4 code +7 KB, static RAM +6 KB, heap −2.4 KB (one task, one listen socket); the RW register numbers moved up by 7 (7 new RO `FW_*` registers).
- **Open:** the STATE and INTERLOCK cases passed in machine_task MB3 (2026-12-17). The first update erases the Portenta bootloader in bank 1 (it does not run with this boot address).

### task_stats_overflow — Done 2026-12-08
- **Brief:** `task-stats` and `sys-stats` check the buffer length and cut with a `...` line; the USB and TCP console buffers and the info page buffer are 2 KB. Merge before or with `fw/firmware-update`.
- **Benefits:**
  - With 19 tasks, one USB `task-stats` no longer stops all of CM4 (before: CM4 halted in `vAssertCalled()`, called from `xTaskGenericNotifyFromISR()` on the overwritten USB task handle; no USB, no ping, no TCP until a reset).
  - The full table fits for about 40 tasks (before: 18); a larger table ends with `...`, with 0 bytes written past the buffer (host test: 10 of 20 cases → 0).
  - Cost: +3 KB static RAM, heap the same; CLI stacks use up to 50 words more (all ≥ 42 % free).

### parameter_sets_qspi — Done 2026-12-04
- **Brief:** keep the parameters in the external QSPI flash, not in the internal code flash. The user can select, save and load parameter sets.
- **Benefits:**
  - 8 parameter sets, each with two copies (A/B), so a power loss during a save loses no set.
  - No writes to the internal code flash, so there are no flash bank stalls.
  - A console defect that could hard-fault CM4 (`SYS:COM` with a NULL output) was found and fixed.

### memory_layout — Done 2026-12-03
- **Brief:** move the shared registers and the CM4 RAM to better memory regions, and remove unused buffers.
- **Benefits:**
  - 488 KB of AXI SRAM is free (the CM4 RAM is now in D2 SRAM); the unused 96 KB network pool is removed.
  - CM7 ADC interrupt: the worst case is 92 cycles (7.8 %) lower; the regulator is 43 cycles faster.
  - Network floods no longer halt CM4.

### datastream_tcp — Done 2026-12-04
- **Brief:** fix the reconnect failure and the slow pipelined reads of the datastream TCP server (port 2009). Library release 0.3.5.0.
- **Benefits:**
  - A reconnect directly after a close works on the first attempt (1 000 of 1 000; before, each first attempt failed).
  - 96 requests in one write: about 10 000 reads/s (before: 115–152 reads/s).
  - A second client is refused clearly within 50 ms.

### tcp_servers — Done 2026-12-05
- **Brief:** fix the same defects in the application TCP servers (TCP CLI, log dump, debug log), with one shared `tcp_server` module.
- **Benefits:**
  - A connect that the host gives up no longer locks the port until a reset.
  - Reconnects work on the first attempt; a second client is refused within 50 ms.
- The last check (cable pull during a log dump) passed after the fix in dump_cable_stall.

### network_interface — Done 2026-12-05
- **Brief:** review the STM32H7 Ethernet driver, confirm each finding with a test, fix it, and test it again. FreeRTOS+TCP updated from V4.2.2 to V4.4.2.
- **Benefits:**
  - A cable pull during TX no longer kills the network until a reset.
  - The network recovers by itself after a DMA or MAC error, or a failed init.
  - The MAC no longer accepts all frames (promiscuous mode off), and the stack checks fragments and foreign IP addresses.
  - `sys-stats` shows the driver counters: RX losses, TX time-outs, errors, restarts and link events.
  - No regression: the 30-minute stress test has 0 errors.

### udp_request_bursts — Done 2026-12-05
- **Brief:** UDP request bursts on the datastream port 2011 overflowed the socket queue (16) and the network buffers. Fix with no firmware change: a client rule (100 µs gap, or bursts of at most 16) in the datastream guide, and `netstress.py` obeys it.
- **Benefits:**
  - `netstress.py` bursts: 16 → 96 of 96 replies (4 767 of 4 767 bursts in 30 minutes).
  - RX frames lost in the 30-minute stress test: 266 216 → 0; network buffer failures and ping loss also 0.
  - Minimum free heap under the same load (120 s A/B): 58 624 → 124 048 B.
  - DSHub checked: it is stop-and-wait over UDP, so it already obeys the rule.
- **Follow-up:** the `[DS] UDP` task stack has 20 % free after the stress test (limit 25 %).

### firmware_download — Done 2026-12-07
- **Brief:** decision FD1 = A: remove the unused TCP firmware download server (port 2025, never started). Updates stay on the ST-Link, the J-Link or the Portenta bootloader.
- **Benefits:**
  - No dormant code that would erase the running CM4 and CM7 images (its erase range was bank 2, sectors 0–6).
  - The old socket helpers that could lock a TCP port are gone: application references 21 → 0 (`check.sh`).
  - No cost: both binaries are byte-identical (the linker had discarded the dead code); warnings unchanged.
- **Follow-up:** a new draft spec `firmware_update` for a safe update path (preferred: length + CRC32, QSPI staging and a loader).

### datastream_reply_batching — Done 2026-12-06
- **Brief:** the datastream TCP server (port 2009) sends the replies to all the requests of one read with one send, not one segment for each reply. Library release 0.3.6.0 (submodule, not pushed).
- **Benefits:**
  - Reply segments for one write of 96 requests: 96 → 1 (500 requests: 500 → 8).
  - A client lost during a pipelined write: the TCP CLI had no reply for about 12 s → no delay.
  - Pipelined reads, 96 in one write: about 10 000 → 76 000–134 000 reads/s; single requests not slower (1 682 → 1 719 reads/s).
  - New loss checks (`segcount.py`, `losscheck.py`, `edgecases.py`): each reply and the `sys-stats` loss counters are checked; 288 000 replies with 0 errors before and after.
- **Cost:** CM4 +152 B code, +2 KB static RAM.
- **Note:** a last fix from the user review (a system command must run when the client is gone) is checked by code review only, not on the rig (user decision).

### dump_cable_stall — Done 2026-12-05
- **Brief:** find and fix the 60 s stop of all TCP data after a cable pull during a log dump.
- **Benefits:**
  - Cause: each dump value was one TCP segment; a lost client held all shared segment descriptors. The dump now sends 1 KB chunks and ends on a failed send.
  - Other ports send data at once after the cable comes back; the dumps are 8–68 × faster with the same bytes.
- **Follow-ups:** datastream reply batching; the 15 s link check; `logger_buff` is never written (the dumps send zeros).

### register_parameter_duplicates — Done 2026-12-13
- **Brief:** remove the registers that copied a parameter (14 found). Removed 13 (interlock limits and mask, gains, filter divider, 4 unused); `V_PS_SETPOINT` stays the live setpoint and is copied at each Load.
- **Benefits:**
  - A parameter write or a Load of a set is in force in < 0.5 s (before: only after a reboot). Example: `SHARED.vout_setpoint_max` 6.0 → 4.25 after the write (before: no change).
  - A tune is kept with one Save (before: the register tune was lost).
  - Each loaded set starts at its own setpoint (before: the old setpoint stayed).
  - Register table 107 → 94 words; the P2 regression now gets register numbers by name.
- **Follow-ups:** `[DS] TCP` has 7 free stack words after one float parameter write (master too); the unused parameters stay in the stored layout.

### task_stack_sizing — Done 2026-12-14
- **Brief:** a worst-case test (`stackrun.py`) for each CM4 task; every stack sized from it (rule: ≥ 25 % and ≥ 32 words free, multiple of 32); overflow detection method 2; main stacks measured and enlarged.
- **Benefits:**
  - `[DS] UDP` overflowed (0 of 128 free) and damaged the `[DS] TCP` TCB; the board crashed at the next parameter Save. Now 29 % free, no crash.
  - `[DS] TCP` after a register write: 5 % → 37 % free. Every task ≥ 25.4 % free under the worst-case run and N5.
  - A stack overflow now halts the board and names the task (before: silent).
  - Free heap at boot 143 400 → 151 080 B (+7.5 KB); total task stacks 5 728 → 3 808 words.
  - Main stack 1 → 1.5 KB on each core: CM4 14 % → 43 % free, CM7 20 % → 47 %.
- **Follow-ups:** the tasks that are not created are not measured; the malloc-failed hook is silent too.

## Active specs
No active spec.

## Draft specs
- **task_files:** make the source files of the CM4 tasks simple to read: one layout, large files split by job, test code and unused code out. The tasks and their behaviour do not change. Can start now: task_messages is in master.
- **power_stage_protection (safety):** the dead time of the PWM outputs is 0, and no hardware fault input is used. The user gives the hardware values.
- **core_supervision (safety):** hardware watchdog for both cores, the reset cause, the NMI in the crash path, automatic rollback of a bad update, the build in each crash record. Can start now.
- **network_identity:** all boards have the same default MAC address and the same USB serial number; DHCP is offered but not built in.
- **network_recovery:** faster return of UDP and TCP after a link loss, the buffers during a long loss, a test with a network switch.
- **sd_logger:** the SD card logger writes no real data and repeats errors for ever; a bad card can stop the start of the board. Make it useful, or remove it.
- **ps_commands:** named CLI commands for the power supply states and setpoints (no register numbers), USB and TCP CLI; the session presents its plan and decisions when it starts.
- **client_control:** the write control belongs to one client, identified by its IP or MAC address, also on UDP. Can start now.
- **misc_issues:** an open list of small issues, M1–M37 (for example **M29, safety: a short of the output does not stop the converter**).
- **isr_order:** timing of the ADC interrupt: run the regulator first, and count only real PWM underruns (M11). The A4 measurement of interlock_review is finished (2026-12-29).
- **network_driver_unified:** move to the unified FreeRTOS+TCP STM32 network driver and the new HAL ETH.
- **log_dump_source:** `logger_buff` has no writer, so the log dumps send zeros. Read the dump from the ADC store in SDRAM, or remove the dump.
- **udp_multi_request:** many datastream requests in one UDP datagram, and one reply datagram for all of them (up to 184 records). Starts after datastream_reply_batching.
