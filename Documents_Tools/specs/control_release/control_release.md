# Spec: owner and release of the write control

**Status:** draft 2026-12-27 (user request of the same day). The decisions CR1–CR7 and CR9 are open. No target has started. The write control part of [network_identity](../network_identity/network_identity.md) is in this spec now (user, 2026-12-28).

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
| R2 | Only the owner can release it. A release from another interface changes nothing and gets an error (CR3 can change this). |
| R3 | The release and the take are safe when two tasks do them at the same time. The two parts of F2 always agree. |
| R4 | The release does not change the machine state, a setpoint or a parameter. |
| R5 | Each interface has it: datastream TCP and UDP, the TCP CLI, the USB console and the control panel. |
| R6 | Old clients work as before. A new client that sends a release to an old firmware gets an error and does **not** take the control. |
| R7 | The library still builds and works for ESP32 and STM32, also in a project that replaces `dsCheckTaskWritePermission()` (a weak function). |
| R8 | A request from a task that is not registered changes nothing (F4). |
| R9 | A UDP client cannot use the control of another UDP client (CR6). |
| R10 | The reaction of the machine to a lost controlling client is a recorded decision of the user (CR5). |

## 3. Decisions (open: the spec session presents them with its plan)

| ID | Subject | Options |
|---|---|---|
| CR1 | The datastream request | (a) **A new request type, 8** (proposed: an old firmware refuses it with an input type error). (b) A value in type 5, for example 1 = release. CAUTION: an old firmware ignores the value and **takes** the control. |
| CR2 | The console command | (a) **`CONTROL:RELEASE`; `CONTROL` stays the same** (proposed). (b) `CONTROL` with a parameter. |
| CR3 | Release of the control of another interface | (a) **No** (proposed: each interface can already take the control, so it is not necessary). (b) Yes, with a separate command. |
| CR4 | Automatic release when a TCP client leaves or is lost | (a) **Yes, for datastream TCP and the TCP CLI** (proposed: it removes F3). (b) An option of the library, off for other projects. (c) No, only by request. CAUTION: a client that connects again must then take the control again. Check DSHub and the scripts first. |
| CR5 | Client lost or control released in ON | (a) **The machine keeps its state** (proposed: the same as TP8 of `tcp_control_panel`). (b) Also set a warning. (c) Go to STANDBY or OFF after a time. The user decides; safety. It is one decision for all interfaces. |
| CR6 | Control on UDP | (a) **The control belongs to one address and port, with a time limit with no request** (recommended in `network_identity`; it removes F6). (b) UDP can never take the control. (c) As today, with a release by request only, recorded in the datasheet (the earlier proposal of this spec; F6 stays, so R9 is then not met). The library also runs on ESP32: the change must be optional there. |
| CR7 | A release when nobody has the control | (a) **OK, nothing changes** (proposed). (b) An error. |
| CR8 | Division of the work with `network_identity` | **Decided by the user on 2026-12-28: (b) this spec does all of it.** |
| CR9 | Datastream reply for a lost control | (a) **The present error "Not in Control" (−6)** (recommended: DSHub knows it). (b) A new code. |

## 4. Tests

The outputs stay off, except in T7. For T7, the user confirms the connections before.

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | Take the control, send a release, then write a register, a parameter and a system command; on each interface | no release exists | the release is OK, `CONTROL_INTERFACE` is 0, each write is refused with −6; after a new take, the write works |
| T2 | Interface A has the control; interface B sends a release | — | an error; A can still write |
| T3 | Two interfaces take and release in a loop for 10 minutes, a third one reads `CONTROL_INTERFACE` and tries to write | — | a write works only for the owner; the register never shows a wrong owner |
| T4 | TCP client A takes the control and leaves (close, reset, cable pull); client B writes without a request | the write of B is accepted | as CR4: refused with −6, accepted after a take |
| T5 | A task that is not registered calls the take function (host test or test build) | it returns an error, but it can write | it cannot write, and the former owner keeps the control |
| T6 | A new client sends the release to the old firmware (master before this spec) | — | an error reply; the client does not get the control |
| T7 | Release, and loss of the client, in ON | — | as CR5; the output voltage does not change |
| T8 | DSHub and the shared scripts, not changed, with the new firmware: connect, take, write, disconnect, connect again | — | they work, or the change of CR4 is recorded in the documents |
| T9 | The control panel: release key, end and loss of a session, its test script | — | pass, with the work-around removed |
| T10 | The library tests, and a build for ESP32 | — | pass, no new warnings |
| T11 | REGRESSION: Base, "Network", "Console and CLI", "Machine states"; the stacks of the changed tasks | — | pass; each stack has at least 25 % free |
| T12 | T4 with two UDP clients: A takes the control, B writes without a request | the write of B is accepted | as CR6 |
| T13 | The USB console, the TCP CLI and the panel take and give the control while clients come and go | — | `CONTROL_INTERFACE` always shows the true owner |

## 5. Targets

- [ ] **C0 – Confirm and plan. No code change.** Check the facts. Run T4, T7 and T12 on master, and T5 as a host test. Find each client that keeps the control over a new connection. Present the plan and CR1–CR7 and CR9 to the user.
- [ ] **C1 – Library:** the release function, the request type, the correction of F4, the automatic release (CR4), the documents and the version of the library. *Accept:* T2, T3, T5, T10, T12.
- [ ] **C2 – Firmware:** the console command, the TCP CLI, the control panel without its work-around. *Accept:* T1, T4, T7, T9, T13.
- [ ] **C3 – Clients:** `dsreg.py` and the other shared scripts. For DSHub, write a prompt for its own repository; do not change it here. *Accept:* T6, T8.
- [ ] **C4 – Records:** tracker, `FEATURES.md`, the datasheet (commands, control rules), `REGRESSION.md`. *Accept:* T11.

## 6. Files

- **Library (submodule, its own branch and commit):** `src/datastream.c`, `include/datastream.h`, `src/dsTCP.c` (CR4), `src/dsUDP.c` (CR6), `README.md`, `USER_INTEGRATION_GUIDE.md`, `CHANGELOG.md`, its tests.
- **Firmware:** `CM4/application/source/application_commands.c`, `TCPConsole.c` (CR4), `control_panel.c`, `Documents_Tools/scripts/`, `Documents_Tools/test_scripts/`.
- **Not permitted without a new decision:** the state rules in `machine.c`, the DSHub repository.

**Other specs:** `tcp_control_panel` (its work-around, TP8), `ps_commands` (named commands need the control), `usb_console` (F-H: the consoles share one command interpreter with no lock).

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
