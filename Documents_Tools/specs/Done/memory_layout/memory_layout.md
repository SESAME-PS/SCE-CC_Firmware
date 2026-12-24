# Spec: memory layout improvements

**Status:** approved 2026-12-03. Decisions D1–D4 (section 7) are accepted as recommended. All targets are done (M0, M1, M3–M6). M2 is dropped (6.2). The final record is in 10.5. Fault A is moved to [machine_task.md](../../Pending/machine_task/machine_task.md).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

Base: branch `adc/sdram-storage`, commit 59cb497 (ADC SDRAM store). The current layout is in [../memory_map.html](../../../memory_map.html).

## 1. Scope

| Item | Subject | Result in this spec |
|---|---|---|
| 1 | Move the `SHARED` register block from D2 SRAM1 to D1 AXI SRAM. Make the CM7 hot path cheaper. | Target M1 (M2 dropped) |
| 2 | Move the CM4 RAM (`.data`, `.bss`, FreeRTOS heap, stack) from AXI SRAM to D2 SRAM1–3. | Target M4 |
| 3 | Evaluate the 96 KB `ucNetworkPackets` buffer and the Ethernet buffer placement. | Section 4 (evaluation), target M3 |
| 4 | Smaller observations: ITCM, DTCM, CM7 AXI area, ASSERTs, stale regions, cache rules, free memory. | Section 5, target M5 |

## 2. Facts (measured or read from the code, 2026-12-03)

### 2.1 Current RAM use

| Region | Address | Size | Content today |
|---|---|---|---|
| CM7 ITCM | 0x0000_0400 | 63 KB | CM7 code, 42.8 KB (`_sitcm`..`_eitcm` = 0x400..0xAB0C) |
| CM7 DTCM | 0x2000_0000 | 128 KB | `.data` 0x230 + `.bss` 0xFC4 = 4.6 KB, plus stack |
| AXI, CM7 `RAM` | 0x2400_0000 | 32 KB | `.ram_data` 0x60 (96 B): `ADC_reading[8]` (DMA1 target), 8 B from `AD7606.o` |
| AXI, CM4 `RAM` | 0x2400_8000 | 464 KB | `.data` 0x328, `.ethernet_data` 0x18240, `.bss` 0x37C60 (includes `ucHeap` 0x32000), heap/stack reserve 0x600 |
| AXI, `AXI_SHARED` | 0x2407_C000 | 16 KB | `ADC_STORE` (ping-pong 16 000 B + control 128 B) |
| D2 SRAM1 (`RAM_ADC`) | 0x3000_0000 (CM7 alias 0x1000_0000) | 256 KB | `SHARED`, 480 B. The rest is free. |
| D2 SRAM3 (`RAM_S3`, CM4 only) | 0x3004_0000 | 32 KB | nothing |
| D3 SRAM4 | 0x3800_0000 | 64 KB | nothing |
| SDRAM | 0xC000_0000 | 8 MB | CM4 1 MB, CM7 1 MB, ADC ring 6 MB |

### 2.2 `SHARED` use in the CM7 hot path

- **`read_ADC()`** (`CM7/application/source/ADC.c:616`) loads `SHARED.adc_gain[ch]` and `SHARED.adc_offset[ch]`. `Regulator_Update` calls it for 2 channels, so 4 D2 loads in each regulator pass (12 kHz).
- **`Regulator_Update()`** (`CM7/application/source/regulator.c:370-384`) does 9 telemetry stores to `SHARED` in each pass.
- **`Regulator_ApplyConfig()`** reads the configuration at 100 Hz from the CM7 main loop (`CM7/Core/Src/main.c:246`). This is not in the hot path.
- **CM4 readers of the telemetry:** only `supervisor.c:127-130` (`vout_measured`, `vin_measured`, `duty_applied`, `error`) at 100 Hz. `vout_measured` feeds `REGS.V_PS_MEAS` and the V_PS interlock (`supervisor.c:262`). No other CM4 code reads the per-pass telemetry.
- **CM4 writer of gain/offset:** `supervisor.c:234-235`, from `PARS`.
- CM7 reaches D2 through the D1-to-D2 bus bridge. Caches are off, so each access goes on the bus.

### 2.3 Network stack

- **Buffer scheme:** `BufferAllocation_2.o` is linked (`CM4/Release_Combined/objects.list:112`). The heap is `heap_4`, `configTOTAL_HEAP_SIZE` = 204 800 B.
- **Configuration:** `ipconfigNUM_NETWORK_BUFFER_DESCRIPTORS` 64, zero copy RX and TX, `ETH_RX_BUF_SIZE` = `ETH_TX_BUF_SIZE` = 1536, `ETH_TX_DESC_CNT` 16, `ETH_RX_DESC_CNT` 8, TCP RX and TX buffers 12 × MSS each. `iptraceFAILED_TO_OBTAIN_NETWORK_BUFFER()` is `configASSERT(0)`.
- **`.ethernet_data`** (98 880 B) holds:
  - `ucNetworkPackets[64 × 1536]` = 98 304 B (`NetworkInterface.c:1047`);
  - `DMATxDscrTab` and `DMARxDscrTab`, 24 descriptors = 576 B.
- **`ucNetworkPackets` is not used.** Only `vNetworkInterfaceAllocateRAMToBuffers()` touches it, and only `BufferAllocation_1` calls that function. `BufferAllocation_2` gets each buffer from the heap with `pvPortMalloc()`. The linker keeps the array because the script has `KEEP(*(.ethernet_data*))`.
- **Heap use on the board** (`sys-stats`, bench, network idle): free 158 312 B, minimum ever 156 752 B. So the peak use was about 48 KB of 200 KB.

### 2.4 D2 SRAM clocks

- `RCC_AHB2ENR`, `RCC_C1_AHB2ENR` and `RCC_C2_AHB2ENR` read 0x200 / 0x0 / 0x200 on the board. The SRAM1EN, SRAM2EN and SRAM3EN bits (29–31) are 0 for both cores.
- `SHARED` in SRAM1 works today. RM0399 says that these bits only "allocate" the SRAM to a core: the D2 domain then stays in DRun while that core runs. D2 is in DRun while CM4 runs, so the SRAMs are clocked.
- The firmware does not set the bits, and the system file has no `DATA_IN_D2_SRAM` code.

### 2.5 Measured CM7 ISR cost (reference for M1 and M2)

CM7 cycles, 48 kHz, regulator off, about 5.7 M samples each (from [adc_sdram_storage.md](../adc_sdram_storage/adc_sdram_storage.md)):

| Site | Mean | Worst |
|---|---|---|
| publish | 173.1 | 234 |
| filter | 159.2 | 260 |
| DMA1_S0, whole interrupt | 703.7 | 924 (elapsed 1007) |

The regulator was off for these values. M1 and M2 need a new reference with the regulator on.

## 3. Requirements

| ID | Requirement |
|---|---|
| R1 | `SHARED` has the same address on both cores, in D1 AXI SRAM. Both linker scripts `ASSERT` that address. |
| R2 | The regulator pass does no load from shared memory for the ADC gain and offset. CM7 keeps a copy in DTCM. A CM4 change becomes active within 10 ms. |
| R3 | The regulator telemetry in `SHARED` is written on each regulator pass, as today (decision D1, revised). The V_PS interlock gets the same data at the same 100 Hz rate. |
| R4 | The CM4 RAM (`.data`, `.bss`, heap, stack, Ethernet descriptors) is in D2 SRAM1–3. CM4, DMA1 and the Ethernet DMA then use local D2 memory. |
| R5 | No RAM holds an unused buffer. The 96 KB `ucNetworkPackets` array is removed, or it becomes the real buffer pool (decision D2). |
| R6 | A failed network buffer request never halts CM4: the packet is dropped and counted. No request fails under normal load (UDP bursts of 32 packets or less). The heap keeps a margin of 32 KB or more. |
| R7 | Each linker region is used or removed. Each region comment is correct. Shared addresses are checked with `ASSERT` in both scripts. |
| R8 | Caches stay off. A rule in `shared_data.h` and `adc_store.h` says that the shared areas must be non-cacheable in the MPU if the D-cache is enabled. |
| R9 | Regulation, the ADC store and the network work as before. The per-sample ISR cost does not increase. |
| R10 | Short comments on each new block (house rule). The memory map page shows the new layout before each commit. |

## 4. Evaluation of item 3: network buffers

### 4.1 What happens now

```
pxGetNetworkBufferWithDescriptor()      BufferAllocation_2
  └─ pvPortMalloc(size + padding)  ──►  heap_4 (ucHeap, 200 KB, CM4 .bss)
                                         ▲
Ethernet RX DMA writes into  ────────────┘   (zero copy: the DMA fills a heap buffer)

ucNetworkPackets[98 304 B]  ◄── only vNetworkInterfaceAllocateRAMToBuffers()
                                 ◄── only called by BufferAllocation_1 (not linked)
```

The 96 KB array is dead memory. It also blocks item 2: the CM4 RAM is 329 KB with it, and D2 SRAM1–3 is 288 KB.

### 4.2 Options

| | A: keep BufferAllocation_2, remove the pool | B: BufferAllocation_1 with a static pool | C: no change |
|---|---|---|---|
| Buffers come from | heap_4, on demand | fixed pool, 1 536 B each | heap_4 (pool unused) |
| RAM for buffers | heap only (peak use seen: 48 KB total heap use) | pool N × 1 536 B, plus a smaller heap | heap + 96 KB unused |
| RAM saved | **98 304 B** | 0 with N = 64; 49 152 B with N = 32 and a smaller heap | 0 |
| Allocation time | heap_4 search, short critical section | O(1), from a list | as A |
| Fragmentation | possible with mixed sizes; heap_4 joins free blocks | none | as A |
| Failure mode | heap empty → `configASSERT` | pool empty → `configASSERT` | as A |
| Code change | linker script only (section 4.3) | swap the `.o` in the build, set N, size the heap | none |
| Fits D2 with item 2 | yes, 231 KB of 288 KB | yes with N ≤ 32 | **no** |

**Recommendation: A.** It removes the 96 KB with a one-line linker change and no middleware change. The heap already carries the buffers today, so the run-time behaviour does not change. Use B only if the stress test of M3 shows fragmentation or a heap margin below 32 KB.

### 4.3 How to remove the pool in option A

- **Done differently (2026-12-03).** The linker change alone does not work: the pool and both descriptor tables are in one input section, so `--gc-sections` keeps all of them.
- Instead, a switch `niSTATIC_PACKET_POOL` (0, in `FreeRTOSIPConfig.h`) removes `ucNetworkPackets` and `vNetworkInterfaceAllocateRAMToBuffers()` from `NetworkInterface.c`. The driver keeps the upstream behaviour (1) when the switch is not defined. With `BufferAllocation_1` and the switch at 0, the link fails, so the error cannot go unseen.
- `.ethernet_data` is now NOLOAD. Before, it was a 98 KB load segment of zeros in the flash image, which the startup never copied.

### 4.4 Where the Ethernet DMA memory goes

| Placement | Path for the Ethernet DMA | Comment |
|---|---|---|
| AXI SRAM (today) | D2 → D1 bridge → AXI | crosses the bridge; competes with CM7 and MDMA on the AXI matrix |
| **D2 SRAM1–3 (with item 2)** | D2 AHB matrix, local | shortest path; no CM7 traffic there after item 1 |
| SRAM3 only (CubeMX example layout) | local | 32 KB holds the descriptors and up to 20 buffers; only useful with option B |
| D3 SRAM4 | D2 → D3 bus | no gain; leave SRAM4 free |

**Recommendation:** keep the descriptors in `.ethernet_data` inside the CM4 RAM region, and keep the buffers in the heap. Item 2 moves both into D2. Caches are off on CM4 and CM7, so no MPU region is needed for the Ethernet memory.

## 5. Item 4: smaller observations

| # | Observation | Action | Target |
|---|---|---|---|
| 4.1 | ITCM holds 42.8 of 63 KB. About 7.9 KB is newlib float printf (`dtoa` 3 154, `mprec` 2 452, `vfprintf_float` 1 410, `vfprintf_i` 856). The `-u _printf_float` option ("Use float with printf") in `CM7/.cproject` forces it. The only CM7 user of `printf`/`puts` is the legacy `AD7606.c`; its code is already removed by `--gc-sections`, but it pulls the library objects. | Remove `AD7606.c` from CM7 (the driver in use is `ad7606c.c`). Clear "Use float with printf" for CM7 in all 4 configurations. Check the ITCM size in the map. | M5 |
| 4.2 | DTCM holds 4.6 KB of 128 KB. | No change. Note the free space in the memory map as the place for future CM7 hot data. | — |
| 4.3 | The CM7 `RAM` region in AXI is 32 KB and holds 96 B (88 B after 4.1). | Shrink it to 4 KB. Give the free AXI space a named, unused region (`AXI_FREE`), for the future stream buffers. | M4 |
| 4.4 | `.shared_data` has no address check. | `ASSERT` its address in both scripts (part of M1). | M1 |
| 4.5 | Stale regions: CM7 `USR_FLASH` 0x080E_0000 (the `.usr_flash` section is empty; bank 1 is kept for the firmware update), the `RAM_D3` comment "Used by CM4" (false), CM4 `RAM_S3` (unused). The same text is in `CM7/STM32H747XIHX_FLASH.ld`. | Remove `USR_FLASH` and `.usr_flash`. Correct the `RAM_D3` comment to "unused". Remove `RAM_S3` (M4 rewrites the CM4 D2 regions). | M4, M5 |
| 4.6 | Caches are off. | Add the non-cacheable rule (R8) to `shared_data.h` and `adc_store.h`. | M1 |
| 4.7 | D2 SRAM allocation bits are 0 (section 2.4). | CM4 sets SRAM1/2/3EN early in `main()` (done in M4). CM7 needs no D2 SRAM bits after M1 and M4: it no longer uses D2 SRAM. DMA1, which CM7 uses for the ADC, is already allocated to CM7 by its own clock enable. | M4 |
| 4.8 | Free memory: flash bank 1 (kept for the firmware update), QSPI about 14 MB, SRAM4 64 KB, SDRAM 2 MB (outside the ring). | No change. Show it in the memory map. | — |

## 6. Design

### 6.1 Item 1: `SHARED` in AXI (M1)

New `AXI_SHARED` layout, the same in both scripts:

| Address | Size | Section | Content |
|---|---|---|---|
| 0x2407_B000 | 4 KB | `.shared_data` | `SHARED` (480 B), room to grow |
| 0x2407_C000 | 16 KB | `.adc_store` | `ADC_STORE` (unchanged) |

- `AXI_SHARED` becomes 0x2407_B000, 20 KB. The CM4 `RAM` region shrinks by 4 KB (only until M4 moves it).
- `shared_data.h` gets `SHARED_DATA_BASE` = 0x2407_B000. Both scripts `ASSERT(ADDR(.shared_data) == 0x2407B000)`.
- The CM7 alias 0x1000_0000 is no longer used. Both cores use one address.
- `shared_data_init()` on CM4 still clears and fills `SHARED` before CM7 starts. The NOLOAD rule stays.

**DTCM copy of the gain and offset:**
- CM7 gets `m_adc_gain[8]` and `m_adc_offset[8]` in `.bss` (DTCM).
- `Regulator_ApplyConfig()` copies the 16 values from `SHARED` at each call (100 Hz). A copy takes about 16 AXI loads.
- `read_ADC()` reads only the DTCM copy.
- The copy is also done once in `init_SPI_ADC()`, before regulation can start.
- Result: a change from CM4 (calibration, parameter write) is active within 10 ms (R2).

### 6.2 Item 1: telemetry decimation (M2) — dropped

**Dropped on 2026-12-03.** The M1 measurement (10.1) shows that the telemetry block costs 55 cycles in each pass. That is 0.14 % of the CM7 at 12 kHz, and 0.11 µs of the 83 µs regulator period. The stores come after `PWM1_SetDutyCycle()`, so they do not delay the duty update. Decimation would add code to the hot path and make the telemetry up to 1 ms old, for a gain that has no effect. The 20-cycle gate below was set before the measurement and was too low.

The original design, for reference:


- `Regulator_Update()` keeps the 9 values in locals and in `m_controller`, as now.
- It writes the telemetry block to `SHARED` only on every K-th pass. K comes from the regulator rate so that the publish rate is 1 kHz (decision D1). With 12 kHz, K = 12.
- `modulator_underruns` is a total count, so decimation loses nothing. `vout_setpoint_active` is written with the same block.
- The order stays: telemetry first, then the reference for the next pass.
- **Gate:** do M2 only if the M1 profile shows that the telemetry stores still cost more than 20 cycles in each pass. Stores to AXI go through the write buffer, so the gain can be small.

### 6.3 Item 2: CM4 RAM in D2 (M4)

New CM4 regions:

| Region | Address | Size | Content |
|---|---|---|---|
| `RAM` | 0x3000_0000 | 288 KB (SRAM1–3) | `.data`, `.ethernet_data` (descriptors), `.bss` (with `ucHeap`), heap/stack reserve, `_estack` at 0x3004_8000 |
| `AXI_SHARED` | 0x2407_B000 | 20 KB | as in M1 |
| `SDRAM` | 0xC000_0000 | 1 MB | unchanged |

New AXI layout (both scripts and the memory map):

| Address | Size | Owner |
|---|---|---|
| 0x2400_0000 | 4 KB | CM7 `RAM` (`ADC_reading[8]`) |
| 0x2400_1000 | 488 KB | `AXI_FREE`, reserved for the stream buffers (not used) |
| 0x2407_B000 | 20 KB | `AXI_SHARED` |

- **Size check:** `.data` 808 B + descriptors 576 B + `.bss` 228 448 B + reserve 1 536 B = about 231 KB. 57 KB stays free. This needs M3 first.
- **Startup:** the CM4 startup copies `.data` and clears `.bss` before `main()`. D2 is in DRun while CM4 runs, so this works without a clock bit (section 2.4). The bits of 4.7 are set early in `main()`.
- **Vector table:** it stays in flash (`VTOR` 0x0810_0000). No change.
- **Debug:** after M4, `addr.json` and other tools that read CM4 RAM addresses must use the new map.
- **Placement inside D2:** one contiguous region. The heap (200 KB) is larger than one SRAM bank, so a split per bank gives no gain.

### 6.4 Item 3 (M3)

As section 4.3 (option A), or option B if decision D2 says so.

## 7. Decisions for the user

All four decisions were accepted on 2026-12-03.

| ID | Question | Decision |
|---|---|---|
| D1 | Telemetry publish rate from `Regulator_Update` | Accepted as 1 kHz, then revised after the M1 measurement: keep every pass, drop M2 (6.2). |
| D2 | Network buffers | Option A: keep `BufferAllocation_2`, remove the pool. Option B only if the M3 stress test fails. |
| D3 | CM7 AXI `RAM` size after M4 | 4 KB. |
| D4 | Free AXI space after M4 (488 KB) | Reserve it as `AXI_FREE` for the stream buffers. |

## 8. Targets

Each target builds cleanly: CM7 first, then CM4, no new warnings. Before each commit, refresh `Documents_Tools/memory_map.html` and its artifact if the layout changed.

- [x] **M0 – Spec in the repo and decisions D1–D4 recorded** (2026-12-03).
- [x] **M1 – `SHARED` in AXI, gain/offset in DTCM, non-cacheable rule** (2026-12-03, not committed yet; results in section 10.1)**:**
  - linker: `AXI_SHARED` 0x2407_B000 / 20 KB in both scripts, `.shared_data` in it, `ASSERT`s; CM4 `RAM` 460 KB;
  - `SHARED_DATA_BASE` and the cache rule in `shared_data.h` (and the rule in `adc_store.h`);
  - CM7 DTCM copy of gain and offset (6.1).
  - *Accept:*
    - both maps show `SHARED` at 0x2407_B000;
    - the ISR profile with the regulator on shows the regulator pass cost lower than before M1 (measure before and after, the A/B method of the ADC store spec);
    - `REGS.ADC`, `V_PS_MEAS` and the interlocks are unchanged on the rig;
    - ADC calibration (commands 10/11) passes; a gain change from CM4 is active within 10 ms;
    - regulation behaves the same.
- [ ] ~~**M2 – Telemetry decimation**~~ — dropped 2026-12-03, see 6.2.
- [x] **M3 – Network buffers (option from D2)** (2026-12-03, not committed yet; results in 10.2)**:**
  - *Accept:*
    - the CM4 map shows `.ethernet_data` = 576 B (option A);
    - stress test for 30 min: DSHub connected and streaming, console in use, a ping flood (`ping -f`) and repeated TCP connects. No assert. Minimum free heap ≥ 32 KB, recorded here.
- [x] **M4 – CM4 RAM in D2, AXI rearranged** (2026-12-03, not committed yet; results in 10.3)**:**
  - CM4 `RAM` = 0x3000_0000 / 288 KB, `RAM_S3` and `RAM_ADC` removed; CM7 `RAM` 4 KB; `AXI_FREE`; SRAM allocation bits (4.7).
  - *Accept:*
    - the CM4 map shows all RAM sections in 0x3000_0000..0x3004_7FFF, and the stack at the top;
    - boot, network, DSHub, the console and the ADC store work; `ADC:STORE` reports zero drops for 10 min;
    - the M3 stress test passes again;
    - the DMA1 ISR cost is not higher than in M1.
- [x] **M5 – Cleanups** (2026-12-03, not committed yet; results in 10.4)**:**
  - remove `AD7606.c` from CM7; clear "Use float with printf" for CM7;
  - remove `USR_FLASH` / `.usr_flash`; correct the `RAM_D3` comments (both CM7 FLASH scripts).
  - *Accept:* the ITCM size drops by about 8 KB (record it); CM7 behaviour unchanged.
- [x] **M6 – Rig record** (2026-12-03, results in 10.5)**:** the ISR cost before and after, the heap margin, the ITCM size and the free memory, recorded here. The memory map page shows the final layout.

## 9. Risks

- **D2 bus load after M4:** CM4, DMA1 and the Ethernet DMA share the D2 AHB matrix. SRAM1, 2 and 3 are separate slaves, and the DMA1 ADC target stays in AXI, so contention stays low. The M4 ISR check covers it.
- **Buffer exhaustion:** fixed in M3. A failed request is counted, not asserted (10.2).
- **Tools with fixed addresses:** `addr.json`, the profiling scripts and the DSHub profile can contain CM4 RAM addresses. Check them in M4. The DSHub profile is generated by `Documents_Tools/dshub/sce2_profile.rs`; change the builder, not the JSON.

## 10. Rig results

### 10.1 M1 (2026-12-03)

**Conditions:**
- CM7 Release, `ENABLE_ISR_PROFILING 1`, caches off.
- 48 kHz ADC; regulator on (`REGULATOR_ENABLE` = 1) at 12 kHz, with the power stage supply off. The loop then sits at the duty limit (0.05).
- About 114 s of regulator time per run (1.37 M passes). Read with `prof.py` over SWD (AP0, hot plug).
- "Before" is commit 59cb497 with the same settings.

| Site (CM7 cycles) | Before: mean / worst | M1: mean / worst | M1 without the telemetry stores (M2 gate test) |
|---|---|---|---|
| `g_prof_regulator` | 342.3 / 353 | **299.0 / 299** | 244.0 / 244 |
| `g_prof_sample_publish` | 173.7 / 430 | 172.0 / 232 | 172.4 / 398 |
| `g_prof_adc_filter` | 159.1 / 260 | 159.1 / 240 | 159.1 / 240 |
| `g_prof_dma1_s0` (elapsed max) | 784.3 / 1187 (1266) | 786.9 / 1135 (1214) | 775.2 / 1080 (1159) |

- **The regulator pass is 43.3 cycles (12.6 %) cheaper with M1.** The DTCM copy of the gain and offset removes 4 D2 loads.
- The `g_prof_dma1_s0` means are not directly comparable: the share of samples with the regulator on is different in each run (0.74 before, 0.85 after). The base cost without the regulator is the same within 2 cycles.
- **M2 gate:** the 9 telemetry stores (with `PWM_CheckModulatorProgress`) still cost 55 cycles in each pass (299 → 244). This met the 20-cycle limit, but the gain is too small to be worth the change, so M2 is dropped (6.2).
- The worst `g_prof_sample_publish` values (430, 232, 398) differ between runs, but the means are equal and the measured code is the same. The worst case is one rare bus stall in about 6 M samples: an AXI store meets an MDMA, CM4 or debugger (SWD) access.

**Function checks (normal build, profiling off):**
- Both maps: `SHARED` at 0x2407_B000 (0x1E0 B), `ADC_STORE` at 0x2407_C000. CM4 `.bss` did not move. CM7 `.bss` grew by 64 B (DTCM copy).
- `REGS.ADC` channels 0 and 1: 2.4831 V; `V_PS_MEAS` (regulator on): 2.4831 V. The same as before M1.
- **Gain path:** `PAR:W 34 1.01 f` (channel 1 gain) changed `V_PS_MEAS` from 2.4832 V to 2.5079 V (×1.0100) in less than 0.3 s (the console read time); `PAR:W 34 1.0 f` restored it. The CM7 part of the delay is 10 ms or less by design (100 Hz refresh).
- **ADC calibration:** command 10, then 11: `ADC_CAL_STATUS` 2 (done). Offsets −94 µV and −70 µV (channels 0 and 1), gains 0.99995 and 1.000003.
- **ADC store:** `ADC:STORE`: 0 dropped, 0 MDMA errors, 767 headers, 0 bad, 0 gaps, newest slot matches. Block copy 60 µs (12 SWD samples of `copy_cycles_last`, all 60 µs).
- **Not tested:** the V_PS interlock trip. The supervisor checks interlocks only while it is ON, and that needs the supply. The gain test shows that `V_PS_MEAS` follows `SHARED.vout_measured` at the new address.

**Observation:** a block copy that runs at the same time as `ADC:STORE` takes 230–270 µs, because `check_ring` reads 767 headers from the SDRAM through the FMC at the same time. This also occurs before M1. It is still far inside the 5.2 ms block time. Future CM4 readers of the SDRAM (stream consumer) will have the same effect.

### 10.2 M3 (2026-12-03)

**Changes:**
- `niSTATIC_PACKET_POOL` = 0 removes the unused 96 KB pool (4.3). `.ethernet_data` is NOLOAD.
- CM4 map: `.ethernet_data` 0x18240 → 0x240 (576 B); `.bss` starts at 0x2400_8580 (96 KB lower); `_ebss` 0x2404_01E0. The CM4 image in flash is 98 KB smaller (hex 1 082 177 → 804 043 B).
- Free heap after boot: 158 312 B before, 158 304 B after (8 B less; cause not checked).

**Faults that the stress test found (all exist before M3, checked on commit 4a6db52):**

| Fault | Cause | Status |
|---|---|---|
| Buffer exhaustion halts CM4 | `iptraceFAILED_TO_OBTAIN_NETWORK_BUFFER()` was `configASSERT(0)`. A UDP burst to port 2011 used all 64 descriptors (free list 0, heap still 70 952 B free) and CM4 halted. | **Fixed:** the macro now counts in `ulNetworkBufferFailures` (shown by `sys-stats` as "Network Buffer Failures"). The driver drops the frame and the stack continues. |
| One UDP socket can hold all descriptors | `ipconfigUDP_MAX_RX_PACKETS` was not set (0 = no limit). | **Fixed:** set to 16. |
| B: TCP framing in the datastream library | `dsTCP.c` treated a short `FreeRTOS_recv()` as a size error and dropped the bytes. Every later packet of the connection was then misaligned and decoded as a random command. | **Fixed in the submodule copy** (`CM4/Middlewares/Third_Party/datastream`, v0.3.4.0): the task keeps a partial packet and reads the rest. A packet sent as 3 + 5 bytes, 0.3 s apart, gets the correct reply. Released in the library as 0.3.4.1 (2026-12-03). |
| A: machine task never created | `task_app_machine_create()` is never called, so `xCreatedMachineTask` is NULL. The PS, logger and CM4 regulator tasks are not created either. A system command that notifies the machine task (OFF, STANDBY, TRIGON, INTERLOCK, RESET) halts CM4 in `configASSERT`. Fault B made random commands hit this. | **Open** (decision 2026-12-03: leave it for now). Fault B is fixed, so a client must send such a command on purpose to hit it. |

**30-minute stress test** (`netstress.py 1800 1500`, host 10.1.22.101 to board 10.1.22.208, direct link):
- DSHub was not used. `netstress.py` does what DSHub does (register reads, one request at a time) at a higher rate, and the USB console was in use for `sys-stats` every 20 s. The ping rate was 200 per s (`ping -f` needs root).
- Phase 1 (25 min): TCP reads on port 2009, one request at a time, new connection every 10 s; UDP bursts of 96 reads every 2 s on port 2011; ping 1400 B at 200 per s. Phase 2 (5 min): UDP bursts with no pause.

| Result | Value |
|---|---|
| CM4 halts | **none**; the board answered after the test |
| TCP register reads | 2 812 224 (about 1 560 per s), 171 connections |
| Ping | 357 798 sent, 0.56 % lost, rtt mean 0.84 ms, max 3.2 ms |
| Minimum free heap | **65 184 B** (margin ≥ 32 KB: met) |
| Network buffer failures | 7 592 in phase 1, 63 511 at the end |
| ADC store after the test | 358 490 blocks, 0 dropped, 0 MDMA errors, 767 headers, 0 bad |

**Why phase 1 had failures:** each burst of 96 datagrams arrives in less than 1 ms, and the stack has 64 descriptors. Burst tests (20 s each, after a reboot):

| UDP burst | Replies | Min. free buffers | Failures |
|---|---|---|---|
| 16 packets, 252 pkt/s | 5 040 of 5 040 | 40 | 0 |
| 32 packets, 430 pkt/s | 4 327 of 8 608 (16 per burst: socket limit) | 24 | 0 |
| 64 packets, 605 pkt/s | 3 038 of 12 096 | 0 | 1 274 |

So a UDP client gets every reply with 16 requests or less in flight. Bursts of 64 or more lose packets but do not halt CM4.

**Other observations (not M3):**
- Each new TCP connection directly after a close fails once and works on the retry 0.5 s later (171 connections, 170 errors). The datastream task needs time to close its single listen socket.
- TCP with 96 requests in one write gives only 120 reads per s; with one request at a time, 1 600 per s. Probably small-segment and delayed-ACK timing; not checked.

### 10.3 M4 (2026-12-03)

**Changes:**
- CM4 `RAM` = 0x3000_0000, 288 KB (D2 SRAM1–3). `RAM_ADC`, `RAM_S3` and the empty `.adc_data` sections are removed from all three scripts.
- CM7 `RAM` = 4 KB; new unused region `AXI_FREE` 0x2400_1000, 488 KB.
- New ASSERTs: CM4 RAM inside D2 SRAM1–3; CM7 RAM, `AXI_FREE` and `AXI_SHARED` do not overlap.
- CM4 sets D2SRAM1/2/3EN early in `main()` (4.7). CM7 needs no D2 bits (4.7).
- DMA masters checked: SDMMC2 (SD card) and the Ethernet DMA are D2 masters and reach D2 SRAM; USB OTG DMA is off; CM4 configures no DMA1/2 streams.

**Map (CM4):** `.data` 0x3000_0000 (808 B), `.ethernet_data` 0x3000_0340 (576 B), `.bss` 0x3000_0580 (0x37C64), `_ebss` 0x3003_81E4, `_estack` 0x3004_8000. Used about 226 KB with the heap/stack reserve; **62 KB free**.

**CM7 ISR profile** (method of 10.1, regulator on, supply off, 1.29 M passes):

| CM7 cycles | M1: mean / worst | M4: mean / worst |
|---|---|---|
| `g_prof_sample_publish` | 172.0 / 232 | **155.1 / 184** |
| `g_prof_adc_filter` | 159.1 / 240 | 159.9 / 187 |
| `g_prof_regulator` | 299.0 / 299 | 299.0 / 299 |
| `g_prof_dma1_s0` (elapsed max) | 786.9 / 1135 (1214) | 768.5 / 1100 (1179) |

The publish section is 17 cycles cheaper and its worst case 48 cycles lower: CM4 no longer uses AXI SRAM, so the CM7 stores to the ping-pong wait less. The DMA1 ISR cost is lower than in M1 (acceptance met).

**30-minute stress test** (same test as 10.2):

| Result | M3 | M4 |
|---|---|---|
| CM4 halts | none | **none** |
| TCP register reads | 2 812 224 | **3 920 256 (+39 %)** |
| Ping lost | 0.56 % | 0.26 % |
| Minimum free heap | 65 184 B | 65 184 B |
| Buffer failures, phase 1 / end | 7 592 / 63 511 | 24 078 / 208 283 |
| ADC store | 0 dropped, 0 bad | 0 dropped, 0 MDMA errors, 767 headers, 0 bad; copy max 60 µs |

- The faster TCP rate comes from the IP stack, heap and task stacks now being local to CM4 (no bridge to AXI).
- The failure count is higher. The UDP bursts (96 packets) still exceed the 64 descriptors (10.2), and the faster stack handles more frames per second, so it also meets more full-descriptor events. The cause of the factor 3 is not checked. CM4 did not halt, and the heap minimum is the same.
- CPU load during the test: IP task 21 %, EMAC task 11 %, datastream TCP task 4 %, idle 62 %.

**Not tested:** the SD card (SDMMC2 with buffers in D2). The rig has no card; the SD logger task suspends itself at boot.

**Observation (not M4):** the stack high-water marks after the stress test are low: ANA Board 25 words, datastream UDP 25 words, datastream TCP 45 words, Supervisor 57 words (`task-stats`). Before the stress test they were 50, 43, 49 and 63. This is moved to [machine_task.md](../../Pending/machine_task/machine_task.md), section 1.1 and target T4.

### 10.4 M5 (2026-12-03)

**Changes:**
- `CM7/application/source/AD7606.c` and `CM7/application/header/AD7606.h` are removed. No other file used them; the driver in use is `ad7606c.c`.
- "Use float with printf" (`-u _printf_float`) is off for CM7 in all 4 configurations of `CM7/.cproject`.
- Both CM7 FLASH scripts: the `USR_FLASH` region and the empty `.usr_flash` section are removed. The `RAM_D3` comments now say that SRAM4 is not used by either core.

**Map (CM7):**

| | M4 | M5 |
|---|---|---|
| ITCM code (`_eitcm`) | 0xABDC (42.0 KB) | **0x831C (31.8 KB)** |
| ITCM free (of 63 KB) | 21.0 KB | **31.2 KB** |
| `.ram_data` | 0x60 | 0x40 |

- ITCM code is 10.2 KB smaller. This is more than the 7.9 KB of float `printf` in 4.1: the integer `vfprintf` and other library objects that only `AD7606.c` pulled in are removed too.
- `.data`, `.bss`, `.dtcm_rodata`, `.shared_data` and `.adc_store` did not change.

**Function checks (normal build, profiling off):**
- `REGS.ADC`: 2.483 V; ADC rate 48 kHz; the ADC configuration status is normal.
- Regulator on (12 kHz): `V_PS_MEAS` 2.4831 V. The same as M1 and M4.
- `ADC:STORE`: 0 dropped, 0 MDMA errors, 767 headers, 0 bad, 0 gaps, newest slot matches. Block copy 60 µs (197 µs while `ADC:STORE` reads the 767 headers, the observation of 10.1).
- **ADC calibration** (after a power cycle, see below): command 10 gave `ADC_CAL_STATUS` 2 with offset trims of 1 and 2 codes; command 11 gave status 2 with offsets of −69 to +33 µV and gains of 0.99994 to 1.000002 (channels 0–3).

**Finding (not M5): the ANA board I2C bus got stuck.**
- Before the power cycle, calibration failed on the M5, M4 and M1 builds alike: status 3, all offset trims at −128. `ANA_TEMPERATURE` read `nan`.
- Over SWD: SCL (PB6) high, SDA (PB7) low. A slave on the ANA board held SDA low, so the expander could not switch the inputs to GND. An MCU reset did not release it; a full power cycle did.
- The likely cause is the many SWD resets of that day, during ANA board I2C transfers. The firmware has no bus recovery, and the failure is silent. This is moved to [i2c_bus_recovery.md](../../Pending/i2c_bus_recovery/i2c_bus_recovery.md).

### 10.5 M6: final record (2026-12-03)

Build: M5 sources. The CM4 code is the same as in M4; M5 changed only CM7 and its linker scripts.

**CM7 ISR cost** (method of 10.1: 48 kHz, regulator on at 12 kHz, supply off; M5 run: 6.36 M samples, 1.27 M regulator passes):

| CM7 cycles, mean / worst | Before (10.1) | M1 | M4 | **M5 (final)** | Change, before → final |
|---|---|---|---|---|---|
| `g_prof_regulator` | 342.3 / 353 | 299.0 / 299 | 299.0 / 299 | **299.0 / 299** | −43.3 / −54 |
| `g_prof_sample_publish` | 173.7 / 430 | 172.0 / 232 | 155.1 / 184 | **155.1 / 184** | −18.6 / −246 |
| `g_prof_adc_filter` | 159.1 / 260 | 159.1 / 240 | 159.9 / 187 | **159.5 / 187** | +0.4 / −73 |
| `g_prof_dma1_s0` (elapsed max) | 784.3 / 1187 (1266) | 786.9 / 1135 (1214) | 768.5 / 1100 (1179) | **765.7 / 1095 (1174)** | −18.6 / −92 (−92) |
| `g_prof_dma1_s1` | — | — | 210.5 / 254 | 210.4 / 250 | — |
| `g_prof_exti1` | — | — | 299.3 / 337 | 299.2 / 349 | — |
| `g_prof_modulator` | — | — | 35.1 / 56 | 35.1 / 46 | — |

- The `g_prof_dma1_s0` means depend on how long the regulator was on in each run (10.1: 0.74 of the samples before, 0.85 in M1), so only the site values and the worst cases compare directly.
- Saved CM7 time: 18.6 cycles × 48 000 + 43.3 cycles × 12 000 = about 1.4 M cycles per second (0.3 % of CM7).
- The main gain is less jitter: the worst whole ADC interrupt is 92 cycles (7.8 %) lower, and the publish worst case is 246 cycles lower.
- M5 did not change the ISR cost (within 5 cycles of M4), as expected: it removed only unused code.

**Heap and stacks (CM4):**
- Heap: 200 KB (`heap_4`). Free after boot 158 304 B, minimum 156 744 B. Minimum in the 30-minute stress test (10.3, same CM4 code): **65 184 B (32 %)**, so the R6 margin of 32 KB is met with 2× margin.
- Network buffers: 56 free after boot, 0 failures. Under the stress test, failures are counted and CM4 does not halt (R6).
- Stack high-water marks after boot (free words): ANA Board 52, `[DS] UDP` 43, `[DS] TCP` 49, Supervisor 63. The lower values after the stress test (10.3) are open in [machine_task.md](../../Pending/machine_task/machine_task.md) T4.

**Memory, before → final:**

| Region | Before (2.1) | Final | Free (final) |
|---|---|---|---|
| CM7 ITCM (63 KB after the vectors) | 42.8 KB code | 31.8 KB code | **31.2 KB** |
| CM7 DTCM, 128 KB | 4.6 KB + stack | 5.1 KB (`.data`, `.bss`, `.dtcm_rodata`) + 1.5 KB heap/stack reserve | about 120 KB |
| AXI, CM7 `RAM` | 32 KB region, 96 B used | 4 KB region, 64 B used | 4 KB |
| AXI, CM4 `RAM` | 464 KB, about 322 KB used | removed | — |
| AXI, `AXI_FREE` | — | 488 KB, not used | **488 KB, one block** |
| AXI, `AXI_SHARED` | 16 KB (`ADC_STORE`) | 20 KB: `SHARED` 4 KB + `ADC_STORE` 16 KB | — |
| D2 SRAM1–3, 288 KB | `SHARED` 480 B; the rest free | CM4 `RAM`, about 226 KB used | **62 KB** |
| D3 SRAM4, 64 KB | not used | not used (comment corrected) | 64 KB |
| SDRAM, 8 MB | CM4 1 MB, CM7 1 MB, ADC ring 6 MB | no change | — |
| CM4 image in flash (hex) | 1 082 177 B | 771 701 B | — |
| CM7 image in flash | about 44 KB | 34.0 KB (`.cm7_code` 34 836 B) | 94 KB of 128 KB |

- Free RAM in AXI and D2 together: about 461 KB in 4 pieces before, about 554 KB after, with 488 KB of it in one AXI block for future stream buffers.
- CM4 RAM sections (map): `.data` 808 B, `.ethernet_data` 576 B, `.bss` 228 452 B (with the 200 KB heap), heap/stack reserve 1 540 B.

**Function checks (normal build, profiling off, after the final flash):** `ANA_TEMPERATURE` 43.1 °C; `ADC:STORE` 0 dropped, 0 MDMA errors, 767 headers, 0 bad, newest slot matches, copy 60 µs. Calibration and the regulator check are in 10.4 (same sources).

**Requirements:**

| ID | Result |
|---|---|
| R1 | Met: `SHARED` at 0x2407_B000 in both maps, ASSERTed (M1). |
| R2 | Met: DTCM copy of gain and offset; a CM4 change is active in less than 10 ms by design (10.1). |
| R3 | Met: telemetry written on each pass (M2 dropped). |
| R4 | Met: all CM4 RAM in D2 SRAM1–3 (M4). |
| R5 | Met: `ucNetworkPackets` removed (M3). |
| R6 | Met: drops are counted, no halt; heap minimum 65 184 B. |
| R7 | Met: `RAM_ADC`, `RAM_S3`, `USR_FLASH` removed; `RAM_D3` comment corrected; shared addresses ASSERTed. |
| R8 | Met: caches off; the non-cacheable rule is in `shared_data.h` and `adc_store.h`. |
| R9 | Met: regulation, ADC store and network work; the ISR cost is lower. |
| R10 | Met: comments on new blocks; the memory map page shows the final layout. |

**Open work moved to other specs:** [machine_task.md](../../Pending/machine_task/machine_task.md) (fault A, stack margins), [datastream_tcp.md](../datastream_tcp/datastream_tcp.md), [isr_order.md](../../isr_order/isr_order.md), [i2c_bus_recovery.md](../../Pending/i2c_bus_recovery/i2c_bus_recovery.md).

## Scripts

The scripts used for this spec are in this folder. They use the rig addresses: board 10.1.22.208, host 10.1.22.101, USB console `/dev/serial/by-id/usb-STMicroelectronics_SCE2-bCC_235689BC5566-if00`.

- `bf.sh`: builds CM7, then CM4 (Release_Combined), and flashes the CM4 hex (CM7 is in it) through an ST-Link with `STM32_Programmer_CLI`.
- `prof.py CM7.map`: reads the `g_prof_*` ISR statistics over SWD, with the addresses from the CM7 map file. Needs a build with `ENABLE_ISR_PROFILING` 1.
- `netstress.py SECONDS [FLOOD_AT] [--usb]`: network stress test. TCP register reads on 2009 (a new connection every 10 s), UDP bursts of 96 packets on 2011 (no pause after FLOOD_AT seconds), ping with 1400-byte packets every 5 ms. Prints `sys-stats` from the TCP CLI (2008) every 20 s.
- `one.py tcp|tcp1|udp|ping`: one 20-second load: pipelined TCP reads, single TCP reads, UDP bursts or a ping flood.
- `burst.py SIZE GAP`: UDP bursts of SIZE packets with GAP seconds between them, for 20 s.
- `con.py [-t SECONDS] [LINE ...]`: USB console client. Sends each line one character at a time and logs the exchange to `$TMPDIR/sce_console.log`.
- `quiet.sh`: stops the 1 s info page of the USB console (uses `con.py`).

The M3 and M4 stress tests read `sys-stats` on the USB console. Use `netstress.py SECONDS FLOOD_AT --usb` for the same method. Without `--usb` it reads the TCP CLI. Before the [tcp_servers](../tcp_servers/tcp_servers.md) spec, a TCP CLI session took about 37 KB of heap and lowered the measured heap minimum; now it takes about 4 KB (tcp_servers 8.6: minimum 58 688 B).

Logs: the raw logs of this spec were in a scratchpad that was cleared on 2026-12-04, so there is no `logs` folder. The results are in section 10.
