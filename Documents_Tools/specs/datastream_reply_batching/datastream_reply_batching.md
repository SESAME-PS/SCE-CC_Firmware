# Spec: datastream TCP reply batching

**Status:** draft 2026-12-05, from follow-up D2 of [dump_cable_stall](../Done/dump_cable_stall/dump_cable_stall.md) (section 8). Decisions DB1–DB3 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem
- **Facts:** the datastream TCP server (port 2009, library `CM4/Middlewares/Third_Party/datastream`, `src/dsTCP.c`, v0.3.5.0) reads one 8-byte request and sends one 8-byte reply with `dsTCPSend()` for each request. A pipelined write of 96 requests gives 96 TCP segments.
- **Risk:** all TCP sockets share the segment descriptors (`ipconfigTCP_WIN_SEG_COUNT`, 128). A client that is lost during such a write keeps its unacknowledged segments. Then no socket can send data until that connection closes (about 60 s). dump_cable_stall saw this kind of stall for the log dump.
- **Goal:** collect the replies of one request write into one send. Keep the pipe 96 rate (about 10 000 reads/s, datastream_tcp section 6.3).

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | The replies to the requests that are in the RX buffer at one time go out in one `FreeRTOS_send()` (or as few as the TX buffer permits). |
| R2 | A single request still gets its reply at once (no added delay). |
| R3 | Rates: pipe 96 at least 10 000 reads/s; single requests at least the rate of v0.3.5.0. |
| R4 | A client lost during a pipelined write holds at most a few segment descriptors; the other sockets keep working. |
| R5 | A new library version (0.3.6.0), with CHANGELOG, README and USER_INTEGRATION_GUIDE updated. The ESP32 build still compiles. |

## 3. Decisions (open)
| ID | Subject | Options |
|---|---|---|
| DB1 | How to collect the replies | (a) **Read all complete requests in the RX buffer (`FREERTOS_SO_RCVBUF` data with `FreeRTOS_recvcount()`), process them, send one block** (recommended). (b) Use `FREERTOS_MSG_DONTWAIT` and a small reply buffer that is sent when it is full or when the RX buffer is empty. |
| DB2 | Reply buffer size | (a) **The TX buffer size, `DS_TCP_TX_BUFFER_SIZE` (1024 B, 128 replies)** (recommended). (b) A new macro. |
| DB3 | Also limit the segment use for each socket? | (a) **No, batching is enough** (recommended). (b) Also set a smaller TX window for each datastream socket. |

## 4. Tests
| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `tcptest.py pipe 96 5` with a capture (`pcapsum.py`): count the TCP segments for one write | 96 reply segments | 1–2 reply segments |
| T2 | A client that sends a pipelined write, then the cable is pulled at its side (or the host drops its packets); at the same time a second socket (TCP CLI) sends data | the TCP CLI stops for about 60 s | the TCP CLI keeps working |
| T3 | `tcptest.py pipe 96 5`, `pipe 500 3`, `single 2000`, `reconnect 200` | — | rates as in R3; 200 of 200 reconnects |
| T4 | REGRESSION.md Base and Network lists | — | pass |

## 5. Targets
- [ ] **B0 – Confirm.** Run T1 and T2 on master. Record the results.
- [ ] **B1 – Batching in `dsTCP.c`** (DB1, DB2). *Accept:* T1 and T3 pass.
- [ ] **B2 – Lost client check.** *Accept:* T2 passes.
- [ ] **B3 – Library release 0.3.6.0** in the submodule (not pushed without the user). *Accept:* the documents are updated; the ESP32 build compiles; T4 passes.

## 6. Files
`CM4/Middlewares/Third_Party/datastream/src/dsTCP.c`, `include/ds_default_config.h`, the library documents. Scripts: copy `tcptest.py`, `pcapsum.py` and `con.py` into this folder.
