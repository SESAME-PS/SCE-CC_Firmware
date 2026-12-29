# Spec: owner and release of the write control

**Status:** done on 2026-12-29, active since 2026-12-28 (draft 2026-12-27). The user made all decisions and approved the plan on 2026-12-28. The write control part of [network_identity](../../network_identity/network_identity.md) is in this spec, except the control for one UDP client: it is in the spec `client_control` (CR6).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

`tcp_control_panel` is in master (`efd3824`), so this spec can start. It also changes the control panel. It also changes the datastream library, a submodule that ESP32 projects use.

## 1. Problem

One interface at a time has the write control. Only this interface can write registers and parameters and send system commands. An interface can take the control, but no interface can give it back.

Facts (from the code: master 8baf1f3, library 42e4912; not tested):

- **F1: there is no release.** The library has only `dsProcessControlInterfaceCommand()` (`src/datastream.c:348`), which gives the control to the calling task. The datastream request type 5 and the console command `CONTROL` call it. Type 5 ignores its value field.
- **F2: the state has two parts.** The variable `controllingTask` decides if a write is permitted (`dsCheckTaskWritePermission()`). The system register `CONTROL_INTERFACE` only shows the owner. Only the library can clear the first part correctly, with its mutex.
- **F3: the control stays after the client leaves.** It belongs to a task, not to a client. The next client on the same TCP port has the control without a request.
- **F4: a refused request can still give the control.** The function sets `controllingTask` before it checks if the task is registered. For a task that is not registered, it returns "Not in Control" and `CONTROL_INTERFACE` shows 0, but this task can then write. The former owner loses the control. On SCE-CC, all tasks that use this function are registered; another project can have the problem.
- **F5: the control panel has a work-around** (`tcp_control_panel`, in master). Its `release_control()` writes 0 to `CONTROL_INTERFACE`, but `controllingTask` still points to the panel task. The panel uses its own flag to refuse writes.
- **F6: all UDP clients share one task.** If one UDP client takes the control, each UDP client can write (from `network_identity` F4).
- **F7: nothing reacts to a lost network, except the control panel.** At `eNetworkDown`, `TCPIP.c` changes only LED1. In ON, the output stays on with the last setpoint when the operator has no connection. The control panel sets warning 18 if its client is lost in ON; the other interfaces give no sign (from `network_identity` F5).
- **Goal:** the control always belongs to one known client. The owner can release the control on each interface. After a release nobody can write, and `CONTROL_INTERFACE` always shows the truth.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | The owner can release the control. After it, `CONTROL_INTERFACE` is 0, and each write, system command and Save is refused with "Not in Control" (−6) until an interface takes the control. |
| R2 | Each registered interface can release the control, also of another interface (changed by CR3). |
| R3 | The release and the take are safe when two tasks do them at the same time. The two parts of F2 always agree. |
| R4 | The release does not change the machine state, a setpoint or a parameter. |
| R5 | Each interface has it: datastream TCP and UDP, the TCP CLI, the USB console and the control panel. |
| R6 | A client that takes the control with a value other than 0 works as before. CAUTION: a new client that sends a release to an old firmware **takes** the control. The documents say this (changed by CR1). |
| R7 | The library still builds and works for ESP32 and STM32, also in a project that replaces `dsCheckTaskWritePermission()` (a weak function). |
| R8 | A request from a task that is not registered changes nothing (F4). |
| R9 | Moved to `client_control` (CR6): a UDP client cannot use the control of another UDP client. |
| R10 | The reaction of the machine to a lost controlling client is a recorded decision of the user (CR5). |
| R11 | The USB console loses the control after 15 minutes with no received character (CR10). |

## 3. Decisions (user, 2026-12-28)

| ID | Subject | Decision |
|---|---|---|
| CR1 | The datastream request | **Type 5 with a value: 0 = release, each other value = take.** The user accepts that old integrations can stop. DSHub sends 1 or 2 and continues to work. |
| CR2 | The console command | `CONTROL`, `CONTROL 1` and `CONTROL TAKE` take the control. `CONTROL 0` and `CONTROL RELEASE` release it. |
| CR3 | Release of the control of another interface | **Yes, each registered interface can do it.** The old scripts in the repository that send 0 to take the control must change. |
| CR4 | Automatic release when a TCP client leaves or is lost | **Yes, always, for all projects** that use the library (no option). |
| CR5 | Client lost in ON | **The machine stays ON, and warning 18 stays until the Reset.** For datastream TCP, the TCP CLI, the panel and the time limit of USB. A release by request sets no warning. (The draft said that TP8 of `tcp_control_panel` has no warning. That was wrong: TP8 sets warning 18.) |
| CR6 | Control on UDP | **As today, with a release by request.** The control for one client (IP or MAC address) is the new spec `client_control`. R9 and T12 are there. |
| CR7 | A release when nobody has the control | **Error −6.** |
| CR8 | Division of the work with `network_identity` | This spec does all of it, except the part of CR6. |
| CR9 | Datastream reply for a lost control | **The present error −6.** |
| CR10 | The USB console (new) | Release by request, and after **15 minutes** with no received character. In ON, the time limit sets warning 18. |

## 4. Tests

The outputs stay off, except in T7. For T7, the user confirms the connections before.

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | Take the control, send a release, then write a register, a parameter and a system command; on each interface | no release exists | the release is OK, `CONTROL_INTERFACE` is 0, each write is refused with −6; after a new take, the write works |
| T2 | Interface A has the control; interface B sends a release | — | OK; `CONTROL_INTERFACE` is 0 and A cannot write (changed by CR3) |
| T3 | Two interfaces take and release in a loop for 10 minutes, a third one reads `CONTROL_INTERFACE` and tries to write | — | a write works only for the owner; the register never shows a wrong owner |
| T4 | TCP client A takes the control and leaves (close, reset, cable pull); client B writes without a request | the write of B is accepted | as CR4: refused with −6, accepted after a take |
| T5 | A task that is not registered calls the take function (host test or test build) | it returns an error, but it can write | it cannot write, and the former owner keeps the control |
| T6 | A new client sends the release to the old firmware (master before this spec) | — | record only: the client gets the control (changed by CR1); the documents contain the caution |
| T7 | Release, and loss of the client, in ON | — | as CR5; the output voltage does not change |
| T8 | DSHub and the shared scripts, not changed, with the new firmware: connect, take, write, disconnect, connect again | — | they work, or the change of CR4 is recorded in the documents |
| T9 | The control panel: release key, end and loss of a session, its test script | — | pass, with the work-around removed |
| T10 | The library tests, and a build for ESP32 | — | pass, no new warnings |
| T11 | REGRESSION: Base, "Network", "Console and CLI", "Machine states"; the stacks of the changed tasks | — | pass; each stack has at least 25 % free |
| T12 | Moved to `client_control` (CR6) | — | — |
| T14 | The USB console takes the control and is quiet for 15 minutes (CR10) | — | the control is free after 15 minutes |
| T13 | The USB console, the TCP CLI and the panel take and give the control while clients come and go | — | `CONTROL_INTERFACE` always shows the true owner |

## 5. Targets

- [x] (2026-12-29) **C0 – Confirm and plan. No code change.** Check the facts. Run T4, T7 and T12 on master, and T5 as a host test. Find each client that keeps the control over a new connection. Present the plan and CR1–CR7 and CR9 to the user.
- [x] (2026-12-29) **C1 – Library:** the release function, the request type, the correction of F4, the automatic release (CR4), the documents and the version of the library. *Accept:* T2, T3, T5, T10, T12.
- [x] (2026-12-29) **C2 – Firmware:** the console command, the TCP CLI, the control panel without its work-around. *Accept:* T1, T4, T7, T9, T13.
- [x] (2026-12-29) **C3 – Clients:** `dsreg.py` and the other shared scripts. For DSHub, write a prompt for its own repository; do not change it here. *Accept:* T6, T8.
- [x] (2026-12-29) **C4 – Records:** tracker, `FEATURES.md`, the datasheet (commands, control rules), `REGRESSION.md`. *Accept:* T11.

## 6. Files

- **Library (submodule, its own branch and commit):** `src/datastream.c`, `include/datastream.h`, `src/dsTCP.c` (CR4), `src/dsUDP.c` (CR6), `README.md`, `USER_INTEGRATION_GUIDE.md`, `CHANGELOG.md`, its tests.
- **Firmware:** `CM4/application/source/application_commands.c`, `TCPConsole.c` (CR4), `control_panel.c`, `Documents_Tools/scripts/`, `Documents_Tools/test_scripts/`.
- **Not permitted without a new decision:** the state rules in `machine.c`, the DSHub repository.

**Other specs:** `tcp_control_panel` (its work-around, TP8), `ps_commands` (named commands need the control), `usb_console` (F-H: the consoles share one command interpreter with no lock).

## 7. Results

### Findings

- **Facts:** F1, F2, F3, F5, F6 and F7 agree with the code of master `d3cd2de`. F4 is confirmed with T5.
- **N1:** the datastream task has a higher priority than the Machine task. A client that sends ON and closes at once is lost before the machine is in ON. So the lost callback waits 20 ms in STANDBY and then checks for ON (`CONTROL_LOST_WAIT_MS`). Test: `control_test.py on race`.
- **N3 (effect of CR1):** an old client that sends 0 to take the control releases it instead. An older `fw_update.py` thus cannot start an update of a board with this firmware. 45 requests in 14 shared scripts used 0. All send 1 now, and `check_control.py` finds none (`logs/check_control_before.txt`, `logs/check_control_after.txt`). The datasheet and the library changelog contain the caution.
- **N4 (effect of CR4):** a client must take the control again after each new TCP connection.
- **N5:** the datastream server finds a silent lost client only after more than 45 s and at most 60 s (`logs/cable_2009_60_75.txt`). The TCP CLI finds it in less than 34 s. Until then the lost client keeps the control, and warning 18 in ON also comes later. If the link returns before this time, the client continues with the control. Another interface can release or take the control at any time. The first 25 s test on port 2009 has the result FAIL for this reason (`logs/control_cable_25_*_183459.log`), so the default time of the test is now 90 s.
- **N6:** the first run of T13 gave 197 of 200. The test was wrong: it pressed Enter on a panel that already had the control, and this releases the control. The test now reads the screen first. The firmware did not change.
- **N2:** the first ESP32 build of the new library reported no error, but it did not compile the library again. The result below is from a build with forced compiles, and the new functions are in the ELF.

### Results

| Test | Before (library 42e4912, master 1b04775d) | After |
|---|---|---|
| T5, host test | 19 checks, **4 failed**: a task that is not registered can write (`logs/t5_before.txt`) | 49 checks, 0 failed (`logs/t5_after.txt`) |
| T10, library tests | 366 checks, 0 failed | 366 and 49 checks, 0 failed |
| T10, ESP32 build (ESP-IDF v5.5.2) | 0 warnings | 0 warnings |
| Firmware build, clean | CM7 2, CM4 41 warnings | CM7 2, CM4 41 warnings |
| T4, close and reset, 3 each, ports 2009 and 2008 | **fail**: the owner stays, the next client writes without a take (0 of 12 correct) | **pass**, 12 of 12: the control is free and the write of the next client is refused (`logs/control_leave_3_*_183309.log`) |
| T4, link lost for 25 s, both ports | **fail**: the owner stays for 85 s and more, the next client writes without a take | CLI 25 s: **pass**. Port 2009, 90 s and 150 s: **pass**, the control is free (`logs/cable_2009_90_150.txt`). Port 2009, 25 s and 45 s: the connection of A is still alive, so A keeps the control (N5). `cable 90` on both ports: **pass** (`logs/control_cable_90_*.log`) |
| T1, T2 | **fail**: TCP, UDP and CLI have no release; a request with value 0 takes the control | **pass** on TCP, UDP, CLI and USB, 0 checks failed (`logs/control_release_*_183322.log`) |
| T6 | the reply is 5 and the client that sends the release has the control (the caution of CR1) | — |
| T8, the requests of DSHub | TCP: the control stays over a new connection; UDP: pass | **pass**; on TCP the client takes the control again after a new connection (N4) |
| T9, PC harness: tp8, t2, t3, p3c | 24, 26, 25, 47 checks, 0 failed | 25, 26, 25, 47 checks, 0 failed (`logs/panel_host.txt`) |
| T3, 600 s | — | **pass**: 97 769 takes by TCP and CLI, all 568 791 UDP writes without the control refused, no wrong owner |
| T9, on the board: `keys`, `lost 30`, `values`, `fuzz 60` (view only) | — | **pass** (`logs/panel_board.txt`). `lost 30 --control`: **pass**, 30 of 30 (`logs/panel_board_lost_control.txt`) |
| T11, network: N1–N4, C2 | — | **pass** (`logs/network.txt`); 1 521 reads/s single, about 76 000 reads/s pipelined |
| T7, in ON at 1.0 V: close, reset, CLI, panel, release, release by another interface, ON and close at once (`control_test.py onall`) | **6 checks failed**: the owner stays and no warning comes, except on the panel | **pass**, 0 of 15 failed: the machine stays ON, the control is free, and warning 18 comes only after a loss. The output voltage changes by 0.0001 V at most |
| T9 in ON at 1.0 V: `states --on`, `sets --on` (no Save) | — | **pass** (`logs/panel_on.txt`) |
| T11, stacks (`stackrun.py` S0, T1, T2a, T3a, T3b, T3c, T3h, T3i, link losses) | — | **pass**: each task has 25.4 % free or more (`logs/stack_table.txt`). The lowest is the IP-task after a flood, 57 of 224 words, the same as on master. The panel has 142 of 384 words free (37 %) after a 120 s flood and link losses with an open panel |
| T13, 200 steps | — | **pass**, 200 of 200 (second run, N6) |
| T14, 900 s | — | **pass**: the control is free after 900 s. In ON (1.0 V, 904 s): also after 900 s, warning 18 comes and the machine stays ON |
| N3, `fw_update.py` | the old script on the new build: refused, the command does not arrive | the new script: the command arrives (`logs/fw_update_old_script.txt`), and it installed the new build from master (`logs/fw_update_to_new.txt`) |

The harness first gave one failure after the change: `panel_host_p3c.py` still sent 0 as a take. The script was corrected, not the firmware.

**Builds and boards.** All "After" board tests ran with the build `14d4ac2cc0e0501fc1152053465fd293` (hex file).

- 2026-12-28, board without the ANA board: the board stayed in INTERLOCK (`INTERLOCKS` 0x70000), and `CRASH_COUNT` was 4 before and after the installation.
- 2026-12-29, board with the ANA board, buck stage and resistive load (UID `00310017 3033510B 34323437`): T7, the panel in ON, the stacks and the link losses from 60 s. Setpoint 1.0 V, KP 0.1, KI 20. The user confirmed the connections. All 80 live parameters were equal to set 1 before the tests. `CRASH_COUNT` stayed 0. The new `fw_update.py` installed this build from master, and master from this build (`logs/fw_update_ana_board.txt`). At the end: OFF, master in bank 2 (active) and this build in bank 1, both compared.

**Rebase (2026-12-29).** On master `2512cb8`, a clean build gives the same hex file `14d4ac2c`, with CM7 2 and CM4 41 warnings. So all board results above are valid for it. After the rebase, `check_control.py`, `check_bit_names.py`, `check_notify.py`, the library tests (366 and 49 checks) and the four panel harness tests passed again.

**Tools (2026-12-29).** `watch.py` of `tcp_control_panel` is now in `test_scripts/`: it sent the old take value 0, so a board with this firmware would refuse its OFF (from the code, not tested). `linkloss.py` and `control_test.py cable` can also use the ST-LINK (OpenOCD, no halt). `control_test.py onall` does all ways of T7. The first T7 start on master stopped after 22 ms, because the watchdog had a fixed setpoint of 2.0 V. No interlock was set.

**Not run on purpose:** `panel_test.py wave --on` (decision of the user, 2026-12-29: not necessary. This spec does not change the waveform code, the test passed in ON in `tcp_control_panel`, and it goes to 2.0 V with steps of 1 V), and the `stackrun.py` steps T3d (Save), T3e (it can change ADC values) and T3g (it writes the bank that held master).

### Regression on the build of the commit (2026-12-29)

Board with the ANA board, build `14d4ac2c`. Records: `logs/regression_ana_board.txt`, `logs/n5.txt`, `logs/s2_s5.txt`, `logs/stack_table_regression.txt`.

| Check | Result |
|---|---|
| N5, 30 minutes | **pass**: 0 errors, 0 of 358 482 pings lost, minimum free heap 119 808 bytes, minimum 38 of 48 network buffers |
| B2 | **pass**, 100 of 100 |
| B3 | **pass**: 0 error counters; each stack 25.4 % free or more (IP-task 57 of 224 words, as on master) |
| B5 | **pass**: no crash record |
| B6 | the first run gave 0.9979, the second run 1.0001: **pass** (rule of the list) |
| C1 | **pass** on both consoles |
| C4 | **pass**, 39 checks, after three failed runs with causes in the test method (N7) |
| S2 to S5, ON at 1.0 V | **pass**, 0 failed. Watchdog: 10 times ON, 1.000 V, 0 stops |

After N5, the warnings 8 and 12 (ANA board I2C) were set. This is the known effect of a network flood (`udp_streaming` F-S2), and the Reset clears them.

- **N7 (test tools, not the firmware):** `STM32_Programmer_CLI` with `ap=3` clears `RTCAPBEN` in `C2_APB4ENR`. The RTC registers then give the same wrong value, and `RTC:SET` fails after 1 s, until the next reset. Confirmed: the bit is 1 after a reset and after an access with `ap=0`, and 0 after an access with `ap=3` (`logs/rtc_clock_probe.txt`). `RTC_STATUS` shows "running" in this condition. While `RTC:SET` waits, the USB console loses typed characters, and an empty line then switches the info page on. `REGRESSION.md` has the caution (B6, C4).

### Open items

None. Before each board test, read the MCU UID over SWD (address 0x1FF1E800, access port 0), because all boards use the same IP address and USB serial number.
