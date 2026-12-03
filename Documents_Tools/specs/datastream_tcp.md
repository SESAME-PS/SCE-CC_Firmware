# Spec: datastream TCP reconnect and pipelining

**Status:** draft 2026-12-03. Do this after [memory_layout.md](Done/memory_layout.md) is finished. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

The datastream library is the submodule `CM4/Middlewares/Third_Party/datastream` (v0.3.4.0 + commit 59f3aa8, the TCP framing fix). Changes to it are committed in the submodule and must also go to the library repository.

## 1. Problems

Both were seen in the M3 stress test (memory_layout.md, section 10.2). Host 10.1.22.101 to board 10.1.22.208, direct link, TCP port 2009.

### 1.1 A new connection directly after a close fails once

- **Seen:** the stress client closed and opened a connection every 10 s: 171 connections, 170 errors. Each first connect attempt after a close failed; the retry 0.5 s later worked.
- **Facts from the code (`dsTCP.c`):**
  - one socket only: `FREERTOS_SO_REUSE_LISTEN_SOCKET`, so the server handles one client at a time;
  - after the client leaves, `dsGracefulShutdown()` calls `FreeRTOS_shutdown()` and waits up to `cmdSHUTDOWN_DELAY` (1000 ms), in 10 ms steps, for `FreeRTOS_recv()` to return an error; then it closes the socket, and the task loop opens a new listen socket;
  - while that happens, no socket listens on port 2009, so a connect gets a reset or no answer.
- **Effect:** DSHub or a script that connects again quickly sees one failure. A second client cannot connect while the first one is connected (this is by design, but it is not reported to the second client).

### 1.2 Pipelined requests are slow

- **Seen:** one request, then wait for its reply: **1 606 reads per second**. 96 requests in one write, then read 96 replies: **120 reads per second**, 13 times slower.
- **Facts:** the task reads one 8-byte packet, processes it and calls `FreeRTOS_send()` for an 8-byte reply, for each packet. TCP RX and TX buffers are 12 × MSS. `DS_TCP_TASK_PRIORITY` is 6; the IP task priority is `configMAX_PRIORITIES - 2`.
- **Possible causes (not checked):**
  - each 8-byte reply goes out as its own segment, and the stack waits for an ACK before it sends the next small segment, while the host delays its ACKs (up to 40 ms on Linux);
  - the task blocks in `FreeRTOS_send()` or `FreeRTOS_recv()` for a tick each time;
  - the 96-request write arrives as one segment, and the reply path, not the receive path, limits the rate.
- **Effect:** a client that pipelines requests (likely for a fast DSHub or a streamer) is limited to about 120 packets per second.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | A client that connects within 100 ms after the previous client closed gets a connection on the first attempt, or a clear refusal. |
| R2 | A second client while one is connected gets a clear refusal (connection reset), not a timeout. Or, if decided, more than one client is served (decision DT1). |
| R3 | Pipelined requests reach at least the rate of single requests (1 600 per second or more on the rig). |
| R4 | No change in the packet format, the replies or the single-writer control rules. |
| R5 | The changes are in the library, behind the platform macros, so the ESP32 build still works. |

## 3. Work

### 3.1 Find the causes first

- **Reconnect:** capture the reconnect with `tcpdump` on the host (SYN, RST, timing). Log the time from the client close to the new listen in the TCP task.
- **Pipelining:** capture a 96-request exchange with `tcpdump` and look at the segment sizes and ACK timing. Count the time in `FreeRTOS_recv()` and `FreeRTOS_send()` with the CM4 cycle counter.

### 3.2 Candidate fixes (choose after 3.1)

| Problem | Candidate |
|---|---|
| Reconnect | Keep the listen socket open and use a separate connected socket (`FREERTOS_SO_REUSE_LISTEN_SOCKET` off, backlog 1), so a new SYN is answered at once; shorter graceful shutdown. |
| Second client | Accept and close at once with a reset, or serve up to N clients (one task each), per decision DT1. |
| Pipelining | Batch the replies: process all complete packets in the receive buffer, collect the replies, and send them with one `FreeRTOS_send()`. Or set `FREERTOS_MSG_DONTWAIT`/`FREERTOS_SO_SET_LOW_HIGH_WATER` so that small replies are not held back. |

## 4. Decisions for the user

| ID | Question | Recommendation |
|---|---|---|
| DT1 | One TCP client at a time (refuse others clearly), or several clients? | One client, with a clear refusal. The control rules allow only one writer anyway. |

## 5. Targets

- [ ] **T0 – Decision DT1 recorded.**
- [ ] **T1 – Causes found:** captures and timings for both problems, recorded here.
- [ ] **T2 – Reconnect fixed:**
  - *Accept:* 1 000 close-and-connect cycles with no delay between them: every connect works on the first attempt; a second client gets a reset at once.
- [ ] **T3 – Pipelining fixed:**
  - *Accept:* 96 requests in one write give at least 1 600 reads per second; single requests are not slower than before (1 606 per second); the M3 stress test still passes.
- [ ] **T4 – Library release:** the changes committed in the submodule, a CHANGELOG entry, and a version number chosen by the user.
