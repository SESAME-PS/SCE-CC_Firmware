# Spec: the best port numbers for all network services

**Status:** draft 2026-12-28 (user request of the same day). The decisions NP1–NP8 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

This is first an investigation. The result can be "keep the present numbers". **Start it after `control_release` is in master**, because both change many shared scripts.

## 1. Problem

The port numbers came one after the other, with no written rule. The user asked for an investigation of the best numbers for the whole application.

### Ports now

Facts from the code (master a2aca3a), not tested on a board. The column "Registered name" comes from the IANA list of 2026-06-17 (package `iana-etc`).

| Port | Service | Defined in | Registered name of this number |
|---|---|---|---|
| TCP 2008 | Text console (TCP CLI) | `application_config.h` | conf |
| TCP 2009 | Datastream | `ds_app_config.h` | news |
| UDP 2011 | Datastream and discovery | `ds_app_config.h` | servserv |
| TCP 2011 | Log dump | `application_config.h` | raid-cc |
| UDP 2012 | Data stream | `ds_app_config.h` | raid-ac |
| TCP 2020 | Debug log | `application_config.h` | xinupageserver |
| TCP 2025 | Firmware update | `application_config.h` | ellpack |
| TCP 2030 | Control panel | `application_config.h` | device2 |
| UDP 2007, TCP 2013 | UDP console, console of the library: both not built | `application_config.h`, library | raid-am, raid-cd |
| UDP 2402, 2403 | UDP log of the network stack: C0 finds out if it is active | `FreeRTOSIPConfig.h` | taskmaster2000 |
| UDP 5355 | LLMNR (board name), a standard number | network stack | llmnr |

### Findings

- **F1: all numbers have a registered name of a different service.** They are in the range 1024–49151 (user ports), where IANA registers numbers. No port of the board belongs to this product. A network tool or a firewall can thus show a wrong name.
- **F2: one number has two meanings.** UDP 2011 is datastream, and TCP 2011 is the log dump. This is permitted, but it is easy to confuse the two.
- **F3: there is no order.** The numbers 2008–2012, 2020, 2025 and 2030 have gaps. A firewall rule needs a list, not one range.
- **F4: the numbers are in many places.** Firmware: 3 header files. Tools: 24 files in `scripts/`, `test_scripts/` and `dshub/` contain a number as text. Also DSHub, the datasheet, `FEATURES.md` and `REGRESSION.md`.
- **F5: `Documents_Tools/Interfaces.txt` is wrong:** it gives UDP datastream as 2010 and calls 2025 "Firmware Download". It does not have 2012 and 2030.
- **F6: the discovery port is fixed in DSHub.** DSHub sends its broadcast to UDP 2011 (`crates/core/src/backend/scanner.rs`). The reply contains the TCP and UDP datastream ports. If UDP 2011 moves, an old DSHub cannot find the board.
- **F7: a client cannot ask for the other ports.** The discovery reply has no field for the stream, the consoles, the panel or the update.
- **F8: the library is shared.** Its default numbers (2009, 2011, 2012, 2013) are also in the ESP32 projects.

**Limits of the problem.** No failure from a port number is known today. The board has its own IP address, so a program on a computer that uses the same number does not disturb the board. The advantages of a change are order, clear firewall rules and no wrong names. The cost is a change of each client. NP1 decides if the change is worth it.

### Candidate numbers

- **Free block 22006–22124:** no number in it has a registered name. It is below 32768, where Linux starts its temporary ports, and below 49152, the start of the dynamic range. The rule "present number + 20000" fits in it: 22008, 22009, 22011, 22012, 22020, 22025, 22030. The old number stays visible in the new one.
- **Numbers above 49152** are for temporary ports and are never registered. They are not a good choice for a fixed service.
- **Free today is not reserved.** Only a registration at IANA reserves a number (NP7).

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | One written table is the source of all port numbers, with the rule for a new port. |
| R2 | In the final table, no TCP and UDP service share a number, unless NP4 decides this. |
| R3 | The build stops with an error if two services have the same protocol and number. |
| R4 | Each shared tool takes its ports from one place, not from its own text. |
| R5 | If a number changes, an old client gets a clear failure, never a different service on its old number. |
| R6 | DSHub finds the board before and after the change, as NP3 decides. |
| R7 | A firmware update works from the present build to the new build, and back. |
| R8 | The other projects of the library keep their numbers, unless NP6 decides differently. |
| R9 | The heap does not go below its limit in N5, if two ports are open for one service (NP5). |

## 3. Decisions (open: the spec session presents them with its plan)

| ID | Subject | Options |
|---|---|---|
| NP1 | Change the numbers | (a) **Decide after C0** (proposed: C0 shows the real advantages and the cost). (b) Keep all numbers, and do only the table, the check and the corrections (R1, R3, R4, F5). (c) Change them in all cases. |
| NP2 | New numbers, if they change | (a) **Present number + 20000** (proposed: free block, easy to remember). (b) One block with no gaps, for example 22010–22017: the shortest firewall rule. (c) Only solve F2: move the TCP log dump to a free number. |
| NP3 | Discovery | (a) **Stays on UDP 2011 as a fixed number, and the reply tells the datastream ports** (proposed: each DSHub finds the board). It needs one more socket if the datastream moves. (b) Moves with the datastream: a new DSHub searches on both numbers. |
| NP4 | Log dump on TCP 2011 | (a) **Wait for the result of `log_dump_source`** (proposed: this spec can change or remove the log dump). (b) Give it a new number now. |
| NP5 | Change-over | (a) **All at one release, with the numbers in the release notes** (proposed: simple, no more sockets). (b) Old and new numbers together for one release: each more TCP port needs a socket and heap. |
| NP6 | Defaults of the library | (a) **They stay; only SCE-CC sets its own numbers** (proposed). (b) New defaults for all projects. |
| NP7 | Registration at IANA | (a) **No** (proposed for a device in a laboratory network). (b) Register one number: the user must make the request, and it is public. |
| NP8 | Ports as parameters | (a) **No, fixed in the build** (proposed: a wrong value can lock out the operator). (b) A parameter for the first number of the block. It changes the stored layout. |

## 4. Tests

The outputs stay off in all tests. No test needs the ANA board.

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | Scan all TCP and UDP ports of the board | a port is open that no table gives, or the names are wrong | only the ports of the table are open |
| T2 | A script compares the ports in the headers, tools, datasheet, `FEATURES.md`, `REGRESSION.md` and `Interfaces.txt` | it finds differences (F5) | no difference |
| T3 | Build with the same TCP number for two services | the build passes, and one service does not open | the build stops with a clear error |
| T4 | Each service on its number: console, datastream TCP and UDP, stream, log dump, debug log, panel, update | — | all work |
| T5 | DSHub, not changed: search, connect with TCP and UDP, stream | — | as NP3; the result is in the documents |
| T6 | An old client connects to an old number | — | refused at once, or as NP5; never a different service |
| T7 | Firmware update from master to the new build, then a rollback | — | both work, with the `fw_update.py` of the new release |
| T8 | A computer with a strict firewall: one rule for the block | more than one rule is necessary | as NP2 |
| T9 | Free heap and sockets at boot and in N5 | — | R9 |
| T10 | REGRESSION: Base, "Network", "Console and CLI" | — | pass |

T1 is a scan of the test board only, never of other devices in the network.

## 5. Targets

- [ ] **C0 – Investigate. No code change.** Check the facts. Run T1, T2, T3 and T5 on master. Find out if UDP 2402/2403 is active. Check the candidate block against the newest IANA list and the list of ports that common programs use. Count the files and clients that change for each option of NP2. Present the plan and NP1–NP8 to the user.
- [ ] **C1 – One source:** the table, the check in the build, the tools with one place for the ports, `Interfaces.txt`. *Accept:* T2, T3.
- [ ] **C2 – New numbers, only if NP1 decides this:** firmware, tools, discovery. *Accept:* T4, T6, T7, T9.
- [ ] **C3 – Clients, only with C2:** a prompt for the DSHub repository; do not change it here. *Accept:* T5.
- [ ] **C4 – Records:** tracker, `FEATURES.md`, the datasheet (ports), `REGRESSION.md`, the memory map and heap diagram if sockets change. *Accept:* T8, T10.

## 6. Files

- **Firmware:** `Common/header/application_config.h`, `CM4/application/header/ds_app_config.h`, `CM4/application/header/FreeRTOSIPConfig.h` (only the log ports).
- **Library (only NP3 or NP6 (b); submodule, its own branch and commit):** `src/dsUDP.c`, `src/datastream.c`, `include/ds_default_config.h`.
- **Tools:** `Documents_Tools/scripts/`, `Documents_Tools/test_scripts/`, `Documents_Tools/dshub/sce2_profile.rs`, `Documents_Tools/Interfaces.txt`.
- **Not permitted without a new decision:** the DSHub repository, the ESP32 projects, the parameter layout.

**Other specs**
- `control_release` (active): it changes the same shared scripts. Start after it.
- `log_dump_source` (draft): the future of TCP 2011 (NP4).
- `client_control` (draft): it also needs a prompt for DSHub. One prompt for both is possible.
- `network_identity` (draft): a different address of each board. It does not change ports.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)

## 8. Sources

- IANA, Service Name and Transport Protocol Port Number Registry: <https://www.iana.org/assignments/service-names-port-numbers>
- RFC 6335, the rules of this registry: <https://datatracker.ietf.org/doc/rfc6335/>
