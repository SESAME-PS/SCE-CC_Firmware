# Regression lists for a merge to master

The orchestrator runs these lists before each merge (decision O5, `CLAUDE.md`, "Spec orchestration"). Run **Base** for each merge. Then run the list of each area that the spec changed. Record the results in the spec, in a "Merge check" section.

Board 10.1.22.208, host 10.1.22.101. The shared tools are in `Documents_Tools/scripts/`, and the shared tests in `Documents_Tools/test_scripts/` (see their `README.md`). Run a test from your spec folder, so that its records go into `logs/` there. Set `DS_BOARD_IP` if the board has another address. Set `TMPDIR` to a folder that you can write (the console log goes there).

## Base (each merge)
| # | Check | Pass |
|---|---|---|
| B1 | `scripts/check_all.sh` (all checks with no board), then a clean build: CM7, then CM4 (`scripts/build.sh clean`; `scripts/build_flash_jlink.sh` or `scripts/build_flash_stlink.sh` builds and flashes). After a change of `.cproject`, the `Makefile` or a `sources.list`: also `scripts/check_all.sh --ide`. A full build of version 0.34 gives CM7 2 and CM4 37 warnings | all checks pass; no errors, no new warnings; sizes compared with master and recorded |
| B2 | Boot, then `ping -c 100 10.1.22.208` | 100 of 100 |
| B3 | USB console: `sys-stats`, `task-stats` (`scripts/con.py`). For a spec that changes a task, its stack, or a code path of a task: the worst-case run `test_scripts/stackrun.py run` from a fresh boot, then N5 (`stackrun.py read N5`, `stackrun.py table`) | no error counters above 0 after the boot; each task stack has at least 25 % free; `Minimum Free MSP` at least 25 % |
| B4 | Test switches in `application_config.h` (for example `NI_TEST`, `FAULT_TEST`) and `STACK_OVERFLOW_TEST` in `ds_app_config.h` | all off (0) |
| B5 | After the boot: `FW:CRASH` and the registers `WARNINGS`, `CRASH_COUNT` | no new crash record; WARNINGS bits 10 (crash) and 11 (malloc) clear |
| B6 | CM7 HAL tick: `test_scripts/cm7tick.sh 120` (CM7 and CM4 `uwTick` over SWD, no halt). Use 120 s or more: the SWD read time adds jitter to the ratio (a 100 s run on e91b3f9 gave 1.0017, then two 120 s runs gave 1.0001 and 1.0000). After a fail, run it once more. CAUTION: with the ST-LINK, this test switches the RTC bus clock off until the next reset (see C4) | ratio CM7/CM4 1.000 ± 0.001 |

## Network (FreeRTOS+TCP, the driver, the TCP and UDP servers, the datastream library)
Scripts: `test_scripts/tcpsrv_test.py`, `test_scripts/tcptest.py`, `test_scripts/netstress.py`.

| # | Check | Pass |
|---|---|---|
| N1 | `tcpsrv_test.py reconnect 22008 100`, the same for 22010 and 22020 | 100 of 100 first attempts |
| N2 | `tcpsrv_test.py synabort 22008 200` | the normal connect after it works |
| N3 | `tcpsrv_test.py cliout 20` and `quit 20` | the output length does not change; the next session works |
| N4 | `tcptest.py reconnect 200`, `pipe 96 5`, `single 2000` | 200 of 200; about 10 000 reads/s pipelined; about 1 600 reads/s single |
| N5 | `netstress.py 1800 1530 --usb` (30 minutes) | no halt; 0 errors; ping loss below 1 %; minimum free heap at least 32 KB |
| N6 | One cable pull longer than 15 s during `netstress.py` | the link is down and up again in `sys-stats`; all buffers come back; ping works again |
| N7 | For a change to the network driver or the PHY code: `linkloss.py pulls --traffic on`, the same with `--traffic off`, then `quiet 600` (J-Link or ST-LINK; `--elf` = the ELF of the build on the board) | each loss gives a `link down` while the link is out, and one event for each loss (at most 1 of 20 with two: the PHYs can show a short Half Duplex link before the stable link); LED1 1000/500 ms after the last loss; 0 events in the quiet test |
| N8 | For a change to the write control, a server or an interface task: `check_control.py` (no rig), `control_test.py leave 3`, `release`, `dshub`, `race 600` and `owner 200`; `cable 90` with the J-Link or the ST-LINK. With a load and the permission of the user: `watch.py`, then `onall`. Put `[nopoll]` in the dashboard step line | 0 checks failed: the control is free after its TCP client leaves or is lost, each interface can release it, and `CONTROL_INTERFACE` always shows the owner |
| N9 | After a change to the network stack, its settings or the IP-task: `name_test.py 1000`, `name_test.py 20 NOBODY --no-reply` and `name_test.py 1000 --answers` (output off) | 0 failures: each name question has an answer, no restart, at least 25 % of the IP-task stack free |
| N10 | For a change of a port number or a server: `check_ports.py` (no rig), then `check_interfaces.py` | 0 differences; 0 checks failed |

## Stream (datastream stream on UDP 22012, `adc_stream.c`; also for changes to the ADC store or the network)
Scripts: `scripts/ds_stream.py` (the library client `tools/test_stream.py`), `test_scripts/t4_match.py`, `test_scripts/fs2_flood.sh`. Spec: `specs/Done/udp_streaming/udp_streaming.md`.

| # | Check | Pass |
|---|---|---|
| ST1 | `ds_stream.py IP stream 1 --seconds 600 --require-clean` (16 channels, full rate) | 0 lost packets, 0 gap frames, 0 index errors; about 48 000 frames/s |
| ST2 | During ST1: `ds_stream.py IP probe 1` from a second address | FULL; the first stream continues with no loss |
| ST3 | `ds_stream.py IP lease 1 1000` (a lease of 1 s and no RENEW) | PASS: the data stops within the lease + 1 s; `subscribed` 0 |
| ST4 | N4 (`tcptest.py`) while ST1 runs; `t4_match.py 5` (stream against the SDRAM ring, freeze, rearm) | N4 within 10 % of the rates with no stream; T4 0 frames not equal; T11 exactly one gap |
| ST5 | A5 with the stream (loop on, M = 2): `MODULATOR_UNDERRUNS` and the ANA I2C errors under `fs2_flood.sh` | `MODULATOR_UNDERRUNS` 0; `ANA_I2C_ERRORS` +0 with the stream |

## ADC and CM7 (ADC interrupt, regulator, filters, SDRAM store, MDMA)
Scripts: `scripts/read_prof.py` (profiling build), `scripts/con.py`.

| # | Check | Pass |
|---|---|---|
| A1 | `REGS.ADC` with the inputs as before | the same values as on master, within noise |
| A2 | Calibration commands 10, then 11, with one channel in a single-ended code and one in a differential code (`test_scripts/t_range.py IP a_t7 CODE`, run from the spec folder) | both DONE; `ANA_GPIO_APPLIED` is the same before and after |
| A3 | `ADC:STORE` after at least 10 minutes | RUNNING; 0 blocks dropped; 0 MDMA errors; headers continuous |
| A4 | ISR profile (profiling build: `a4_prof.patch` with `a4_short.py run`, or `read_prof.py`) | the worst case of `dma1_s0` is at most 1 500 cycles (user, 2026-12-29; measured 1 439 at 48 kHz, M = 2, in a profiling build). Compare the mean values only at an equal loop share: count the samples with and without regulation separately, or keep the loop on for the full measurement |
| A5 | Regulator on, at its normal rate, 10 minutes | the same behaviour as on master; no fault |
| A6 | Input switches (ANA board): `test_scripts/t_range.py IP a_boot`, then `a_t3`. It needs a floating DC source on ADC7 as a differential input (for another input, set `ADC_INPUT` to its number 1-8); it changes the code of that input and puts it back | after a boot, the inputs (not the calibration line) are on the ADC; for each code, `ANA_GPIO_APPLIED` bit `ADC7_SE` is 1 for codes 0–7 and 0 for codes 8–11; `ADC_INPUT_SETTLING` clears; the source reads the same value in each differential code |

## RTC (real-time clock, `rtc_time.c`, the LSE, the backup domain, the time stamps; also for changes to the clocks, the boot, the timer task, the crash records, the A/B records or the debug log)
Scripts: `scripts/rtcstate.sh`, `test_scripts/rtc_resets.py`, `test_scripts/rtc_rate.py`, `test_scripts/rtc_stamps.py`, `scripts/dsreg.py`, `scripts/stats.py`. Spec: `specs/Done/rtc_enable/rtc_enable.md`. Register numbers come from `ds_sce2_cc_registers.h` by name (`fw_update.register_index`).

**Caution:** do not use an SWD debugger during an RTC rate test. Each debugger connection adds counts to the RTC (spec rtc_enable, finding F4).

| # | Check | Pass |
|---|---|---|
| RT1 | After the boot: `rtcstate.sh` (or the J-Link: `RCC_BDCR` at 0x58024470) and the register `RTC_STATUS` | `RCC_BDCR` 0x00008127 (`LSEON`, `LSERDY`, `LSEBYP`, `LSECSSON` 1; `LSECSSD` 0; RTC clock LSE); `RTC_STATUS` 0x3 (not set) or 0x7 (set) |
| RT2 | Set the time: `dsreg.py w:RTC_SET_TIME=$(date +%s) sys:22` without and with `ctl`; `RTC:SET` without and with `CONTROL`; a value of 100 | without control: refused (−6, "Not in Control"); with control: `RTC_TIME` = the host time ± 1 s and `RTC_STATUS` 0x7; 100: refused, the time does not change |
| RT3 | `rtc_resets.py pin cmd255 fwreset` (and `fwupdate` when the update path changed; it overwrites the inactive bank; and `powercut:10` when the backup domain or the boot changed; it needs a cell on VBAT and an operator) | each reset: the offset to the host changes by 1 s or less; `RTC_STATUS` stays 0x7; the uptime is new |
| RT4 | `rtc_rate.py 1800 30` from the spec folder, on a host with NTP and with no other SWD access | rate 1.0000 ± 50 ppm; a fit residual of a few ms (a step of the host clock or a debugger connection shows as a jump) |
| RT5 | Time set (RT2). `rtc_stamps.py regs crash dbglog` from the spec folder; for the crash part a `FAULT_TEST` build with `FAULT:TEST ASSERT` and `HARDFAULT7` (power cycle after a debugger, see F) | each time register = 0 or a time ≤ now; a new crash record shows "at <UTC>" ± 1 s; older records "time not known"; each debug log line starts with the ISO time, ± 1 s |
| RT6 | `rtc_stamps.py interlock save fwstatus` (and `fw_update.py --apply`: `FW_UPDATE_TIME` and `FW:STATUS` "last step"); reboot (command 255) and `rtc_stamps.py regs` | the interlock, Save and update times ± 1 s of the host; command 5 clears the interlock times; after the reboot the Save and update times are the same |
| RT7 | `rtc_stamps.py anchor:20 anchorabs:40` (with the ANA board) | about 20 anchors; fit residuals ≤ 10 ms; slope within 100 ppm of `ADC_FREQUENCY`; the stream index fits the anchor (± 3 s); error of the anchor against the RTC ms value ≤ 10 ms |
| RT8 | Time not set: J-Link `w4 0x58004050 0` (`RTC_BKP0R`), then a reset; `rtc_stamps.py regs crash dbglog`; the USB info page | `RTC_STATUS` 0x3; each time register 0; the debug log lines start with `+<s>.<ms>s`; the info page shows "UTC time: not set"; then RT2 again |

## Parameters (QSPI parameter sets, value checks)
Scripts: `test_scripts/pset.py` (P1, P3), `test_scripts/pset_names.py` (P4), `test_scripts/ab_host_test.sh` (P5), `test_scripts/p2.py` (P2), `scripts/dsreg.py`, `scripts/stats.py`, `scripts/con.py`.

| # | Check | Pass |
|---|---|---|
| P1 | Save a set, reboot, load it | the values are the same after the reboot |
| P2 | `test_scripts/p2.py IP` (bad values over datastream: NaN, infinity; writes to read-only registers). It gets each register number from `ds_sce2_cc_registers.h` by name. Do not use the old `Done/i2c_bus_recovery/ds_p2.py` or `Done/parameter_sets_qspi/ds.py`: their register numbers are fixed and out of date | each bad value is refused; the stored value does not change; a good value is accepted |
| P3 | `PARAMS_SET` select, save and load over the TCP CLI | as in the spec parameter_sets_qspi, T4 |
| P4 | `pset_names.py list names:SET empty:SET` from the spec folder (SET 1-8; `names` writes the name of a stored set and puts the old name back) | 0 checks failed |
| P5 | `ab_host_test.sh` (no rig), after a change of `ab_record.c` or of the parameter list. New parameters go only at the end of `ds_sce2_cc_parameters.h`; `PARAMETERS_LAYOUT_VERSION` stays | 0 checks failed; the sets of the earlier firmware still load |
| P6 | `setpoint_limit.py off ELF` (ELF = the CM7 ELF of the build; J-Link; the output stays off), after a change to the setpoint, its range or the CM7 reference | 0 failures: a write outside `V_PS_SETPOINT_MIN` to `V_PS_SETPOINT_MAX` is refused, and the reference of CM7 is always in the range |

## Console and CLI (USB console, TCP CLI, commands)
| # | Check | Pass |
|---|---|---|
| C1 | `help`, `sys-stats`, `task-stats` on the USB console and the TCP CLI | complete output, no "not recognised" |
| C2 | `tcpsrv_test.py emptyline` and `longline`. Put `[nopoll]` in the dashboard step line: its poll takes the TCP CLI session over | as in the spec tcp_servers |
| C3 | `check_bit_names.py` (no rig), after a change of an interlock or warning bit or name | PASS: the same bits and names in `apptypes.h`, `interlock_text.c` and `sce2_profile.rs` |
| C4 | After a reset, and before each tool that uses `STM32_Programmer_CLI` with `ap=3` (`cm7tick.sh`, `flash_stlink.sh`): this tool switches the RTC bus clock off, and `RTC:SET` then fails. `state_text.py help seq` (machine in OFF, RTC set, `[nopoll]` in the dashboard step line; it sets two interlocks and sends the Reset; a live limit, not saved) | 0 checks failed: `STATE:GENERAL`, `STATE:GENERAL:S` and the info page agree with the registers; both interlock times within 1 s |
| C5 | Control panel (port 22030): `panel_test.py keys`, `lost 30`, `values` and `fuzz 60` (none of them takes the control). With nothing connected to the outputs, also `states --control`, `entry --control`, `wave --control` and `limits --control`. For a change of `control_panel.c`: the PC harness in `test_scripts/panel_host/` (`panel_host.sh`, then the five `panel_host_*.py`), also `fuzz --control --entry --pages` | 0 checks failed; the parameters, the setpoint and the waveform registers are as before |
| C6 | `history_test.py list`, after a change of `event_history.c`, of `setAlarm()` or of the flash areas: also `history_host_test.sh` (no rig), `history_test.py race cut two download:FILE.fwu` and `history_panel.py`. Put `[nopoll]` in the dashboard step line. The output stays off. The board can have interlocks that stay | 0 checks failed: no event lost or double, no gap in the numbers, the panel agrees with the command |
| C7 | `usb_console_test.py lines`, `packets`, `lost`, `both 300`, `empty 120`, `stall 30`, `stalltcp`, and `hold` and `busy` with a test build (`USB_CONSOLE_TEST` 1), after a change of `console.c`, `usb_console.c`, `TCPConsole.c`, the USB device code or the command interpreter. Close other programs on the USB console and put `[nopoll]` in the dashboard step line. After a change of the USB start or the boot sequence: also `reset 20`, and `flash 20 HEX` with a J-Link. A new command that gives its output in many parts must come to its end also when the client is lost | 0 checks failed; the first answer comes less than 5 s after the USB enumeration |

## Memory layout (linker scripts, sections, MPU)
| # | Check | Pass |
|---|---|---|
| M1 | Compare the `.map` files with master | no section moved by accident; ASSERTs pass |
| M2 | `Documents_Tools/memory_map.html` | refreshed if the layout changed; section 5 (CM4 heap diagram) updated if a task, a stack, the heap or a network buffer changed (rule "CM4 heap diagram" in `CLAUDE.md`) |
| M3 | Run the Base list and the ADC list | pass |

## Failure handling (failure hooks, fault handlers, crash records)
Scripts: `scripts/con.py`, `scripts/dsreg.py`, `scripts/swdstate.sh`; `Done/failure_hooks/` (`dbghold.sh`, `cm7tick.sh`). Test build: `FAULT_TEST` 1 (CLI `FAULT:TEST`).

**Caution:** after an ST-LINK flash or a debug session, do a power cycle before you test a crash reaction. A debugger sets C_DEBUGEN, and only a power-on reset clears it; while it is set, a crash halts the core instead of a reset (spec failure_hooks, finding F-B).

| # | Check | Pass |
|---|---|---|
| F1 | `FAULT:TEST MALLOC` | `sys-stats` counts the failure with the task and the size; WARNINGS bit 11; the board continues |
| F2 | `FAULT:TEST ASSERT`, `HARDFAULT`, `HARDFAULT7`, `ERROR`, `CREATE`, each in the machine state ON (commands 2, 3; `REGULATOR_ENABLE` before machine_task) | one record for each in `FW:CRASH` (cause, core, PC, file and line); the board restarts in OFF (HRTIM `OENR` 0x08); WARNINGS bit 10 |
| F3 | `dbghold.sh CM4` and `CM7` (a debugger connected) during a fault | the core halts in the fatal path; `OENR` 0x08 |
| F4 | A power cycle | the QSPI crash log is the same; no false record |


## Machine states and system commands (machine task, supervisor, application commands)
Scripts: `test_scripts/check_notify.py`, `test_scripts/mt_test.py`, `test_scripts/mb_test.py`. Register and parameter numbers come from the headers. The tests switch the voltage loop on (state ON).

| # | Check | Pass |
|---|---|---|
| S1 | `check_notify.py`, `check_machine_states.py`, `check_ownership.py`, `task_message_host_test.sh` and `machine_rules_host_test.sh` (no board) | 0 raw notifies to a task that is not created; 0 measured values, limits or masks in the Machine task; 0 writes to the regulation outside the PS task, 0 polled commands, 0 writers of a setting with no message; 0 checks failed |
| S2 | `mt_test.py t1 tcp`, `mt_test.py t1 udp`; `SYS:COM 1`–`7`, `12`–`17` on the USB console and the TCP CLI | no crash; `CRASH_COUNT` does not change; the board answers after each command |
| S3 | `mt_test.py t3` | all checks pass: OFF → STANDBY → ON → STANDBY → OFF; refusals; soft interlock → INTERLOCK and the loop off; Reset → OFF, `INTERLOCKS` 0, and `WARNINGS` 0 without the bits whose cause is still there (8, 12, 13, 14) |
| S4 | `mb_test.py mb4` (a live interlock limit, not saved; the old value is written back) | the interlock bit and `FIRST_INTERLOCK`; INTERLOCK; `PS_STATUS` bit 0 is 0 (the loop is off) |
| S5 | `mb_test.py mb6` and `mb_test.py mb3` | in ON: commands 8 and 18 refused, the ADC ranges unchanged; commands 20 and 21 refused with `FW_UPDATE_ERROR` 19 in STANDBY and ON |
| S6 | Missing ANA board, on a board with the ANA board. A person does the steps at the board; the output stays off. Sequence: section "S6: missing ANA board" below | all checks pass: "ANA board" interlock (bit 16) about 3 s after the boot; commands 2 and 3 refused; a Reset gives it again; `PS_STATE` is not READY; with the mask bits 16–18 off, OFF and STANDBY are possible, and ON is refused if there are no ADC readings. At the end: one Reset gives no interlock and no warning, range codes 9, V_PS near 0 V, the DC link correct |
| S7 | `ilk_test.py boots 20 ana`, release build, on a board with the ANA board, after a change of an interlock or a warning. The output stays off | 20 starts, 20 Resets and 3 ADC configurations: no interlock and no warning |
| S8 | On a board with the ANA board, real readings, **the output is on at 1.0 V**. Release build: `stop_test.py limits --on-approved`, `refuse`, `range` and `stop_test.py hold 600 --on-approved`. Test build (`git apply Documents_Tools/test_scripts/stop_test.patch`, build, `git apply -R`): `stop_test.py stop ELF --on-approved`. After a change to an interlock, the PS task, the Supervisor, the heartbeat or the stop of the loop | 0 failures: each interlock (over-voltage, over-current, DC link high and low, temperature, soft) with its number; after a stop of the PS task, the Supervisor, CM4 or the CM7 main loop, the outputs are off in 130 ms, not by the time limit; no trip in 10 minutes in ON. Not included: ADC readings that stop in ON, because the time limit of the test build needs the ADC interrupt |
| S9 | `ps_state.py real --on-approved`, release build, on a board with the ANA board (**switches the output on, up to 95 % of the DC link**), after a change to the PS task, its limits or the machine states | 0 failures: the states and status bits of the PS task, LIMITED with its warning, a fault, and the Reset with the cause gone |
| S10 | After a change to the messages between tasks (`task_message.c`, a queue, the PS task, the Machine, the Supervisor, the stop interrupt of CM7), on a board with the ANA board (**switches the output on at 1.0 V**). Release build: `mix_test.py compare` directly after a start, then `mix_test.py 600 --on-approved`. Test build (`git apply Documents_Tools/test_scripts/msg_time.patch`, build, `git apply -R`): `msg_time.py check`, `writers`, `settings`, `stops 100`, `faults 20`, `short 100` and `order 60`, the last four with `--on-approved` | 0 failures; 0 refused messages (only the full queue in `writers` counts 2); OFF and the soft interlock turn the outputs off in less than 1 ms, a limit in less than 10 ms |
| S11 | After a change to the ANA18b task (ADC setup, calibration, ANA board), the Flash store or the FW Update task (output off): `tasks_test.py port IMAGE.fwu`, `store`, `load`, `adc`, `i2c` and `loss CM4.elf` (the last two need the ST-LINK); `tasks_test.py silent IMAGE.fwu` and `one IMAGE.fwu` install the image. The word `SAVE` only with the permission of the user | 0 failures; the install starts in less than 2 s with a silent client |

S3–S5 go to ON, so they need ADC readings: a board with the ANA board.

**Only if a board with the ANA board is not available** (user rule, 2026-12-29): use a board without it, with nothing connected to the output.

- S6: `mb_test.py ana`. S7: `ilk_test.py boots 20`; then the interlocks 16–18 and warning 8 of the missing board are correct.
- S3–S5, S8 and S9: the test build of `ilk_test.patch` gives simulated readings. S8: `ilk_test.py v3`, `v4 ELF`, `time` and `hold 600`. S9: `ps_state.py sim`.
- CAUTION: never use the build with simulated readings on a board with a power stage. The loop follows the simulated values, and the real output voltage can become too high.

### S6: missing ANA board

CAUTION: do not switch the output on while the ANA board has no power. The board cannot measure V_PS or the DC link then.

1. Switch the output off (command 1).
2. Switch off the supply of the power stage.
3. Disconnect the power of the ANA board. Wait 5 s.
4. Run `mb_test.py ana supply-off`. It restarts the board and does the checks.
5. Connect the power of the ANA board.
6. Run `mb_test.py ana_end off`.
7. Only if it passes: switch on the supply of the power stage.
8. Run `mb_test.py ana_end on`. No ON before it passes.
