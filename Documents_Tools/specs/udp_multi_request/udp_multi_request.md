# Spec: many datastream requests in one UDP datagram

**Status:** draft 2026-12-05, from the discussion after [udp_request_bursts](../Done/udp_request_bursts/udp_request_bursts.md). Decisions UM1–UM5 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem
- **Facts:**
  - The UDP server (port 2011, library `CM4/Middlewares/Third_Party/datastream`, `src/dsUDP.c`, v0.3.5.0) receives into a buffer of `DATASTREAM_INPUT_SIZE` (8 B, or 9 B with `CRC8_ENABLE`). It processes one record and sends one 8-byte reply datagram.
  - A datagram with more than one record: the stack copies the first record and discards the rest with no error. The client gets one reply.
  - So each request needs its own datagram, and each reply is a full Ethernet frame (64 B, 84 B on the wire, about 10 % payload).
  - The socket queue is 16 datagrams (`ipconfigUDP_MAX_RX_PACKETS`), with 64 network buffers. A burst of more than 16 requests loses requests (udp_request_bursts). The fix there was a client rule: 100 µs between requests.
  - DSHub is stop-and-wait over UDP: one request for each round trip, about 2 000 reads/s.
- **Goal:** a client sends up to N records in one datagram. The server processes them in sequence and replies in one datagram. One request datagram and one reply datagram for N reads.

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | A datagram of k × `DATASTREAM_INPUT_SIZE` bytes (1 ≤ k ≤ N) gets k replies, in the same sequence, as UM2 sets. |
| R2 | Each record is processed as today, by `dsProcessPacket()`. The write rules (control interface, value checks) do not change. Records are not atomic as a group. |
| R3 | A datagram of 8 bytes gets exactly the reply of today (old clients work with no change). The discovery packet (5 B) works as today. |
| R4 | A length that is not a multiple of the record size gets one size error reply, as today. |
| R5 | No large buffer on the `[DS] UDP` task stack. The stack has at least 25 % free after the stress test (it has 20 % today). |
| R6 | Rate: a client with N records in each datagram, stop-and-wait, gets at least 10 000 reads/s on the home rig. |
| R7 | A new library version, with CHANGELOG, README and USER_INTEGRATION_GUIDE updated (the format, N, and the rule for old servers). The ESP32 build still compiles. |

## 3. Decisions (open)
| ID | Subject | Options |
|---|---|---|
| UM1 | Maximum records in one datagram (N) | (a) **184: one datagram of 1 472 B, no IP fragments** (recommended). (b) A smaller macro default, for example 64, to keep the buffers small. |
| UM2 | Reply format | (a) **One reply datagram of k × 8 B, the replies in the request sequence** (recommended: one frame back). (b) k reply datagrams of 8 B (no client change for the reply side, but no gain in frames). |
| UM3 | How a client knows that the server can do this | (a) **A new system register (or a field in the discovery response) with N** (recommended: the client reads it one time). (b) No flag: the client sends 2 records and counts the replies (an old server sends 1). |
| UM4 | Buffers | (a) **Static RX and TX buffers in `dsUDP.c`, N × record size each (about 3 KB for N = 184)** (recommended). (b) Process each record and reply in a network buffer from the stack (zero-copy API, less RAM, more code that is only for FreeRTOS). |
| UM5 | DSHub client | (a) **A separate change in the DSHub repository, by the user, after this spec** (recommended; this spec only gives the format and a Python test client). (b) Part of this spec. |

## 4. Tests
| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | A datagram with k = 2, 16, 96, 184 read requests to known registers (`udpmulti.py`) | 1 reply only | k replies, values the same as single reads, in sequence |
| T2 | Single 8-byte requests, the discovery packet, a bad length (for example 12 B) | — | the same replies as v0.3.5.0 |
| T3 | Rate: stop-and-wait with k = 1, 16, 96, 184, 30 s each; read `sys-stats` and `task-stats` | — | R6; RX frames lost 0; CPU of the IP and EMAC tasks recorded before and after |
| T4 | Mixed writes and reads in one datagram (write a register, then read it back) | — | the read returns the new value; a refused write gives its error reply in its place |
| T5 | REGRESSION.md Base and Network lists (B3: the `[DS] UDP` stack at least 25 % free) | — | pass |

## 5. Targets
- [ ] **M0 – Confirm.** Run T1 and T3 (k = 1 only) on master. Record the results.
- [ ] **M1 – Decisions** UM1–UM5.
- [ ] **M2 – Multi-record receive and reply in `dsUDP.c`.** *Accept:* T1, T2 and T4 pass.
- [ ] **M3 – Rate and margins.** *Accept:* T3 passes; the stack and heap minimums are recorded.
- [ ] **M4 – Library release** in the submodule (not pushed without the user). *Accept:* the documents are updated; the ESP32 build compiles; T5 passes.

## 6. Files
`CM4/Middlewares/Third_Party/datastream/src/dsUDP.c`, `include/ds_default_config.h`, `include/datastream.h` (UM3), the library documents; `CM4/application/header/ds_app_config.h` (stack size, if necessary). Scripts: `udpmulti.py` (new), copy `con.py`, `jf.sh` and `netstress.py` from `Done/udp_request_bursts`.

**Note:** the spec datastream_reply_batching also changes the datastream library (`dsTCP.c`, `ds_default_config.h`, the documents). Start this spec after it is merged. The two library versions follow each other.
