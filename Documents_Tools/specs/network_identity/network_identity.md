# Spec: network identity and write control (MAC address, DHCP, control of a lost client)

**Status:** draft 2026-12-24. Decisions NI1–NI7 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

## 1. Problem

Found in the code review of 2026-12-24 and in `link_loss_detection`. All facts are from reading the code of master 2b8aca2; none is confirmed on a board.

- **F1: all boards have the same default MAC address.** `parameters.c:332-340` makes the address with `uxRand()`, but no code calls `prvSRand()`, so the start value is always 0 (`CM4/application/source/Rand.c`). Each board with default parameters gets 62:00:5a:82:e6:42. Two such boards on one network disturb each other. The default IP address is also the same.
- **F2: the random numbers of the network stack are the same after each boot.** `xApplicationGetRandomNumber()` and the TCP start number use the same `uxRand()` (`TCPIP.c:146`, `TCPIP.c:323`). The TCP start numbers can be predicted, and a fast restart can use old numbers again.
- **F3: DHCP cannot work, but the documents offer it.** `ipconfigUSE_DHCP` is 0 (`FreeRTOSIPConfig.h:189`), so the parameter `USES_DHCP` has no effect. `FEATURES.md` (section 4) and the datasheet (section "Network services" and the parameter table) say that DHCP can be selected.
- **F4: the write control belongs to a task, not to a client.** `controllingTask` (`CM4/Middlewares/Third_Party/datastream/src/datastream.c:35`) stays set until another interface asks for the control.
  - After the TCP client in control leaves or is lost, the next TCP client has the control without a request.
  - All UDP clients share one task. If one UDP client takes the control, each UDP client can write.
- **F5: nothing reacts to a lost network.** At `eNetworkDown`, `TCPIP.c:243` changes only LED1. In ON, the output stays on with the last setpoint when the operator has no connection. This can be the correct behaviour for a power supply, but no decision is recorded.
- **Goal:** each board has its own address, the documents show only what works, and the control always belongs to one known client.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Two boards with default parameters have different MAC addresses. The address of one board is the same after each boot and each time the default parameters are used. |
| R2 | The address is a valid unicast address with the "locally administered" bit, or an address that the user owns. |
| R3 | A MAC address that the operator saved in a parameter set stays in force after the update. |
| R4 | The TCP start numbers and the stack random numbers are different after each boot. |
| R5 | `USES_DHCP` works, or it is removed from the documents (NI3). With DHCP and no server, the board uses the stored fixed address in a known time. |
| R6 | When the client in control leaves or is lost, the control goes to nobody. The next client must ask for it. |
| R7 | A UDP client cannot use the control of another UDP client (NI5). |
| R8 | The reaction of the machine to a lost controlling client is a recorded decision of the user (NI6). |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| NI1 | Source of the MAC address | (a) **From the 96-bit unique ID of the MCU, with the local bit set** (recommended: no stored value, always the same). (b) The factory address of the Portenta module, if it can be read. (c) An address block that the user owns. |
| NI2 | Boards that already use the old default | (a) **The board uses the new address only if the stored one is exactly the old default** (recommended: a saved special address stays). (b) Always the new one. (c) The operator changes it by hand. Note: a switch or a DHCP server can hold the old address for a time. |
| NI3 | DHCP | (a) **Enable it and test it; the default stays "fixed address"** (recommended if the user needs DHCP). It needs flash and heap; measure both. (b) Remove it from the documents and keep the parameter as "reserved". |
| NI4 | Random numbers | (a) **The hardware random number generator (RNG)** (recommended). (b) A start value from the unique ID, the RTC and a timer. |
| NI5 | Control on UDP | (a) **The control belongs to one address and port, with a time limit with no request** (recommended). (b) UDP can never take the control. (c) As today, recorded in the datasheet. The library also runs on ESP32: the change must be optional there. |
| NI6 | A controlling client is lost (the user decides; safety) | (a) **Free the control only; the machine keeps its state** (recommended start: an output that goes off with each network fault can also be a problem). (b) Free the control and set a warning. (c) After a time in a parameter, go to STANDBY or OFF. |
| NI7 | Datastream reply for a lost control | (a) **The present error "Not in Control" (-6)** (recommended: DSHub knows it). (b) A new code. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Read the default MAC address on two boards, or compare one board with the calculated old default | the address is 62:00:5a:82:e6:42 | the two addresses are different, and the same after 5 boots and after a boot with default parameters |
| T2 | A set with a saved special MAC address, then the new build | — | the saved address is in force |
| T3 | Read the first TCP start number after 10 boots (packet record on the host) | the same series after each boot | 10 different numbers |
| T4 | `USES_DHCP` 1 with a DHCP server on the network, then with no server | no DHCP request is sent | an address from the server; with no server the fixed address in a known time (if NI3 a) |
| T5 | TCP client A takes the control and leaves (close, reset, cable pull); client B writes a register without a request | the write of B is accepted | the write is refused with -6; after a request it is accepted |
| T6 | T5 with two UDP clients | the write is accepted | refused, as NI5 |
| T7 | The controlling client is lost in ON, with nothing connected to the outputs | the state stays, with no sign | as NI6; the time is measured |
| T8 | The USB console and the TCP CLI take and give the control while clients come and go | — | `CONTROL_INTERFACE` always shows the true owner |
| T9 | REGRESSION Base, Network N1–N7, Console; the ESP32 build of the library; DSHub connects | — | pass; stacks at least 25 % free |

## 5. Targets

- [ ] **I0 – Confirm.** Check the facts on the latest master. Run T1, T3, T5, T6 and T7 on master.
- [ ] **I1 – Plan and decisions** NI1–NI7, with the user.
- [ ] **I2 – MAC address and random numbers** (NI1, NI2, NI4). *Accept:* T1, T2, T3.
- [ ] **I3 – DHCP** (NI3). *Accept:* T4, or the corrected documents.
- [ ] **I4 – Write control** (NI5–NI7). *Accept:* T5–T8.
- [ ] **I5 – Records.** Tracker, `FEATURES.md`, the datasheet, `REGRESSION.md`, the heap diagram (DHCP). *Accept:* T9.

## 6. Files

`CM4/application/source/Rand.c`, `parameters.c`, `TCPIP.c`, `registers.c`, `CM4/application/header/FreeRTOSIPConfig.h`, the datastream submodule (`datastream.c`, `dsTCP.c`, `dsUDP.c`, `dsCLI.c`: a branch in the submodule), the RNG set-up in the HAL configuration (no full CubeMX generation, misc_issues M12), the records of I5.

**Other specs:** `network_recovery` changes the reaction of the stack to a link loss; this spec changes who holds the control. `parameter_set_names` changes the stored layout: agree on NI2 with its result.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
