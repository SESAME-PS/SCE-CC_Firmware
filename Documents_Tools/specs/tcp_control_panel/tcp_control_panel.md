# Spec: control panel in a text terminal over TCP (arrow keys and entry fields)

**Status:** draft 2026-12-26. No target has started. The decisions TP1–TP10 are open.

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

## 3. Decisions (open: the spec session presents them with its plan and the mocks)

| ID | Subject | Options |
|---|---|---|
| TP1 | Where the panel runs | (a) **In the firmware: the CM4 draws the screen** (proposed: the PC needs only a terminal). (b) A PC program in the terminal that uses datastream (no firmware change, but a program to install). (c) Both, one after the other. |
| TP2 | Port (for TP1 a) | (a) **A new port with its own task, for example 2030** (proposed: the TCP CLI and its scripts do not change). (b) A command on port 2008 that changes the session to the panel. |
| TP3 | Terminal programs | (a) **`telnet` on Linux and PuTTY; the server sets the key mode with the telnet options** (proposed). (b) Also raw clients such as `nc`, with a manual terminal set-up. |
| TP4 | Scope of the controls | (a) **The list of R4** (proposed for the first version). (b) Also select and load a parameter set. (c) Also the waveform generator. (d) Also Save and the limits. |
| TP5 | How the panel gets the control | (a) **It opens as view only; one control on the screen asks for the control** (proposed: a connection alone changes nothing). (b) It takes the control when it opens. |
| TP6 | Confirmation of ON | (a) **A dialog that shows the setpoint and the DC link; the default answer is "No"** (proposed). (b) No dialog. |
| TP7 | Setpoint entry | (a) **Type the value, then Enter** (proposed). (b) Also change it in steps with the arrow keys while the machine is ON. |
| TP8 | The session of the panel ends or is lost in ON | The same decision as `network_identity` NI6: (a) free the control only, the machine keeps its state; (b) free the control and set a warning; (c) go to STANDBY or OFF after a time. The spec session presents the risk of each one. |
| TP9 | A key for a fast OFF | (a) **One key sends OFF from each screen, with no confirmation, when the panel has the control** (proposed). (b) The key also takes the control if necessary. (c) No special key. |
| TP10 | Layout and look | The session shows the mocks. It proposes the number of screens, the minimum terminal size (for example 80 × 24), the colours, line characters or plain ASCII, and the refresh rate. |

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

T2, T4 and T6 switch the outputs on: nothing must be connected, and the user confirms this before.

## 5. Targets

- [ ] **P0 – Explore, mocks and plan. No firmware change.** Check the facts and run T1. Compare the options of TP1 with their cost (flash, RAM, heap, stack, CPU time, work). Make mocks of each screen: normal operation, value entry, confirmation, a refused action, an active interlock, view only, and a lost connection. Present the mocks, the plan and TP1–TP10 to the user. *Accept:* the user approves the mocks, the decisions and the plan. The approved mocks are in this folder.
- [ ] **P1 – Connection and keys:** the server or program, the key input, the session start and end. *Accept:* T1, T6, T7.
- [ ] **P2 – Live screen, view only.** *Accept:* T5.
- [ ] **P3 – Controls and entry fields.** *Accept:* T2, T3, T4.
- [ ] **P4 – Regression and records:** tracker, `FEATURES.md`, the datasheet (port, keys, screens, procedure), `REGRESSION.md`, the heap diagram and the memory map, the names of the control types in the DSHub profile builder if they are shown there. *Accept:* T8, T9.

The session can change P1 to P4 in its plan.

## 6. Files

- **P0:** only this folder (the spec, the mocks, `logs/`).
- **Later, for TP1 (a):** a new CM4 source and header for the panel (add it to the generated makefiles in `CM4/Release_Combined` and tell the orchestrator), `Common/header/application_config.h`, the start of the task, `interlock_text.c/.h` for single names, a shared test script in `Documents_Tools/test_scripts/`, the records of P4.
- **Not permitted without a new decision:** the datastream submodule, `TCPConsole.c` (except for TP2 b), the state rules in `machine.c`, and the `.ioc`.

**Other specs**
- `ps_commands`: named commands for the same states and setpoint. Both must use the same functions. The second one to start uses the work of the first one.
- `power_stage_protection` (PP4–PP6): the setpoint limit in the firmware. Until it is in master, the panel must not be the only protection against a high setpoint, and the plan must say how it handles this.
- `network_identity` (NI6): the control of a lost client, the same question as TP8.
- `usb_console` (F-H): the panel must not call the shared command interpreter before its lock exists.

## 7. Results

(The spec session writes the exploration, the approved mocks, the before/after results, the findings and the open items here.)
