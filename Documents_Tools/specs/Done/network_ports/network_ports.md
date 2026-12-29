# Spec: the best port numbers for all network services

**Status:** done 2026-12-29, version 0.31 (draft 2026-12-28, user request of the same day). All tests passed.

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

## 3. Decisions

**Decided by the user, 2026-12-29:** NP1 (c) change to the new numbers. NP2 (a), with the table in section 7. NP3 (b) the UDP datastream and the discovery move together, and DSHub will be modified. NP4 (b) the log dump moves now, to TCP 22010. NP6 (b) the new numbers become the defaults of the library.
**The proposed options, which the user saw and did not change:** NP5 (a) all numbers in one release, NP7 (a) no registration, NP8 (a) no port parameters.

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

**User, 2026-12-29:** only the port numbers change, so the test on a board is the detection of each interface on its new port. It is a test of the connection, not of the quality. Thus T4 (with T6 in the same script) is the only test that remains. T5, T7, T8, T9 and T10 are not necessary.

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | Scan all TCP and UDP ports of the board | a port is open that no table gives, or the names are wrong | only the ports of the table are open |
| T2 | A script compares the ports in the headers, tools, datasheet, `FEATURES.md`, `REGRESSION.md` and `Interfaces.txt` | it finds differences (F5) | no difference |
| T3 | Build with the same TCP number for two services | the build passes, and one service does not open | the build stops with a clear error |
| T4 | `check_interfaces.py`: each interface on its number: console, datastream TCP and UDP, discovery, stream (STATUS), log dump, debug log, panel, update | — | each interface gives its own type of reply |
| T5 | *Not necessary (user, 2026-12-29).* DSHub, not changed: search, connect with TCP and UDP, stream | — | as NP3; the result is in the documents |
| T6 | The old TCP numbers (in `check_interfaces.py`) | — | refused at once |
| T7 | *Not necessary (user, 2026-12-29).* Firmware update from master to the new build, then a rollback | — | both work, with the `fw_update.py` of the new release |
| T8 | *Not necessary (user, 2026-12-29).* A computer with a strict firewall: one rule for the block | more than one rule is necessary | as NP2 |
| T9 | *Not necessary (user, 2026-12-29).* Free heap and sockets at boot and in N5 | — | R9 |
| T10 | *Not necessary (user, 2026-12-29).* REGRESSION: Base, "Network", "Console and CLI" | — | pass |

T1 is a scan of the test board only, never of other devices in the network.

## 5. Targets

- [x] *(2026-12-29)* **C0 – Investigate. No code change.** Check the facts. Run T1, T2 and T3 on master. Find out if UDP 2402/2403 is active. Check the candidate block against the newest IANA list and the list of ports that common programs use. Count the files and clients that change for each option of NP2. Present the plan and NP1–NP8 to the user.
- [x] *(2026-12-29)* **C1 – One source:** the table, the check in the build, the tools with one place for the ports, `Interfaces.txt`. *Accept:* T2, T3.
- [x] *(2026-12-29)* **C2 – New numbers, only if NP1 decides this:** firmware, tools, discovery. *Accept:* T4, T6.
- [x] *(2026-12-29)* **C3 – Clients, only with C2:** a prompt for the DSHub repository; do not change it here. *Accept:* the text is in `dshub_prompt.md`.
- [x] *(2026-12-29)* **C4 – Records:** tracker, `FEATURES.md`, the datasheet (ports), `REGRESSION.md`, the memory map and heap diagram if sockets change. *Accept:* T2.

## 6. Files

- **Firmware:** `Common/header/application_config.h`, `CM4/application/header/ds_app_config.h`, `CM4/application/header/FreeRTOSIPConfig.h` (only the log ports).
- **Library (only NP3 or NP6 (b); submodule, its own branch and commit):** `src/dsUDP.c`, `src/datastream.c`, `include/ds_default_config.h`.
- **Tools:** `Documents_Tools/scripts/`, `Documents_Tools/test_scripts/`, `Documents_Tools/dshub/sce2_profile.rs`, `Documents_Tools/Interfaces.txt`.
- **Not permitted without a new decision:** the DSHub repository, the ESP32 projects, the parameter layout.

**Other specs**
- `control_release` (done): it changed the same shared scripts.
- `log_dump_source` (draft): the future of TCP 2011 (NP4).
- `client_control` (draft): it also needs a prompt for DSHub. One prompt for both is possible.
- `network_identity` (draft): a different address of each board. It does not change ports.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)

### C0, 2026-12-29 (firmware v0.2, master e118122, a board with the ANA board, output OFF)

| Test | Result before a change |
|---|---|
| T1, TCP | `scan_ports.py`: open ports 2008, 2009, 2011, 2020, 2025, 2030. The other 65529 ports refuse at once. No unknown port (`logs/T1_scan_20261229_145423.txt`) |
| T1, UDP | Only 2011 answers a datastream request. The board sends no ICMP error for a closed port, so a scan alone cannot find a silent port. `bound_sockets.py` reads the socket lists over SWD: UDP 2011 and 2012, and the same six TCP ports (`logs/T1_sockets_20261229_145745.txt`). LLMNR (5355) answers without a socket |
| T2 | `test_scripts/check_ports.py`: **6 differences** (`logs/T2_before.txt`). `Interfaces.txt` has a wrong UDP datastream port (2010) and does not have UDP 2011, UDP 2012 and TCP 2030. The table of `FEATURES.md` does not have the log dump. 24 scripts have port numbers in their code (74 lines) |
| T3 | A scratch copy with the log dump on TCP 2009: **the build passes**, with the normal 2 and 39 warnings. Nothing finds the error. Not tested on a board: which of the two services does not open (it needs a test build on the board) |
| T5 | Not done: not necessary (user, 2026-12-29) |

**Facts, checked again:**
- UDP 2402 and 2403 are **not active**: `ipconfigHAS_PRINTF` and `ipconfigHAS_DEBUG_PRINTF` are 0, the ELF has no symbol of the UDP log, and no socket is bound. `FreeRTOSIPConfig.h` defines the two numbers twice.
- The IANA list of 2026-12-24 shows 22006–22124 as unassigned.
- RFC 6335, section 8.1.2: a number in 49152–65535 must not identify a service.
- Known use by other programs near the block: Syncthing 22000, 22067 and 22070. No use of 22008–22030 was found in the IANA list, the Wikipedia list, or a web search. An unregistered use that nobody published is possible.
- DSHub (`ff0194b`): the discovery port is a constant (2011). It takes the TCP and UDP datastream ports from the reply. The stream port is 2012 by default, and the user can type `IP:port`.
- One socket of the library serves the UDP datastream and the discovery. If both stay on UDP 2011, no more socket is necessary.

**Finding F9 (not a port problem): the board restarted during T1.** CM4 `STACK_OVERFLOW` in the `IP-task` at 11:55:09 UTC (`logs/T1_crash_record.txt`), with the output OFF.
- *Time:* the UDP pass ended in this second. Then the script sent two LLMNR questions for the name `SCE2-CC`.
- *Probable cause, not confirmed:* the LLMNR reply. The task has 896 bytes of stack, and 668 were used in N5 of earlier specs. `DNS_ParseDNSReply` alone has a frame of 416 bytes. No earlier spec tested LLMNR.
- *Against the TCP scan as the cause:* about 61 000 TCP connects ran after the restart with no crash, and the task kept 69 words free.
- *Result:* confirmed and corrected by the orchestrator in version 0.3 (`misc_issues`, M35): IPv6 off and 288 words of stack for the IP-task. CM4 restarted after 2 to 17 answers to a name question before, and not in 1000 questions after.
- *Effect:* a computer that asks for the board by its name can possibly restart CM4.

**Finding F10: the scan used all network buffers.** After the restart, 1500 TCP connects each second gave 0 free buffers as the minimum and 731 lost frames. The board recovered alone (48 free).

**User, 2026-12-29:** the UDP stream and the discovery can change too, if required, and DSHub can be modified. This changes the proposal for NP3 from (a) to (b): the UDP datastream and the discovery move together, on one socket.

**Table, accepted by the user on 2026-12-29:** TCP 22008 text console, TCP 22009 datastream, TCP 22010 log dump, UDP 22011 datastream and discovery, UDP 22012 data stream, TCP 22020 debug log, TCP 22025 firmware update, TCP 22030 control panel. The log dump does not take 22011, because of R2. The console of the library (not built here) gets 22013. DSHub must search on UDP 22011 and 2011: a board with an older library stays on 2011.

**Number of changes for each option of NP2** (after C1, the scripts take their ports from one place):

| Option | Firmware | Clients and documents |
|---|---|---|
| (a) and (b) | 8 numbers in 2 headers | Documents: `Interfaces.txt`, `FEATURES.md`, datasheet, `REGRESSION.md`, 2 `README.md`, one text of the DSHub profile, a comment of `heap_section.py`. Clients: the discovery port and the default stream port of DSHub, and the stored sessions of terminal programs |
| (c) | 1 number in 1 header | `tcpsrv_test.py`, `stackrun.py`, `Interfaces.txt`, `REGRESSION.md` |

### C1 and C2, 2026-12-29 (code finished)

**User, 2026-12-29:** the application ports stay in `application_config.h`. `ds_app_config.h` sets the datastream ports, with the same values as the new defaults of the library.

- **Firmware:** 8 numbers in the two headers. The rule for a new port is in `application_config.h`. Static assertions in `TCPIP.c` stop the build if two services have the same number, also for TCP against UDP (R2, R3).
- **Library:** new defaults, documents, tools and examples; version 0.5.1.0, branch `network/new-default-ports`.
- **Scripts:** `scripts/board_ports.py` reads the two headers, and all scripts use it (R4). `DS_OLD_PORTS=1` selects the old numbers. `fw_update.py` tries the new number, then the old one (R7).

| Test | Before | After |
|---|---|---|
| T2, `check_ports.py` | 6 differences | **pass**, 0 differences (`logs/T2_after.txt`). It now also fails if TCP and UDP share a number, or if the library defaults are different |
| T3, double number | the build passes | **pass**: four cases stop with the name of the port, for example `DS_TCP_PORT: another service has this port number`; the present table builds (`logs/T3_after.txt`) |
| Clean build | CM7 2, CM4 39 warnings | the same; the sizes of both cores are the same as on master |
| Host tests of the library | — | 366 and 49 checks, 0 failed |
| Scripts against v0.2, read-only | — | with `DS_OLD_PORTS=1`: `stats.py`, `dsreg.py` (TCP and UDP) and `ds_stream.py status` work. `fw_update.py` reads the state with no setting |

**T4 and T6, 2026-12-29 23:15 (a board without the ANA board, output OFF): pass, 0 of 15 checks failed** (`logs/T4_after.txt`). Build: base `e118122`, version 0.2, hex md5 `553410501be9fde73a9f80094005b1f6`.
- All 9 interface checks give their own type of reply on the new ports. The discovery reply gives TCP 22009 and UDP 22011.
- The board refuses the six old TCP numbers.
- `CRASH_COUNT` did not change, no network buffer or malloc failure. The free heap after the boot is 133 408 bytes, the same as in `logs/T1_before.txt`.
- An earlier try on the same day gave no result: the J-Link software waited for an answer to its terms of use, and the board was not flashed.

**Build on version 0.3** (`141bd11`): clean build, CM7 2 and CM4 38 warnings. The sizes of both cores are the same as those of 0.3 on master.
**Last test before the merge, 2026-12-29 23:25: pass** (`logs/T4_last_v031.txt`). Version 0.31, hex md5 `34b1fa6833de611da05ff988031ec120`, the same board, output OFF.
- `check_interfaces.py`: 0 of 15 checks failed. `name_test.py 100`: 101 of 101 answers, no restart.
- Installation from 0.3 (old ports) and the rollback, both over Ethernet with the new `fw_update.py`: pass. `p2.py` and 50 reconnects: 0 failures.

**Version (user, 2026-12-29):** the new ports are version 0.31, the first in the format X.YZ. The library is 0.5.1.0.

**C3:** the text for DSHub is in `dshub_prompt.md`.

**Open items:**
- The test with DSHub is part of the change in the DSHub repository (`dshub_prompt.md`).

## 8. Sources

- IANA, Service Name and Transport Protocol Port Number Registry: <https://www.iana.org/assignments/service-names-port-numbers>
- RFC 6335, the rules of this registry: <https://datatracker.ietf.org/doc/rfc6335/>
