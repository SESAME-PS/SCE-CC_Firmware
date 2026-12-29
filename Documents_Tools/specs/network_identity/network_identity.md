# Spec: identity of the board (MAC address, USB serial number, random numbers, DHCP)

**Status:** draft 2026-12-24. Decisions NI1–NI4 and NI8 are open. No target has started. **The write control moved to [control_release](../Done/control_release/control_release.md), and the USB serial number (misc_issues M25) moved into this spec** (user, 2026-12-28).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

## 1. Problem

Found in the code review of 2026-12-24 and in `link_loss_detection`. All facts are from reading the code of master 2b8aca2; none is confirmed on a board.

- **F1: all boards have the same default MAC address.** `parameters.c:332-340` makes the address with `uxRand()`, but no code calls `prvSRand()`, so the start value is always 0 (`CM4/application/source/Rand.c`). Each board with default parameters gets 62:00:5a:82:e6:42. Two such boards on one network disturb each other. The default IP address is also the same.
- **F2: the random numbers of the network stack are the same after each boot.** `xApplicationGetRandomNumber()` and the TCP start number use the same `uxRand()` (`TCPIP.c:146`, `TCPIP.c:323`). The TCP start numbers can be predicted, and a fast restart can use old numbers again.
- **F3: DHCP cannot work, but the documents offer it.** `ipconfigUSE_DHCP` is 0 (`FreeRTOSIPConfig.h:189`), so the parameter `USES_DHCP` has no effect. `FEATURES.md` (section 4) and the datasheet (section "Network services" and the parameter table) say that DHCP can be selected.
- **F4: the write control belongs to a task, not to a client.** Moved to [control_release](../Done/control_release/control_release.md), F3, and to [client_control](../client_control/client_control.md), F2.
- **F5: nothing reacts to a lost network.** Moved to [control_release](../Done/control_release/control_release.md), F7.
- **F6: all boards have the same USB serial number** `235689BC5566` (misc_issues M25, seen on the boards). `Get_SerialNum()` calculates it from the constants `DEVICE_SERIAL0` to `DEVICE_SERIAL2` (`CM4/USB_DEVICE/App/usbd_desc.c:72-74`). One time, a board was identified incorrectly by this number.
- **F7: CM4 can possibly not read the unique ID.** Each of nine CM4 reads of 0x1FF1E860, in the same memory area as the unique ID (0x1FF1E800, 96 bits), gave a bus fault (misc_issues M26). A read of the ID itself is not tested. Probably CM7 must read it and give it to CM4 in the shared memory.
- **Goal:** each board has its own network address and USB name, and the documents show only what works.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Two boards with default parameters have different MAC addresses. The address of one board is the same after each boot and each time the default parameters are used. |
| R2 | The address is a valid unicast address with the "locally administered" bit, or an address that the user owns. |
| R3 | A MAC address that the operator saved in a parameter set stays in force after the update. |
| R4 | The TCP start numbers and the stack random numbers are different after each boot. |
| R5 | `USES_DHCP` works, or it is removed from the documents (NI3). With DHCP and no server, the board uses the stored fixed address in a known time. |
| R6 | Moved to [control_release](../Done/control_release/control_release.md), R1 and CR4. |
| R7 | Moved to [client_control](../client_control/client_control.md), R1. |
| R8 | Moved to [control_release](../Done/control_release/control_release.md), R10. |
| R9 | Two boards on one computer have different USB serial numbers. The number of one board is the same after each start. |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| NI1 | Source of the MAC address | (a) **From the 96-bit unique ID of the MCU, with the local bit set** (recommended: no stored value, always the same). (b) The factory address of the Portenta module, if it can be read. (c) An address block that the user owns. |
| NI2 | Boards that already use the old default | (a) **The board uses the new address only if the stored one is exactly the old default** (recommended: a saved special address stays). (b) Always the new one. (c) The operator changes it by hand. Note: a switch or a DHCP server can hold the old address for a time. |
| NI3 | DHCP | (a) **Enable it and test it; the default stays "fixed address"** (recommended if the user needs DHCP). It needs flash and heap; measure both. (b) Remove it from the documents and keep the parameter as "reserved". |
| NI4 | Random numbers | (a) **The hardware random number generator (RNG)** (recommended). (b) A start value from the unique ID, the RTC and a timer. |
| NI5 | Control on UDP | Moved to [client_control](../client_control/client_control.md), CC1 and CC3. |
| NI6 | A controlling client is lost (the user decides; safety) | Moved to [control_release](../Done/control_release/control_release.md), CR5. |
| NI7 | Datastream reply for a lost control | Moved to [control_release](../Done/control_release/control_release.md), CR9. |
| NI8 | USB serial number | (a) **From the same unique ID as the MAC address** (recommended). (b) A number that the operator stores. Note: the device name on the computer changes one time, so scripts with a fixed port name must change. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Read the default MAC address on two boards, or compare one board with the calculated old default | the address is 62:00:5a:82:e6:42 | the two addresses are different, and the same after 5 boots and after a boot with default parameters |
| T2 | A set with a saved special MAC address, then the new build | — | the saved address is in force |
| T3 | Read the first TCP start number after 10 boots (packet record on the host) | the same series after each boot | 10 different numbers |
| T4 | `USES_DHCP` 1 with a DHCP server on the network, then with no server | no DHCP request is sent | an address from the server; with no server the fixed address in a known time (if NI3 a) |
| T5 | Write control | Moved to [control_release](../Done/control_release/control_release.md), T4 | — |
| T6 | Write control | Moved to [client_control](../client_control/client_control.md), T1 | — |
| T7 | Write control | Moved to [control_release](../Done/control_release/control_release.md), T7 | — |
| T8 | Write control | Moved to [control_release](../Done/control_release/control_release.md), T13 | — |
| T9 | REGRESSION Base, Network N1–N7, Console; the ESP32 build of the library; DSHub connects | — | pass; stacks at least 25 % free |
| T10 | Read the USB serial number of two boards, or of one board and compare it with `235689BC5566` | the same number | different numbers, and the same on each board after 5 starts |

## 5. Targets

- [ ] **I0 – Confirm.** Check the facts on the latest master. Run T1, T3 and T10 on master.
- [ ] **I1 – Plan and decisions** NI1–NI4 and NI8, with the user.
- [ ] **I2 – MAC address and random numbers** (NI1, NI2, NI4) **and USB serial number** (NI8). First test where the unique ID can be read (F7). *Accept:* T1, T2, T3, T10.
- [ ] **I3 – DHCP** (NI3). *Accept:* T4, or the corrected documents.
- **I4 – Write control:** moved to [control_release](../Done/control_release/control_release.md).
- [ ] **I5 – Records.** Tracker, `FEATURES.md`, the datasheet, `REGRESSION.md`, the heap diagram (DHCP). *Accept:* T9.

## 6. Files

`CM4/application/source/Rand.c`, `parameters.c`, `TCPIP.c`, `registers.c`, `CM4/application/header/FreeRTOSIPConfig.h`, `CM4/USB_DEVICE/App/usbd_desc.c`, `Common/header/shared_data.h` and a CM7 file (F7), `Documents_Tools/scripts/con.py` (its default port contains the serial number), the RNG set-up in the HAL configuration (no full CubeMX generation, misc_issues M12), the records of I5.

**Other specs:** `network_recovery` changes the reaction of the stack to a link loss; `control_release` changes who holds the control. `parameter_set_names` changes the stored layout: agree on NI2 with its result.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
