# Spec: TCP data stall after a cable pull during a log dump

**Status:** done 2026-12-05 and moved to `specs/Done`. T0–T4 pass (section 7).

Read first: [tcp_servers.md](../tcp_servers/tcp_servers.md), sections 8.5 and 10.

## 1. Context

The tcp_servers spec (master `0500917`) found this fault: a cable pull during a log dump on port 2011 stops all TCP data from the board for about 50–60 s. During that time:
- 2008 (TCP CLI) and 2020 (debug log) accept a connection but send no welcome text;
- 2009 (datastream) accepts a request but sends no reply;
- SYN-ACK, FIN and ping replies still work;
- the board does not halt, and it recovers with no reset.

The open T5 check of tcp_servers (section 10) cannot pass until this is fixed.

## 2. Diagnosis (2026-12-05, home rig)

Tools (this folder):
- `eth-stats`, a diagnostic CLI command (`NetworkInterface.c`, `TCP-related-CLI-commands.c`): the TX DMA ring, the TX descriptor semaphore, DMA registers, link and network-up state, free network buffers and the IP task queue level.
- `stallwatch.py`: about every 2 s, `eth-stats` and `task-stats` on the USB console and probes of 2008 and 2009.
- A host capture with tcpdump, made by the user, and `pcapsum.py` to list it. The listing of the stall window is `logs/2026-12-05_repro2_pcap.txt` (the raw 13 MB capture is not kept).

Reproduction: `tcpsrv_test.py keepalivedump --src 10.1.22.102`, cable out for 12 s. Logs: `logs/2026-12-05_repro1_*`, `logs/2026-12-05_repro2_*`.

| Time | Event (repro 2) |
|---|---|
| 12:49:12 | Cable pulled during a dump. |
| 12:49:24 | Cable back. From now on, 2008 sends no welcome text and 2009 sends no reply. |
| 12:49:30, 12:49:45 | The board retransmits **64 segments of 9 B** each on the lost 2011 connection (to 10.1.22.102). |
| about 12:50:10 | The lost 2011 connection closes. |
| 12:50:11 | The first welcome text on 2008. All ports work again. |

Facts:
- **The Ethernet driver is not the cause.** During the stall the TX ring is empty and moves, the TX semaphore is 16 of 16, the DMA shows no error, the network is up, and the IP task queue is empty.
- **The TCP data of other sockets is not sent.** The capture shows that the board acknowledges the 2009 request and the task reads it, but the reply is not sent. The FIN of the same connection is sent.
- **The log dump sends one value in each `FreeRTOS_send()` call** (9 B for `dump 1`). While the link works, each call becomes its own TCP segment (24 821 segments of 9 B in 2 s).
- **FreeRTOS+TCP has one pool of TCP segment descriptors for all sockets:** `ipconfigTCP_WIN_SEG_COUNT` is 64. A segment stays in use until the peer acknowledges it.
- When the peer is lost, the unacknowledged 9-byte segments of the dump connection take all 64 descriptors (575 B in flight = 64 × 9 B). No other socket can then put data into a segment. The FIN and the SYN-ACK need no descriptor, so they still work.
- The stall ends when the lost connection closes (retransmit limit) and frees its descriptors: about 60 s after the pull.
- **The board did not detect the cable pull.** `eth-stats` showed `link 1` and `netup 1` while the cable was out for 12 s, so the stack never went to "network down".

Conclusion: **the cause is the many small writes of the log dump together with the shared pool of 64 segment descriptors.** Any connection that sends many small writes and then loses its peer can do the same. The datastream server can also do this, because it sends one 8-byte reply for each request of a pipelined write.

## 3. Requirements

| ID | Requirement |
|---|---|
| R1 | A lost client on one server does not stop the TCP data of the other servers for more than 10 s after the cable comes back. |
| R2 | The log dump ends a dump when a send fails, and frees the port within 30 s after a cable pull (tcp_servers section 10). |
| R3 | The log dump output (bytes and MD5 of `dump 1` to `dump 4`) does not change. |
| R4 | The heap minimum stays at least 32 KB (memory_layout R6). |
| R5 | The diagnostic `eth-stats` command is removed or kept, as decided (D4). |

## 4. Design options

See section 5.

## 5. Decisions for the user

### D1 – Log dump sends

| Option | Description |
|---|---|
| A | Collect the values in a buffer (for example 1 KB) and send the buffer when it is full and at the end. About 3 segments in flight instead of 64, and a faster dump. Check `lSent` and end the dump when a send fails. |
| B | Only check `lSent` and end the dump when a send fails. The 64 segments stay in use until the connection closes, so R1 is not met. |

### D2 – Protection for other small-write servers

| Option | Description |
|---|---|
| A | Raise `ipconfigTCP_WIN_SEG_COUNT` (for example 64 → 128). More margin for all sockets; costs about 4 KB of heap for each 64 descriptors (to be measured). It does not prevent the fault, it only needs more small writes to cause it. |
| B | Also collect the datastream replies of one request write into one send (datastream library change, needs a new library version). |
| C | No change now; record it as a follow-up. |

### D3 – The board does not see a cable pull

| Option | Description |
|---|---|
| A | Find out why the PHY link check did not report the 12 s link loss, in this spec. |
| B | Record it as a follow-up spec. |

### D4 – The diagnostic `eth-stats` command

| Option | Description |
|---|---|
| A | Keep it (it costs no RAM; it is useful for later network faults). |
| B | Remove it when this spec is finished. |

### Decisions recorded (2026-12-05)

| ID | Decision |
|---|---|
| D1 | **A:** the log dump collects the values in a 1 KB chunk (`LOG_DUMP_SEND_CHUNK`) and ends the dump at the first failed or short send. |
| D2 | **A:** `ipconfigTCP_WIN_SEG_COUNT` 64 → 128. **Follow-up:** batch the datastream replies of one request write into one send (datastream library). |
| D3 | **B:** follow-up spec for the missed link loss. |
| D4 | **Keep, with a switch:** `ETH_DIAG_CLI` in `FreeRTOSIPConfig.h` (0 = off, the default; 1 = the `eth-stats` command). **Changed 2026-12-05: dropped.** Master got the network_interface spec (FreeRTOS+TCP V4.4.2, new driver) during this work. Its `NET:STAT` command (switch `NI_TEST`) shows the same ring, semaphore, register and buffer data, so `eth-stats` and `ETH_DIAG_CLI` are removed. |

## 6. Targets

- [x] **T0 – Reproduce and find the cause** (2026-12-05, section 2).
- [x] **T1 – Decisions D1–D4 recorded** (2026-12-05).
- [x] **T2 – Implement D1, D2 and D4** (2026-12-05, section 7.1)**.**
  - *Accept:* no new build warnings; `dump 1` to `dump 4` give the same bytes and MD5 as in tcp_servers 8.4; heap minimum at least 32 KB.
- [x] **T3 – Cable test (tcp_servers section 10)** (2026-12-05, section 7.2)**.**
  - *Accept:* `keepalivedump`: port 2011 is free within 30 s after the pull, and 2008 and 2009 send data within 10 s after the cable comes back.
- [x] **T4 – Regression and close** (2026-12-05, section 7.3)**:** `tcpsrv_test.py` probe, reconnect, synabort and takeover on 2008, 2011 and 2020; `tcptest.py reconnect 1000` and `pipe 96`; update tcp_servers section 10 and 8.5; follow-ups in section 8.

## 7. Results

### 7.1 Changes (T2)

- `logger.c`: the dumps write into `xDumpWriter`, a static 1 KB chunk (`LOG_DUMP_SEND_CHUNK` in `application_config.h`). A full chunk and the rest at the end go out in one `FreeRTOS_send()` each. The first failed or short send ends the dump (`lSent` < 0), and the session then closes. The loops stop when a send failed.
- `FreeRTOSIPConfig.h`: `ipconfigTCP_WIN_SEG_COUNT` 64 → 128.
- `NetworkInterface.c` and `TCP-related-CLI-commands.c`: `uxETH_DiagPrint()` and the `eth-stats` command, only with `ETH_DIAG_CLI` 1. Used for the diagnosis; removed after the rebase (D4 changed).
- No new build warnings.

| Check | Before | After |
|---|---|---|
| `dump 1` (bytes, MD5) | 294 920 B, `b24fb31d…` | the same, 2 of 2 runs |
| `dump 2` | 110 598 B, `fd47bb9c…` | the same |
| `dump 3` | 131 072 B, `0dfbe8aa…` | the same |
| `dump 4` | 49 152 B, `f4f35d60…` | the same |
| `dump 1` time | 3 167–3 202 ms | **392 ms** |
| `dump 3` time | 2 784–2 796 ms | **41–42 ms** |
| Free heap (TCP CLI session) | 150 176 B | 146 064 B (−4 112 B for 64 more segment descriptors); minimum 140 632 B |
| RAM (`.bss`) | 247 580 B | 248 612 B (+1 036 B, `xDumpWriter`) |

**CM4 image 65 KB smaller (not a regression):** `logger_buff` (64 KB, `static` in `logger.c`) is never written by any code; only the dumps read it. The master build kept it as an all-zero read-only array in flash. With the new dump code the compiler removed it, because every read gives 0. The dump output is the same. So the dumps always send zeros, on every rig: the logger does not fill its buffer (follow-up, section 8). Before, this was thought to be an effect of the home rig with no ANA board.

### 7.2 Cable test (T3)

`keepalivedump --src 10.1.22.102` with `stallwatch.py` (build with `ETH_DIAG_CLI` 1). Cable out for 9.9 s. Logs: `logs/2026-12-05_fix1_*`.

| Result | Before (repro 2) | After |
|---|---|---|
| 2008 welcome and 2009 reply after the cable came back | after about 50 s | **at the first check (0 s)** |
| Port 2011 free after the pull | not valid (backlog) | 11.1 s; a new client got a full `dump 1` |

**Again after the rebase onto master `3033ac0` (FreeRTOS+TCP V4.4.2, new driver), 2026-12-05:** cable out for 11.5 s; 2008 and 2009 sent data at the first check after the cable came back (2 s); port 2011 free after 12.7 s; then a full `dump 1` with the same MD5. Logs: `logs/2026-12-05_fix2_*`, `logs/2026-12-05_rebased_checks.log` (dumps, reconnect, synabort, datastream: all pass; free heap 133 600 B, lower because of the new stack in master).

**Pass.** The dump ends at the first send that times out (5 s), and the session closes, so the descriptors are free again. While the cable was out, the TX ring and the descriptors stayed normal.

### 7.3 Regression (T4)

`logs/2026-12-05_t4_regression.log`, the same build:
- `probe`, `reconnect 100`, `synabort 50` and `takeover` on 2008, 2011 and 2020: all pass (0 first-attempt failures; after 50 aborted connects a normal connect works; client B takes over, client A gets a FIN).
- `dump 1` after the tests: same bytes and MD5.
- Datastream: `reconnect 1000` 1 000 of 1 000; `pipe 96` 9 840–10 973 reads/s, no gap > 5 ms; `single 1000` 1 621 reads/s (as in datastream_tcp 6.3).
- Network buffers minimum 52 of 64.

The final build (`ETH_DIAG_CLI` 0) is on the board: `dump 3` same MD5; free heap 146 080 B.

Not checked: the fault on master `2af7cd9` (the plan was to confirm that it is old). It is not necessary: master has the same one-send-per-value dump and the same 64 descriptors, so the mechanism is the same.

## 8. Follow-ups (not in this spec)

- **Datastream replies (D2):** batch the replies of one request write into one send, in the datastream library (`dsTCP.c`), so a client lost during a pipelined write does not hold many descriptors.
- **Missed link loss (D3):** with the cable out for 9–12 s, `eth-stats` showed `link 1` and `netup 1`; the stack never went to "network down". Probable cause (from the network_interface work): while frames arrive, `xPhyCheckLinkStatus()` (`phyHandling.c`) reads the PHY only every `ipconfigPHY_LS_HIGH_CHECK_TIME_MS` (15 000 ms default, not set in `FreeRTOSIPConfig.h`), so a pull shorter than about 15 s can go unseen. Decide if a shorter check time is necessary.
- **`logger_buff` is never written (7.1):** the log dumps always send zeros. Find out where the logger must fill the buffer (logger task, ADC store), or remove the log dump.

## Scripts

- `stallwatch.py SECONDS`: watch the board during a cable pull (see section 2).
- `pcapsum.py FILE [FROM] [TO]`: list the packets of a tcpdump capture.
- `tcpsrv_test.py`, `con.py`, `jf.sh`: copies from [tcp_servers](../tcp_servers/); `keepalivedump` is the reproduction.
