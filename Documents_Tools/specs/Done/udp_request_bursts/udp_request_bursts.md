# Spec: UDP request bursts on the datastream port (RX loss)

**Status:** Done 2026-12-05 (branch `net/udp-request-bursts`). U1 and U2 pass. Decision UB2: the user chose none of the options U3–U5; they stay recorded for later.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem
- **Seen:** the 30-minute `netstress.py` run of the network_interface spec (N7, 2026-12-05): 266 216 RX frames lost with no free network buffer, and only 16 replies for each burst of 96 UDP requests.
- **Cause (confirmed by test, section 3):** `netstress.py` sends 96 read requests to the datastream UDP port 2011 (`DS_UDP_PORT`) with no gap. They arrive in about 0.6 ms. The datastream task reads them more slowly than they arrive.
- **Two limits:**
  - **The UDP socket queue** (`ipconfigUDP_MAX_RX_PACKETS` 16). The stack drops the requests after the first 16 or so. **Nothing counts these drops.**
  - **The network buffers** (64). From about 64 requests in one burst, the RX ring gets no new buffer, and the driver drops frames (`sys-stats`: "no buffer").
- **The protocol** reads only the first 8-byte request in a UDP packet. A packet with 96 requests gets one reply.

## 2. Decision
| ID | Subject | Answer |
|---|---|---|
| UB1 | Fix for the RX loss | **2026-12-05: the clients space their requests by at least 100 µs. No firmware change now.** Options not chosen yet: a larger socket queue (U3), and a protocol with many requests in one packet (U4). |
| UB2 | Options U3, U4, U5 | **2026-12-05: none.** The client rule removes the loss, and DSHub already obeys it. U5 is not possible without a library change: FreeRTOS+TCP V4.4.2 has no trace hook at the socket queue drop (`xProcessReceivedUDPPacket()`, only `FreeRTOS_debug_printf`). |

## 3. Test results (2026-12-05, normal build, `logs/2026-12-05_udpburst.log`)
Script: `udpburst.py` (20 bursts for each line, 0.3 s between bursts; loss counters from `sys-stats`).

| Test | Replies per burst | Lost, no buffer, per burst |
|---|---|---|
| 8 or 16 requests, no gap | all | 0 |
| 24 / 32 / 48 requests, no gap | 16.6 / 17.2 / 17.7 | 0 |
| 64 requests, no gap | 17.1 | 8.6 |
| 96 requests, no gap | 20.5 | 25.6 |
| 96 requests, 50 µs gap | 88.5 | 0 |
| 96 requests, 100 / 200 / 500 µs gap | 96 | 0 |
| 1 packet with 96 requests | 1 (8 B) | 0 |

## 4. Targets
- [x] **U1 – Client rule.** Write the rule "at least 100 µs between UDP requests on port 2011, or a burst of at most 16" in the datastream library documentation (`USER_INTEGRATION_GUIDE.md`). Check how DSHub sends; change nothing in DSHub from this repository. *Accept:* the rule is in the guide; the DSHub send pattern is recorded here. **Done 2026-12-05** (section 6).
- [x] **U2 – Test scripts.** Give `netstress.py` (all copies) a gap of 100 µs between its UDP requests. *Accept:* a 30-minute run with 96 of 96 UDP replies in each burst. Any frames that are still lost come only from the TCP and ping load. **Done 2026-12-05** (section 7): 4 767 of 4 767 bursts complete, 0 frames lost.
- [ ] *(not chosen, UB2)* **U3 – Option: larger socket queue.** Set `ipconfigUDP_MAX_RX_PACKETS` to 32 or 48. Run `udpburst.py` again. *Accept:* bursts up to the new size get all replies, and the buffer loss does not start at a smaller burst size. Only if the user chooses it.
- [ ] *(not chosen, UB2)* **U4 – Option: requests in one packet.** A protocol change: many 8-byte requests in one UDP packet, and one reply with all values. The firmware, the datastream library and the clients must change. It needs its own decision. Only if the user chooses it.
- [ ] *(not chosen, UB2)* **U5 – Count the socket drops (optional).** Make the drops at the UDP socket queue visible in `sys-stats`, if FreeRTOS+TCP permits it without a library change.

## 5. Files
- `udpburst.py`: the burst test. Run it from this folder: `TMPDIR=<dir> python3 udpburst.py`.
- `netstress.py`: the network load test, with the 100 µs UDP gap (the same file as in the `Done` spec folders).
- `jf.sh`: build CM7 and CM4, flash with the J-Link, and reset (a copy of the one in `specs/Done/network_interface`).
- `con.py`: the USB console client (a copy of the one in `specs/Done/network_interface`).
- `logs/`: the test logs.

## 6. U1 – Client rule and the DSHub send pattern
**The rule** is in the datastream library (submodule `CM4/Middlewares/Third_Party/datastream`):
- `USER_INTEGRATION_GUIDE.md`: new section "UDP Clients: Request Rate", with the measured table, and a line in the symptom checklist.
- `README.md`: a short note under "Protocol at a Glance".
- `CHANGELOG.md`: an entry under "[Unreleased]" (documents only, no code change).

The rule: one request in each UDP packet; at least 100 µs between two requests, or a burst of at most 16 and then wait for the replies. For many fast reads, use TCP port 2009.

**DSHub** (source read in `~/UserWorkspace/dev/dshub`, commit `d3e3b6f`; not changed):
- `src/backend/communicator.rs`, `run_udp_communicator()`: one UDP socket, connected to the board. For each request from the queue, DSHub sends one 8-byte packet. Then it waits for the reply that matches the request (timeout 5 s, `REQUEST_TIMEOUT`). Only then does it send the next request.
- So DSHub has **at most one UDP request in flight** (stop-and-wait). The gap between two requests is at least one round trip (about 0.4 ms on the home rig). DSHub obeys the rule. No traffic capture was necessary.
- `src/backend/commands.rs`, `probe_udp()`: at connect, at most 3 requests, 800 ms apart.
- `src/backend/scanner.rs`: discovery sends one broadcast packet on each interface.

## 7. U2 – Test scripts
`netstress.py` (all copies: `specs/Done/{datastream_tcp,memory_layout,network_interface,tcp_servers}` and this folder) now:
- waits `UDP_GAP_S` = 100 µs (`time.sleep`, about 150 µs on Linux) after each UDP request;
- counts each burst: `bursts`, `full` (bursts with all 96 replies) and `udp_min` (the fewest replies in one burst).

**Before and after** (home rig, build `5ceecea`, 120 s `netstress.py 120 --usb`, reset before each run):

| | Before (gap 0) | After (gap 100 µs) |
|---|---|---|
| Bursts with 96 of 96 replies | 0 of 59 (16 replies each) | 59 of 59 |
| RX frames lost (no buffer / missed) | 2 893 (2 765 / 128) | 0 |
| Network buffer failures | 2 774 | 0 |
| Minimum free network buffers | 0 | 41 |
| Minimum free heap | 58 624 B | 124 048 B |
| Ping lost (1400 B, every 5 ms) | 10 of 23 992 | 0 of 23 978 |

Logs: `logs/2026-12-05_netstress_nogap_120s.log` (the before run used a copy with `UDP_GAP_S = 0`), `logs/2026-12-05_netstress_gap100_120s.log`.

**30-minute run** (`netstress.py 1800 1530 --usb`, build `5ceecea`, reset before the run; `logs/2026-12-05_netstress_gap100_1800s.log`). After 1530 s the bursts follow with no pause (about 15 bursts/s).

| Counter | network_interface N7 (no gap) | This run (100 µs gap) |
|---|---|---|
| UDP bursts with 96 of 96 replies | 0 (16 replies each) | 4 767 of 4 767 (`udp_min` 96) |
| UDP requests / replies | — | 457 632 / 457 632 |
| RX frames lost (`sys-stats`) | 266 216 | 0 of 5 324 587 |
| Network buffer failures | — | 0 |
| Minimum free network buffers | — | 38 of 48 |
| Minimum free heap | — | 119 368 B |
| TX time-outs, DMA/MAC errors, restarts | 0 | 0 |
| Ping (1400 B, every 5 ms) lost | — | 0 of 359 908 |
| TCP reads on 2009 / script errors | — | 4 506 144 / 0 |

No frames are lost at all, so the TCP and ping load alone cause no loss. The remaining limit is the client rule (section 6).

## 8. Merge check (2026-12-05, home rig, build `5ceecea`)
This spec changes no firmware. The board ran master `5ceecea`. Log: `logs/2026-12-05_merge_check.log`.

| # | Result |
|---|---|
| B1 | CM7 and CM4 build clean, 0 warnings (same code as master) |
| B2 | 100 of 100 pings |
| B3 | All error counters 0 after the 30-minute run. **One item:** `[DS] UDP` has 25 of 128 stack words free (20 %, the limit is 25 %); after the boot it had 40. All other tasks have more than 25 % free. This is the master firmware, so the condition is older than this spec (follow-up, section 9). |
| B4 | All test switches off |
| N1 | 2008, 2011, 2020: 100 of 100 first attempts each |
| N2 | Normal connect after 200 synabort connects: ok |
| N3 | `help` / `task-stats` / `sys-stats` lengths constant (1362 / 978 / 475); `quit`: 0 of 20 failed |
| N4 | reconnect 200 of 200; pipelined about 10 600 reads/s; single 1 734 reads/s |
| N5 | = U2 30-minute run: pass |
| N6 | Not run: no firmware change, and it needs a cable pull by the user |

## 9. Follow-ups
- **DS UDP task stack:** 20 % free after 457 632 UDP requests (B3 limit 25 %). Set `DS_UDP_TASK_STACK_SIZE` in `CM4/application/header/ds_app_config.h` (for example `3 * configMINIMAL_STACK_SIZE`), or check the stack use of the UDP path. Not in the files of this spec.
