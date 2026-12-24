# Spec: move to the unified FreeRTOS+TCP STM32 network driver

**Status:** draft 2026-12-05, extended 2026-12-24 (G15–G17, T15, from `link_loss_detection`). Apply after the spec `network_interface` is finished. Decisions UD1–UD6 (section 5) are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date next to it. Make one commit when the spec is finished.

**Test rule:** every gap (G1–G17) has a test in section 6.
1. Run the test on the new driver before you change it. The result must confirm the gap.
2. Change the driver only for a confirmed gap. If the test does not confirm a gap, mark it "not confirmed" and ask the user before any change.
3. Run the same test again after the change. The result must show that the gap is closed.
4. Record both results, with the log file names, in the table of section 6.

## 1. Scope

- **New driver:** `source/portable/NetworkInterface/STM32/NetworkInterface.c` of FreeRTOS+TCP V4.4.2 (2310 lines). Upstream added it in V4.3.0 for the STM32 F4, F7, H5 and H7. It uses the new ST HAL ETH API (`HAL_ETH_ReadData()`, `HAL_ETH_ReleaseTxPacket()`, the RX allocate and link callbacks).
- **Driver that it replaces:** the legacy STM32Hxx driver (`STM32/Legacy/STM32Hxx` upstream, `NetworkInterface/STM32Hxx` in this project), with the fixes of the spec `network_interface`, and its changed old HAL ETH (`stm32hxx_hal_eth.c`).
- **Files in the same work:**
  - the HAL ETH that the new driver uses (decision UD1): `stm32h7xx_hal_eth.c/.h` and `stm32h7xx_hal_eth_ex.c/.h`;
  - `CM4/STM32H747XIHX_FLASH.ld`: the sections of the new driver;
  - `CM4/.cproject` and `CM4/.project`: the source folders and include paths;
  - `CM4/Core/Inc/stm32h7xx_hal_conf.h` and `SCE-CC_Firmware.ioc`: the ETH settings;
  - `CM4/Core/Src/eth.c`: `HAL_ETH_MspInit()` and the ETH interrupt priority;
  - `CM4/application/source/TCPIP.c`: the call `pxSTM32H_FillInterfaceDescriptor()` (the new name is `pxSTM32_FillInterfaceDescriptor()`);
  - `CM4/application/header/FreeRTOSIPConfig.h`: the driver switches;
  - `CM4/application/header/eth_counters.h`, `ni_test.h`, `taskstats.c`: the counters and the test build of the spec `network_interface`, moved to the new driver.
- **Not in scope:** the TCP servers, the datastream library, a newer FreeRTOS+TCP release, IPv6.

## 2. Context

### 2.1 Why move
- Upstream maintains the unified driver. The legacy drivers are kept only "for compatibility" (V4.4.2 README). They get only small changes.
- The new driver already has upstream answers for some findings of the spec `network_interface`: F1 (TX buffers released after a stop), F4 (no "pass all multicast"), F6 (checksum setting order) and F7 (the HAL resets the TX ring at start).
- The cost: a new HAL ETH layer, new descriptor and buffer handling, new linker sections, and a full test run again. The local fixes of the spec `network_interface` must move into the new driver.

### 2.2 Facts checked in the code (2026-12-05)
| Item | Fact |
|---|---|
| HAL ETH | The new driver needs the new API. Upstream ships a copy in `STM32/Drivers/H7`. The project has the Cube HAL V1.11.6 file in `Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_eth.c`, but it is not built today (only `stm32h7xx_hal_eth_ex.o` is in the build). The two copies differ (about 990 lines, without white space). |
| Old HAL | The legacy `stm32hxx_hal_eth.c` defines functions with the same names as the new HAL. Only one of the two can be in the build. |
| Linker sections | The new driver puts its descriptors in `.TxDescripSection` and `.RxDescripSection`, and its static buffer pool (only for `BufferAllocation_1`) in `.EthBuffersSection`. The CM4 linker script has only `.ethernet_data`. Without new entries, the linker places these sections where it chooses. |
| Buffers | The project uses `BufferAllocation_2`. The new driver gets RX buffers with `pxGetNetworkBufferWithDescriptor()` in `HAL_ETH_RxAllocateCallback()`, so it works with both schemes. Its `uxNetworkInterfaceAllocateRAMToBuffers()` (fixed pool) is only for `BufferAllocation_1`. |
| Cache and MPU | The CM4 has no data cache (`__DCACHE_PRESENT` is defined only for the CM7). The cache code of the driver is not built. Its `MPU_Config()` example is inside `#if 0`. |
| Switches | It needs zero copy for RX and TX, task notifications, counting semaphores and mutexes (all set). It warns when `ipconfigUSE_LINKED_RX_MESSAGES` is 0 (decision UD5). |
| Task | `niEMAC_TASK_PRIORITY` = `configMAX_PRIORITIES - 1` (12), stack `4 * configMINIMAL_STACK_SIZE`, as the legacy driver. |
| Waits | `niEMAC_TX_MAX_BLOCK_TIME_MS` 20 ms (legacy after the spec `network_interface`: 10 ms). |
| Entry point | `pxSTM32_FillInterfaceDescriptor()` (legacy: `pxSTM32H_FillInterfaceDescriptor()`). |
| `HAL_ETH_MspInit()` | The example in the driver is inside `#if 0`. The project keeps its own in `eth.c`. |

## 3. Gaps of the new driver

Each gap comes from a code reading of the V4.4.2 file, or from the N0 comparison of the spec `network_interface` (section 7.1). None is confirmed until its test confirms it.

| # | Sev | Gap | Related finding |
|---|---|---|---|
| G1 | H | **Packet filter path is broken.** With `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 1 it calls `eConsiderPacketForProcessing()`, which does not exist in the stack ("TODO"). It also reads the RX descriptor after the HAL moved to the next one. The project uses 0 (spec `network_interface`, NI3), so the path must stay off. | F3 |
| G2 | M | **RX checksum errors.** `HAL_ETH_GetRxDataErrorCode()` returns only RDES3 errors, not `IPCE`/`IPHE`. The MTL drops these frames while `DIS_TCP_EF` is 0; the check of the spec `network_interface` (`configASSERT`) must stay. | F2 |
| G3 | H | **DMA and MAC error events are ignored.** The handling of `eMacEventErrMac` and `eMacEventErrDma` is commented out. Only an ETH error state gives `HAL_ETH_Init()` and `HAL_ETH_Start_IT()`. A fatal bus error may not recover. | F5 |
| G4 | M | **Init failure.** Check what happens when `HAL_ETH_Init()` fails: a report, and a later retry. | F8 |
| G5 | M | **No counters.** No RX lost, RBU, missed-frame, TX time-out, DMA, MAC or link counters. `sys-stats` (spec `network_interface`, N2) needs them. | F11 |
| G6 | M | **TX wait.** Up to 20 ms for a descriptor, plus the mutex wait. Measure; decide the limit (legacy: 10 ms). | F12 |
| G7 | M | **A failed send.** Check that a buffer is released when `HAL_ETH_Transmit_IT()` fails. | F16 |
| G8 | M | **Mutex time-out.** Check that a TX descriptor count is given back when the mutex wait times out. | F17 |
| G9 | M | **Link loss.** Check that a link loss during TX (with the TX-complete processing delayed) loses no buffer and no TX count. | F1 |
| G10 | M | **MAC filter.** Check that multicast passes only for the hash entries (LLMNR). | F4 |
| G11 | L | **Ring sizes.** The rings come from `ETH_RX_DESC_CNT` / `ETH_TX_DESC_CNT` (16 / 8 after NI6). Check RBU under bursts. | F13 |
| G12 | M | **Network down.** Check that a link loss calls `FreeRTOS_NetworkDown()` (`ipconfigSUPPORT_NETWORK_DOWN_EVENT` 1). | — |
| G13 | M | **Linker sections.** `.TxDescripSection` and `.RxDescripSection` are not in the linker script. The DMA must reach them (D2 SRAM or AXI SRAM). | — |
| G14 | L | **Test build.** The `NI_TEST` hooks (counters, `NET:STAT`, `NET:FAULT`) of the spec `network_interface` are in the legacy file. Without them, the tests of section 6 cannot run. | — |
| G15 | M | **Link check time.** The new driver must use `ipconfigPHY_LS_HIGH_CHECK_TIME_MS` 1000 (spec `link_loss_detection`, LL1). Upstream uses 15 s. | — |
| G16 | M | **Old link loss in the PHY.** The PHY holds a loss until the next read of BMSR. `xPhyCheckLinkStatus()` in `Common/phyHandling.c` has a local second read (LL2). An update from upstream, or another copy of the file, loses it: false `link down` events. | — |
| G17 | M | **Second negotiation.** `xPhyStartAutoNegotiation()` in `Common/phyHandling.c` has a local check that does not start a negotiation again when it is complete (LL6). Without it, the board cuts the good link for about 1.6 s after each loss. | — |

## 4. Requirements
| ID | Requirement |
|---|---|
| R1 | The new driver passes every test that the fixed legacy driver passes (spec `network_interface`, section 6, "After" column), or a better result. |
| R2 | No regression: the datastream_tcp and tcp_servers tests (`tcptest.py`, `tcpsrv_test.py`, `netstress.py 1800 1530 --usb`) give the same or better results. The heap minimum and the buffer minimum are not lower than the legacy driver with 16 RX / 8 TX. |
| R3 | `sys-stats` shows the same driver counters as after the spec `network_interface` (`eth_counters_t`). |
| R4 | Each local change in the driver and the HAL has a short `SCE-CC:` comment, so a later upstream update can find it. The license headers stay. |
| R5 | The descriptors are in RAM that the ETH DMA can reach, in sections that the linker script names, with an `ASSERT` for their size. |
| R6 | One driver is in the build. The other is not built (decision UD2). |

## 5. Decisions for the user
| ID | Question | Options |
|---|---|---|
| UD1 | Which HAL ETH | (a) **The upstream copy in `STM32/Drivers/H7`** (the copy that upstream tested with the driver). (b) The project's Cube HAL V1.11.6 file (one HAL for the whole project; CubeMX keeps it). First compare the two (U0). |
| UD2 | The legacy driver | (a) **Remove it from the build, and from the tree when the spec is finished** (git keeps it). (b) Keep it in the tree with a build switch, as a fallback. |
| UD3 | Where the local fixes go | (a) **In the driver file, each with an `SCE-CC:` comment** (as the legacy driver). (b) In a separate file with hooks, so that the upstream file stays almost unchanged. |
| UD4 | Section placement | (a) **`.TxDescripSection` and `.RxDescripSection` in CM4 `RAM` (D2 SRAM), next to `.ethernet_data`.** (b) In a free part of the AXI SRAM. |
| UD5 | `ipconfigUSE_LINKED_RX_MESSAGES` | (a) **Keep 0** (no change to the stack). (b) Set 1, as the driver suggests; measure with `netstress.py`. |
| UD6 | TX wait limit (G6) | (a) **10 ms, as the legacy driver after the spec `network_interface`.** (b) Keep 20 ms (upstream). |

## 6. Tests

**Method:** the tests of the spec `network_interface` (`nitest.py`, `tcpsrv_test.py`, `tcptest.py`, `netstress.py`, the `NI_TEST` build), on the new driver. Copy the scripts to this folder when they are used. Logs go to `logs/`.

**Integration tests (I1–I4)** have no "Before": they check the move itself.

| Test | Gap | Method | Confirms the gap if | Passes after the change if | Before (date, log) | After (date, log) |
|---|---|---|---|---|---|---|
| I1 | — | Clean build, CM7 then CM4, with the new driver and the HAL of UD1. Map file check: the descriptor sections, their addresses and sizes. | — | no new warnings; the descriptors are in the region of UD4 | — | |
| I2 | — | Boot; ping; the TCP CLI; `sys-stats`; `task-stats`. | — | all work; EMAC task stack at least 25 % free | — | |
| I3 | — | `tcpsrv_test.py` (probe, reconnect, synabort, takeover, quit, drop, cliout, heap) and `tcptest.py` (reconnect, single, pipe 96). | — | the same results as the legacy driver (spec `network_interface`, N7) | — | |
| I4 | — | `netstress.py 1800 1530 --usb`. | — | no halt, 0 errors, heap and buffer minimum as R2 | — | |
| T1 | G9 | `nitest.py pull 5 hold`: `NET:FAULT TXHOLD` during each cable pull. | buffers or TX counts lost after a return | none lost after 5 pulls; 20 normal pulls (`nitest.py pull 20`) also lose none | | |
| T2 | G2 | `sudo nitest.py csum`. | a bad-checksum frame gets an answer | no answer; the `configASSERT` for `DIS_TCP_EF` is in the init | | |
| T3 | G1 | `sudo nitest.py frag` with `ipconfigETHERNET_DRIVER_FILTERS_PACKETS` 0. Build check: with 1, the build fails or the call is missing. | the board answers (a) or (b) | no answer; the filter path cannot be built by mistake | | |
| T4 | G10 | `nitest.py mcast`. | multicast frames reach the driver | no frame reaches the driver | | |
| T5 | G3 | `nitest.py fault FBE` and `nitest.py fault MAC`. | no recovery in 30 s, or no report | recovery within 5 s, and a restart count | | |
| T6 | G6 | `nitest.py txwait 1000`. | the wait is above the limit of UD6 | the wait is at most the limit | | |
| T7 | G4 | Test build with `NI_TEST_INIT_FAIL`. | nothing shows the failure, or no retry | `sys-stats` shows it, and the init runs again | | |
| T8 | G5 | Read `sys-stats` after T1, T5 and T13. | the events are not counted | each event is in its counter | | |
| T9 | G7 | `nitest.py txfail 20`. | the free buffer count falls | it does not fall | | |
| T10 | G8 | `nitest.py mutex 500`. | the free TX count is lower when idle | it is the same when idle | | |
| T11 | G11 | `nitest.py burst 50`. | RBU events with free buffers | no RBU events | | |
| T12 | G12 | Pull the cable; read the network event hook (`TCPIP.c`, `eNetworkDown`) in the debug log. | no network-down event | the event comes for each link loss | | |
| T13 | G13 | Map file: the sections and their addresses. | the sections are outside a DMA-reachable region, or not named in the linker script | they are in the region of UD4, with an `ASSERT` | | |
| T14 | G14 | Build with `NI_TEST`; run `nitest.py stat`. | `NET:STAT` is missing or gives no values | `NET:STAT` gives all values | | |
| T15 | G15, G16, G17 | REGRESSION N7: `linkloss.py pulls` with traffic on and off, then `quiet 600`. | losses not seen, false events, or a second cut of the link | the results of `link_loss_detection`: 40 of 40 losses seen in 1.1 s, 0 false events, no second cut | | |

## 7. Targets
Each target builds cleanly (CM7 first, then CM4) with no new warnings.

- [ ] **U0 – Preparation.** The spec `network_interface` is in `specs/Done`. Compare the two HAL ETH copies (UD1) and list the differences that matter (API, fixes). Answer UD1–UD6.
- [ ] **U1 – Build integration (I1, T13).** Add the new driver and the HAL of UD1 to the build; remove the legacy driver and its HAL from the build (UD2). Linker sections (UD4) with an `ASSERT`. `TCPIP.c`: `pxSTM32_FillInterfaceDescriptor()`. `xGetPhyLinkStatus()` wrappers if the application needs them. *Accept:* I1 and T13 "Before" recorded; the build is clean.
- [ ] **U2 – Test build on the new driver (T14).** Move the `NI_TEST` hooks and the permanent counters (`eth_counters_t`, `sys-stats`) to the new driver, with no other change. *Accept:* T14 passes; I2 passes.
- [ ] **U3 – Confirmation of the gaps.** Run T1–T13 and T15 on the new driver as upstream has it (only U1 and U2 changes). Record each "Before" result. Mark each gap "confirmed" or "not confirmed"; ask the user about each gap that is not confirmed. *Accept:* every test has a "Before" result.
- [ ] **U4 – Fixes.** Fix each confirmed gap, as the fixed legacy driver does (UD3, UD6). *Accept:* each "After" result passes.
- [ ] **U5 – Final retest and record (R1, R2).** Run I2–I4 and T1–T15 on the final normal build (the tests that need `NI_TEST` with `NI_TEST` on). Compare with the "After" results of the spec `network_interface`. Record all results. Remove the legacy driver from the tree (if UD2 (a)). Move this folder to `specs/Done`.

## 8. Rig notes
- **Board:** Portenta at 10.1.22.208, host 10.1.22.101 (`enp0s31f6`), J-Link, USB console. No ANA board; this spec does not need it.
- **Cable pulls** (T1, T12) need the user. **Raw packets** (T2, T3) need `sudo`; run them with `TMPDIR` set to a folder that root may write (`fs.protected_regular` blocks root from the user's `/tmp/sce_console.log`).
- **The USB info page is off after a boot.** An empty line turns it on and off.
- **Base:** the final commit of the spec `network_interface`. Flash a build from this branch before each run; only one session uses the rig at a time.

## 9. Out of scope
- A newer FreeRTOS+TCP release than V4.4.2.
- IPv6, DHCP, MDNS.
- A move of the network stack to CM7.

## Scripts

The scripts for this spec go in this folder, and their logs go in `logs/`. None exist yet. The scripts of the spec `network_interface` (`nitest.py`, `tcpsrv_test.py`, `tcptest.py`, `netstress.py`, `con.py`, `stats.py`, `jf.sh`) are reused; copy them here when they are used.
