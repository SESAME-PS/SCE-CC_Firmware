# Spec: control panel in a text terminal over TCP (arrow keys and entry fields)

**Status:** Done (user, 2026-12-29). Merged as `efd3824` on 2026-12-28, Pending until the last tests. Started 2026-12-26. The user approved the mocks, the decisions TP1–TP14 and the plan on 2026-12-26. P0 to P3c are complete, and all their tests pass on the board (sections 7.8 to 7.15). The user accepted the look and the operation on 2026-12-27 (T9). The last tests passed on 2026-12-29 (section 7.15, fourth slot). **No test remains.**

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. **The first target is an exploration with no firmware change. The spec session checks the facts below on the latest master. Then it presents to the user, in its own session, the mocks of the screens, its plan and the decisions, and waits for the approval** (user request, 2026-12-26). The options below are proposals. The session can add or change options.

## 1. Problem

- **Request (user, 2026-12-26):** a complete interface with controls over a TCP socket. The operator uses the arrow keys and entry fields, and has basic control of the power supply.
- **Today:** the operator has two ways over the network: DSHub (a PC program, datastream) and the TCP CLI on port 2008 (one text command for each action). No screen in a terminal shows the live state together with the controls.
- **Facts (master 1fd412a, from the code, not tested):**
  - **The TCP CLI reads lines, not keys.** It acts only at a newline and keeps only printable characters (`CM4/application/source/TCPConsole.c`). The `ESC` byte of an arrow key is dropped, and the rest (`[A`) goes into the line. It does not handle telnet option bytes.
  - **A server module exists.** `tcp_server.c` serves one client. It refuses a client from another address, and a new client from the same address replaces the old session. The receive time-out is 50 ms.
  - **The control belongs to a task.** Each write needs `dsCheckTaskWritePermission()`. A new task must register (`dsRegisterControlTask()`: at most 8 tasks) and needs its own control type. The user types start at 100; 101 and 102 are in use (`datastream.h:450-465`).
  - **The control stays with the task after its client leaves.** The next client then has the control with no request (`network_identity`, F4).
  - **State commands:** `dsProcessSysCommand()` with OFF 1, STANDBY 2, ON 3, soft INTERLOCK 4, Reset 5. The Machine task has the rules (`m_rules[]` in `machine.c`). A refused command gives only an error, with no reason.
  - **Setpoint:** the register `V_PS_SETPOINT`. The value check refuses only a value that is not a finite number. `V_PS_MAX` does not limit it (see `power_stage_protection`, PP4–PP6).
  - **Names of the interlocks and warnings:** `interlock_text_write()` gives one text of up to about 900 characters. The table of names is private to `interlock_text.c`.
  - **The command interpreter is not safe for two tasks** (`usb_console`, F-H). A panel that calls it adds a third user.
  - **Memory:** 34 KB of static CM4 RAM was free, and the minimum free heap under load was about 119 KB (`memory_map.html`). Each task stack must keep 25 % free.
  - **Ports in use:** 2008, 2009, 2011, 2012, 2020, 2025. The ports 2007 and 2013 have a meaning in the code or the library.
- **Goal:** an operator with only a terminal program connects to the board, sees the live state, and controls the power supply safely with the keyboard.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | One TCP connection from a common terminal program gives the complete panel. The session names the supported programs and tests them (TP3). |
| R2 | The arrow keys move between the controls. Enter activates a control or opens an entry field. Esc cancels. The panel always shows the active keys. |
| R3 | The panel shows live: the machine state, the interlocks and warnings by name, the setpoint, the measured output voltage, current and DC link, and the interface in control. |
| R4 | The panel has at least these controls: OFF, STANDBY, ON, Reset, soft interlock, and the voltage setpoint. The user decides about more (TP4). |
| R5 | All actions use the present paths and rules: the control rule, `machine_request()`, the value check. The panel adds no second set of state rules. |
| R6 | A key that is hit by accident, or a damaged key sequence, never changes the output. The panel sends a typed value only after Enter. The user decides about a confirmation of ON (TP6). |
| R7 | A refused action shows the reason in words, for example "not in control" or "an interlock is active". |
| R8 | The panel never clears an interlock or a warning by itself. Only the operator Reset clears them. |
| R9 | The operator can see that the screen is live. A lost connection must not look like a good state. |
| R10 | The panel never delays the Supervisor, the regulation or the other network servers. A slow or stopped client cannot block a task that others need. |
| R11 | A session that ends for any reason leaves the terminal and the server ready for the next connection. The reaction of the machine is a decision of the user (TP8). |
| R12 | The other interfaces (USB console, TCP CLI, datastream, DSHub) work as before. |

## 3. Decisions (user, 2026-12-26)

| ID | Subject | Decision |
|---|---|---|
| TP1 | Where the panel runs | In the firmware: the CM4 draws the screen, and the PC needs only a terminal. |
| TP2 | Port | A new port, 2030, with its own task. |
| TP3 | Terminal programs | `telnet` on Linux and PuTTY (the server sets the key mode with the telnet options), and also raw clients such as `nc`, with a manual terminal set-up (`stty raw -echo` before, `stty sane` after). |
| TP4 | Scope of the first version | All: the controls of R4, the parameter sets (select, Load, Save), the waveform generator, and the limits. |
| TP5 | How the panel gets the control | It opens as view only. The control "Take control" asks for the control. If another interface has it, a dialog asks first (default "No"). |
| TP6 | Confirmation of ON | A dialog that shows the setpoint, the DC link and the reference. The default answer is "No". |
| TP7 | Setpoint entry | Enter opens the field. Up and Down change the selected digit, Left and Right select the digit, and digits can be typed. Only Enter writes the value. Esc cancels. The output never changes before Enter. |
| TP8 | The session is lost in ON | The control is free, the machine stays ON, and a new warning shows the loss until the operator Reset. Risk that the user accepts: the output can stay on with no operator connected. |
| TP9 | A key for a fast OFF | No special key. |
| TP10 | Layout and look | 80 × 24, UTF-8 line characters (user, 2026-12-27; before: the line set of the terminal, which PuTTY does not show), colours together with words, 4 pictures each second. One main screen, and one screen each for the interlocks, the parameter sets, the waveform and the limits. |
| TP11 | Reason of a refused command | A new read-only function in `machine.c` that uses the same rule table. The state rules do not change. `ps_commands` can use it too. |
| TP12 | Setpoint limit | The panel accepts 0 to `V_PS_INTERLOCK_VAL` with its own check now. When `power_stage_protection` is in master, the panel uses that limit and its own check is removed. |
| TP13 | Replaced or refused session | No change in `tcp_server.c`. The operator types `reset` in a terminal that stays in the panel mode. |
| TP14 | When a limit can change | In each state, with a dialog that shows the old and the new value. |

Approved with the mocks:
- **Ranges of the limits in the panel:** output current 0.1 to 8.0 A, output voltage 0.1 to 6.0 V, DC link 0.1 to 10 V, board temperature 1 to 85 °C. The panel cannot switch a limit off (value 0). An interlock limit must be outside the warning limits.
- **Voltage limit:** the panel refuses a voltage limit below the present setpoint.
- **Leaving with `Q`:** in ON, a dialog asks first. The control is free, and there is no warning. Only a lost session that had the control in ON sets the warning.
- **Waveform:** the panel refuses a waveform that goes out of 0 to `V_PS_INTERLOCK_VAL`.

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | On master: arrow keys and Tab on port 2008 | they do not work as controls; the line gets wrong characters | the new panel moves the focus correctly in each program of TP3 |
| T2 | Each control in each machine state, with and without the control | — | the result is the same as the system command in the same state; each refusal shows its reason |
| T3 | Setpoint entry: a good value, letters, an empty field, a negative value, a value above the limit, Esc | — | only the good value is written, after Enter; the others change nothing |
| T4 | Random bytes, damaged key sequences and telnet options for 10 minutes, with the control and nothing connected to the outputs | — | no state change that was not a complete, correct key sequence with its confirmation; no crash record |
| T5 | The values on the screen against the registers (`dsreg.py`), and the interlock names | — | the same values; a change shows within the time of TP10 |
| T6 | The client closes, is killed, or loses the network, 50 times | — | the next connection works; no socket or heap is lost; the reaction of TP8 |
| T7 | A client that does not read its data for 10 minutes | — | the other servers and the Supervisor work as before |
| T8 | The panel open during REGRESSION N5, S1–S6, C1–C4 and `stackrun.py` | — | pass; each stack has at least 25 % free; heap and RAM recorded |
| T9 | The user operates the panel | — | the user accepts the look and the operation |
| T10 | Parameter sets: Load and Save of a set in each state, an empty set, the default "No" | — | the same result as system commands 8 and 9 in the same state; each refusal shows its reason; "No" and Esc change nothing |
| T11 | Waveform: start and stop in each state, each shape, a waveform out of the range, a wrong entry | — | the registers have the values of the screen; a bad waveform is refused and nothing is written |
| T12 | Limits: a good value, a value out of the range, 0, a wrong order, a voltage limit below the setpoint, in each state | — | only the good value is written, after the dialog; the parameter agrees (`dsreg.py`) |

T2, T3, T4, T6, T11 and T12 can switch the outputs on: nothing must be connected, and the user confirms this before.

## 5. Targets

- [x] (2026-12-26, no commit yet) **P0 – Explore, mocks and plan. No firmware change.** Check the facts and run T1. Compare the options of TP1 with their cost (flash, RAM, heap, stack, CPU time, work). Make mocks of each screen: normal operation, value entry, confirmation, a refused action, an active interlock, view only, and a lost connection. Present the mocks, the plan and TP1–TP10 to the user. *Accept:* the user approves the mocks, the decisions and the plan. The approved mocks are in this folder.
- [x] (2026-12-26) **P1 – Connection and keys:** port 2030, the telnet options, the keys, the start and end of a session, the lost session (TP8). *Accept:* T1, T6, T7.
- [x] (2026-12-27) **P2 – Live screen, view only:** the main screen and the list of the interlocks. *Accept:* T5.
- [x] (2026-12-27, no commit yet) **P3a – Control and states:** the control, the state commands, the dialogs, the reasons (TP11). *Accept:* T2, T4.
- [x] (2026-12-27) **P3b – Setpoint field** with the check of TP12. *Accept:* T3.
- [x] (2026-12-27) **P3c – Parameter sets, waveform and limits.** *Accept:* T10, T11, T12.
- [x] **P4 – Regression and records:** tracker, `FEATURES.md`, the datasheet (port, keys, screens, procedure), `REGRESSION.md`, the heap diagram and the memory map, the names of the control types in the DSHub profile builder if they are shown there. *Accept:* T8, T9.

P0 (2026-12-26): the user approved the mocks, the decisions and the plan. T1 on master is recorded in section 7.6.

## 6. Files

- **P0:** only this folder (the spec, the mocks, `logs/`).
- **New files:** `CM4/application/source/control_panel.c`, `CM4/application/header/control_panel.h`, `Documents_Tools/test_scripts/panel_test.py`.
- **Changed files:** `Common/header/application_config.h` (task and port), `CM4/application/source/TCPIP.c` (task start), `interlock_text.c/.h` (single names, the new warning), `machine.c/.h` (TP11 only), `Common/header/apptypes.h` (the new warning), the DSHub profile builder (the warning and the control type), the generated makefiles in `CM4/Release_Combined` (tell the orchestrator), the records of P4.
- **Not permitted without a new decision:** the datastream submodule, `TCPConsole.c`, `tcp_server.c`, the state rules in `machine.c`, and the `.ioc`.

**Other specs**
- `ps_commands`: named commands for the same states and setpoint. Both must use the same functions. The second one to start uses the work of the first one.
- `power_stage_protection` (PP4–PP6): the setpoint limit in the firmware. Until it is in master, the panel must not be the only protection against a high setpoint, and the plan must say how it handles this: see TP12.
- `network_identity` (NI6): the control of a lost client, the same question as TP8.
- `usb_console` (F-H): the panel must not call the shared command interpreter before its lock exists.

## 7. Results

### 7.1 Approved mocks (P0, 2026-12-26)
- `mocks/panel_mock.html`: the interactive mock, in one file. The arrow keys work.
- `mocks/mock_screens.txt`: the 18 text screens.
- `mocks/panel_mock.js`: `screens` writes the text screens and checks the size (80 × 24) and the frames; `bytes` counts the network data; `serve` gives the mock on a local telnet port. Result of `screens`: 18 of 18 pass.

### 7.2 Facts, checked in the code of master 589c7d0 (not tested on a board)

| Fact of section 1 | Result |
|---|---|
| The TCP CLI reads lines and drops `ESC` | Confirmed (`TCPConsole.c`, the byte loop). The text `[A` goes into the line. |
| `tcp_server.c` serves one client, 50 ms receive time-out, takeover from the same address | Confirmed. |
| 8 control tasks at most; user types from 100; 101 and 102 in use | Confirmed. 4 of 8 places are in use. The panel can use 103. |
| The control stays with the task after its client leaves | Confirmed. |
| A refused state command gives no reason | Confirmed: `machine_request()` gives only true or false. |
| `V_PS_SETPOINT`: only a finite number is necessary; `V_PS_MAX` does not limit it | Confirmed. `V_PS_MAX` is only a scale factor. |
| The table of the interlock names is private | Confirmed. |

New facts:

| ID | Fact | Effect on the panel |
|---|---|---|
| N1 | ON is permitted only from STANDBY. OFF is refused in OFF and in INTERLOCK. | The panel tells the next step. |
| N2 | The library has no function to release the control. | Each session has its own "in control" flag. A new session starts without it. |
| N3 | Each registered interface can take the control at any time, with no message to the old owner. | The panel checks the owner for each action and for each picture. It asks before it takes the control from another interface. |
| N4 | The reply OK means "accepted", not "done". | The panel shows "done" only after `MACHINE_STATE` changes. |
| N5 | While a waveform runs, CM7 ignores `V_PS_SETPOINT`. | The line "Reference" shows it, and the panel tells that the value has no effect. |
| N6 | `FreeRTOS_send()` waits up to 5 s when a client does not read. | The panel checks the free space first, and drops a picture that does not fit. |
| N7 | `tcp_server.c` closes a replaced or refused client with no text. | The terminal stays in the panel mode (hidden cursor). The operator types `reset` (TP13). |
| N8 | After a cable pull, a terminal keeps its last picture. | Only the stopped clock shows the loss. |
| N9 | The keep-alive of the stack (17 to 18 s, measured in tcp_servers) works only when no data waits. The panel always sends data. | The panel also ends the session when the client confirms no data for 5 s. |
| N10 | Reset in ON clears only the warnings. The machine stays in ON. | No confirmation is necessary. |
| N11 | `Load` is permitted only in OFF or INTERLOCK. It also changes the live setpoint and the set of the next start. | The Load dialog tells this. |
| N12 | CM7 cuts a waveform at 0 and at `V_PS_INTERLOCK_VAL`. A new phase is used only at the next start. | The panel refuses a waveform out of this range. |
| N13 | A parameter write accepts each finite number, also 0, which switches the DC link and temperature limits off. | The panel has its own range for each limit. |

### 7.3 Cost of the options of TP1

| Item | (a) In the firmware | (b) PC program over datastream |
|---|---|---|
| Flash | 14 to 20 KB with all TP4 screens (estimate; 8 to 12 KB for the base only) of 563 KB free | 0 |
| Static RAM | 8.3 KB for P1 (measured in the build; the estimate was 3 KB) of 33.4 KB free | 0 |
| Heap, no client | about 2.2 KB (calculated: stack, task, listen socket) | 0 |
| Heap, one client | 5232 B more (calculated, section 7.9; the first estimate was 3 KB) of 119 KB minimum free | as DSHub |
| Stack | 384 words (estimate; the TCP CLI uses 223, USB Info 253) | 0 |
| CM4 time | below 1 % at 4 pictures each second (estimate) | as DSHub |
| Network | 2.1 KB for the first picture, then about 200 B/s of data (counted with the mock) | about the same or more (estimate) |
| Work | about 1300 lines of C with all TP4 screens (estimate; 800 for the base only) | about 600 lines of Python (estimate), and an installation on each PC |
| Port | its own port; DSHub can stay connected | TCP 2009 has one client, so DSHub cannot connect at the same time. On UDP 2011, all clients share the control. |
| Lost connection | the picture stops (N8) | the program can clear the values and show "CONNECTION LOST" |
| New firmware | always agrees with the firmware | the register numbers must agree with the build |

### 7.4 Tests with the mock (on the PC, no board)

| Program | Result |
|---|---|
| `telnet` (GNU inetutils 2.8) | Arrows, Tab, Enter, Backspace, Esc and the window size arrive correctly after the telnet options. One push of Enter gives one Enter. After Q, the terminal is in its normal mode. The line characters are correct. |
| `nc` | The keys arrive correctly, but only after `stty raw -echo`. |
| PuTTY | Not tested: not installed on this PC. |

To try the mock in a terminal: `node panel_mock.js serve` in the folder `mocks`, then `telnet 127.0.0.1 2030`.

### 7.5 Procedure of T1 on master (needs the board; no output is switched on, no control is taken)

1. Start `telnet <board> 2008`.
2. Type `help`, then push Enter. The list of commands comes.
3. Push the Up arrow. Type `help`. Push Enter.
4. Push Tab. Type `help`. Push Enter.
5. Do the same with a script that sends the bytes `1B 5B 41`, then `help` and a newline. Then send `09`, `help` and a newline. Record the replies in `logs/t1_master.txt`.

Confirms the problem if step 3 gives "Command not recognised" (the line is `[Ahelp`), and no key moves a focus. Step 4 must give the list of commands, because the CLI drops Tab.

### 7.6 Result of T1 on master (before), 2026-12-26

Board: the state agrees with master 7af6b88 in bank 2 (`PARS:NAME` in `help`, no parameter word 125). `TCPConsole.c` and `tcp_server.c` are the same in 589c7d0. Script: `t1_keys.py` (read-only). Record: `logs/t1_master.txt`.

| Input on port 2008 | The key alone | Then `help` |
|---|---|---|
| none | — | the list of commands (2494 bytes) |
| Up arrow, Right arrow | no answer | "Command not recognised": the rest of the key (`[A`, `[C`) is in the line |
| Tab, Esc | no answer | the list of commands: the byte is dropped |
| Telnet window size | no answer | "Command not recognised": the byte `P` (50 hex) is in the line |
| `telnet` program, Up arrow | the terminal shows `^[[A` | "Command not recognised" |

**The problem is confirmed:** no key works as a control, and arrow keys and telnet options put wrong characters into the line. The machine was in OFF before and after the test, with 4 crash records and no new warning.

### 7.7 P1: connection and keys (2026-12-26, build df965f3a, not committed)

**What P1 has:** the task `[A] Panel` on port 2030, the telnet options, the key reader, the screen output, the start and end of a session, the control (take, release, dialog), and TP8 with the new warning bit 18 "Panel connection lost". The state controls and the setpoint are on the screen, but they only give the message "not available in this build" (P3).

**How it works**
- **Output:** the panel compares each new picture with the last sent picture and sends only the changed cells. It never waits for the client: cells that do not fit in the send buffer go out with the next picture.
- **Lost client:** the session ends when the client confirms no data for 5 s.
- **Release of the control:** the panel sets `CONTROL_INTERFACE` to 0 in a critical section, only if it is still 103. This replaces the method of N2, so there is no race and no library change. The library still lets the panel task write, so each action must check `in_control`.
- **Window too small:** the panel shows only a message, and the keys do nothing.

**Cost against the baseline build eb03eca2:** flash 6.5 KB, static RAM 8.3 KB. The two pictures (the new one and the sent one) use 7.7 KB. The estimate of 3 KB did not include them. 25 KB of static RAM stays free. Warnings: the same as the baseline (2 for CM7, 41 for CM4, clean build).

**Tests on the PC (not a board test):** `host/` runs the real `control_panel.c` and `tcp_server.c` on PC sockets, with the address and undefined-behaviour checks of gcc. Record: `logs/p1_host.txt`. (The harness moved to `Documents_Tools/test_scripts/panel_host/` on 2026-12-28, spec control_release.)

| Test | Result on the PC |
|---|---|
| T1, keys (`panel_test.py keys`) | pass; also the real `telnet` and `nc` programs, by hand |
| T6, 50 sessions with the control: close, reset, replaced | pass; the longest connection time is 0.3 s |
| TP8 and TP5, 8 cases (`host/panel_host_tp8.py`) | pass: the warning comes only after a lost session that had the control in ON |
| T7, a client that does not read | the panel ends the session after 9 s |
| T4, 40 s of random bytes with the control | pass, no session ended |

### 7.8 P1 on the board (2026-12-26)

Board without the ANA board. Records: `logs/p1_board.txt`, `logs/t7_board.txt`, `logs/mb_test_ilk_*.txt`. Builds: df965f3a for the tests with the outputs off; f11041e0 (P1 with `ilk_test.patch`, simulated readings) for ON. The user confirmed that nothing was connected before the ON part. The present source gives f9110fb4: after df965f3a, only the text after Q changed (for a clock that is not set). That text was checked in f11041e0.

| Test | Before (master) | After (P1) |
|---|---|---|
| T1, keys | no key works as a control (7.6) | pass: `panel_test.py keys --control`, and the real `telnet` program. `nc` in key mode passes on the PC. |
| T6, outputs off | — | pass: 51 of 51 lost sessions (close, reset, replaced); the longest connection time is 0.1 s |
| T6 and TP8 in ON (`ilk_test.py panel 45`) | — | pass: 47 of 47 sessions. The machine stays in ON with the outputs on, nobody has the control, and only a lost session sets warning 18. The Reset clears it. A client that does not read frees the control after 6.0 s. |
| T7, 10 minutes of clients that do not read | median 0.61 ms, max 1.11 ms (no panel client) | pass: median 0.62 ms, max 1.73 ms for a register read; the panel ended 79 clients, each after 7.5 s; no error |
| T4, a first run of 30 s in INTERLOCK | — | pass (P1 has no state controls; the full T4 comes with P3) |

- **First runs that failed:** `keys` and `lost` (36 of 51), because the script read the screen before the second packet of the first picture. The script waits for the last line now.
- **Stack of `[A] Panel`:** 255 of 384 words free (66 %) after all tests. Decide the size after P3, because the other screens need more.
- **Heap:** 134168 bytes free before and after the tests, so nothing is lost. The task and its listen socket use about 2.2 KB. The minimum was 121712 bytes with a client that does not read. This includes the send buffers of all other sessions in the test.
- **CPU time:** the panel used 2.3 s in 956 s (0.24 %).
- **Flash compare:** the first J-Link read after each flash gave no data, and a repeated read was correct (misc_issues M13).

**Open in P1 at that time:** PuTTY (T1), and a real cable pull with an open session (T6). Section 7.10 has the results. PuTTY can show letters in place of the line characters in its UTF-8 mode. This is from memory and not tested.

### 7.9 Free heap at boot: 134168 bytes with P1, 148640 bytes on master

**Cause:** the two values come from different procedures. The panel uses 2184 bytes of the difference of 14472 bytes. With the same procedure as for P1 (datastream reads, then `sys-stats` on the TCP CLI, 15 to 20 s after the boot), master eb03eca2 gave 136352 bytes. The value 148640 came from the USB console, 9 s after the boot, before the first TCP client.

| Step | Free heap | Difference | Reason |
|---|---|---|---|
| Master, USB console, before the first TCP client | 148640 (measured) | | `interlock_review/logs/v6_boot_stats.txt` |
| Master, after the first TCP client, no client connected | 140376 (measured) | 8264 | 8200: the pool of TCP segments (128 × 64 bytes + 8). The IP stack allocates it one time, at the first TCP connection, and never frees it. The cause of the other 64 bytes is not known. |
| Master, with the TCP CLI client that runs `sys-stats` | 136352 (measured) | 4024 | 4024 (calculated): socket 488, event group 40, receive buffer 544, send buffer 2952. The stack frees them when the client leaves. |
| P1, the same procedure | 134168 (measured) | 2184 | 2184 (calculated): stack 1544, control block 112, listen socket 488 + 40 |
| P2, USB console, before the first TCP client | 146512 (measured) | 2128 against master | Calculated: 146456. The other 56 bytes come later (138192 with no client = 146512 - 8264 - 56). |
| P2, one panel client that sent no key | 133248 (measured) | 4944 against no client | Calculated: 5232 - 288. The stack makes the receive buffer at the first key. |

- **No buffer stays:** P1 had 134168 bytes free before and after T1, T4, T6 and T7.
- **One panel client:** 5232 bytes more (calculated): socket 528, receive buffer 288, send buffer 4416. The IP stack rounds the send buffer up from 4096 to 4380 bytes (3 × MSS).
- **Measured cost of the panel:** 2176 bytes. On the same board, over the USB console and before the first TCP client, master eb03eca2 has 148688 bytes free (14 s after the boot) and P2 has 146512 bytes (8 s after the boot).
- **For the heap diagram:** use 146512 bytes at the boot.

### 7.10 P2: live screen, view only (2026-12-27, build cd25fcb9, not committed)

**What P2 adds:** the boxes STATE, MEASURED, INTERLOCKS and WARNINGS with live values, the page with all names (key `I`, Esc goes back), and a message for each new interlock. The state controls and the setpoint entry come with P3.

**Points that the mock did not show**
- **Output:** this line shows the loop state that CM7 reports, not the state that the machine asked for. If they do not agree, the line is red.
- **ADC stopped:** the title of the box becomes "MEASURED: OLD, THE ADC STOPPED", because the registers keep the last values.
- **Limits:** a limit that cannot trip shows "off" (the mask disables it, or it is 0). The page with all names shows "DISABLED".
- **No valid value:** the screen shows "---".

**Cost against P1:** flash 3.0 KB, static RAM 0. No new warning.

**Tests on the PC** (`logs/p2_host.txt`): T5 with `--control` (all shapes, soft interlock, Reset), T1, 40 s of random bytes and the 8 cases of TP8 pass. A new setpoint is on the screen after 151 ms (median), 252 ms (longest).

**Tests on a board with the ANA board**, supply and load connected, machine in OFF, view only (`logs/p2_board.txt`):

| Test | Result |
|---|---|
| T5, 20 pictures against the registers | pass: 5 of 5 values in all pictures, the limits, the state, the names. A new picture each 251 ms (longest 251 ms). |
| T1, keys | pass (`panel_test.py keys`) |
| T1, PuTTY 0.85 | the keys pass; **the frames show letters** |
| T6, cable pull of about 19 s with an open view-only session | pass: the board freed the session while the cable was out. A new session worked 0.1 s after the board answered. No restart, and the free heap was the same (138192 bytes). |
| Stack of `[A] Panel` | 223 of 384 words free (58 %) |

**Finding: the frames in PuTTY.** In its default UTF-8 mode, PuTTY ignores the line set of the terminal (`ESC ( 0`). A test page with three forms confirms it (`logs/p2_putty_lines.png`): the line set gives letters; UTF-8 line characters and plain characters are correct. With `telnet` and `nc` in a UTF-8 terminal (Alacritty), all three forms are correct (`logs/p2_telnet_nc_lines.png`).

**Fix (user decision, 2026-12-27):** the panel sends UTF-8 line characters, build 63b8a7a5. A terminal that is not set to UTF-8 shows wrong signs.

| Check of the fix | Before | After |
|---|---|---|
| Frames in PuTTY 0.85, default settings | letters (board, cd25fcb9) | correct (the real panel code on the PC, `logs/p2_putty_utf8.png`) |
| First picture | 2.2 KB (estimate) | 3362 bytes, in a send buffer of 4380 bytes |
| T1, T4 (40 s), T5, TP8 on the PC | pass | pass |

**Limit of the T5 script:** one run on the PC failed (1 of 20 DC link pictures), because the script used the noise of only 8 reads. It uses the noise of the complete run now: 5 of 5 runs pass. An exact check with a ramp shows that a new value is at most 30 ms old on the screen, so the panel was correct.

**End of the slot:** master eb03eca2 is back and verified, the machine is in OFF, and the 125 parameters and the 19 crash records are the same.

**Note on the current:** `I_PS_ADC_CH` is 0 on this board, which is the DC link channel. So `I_PS_MEAS`, and the panel, show 4.796 A with the output off. Master shows the same value (interlock_review, "Current channel").

**Not tested on a board:** the names of active interlocks and warnings, the message for a new interlock, and the time from a register write to the screen. They need a state command or a write, which was not permitted on this board. They pass on the PC. The board tests of P3a passed for them, except for the name of an active warning (section 7.11).

### 7.11 P3a: control and state commands (2026-12-27, build e4dbab1c, not committed)

**What P3a adds**
- **The five controls:** OFF, STANDBY, ON, Reset and Soft interlock. The panel sends them as system commands, so the rules and the control check are the same as for the datastream.
- **Refusals (TP11):** `machine_refusal()` in `machine.c` gives the reason from the same rule table. The state rules did not change. The button shows `( name )` when the command is refused now, and `[ name ]` when it is permitted.
- **ON dialog (TP6):** it shows the reference, the DC link and its minimum. The default is "No".
- **Result:** the reply of a command means only "accepted". The panel shows "done" when the state shows it. If the state does not change in 1 s, the panel tells it.

**Points that the mock did not show**
- The ON dialog closes by itself when ON is no longer permitted, or when another interface takes the control.
- After that, the panel drops all keys for 1 s. A dialog accepts keys only after the terminal received it.
- The panel does not send ON from the main screen, also not to get the refusal. This is a precaution: a test with 1220 times Enter and a DC link that comes and goes found no ON without the dialog, before and after this change.
- The Soft interlock can be disabled in `INTERLOCKS_MASK`. The panel then shows "Soft interlock NOT SET".

**Cost against P2:** flash 3.2 KB, static RAM 16 bytes. No new warning.

**Tests on the PC** (`logs/p3a_host.txt`). The harness runs the real `control_panel.c`, `machine.c`, `tcp_server.c` and `interlock_text.c`, with a simulated Supervisor.

| Test | Result |
|---|---|
| T2, 5 controls in 4 states, without and with the control | pass: 20 of 20 cases agree with the system command, and each refusal shows its reason |
| T2, reasons and damaged cases (`host/panel_host_t2.py`) | pass: each reason except "another condition", which no present rule gives |
| T4, random bytes with the control, 4 runs of 150 s | pass: 312 times Enter, 55 ON dialogs, 72 state changes (24 to ON), 0 without the complete key sequence; no session ended |
| T1, T5, TP8 again | pass |

**Finding: a late answer to a closed dialog.** The ON dialog closed because the DC link went low. The keys Right and Enter for "Yes" then selected Reset, and it cleared the active warning.

| Check | Before | After |
|---|---|---|
| Right and Enter after the dialog closed | Reset done, WARNINGS 0x100 → 0 | no command, WARNINGS stays 0x100 |

**The T4 script checks the states now.** Before, it checked only that the session and the keys stay good. Now it reads the focus on the screen before each Enter, and the machine state after it. With a planted fault (ON without its dialog) it fails: 11 wrong state changes in 2 runs.

**Tests on a board with the ANA board** (`logs/p3a_board.txt`): setpoint 2.000 V, supply limit 5 A, devices connected. The user permitted the outputs ON, also for T4.

| Test | Result |
|---|---|
| T1, keys, and the UTF-8 frames in PuTTY 0.85 | pass (`logs/p3a_putty_board.png`) |
| T5 with register writes, Reset and soft interlock | pass. A new setpoint is on the screen after 143 ms (median), 251 ms (longest) |
| T2, 5 controls in 4 states, without and with the control | pass: 20 of 20 cases, the output was ON 14 times |
| T4, 10 minutes of random keys | pass: 13651 bytes, 300 times Enter, 72 state changes (21 to ON), 0 without the complete key sequence, no session ended |
| Output voltage in ON, after the first second | 1.999 to 2.001 V in T2 and T4 |
| Stack of `[A] Panel` | 199 of 384 words free (52 %) |
| Free heap | 138192 bytes without a TCP client, 133248 with one panel client; the same before and after T4 |
| Crash records | 19 before and after |

**Independent stop:** `watch.py` (moved to `Documents_Tools/test_scripts/` with control_release) read the output over the UDP datastream in each test with ON. It was not necessary to stop. The TCP datastream permits only one client.

**Script error:** the first T5 run stopped at the Reset. The datastream gives 0 for an accepted system command, and the script and the PC harness used 1. Both use 0 now, and T2 on the PC passes again.

**End of the slot:** master eb03eca2 is back and verified. The state is OFF, and the parameters, the setpoint and the crash records are the same.

**Not tested on a board:** the name of an active warning, because no warning was active. It passes on the PC.

### 7.12 Stack of `[A] Machine`: 25 of 96 words free (2026-12-27)

**Cause: the FPU context, not the panel.** The first STANDBY → ON after a boot calls `supervisor_dc_link_ok()` in the Machine task. It compares two floats. From then, each context switch also saves the FPU registers of this task: 18 + 16 = 34 words. This path came with interlock_review (903b73b), so master has it too.

| Evidence | Result |
|---|---|
| Words used, master after N5 (interlock_review) and P3a after T4 | 37 → 71, a difference of exactly 34 |
| Compiled code of the Machine task and its rule functions, master source against P3a | the same (6 functions compared) |
| `machine_refusal()` | runs in the panel task, not in the Machine task |
| FPU instructions in the call tree of the Machine task | only in `supervisor_dc_link_ok()` and its comparison |
| Number of state changes | not a cause: no function of the task calls itself, and the depth is fixed |

The value of master (59 free) shows that its measurement had no STANDBY → ON after the boot. `stackrun.py` and N5 do not do this step. This is a conclusion, not a record in the logs.

**Worst case (calculated):** 74 words used: 22 for the calls, 51 for the context and 1 for the alignment. That leaves 22 of 96 words (23 %), below the 25 % limit.

**Size by the TS1/TS2 rule:** 71 measured + 32 = 103, or 74 calculated + 32 = 106. Both give **128 words**: 57 words free (45 %) with the measured use. It costs 128 bytes of the heap. **The user agreed on 2026-12-27.** `MACHINE_TASK_STACK_SIZE` is 128 now, and the heap diagram has the calculated values.

**Open, for the next rig slot:** on master and on this build, read `task-stats` after a boot, after OFF → STANDBY → OFF, and after the first ON. Expected after the first ON: 25 of 96 words free on master, and 57 of 128 on this build. `stackrun.py` needs this step too, with the user's permission for ON.
- **All tasks:** in the same sequence, read the values of all tasks and record which ones grew by 34 words. This gives data for misc_issues M3 (`[DS] TCP`). This spec does not change the stacks of `[DS] TCP` (M3) and `[A] ADC Cal` (M4).
- **One slot:** do this together with P4 (orchestrator, 2026-12-27).
- **Record:** add the finding to `misc_issues.md` as M24 after the rebase, because M22 and M23 are only on master now. Say in the commit text that master is affected too.

### 7.13 P3b: setpoint field (2026-12-27, build f0cb56c8, not committed, PC only)

**What P3b adds:** Enter on the setpoint opens the field. Up and Down change the selected digit, Left and Right select it, and a value can be typed. Only Enter writes, with `dsSetRegister()` as the other interfaces. The range is 0 to `V_PS_INTERLOCK_VAL` (TP12), and the panel reads this limit again at Enter.

**Differences from the approved mock**
- **Wrong characters:** each typed character goes into the field, and Enter refuses a text that is not a good number. The mock ignored wrong characters, so "0,5" became "05", which is 5 V.
- **No change:** Enter with no change writes nothing. So Enter two times never writes a rounded value.
- **Too long or too many decimals:** Enter refuses more than 7 characters and more than 3 decimals. The panel does not cut or round the entry.
- **Typed value out of the range:** an arrow key does not move it to the limit. The panel shows the range.

**Other rules**
- A limit that is not valid (not a number, or negative) refuses the entry.
- A setpoint out of the range starts in the field at the nearest limit.
- If another interface takes the control, the field closes, and the panel drops all keys for 1 s.
- An interlock does not close the field, but its message shows.

**Cost against P3a:** flash 3.2 KB, static RAM 24 bytes. No new warning. The Machine stack uses 128 bytes more of the heap (7.12).

**Tests on the PC** (`logs/p3b_host.txt`)

| Test | Result |
|---|---|
| T3, `panel_test.py entry` | pass: 28 entries (good values, letters, empty, negative, above the limit, too long), the limits of the arrow keys, Esc after each refused entry, and the lost control |
| T3, `host/panel_host_t3.py` | pass: bad and changed limits, a setpoint out of the range, a waveform, an interlock, a small window and a lost client with the open field, and an entry in ON |
| T4 with `--entry`, 4 runs of 150 s | pass: 265 times Enter, 28 setpoint writes, 26 state changes (9 to ON), 0 without the complete key sequence |
| T4 with a planted fault (Up writes at once) | fails as it must: 3 wrong setpoint changes |
| T1, T2, T5, TP8 again | pass |

**`fuzz --control` on a board:** it does not open the setpoint field, so the setpoint stays. `--entry` permits it: random keys then write random setpoints up to the limit. Do not use `--entry` with devices connected.

**Not tested on a board:** all of P3b. The next rig slot runs T3 in OFF, and one entry in ON with the user's permission.

### 7.14 P3c: parameter sets, waveform and limits (2026-12-27, build 1b04775d, not committed, PC only)

**What P3c adds:** three pages with the keys `P`, `W` and `L`. The same key or Esc goes back.
- **Parameter sets:** the 8 sets with their names. Load and Save ask first, with the default "No". They use `PARAMS_SET` and the system commands 8 and 9. The panel shows the result only when `PARAMS_STORE_STATUS` gives it.
- **Waveform:** the shape, amplitude, offset, frequency and phase, and a control to start (with a dialog) and to stop. The writes use `dsSetRegister()`.
- **Limits:** the 8 limits with the measured value beside them. Each change asks first. The writes use `dsSetParameter()`.

**Rules that the approved mock did not have**
- **Frequency:** the highest value is one quarter of the loop rate (468.7 Hz at 1875 Hz), and never more than 1000 Hz. CM7 uses this value in place of a higher one, so the screen would show a wrong frequency.
- **Voltage limit:** while a waveform runs, the panel also refuses a limit below the top of the waveform.
- **Bad waveform values from another interface:** if no waveform runs, the panel permits each change until the two values are good. The start stays refused until then.
- **A limit that is off:** the page shows "0 = OFF" or "DISABLED" (`INTERLOCKS_MASK`). A limit with the value 0 has no place in the order check.
- **Refused Load or Save:** the panel puts `PARAMS_SET` back.
- The panel closes a dialog when its conditions change, and drops the keys for 1 s (as for ON).

**Defect of P3b, found and repaired:** when a field opened, the first message line ("... now. Nothing changes before Enter.") was empty, because `say()` copied the line onto itself. The test in `panel_host_p3c.py` failed before the repair and passes after it. This was seen on the PC only.

**Cost against P3b:** flash 9.2 KB (9376 bytes), static RAM 16 bytes. No new warning. The largest stack frame of the panel stays 120 bytes.

**Tests on the PC** (`logs/p3c_host.txt`)

| Test | Result |
|---|---|
| T10, `panel_test.py sets --save 6 --on` | pass: OFF, STANDBY, INTERLOCK and ON. Load gives the same result as command 8. Save goes into an empty set, and a second Save writes nothing. "No" and Esc change nothing |
| T11, `panel_test.py wave`, 4 states | pass: 6 shapes, 9 wrong entries, start, stop, and changes while the waveform runs |
| T12, `panel_test.py limits`, 4 states | pass: 8 good values with "No" and "Yes", 23 refused values. All parameters are as before at the end |
| `host/panel_host_p3c.py` | pass, 47 checks: errors of the flash, a damaged set, a calibration, a refused write, values that are not numbers, the lost control and a lost client in a dialog |
| T4 with `--entry --pages`, 31 runs of 75 to 85 s | 0 wrong changes. 2 runs changed nothing on the pages (the random keys released the control), and 3 runs stopped with an error of the test. Both are repaired in the test, and the 3 runs pass again |
| T4 with planted faults (a limit without its dialog, no order check) | fails as it must |
| T10 and T11 with a planted fault (Save and Start begin on "Yes") | fail as they must |
| T1, T2, T3, T4, T5, T6 and TP8 again | pass |

**On a board**
- `sets` loads the active set in OFF and INTERLOCK. `--save SET` writes the flash: use it only with the user's permission.
- `fuzz --control` does not open the three pages. `--pages` is only for the PC harness, because random keys then save sets and change limits.

**Not tested on a board:** all of P3c. The next rig slot runs it together with the tests of P3b.

### 7.15 P4: board tests of the final build (2026-12-27, build 1b04775d)

The clean build after the rebase onto master 90188ed gives the same hex, 1b04775d, with no new warning. So the board tests are valid for the final code. The board had the ANA board. Nothing was connected to the output.

**Panel tests** (`logs/p4_board_off.txt`, `logs/p4_board_on.txt`)

| Test | Result |
|---|---|
| T1 `keys`, T5 `values 20` | pass |
| T3 `entry`, OFF | pass, 49 checks |
| T3 in ON, 2.000 → 1.900 → 2.000 V | pass: the output follows, and nothing changes before Enter |
| T10 `sets`, OFF, STANDBY and INTERLOCK | pass |
| T10 Save into a stored set (set 8, permitted by the user), 2 Saves through the panel | pass: a Save with one changed word, a Load that proves it, then a Save of the old values. All 132 words of set 8 and of set 1 are as before |
| T11 `wave`, OFF, STANDBY and INTERLOCK | pass |
| T11 in ON, 2.5 Hz, 1.0 to 2.0 V, 64 s | pass: 0.999 to 2.004 V measured |
| T12 `limits`, OFF, STANDBY and INTERLOCK | pass, 101 checks. Not done in ON on the board, because no limit must rise in ON (it passes in ON on the PC) |
| T9 | the user accepts the look and the operation |

- **First run of T12:** 3 checks failed. The current limit of the board was 8.5 A, and the test typed 8.40 A. The panel permits 0.1 to 8.0 A, so it refused the value correctly. The test now starts at 8.0 A or less, and it passes.
- **Watchdog in ON** (`watch.py`): 0 stops.
- **Lost records:** the host computer and the board restarted at 14:03, and the output of the first run and of the Save test was lost. The other tests ran again. The Save test did not, so that the flash is not written again.

**`nc` needs `stty raw -echo` first.** With plain `nc`, the picture is correct but the keys do not work: the terminal keeps each line until Enter and shows the arrow keys as text. The firmware cannot change the mode of the terminal without telnet. `stty raw -echo; nc IP 2030; stty sane` works (checked on the board again). The datasheet tells this.

**T8, REGRESSION N5 with an open panel** (30 minutes, `logs/p4_n5.txt`)

| Item | Result |
|---|---|
| TCP and UDP errors | 0 |
| Ping | 0 of 350138 lost |
| Panel session | open for the full time, 89 page changes, longest gap between two parts of the picture 0.3 s |
| Minimum free heap | 113128 bytes (55 %) |
| Free heap with no client | 138064 bytes |

**Stacks** (`logs/p4_stack_master.csv`, `logs/p4_stack_panel.csv`): each task has at least 25 % free. Lowest value of the panel: 183 of 384 words (48 %). The tests of 2026-12-29 gave a lower value: 118 of 384 (section 7.15, fourth slot).

**The first ON after a boot, minimum free words** (the finding of section 7.12, confirmed)

| Task | Master: boot → STANDBY → ON | This build: boot → STANDBY → ON |
|---|---|---|
| `[A] Machine` | 65 → 65 → 31 of 96 | 97 → 97 → 63 of 128 (lowest later: 57, 45 %) |
| `[DS] TCP` | 105 → 105 → 71 of 192 | 105 → 105 → 71 of 192 |
| `[DS] UDP` | 104 → 104 → 89 | 107 → 107 → 89 |
| `[A] USB CLI` | 148 → 132 → 103 | 242 → 126 → 116 |

Only `[A] Machine` and `[DS] TCP` grew by exactly 34 words. For `[DS] TCP`, the requests are the cause and not the state ON: in the second slot, step T1 with no ON gave the same 105 → 71 (`logs/t8_stack.csv`).

**ANA board I2C errors.** `ANA_I2C_ERRORS` was 3 at the end of N5, with the warnings 8 and 12. The panel task has priority 2, the same as the ANA board task, and this increased the errors in udp_streaming (F-S2). So a flood test compared both cases, three times 2 minutes each (`logs/p4_i2c.txt`): **0 errors with no panel, 1 error with an open panel.** This does not show an effect of the panel. Master had 1 error in N5 (interlock_review 7.12). The priority stays 2.

**T8, second slot, 15:19 to 15:21 (stopped, not complete)**

| Step | Result |
|---|---|
| S1 `check_notify.py`, C3 `check_bit_names.py` (no board) | pass |
| `stackrun.py` S0, T1, T2a, T3a with an open panel, from a fresh boot (`logs/t8_stack.csv`) | pass: each stack has at least 25 % free |
| `stackrun.py` T3b | the TCP CLI answered all commands (5560 bytes). The board connection was then lost, before the stack was read |

- **Why it stopped:** at 15:21:00, USB and Ethernet of the board disappeared at the same moment. The user changed the board for another spec at that time. The two boards have the same USB serial number, so only the chip number (UID) identifies a board. The crash log of the first board (19 records before) was not read after that, so there is no proof that this build did not crash. The step T3b passed later on another board.

**T8, third slot, 2026-12-28, a board without the ANA board** (UID 002E0025 3033510B 34323437, `logs/t8_noana.txt`)

| Test | Result |
|---|---|
| S6 `mb_test.py ana` | pass, 10 of 10 checks. The old mask is back, nothing was saved |
| Panel in INTERLOCK | pass: it shows the interlocks 16 to 18, the warning "ANA board I2C" and "OLD, THE ADC STOPPED". It refuses OFF, STANDBY and ON with the reason. After a Reset, the interlocks are set again |
| Panel in STANDBY, no ADC readings (mask bits 16 to 18 off, live) | pass: ON is refused with "there are no ADC readings". The regulator stays off |
| S1, C3 (no board), C1, C2 | pass |
| C4 `state_text.py help seq` | pass, 0 checks failed. The first run had 2 failures of the interlock time (-2.3 s and -2.1 s): the clock of the board was set 2.065 s late. With a correct clock, the times are within 0.9 s |
| `stackrun.py` S0, T1, T2a, T3a, T3b, T3c, T3h with an open panel, from a fresh boot (`logs/t8_stack_noana.csv`) | pass: each stack has at least 27.6 % free. Panel 208 of 384 words free, Machine 91 of 128, TCP CLI 146 of 352 |
| Crash log, heap | no new record. Minimum free heap 121384 bytes, 0 failures |

- T3b is the step in which the first board disappeared. It passes here, thus this step does not crash this build.
- In T3h, `SDRAM:TEST` was refused, because the ADC store has no samples to freeze on this board. T3h with `SDRAM:TEST` stays open for a board with the ANA board.
- At the end: master eb03eca2 is back and compared, and the 132 parameters are equal.

**T8, fourth slot, 2026-12-29, the board with the ANA board** (UID 00310017 3033510B 34323437, buck stage and resistive load, `logs/t8_ana.txt`). Build 1b04775d, compared before the tests. Setpoint 1.0 V, KP 0.1, KI 20, limits 6.0 V and 7.5 A. A panel session was open during S2 to S5, and a watchdog on the PC could switch OFF.

| Test | Result |
|---|---|
| S2: commands 1 to 7 and 12 to 17 over TCP, UDP, the TCP CLI and the USB console | pass: the board answers after each, no crash record |
| S3 `mt_test.py t3`, the state sequence | pass |
| S4 `mb_test.py mb4`: voltage limit below the measured value in ON | pass: interlock V_PS, the loop stops, ON is refused. The limit 6.0 V is written back and read back |
| S5 `mb_test.py mb6`, `mb3`: refused commands in ON | pass |
| Watchdog | 10 times ON, 10 s, `V_PS_MEAS` 1.000 V, 0 stops |
| `stackrun.py` T3h with `SDRAM:TEST` | pass, 0 mismatches. Lowest values after S2 to S5: Panel 191 of 384 words free, Machine 57 of 128, `[DS] TCP` 71 of 192 (`logs/t8_stack_ana.csv`) |
| Cable pull, OFF, a panel session in control | pass: the board answers again after 21.6 s, the control is free, no warning |
| Cable pull, ON at 1.0 V, a panel session in control | pass: the machine stays ON at 1.000 V (35 reads over USB). Warning 18 comes 4.4 s after the loss. The next session shows the message and is view only. OFF works, and the Reset clears the warning |
| Crash log | 0 records |

- `I_PS_MEAS` shows about 4.76 A, also with the output off: the current measurement is not connected (user, 2026-12-29). Ignore its value on this board.
- `stackrun.py` T3d, T3e and T3g are left out: T10 covers the Save, and this spec does not change the calibration or the firmware download. They ran on master on 2026-12-27.
- The board of the tests of 2026-12-27 is out of use because of its RTC fault. Its crash log is item M27 of `misc_issues`.

**ANA board I2C data with an open panel: the panel has no effect.** 2-minute floods (`netstress.py`), in turn without and with an open panel, output off. Errors in `ANA_I2C_ERRORS`:

| Rounds | No panel | Open panel |
|---|---|---|
| 2026-12-27, 3 pairs (section 7.15, P4) | 0 | 1 |
| 2026-12-29, 2 pairs | 0 | 2 |
| 2026-12-29, 5 more pairs | 8 | 5 |
| **All 10 pairs** | **8, in 3 rounds** | **8, in 5 rounds** |

The errors come from the network load. The first 5 pairs alone (0 and 3 errors) gave a wrong impression. The I2C status was good after each round, with 0 recoveries. The priority of the panel task stays 2. The errors with no panel are for `misc_issues` M6: up to 4 in 2 minutes, with the warnings 8 and 12.

**Stacks at the end** (`logs/t8_stack_ana_end.csv`): the panel has 118 of 384 words free (30.7 %), the new worst case. It was 191 after S2 to S5, so the cable pulls or the floods cause it. The lowest task is the IP-task with 57 of 224 (25.4 %), the same as in N5. The heap diagram has the new value.

**End state:** OFF, 0 interlocks, 0 warnings after a Reset (0x1100 before it, from the I2C errors), all 132 parameters equal to the start, the flash equal to 1b04775d, 0 crash records. Minimum free heap 113120 bytes, 0 network buffer failures. Nothing was saved.

**No test remains.**
