# Spec: review, evaluate and improve the STM32H7 network interface driver

**Status:** draft 2026-12-04. Apply later. Decisions NI1–NI6 (section 5) are open. Every finding has a test (section 6) that must confirm it before the fix and pass after it. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date next to it. Make one commit when the spec is finished.

**Test rule:** every finding (F1–F15, C1–C5) has a test in section 6.
1. Run the test before the fix. The result must confirm the finding.
2. Fix only a confirmed finding. If the test does not confirm a finding, mark it "not confirmed" and ask the user before any change.
3. Run the same test again after the fix. The result must show that the problem is gone.
4. Record both results, with the log file names, in the table of section 6.

## 1. Scope

- **File under review:** `CM4/Middlewares/FreeRTOS-LTS/FreeRTOS/FreeRTOS-Plus-TCP/source/portable/NetworkInterface/STM32Hxx/NetworkInterface.c` (1224 lines). This is the FreeRTOS+TCP V4.2.2 STM32Hxx driver, with three local changes (see 2.1).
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
| Stack | FreeRTOS+TCP V4.2.2, IPv4 only, multi-interface API (`ipconfigIPv4_BACKWARD_COMPATIBLE` 0), no DHCP |
| Buffers | `BufferAllocation_2` (heap), 64 network buffer descriptors, `ETH_RX_BUF_SIZE` = `ETH_TX_BUF_SIZE` = 1536 |
| Zero copy | RX and TX (`ipconfigZERO_COPY_RX_DRIVER` = `ipconfigZERO_COPY_TX_DRIVER` = 1) |
| Checksum offload | TX and RX (`ipconfigDRIVER_INCLUDED_TX_IP_CHECKSUM` = `..._RX_IP_CHECKSUM` = 1) |
| Packet filter | `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 1, `ipconfigETHERNET_DRIVER_FILTERS_FRAME_TYPES` 1 |
| DMA descriptors | 16 TX, 8 RX, in `.ethernet_data` |
| Tasks | EMAC task: priority `configMAX_PRIORITIES - 1` (12), stack `4 * configMINIMAL_STACK_SIZE` = 256 words (1 KB). IP task: priority 11 |
| Caches | CM4 has no D-cache, so the `__DSB()` calls are sufficient |

**Local changes against the V4.2.2 file** (diff against `NetworkInterface.c.bak`):
1. `niSTATIC_PACKET_POOL` removes the 96 KB static pool (commit 43b7ca4).
2. `xGetPhyLinkStatus()` wrappers for both API modes.
3. `FreeRTOS_NetworkDown()` is called when the link goes down.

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
| F3 | H | **The stack trusts a packet filter that does not exist.** With `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 1, `FreeRTOS_IPv4.c` skips the destination-address check and the drop of IP fragments. The driver does not do these checks. So fragments (which the stack cannot assemble) and packets for other IP addresses go into the stack. | `FreeRTOSIPConfig.h`, `FreeRTOS_IPv4.c:283` |
| F4 | M | **The MAC filter passes all multicast.** `ENABLE_HASH_FILTER_SETTINGS` (0x416) sets PM (bit 4, pass all multicast) together with HUC, HMC and HPF. The comment says "Multicast filter - None". Every multicast frame on the LAN uses an RX descriptor and a network buffer. | `xSTM32H_NetworkInterfaceInitialise` |
| F5 | M | **DMA error recovery is incomplete.** On a DMA error event the task sets `gState` to READY and calls `HAL_ETH_Start_IT()` again, without a stop and without a reset of the descriptors. After a fatal bus error (`FBE`) the HAL has disabled the interrupts and the DMA has stopped, so this may not recover. A MAC error sets `gState` to ERROR and calls the weak `HAL_ETH_MACErrorCallback()`, which nobody overrides; then `HAL_ETH_Transmit_IT()` can fail until the next DMA error. | `prvEMACHandlerTask`, `HAL_ETH_IRQHandler` |
| F6 | M | **The RX checksum-offload setting is written after use.** `MACConf.ChecksumOffload` is set after `HAL_ETH_SetMACConfig()`, so it has no effect. It works today only because `HAL_ETH_Init()` enables it by default. | `prvEthernetUpdateConfig` |
| F7 | M | **Link up does not reset the TX ring.** `HAL_ETH_Stop_IT()` / `HAL_ETH_Start_IT()` do not reset `CurTxDesc`, `TailTxDesc` or the DMA descriptor-list pointer. After F1's `memset`, the software indices and the DMA position can disagree. | link-down and link-up branches |
| F8 | M | **An init failure is permanent and silent.** If `HAL_ETH_Init()` or the task creation fails, `xMacInitStatus` stays `eMACFailed`. The stack calls the init function again, and it returns `pdFAIL` for ever, with no report. | `xSTM32H_NetworkInterfaceInitialise` |
| F9 | L | `xTxConfig` (a static) is filled before `xTransmissionMutex` is taken. Only the IP task sends today, so this is safe, but it is fragile. | `xSTM32H_NetworkInterfaceOutput` |
| F10 | L | `prvRevBits32()` uses `1 << 31` on a signed `int` (undefined behaviour). | hash filter helpers |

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
| NI1 | Base for the work | (a) **Fix the present V4.2.2 STM32Hxx driver** (small, known risk). (b) Move to a newer FreeRTOS+TCP STM32 driver, if a newer release has one that uses the present ST HAL ETH API. First compare it (N0). |
| NI2 | Fix for F2 (RX checksums) | (a) **The driver reads `IPCE`/`IPHE` and drops bad frames.** (b) Set `ipconfigDRIVER_INCLUDED_RX_IP_CHECKSUM` 0, so the stack checks in software (costs CPU time on CM4). |
| NI3 | Fix for F3 (packet filter) | (a) **Set `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 0**, so the stack checks (simple). (b) The driver checks the destination address and fragments before it sends the frame to the IP task (saves buffers in floods). |
| NI4 | Fix for F5 (DMA and MAC errors) | (a) **Full restart:** stop, release all TX buffers, rebuild the RX and TX rings, start. (b) Count the error and call `FreeRTOS_NetworkDown()`, so the stack calls the init again. (c) Count only. |
| NI5 | Code that is not built (C2) | (a) **Keep it**, so a diff against upstream stays small. (b) Remove it. |
| NI6 | Ring sizes (F13) | (a) **Keep 8 RX / 16 TX** unless N1 shows `RBU`. (b) Change after N1 (for example 16 RX / 8 TX). Each descriptor is 32 bytes; with zero copy the RX buffers come from the 64 network buffers. |

The **bold** option is the recommendation.

## 6. Tests

**Test build:** the switch `NI_TEST` (in `application_config.h`, off in a normal build) adds:
- test counters: RX frames, RX multicast frames, RX lost (no buffer, IP queue full), RX checksum-error frames, TX timeouts, TX failures, DMA errors, `RBU` events, link changes, the free network buffer count, the TX semaphore count, and the maximum wait time in `xSTM32H_NetworkInterfaceOutput()`;
- the CLI command `NET:STAT`, which prints them;
- the CLI command `NET:FAULT FBE|MAC|RBU`, which makes the fault on purpose (see T5);
- a switch to make `HAL_ETH_Init()` fail (see T8).

The test counters are not the permanent counters of F11. They exist so that the tests can see the events before the fixes. N2 makes the permanent counters.

**Host tools:** raw packets need root or `CAP_NET_RAW` on the host. The script `nitest.py` (to write in N1) sends them with scapy, or with a raw socket. Logs go to `logs/`.

| Test | Finding | Method | Confirms the finding if | Passes after the fix if | Before (date, log) | After (date, log) |
|---|---|---|---|---|---|---|
| T1 | F1 | `netstress.py` sends traffic. Pull the cable while TX is busy, wait 5 s, connect it again. 20 times. Read `NET:STAT` after each. | the free buffer count or the TX semaphore count is lower after the pulls than before | after 100 pulls, both counts are the same as before, and TX works | | |
| T2 | F2 | Send datastream UDP requests (port 2011) and a TCP SYN (port 2009) with a wrong UDP, TCP or IP header checksum. | the board answers, or `NET:STAT` shows the frame passed to the stack | no answer, and the checksum-error count rises | | |
| T3 | F3 | (a) Send a datastream UDP request as two IP fragments. (b) Send a request to the board's MAC address, but with another destination IP (10.1.22.250). | the board answers (a) or (b), or the stack handles the frame | no answer; the frames are dropped and counted | | |
| T4 | F4 | Read `ETH_MACPFR` with the J-Link. Send UDP to the multicast group 239.1.2.3 from the host. | PM (bit 4) is set, and the RX multicast count rises | PM is clear, and the multicast count does not rise | | |
| T5 | F5 | `NET:FAULT FBE`: point one RX descriptor at an address that the ETH DMA cannot reach, to get a fatal bus error. `NET:FAULT MAC`: put the HAL in its MAC-error state. Then try ping and datastream. | the network does not recover, and nothing reports it | it recovers, or it reports the fault, as NI4 says | | |
| T6 | F6 | Test build with `ipconfigDRIVER_INCLUDED_RX_IP_CHECKSUM` 0. Pull and connect the cable. Read the IPC bit of `ETH_MACCR` with the J-Link. | IPC is still 1 | IPC is 0 (it follows the setting) | | |
| T7 | F7 | As T1, but read `CurTxDesc`, `TailTxDesc` (`NET:STAT`) and `ETH_DMACCATDR` (J-Link) after each link return. Send 1000 ping packets. | the software index and the DMA descriptor do not agree, or TX stops or loses packets | they agree, and all 1000 pings answer | | |
| T8 | F8 | Test build that makes `HAL_ETH_Init()` fail. Boot and read `sys-stats` and the warning register. | nothing shows the fault | a fault count or warning shows it | | |
| T9 | F9 | Test build with an assert at the write of `xTxConfig`: the task must hold `xTransmissionMutex`. Send traffic. | the assert fires | the assert does not fire | | |
| T10 | F10 | Host test: compile `prvRevBits32()` and the hash code with `-fsanitize=undefined`. Compare the hash of known MAC addresses (for example 01:00:5E:00:00:FB). | the sanitizer reports the shift | no report, and the same hash values as before | | |
| T11 | F11 | Run T1, T2, T3 and T5 on the normal build, and read `sys-stats`. | `sys-stats` shows none of the events | `sys-stats` shows each event in its counter | | |
| T12 | F12 | Test build: stop the TX-complete processing for 1 s with `NET:FAULT`, while the host pings the board every 10 ms. Read the maximum wait time. | the maximum wait is near 200 ms, and pings fail during the wait | the maximum wait is below the limit set in N5 (or the design answers it another way) | | |
| T13 | F13 | Flood at line rate with `netstress.py`, and short bursts of 20 frames. Read the `RBU` and RX lost counts. | `RBU` or lost frames appear while buffers are free | (only if confirmed and NI6 changed the ring) fewer `RBU` events and lost frames | | |
| T14 | F14 | Run T1, T2, T5 and T13. Read the EMAC task stack high-water mark with `task-stats`. | less than 25 % of the stack stays free | at least 25 % stays free | | |
| T15 | F15 | List the CM4 task priorities. During T13, measure the worst delay of each time-critical CM4 task (for example the interlock checks). | a time-critical task misses its period because of the EMAC task | no task misses its period | | |
| T16 | C1 | `git ls-files` in the driver folder. | `NetworkInterface.c.bak` is listed | it is not listed | | |
| T17 | C2 | Count the lines that are not built, and build. | the code is present | as NI5 says; the build is the same size or smaller | | |
| T18 | C3 | `grep` for the stale comments. | they are present | they are gone | | |
| T19 | C4 | Build the driver with `-Wcast-function-type`. | a warning for the PHY hook casts | no warning | | |
| T20 | C5 | Build the driver with `-Wunused-parameter -Wunused-function`. | warnings for the driver | no warnings for the driver | | |

## 7. Targets
Each target builds cleanly (CM7 first, then CM4) with no new warnings.

- [ ] **N0 – Upstream comparison.** Compare the file with the V4.2.2 original and with the latest FreeRTOS+TCP STM32H7 driver. List the upstream fixes that apply to F1–F15. Answer NI1.
- [ ] **N1 – Test build and confirmation of the findings.**
  - Make the `NI_TEST` build and the script `nitest.py`.
  - Run T1–T20 on the present driver.
  - Record each result in the "Before" column, with its log in `logs/`.
  - Mark each finding "confirmed" or "not confirmed". Ask the user about each finding that is not confirmed.
  - *Accept:* every test has a "Before" result.
- [ ] **N2 – Counters (F11).** Permanent driver counters in a struct, readable by CM4 code. `sys-stats` shows them. *Accept:* T11 passes.
- [ ] **N3 – Link loss (F1, F7).** Release every TX buffer and give back every TX count before the descriptors are cleared, under `xTransmissionMutex`. Reset the TX ring indices on link up. *Accept:* T1 and T7 pass.
- [ ] **N4 – Input checks (F2, F3, F4).** Apply NI2 and NI3. Correct the MAC filter bits. *Accept:* T2, T3 and T4 pass.
- [ ] **N5 – Error recovery and waits (F5, F6, F8, F12).** Apply NI4. Fix F6 and F8. Set a limit for the TX wait. *Accept:* T5, T6, T8 and T12 pass.
- [ ] **N6 – Cleanup and sizes (F9, F10, F13–F15, C1–C5).** F9, F10 and C1–C5 as NI5 says. Apply NI6 if T13 confirmed F13. Change the EMAC stack or priority only if T14 or T15 confirmed them. *Accept:* T9, T10 and T13–T20 pass (or are "not confirmed" and closed by the user).
- [ ] **N7 – Final retest and record (R7).** Run T1–T20 again on the final normal build (the tests that need `NI_TEST` on the final code with `NI_TEST` on). Run the datastream_tcp tests and a 30-minute `netstress.py --usb` run. Record all results. Move this folder to `specs/Done`.

## 8. Rig notes
- **Test base:** master `9149586` (the tcp_servers fix). It sets `ipconfigTCP_KEEP_ALIVE_INTERVAL` 5 and `tcpMAXIMUM_TCP_WAKEUP_TIME_MS` 2000, and the TCP CLI no longer locks out.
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

The scripts for this spec go in this folder, and their output logs go in `logs/`. None exist yet. Planned: `nitest.py` (raw-packet tests T2–T4, T12 and the `NET:STAT` reader). The datastream_tcp scripts `netstress.py` and `tcptest.py` are reused from `specs/Done/datastream_tcp/`; copy them here when they are used.
