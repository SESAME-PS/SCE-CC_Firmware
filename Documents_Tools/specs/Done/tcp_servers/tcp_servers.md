# Spec: application TCP servers (TCP CLI, log dump, debug log, firmware download)

**Status:** closed 2026-12-04 and moved to `specs/Done`. T0–T4 and T6–T8 are done. T5 is implemented and its checks pass, except **the cable pull during a log dump** (section 10, to do).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

Read first: [datastream_tcp.md](../datastream_tcp/datastream_tcp.md), sections 6 and 7. That spec fixed the same defects in the datastream server (port 2009).

## 1. Scope

The servers that use `prvOpenTCPServerSocket()` in `CM4/application/source/TCPIP.c`:

| Server | File | Port | Task created? | Session buffers now |
|---|---|---|---|---|
| TCP CLI | `TCPConsole.c` | 2008 (`TCP_CLI_PORT`) | yes, priority idle + 5 | RX and TX 12 × MSS |
| Log dump | `logger.c` (`prvLogDumpTask`) | 2011 (`LOG_DUMP_PORT`) | yes, priority idle + 2 | RX and TX 12 × MSS |
| Debug log | `TCPDebugLog.c` | 2020 (`TCP_DEBUG_LOG_PORT`) | yes (`TCP_DEBUG_LOG_TASK_CREATE` is 1), priority idle + 8 | RX and TX 12 × MSS |
| Firmware download | `firmware.c` | 2025 (`FIRMWARE_DL_PORT`) | **no**: nothing calls `task_app_firmware_create()` | RX and TX 12 × MSS. **Not changed by this spec (D5).** It gets its own spec after this one (T8). |

Not in scope: the firmware download server (D5), the datastream servers (library, already fixed), the UDP CLI and the iperf server. `TCPCommandConsole.c` in `CM4/Middlewares/FreeRTOS-LTS/.../FreeRTOS_Plus_CLI_Interfaces/` has its own copy of the old pattern. It is compiled, but the linker removes all of its code (`--gc-sections`; the map has only its `LOAD` line; checked in T1).

Note: the branch `params/t7-robustness` (commit 2af7cd9, not merged to master on 2026-12-04) clears the bind address in `prvOpenTCPServerSocket()`. Merge it before T1, or keep that fix in the new code.

## 2. Defects

### 2.1 Port lock-out after a connect that the host gives up (all servers)

- **Seen:** parameter_sets_qspi T7 (2026-12-04). A host connected to port 2008 during the boot and gave up. After that, port 2008 refused every client until the next reset.
- **Facts from the code:**
  - `prvOpenTCPServerSocket()` sets `FREERTOS_SO_REUSE_LISTEN_SOCKET`. The listen socket becomes the connected socket.
  - It sets `FREERTOS_SO_RCVTIMEO` to `portMAX_DELAY`, so `FreeRTOS_accept()` has no timeout.
  - If the half-open connection is reset or times out (hang protection, 30 s), the stack closes the reused socket. That socket does not listen again, and the task stays in `FreeRTOS_accept()` forever. No other socket listens on the port.
- **Work-around now:** `Documents_Tools/specs/Done/parameter_sets_qspi/cutsweep.py` (branch `params/t7-robustness`) waits for port 2009, then connects to 2008 with a 15 s timeout.

### 2.2 The TCP CLI keeps "quit" in its input buffer

- **Facts (`TCPConsole.c`):** on `quit`, the loop breaks before `cInputIndex = 0` and before the `memset()` of `cInputString`. The buffers are static and the task clears them only once, before the `for` loop.
- **Effect:** the next session starts with "quit" in the buffer. The first command becomes, for example, `quithelp`, and fails.
- The same occurs when a client disconnects in the middle of a line: the partial text stays.
- After a `quit` session, an empty first line in the next session runs the kept "quit" and closes the session (seen in T1).
- `cLastInputString` also stays from the last session. An empty line in a new session runs the command of an earlier session (and possibly of another user).

### 2.3 Input line overrun in the TCP CLI

- **Facts:** `cInputString` has `cmdMAX_INPUT_SIZE` (60) bytes. The code accepts a character while `cInputIndex < 60`, so a 60-character line has no terminating NUL. `strcmp()`, `strcpy()` and `FreeRTOS_CLIProcessCommand()` then read past the buffer.
- In the map, `cInputString` is directly before `cLocalBuffer` (the receive buffer) and after `cLastInputString`. So the string continues into the received bytes, and `strcpy( cLastInputString, cInputString )` writes past `cLastInputString` into `cInputString` and further.
- Found while this spec was written. On the rig (T1), lines of 60, 61 and 500 characters gave no visible fault, but the overrun is in the code.

### 2.4 Heap for each session

- Each socket gets `ipconfigTCP_RX_BUFFER_LENGTH` and `ipconfigTCP_TX_BUFFER_LENGTH`: 12 × 1460 = 17 520 bytes each, about 35 KB for each session. The stack allocates the streams when data first moves.
- A TCP CLI session took about 37 KB (free heap 113 KB with a session, 150 KB without; datastream_tcp 6.4).
- In stress run 1 of datastream_tcp, one CLI read at the peak of network buffer use put the heap minimum at 27 616 B, below the 32 KB margin of memory_layout R6.
- Each socket can also use up to 2 × 8 window descriptors (`ipconfigTCP_*_WIN_SIZE` 8); the pool has 64 (`ipconfigTCP_WIN_SEG_COUNT`).

### 2.5 Reconnect gap and second client (all servers)

- After a client leaves, `prvGracefulShutdown()` waits up to `cmdSHUTDOWN_DELAY` (5 s) for the close, then the task opens a new socket. While this occurs, no socket listens, and a connect gets a reset. datastream_tcp 6.1 measured 1–12 ms on port 2009; here the gap can be up to 5 s.
- A second client while one is connected gets a reset (no socket listens). This is a clear refusal, and the fix must keep a clear refusal.

### 2.6 Server-specific defects (found while this spec was written)

- **Debug log (`TCPDebugLog.c`):** the task never reads the socket. It sees a closed client only when the next `FreeRTOS_send()` fails. If no debug message comes, the task waits in `xQueueReceive(..., portMAX_DELAY)` forever and the port stays blocked. Messages also queue while no client is connected and are sent to the next client.
- **Firmware (`firmware.c`):** `lSent` is set to 0 only once, before the `for` loop. After the first session ends with `lSent < 0`, each later session closes at once. The flash write and erase calls are commented out, and no code creates the task.
- **Data stall after a cable pull during a log dump (section 8.5):** for about 50 s after the link came back, no TCP port sent data; then the board recovered with no reset. Find out if master has the same fault, then find the cause. Start with the dump loop, which does not check `lSent`.
- **Log dump (`logger.c`):** the check `!(cInputBuffer[1] == '\n') || (cInputBuffer[1] == '\r')` refuses `\r` (wrong brackets). Out of scope; record it as a follow-up.
- **All servers:** `prvOpenTCPServerSocket()` has `configASSERT()` on a failed `FreeRTOS_socket()`, and the return values of `FreeRTOS_bind()` and `FreeRTOS_listen()` are not checked. With no free socket or memory, the CM4 halts or the task deletes itself.

## 3. The datastream pattern (dsTCP.c, v0.3.5.0)

- One listen socket for the life of the task, without `FREERTOS_SO_REUSE_LISTEN_SOCKET`, backlog 2 (`DS_TCP_LISTEN_BACKLOG`).
- `FreeRTOS_accept()` gives a new connected socket for each client.
- The connected socket has a receive timeout of `DS_TCP_ACCEPT_POLL_MS` (50 ms). At this interval the task takes a waiting client from the listen queue. If the served client is still connected, the task sends a FIN to the new client (`FreeRTOS_shutdown()`), waits 10 ms and closes it.
- Buffer and window sizes come from macros (`DS_TCP_RX_BUFFER_SIZE` 2048, `DS_TCP_TX_BUFFER_SIZE` 1024, windows 2 and 1 MSS), set with `FREERTOS_SO_WIN_PROPERTIES` on the listen socket.
- Results: 1 000 of 1 000 reconnects on the first attempt; second clients refused in 50 ms.

## 4. Requirements

| ID | Requirement |
|---|---|
| R1 | A connect that the host gives up, or that is reset before the task accepts it, does not block the port. The next client connects. This includes connects during the boot. |
| R2 | A client that connects within 100 ms after the previous client closed connects on the first attempt. |
| R3 | A second client from another IP address while one is served gets a clear refusal (FIN or reset) within 100 ms, not a timeout (D2). A new client from the same IP address as the served client replaces the old session at once (D4). |
| R4 | Each TCP CLI session starts with an empty input buffer and no last command. The first command after `quit` or after a dropped session works. |
| R5 | An input line of any length does not write or read past a buffer. A line that is too long gets an error message. |
| R6 | The heap for one TCP CLI session is at most the limit of decision D3. |
| R7 | A client that disappears with no FIN (cable pulled, host power off) frees the server within about 20 s (keep-alive 5 s and a 2 s socket wake-up, decision D4 and 8.5). The debug log server sees a closed client when it is idle. |
| R8 | No change to the CLI commands, their output, the log dump protocol or the datastream control registration (`dsRegisterControlTask()`). |
| R9 | No socket or memory failure halts the CM4. The server tries again after a delay and logs the failure. |
| R10 | The datastream_tcp stress test (`netstress.py 1800 1530`) with the stats read over the TCP CLI shows no lock-out, no halt, and a heap minimum of at least 32 KB (memory_layout R6). |

## 5. Decisions (recorded 2026-12-04)

The user chose these options one at a time. The options that were not chosen are listed so that the reasons stay visible.

| ID | Question | Decision | Options not chosen |
|---|---|---|---|
| D1 | Code structure | **One shared module** (`tcp_server.c/.h`) with the datastream pattern. Each server calls it and keeps its own session loop. | A copy of the pattern in each server; one task for all ports with `FreeRTOS_select()`. |
| D2 | Second client on a port | **One client for each port.** Refuse a second client with a FIN, as datastream does. Exception: same-IP takeover (D4). | A new client always takes the port; up to N TCP CLI sessions. |
| D3 | Buffer and window sizes | **A macro for each server** in `application_config.h`, with the values below. | One common size for all servers; also lower the global `ipconfigTCP_*_BUFFER_LENGTH`. |
| D4 | Lost clients | **Same-IP takeover and keep-alive 5 s.** A new client from the IP address of the served client replaces the old session at once. Set `ipconfigTCP_KEEP_ALIVE_INTERVAL` to 5 (now 20). A silent loss is then found in about 17 s. (2026-12-05: true only with `tcpMAXIMUM_TCP_WAKEUP_TIME_MS` 2000; see 8.5.) | Keep-alive 20 s only (about 32 s); a TCP CLI idle timeout. |
| D5 | Firmware download server | **Leave `firmware.c` as it is.** After this spec is done, write a new spec for it (target T8). | Remove it; fix it without the task. |
| D6 | Debug log behaviour | **Poll the socket, and keep the queued messages for the next client. When the queue is full, a new message replaces the oldest one.** | Drop messages while no client is connected. |
| D6b | Debug log in release builds | **Keep it on** (`TCP_DEBUG_LOG_TASK_CREATE` stays 1). | Off in release builds. |
| D7 | Poll values | **The datastream values:** accept poll 50 ms, backlog 2, refusal delay 10 ms. | — |

**D3 sizes (each session):**

| Server | RX buffer / window | TX buffer / window | Reason |
|---|---|---|---|
| TCP CLI | 512 B / 1 MSS | 2048 B / 1 MSS | Lines are at most 60 bytes. One output chunk is at most `cmdMAX_OUTPUT_SIZE` (1024 B). |
| Log dump | 256 B / 1 MSS | 4096 B / 2 MSS | Requests are 2 bytes. A dump is many text lines; a larger TX buffer keeps the rate. |
| Debug log | 256 B / 1 MSS | 2048 B / 1 MSS | Output only. |

**Facts behind D4 (FreeRTOS+TCP V4.2.2, `FreeRTOS_TCP_Transmission.c`):**
- A normal disconnect (client close, program crash, host still on the network) sends a FIN or a reset. The server sees it at the next 50 ms poll, and the next client connects at once.
- After a silent loss, the stack sends the first keep-alive probe after `ipconfigTCP_KEEP_ALIVE_INTERVAL` seconds with no traffic. Then it sends three more probes at 3 s intervals and closes the session. The 3 s and the count of 4 are fixed in the stack source.
- `ipconfigTCP_HANG_PROTECTION` applies only to sockets that connect or close, not to an open session. Without keep-alive, a session lost from another IP address would block the port until the next reset.
- The interval is global: it also applies to the datastream TCP server and to every other TCP socket. Each idle connection sends one probe of about 60 bytes every 5 s.
- If unacknowledged data is in flight (debug log, log dump), the retransmit timeouts apply instead, and the time can be longer. T5 measures it.

## 6. Design

This design follows the decisions of section 5.

- **Module `tcp_server` (D1, D7)**, in `CM4/application/source/tcp_server.c` and `CM4/application/header/tcp_server.h` (written in T2):
  - `tcp_server_open(server, port, config)`: create the listen socket once. No `FREERTOS_SO_REUSE_LISTEN_SOCKET`. Clear the bind address (`memset`, `FREERTOS_AF_INET`). Set the window properties before `listen`, so that each child socket gets them. Backlog 2. Check the result of `socket`, `bind` and `listen`. On failure, log, wait (for example 1 s) and try again (R9).
  - `tcp_server_accept(server)`: wait for a client and return its socket. Record the IP address of the client. The listen socket keeps listening, so a reset or an abandoned SYN does not change it (R1).
  - `tcp_server_poll(server)`: call it at least every 50 ms from the session loop. It takes a waiting client from the listen queue and does one of these (R3):
    - if the served client has closed, it closes the old socket and returns the new client as the served client;
    - if the new client has the IP address of the served client, it closes the old session and returns the new client (same-IP takeover, D4);
    - if not, it refuses the new client with a FIN, waits 10 ms and closes it (D2).
  - The return value of `tcp_server_poll()` (`tcp_server_KEEP`, `tcp_server_REPLACED`, `tcp_server_CLIENT_LEFT`) tells the session loop that the session changed. The loop then resets its session state (for the TCP CLI: R4).
  - `tcp_server_close(server)`: a short graceful close (FIN, then wait for the close, maximum 1 s instead of 5 s). The listen socket stays open, so the close time does not block a new client (R2).
- **Session loops:** each connected socket has a receive timeout of 50 ms. After each receive (data or a timeout), the loop calls `tcp_server_poll()`. A negative return ends the session.
- **TCP CLI:** at the start of each session, set `cInputIndex` to 0 and clear `cInputString` and `cLastInputString` (R4). Accept a character only while `cInputIndex < cmdMAX_INPUT_SIZE - 1`. On overflow, drop the line and send "Line too long. The maximum is 59 characters." at the newline (R5). An empty line with no earlier command in the session gives no output; an empty line after a command runs that command again, as before.
- **Debug log (D6):** wait on the queue with a timeout (for example 200 ms). On each timeout, call `tcp_server_poll()` and check `FreeRTOS_issocketconnected()`. While no client is connected, keep the messages in the queue. In `print_debug()`, when the queue is full, remove the oldest message (`xQueueReceive()` with no wait), then add the new one. `TCPDebugQueue_SIZE` (16) and `DEBUG_MAX_MESSAGE_SIZE` (400) do not change.
- **Keep-alive (D4):** set `ipconfigTCP_KEEP_ALIVE_INTERVAL` to 5 in `CM4/application/header/FreeRTOSIPConfig.h`, with a comment that gives the reason and the detection time.
- **Buffers (D3):** one set of four macros for each server in `application_config.h` (for example `TCP_CLI_RX_BUFFER_SIZE`, `TCP_CLI_RX_WINDOW_MSS`, `TCP_CLI_TX_BUFFER_SIZE`, `TCP_CLI_TX_WINDOW_MSS`).
- **`TCPIP.c`:** keep `prvOpenTCPServerSocket()` and `prvGracefulShutdown()`, because `firmware.c` still calls them (D5). Add a comment that new servers must use `tcp_server`.
- **Comments:** replace the old `FREERTOS_SO_REUSE_LISTEN_SOCKET` comments in the three changed servers.

## 7. Targets

- [x] **T0 – Decisions D1–D7 recorded** (2026-12-04, section 5).
- [x] **T1 – Test script and baseline** (2026-12-04, section 8.1)**:**
  - Write `tcpsrv_test.py` (section "Scripts") and run it on the old firmware. Save the log in `logs/`.
  - Confirm that `TCPCommandConsole.c` (Middlewares) is not compiled.
  - *Accept:* the log shows defects 2.1, 2.2, 2.5 and the heap of 2.4 on the old firmware.
- [x] **T2 – Module and TCP CLI (2.1, 2.5, D1, D2, D4 takeover)** (2026-12-04, section 8.2)**:**
  - *Accept:* (a) `tcpsrv_test.py synabort 2008 200`: a normal connect works after 200 aborted connects. (b) 50 resets of the board, each with connect attempts with a 0.2 s timeout during the boot: after each boot, port 2008 accepts and `help` works. (c) 1 000 close-and-connect cycles with no delay: 1 000 of 1 000 on the first attempt. (d) A second client from another IP address gets a FIN or reset within 100 ms, and the first client still works. (e) A second client from the same IP address gets the session within 100 ms; the old client sees a close; the first command of the new session works.
  - The home rig has one host. For (d), use a second IP address on the host (an alias on the same interface, if permitted) or a second machine.
- [x] **T3 – TCP CLI buffers (2.2, 2.3)** (2026-12-04, section 8.3)**:**
  - *Accept:* (a) 100 sessions that end with `quit`: the first command of each next session gives the correct output. (b) The same with sessions that drop in the middle of a line. (c) An empty line as the first input of a session does nothing. (d) Lines of 59, 60, 61 and 500 characters: no crash, an error for lines that are too long, and the next command works.
- [x] **T4 – Buffer sizes (2.4, D3)** (2026-12-04, section 8.4; the log dump comparison moved to T5)**:**
  - *Accept:* the free heap (`sys-stats` over USB) during a TCP CLI session is at most 4 KB lower than without a session. A command with a long output (for example `task-stats`) is complete. A log dump gives the same data as before; record the time before and after.
- [ ] **T5 – Log dump, debug log and keep-alive (2.6, D4, D6)** (2026-12-04: implemented; (a2), (b), (c) and (a) without (d) pass; T2 check (d) passed 2026-12-05; (d) idle passed after the 2 s wake-up fix (17–18 s); **(d) during a log dump: not valid, and a 50 s data stall on all ports after the cable came back**; sections 8.5 and 10)**:**
  - *Accept:* (a) the T2 checks (a), (c), (d) and (e) pass on ports 2011 and 2020. (a2) `dump 1` to `dump 4` give the same byte counts and MD5 as in section 8.4; record the times. (b) The debug log server frees the port within 1 s after an idle client closes. (c) 20 messages sent while no client is connected: the next client gets the last 16, in order. (d) A pulled cable (or a host firewall rule that drops the traffic) frees each port within 20 s while the session is idle; record the times, also during a log dump.
- [x] **T6 – Regression and stress (R8, R10)** (2026-12-04, section 8.6)**:**
  - *Accept:* `netstress.py 1800 1530` with the stats over the TCP CLI: no halt, no lock-out, all TCP CLI reads work, heap minimum at least 32 KB. Datastream rates as in datastream_tcp 6.3, and the datastream reconnect test still passes with keep-alive 5 s. All CLI commands give the same output as before. Update `memory_layout.md` if the heap margin changed.
- [x] **T7 – Clean up** (2026-12-04: pointers added in datastream_tcp section 7 and in parameter_sets_qspi T7, after the rebase onto master `2af7cd9`)**:** add a pointer to this spec in the parameter_sets_qspi spec, next to the `cutsweep.py` work-around. Update the TCP CLI notes in datastream_tcp section 7 with a pointer to this spec.
- [x] **T8 – Follow-up specs, then close** (2026-12-04: [firmware_download.md](../../firmware_download/firmware_download.md) created; log dump items in section 9; folder moved to `specs/Done`)**:** create a new spec folder for the firmware download server (`firmware.c`, D5), with defect 2.6 and the facts of section 1. Record the log dump `\r` check (2.6) and the NUL byte of `dump 2` (8.4) as follow-ups in that spec or in their own one. Then move this folder to `specs/Done`.

## 8. Results

### 8.1 Baseline on the old firmware (T1)

Home rig, 2026-12-04. The firmware is master `efc7c0e` (the same code as this branch), built in this worktree and flashed with `jf.sh`. Logs: `logs/2026-12-04_baseline_*.log`.

| Test | Result | Defect |
|---|---|---|
| `heap` | Free heap 132 544 B with no session. 114 992 B after the connect (TX stream for the welcome text), 97 440 B after the first command (RX stream). **35 104 B for each session** (2 × 17 552 B). All of it returns after the close. | 2.4 confirmed |
| `synabort 2008 1`, `synabort 2011 1` | **One aborted connect locks the port.** Each later connect gets "refused". After 45 s more (longer than the 30 s hang protection), ports 2008, 2011 and 2020 still refuse. Port 2009 (datastream) works. | 2.1 confirmed; the cause is a reset in answer to the SYN-ACK |
| `bootstorm 2008 3` | Aborted connects every 20 ms during the boot (44 in 4.1 s): **3 of 3 boots left port 2008 locked.** | 2.1, the T7 case |
| `reconnect 2008 50`, `reconnect 2011 50` | 49 of 50 connects directly after a close are refused (each first attempt after the first cycle). | 2.5 confirmed |
| `reconnect 2020 50` | After the first client closed, port 2020 refused for more than 10 s (the test stopped). It stayed locked until the next reset. | 2.6 (debug log) confirmed |
| `second 2008`, `second 2011` | Client B is refused at once (reset), so the refusal is clear. Client A works. | 2.5 (as expected) |
| `quit 20` | 19 of 20 sessions after a `quit` session fail their first command ("Command not recognised"). | 2.2 confirmed |
| `drop 20` | 20 of 20 sessions after a session that dropped in the middle of a line fail their first command. | 2.2 confirmed |
| `emptyline` | (1) An empty first line runs the last command of the earlier session (`task-stats`, 979 bytes). (2) After a `quit` session, an empty first line runs the kept "quit" and **closes the new session**. | 2.2, and a new effect |
| `longline` | Lines of 59, 60, 61 and 500 characters: "Command not recognised", the next command works, no fault. | 2.3 not visible (see 2.3) |

Other T1 facts:
- `TCPCommandConsole.c` is compiled, but the linker removes its code (section 1).
- The script cannot send a SYN with no ACK (no raw sockets without root). The `synabort` mode (non-blocking connect, then close) shows the lock-out with one connect, so this is sufficient.

### 8.2 Module and TCP CLI (T2)

Home rig, 2026-12-04. Changes (not committed):
- New module `tcp_server.c/.h` (section 6).
- `TCPConsole.c`: the task uses the module. It also resets the input state at the start of each session (`prvResetSession()`, R4), because the takeover check (e) needs it. The overrun fix (2.3) stays for T3.
- `application_config.h`: the `TCP_SERVER_*` macros (D7) and the TCP CLI buffer macros (D3).
- The build has no warnings. Stack use: `tcp_server_open()` 72 bytes, the other functions 16–64 bytes. `[A] TCP CLI` has 242 free stack words after the tests.

Logs: `logs/2026-12-04_t2_*.log`.

| Check | Result |
|---|---|
| (a) `synabort 2008 200` | A normal connect works after 200 aborted connects (baseline: 1 aborted connect locked the port). **Pass.** |
| (b) `bootstorm 2008 50` | 0 of 50 boots left the port locked; `help` works after each boot (baseline: 3 of 3 locked). **Pass.** |
| (c) `reconnect 2008 1000` | 1 000 of 1 000 on the first attempt, slowest connect 1 ms (baseline: 49 of 50 refused). **Pass.** |
| (d) `second 2008 --src 10.1.22.102` | Client B from the second host address gets a FIN after 50–52 ms (3 of 3 runs). Client A still works. **Pass.** The user added the address with `sudo ip addr add 10.1.22.102/24 dev enp0s31f6`. |
| (e) `takeover 2008` | Client B (same IP) gets the welcome text after 60 ms. Client A sees a FIN. The first command of B works. **Pass.** |

Other results with the T2 firmware:
- Heap (`heap`): 150 096 B free with no session, 146 616 B after the connect, 146 072 B after `task-stats`. **4 024 B for each session** (baseline 35 104 B).
- The baseline heap test ran after a `probe 2020` that left the debug log port locked with its TX stream (17 552 B) still allocated. That is why the baseline free heap was 132 544 B, not about 150 000 B.
- `quit 20` and `drop 20`: 0 of 20 sessions failed their first command (baseline: 19 and 20).
- `emptyline`: an empty first line gives "Command not recognised", and the session stays open (baseline: it ran the old command, or closed the session after a `quit`). T3 decides if an empty line with no last command must give no output.

### 8.3 TCP CLI buffers (T3)

Home rig, 2026-12-04. Changes in `TCPConsole.c` (not committed), in addition to the session reset of T2:
- A character goes into `cInputString` only while `cInputIndex < cmdMAX_INPUT_SIZE - 1`, so the string always has its NUL.
- More characters set `xLineTooLong`. At the newline the line is dropped, and the CLI sends "Line too long. The maximum is 59 characters.".
- An empty line with no earlier command in the session gives no output.

Logs: `logs/2026-12-04_t3_*.log`.

| Check | Result |
|---|---|
| (a) `quit 100` | 0 of 100 sessions failed their first command. **Pass.** |
| (b) `drop 100` | 0 of 100 sessions failed their first command. **Pass.** |
| (c) `emptyline` | An empty first line gives no output, after a session that ran a command and after a session that ended with `quit`. The session stays open. **Pass.** |
| (d) `longline` | 59 characters: "Command not recognised". 60, 61 and 500 characters: "Line too long". The next command works each time, no fault. **Pass.** |

Regression checks:
- In one session, `task-stats` and then an empty line give the same 979-byte output. The repeat of the last command still works (R8).
- `takeover 2008` still passes.

### 8.4 Buffer sizes (T4)

Home rig, 2026-12-04, the T3 firmware. Logs: `logs/2026-12-04_t4_*.log`.

**TCP CLI (D3: RX 512 B / 1 MSS, TX 2048 B / 1 MSS):**
- `heap`: 150 096 B free with no session, 146 072 B with a session after `task-stats`. **4 024 B for each session**, below the 4 KB limit. **Pass.**
- `cliout 10`: `help` (1 362 B), `task-stats` (979 B) and `sys-stats` (234 B) give the same length in 10 of 10 runs, with the correct last line. **Pass.** An output larger than the TX buffer is also safe while the host reads: `FreeRTOS_send()` waits for space, up to `ipconfigSOCK_DEFAULT_SEND_BLOCK_TIME` (5000 ticks, 5 s). Only a host that stops reading for 5 s can get a cut output; the old 17 520-byte buffer had the same limit for longer outputs.

**Log dump, old code (port 2011 still uses `prvOpenTCPServerSocket()` and 12 × MSS buffers):**

| Command | Bytes | Time (3 runs) | Rate | MD5 (same in 3 of 3 runs) |
|---|---|---|---|---|
| `dump 1` (text, 8 channels) | 294 920 | 3 167–3 198 ms | 90 KB/s | `b24fb31d9f30f565c5a59d6eb9bd0288` |
| `dump 2` (text, 3 channels) | 110 598 | 1 197–1 200 ms | 90 KB/s | `fd47bb9c4672eb701c45b38d7ab890bd` |
| `dump 3` (binary, 8 channels) | 131 072 | 2 784–2 789 ms | 46 KB/s | `0dfbe8aa4c20b52e1b8bf3cb6cbdf193` |
| `dump 4` (binary, 3 channels) | 49 152 | 1 046–1 050 ms | 46 KB/s | `f4f35d60b3cc18aaa6d8d92f0cd3708a` |

- The home rig has no ANA board, so the logger buffer holds only zeros. The MD5 values then check the length and the format, not real data.
- The rate is limited by the number of sends: each value is one `FreeRTOS_send()` of 4 or 8 bytes, about 85–97 µs for each call. The TX buffer size is not the limit, so the smaller D3 buffer (4096 B / 2 MSS) is not expected to make the dump slower. T5 measures it.
- `dump 2` sends `"\n"` with a length of 2, so it puts a NUL byte after each channel block. This is a follow-up item for the log dump, like the `\r` check of 2.6.

### 8.5 Log dump, debug log and keep-alive (T5)

Home rig, 2026-12-04. Changes (not committed):
- `logger.c` (log dump): uses `tcp_server`, with the D3 buffers (`LOG_DUMP_*` macros: RX 256 B / 1 MSS, TX 4096 B / 2 MSS). A receive timeout (0) no longer gives "LENGTH ERROR"; only 1 byte or more than 2 bytes do. During a dump (up to about 3 s), the task does not call `tcp_server_poll()`, so a waiting client is handled when the dump ends.
- `TCPDebugLog.c` (debug log): uses `tcp_server`, with the D3 buffers (`TCP_DEBUG_LOG_*` macros: RX 256 B, TX 2048 B, 1 MSS each). The task waits 50 ms on the queue, then reads and drops the client bytes (a closed client shows here) and calls `tcp_server_poll()`. `print_debug()` drops the oldest message when the queue is full (D6), and copies the text with `snprintf(..., "%s", ...)` (the text was used as a format string before).
- `TCP_DEBUG_LOG_TEST` (default 0) adds the CLI command `debug-test N` for check (c). The tests below used a build with 1. The board now runs the build with 0.
- `FreeRTOSIPConfig.h`: `ipconfigTCP_KEEP_ALIVE_INTERVAL` 20 → 5 (D4).
- No build warnings. Free stack after the tests: `[A] Log Dump` 103 of 512 words, `[A] TCP DEBUG C` 419 of 1024 words.

Logs: `logs/2026-12-04_t5_*.log`.

| Check | Result |
|---|---|
| (a) T2 (a) `synabort 2011 200`, `synabort 2020 200` | A normal connect works after 200 aborted connects on each port. **Pass.** |
| (a) T2 (c) `reconnect 2020 1000`, `reconnect 2011 300` | 1 000 of 1 000 and 300 of 300 on the first attempt. **Pass.** |
| (a) T2 (d) second client from another IP (2026-12-05, `logs/2026-12-05_t5_second.log`) | Client B from 10.1.22.102 gets a FIN after 49–50 ms on 2008, 2011 and 2020. Client A continues: on 2011 `dump 4` gives 49 152 B after B; on 2020 the session stays open. **Pass.** (The first try on 2026-12-04 gave error 99: a board reset drops the link, and the host then removes the manual address.) |
| (a) T2 (e) `takeover 2011`, `takeover 2020` | Client B gets the session, client A gets a FIN. **Pass.** |
| (a2) `dump 1` to `dump 4` | The same bytes and MD5 as with the old code (8.4) in 3 of 3 runs; the same times (`dump 1` 3 189–3 202 ms, `dump 3` 2 789–2 796 ms). **Pass.** |
| (b) debug log frees the port after an idle client closes | `reconnect 2020 1000` passes, slowest connect 52 ms (baseline: the port stayed locked). **Pass.** |
| (c) `dbgqueue 20` (also 5 and 40) | 20 messages: the next client gets messages 4–19 (16), in order. 40: 24–39. 5: 0–4. **Pass.** |
| (d) cable pull, `keepalive --src 10.1.22.102` (2026-12-05, `logs/2026-12-05_t5_keepalive.log`) | Idle sessions on 2008, 2011 and 2020; cable out for 8.2 s; the host removed 10.1.22.102. The ports were free **71.3–71.8 s** after the pull. **Fail** (limit 20 s). Cause: see below. |
| (d) again, with `tcpMAXIMUM_TCP_WAKEUP_TIME_MS` 2000 (2026-12-05, `logs/2026-12-05_t5_keepalive_wake2s.log`) | The same test; cable out for 10.8 s. The ports were free **16.9–18.0 s** after the pull. **Pass.** |
| (d) during a log dump, `keepalivedump --src 10.1.22.102` (2026-12-05, `logs/2026-12-05_t5_keepalive_dump.log`) | Dumps one after the other on 2011; the pull came 29 ms after the last data; cable out for 7.9 s. **Not valid, and a new fault:** see below. |

**Cause of the (d) result:** the stack checks the keep-alive of an idle socket only when the socket timer expires. With no data to send, `prvTCPNextTimeout()` sets that timer to `tcpMAXIMUM_TCP_WAKEUP_TIME_MS` (20 000 ms, `FreeRTOS_TCP_IP.h`). So the first probe comes up to 20 s after the last traffic, and each of the next three probes comes about 20 s later, not 3 s later. The stack closes the session at the check after the fourth probe: about 60–80 s in total. The estimate of about 17 s in D4 did not include this timer. The macro has `#ifndef`, so `FreeRTOSIPConfig.h` can set a lower value.

**Fix (decided 2026-12-05):** `FreeRTOSIPConfig.h` sets `tcpMAXIMUM_TCP_WAKEUP_TIME_MS` to 2000. Each idle connected socket now wakes once in 2 s. The probes come about 4.5 s apart, and the measured time is 17–18 s.

**Cable pull during a log dump (open):**
- The result "port 2011 free 9.1 s after the pull" is not valid. During a dump the log dump task does not call `tcp_server_poll()` (section 9), so a new connect waits in the listen backlog with no FIN. The test counts that as "free".
- After the cable came back, **for about 50 s no TCP port sent data**: 2008 and 2020 sent no welcome text, 2009 gave no reply to a request, and `dump 1` gave 0 bytes. The connects worked (SYN-ACK), and ping worked (the first reply took 1 044 ms).
- The board did not halt. The heap was normal, and the network buffers were 56 free (minimum 52). About 60 s after the link came back, all ports worked again with no reset: probes, 20 datastream reconnects, `dump 1` with the same MD5, and `PAR:R`.
- The idle cable pulls did not show this: the ports gave the welcome text 6 s after the link came back.
- Facts for the cause: the dump loop in `logger.c` does not check `lSent`, so after the loss it continues to call `FreeRTOS_send()` for all the values. Each call can wait up to 5 s while the TX buffer is full. The stall stops other tasks (TCP CLI, datastream), so a shared resource is probably involved (IP task, TX descriptors or network buffers). The cause is not found.

### 8.6 Regression and stress (T6)

Home rig, 2026-12-04, the normal build (`TCP_DEBUG_LOG_TEST` 0). DSHub on the host was stopped first, because it held port 2009. Logs: `logs/2026-12-04_t6_*.log`.

**Datastream (`tcptest.py`), compared with datastream_tcp 6.3 (home rig):**

| Test | datastream_tcp 6.3 | This build (keep-alive 5 s) |
|---|---|---|
| `reconnect 1000` | 1 000 of 1 000 | **1 000 of 1 000** |
| `second` | closed after 50 ms; first client works | closed after 49 ms; first client works |
| `secondbusy 30` | 30 of 30 in 50 ms; 11 077 replies, 0 errors | 30 of 30 in 50 ms (max 50 ms); 7 778 replies, 0 errors |
| `pipe 96` (5 runs) | 9 900–11 600 reads/s | 10 519–10 852 reads/s, no gap > 5 ms |
| `pipe 500` (3 runs) | 10 700–10 900 reads/s | 11 041–11 392 reads/s, no gap > 5 ms |
| `single 2000` | 1 579–1 637 reads/s | 1 995 reads/s |

The `secondbusy` reply count depends on the test time used by the 30 refusals, not on the rate; it has 0 errors. **Pass.**

**Stress (`netstress.py 1800 1530`, stats over the TCP CLI), compared with datastream_tcp 6.4:**

| Result | 6.4 run 1 (old TCP CLI) | 6.4 run 2 (stats over USB) | This build (stats over the TCP CLI) |
|---|---|---|---|
| CM4 halts | none | none | **none** |
| TCP connections / errors | 180 / 0 | 180 / 0 | 180 / **0** |
| TCP register reads | 3 892 224 | 4 058 976 | 4 285 920 |
| Ping lost | 0.15 % | 0.15 % | 0.24 % |
| TCP CLI stats reads | refused after the first read | — | **86 of 86** |
| Minimum free heap | 27 616 B | 62 192 B | **58 688 B** |
| Minimum free network buffers | 0 | 0 | 0 |

- The TCP CLI worked for all the test, also during the UDP flood after 1530 s. With the old code it refused connections after the first read (2.4 and 2.1).
- The heap minimum with a TCP CLI session is now 58 688 B, 3.5 KB lower than the USB method of run 2. This agrees with the 4 KB of a session (8.4). The margin of 32 KB (memory_layout R6) is met.
- The network buffer failures (190 247) come from the UDP bursts and the ping flood, as in M3, M4 and 6.4. They are not a TCP server effect.

**CLI output (`logs/2026-12-04_t6_cliout.log`):** `help`, `PAR:R 0 i`, `PAR:R 1 f`, `REG:R 0 i`, `STATE:GENERAL`, `STATE:GENERAL:S`, `ip-config`, `ADC:STORE` and an unknown command give the same text on the TCP CLI and on the USB console. The command code is not changed; only the TCP transport is. `task-stats` and `sys-stats` are complete (section 8.4, `cliout`). **Pass.**

**memory_layout.md:** the R6 heap minimum (65 184 B, USB method) does not change. Its note that a TCP CLI session takes about 37 KB is now wrong, so it now points to this section.

## 9. Follow-ups (not in this spec)

- **Firmware download server:** [firmware_download.md](../../firmware_download/firmware_download.md) (T8, D5). Important: its flash range is the running image.
- **Log dump (`logger.c`):**
  - The check `!(cInputBuffer[1] == '\n') || (cInputBuffer[1] == '\r')` refuses `\r` (wrong brackets, 2.6).
  - `dump 2` sends `"\n"` with a length of 2, so a NUL byte follows each channel block (8.4).
  - A dump sends one value with each `FreeRTOS_send()` (about 90 µs each, 46–90 KB/s). Values collected into larger sends would make a dump much faster.
  - During a dump (up to about 3 s), a waiting client is not handled (8.5).
- **Old pattern still in `TCPIP.c`:** `prvOpenTCPServerSocket()` and `prvGracefulShutdown()` stay for `firmware.c` only.

## 10. Tests to do

The other T5 checks passed on 2026-12-05 (section 8.5). This check is not done:

1. **Cable pull during a log dump (T5 (d)).** First find and fix the 50 s data stall of section 8.5 (follow-up in section 9). Then make the log dump poll or end the dump when the client is lost, so that the test can see when the port is free.
   - Add the second address to the host (a board reset or a cable pull removes it): `sudo ip addr add 10.1.22.102/24 dev enp0s31f6`
   - Run `tcpsrv_test.py keepalivedump --src 10.1.22.102`, then pull the cable for 3–5 s when the script tells you.
   - *Accept:* port 2011 is free within 30 s, and all the other ports send data within 10 s after the cable comes back.

## Scripts

The scripts for this spec are in this folder. Their run logs are in `logs/`, with dated file names. They use the home rig: board 10.1.22.208, host 10.1.22.101, USB console `/dev/serial/by-id/usb-STMicroelectronics_SCE2-bCC_235689BC5566-if00`, J-Link for flash and reset.

- `tcpsrv_test.py MODE [PORT] [N]`: the tests of this spec. Modes `probe`, `reconnect`, `second` (`--src IP` binds client B to another host address), `takeover`, `synabort` (non-blocking connect, then close at once: the host answers the SYN-ACK with a reset), `bootstorm` (J-Link reset, `synabort` connects during the boot, then a check), `quit`, `drop`, `emptyline`, `longline`, `heap` (free heap from the USB console), `cliout` (CLI output lengths), `dbgqueue` (debug log queue), `keepalive` (silent loss with a cable pull), `keepalivedump` (the same, during log dumps on 2011) and `dump` (log dump bytes, time and MD5). See the script header.
- `jf.sh`: builds CM7 and CM4 (Release_Combined) in the checkout that holds the script, then flashes with the J-Link. A new worktree has no `Release_Combined` makefiles: copy `makefile`, `*.mk` and `objects.list` from the main checkout and change the absolute paths to the worktree path.
- `con.py`: USB console client (used by `tcpsrv_test.py heap` and `netstress.py --usb`).
- `netstress.py SECONDS [FLOOD_AT] [--usb]` and `stats.py`: copies from [datastream_tcp](../datastream_tcp/), for T6.
