# Spec: write control for one client, identified by its address

**Status:** draft 2026-12-28 (user decision of the same day, the answer to CR6 of [control_release](../Done/control_release/control_release.md)). The decisions CC1–CC10 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**Start this spec after `control_release` is in master.** It uses the release function of that spec, and it changes the same files of the datastream library.

## 1. Problem

The user asked for control and release in datastream that use the IP address or the MAC address of the client.

Facts from the code (master d3cd2de, library 42e4912), not tested on a board:

- **F1: the library knows only tasks.** `dsCheckTaskWritePermission()` (`src/datastream.c:407`) compares the task that runs with `controllingTask`. It does not know which client sent the request.
- **F2: all UDP clients have the control together.** One task serves all UDP clients (`src/dsUDP.c`). After one of them takes the control, each UDP client can write.
- **F3: the address is available, but it is not used.** `dsUDP.c` gets the IP address and the port of each datagram, but it calls `dsProcessPacket()` without them.
- **F4: a lost UDP client is not detected.** UDP has no connection and no disconnect.
- **F5: nobody can see which client has the control.** `CONTROL_INTERFACE` shows only the type, for example "UDP". A second DSHub on UDP can thus show "in control" although a different client took it.
- **F6: TCP has one client at a time** on each port. The connection identifies this client. `control_release` frees the control when it leaves or is lost.

Limits of an address as the identity:

- **F7: an IP address does not separate two programs on one computer.** The port does. But the port usually changes when a program opens a new socket.
- **F8: a MAC address identifies a client only on the same network segment.** Behind a router, the board sees the MAC address of the router. Datastream gets only the IP address and the port. The network stack has the MAC address in its ARP table.
- **F9: an address is not a protection against an attack.** A computer can use the IP address or the MAC address of a different computer. This spec prevents mistakes between operators. It is not an access security.
- **Goal:** the control always belongs to one known client, also on UDP. Each operator can see who has it.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | A UDP client cannot use the control of another UDP client (R9 of `control_release`). |
| R2 | Who can release the control is a decision (CC10). The rules of `control_release` for a take from another interface stay. |
| R3 | The control of a lost UDP client ends in a known time (CC3). |
| R4 | The operator can read the identity of the client in control on each interface (CC6). |
| R5 | A client can find out if it has the control itself, not only its interface type. |
| R6 | The identity and the owner change together. Two tasks cannot see a mixed state. |
| R7 | One client at a time works as before. An old client that does not know the new function gets a clear error, not a wrong write. |
| R8 | The library still builds and works for ESP32 and STM32, also in a project that replaces `dsCheckTaskWritePermission()` (a weak function). The behaviour for other projects is a decision (CC7). |
| R9 | The change does not make a UDP read slower by more than 5 %. |
| R10 | A change of the owner does not change the machine state, except as CR5 of `control_release` decides for a lost client. |

## 3. Decisions (open: the spec session presents them with its plan)

| ID | Subject | Options |
|---|---|---|
| CC1 | What identifies a UDP client | (a) **IP address and port** (proposed: it separates two programs on one computer, F7). (b) IP address only: a program that opens a new socket keeps the control, but all programs of this computer share it. (c) MAC address: only on the same network segment (F8). (d) IP address and MAC address together: it finds a second computer with the same IP address, but it needs the ARP table. |
| CC2 | Which interfaces | (a) **UDP uses the identity; TCP keeps its connection, and its address is only shown** (proposed, F6). (b) The same identity rule for TCP and UDP: a client can then change between TCP and UDP and keep the control (only with CC1 (b) or (c)). |
| CC3 | End of the control of a lost UDP client | (a) **A time with no request from the owner, for example 10 s** (proposed; each request of the owner counts, also a read). (b) No limit: only a release or a take ends it. CAUTION: a client that writes seldom must then send a request in this time, or take the control again. |
| CC4 | Lost UDP client in ON | (a) **The same rule as CR5 of `control_release`: the machine stays ON, and warning 18 stays until the Reset** (proposed: one rule for all interfaces). (b) A different rule for UDP. The user decides; safety. |
| CC5 | A list of permitted clients | (a) **No list** (proposed as the start: each client can take the control, as today). (b) A parameter with the IP addresses that can take the control. It changes the stored layout, and a wrong entry can lock out the operator. (c) The same with MAC addresses. |
| CC6 | How the owner is shown | (a) **A new read-only system register with the IP address, and one with the port** (proposed: old register numbers do not move if they go at the end). (b) Only on the consoles and the panel. (c) Also the MAC address. |
| CC7 | Other projects (ESP32) | (a) **An option of the library, off by default; SCE-CC sets it on** (proposed). (b) On for all projects. |
| CC8 | The error for a client without the control | (a) **The present error "Not in Control" (−6)** (proposed: DSHub knows it). (b) A new error "another client has the control". |
| CC9 | How the library gives the identity to the write check | (a) **The server task stores the client of the present request before `dsProcessPacket()`, and the check compares it** (proposed: the public functions do not change). (b) A new parameter in the functions: clear, but it breaks other projects. |
| CC10 | A release from a UDP client that does not have the control | (a) **Permitted, the same as CR3 of `control_release`: each registered interface can release the control** (proposed: one rule for all). (b) Refused for UDP clients. Note: a release is type 5 with the value 0 (CR1), so an old client that sends 0 to take the control releases it. |

## 4. Tests

The outputs stay off, except in T6. For T6, the user confirms the connections before.

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | UDP client A takes the control; client B on the same computer writes without a request (T12 of `control_release`) | the write of B is accepted | refused with the error of CC8; A can still write |
| T2 | T1 with two computers, or with two IP addresses on one computer | the write of B is accepted | refused |
| T3 | Client B sends a release while A has the control | — | as CC10; the shown owner is correct after it |
| T4 | Client A takes the control and stops all requests; client A only reads | the control stays for ever | it ends in the time of CC3; with reads only, it stays |
| T5 | Client A closes its socket and opens a new one, then writes | the write is accepted | as CC1; the result is in the documents |
| T6 | T4 in ON | the machine stays in ON, with no sign | as CC4; the output voltage does not change, if CC4 does not stop it |
| T7 | Two UDP clients, one TCP client and one console take, write and release in a loop for 10 minutes | a client without the control can write | only the owner can write; the shown identity is always the true owner |
| T8 | Read the owner on each interface after each change | only the type is shown | the correct address, or "nobody" |
| T9 | Two DSHub programs over UDP, not changed | both show "in control", and both can write | the second one gets the error; the behaviour is in the documents |
| T10 | Rate of single UDP reads, before and after | — | R9 |
| T11 | A host test of the library, and the builds for ESP32 and STM32 with the option on and off | — | pass, no new warnings; with the option off, the behaviour is the same as before |
| T12 | REGRESSION: Base, "Network", "Console and CLI"; the stack of `[DS] UDP` | — | pass; at least 25 % free (55 of 192 words, 29 %, from the plan of `control_release`: measure it again) |

No test needs the ANA board, except T6 (ON).

## 5. Targets

- [ ] **C0 – Confirm and plan. No code change.** Check the facts after the merge of `control_release`. Run T1, T3, T4 and T9 on master. Present the plan and CC1–CC10 to the user.
- [ ] **C1 – Library:** the identity of the client, the write check, the release, the time limit, the option, the documents and the version. *Accept:* T1, T2, T3, T4, T5, T10, T11.
- [ ] **C2 – Firmware:** the option on, the owner on the consoles and the panel, CC4. *Accept:* T6, T7, T8.
- [ ] **C3 – Clients:** the shared scripts. For DSHub, write a prompt for its own repository; do not change it here. *Accept:* T9.
- [ ] **C4 – Records:** tracker, `FEATURES.md`, the datasheet (control rules, registers), `REGRESSION.md`, the DSHub profile builder if a register is new. *Accept:* T12.

## 6. Files

- **Library (submodule, its own branch and commit):** `src/datastream.c`, `src/dsUDP.c`, `src/dsTCP.c` (CC2, CC6), `include/datastream.h`, `include/ds_default_config.h`, `include/ds_system_register_names.h` (CC6), the documents, its tests.
- **Firmware:** `CM4/application/header/ds_app_config.h`, `CM4/application/source/application_commands.c`, `control_panel.c`, `parameters.c` (only CC5 (b) or (c)), `Documents_Tools/scripts/dsreg.py`, `Documents_Tools/test_scripts/`.
- **Not permitted without a new decision:** the state rules in `machine.c`, the DSHub repository.

**Other specs**
- `control_release` (done): it makes the release, the automatic release for TCP and the rule for a lost client (CR5). UDP stays shared there.
- `udp_multi_request` (draft): it also changes `dsUDP.c`. All records of one datagram have the same client.
- `network_identity` (draft): the identity of the board. This spec is about the identity of the client.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
