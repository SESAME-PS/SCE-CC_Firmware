# Spec: datastream TCP reconnect and pipelining

**Status:** done 2026-12-04. All targets T0–T4 are done (rig results in section 6). The library release 0.3.5.0 is committed and tagged in the submodule, not pushed.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

The datastream library is the submodule `CM4/Middlewares/Third_Party/datastream` (v0.3.4.1, which includes the TCP framing fix). Changes to it are committed in the submodule and must also go to the library repository.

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
- **Facts:** the task reads one 8-byte packet, processes it and calls `FreeRTOS_send()` for an 8-byte reply, for each packet. TCP RX and TX buffers: the socket sets them to 128 bytes each (`FREERTOS_SO_WIN_PROPERTIES` in `dsOpenTCPServerSocket()`), not the 12 × MSS of `FreeRTOSIPConfig.h` (found in T1). `DS_TCP_TASK_PRIORITY` is 6; the IP task priority is `configMAX_PRIORITIES - 2`.
- **Possible causes (checked in T1, section 6.1; none of these three is the cause):**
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

- [x] **T0 – Decision DT1 recorded** (2026-12-04): one client at a time, with a clear refusal. Buffer fix: config macros, defaults RX 2048 B / TX 1024 B (section 6.2).
- [x] **T1 – Causes found** (2026-12-04, section 6.1)**:** captures and timings for both problems, recorded here.
- [x] **T2 – Reconnect fixed** (2026-12-04, section 6.3)**:**
  - *Accept:* 1 000 close-and-connect cycles with no delay between them: every connect works on the first attempt; a second client gets a reset at once.
- [x] **T3 – Pipelining fixed** (2026-12-04, sections 6.3 and 6.4)**:**
  - *Accept:* 96 requests in one write give at least 1 600 reads per second; single requests are not slower than before (1 606 per second); the M3 stress test still passes.
- [x] **T4 – Library release** (2026-12-04, version 0.3.5.0 chosen by the user; submodule commit and tag `v0.3.5.0`, not pushed)**:** the changes committed in the submodule, a CHANGELOG entry, and a version number chosen by the user.

## 6. Results

### 6.1 Causes (T1)

No `tcpdump` was available (no root on the host). The causes were found from the reply timing on the host, the FreeRTOS+TCP V4.2.2 source and a test build.

**Pipelining:**
- 96 requests in one write: the replies stop for **about 205 ms after each 16 replies** (at replies 16, 32, 48 and 64). 16 requests (128 bytes) in one write take 2 ms.
- 16 packets are 128 bytes, the RX buffer that `dsOpenTCPServerSocket()` sets (`lRxBufSize = 128`, `lRxWinSize = 1`).
- FreeRTOS+TCP advertises a zero window when less than 20 % of the RX stream is free (`uxLittleSpace`, 25 bytes here), and opens it again only when 80 % is free (`uxEnoughSpace`). The host then waits for its zero-window probe timer (200 ms minimum on Linux).
- **Test build** with RX 2048 B (window 2 MSS) and TX 1024 B: 96 requests in 9.4 ms (10 200 reads per second), and 500 requests in one write with no stall. This confirms the cause.

**Reconnect:**
- 20 of 20 connects directly after a close got a reset (RST). A retry worked after 1–12 ms (median 2 ms).
- The cause is as in 1.1: with `FREERTOS_SO_REUSE_LISTEN_SOCKET`, no socket listens on port 2009 while the task closes the old socket and opens a new one.
- A second client while one is connected also got a reset at once (no socket listens), so it was already refused clearly. The fix must keep this.

### 6.2 Changes (library, not released yet)

`src/dsTCP.c` and `include/ds_default_config.h` in the submodule:
- **One listening socket** for the life of the task, without `FREERTOS_SO_REUSE_LISTEN_SOCKET`, with a backlog of 2. Each client gets its own socket from `accept()`. The second place in the backlog lets a client connect again while the stack still closes its old connection.
- **Second client refused:** the connected socket has a receive timeout of `DS_TCP_ACCEPT_POLL_MS` (50 ms). At this interval the task takes a waiting connection from the listen queue. If the served client is still connected (`FreeRTOS_issocketconnected()`), the task sends a FIN to the new client (`FreeRTOS_shutdown()`), waits 10 ms and closes it. If the served client has closed, the task serves the new one.
  - A first attempt that only closed the socket (`FreeRTOS_closesocket()`) was not clear: FreeRTOS+TCP sends nothing on a close, so a client whose request was already acknowledged waited until its own timeout.
- **New macros** (overridable in `ds_app_config.h`): `DS_TCP_RX_BUFFER_SIZE` 2048, `DS_TCP_TX_BUFFER_SIZE` 1024, `DS_TCP_RX_WINDOW_MSS` 2, `DS_TCP_TX_WINDOW_MSS` 1, `DS_TCP_ACCEPT_POLL_MS` 50. About 3 KB more heap per connection.
- **ESP32:** the same structure through lwIP (`select()` finds a waiting client, `SO_RCVTIMEO` sets the poll interval, `recv(MSG_PEEK | MSG_DONTWAIT)` shows if the served client is still there). `dsTCPRecv()` now returns 0 for a timeout and less than 0 for a close on both platforms.
- `CHANGELOG.md` (Unreleased), `README.md` and `USER_INTEGRATION_GUIDE.md` describe the new macros and the one-client behaviour.

### 6.3 Rig results (T2, T3)

Two rigs, the same build: the work rig (2026-12-03) and the home Portenta (2026-12-04, flashed with a J-Link). Host 10.1.22.101, board 10.1.22.208.

| Test | Before | After (work rig) | After (home rig) |
|---|---|---|---|
| 1 000 close-and-connect cycles, no delay | each first attempt reset | **1 000 of 1 000 on the first attempt** | **1 000 of 1 000** |
| Second client, first client idle | reset at once | connection closed after 50 ms; first client works | the same |
| 30 second clients, first client busy | — | 30 of 30 closed after 50 ms (max 50 ms); first client 8 205 replies, 0 errors | 30 of 30 in 50 ms; 11 077 replies, 0 errors |
| 96 requests in one write | 115–152 reads/s (stalls of 205 ms) | **10 200–10 900 reads/s** | **9 900–11 600 reads/s** |
| 500 requests in one write | — | 11 100 reads/s, no stall | 10 700–10 900 reads/s |
| Single requests | work rig 1 606–1 959 reads/s; home rig, old code: 1 584–1 890, median 1 587 | 1 766–2 062 reads/s | 1 579–1 637, median 1 612 |

- Single requests are as fast as before. The rate changes from run to run by about 10–20 % on both rigs, with the old and the new code.
- **ESP32 (R5):** the library builds with no warnings in an ESP-IDF 5.5.2 project for the ESP32-S3 (`DS_PLATFORM ESP32`, a copy of `~/esp/projects/tcp_server` in the scratchpad). Not run on an ESP32.
- **Stack of `[DS] TCP`** (`task-stats`, free words of 128): 57 after boot, 51 after all the tests above. The home board showed 17 free words before these tests, after the binary-protocol tests of another session (writes refused with `VALUE_ERROR`, read-only and control commands). So a packet-processing path, not the new socket code, uses most of the stack. This is moved to [machine_task.md](../../Pending/machine_task/machine_task.md), target T4.
- **30-minute stress test (home rig):** see 6.4.

### 6.4 Stress test (T3)

`netstress.py 1800 1530` (the M3/M4 load: TCP reads with a new connection every 10 s, UDP bursts, a 1400-byte ping flood; UDP without pauses after 1530 s), home rig.

| Result | M4 (old code, work rig) | Run 1 (new code, stats over the TCP CLI) |
|---|---|---|
| CM4 halts | none | **none** |
| TCP connections / errors | 172 / **169** | 180 / **0** |
| TCP register reads | 3 920 256 | 3 892 224 |
| Ping lost | 0.26 % | 0.15 % |
| Minimum free heap | 65 184 B | 27 616 B (see below) |
| `[DS] TCP` / `[DS] UDP` free stack words | — | 51 / 25 |

- Every reconnect of the stress client now works on the first attempt.
- **Run 1 read the stats over the TCP CLI (port 2008).** A TCP CLI session takes about 37 KB of heap (free heap 113 KB during the first read, 150 KB without it). That read came at the peak of network buffer use, so the heap minimum fell to 27 616 B. After the first read the TCP CLI refused connections until the load stopped. Then it accepted them again. This is a TCP CLI finding, not a datastream one (section 7).
- **Run 2** (`--usb`): the stats come from the USB console, as in M3 and M4. The board was reset before the run.

| Result | M4 (old code, work rig) | Run 2 (new code, stats over USB) |
|---|---|---|
| CM4 halts | none | **none** |
| TCP connections / errors | 172 / 169 | 180 / **0** |
| TCP register reads | 3 920 256 | 4 058 976 |
| Ping lost | 0.26 % | 0.15 % |
| Minimum free heap | 65 184 B | **62 192 B** |
| Minimum free network buffers | 0 | 0 |
| `[DS] TCP` / `[DS] UDP` free stack words | — | 51 / 25 |

- The heap minimum is 3 KB lower than in M4, as expected from the larger TCP buffers of one connection (2048 + 1024 bytes). It is still almost twice the 32 KB margin of memory_layout R6.
- T3 passes: pipelined rates in 6.3, single requests not slower, and the stress test with no halt and no TCP error.

## 7. Other findings (not in this spec)

- **TCP CLI (port 2008, `CM4/application/source/TCPIP.c`)** uses the old pattern: one socket with `FREERTOS_SO_REUSE_LISTEN_SOCKET`, opened again after each client. So it has the same reconnect gap that 6.1 found. Its buffers are `ipconfigTCP_RX_BUFFER_LENGTH` and `ipconfigTCP_TX_BUFFER_LENGTH` (12 × MSS each, about 35 KB of heap for each session). In stress run 1 it refused connections while the network buffers were used up, and it worked again after the load. `firmware.c` and `TCPDebugLog.c` use the same pattern.
- **More TCP CLI defects, found in the parameter_sets_qspi T7 tests (2026-12-04):**
  - If a host gives up a connect during boot, the reused socket closes and the task waits in `accept()` (no timeout) forever. Port 2008 then refuses every client until the next reset.
  - After `quit`, the input buffer keeps the text "quit", so the first command of the next session fails.
- A fix could use the pattern of 6.2 (one listen socket) and smaller buffers. This needs its own decision; it is not part of the datastream library.
- These TCP CLI findings are fixed in [tcp_servers.md](../tcp_servers/tcp_servers.md) (2026-12-04).

## Scripts

The scripts used for this spec are in this folder. They use the rig addresses: board 10.1.22.208, host 10.1.22.101, USB console `/dev/serial/by-id/usb-STMicroelectronics_SCE2-bCC_235689BC5566-if00`.

- `tcptest.py MODE [N]`: TCP tests on port 2009. `reconnect N`, `second`, `secondbusy N`, `pipe K [R]` and `single N` (see the script header).
- `stats.py [CMD ...]`: runs CLI commands over the TCP CLI (port 2008); by default `sys-stats` and `task-stats`.
- `netstress.py SECONDS [FLOOD_AT] [--usb]`: network stress test. TCP register reads on 2009 (a new connection every 10 s), UDP bursts of 96 packets on 2011 (no pause after FLOOD_AT seconds), ping with 1400-byte packets every 5 ms. Prints `sys-stats` every 20 s, from the TCP CLI (2008) or, with `--usb`, from the USB console. A TCP CLI session takes about 37 KB of heap, so measure the heap margin with `--usb`.
- `con.py`: USB console client (used by `netstress.py --usb`).
- `jf.sh`: the same as `bf.sh`, but flashes through a SEGGER J-Link (`JLinkExe`, M7 device for the load, M4 device for the reset). Use it on the home Portenta.
- `bf.sh`: builds CM7, then CM4 (Release_Combined), and flashes the CM4 hex (CM7 is in it) through an ST-Link with `STM32_Programmer_CLI`.

Logs are in `logs/`: the two stress runs (`netstress.py` output) and the `tcptest.py` outputs of both rigs (copied from the session).
