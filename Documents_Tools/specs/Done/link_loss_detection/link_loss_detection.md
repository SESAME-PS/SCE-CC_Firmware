# Spec: detection of a short Ethernet link loss

**Status:** Done 2026-12-27, merged on 2026-12-24 (commit `f66c3b7`). No test remains; OI4 of section 7.5 stays as a note (created 2026-12-05, from follow-up D3 of [dump_cable_stall](../../Done/dump_cable_stall/dump_cable_stall.md), section 8). Branch `net/link-loss-detection`, from master `04c6792`. Decisions LL1–LL6: (a) for each.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem
- **Seen:** with the cable out for 9–12 s, `eth-stats` showed `link 1` and `netup 1`. The stack never went to "network down", so the sockets did not learn about the loss.
- **Probable cause:** `xPhyCheckLinkStatus()` (`FreeRTOS-Plus-TCP/source/portable/NetworkInterface/Common/phyHandling.c`) reads the PHY BMSR only every `ipconfigPHY_LS_HIGH_CHECK_TIME_MS` while the link is up. The default is 15 000 ms; `FreeRTOSIPConfig.h` does not set it. When frames arrive, the driver starts the wait again. So a pull shorter than about 15 s can be missed.
- **Goal:** decide if a shorter check time is necessary, and measure its cost.

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | A link loss longer than the chosen limit (LL1) is always seen: `link_down` counts it and the stack goes to "network down". |
| R2 | The PHY reads do not change the network rates (REGRESSION.md network list) or the CPU load in a way that can be measured. |
| R3 | The change is a setting in `FreeRTOSIPConfig.h` if possible; no change in `phyHandling.c` without a decision. |

## 3. Decisions (user, 2026-12-24)
| ID | Subject | Decision | Other options |
|---|---|---|---|
| LL1 | Check time while the link is up | **(a) 1000 ms** | (b) 5000 ms. (c) Keep 15 000 ms and only record the limit. |
| LL2 | False losses (finding F2) | **(a) `phyHandling.c` reads BMSR a second time when the first read shows a loss.** This is the decision that R3 asks for. | (b) No driver change: measure and record only. |
| LL3 | LED1 after a loss (finding F4) | **(a) Correct it in this spec, in `TCPIP.c`** | (b) Move it to misc_issues. |
| LL4 | How to make the link losses | **(a) A script switches the PHY off and on over SWD, plus 2 pulls by hand before and 2 after** | (b) A host script with `sudo` on the network port. (c) 40 + 40 pulls by hand. |
| LL5 | Link drop after a flash (finding F5) | **(a) Correct it in this spec.** The planned correction (a delay of 50 ms) did not help, and it is removed. | (b) Move it to misc_issues. |
| LL6 | Second negotiation after a link return (findings F3, F5) | **(a) Remove it in this spec, in `phyHandling.c`:** if the link is up and the negotiation of the PHY is complete, the driver only reads the result | (b) Move it to misc_issues. |

## 4. Findings from the code (2026-12-24, master `04c6792`)
| ID | Finding | Test |
|---|---|---|
| F1 | While the link is up, `xPhyCheckLinkStatus()` reads the PHY only after 15 000 ms with no received frame. A received frame starts the wait again, but no frame arrives while the link is down. So continuous traffic cannot hide a loss that is longer than the check time + 0.1 s (the longest wait of the EMAC task). R1 needs only the setting. | T1 |
| F2 | **False losses.** The PHY holds a link loss in the BMSR link bit until the next read (IEEE 802.3), and the driver reads the bit once. An old loss then counts as a new one. Many boot logs show `link down 1` with no recorded pull. The host kernel log of 2026-12-24 shows three link drops of 1.6 s, each 20.2 s after a link start. | T4 |
| F3 | A "network down" event clears the ARP table, and the driver drops the frames to send. It closes no socket, and no server or stream code reacts to it. After the link returns, the driver negotiates the link again, and the stack tries the interface again only every 3 s. So a loss that is seen has a longer recovery than a loss that is not seen. | T5 |
| F4 | LED1 gets the "connected" blink only at the first network start (`TCPIP.c`). After a link loss it shows "disconnected" until a reset. | T5 |
| F5 | **One more link drop at a start.** After a real flash, the board counts `link down 1`, on master and on the changed build. **It is a true event.** The trace of master shows: the negotiation ends 1.9 s after the start, and 0.1 s later both BMSR reads show no link. The host log shows the same drop of 1.7 s. **The two PHYs cause it, not the firmware:** after a longer loss the host first shows Half Duplex, and 0.13 s later or less the link drops and comes back in Full Duplex. This occurred 69 times on 2026-12-24, also in the pulls by hand on master, where the driver did nothing. Master shows the same drops after a power-on (`end_board_state.log`). When the link returns, the driver negotiates again and cuts it one more time for 1.6 s (F3). The first idea, a "complete" bit from the negotiation before, was wrong: a trial with a delay of 50 ms still gave the drop in 2 of 3 starts. The delay is removed. | T4, starts after a flash |

The `eth-stats` command of the draft does not exist now. `test_scripts/linkloss.py` reads the driver counters over SWD instead, so `stallwatch.py` is not necessary.

## 5. Tests
Script: `test_scripts/linkloss.py`, run from this folder. Two pulls by hand before and after the change check that the scripted loss acts like a real pull (LL4).

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `pulls`: link out for 3, 6, 10 and 14 s, `--traffic on` (one UDP request every 5 ms) and `--traffic off`, 5 times each | a loss is not seen, or is seen after the link is back | each loss gives exactly one `link down`, while the link is out |
| T2 | Cost: the EMAC task CPU time (`task-stats`) idle and under `netstress.py`, before and after | — | no change larger than the run-to-run spread |
| T3 | REGRESSION.md Base and Network lists | — | pass |
| T4 | `boots 5` and, after a loss, `quiet 600` | a `link down` with no loss | 0 false `link down` |
| T5 | In T1: the recovery time of UDP, an open TCP connection, LED1; then a stream start (`ds_stream.py`) | LED1 has the "disconnected" periods after a loss | the network, the connection, the stream and LED1 recover; the times are recorded |

## 6. Targets
- [x] 2026-12-24 **L0 – Confirm.** T1, T4 and T5 on master; T2 values on master.
- [x] 2026-12-24 **L1 – Change** (LL1, LL2, LL3, LL6). *Accept:* T1, T2, T4 and T5 pass. T4 passes. T1, T2 and T5 pass with the open items OI1–OI3.
- [x] 2026-12-24 **L2 – Record.** *Accept:* T3 passes; the results are in this spec.

## 7. Results

Test board: a board without the ANA board, connected directly to the host, J-Link. Before = master `04c6792` (CM4 hex md5 71b86c7a). The time of a loss is the time that the host carrier is down. A PHY that is switched on again needs 2 to 5 s for the link, so the real times are not exactly 3, 6, 10 and 14 s.

### 7.1 L0, master (2026-12-24)
| Test | Result | Record (`logs/`) |
|---|---|---|
| T1, traffic | **18 of 20 losses (1.9–14.9 s) not seen.** The 2 seen losses were 15.1 and 16.5 s long; the event came 14.2 and 15.0 s after the loss. F1 confirmed. | `linkloss_pulls_2026-12-24_190958.log` |
| T1, no traffic | 9 of 20 losses seen while the link was out, 11 not seen. | `linkloss_pulls_2026-12-24_191509.log` |
| T4, false losses | In the same run, 5 losses of 1.8–4.3 s gave a `link down` 3.5 to 9.8 s **after** the link was back. Each false event cut the good link again for 1.6–2.3 s, because the driver negotiates again. F2 confirmed. | the same |
| T4, 5 resets | 0 false events. The reset does not switch off the PHY. The events in the host log came after a power cycle. | `linkloss_boots_2026-12-24_190751.log` |
| T2, cost | Idle: EMAC task 0.074 and 0.082 ms/s, IP task 0.040 and 0.033 ms/s. `netstress`: EMAC task 51.2 and 50.8 µs for each frame, IP task 98.7 and 100.8 µs. 0 errors, all 20 bursts full. | `t2_master.log` |
| T5, recovery | Loss not seen: UDP replies 0.03–1.9 s after the link return (one loss of 14.9 s: 4.9 s). Loss seen: 2.7 and 4.0 s. The open TCP connection continued after each loss up to 14.8 s. After 14.9 s and longer it was reset. | `..._190958.log` |
| T5, LED1 | 2000/2000 ms ("disconnected") after the first seen loss, with a good link. F4 confirmed. | both |
| T1, 2 pulls by hand | Pulls of 10.3 and 14.1 s: not seen, the same as the scripted losses. UDP replies 0.3 and 0.2 s after the link return; the TCP connection continued. | `linkloss_pulls_2026-12-24_211419.log` |
| T5, stream | The subscription works after the losses. No stream data: it needs the ANA board. | `l0_stream_after_losses.log` |

### 7.2 L1, first changed build with LL1–LL3 (2026-12-24, CM4 hex md5 1ff60450)
| Test | Result | Record (`logs/`) |
|---|---|---|
| T1, traffic | **20 of 20 losses (1.9–14.9 s) seen, 1.0 s after the loss, one event each.** Pass. | `linkloss_pulls_2026-12-24_203135.log` |
| T1, no traffic | **20 of 20 losses (1.9–14.8 s) seen, 0.03–0.93 s after the loss, one event each.** Pass. | `linkloss_pulls_2026-12-24_203634.log` |
| T2, cost | `netstress`: EMAC task 50.8 and 51.2 µs for each frame, IP task 100.5 and 100.2 µs: no change. Idle: EMAC task 0.102 and 0.105 ms/s (master 0.074 and 0.082), IP task 0.028 and 0.026 ms/s. The idle increase of about 0.03 ms/s (0.003 % of the CPU) is larger than the spread, so the idle part does not pass exactly. | `t2_fix.log` |
| T4 | 5 resets: 0 false events. One loss, then 600 s with no received frame: 0 false events. Pass. | `linkloss_boots_2026-12-24_202929.log`, `linkloss_quiet_2026-12-24_204938.log` |
| T4, starts after a flash | One `link down` in 5 of 5 starts on master and in 5 of 5 on the changed build, at the same time (F5; trace: `l1_start_trace.log`). With no new content to write, the flash stops the PHY for less time: 0 of 4 starts. | `l1_starts_after_flash.log` |
| T5, recovery | UDP replies 1.9–5.6 s after the link return (mean 3.3 s): longer than on master, because each loss is now seen (F3). The open TCP connection continued after the losses up to 11.8 s. It was reset after the 5 losses of 12.4 s and longer (master: 14.9 s and longer). | `..._203135.log` |
| T1, 2 pulls by hand | **Pulls of 9.5 and 12.6 s: both seen after 1.0 s, one event each.** UDP replies 2.5 and 3.5 s after the link return. The TCP connection continued after the first pull and was reset after the second one. The scripted losses act like the real pulls. Pass. | `linkloss_pulls_2026-12-24_212032.log` |
| T5, LED1 | 1000/500 ms ("connected") after the last loss. Pass. | both T1 records |

### 7.3 L1, final build with LL1–LL3 and LL6 (2026-12-24, CM4 hex md5 85b70f4c)
| Test | Result | Record (`logs/`) |
|---|---|---|
| T1, traffic | **20 of 20 losses seen, one event each.** Pass. | `linkloss_pulls_2026-12-24_212859.log` |
| T1, no traffic | **20 of 20 losses seen while the link was out; 19 with one event, 1 with two events.** In that loss, the check read the PHY in the short Half Duplex state (F5), so both events are true. The board was ready 0.2 s after the stable link returned. The test asks for exactly one event, so this item does not pass exactly. | `linkloss_pulls_2026-12-24_213350.log` |
| T2, cost | `netstress`: EMAC task 50.4 and 50.5 µs for each frame, IP task 99.0 and 98.2 µs: no change. Idle: EMAC task 0.091 and 0.095 ms/s (master 0.074 and 0.082), about 0.002 % of the CPU more. This is larger than the spread, so the idle part does not pass exactly. | `t2_final.log` |
| T4 | 5 resets: 0 false events. One loss, then 600 s with no other traffic from the host script: 0 false events. Pass. | `linkloss_boots_2026-12-24_212653.log`, `linkloss_quiet_2026-12-24_214230.log` |
| T4, starts after a flash | 4 of 4 valid starts: the first drop stays (F5), but **the board does not cut the link a second time.** One more start gave no data (OI4). | `l1_starts_final.log` |
| T5, recovery | UDP replies after the link return: **mean 2.0 s, max 4.3 s** (3.3 s and 5.6 s with the second negotiation). The open TCP connection was reset after 2 of 20 losses (14.1 and 14.4 s; before LL6: 5 of 20). | `..._212859.log` |
| T5, LED1 | 1000/500 ms ("connected") after the last loss. Pass. | both T1 records |

The pulls by hand of section 7.2 stay valid: LL6 does not change the detection of a loss.

### 7.4 L2, regression lists (T3), final build (2026-12-24)
| Check | Result | Record (`logs/`) |
|---|---|---|
| B1 | Clean build: CM7 2 and CM4 41 warnings, the same as master. CM4 text +80 B; data and bss do not change. | — |
| B2, B6 | Ping 100 of 100. Tick ratio 0.9998. | `t3_short_lists.log` |
| B3, B5 | Error counters 0. No new crash record. EMAC task: 57 of 128 words free after N5 and N6 (45 %). Lowest free main stack 644 of 1536 bytes (42 %). The full `stackrun.py` was not run, because its steps do a parameter Save. **Run 2026-12-27:** EMAC-task 66 of 128 words free, 57 after N5 ([interlock_review](../../Pending/interlock_review/interlock_review.md) section 7.12, B3). | `t3_short_lists.log`, `t3_n5_stress.log` |
| B4 | All test switches are 0. | — |
| N1–N4 | 300 of 300 first attempts; the connect after 200 aborted connects works; 60 of 60 complete outputs; 0 of 20 sessions failed; 200 of 200; 73 000–86 000 reads/s pipelined, 1562 reads/s single. | `t3_short_lists.log` |
| N5 | 30 minutes: 357 744 pings with 0 lost, 4754 of 4754 UDP bursts full, 0 errors, 0 lost frames. Lowest free heap 125 KB. | `t3_n5_stress.log` |
| N6 | A loss of 19.8 s under load: seen after 1.0 s, one event; all 48 buffers came back; ping 20 of 20. The free buffers were 0 for a short time (42 failures). Master does the same (50 failures) and sees the loss after 15.0 s. | `t3_n6_long_loss.log`, `t3_n6_master.log` |

The task list, the stacks and the heap do not change, so the heap diagram and the memory map stay as they are.

### 7.5 Open items
| ID | Item | Reason |
|---|---|---|
| OI1 | T5: the stream data (`ds_stream.py`) after a link loss | There is no stream data without the ANA board. The subscription works after the losses. **Closed 2026-12-27, pass** on a board with the ANA board: a pull by hand of 9.9 s, one `link down` event, ping 4.0 s after the link return, then a new stream of 30 s at 48 kHz with 0 lost packets. A stream client that runs during the loss does not subscribe again (`oi1_stream.sh`, `logs/oi1_stream.txt`). |
| OI2 | T1: 1 of 40 losses gave two events | Both events are true (F5). No correction is planned. |
| OI3 | T2, idle: about 0.02 ms/s more CPU time in the EMAC task | The cost of one PHY read each second (LL1). |
| OI4 | **Start and flash faults with the J-Link**, in about 39 flash runs on 2026-12-24 (counted from the commands; not each start was checked). **Cause not known.** Details below. | It occurred with master, so the change of this spec does not cause it. It was not examined: the core state (DHCSR, PC, fault registers) was not read. |

Details of OI4. Each flash run is one J-Link session on the CM7 (halt, `loadfile`), then a second session on the CM4 (reset, go).
- **21:19, master: the CM4 firmware did not start correctly (1 time).** For 7 s after the reset (1328 samples), the driver did not use the PHY, and all driver counters stayed 0. The first sample of `uwTick` was 0; later values were not recorded. The host had no link for 16 s. It is not known if the core was halted, in a fault, or in a wait for the CM7. The next flash run started the board again: its `loadfile` wrote nothing, but its reset on the CM4 worked.
- **22:12, final build: no data (1 time).** The script that reads the state gave no output, and its error text was not recorded. The host log shows the link pattern of a normal start. So it is not proved that the CM4 did not run. The next flash run was normal.
- **A flash that wrote nothing (1 time proved, 1 time probable).** At 21:19 the first changed build was not written, and master stayed on the board (the code in the flash was compared). At 21:17 the same is probable, because LED1 showed the state of master. Both runs came a few seconds after a flash of master, and no error was seen, because the script did not show the output of the J-Link. The temporary flash script then compared the code in the flash after each run. The shared `build_flash_jlink.sh` has no such check.
- The crash list had no new record after these runs. A debugger was connected, so a halt before the record is possible (C_DEBUGEN).

## 8. Files
`CM4/application/header/FreeRTOSIPConfig.h`, `phyHandling.c` (FreeRTOS+TCP), `CM4/application/source/TCPIP.c`, `Documents_Tools/test_scripts/linkloss.py`. Note: the network_driver_unified spec also changes the network driver. Do not run both at the same time.
