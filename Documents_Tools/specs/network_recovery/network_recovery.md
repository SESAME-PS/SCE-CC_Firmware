# Spec: fast recovery of the network after a link loss

**Status:** draft 2026-12-24. Decisions NR1–NR5 are open. No target has started. Follow-up of [link_loss_detection](../Pending/link_loss_detection/link_loss_detection.md).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

## 1. Problem

The board now sees each link loss longer than 1.1 s (`f66c3b7`). The recovery after the link returns can be faster. The numbers are from `link_loss_detection`, sections 7.2 to 7.4 and its logs (2026-12-24, one host adapter, direct cable). The causes are probable, not proved.

- **F1: UDP replies return 2.0 s (mean) and up to 4.3 s after the link.** Before, most short losses were not seen, and the replies returned in 0.03–1.9 s. Probable cause: after "network down" the stack tries the interface again only each 3 s (`ipINITIALISATION_RETRY_DELAY`, `FreeRTOS_IP_Utils.c:75` and `FreeRTOS_IP.c:65`), and the ARP table is empty.
- **F2: an open TCP connection can be reset after a loss of about 14 s or more.** Final build: 2 of 20 losses (14.1 and 14.4 s); losses of 14.2 and 14.9 s continued. Probable cause: the keep-alive (`ipconfigTCP_KEEP_ALIVE_INTERVAL` 5 s). This is useful: it frees the port of a lost client in about 20 s (`tcp_servers`, D4). The operator documents do not give the limit.
- **F3: TCP needs 1.2–7.5 s to continue after the link returns,** one time 16.2 s after a loss of 12.4 s. Probable cause: the wait between two retransmissions, on the host or on the board.
- **F4: the free network buffers go to 0 during a long loss under load.** A loss of 19.8 s during `netstress.py`: 42 failed requests on the final build, 50 on the master before it. All buffers came back. The moment is not known (during the loss, or at the return).
- **F5: tested with one host adapter and a direct cable only.** After a longer loss, the PHYs first agree on Half Duplex, drop the link after about 0.13 s and return in Full Duplex after about 1.6 s. It is not known if a network switch gives the same result.
- **Goal:** the board answers again as soon as the link is stable, and the operator knows how long a loss may be.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | After the stable link returns, the first UDP reply comes in less than 1 s (mean) and 2 s (maximum) for losses of 2 to 15 s. |
| R2 | The detection of `link_loss_detection` does not change: REGRESSION N7 passes. |
| R3 | The time that a TCP connection survives a loss is a decision (NR2), and the datasheet gives it. |
| R4 | A lost TCP client still frees its port in the time of `tcp_servers` D4, or in a new time that the user approved. |
| R5 | After a long loss under load, all network buffers come back, and no task stops because of a missing buffer. |
| R6 | The results are correct with a direct cable and with a network switch. |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| NR1 | Start of the interface after the link returns | (a) **The driver tells the stack at once when the link is up, so that it does not wait for the 3 s timer** (recommended). (b) A shorter `ipINITIALISATION_RETRY_DELAY`, for example 500 ms (smaller change, but more work while the cable is out). (c) No change. |
| NR2 | TCP connection after a long loss | (a) **Keep the keep-alive as it is, and write the limit in the datasheet** (recommended: a longer time also holds the port of a lost client longer). (b) A longer keep-alive. (c) Close all TCP connections at "network down", so that a client can connect again at once. |
| NR3 | Slow TCP return (F3) | (a) **First find which side waits (packet record), then decide** (recommended). (b) No work; clients connect again. |
| NR4 | Buffers during a loss | (a) **Drop frames for a down interface before they take a buffer, if T4 shows this cause** (recommended). (b) No change: the buffers come back. |
| NR5 | Interfaces with the network switch | (a) **Test with one gigabit or 100 Mbit switch and a second host adapter** (recommended). (b) Direct cable only, and record the limit. |

## 4. Tests

Tool: `test_scripts/linkloss.py` (it needs a direct cable for the scripted losses; with a switch, the script must read the board counters only: improve the shared script).

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `linkloss.py pulls --traffic on` and `off`, 20 losses each | UDP replies after 2.0 s (mean), up to 4.3 s | R1; each loss is still seen in 1.1 s |
| T2 | TCP connection with one read each 0.5 s, losses of 5, 10, 12, 14, 16, 20 and 30 s, 5 times each | resets from about 14 s | as NR2; the measured limit is in the datasheet |
| T3 | Packet record on the host during T2 | shows which side waits | as NR3 |
| T4 | N6: a loss of 20 s during `netstress.py`; read the free buffers each 100 ms | 0 free buffers | the moment is known; as NR4; all buffers come back |
| T5 | T1 with a network switch, cable pulled on the board side and on the host side | not known | the results of T1 on the board side; a host-side pull causes no `link down` on the board |
| T6 | A lost client: cable out for ever, then a new client from another host or port | the port is free in about 20 s | the same, or the time of NR2 |
| T7 | A stream client during losses of 3 and 14 s (needs the ANA board) | — | the data continues, or a new subscription works. This is also the open test OI1 of `link_loss_detection` |
| T8 | REGRESSION Base, Network N1–N7 | — | pass |

## 5. Targets

- [ ] **N0 – Confirm.** Check the facts on the latest master. Run T1–T5 on master.
- [ ] **N1 – Plan and decisions** NR1–NR5, with the user.
- [ ] **N2 – Fast interface start** (NR1). *Accept:* T1, T5.
- [ ] **N3 – TCP and buffers** (NR2–NR4). *Accept:* T2, T3, T4, T6.
- [ ] **N4 – Records.** Tracker, `FEATURES.md`, the datasheet, `REGRESSION.md`. *Accept:* T7 (or open), T8.

## 6. Files

`CM4/application/header/FreeRTOSIPConfig.h`, the FreeRTOS+TCP files `FreeRTOS_IP.c`, `FreeRTOS_IP_Utils.c` and the network driver (`NetworkInterface/STM32Hxx`, `Common/phyHandling.c`), `CM4/application/source/TCPIP.c`, `Documents_Tools/test_scripts/linkloss.py`, the records of N4. Mark each change in the stack with `SCE-CC:`.

**Other specs:** do not run this spec at the same time as `network_driver_unified`. If that spec starts first, do this work on the new driver. The question "must a lost operator link have an effect on the machine?" is NI6 of `network_identity`.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
