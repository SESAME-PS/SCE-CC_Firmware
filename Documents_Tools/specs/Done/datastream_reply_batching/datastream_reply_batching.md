# Spec: datastream TCP reply batching

**Status:** Done 2026-12-06 (created 2026-12-05, from follow-up D2 of [dump_cable_stall](../dump_cable_stall/dump_cable_stall.md), section 8). Branch `ds/reply-batching`, from master `bf13bbe`. Decisions DB1–DB3: (a), (a), (a).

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

## 3. Decisions (chosen by the user 2026-12-05: DB1 a, DB2 a, DB3 a)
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
| T6 | `edgecases.py 50`: requests cut at random byte positions; a system command in the middle of a batch | — | 0 wrong replies; the replies before the system command go out first |
| T5 | Loss check: `losscheck.py LABEL -- segcount.py K R` for K = 1, 96, 200, 500, and a soak of 3000 writes of 96 | — | each reply correct (status, address, sequence); no `sys-stats` loss or error counter changes; no ping loss |

Test tools (in this folder):
- `segcount.py K [R]`: T1 without a capture. It counts the reply segments of each write with the Linux `TCP_INFO` counter `tcpi_data_segs_in` (no sudo). It also checks each reply: status 1, the address of its request, in sequence. A missing, extra or wrong reply gives `RESULT FAIL`.
- `losscheck.py LABEL -- COMMAND`: reads `sys-stats` before and after COMMAND, and runs `ping -i 0.2` during it. Any change of a loss or error counter (RX lost, no buffer, queue, missed, RBU, TX time-outs and failures, DMA, MAC, restarts, link down, buffer failures), any ping loss or a failed COMMAND gives `LOSSCHECK FAIL`.
- `t2_lost.py [K] [SECONDS]`: T2. A datastream client from local port 45009 sends K requests in one write. A host rule drops all its replies, so for the board the client is lost. The script sends `help` on the TCP CLI each second and prints the time with no reply. Host rule (sudo, added by the user):
  `iptables -I INPUT -p tcp -s 10.1.22.208 --sport 2009 --dport 45009 --tcp-flags PSH PSH -j DROP`
  It drops only data segments (PSH), so the connect works. Remove it with `-D` in place of `-I`.
- `compare.py BEFORE.log AFTER.log`: a before → after table of the T1/T5 runs.

## 5. Targets
- [x] **B0 – Confirm.** Run T1 and T2 on master. Record the results. *Done 2026-12-05, master `bf13bbe`; see section 7.*
- [x] **B1 – Batching in `dsTCP.c`** (DB1, DB2). *Accept:* T1 and T3 pass. *Done 2026-12-05; see section 7.*
- [x] **B2 – Lost client check.** *Accept:* T2 passes. *Done 2026-12-05; see section 7.*
- [x] **B3 – Library release 0.3.6.0** in the submodule (not pushed without the user). *Accept:* the documents are updated; the ESP32 build compiles; T4 passes. *Done 2026-12-06; see sections 7 and 8.*

## 6. Files
Library (submodule branch `ds/reply-batching`): `src/dsTCP.c`, `include/ds_default_config.h`, `CHANGELOG.md`, `README.md`, `USER_INTEGRATION_GUIDE.md`.

Scripts in this folder: `segcount.py` (T1, reply check), `losscheck.py` (loss check around a test), `t2_lost.py` (T2), `edgecases.py` (T6), `compare.py` (before → after table), `stflash.sh` (ST-LINK flash, work rig), and copies of `tcptest.py`, `tcpsrv_test.py`, `netstress.py`, `con.py`, `jf.sh` (J-Link, home rig), `pcapsum.py`.

## 7. Results

### B0 – master `bf13bbe` (2026-12-05)
Logs: `logs/2026-12-05_b0_t1_t3_master.log`, `logs/2026-12-05_b0_losscheck_master.log`, `logs/2026-12-05_b0_soak_master.log`, `logs/2026-12-05_b0_t2_master.log`.

| Test | Result on master |
|---|---|
| T1 | **Confirmed.** Each write gives one reply segment for each request: K = 96 → 96 segments, K = 200 → 200, K = 500 → 500 (every write the same). |
| T2 | **Confirmed.** After the lost client's write of 200 requests, the TCP CLI got no reply for about 12 s (11 commands with no reply in 1 s). Then the 11 delayed replies came in one block (16 262 bytes): no CLI data was lost, only delayed. Port 2009 worked again after the stall (T5 run after T2: PASS). |
| T3 | `pipe 96 5`: 9 256–10 021 reads/s; `pipe 500 3`: 10 118–10 368 reads/s; `single 2000`: 1 682 reads/s; `reconnect 200`: 200 of 200. |
| T5 | PASS for K = 1, 96, 200, 500: 0 reply errors, 0 counter changes, no ping loss. Soak 3000 × 96 (288 000 replies, 3 min): 0 reply errors, 0 counter changes, ping 871 of 871. |

Note: the stall in T2 is about 12 s, not the 60 s of dump_cable_stall. In this test the host link stays up, and only the data of one client is dropped.

### B1 – batching in `dsTCP.c` (2026-12-05)
Change (DB1 a, DB2 a, DB3 a):
- One receive reads all the bytes in the RX buffer into a static request block of `DS_TCP_BATCH_MAX` requests (`DS_TCP_TX_BUFFER_SIZE / DATASTREAM_OUTPUT_SIZE` = 128). It waits only for the first byte, so a single request has no delay (R2).
- The task processes each complete request and collects the replies in a static reply block. Then one send sends all of them. The start of an incomplete request stays for the next read.
- Before a system command, the task sends the replies that wait, because `RESET_FIRMWARE` resets the device at once. If that send fails, the task still processes the command (see F1 below).
- `dsTCPSendAll()` sends the rest of a partial send. A failed send, or a send that takes no data, ends the connection (before: a short send was ignored, and that misaligned the replies).
- Size (CM4): text 213 556 → 213 708 B (+152), bss 248 644 → 250 692 B (+2 048, the two blocks). CM7: no change. No new warnings.

Logs: `logs/2026-12-05_b1_losscheck.log`, `logs/2026-12-05_b1_t3.log`, `logs/2026-12-05_b1_soak.log`, `logs/2026-12-05_b1_edgecases.log`.

T1 and T5, before → after (`compare.py`):

| K | reply segments | reads/s | reply errors | loss check |
|---|---|---|---|---|
| 1 | 1 → 1 | 1291–2423 → 1113–2583 | 0 → 0 | PASS → PASS |
| 96 | 96 → 1 | 8879–9702 → 87023–107060 | 0 → 0 | PASS → PASS |
| 200 | 200 → 3 | 9361–9993 → 84716–137721 | 0 → 0 | PASS → PASS |
| 500 | 500 → 8 | 10208–10514 → 97829–149604 | 0 → 0 | PASS → PASS |

| Test | master | B1 |
|---|---|---|
| T3 `pipe 96 5` | 9 256–10 021 reads/s | 76 492–116 576 reads/s |
| T3 `pipe 500 3` | 10 118–10 368 reads/s | 135 283–148 639 reads/s |
| T3 `single 2000` | 1 682 reads/s | 1 719 reads/s |
| T3 `reconnect 200` | 200 of 200 | 200 of 200 |
| `secondbusy 20` | — | 20 of 20 refused, 50 ms; first client 0 errors |
| T5 soak 3000 × 96 | 0 errors, ping 871/871, 0 counter changes | 0 errors, ping 746/746, 0 counter changes |
| T6 split, 50 × 96 | — | 0 wrong replies |
| T6 system command in a batch | — | 96 replies in sequence, 2 reply segments |

### B2 – lost client (2026-12-05)
Logs: `logs/2026-12-05_b2_t2.log`, `logs/2026-12-05_b2_t2_k500.log`.

| T2 | master | B1 build |
|---|---|---|
| Lost client, K = 200 | TCP CLI: no reply for about 12 s (11 commands) | 0 commands with no reply in 60 s; first byte after 0.4–1.1 ms |
| Lost client, K = 500 | — | 0 commands with no reply in 40 s |
| Port 2009 after the test (T5) | PASS | PASS |

### B3 – library release 0.3.6.0 (2026-12-05)
- Submodule branch `ds/reply-batching` (local, not pushed), from `ac111b7`.
- `CHANGELOG.md`: new entry 0.3.6.0 (the earlier "Unreleased" documents note is part of it).
- `README.md`, `USER_INTEGRATION_GUIDE.md`: status v0.3.6.0; the `DS_TCP_TX_BUFFER_SIZE` row says that it also sets the reply batch (static RAM 2 × size); new section "TCP Clients: Pipelined Requests" with the measured before → after table; a note in the README packet section.
- `ds_default_config.h`: comment at `DS_TCP_TX_BUFFER_SIZE` (no value change).
- ESP32 (R5): a copy of the project `~/esp/projects/tcp_server` (Xtensa, ESP-IDF v5.5.2) builds with the library `ac111b7` and with the new `dsTCP.c` and `ds_default_config.h`. 0 warnings in both builds. Log: `logs/2026-12-05_b3_esp32_build.log`. Not run on an ESP32.

## 8. Merge check (REGRESSION.md Base and Network)
Final build: master `bf13bbe` + datastream work tree (0.3.6.0, not committed), clean build. Base and N1–N5 on the home rig (Portenta, J-Link, no ANA board); N6 on the work rig.

| # | Result | Log |
|---|---|---|
| B1 | Clean build, no errors. Warnings: CM7 6, CM4 44, the same list as master. Size CM4: text 213 556 → 213 708 B, bss 248 644 → 250 692 B; CM7 no change. | `logs/2026-12-05_merge_base.log` |
| B2 | Boot (uptime 15 s), then ping 100 of 100. | same |
| B3 | No error counter above 0 after the boot. Stacks after boot: `[DS] TCP` 53 of 128 words free (41 %). After N5: `[DS] TCP` 41 of 128 (32 %). `[DS] UDP` 25 of 128 (20 %) after N5: below 25 %, but the same known item as in udp_request_bursts (`dsUDP.c` is not changed here). | same, `logs/2026-12-05_merge_n5_netstress.log` |
| B4 | Test switches off (`TESTING` 0, `NI_TEST` and `FLASH_STORE_CUT_TEST` commented out, `TCP_DEBUG_LOG_TEST` 0). | — |
| N1 | `reconnect` 2008, 2011, 2020: 100 of 100 first attempts on each port. | `logs/2026-12-05_merge_n1_n4.log` |
| N2 | `synabort 2008 200`: the normal connect after it works (1 ms). | same |
| N3 | `cliout 20`: output lengths constant (help 1362, task-stats 979, sys-stats 468). `quit 20`: 0 of 20 failed first commands. | same |
| N4 | `reconnect 200`: 200 of 200. `pipe 96 5`: 75 136–117 838 reads/s. `single 2000`: 1 843 reads/s. | same |
| N5 | `netstress.py 1800 1530 --usb`: no halt, 0 errors, UDP 4 768 of 4 768 bursts complete, ping loss 1 of 359 929 (0.0003 %), minimum free heap 119 480 B, no loss counter above 0. | `logs/2026-12-05_merge_n5_netstress.log` |
| N6 | **Pass, on the work rig** (Portenta with the ANA board, ST-LINK; final build flashed with `stflash.sh`). Cable pull of about 20 s during `netstress.py 360 --usb` (2026-12-06). The TCP stream had errors during the pull and ran again from about 90 s. After the run: `link down` 1 → 2, free network buffers 48 (all back), 0 buffer failures, 0 RX losses, 0 TX time-outs, ping 20 of 20, T1 loss check PASS, UDP 2011 96 of 96 replies. Note: the host port also lost its carrier, so the ping and UDP threads of `netstress.py` stopped at the pull (host script limit). The checks after the run cover them. A first attempt on the home rig (2026-12-05) had no pull during the run. | `logs/2026-12-06_workrig_n6_cablepull.log`, `logs/2026-12-05_merge_n6_cablepull.log` |

### Work rig – before and after (2026-12-06)
Portenta with the ANA board, ST-LINK V3. Option bytes read and not changed (BCM4 1, BCM7 0, CM4 boot 0x08100000, RDP level 0). The two builds flashed with `stflash.sh`. Logs: `logs/2026-12-06_workrig_master_edgecases.log`, `logs/2026-12-06_workrig_final_edgecases.log`.

| Test (with `losscheck.py`) | master `bf13bbe` | final build |
|---|---|---|
| T6 split, 50 × 96 | 0 wrong replies | 0 wrong replies |
| T6 system command in a batch | 96 replies in sequence, 96 reply segments | 96 replies in sequence, 2 reply segments |
| T1 K = 96 | 96 segments, 9 641–10 031 reads/s | 1 segment, 87 438–133 861 reads/s |
| Loss check | PASS | PASS |

Scripts: the board address can be changed with the environment variable `DS_BOARD_IP` (default 10.1.22.208).

### F1 – system command skipped after a failed send (user review, 2026-12-06)
- **Finding:** in the first B1 code, the send of the waiting replies before a system command was followed by a `break` when it failed. Then a received system command (for example `WRITE_FLASH` or `RESET_FIRMWARE`) did not run when the client was gone. Master processes each request before its send, so it runs the command. The read and write requests of the same batch also run in B1.
- **Fix:** no `break`. The task processes the system command, then the loop stops (`lSent < 0`) and the connection closes, the same as master.
- **Test:** confirmed by code review only. The user decided not to use the rig for this fix (2026-12-06). The fix compiles with no warnings (CM4 size unchanged). It changes only the failure path; the tests of sections 7 and 8 ran on the code before this fix. A possible rig test: take control, send 50 reads and `RESET_FIRMWARE` in one write, close with RST at once, and check the uptime (master: reset; first B1: no reset; fix: reset).
