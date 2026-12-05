# Spec: review, evaluate and improve the STM32H7 network interface driver

**Status:** finished 2026-12-05. Targets N0–N7 are done. FreeRTOS+TCP is V4.4.2. Confirmed findings are fixed, and their After tests pass. Not confirmed and closed by the user: F7, F14, F15, C4; F2 has an init check only (NI2). The move to the unified STM32 driver is a separate spec (`specs/network_driver_unified`).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date next to it. Make one commit when the spec is finished.

**Test rule:** every finding (F1–F17, C1–C5) has a test in section 6.
1. Run the test before the fix. The result must confirm the finding.
2. Fix only a confirmed finding. If the test does not confirm a finding, mark it "not confirmed" and ask the user before any change.
3. Run the same test again after the fix. The result must show that the problem is gone.
4. Record both results, with the log file names, in the table of section 6.

## 1. Scope

- **File under review:** `CM4/Middlewares/FreeRTOS-LTS/FreeRTOS/FreeRTOS-Plus-TCP/source/portable/NetworkInterface/STM32Hxx/NetworkInterface.c` (1235 lines). This is the legacy STM32Hxx driver of FreeRTOS+TCP V4.4.2 (upstream path `STM32/Legacy/STM32Hxx`), with two local changes (see 2.1). Before N0b it was the V4.2.2 driver.
- **Files in the same review, because the driver depends on them:**
  - `stm32hxx_hal_eth.c` / `.h` in the same folder: the old ST HAL ETH API, changed by FreeRTOS+TCP. `ETH_Clear_Tx_Descriptors()` in it releases the TX buffers and gives `xTXDescriptorSemaphore`.
  - `CM4/application/header/FreeRTOSIPConfig.h`: the driver switches (zero copy, checksum offload, packet filter).
  - `CM4/Core/Inc/stm32h7xx_hal_conf.h`: `ETH_TX_DESC_CNT` 16, `ETH_RX_DESC_CNT` 8.
  - `CM4/Core/Src/eth.c`: `HAL_ETH_MspInit()` (RMII pins, clocks), and the ETH interrupt at priority `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY` (5).
  - `CM4/STM32H747XIHX_FLASH.ld`: `.ethernet_data` (NOLOAD) in CM4 `RAM` (D2 SRAM).
- **Not in scope:** the TCP servers above the stack (spec `tcp_servers`, on branch `claude/dreamy-margulis-8f0310`), and the datastream library.

## 2. Context

### 2.1 Present configuration
| Item | Value |
|---|---|
| Stack | FreeRTOS+TCP V4.4.2 (V4.2.2 before N0b), IPv4 only, multi-interface API (`ipconfigIPv4_BACKWARD_COMPATIBLE` 0), no DHCP |
| Buffers | `BufferAllocation_2` (heap), 64 network buffer descriptors, `ETH_RX_BUF_SIZE` = `ETH_TX_BUF_SIZE` = 1536 |
| Zero copy | RX and TX (`ipconfigZERO_COPY_RX_DRIVER` = `ipconfigZERO_COPY_TX_DRIVER` = 1) |
| Checksum offload | TX and RX (`ipconfigDRIVER_INCLUDED_TX_IP_CHECKSUM` = `..._RX_IP_CHECKSUM` = 1) |
| Packet filter | `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 1, `ipconfigETHERNET_DRIVER_FILTERS_FRAME_TYPES` 1 |
| DMA descriptors | 16 TX, 8 RX, in `.ethernet_data` |
| Tasks | EMAC task: priority `configMAX_PRIORITIES - 1` (12), stack `4 * configMINIMAL_STACK_SIZE` = 256 words (1 KB). IP task: priority 11 |
| Caches | CM4 has no D-cache, so the `__DSB()` calls are sufficient |

**Local changes against the upstream V4.4.2 files** (applied again in N0b):
1. `niSTATIC_PACKET_POOL` removes the 96 KB static pool (commit 43b7ca4).
2. `xGetPhyLinkStatus()` wrappers for both API modes, with their declarations in `NetworkInterface.h`.
3. `phyHandling.c`: `default` cases in two `switch` statements (for `-Wswitch-default`).

The V4.2.2 driver had a third local change: a call to `FreeRTOS_NetworkDown()` on link down. V4.4.2 has the same call upstream, but only when `ipconfigSUPPORT_NETWORK_DOWN_EVENT` is 1. `FreeRTOSIPConfig.h` now sets it to 1.

### 2.2 Earlier findings that touch the driver
- **Network floods** (commit 43b7ca4): a failed buffer request halted CM4. Now it is counted in `ulNetworkBufferFailures`.
- **The memory_layout and datastream_tcp stress tests** passed, but they did not test link loss, bad packets or DMA errors.

## 3. Review findings

Each finding has a severity: **H** (it can stop the network or let bad data in), **M** (wrong behaviour in rare cases, or no diagnosis), **L** (cleanup). All findings come from a reading of the code. None is confirmed until its test in section 6 confirms it.

### 3.1 Correctness
| # | Sev | Finding | Where |
|---|---|---|---|
| F1 | H | **Link down leaks TX buffers and TX descriptor counts.** The task clears `DMATxDscrTab` with `memset`, then calls `ETH_Clear_Tx_Descriptors()`. That function stops at the first descriptor with `DESC0` = 0, so it releases nothing. Network buffers still on the TX ring never return to the pool, and `xTXDescriptorSemaphore` never gets its counts back. After some link losses during TX, every send waits 100 ms and fails. The `memset` also runs without `xTransmissionMutex`. | `prvEMACHandlerTask`, link-down branch |
| F2 | H | **RX checksums are trusted, but nothing checks them.** With `..._RX_IP_CHECKSUM` 1, the stack skips its IP, TCP and UDP checksum checks. The MAC sets the error bits (`IPCE`, `IPHE`) in the RX descriptor, but it does not drop the frame. The HAL code that reads these bits is commented out, and the driver does not read them. So a frame with a bad checksum goes into the stack as good data. | `HAL_ETH_GetRxData`, `prvNetworkInterfaceInput` |
| F3 | H | **The stack trusts a packet filter that does not exist.** With `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 1, `FreeRTOS_IPv4.c` skips the destination-address check and the drop of IP fragments. The driver does not do these checks. So fragments (which the stack cannot assemble) and packets for other IP addresses go into the stack. | `FreeRTOSIPConfig.h`, `FreeRTOS_IPv4.c:346` (V4.4.2) |
| F4 | M | **The MAC filter passes all multicast.** `ENABLE_HASH_FILTER_SETTINGS` (0x416) sets PM (bit 4, pass all multicast) together with HUC, HMC and HPF. The comment says "Multicast filter - None". Every multicast frame on the LAN uses an RX descriptor and a network buffer. | `xSTM32H_NetworkInterfaceInitialise` |
| F5 | M | **DMA error recovery is incomplete.** On a DMA error event the task sets `gState` to READY and calls `HAL_ETH_Start_IT()` again, without a stop and without a reset of the descriptors. After a fatal bus error (`FBE`) the HAL has disabled the interrupts and the DMA has stopped, so this may not recover. A MAC error sets `gState` to ERROR and calls the weak `HAL_ETH_MACErrorCallback()`, which nobody overrides; then `HAL_ETH_Transmit_IT()` can fail until the next DMA error. | `prvEMACHandlerTask`, `HAL_ETH_IRQHandler` |
| F6 | M | **The RX checksum-offload setting is written after use.** `MACConf.ChecksumOffload` is set after `HAL_ETH_SetMACConfig()`, so it has no effect. It works today only because `HAL_ETH_Init()` enables it by default. | `prvEthernetUpdateConfig` |
| F7 | M | **Link up does not reset the TX ring.** `HAL_ETH_Stop_IT()` / `HAL_ETH_Start_IT()` do not reset `CurTxDesc`, `TailTxDesc` or the DMA descriptor-list pointer. After F1's `memset`, the software indices and the DMA position can disagree. | link-down and link-up branches |
| F8 | M | **An init failure is permanent and silent.** If `HAL_ETH_Init()` or the task creation fails, `xMacInitStatus` stays `eMACFailed`. The stack calls the init function again, and it returns `pdFAIL` for ever, with no report. | `xSTM32H_NetworkInterfaceInitialise` |
| F9 | L | `xTxConfig` (a static) is filled before `xTransmissionMutex` is taken. Only the IP task sends today, so this is safe, but it is fragile. | `xSTM32H_NetworkInterfaceOutput` |
| F10 | L | `prvRevBits32()` uses `1 << 31` on a signed `int` (undefined behaviour). | hash filter helpers |
| F16 | H | **A failed send leaks its network buffer.** With zero copy, the output function sets `xReleaseAfterSend` to `pdFALSE` before `HAL_ETH_Transmit_IT()`. If that call fails, nobody releases the buffer. Found by T5 on 2026-12-05: 19 failed sends, 19 buffers lost (56 to 37 free). | `xSTM32H_NetworkInterfaceOutput` |
| F17 | M | **A mutex time-out leaks a TX descriptor count.** If the send gets a TX descriptor count but then waits more than 100 ms for `xTransmissionMutex`, it never gives the count back. Found by a code reading on 2026-12-05. | `xSTM32H_NetworkInterfaceOutput` |

### 3.2 Robustness and diagnosis
| # | Sev | Finding |
|---|---|---|
| F11 | M | **No counters.** RX frames lost (no buffer, IP queue full), TX timeouts, TX failures, DMA errors, RX buffer unavailable (`RBU`), link changes and checksum errors are not counted. `FreeRTOS_printf` is off (`ipconfigHAS_PRINTF` 0), so these events leave no trace. `sys-stats` shows only `ulNetworkBufferFailures`. |
| F12 | M | **The IP task can wait up to 200 ms in a send:** 100 ms for a TX descriptor, then 100 ms for the mutex. During that time the IP task processes no packets. |
| F13 | M | **Small RX ring.** 8 RX descriptors against 16 TX. A short burst of more than 8 frames, while the EMAC task waits, can give `RBU` and lost frames. |
| F14 | L | **The EMAC task stack (1 KB) was never measured.** Read the high-water mark with `task-stats`. |
| F15 | L | **The EMAC task priority (12) is above every application task.** This is the FreeRTOS+TCP default. Check that no time-critical CM4 task must be higher. |

### 3.3 Cleanup
| # | Finding |
|---|---|
| C1 | `NetworkInterface.c.bak` is tracked in git. Remove it; git keeps the history. |
| C2 | The copy-mode code (`Rx_Buff`, `Tx_Buff`, `ipconfigZERO_COPY_* == 0` paths) and the IPv6, MDNS and LLMNR paths are not built. Keep or remove them (NI5). |
| C3 | Stale comments: "RAM3 0x24040000", "left here for educational purposes", "In stat case". |
| C4 | The PHY read and write functions are cast to the hook types. Make the signatures match, and remove the casts. |
| C5 | Unused parameters (`pxInterface` in some functions) and the unused `uxGetOwnCount()` when printf is off. |

## 4. Requirements
| ID | Requirement |
|---|---|
| R1 | A link loss and a link return, at any time and in any traffic, never leak network buffers or TX descriptor counts. After 100 cable pulls under traffic, the free buffer count and the TX semaphore count return to their start values. |
| R2 | No frame with a bad IP, TCP or UDP checksum reaches a socket. |
| R3 | The stack or the driver drops IP fragments and unicast packets for other IP addresses. |
| R4 | The MAC filter passes only the board's MAC address, broadcast, and the multicast groups that the stack uses. |
| R5 | After a DMA error or a MAC error, the interface returns to normal operation without a reset, or it reports a fault that the application can see. |
| R6 | The driver counts its events (F11) and `sys-stats` shows them. |
| R7 | No regression: the datastream_tcp tests (`tcptest.py`, `netstress.py --usb`) and the tcp_servers tests (`tcpsrv_test.py`) give the same or better results. Heap minimum and buffer minimum do not decrease. |
| R8 | The driver keeps the FreeRTOS+TCP license header. Each local change has a short `SCE-CC:` comment, so a later upstream update can find it. |

## 5. Decisions for the user
| ID | Question | Options |
|---|---|---|
| NI1 | Base for the work | (a) **Fix the present V4.2.2 STM32Hxx driver** (small, known risk). (b) Move to a newer FreeRTOS+TCP STM32 driver, if a newer release has one that uses the present ST HAL ETH API. First compare it (N0). **Answer 2026-12-05:** update the whole FreeRTOS+TCP library to the latest release first (N0b), get it running, then decide the driver. N0b keeps the legacy STM32Hxx driver. |
| NI2 | Fix for F2 (RX checksums) | (a) **The driver reads `IPCE`/`IPHE` and drops bad frames.** (b) Set `ipconfigDRIVER_INCLUDED_RX_IP_CHECKSUM` 0, so the stack checks in software (costs CPU time on CM4). **Answer 2026-12-05: (a)**, the driver reads `IPCE`/`IPHE`. **Changed 2026-12-05:** T2 did not confirm F2 (the MTL drops these frames). New answer: no driver change; a `configASSERT` at init that `DIS_TCP_EF` stays 0, with a `SCE-CC:` comment. |
| NI3 | Fix for F3 (packet filter) | (a) **Set `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 0**, so the stack checks (simple). (b) The driver checks the destination address and fragments before it sends the frame to the IP task (saves buffers in floods). **Answer 2026-12-05: (a)**, `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 0. |
| NI4 | Fix for F5 (DMA and MAC errors) | (a) **Full restart:** stop, release all TX buffers, rebuild the RX and TX rings, start. (b) Count the error and call `FreeRTOS_NetworkDown()`, so the stack calls the init again. (c) Count only. **Answer 2026-12-05: (a)**, full restart. |
| NI5 | Code that is not built (C2) | (a) **Keep it**, so a diff against upstream stays small. (b) Remove it. **Answer 2026-12-05: (a)**, keep it. |
| NI6 | Ring sizes (F13) | (a) **Keep 8 RX / 16 TX** unless N1 shows `RBU`. (b) Change after N1 (for example 16 RX / 8 TX). Each descriptor is 32 bytes; with zero copy the RX buffers come from the 64 network buffers. **Answer 2026-12-05: (b) 16 RX / 8 TX** (T13 confirmed F13). |

The **bold** option is the recommendation.

## 6. Tests

**Test build:** the switch `NI_TEST` (in `application_config.h`, off in a normal build) adds:
- test counters: RX frames, RX multicast frames, RX lost (no buffer, IP queue full), RX checksum-error frames, TX timeouts, TX failures, DMA errors, `RBU` events, link changes, the free network buffer count, the TX semaphore count, and the maximum wait time in `xSTM32H_NetworkInterfaceOutput()`;
- the CLI command `NET:STAT`, which prints them;
- the CLI command `NET:FAULT FBE|MAC|RBU ms|TXHOLD ms|MUTEX ms`, which makes the fault on purpose (see T5, T12, T13, T22);
- a switch `NI_TEST_INIT_FAIL` to make `HAL_ETH_Init()` fail (see T8).

The switches are in `Common/header/application_config.h`. The header `CM4/application/header/ni_test.h` has the counters. The CLI commands are in `taskstats.c`.

The test counters are not the permanent counters of F11. They exist so that the tests can see the events before the fixes. N2 makes the permanent counters.

**Host tools:** raw packets need root or `CAP_NET_RAW` on the host. The script `nitest.py` sends them with a raw socket (no scapy). It reads the counters over the USB console, so the reads add no network traffic. Logs go to `logs/`.

| Test | Finding | Method | Confirms the finding if | Passes after the fix if | Before (date, log) | After (date, log) |
|---|---|---|---|---|---|---|
| T1 | F1 | `netstress.py` sends traffic. Pull the cable while TX is busy, wait 5 s, connect it again. 20 times. Read `NET:STAT` after each. | the free buffer count or the TX semaphore count is lower after the pulls than before | after 100 pulls, both counts are the same as before, and TX works | 2026-12-05, `n1_before.log`: 20 pulls under traffic (1 UDP request each ms, and a 1400 B ping every 5 ms until each pull; 476 511 TX frames). After each return and at the end: 56 free buffers, `tx_sem` 16, no descriptor owned. **Not confirmed.** Probable reason: the MAC still sends to the PHY while the link is down, so the TX ring is empty before the EMAC task sees the link loss (it polls the PHY). The defect in the code stays; only a delayed EMAC task can show it. **Stronger test** (user decision), 2026-12-05, `nitest.py pull 5 hold`: `NET:FAULT TXHOLD 30000` before the pull. After the first return: 40 free buffers (16 lost), `tx_sem` 0, 282 send time-outs, no ping for 180 s; the network stays dead until a reset. **Confirmed.** | 2026-12-05, `after.log`, `nitest.py pull 5 hold` with `NET:FAULT TXHOLD 30000` before each pull (pulls 2–4 came 23 s after the hold started, so inside the hold): after each of the 5 returns and at the end: 48 free buffers (all), `tx_sem` 8 (all), no descriptor owned, `cur_tx` = `tail_tx` = DMA index; ping works 0–1 s after each return; 1000 of 1000 pings after the test. The send time-outs (6217) come from the hold, as intended. **Pass.** |
| T2 | F2 | Send datastream UDP requests (port 2011) and a TCP SYN (port 2009) with a wrong UDP, TCP or IP header checksum. | the board answers, or `NET:STAT` shows the frame passed to the stack | no answer, and the checksum-error count rises | 2026-12-05, `n1_before.log`: no answer to the three bad frames; answers to both good controls. The driver saw none of the bad frames (`rx` +3 = 2 controls + 1 other). J-Link: `ETH_MTLRQOMR` = 0x00700020, so RSF = 1 and `DIS_TCP_EF` = 0: the MTL drops frames with a TCP/IP checksum error before the DMA. **Not confirmed.** Ask the user (F2 may need no fix, only a check that `DIS_TCP_EF` stays 0). | 2026-12-05, `after.log` (NI2 check build): no answer to the three bad frames; answers to both good controls; `csum` 0, `csum_pass` 0. The init `configASSERT` (`DIS_TCP_EF` = 0, RSF = 1) did not stop the boot. **Pass** (check only). |
| T3 | F3 | (a) Send a datastream UDP request as two IP fragments. (b) Send a request to the board's MAC address, but with another destination IP (10.1.22.250). | the board answers (a) or (b), or the stack handles the frame | no answer; the frames are dropped and counted | 2026-12-05, `n1_before.log`: (a) the 2 fragments went to the IP task (`frag_pass` 2); no answer. (b) the board answered the request for 10.1.22.250 (`other_ip_pass` 1). **Confirmed.** | 2026-12-05, `after.log` (NI3: `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 0): (b) **no answer** to the request for 10.1.22.250 (the driver still passes it, `other_ip_pass` 1; the stack now drops it). (a) no answer to the 2 fragments (`frag_pass` 2; the stack now drops them in `prvAllowIPPacketIPv4()`). Note: (a) also had no answer before the fix, so only (b) shows the change on the wire. The stack does not count these drops. **Pass.** |
| T4 | F4 | Read `ETH_MACPFR` with the J-Link. Send UDP to the multicast group 239.1.2.3 from the host. | PM (bit 4) is set, and the RX multicast count rises | PM is clear, and the multicast count does not rise | 2026-12-05, `n1_before.log`: PM = 1 (MACPFR 0x416); 200 of 200 multicast frames reached the driver. **Confirmed.** | 2026-12-05, `after.log`: MACPFR 0x406, PM = 0; 0 of 200 multicast frames reached the driver. **Pass.** |
| T5 | F5 | `NET:FAULT FBE`: point one RX descriptor at an address that the ETH DMA cannot reach, to get a fatal bus error. `NET:FAULT MAC`: put the HAL in its MAC-error state. Then try ping and datastream. | the network does not recover, and nothing reports it | it recovers, or it reports the fault, as NI4 says | 2026-12-05, `n1_before.log`: MAC fault: no ping, UDP or TCP for 30 s, 19 TX failures, no report. FBE fault: 18 fatal bus errors in a row, no recovery in 30 s. **Confirmed.** The MAC run also showed F16. | 2026-12-05, `after.log`: MAC fault and FBE fault: one restart each (`restart` 1, 2); ping, UDP and TCP worked within 3 s; 56 buffers, `tx_sem` 16. **Pass.** |
| T6 | F6 | Test build with `ipconfigDRIVER_INCLUDED_RX_IP_CHECKSUM` 0. Pull and connect the cable. Read the IPC bit of `ETH_MACCR` with the J-Link. | IPC is still 1 | IPC is 0 (it follows the setting) | 2026-12-05, `n1_before.log`: with the setting 0, IPC = 1 after boot (MACCR 0x3830E003). The boot runs the same function as a link return, so no cable pull was necessary. **Confirmed.** | 2026-12-05, `after.log`: with the setting 0, IPC = 0 (MACCR 0x3030E003). **Pass.** |
| T7 | F7 | As T1, but read `CurTxDesc`, `TailTxDesc` (`NET:STAT`) and `ETH_DMACCATDR` (J-Link) after each link return. Send 1000 ping packets. | the software index and the DMA descriptor do not agree, or TX stops or loses packets | they agree, and all 1000 pings answer | 2026-12-05, `n1_before.log` (same run as T1): after each of the 20 returns `cur_tx` = `tail_tx` = DMA index; 1000 of 1000 pings after the test. **Not confirmed.** Stronger test (with T1): `cur_tx` = `tail_tx` = DMA index = 0 after the return. **Not confirmed.** | Closed by the user 2026-12-05 (not confirmed). No fix. |
| T8 | F8 | Test build that makes `HAL_ETH_Init()` fail. Boot and read `sys-stats` and the warning register. | nothing shows the fault | a fault count or warning shows it | 2026-12-05, `n1_before.log`: init failed 10 times in 28 s (test counter); `sys-stats` and the warning register show nothing. **Confirmed.** | 2026-12-05, `after.log`: `sys-stats` shows "init failures 10" 30 s after boot; the driver tries `HAL_ETH_Init()` again at each call. **Pass.** |
| T9 | F9 | Test build with an assert at the write of `xTxConfig`: the task must hold `xTransmissionMutex`. Send traffic. | the assert fires | the assert does not fire | 2026-12-05, `n1_before.log`: `cfg_unlocked` = `tx` (every send writes `xTxConfig` before it takes the mutex). A counter replaces the assert, so the board does not stop. **Confirmed.** | 2026-12-05, `after.log`: `cfg_unlocked` 0 after 1875 sends. **Pass.** |
| T10 | F10 | Host test: compile `prvRevBits32()` and the hash code with `-fsanitize=undefined`. Compare the hash of known MAC addresses (for example 01:00:5E:00:00:FB). | the sanitizer reports the shift | no report, and the same hash values as before | 2026-12-05, `T10_before.txt`: UBSan: "left shift of 1 by 31 places cannot be represented in type 'int'". Hashes: 48, 1, 1, 6. **Confirmed.** | 2026-12-05, `T10_after.txt`: no UBSan report; the same hashes (48, 1, 1, 6). **Pass.** |
| T11 | F11 | Run T1, T2, T3 and T5 on the normal build, and read `sys-stats`. | `sys-stats` shows none of the events | `sys-stats` shows each event in its counter | 2026-12-05: `sys-stats` has only free heap, network buffers and buffer failures. During T5, T8 and T13 none of the events showed there. **Confirmed.** | 2026-12-05, `n7_regression.log` and `after.log`: `sys-stats` shows RX lost and RBU, TX time-outs and failures, DMA, FBE and MAC errors, restarts, init failures and link-down events; T8 showed "init failures 10". **Pass.** |
| T12 | F12 | Test build: stop the TX-complete processing for 1 s with `NET:FAULT`, while the host pings the board every 10 ms. Read the maximum wait time. | the maximum wait is near 200 ms, and pings fail during the wait | the maximum wait is below the limit set in N5 (or the design answers it another way) | 2026-12-05, `n1_before.log`: TXHOLD 1000 ms: wait max 100 ms per send, 8 descriptor time-outs, 35 of 717 pings lost, rtt max 738 ms. The 200 ms case also needs a mutex wait, which did not occur. **Confirmed** (100 ms for each send). | 2026-12-05, `after.log`: TXHOLD 1000 ms: wait max 10 ms (limit `niTX_WAIT_MS` 10 ms), rtt max 0.7 ms (before 738 ms); 74 of 721 pings dropped during the 1 s hold. **Pass.** |
| T13 | F13 | Flood at line rate with `netstress.py`, and short bursts of 20 frames. Read the `RBU` and RX lost counts. | `RBU` or lost frames appear while buffers are free | (only if confirmed and NI6 changed the ring) fewer `RBU` events and lost frames | 2026-12-05, `n1_before.log`: 50 bursts of 20 frames: 5–13 RBU events, no lost frames, 36 buffers free. A 3 s RX hold: 64 frames lost (MTL RX FIFO), counted only by the test build. **Confirmed** (RBU with free buffers). NI6 is now open. | 2026-12-05, `after.log`: 16 RX / 8 TX: two runs of 50 bursts of 20 frames, 0 RBU events (before 5–13). **Pass.** |
| T14 | F14 | Run T1, T2, T5 and T13. Read the EMAC task stack high-water mark with `task-stats`. | less than 25 % of the stack stays free | at least 25 % stays free | 2026-12-05, `n1_before.log`: after T5, T12, T13 and 120 s of `netstress.py`: EMAC task 185 of 256 words free (72 %). **Not confirmed.** | Closed by the user 2026-12-05 (not confirmed). No change. |
| T15 | F15 | The time-critical CM4 task is the Supervisor (priority 7, polled every 10 ms by the timer task at priority 10). The `NI_TEST` build records the longest gap between two polls and the gaps over 15 ms (`NET:STAT`: `sup_gap_max_ms`, `sup_late`). Run T13 bursts and 120 s of `netstress.py 120 30 --usb`. | a time-critical task misses its period because of the EMAC task | no task misses its period | 2026-12-05, `n1_before.log`: 351 470 RX and 415 153 TX frames; longest gap 12 ms, 0 late polls. EMAC task 7 % CPU, IP task 12 %. **Not confirmed.** | Closed by the user 2026-12-05 (not confirmed). No change: the EMAC task priority stays 12. |
| T16 | C1 | `git ls-files` in the driver folder. | `NetworkInterface.c.bak` is listed | it is not listed | 2026-12-05, `T16_before.txt`: listed. **Confirmed.** | 2026-12-05, `T16_after.txt`: not listed (N0b removed it). **Pass.** |
| T17 | C2 | Count the lines that are not built, and build. | the code is present | as NI5 says; the build is the same size or smaller | 2026-12-05, `T17_before.txt`: 105 of 653 code lines are not built (copy mode, `ucNetworkPackets`, printf statistics, backward-compatible API). **Confirmed.** | 2026-12-05: NI5 (a) keeps the code; the code that is not built did not change. **Closed by NI5.** |
| T18 | C3 | `grep` for the stale comments. | they are present | they are gone | 2026-12-05, `T18_before.txt`: "RAM3 0x24040000", "educational purposes" and "In stat case" are present, and "Multicast filter - None". **Confirmed.** | 2026-12-05, `T18_after.txt`: no match. **Pass.** |
| T19 | C4 | Build the driver with `-Wcast-function-type`. | a warning for the PHY hook casts | no warning | 2026-12-05, `T19_before.txt`: no warning. GCC treats `int32_t` and `BaseType_t` (`long`) as compatible for this check. **Not confirmed** with this method. | Closed by the user 2026-12-05 (not confirmed). No change. |
| T20 | C5 | Build the driver with `-Wunused-parameter -Wunused-function`. | warnings for the driver | no warnings for the driver | 2026-12-05, `T20_before.txt`: `NetworkInterface.c:560: unused parameter 'pxInterface'`. `uxGetOwnCount()` is not built (printf is off). **Confirmed** (one warning). | 2026-12-05, `T20_after.txt`: no warning. **Pass.** |
| T21 | F16 | `nitest.py fault MAC`: read the free buffer count before and after. | the free buffer count falls by the number of failed sends | the free buffer count returns to its start value | 2026-12-05, `n1_before.log`: 56 to 37 free after 19 failed sends. **Confirmed.** | 2026-12-05, `after.log`: `NET:FAULT TXFAIL 20`: 20 failed sends, 56 → 56 free buffers, `tx_sem` 16. (After the fix, the MAC fault restarts too fast to give failed sends, so TXFAIL forces them.) **Pass.** |
| T22 | F17 | Test build: `nitest.py mutex 500`: `NET:FAULT MUTEX 500` holds `xTransmissionMutex` in the CLI task for 500 ms while the host pings every 10 ms. Then read `tx_sem` when idle. | `tx_sem` is below 16 when idle | `tx_sem` is 16 when idle | 2026-12-05, `n1_before.log`: 4 mutex time-outs in each run; `tx_sem` when idle 16 → 12 → 8. **Confirmed.** | 2026-12-05, `after.log`: 43 and 44 mutex time-outs; `tx_sem` when idle stays 16. **Pass.** |

## 7. Targets
Each target builds cleanly (CM7 first, then CM4) with no new warnings.

- [x] **N0 – Upstream comparison.** Compare the file with the V4.2.2 original and with the latest FreeRTOS+TCP STM32H7 driver. List the upstream fixes that apply to F1–F15. Answer NI1. *Done 2026-12-05, results in 7.1.*
- [x] **N0b – Update FreeRTOS+TCP from V4.2.2 to V4.4.2** (user request, NI1). Replace the library with the V4.4.2 release. Keep the same subset of files, and the legacy STM32Hxx driver at the same path. Apply the local changes again. *Accept:* clean build, and no regression in the datastream_tcp and tcp_servers tests. *Done 2026-12-05, results in 7.2.*
- [x] **N1 – Test build and confirmation of the findings.** *Done 2026-12-05: every test (T1–T22) has a "Before" result; `logs/2026-12-05_n1_before.log`.*
  - Make the `NI_TEST` build and the script `nitest.py`.
  - Run T1–T22 on the present driver.
  - Record each result in the "Before" column, with its log in `logs/`.
  - Mark each finding "confirmed" or "not confirmed". Ask the user about each finding that is not confirmed.
  - *Accept:* every test has a "Before" result.
- [x] **N2 – Counters (F11).** Permanent driver counters in a struct, readable by CM4 code. `sys-stats` shows them. *Accept:* T11 passes. *Done 2026-12-05:* `eth_counters_t` (`CM4/application/header/eth_counters.h`), `vEthCountersGet()`; three `sys-stats` lines (RX, TX, errors).
- [x] **N3 – Link loss (F1).** Release every TX buffer and give back every TX count before the descriptors are cleared, under `xTransmissionMutex`. (F7 closed 2026-12-05: no ring index reset.) *Accept:* the stronger T1 (`nitest.py pull 5 hold`) passes. *Code done 2026-12-05:* no `memset`; under the mutex, stop the DMA and release the completed descriptors; frames not sent yet go out after the link returns. *Accepted 2026-12-05:* the stronger T1 passes.
- [x] **N4 – Input checks (F2, F3, F4).** Apply NI2 and NI3. Correct the MAC filter bits. *Accept:* T2, T3 and T4 pass. *Code done 2026-12-05:* `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 0; MACPFR 0x406 (no PM); `configASSERT` that `DIS_TCP_EF` = 0 and RSF = 1. *Accepted 2026-12-05:* T2, T3 and T4 pass.
- [x] **N5 – Error recovery and waits (F5, F6, F8, F12, F16, F17).** Apply NI4. Fix F6 and F8. Set a limit for the TX wait. *Accept:* T5, T6, T8, T12, T21 and T22 pass. *Done 2026-12-05:* `prvEthRestart()` (full restart, keeps the RX buffers, the hash filter and the MAC configuration); `ChecksumOffload` before `HAL_ETH_SetMACConfig()`; init failures counted and `HAL_ETH_Init()` tried again; `niTX_WAIT_MS` 10 ms; a failed send releases its buffer; a mutex time-out gives back the TX count.
- [x] **N6 – Cleanup and sizes (F9, F10, F13–F15, C1–C5).** *Done 2026-12-05:* `xTxConfig` filled under the mutex; unsigned shifts; 16 RX / 8 TX (`stm32h7xx_hal_conf.h` and the `.ioc`); C1 by N0b; C3 comments; C5 `( void ) pxInterface`. F14, F15 and C4 closed; C2 kept (NI5). F9, F10 and C1–C5 as NI5 says. Apply NI6 if T13 confirmed F13. Change the EMAC stack or priority only if T14 or T15 confirmed them. *Accept:* T9, T10 and T13–T20 pass (or are "not confirmed" and closed by the user).
- [x] **N7 – Final retest and record (R7).** Run T1–T20 again on the final normal build (the tests that need `NI_TEST` on the final code with `NI_TEST` on). Run the datastream_tcp tests and a 30-minute `netstress.py --usb` run. Record all results. Move this folder to `specs/Done`. *Done 2026-12-05:* results in 7.3 and in the After column; T1, T2 and T3 (with `NI_TEST`) passed last. `NI_TEST` is off again; the normal build is flashed.

### 7.1 N0 results (2026-12-05)
Log: `logs/2026-12-05_n0_upstream_diff.txt`. Upstream: FreeRTOS+TCP `main` at b86ad08 (2026-10-16); the latest tag is V4.4.2.

- **Local against V4.2.2:** `stm32hxx_hal_eth.c` and `.h` are the same as V4.2.2. `NetworkInterface.c` has only the three local changes of 2.1. `NetworkInterface.c.bak` is not the original: it already has local change 2.
- **Upstream legacy driver** (`STM32/Legacy/STM32Hxx` in `main`): it adds `FreeRTOS_NetworkDown()` on link down (the same as local change 3), an `ipconfigEMAC_TASK_HOOK()`, and the new name `uxNetworkInterfaceAllocateRAMToBuffers()`. It fixes none of F1–F15. F1 (`memset` before `ETH_Clear_Tx_Descriptors`), F4 (0x416) and F6 are still in it.
- **New upstream driver** (`STM32/NetworkInterface.c`, 2310 lines, for F4, F7, H5 and H7). It uses the new ST HAL ETH API. Its own HAL copy is the same API as the project's Cube HAL V1.11.6 in `Drivers/`.

| Finding | New upstream driver |
|---|---|
| F1, F7 | Fixed: after `HAL_ETH_Stop_IT()` it calls `HAL_ETH_ReleaseTxPacket()`; the new HAL resets the TX ring on start. |
| F2 | **Not fixed.** `HAL_ETH_GetRxDataErrorCode()` returns only the RDES3 error bits. `IPCE` and `IPHE` are in RDES1, and nothing reads them. |
| F3 | **Not usable.** With `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 1 it calls `eConsiderPacketForProcessing()`, which does not exist in the stack ("TODO" in the code). It also reads the RX descriptor after the HAL moved to the next one. |
| F4 | Fixed: `PassAllMulticast` = DISABLE, hash filter for multicast. |
| F5 | Partly: after an ETH error state it calls `HAL_ETH_Init()` and `HAL_ETH_Start_IT()`. DMA and MAC error events are not handled (commented out). |
| F6 | Fixed: `ChecksumOffload` is set before the MAC configuration is written. |
| F8–F15 | Not fixed: no counters, the same 100 ms waits, the same EMAC task priority and stack. |

These results are for V4.2.2. The V4.4.2 legacy driver (N0b) has the same code for F1–F15.

**Result for NI1:** a move to the new driver also means a move to the new HAL ETH, and F2, F3, F5 and F8–F15 still need local fixes. The recommendation stays (a): fix the present driver, and copy the upstream methods for F1, F4, F6 and F7.

### 7.2 N0b results (2026-12-05)
- **Upstream:** release V4.4.2 (2026-10-16). It is the same as `main` b86ad08 of N0 for the files in use.
- **Files:** the same subset as before: the stack sources, `BufferAllocation_2.c`, the GCC compiler folder, `NetworkInterface/Common` and `include`, and the legacy STM32Hxx driver (from `STM32/Legacy/STM32Hxx`, at the old path `STM32Hxx`). No source file was added or removed, so the CubeIDE makefiles stay the same. `Utilities/` (local, not upstream) is kept. `sbom.spdx` and `NetworkInterface.c.bak` are gone.
- **Local changes:** 2.1 items 1–3 applied with `patch` and no conflict. `FreeRTOSIPConfig.h` sets `ipconfigSUPPORT_NETWORK_DOWN_EVENT` 1, so the link-down call stays.
- **Build:** clean (CM7, then CM4). One new warning, in upstream code that is not used: `FreeRTOS_IPv6.c:236`, a `switch` with no `default` (IPv6 is off). CM4: text 277 284 B, bss 247 524 B.
- **Build note:** the generated `CM4/Release_Combined/application/source/subdir.mk` and `objects.list` in this checkout did not have `tcp_server.c` (added on master by tcp_servers). They are generated files (not in git); `tcp_server` was added by hand. A CubeIDE build generates them again.
- **Regression** (`logs/2026-12-05_v442_regression.log`): all pass. N0b is accepted.

| Test | V4.2.2 (tcp_servers 8.4–8.6) | V4.4.2 |
|---|---|---|
| `probe` 2008, 2020 | ok | ok (1 ms) |
| `reconnect 2008 20`, `synabort 2008 20`, `takeover` | pass | pass: 0 failures |
| `quit 10`, `drop 10` | 0 failed first commands | 0 failed first commands |
| `cliout 5` | constant lengths | constant lengths (1362, 979, 233) |
| `heap` | 150 096 B free, 4 024 B for each session | 154 200 B free, 4 024 B for each session |
| datastream `reconnect 20` | all ok | all ok |
| datastream `single 2000` | 1 579–1 995 reads/s | 1 855 reads/s |
| datastream `pipe 32` (3 runs) | — | 7 951–9 739 reads/s, no gap > 5 ms |
| datastream `pipe 96` (15 runs) | 9 900–11 600 reads/s | 9 396–10 846 reads/s, no gap > 5 ms |

**Load** (`netstress.py`, stats over USB), compared with datastream_tcp 6.4 run 2 (V4.2.2):

| Result | V4.2.2, 1800 s, flood after 1530 s | V4.4.2, 300 s, flood after 200 s (`v442_netstress.log`) | V4.4.2, 1800 s, flood after 1530 s (`v442_netstress_1800.log`) |
|---|---|---|---|
| CM4 halts | none | none | none |
| TCP connections / errors | 180 / 0 | 30 / 0 | 180 / 0 (4 340 352 register reads; V4.2.2: 4 058 976) |
| Ping lost | 0.15 % | 0.52 % (the flood is one third of the run) | 0.24 % (tcp_servers 8.6 also measured 0.15–0.24 %) |
| Minimum free heap | 62 192 B | 62 720 B | 62 704 B |
| Minimum free network buffers | 0 | 0 | 0 |

### 7.3 N7 results (2026-12-05, final normal build, `NI_TEST` off)
Logs: `logs/2026-12-05_n7_regression.log`, `logs/2026-12-05_n7_netstress_1800.log`.

| Test | V4.4.2 before the fixes (7.2) | Final build |
|---|---|---|
| `tcpsrv_test.py` probe, reconnect, synabort, takeover, quit, drop | pass | pass: 0 failures |
| `cliout 5` | constant (help 1362, sys-stats 233) | constant (help 1362, sys-stats 465: the new counter lines) |
| `heap` | 154 200 B free, 4 024 B for each session | 141 720 B free, 4 024 B for each session. 12 480 B less free heap: 8 more network buffers on the RX ring (NI6). |
| datastream `reconnect 20` | all ok | all ok |
| datastream `single 2000` | 1 855 reads/s | 1 703 reads/s |
| datastream `pipe 96` | 9 396–10 846 reads/s | 10 134–10 636 reads/s, no gap > 5 ms |
| `netstress.py 1800 1530 --usb`: halts | none | none |
| connections / errors | 180 / 0 | 180 / 0 |
| TCP register reads | 4 340 352 | 4 020 384 |
| ping lost | 0.24 % | 0.26 % |
| minimum free heap | 62 704 B | 62 712 B |
| minimum free network buffers | 0 | 0 |

- **R7:** the heap minimum and the buffer minimum are not lower. The idle free heap is lower by the 8 RX buffers of NI6 (a user decision).
- **New counters during the 30-minute run** (`sys-stats`): 4 923 274 RX frames, 282 156 lost (266 216 with no network buffer, 15 940 missed by the DMA or the MTL), 5 721 RBU events; 8 497 374 TX frames, 0 time-outs, 0 failures, longest wait 2 ms. The losses come from the UDP flood after 1530 s, when all network buffers are in use. Before N2 nothing counted them.
- **Script fixes:** with the info page off by default, `tcpsrv_test.py heap` and `netstress.py --usb` read nothing. Both now send `sys-stats`. The copies in `specs/Done` (datastream_tcp, memory_layout, tcp_servers) have the same fix.

## 8. Rig notes
- **Test base:** master `9149586` (the tcp_servers fix) with the V4.4.2 library of N0b. It sets `ipconfigTCP_KEEP_ALIVE_INTERVAL` 5 and `tcpMAXIMUM_TCP_WAKEUP_TIME_MS` 2000, and the TCP CLI no longer locks out.
  - Make the "Before" and the "After" runs on this base, with only the changes of this spec on top.
  - Write the base commit and the build commit in each log.
  - If master moves before N7, rebase this branch. Then run again each "Before" test that the master change can affect.
- **Before each run:** flash a build from this branch with `jf.sh`, because the board can hold a build from another branch. Only one session uses the rig at a time.
- **Home rig:** Portenta at 10.1.22.208, host 10.1.22.101 (`enp0s31f6`), J-Link. No ANA board, but this spec does not need it.
- **Cable pulls** need the user. A managed switch port that can go down and up by command would let a script do them.
- **Raw packets** (F2, F3) need root on the host, or `CAP_NET_RAW`.

## 9. Out of scope
- The TCP servers (spec `tcp_servers`).
- IPv6, DHCP, MDNS and LLMNR.
- A move of the network stack to CM7.
- PHY changes beyond the link check.

## Scripts

The scripts for this spec are in this folder, and their output logs are in `logs/`, with dated file names.
- `tcpsrv_test.py`, `con.py`, `stats.py` and `jf.sh`: copies from [tcp_servers](../Done/tcp_servers/) (TCP server tests, USB console, CLI stats, build and flash).
- `tcptest.py` and `netstress.py`: copies from tcp_servers, which copied them from [datastream_tcp](../Done/datastream_tcp/) (datastream tests and the load test).
- `nitest.py MODE`: the tests of this spec (modes `stat`, `csum`, `frag`, `mcast`, `fault`, `txwait`, `burst`, `mutex`, `pull`). See the script header. `csum` and `frag` need `sudo`.
