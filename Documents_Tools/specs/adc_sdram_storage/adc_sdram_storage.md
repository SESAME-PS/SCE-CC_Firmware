# Spec: ADC sample storage in external SDRAM

**Status:** approved 2026-12-02. S0, S1, S4 and S5 are done (rig, 2026-12-03). S2 and S3 pass everything except one item each (see the rig results). Branch `adc/sdram-storage`, uncommitted.

## Rig results 2026-12-03
| Check | Result |
|---|---|
| Boot with the MPU regions | normal (QSPI, AD7606C, console) |
| `SDRAM:TEST` (user) | PASS |
| `ADC:STORE` after 68 min uptime | RUNNING, 785 346 blocks, **0 dropped, 0 MDMA errors**, headers continuous, newest slot = ping-pong |
| Block rate | 250 readings per block exactly (+571 blocks for +142 802 readings), about 192/s |
| FREEZE → REARM | blocks stopped while `live_count` advanced; resumed with exactly 1 gap |
| `REGS.ADC` vs yesterday | identical within noise (≈ 2.4830 V on all channels, < 0.5 mV apart); `ADC_FREQUENCY` 48 000 |
| Calibration 10 then 11 | both DONE; fine offsets ≈ ±60 µV, gains within 4e-5 of 1 |
| Block copy time (new `copy_cycles_*`) | **62 µs** (max since boot 62 µs), 1.2 % of the 5.2 ms budget |

**ISR cost, A/B on the rig:** 48 kHz, regulator off, profiling builds, about 5.7–5.8 M samples each, read over SWD (AP 0).
- **A:** committed `master` `e126234` (the old `ADC_buff` path).
- **B:** this branch.

| Site (CM7 cycles) | A mean / worst | B (HAL kick) mean / worst | C (register kick) mean / worst |
|---|---|---|---|
| sample publish | 180.2 / 222 | 172.1 / 206 | **173.1 / 234** |
| feedback filter | 284.6 / 312 | 159.6 / 265 | **159.2 / 260** |
| whole ADC interrupt (DMA1_S0) | 762.1 / 822 (elapsed 901) | 692.7 / 1119 (elapsed 1202) | **703.7 / 924 (elapsed 1007)** |

- **Per-sample work is cheaper:** the filter, which no longer reads back from D2, gains most, and the publish site meets R3.
- **The block-boundary work** runs once per 250 samples, after the regulator, so it never delays the loop.
  - With `HAL_MDMA_Start_IT` (B) it added about 300 cycles to the worst case.
  - **C (current)** starts the MDMA with direct register writes and uses its own `MDMA_IRQHandler`. The worst case is now about 100 cycles above `master` (924 vs 822; 1007 elapsed = 2.1 µs of the 20.8 µs period).
  - The normal C build was re-verified on the rig: 0 drops, 0 errors, 767 clean headers, copy 60 µs, freeze and re-arm with 1 gap.

**Found and fixed during the tests:**
- **Checker race:** `ADC:STORE` occasionally reported 1 bad header. It also checked the slot at `write_slot`, which is mid-copy. Readable history is `ADC_STORE_SLOTS - 1` slots (767, 3.99 s); this rule is now in `adc_store.h` and the checker.
- **Frozen display:** while frozen, the newest-slot comparison said "MISMATCH". It now reports "frozen".

**Not yet verified:**
- regulation running on this build (S2: the supply was kept off);
- a forced overrun (S3).


How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass, and note the date and commit next to it.

Based on the design note *ADC Streaming, Scope and Post-Mortem* (2026-12-02). This spec implements only its **storage** part: every ADC reading goes into a large SDRAM ring that the oscilloscope, post-mortem and streaming services will read later. Those services are not built here; their interfaces are prepared. The streamer is specified in [udp_streaming.md](../udp_streaming/udp_streaming.md).

## 1. Context
- **Today:**
  - CM7 reads the AD7606C once per conversion, at 48 kHz (8 channels, 18-bit codes in 32-bit words).
  - The SPI2 RX DMA (DMA1) writes the 8 words to `ADC_reading[]` in AXI SRAM (`.ram_data`). The per-sample DMA-complete interrupt decodes them into `ADC_buff[1000][8]` in **D2** SRAM, then reads them back from D2 for the feedback filters.
  - Measured (`Documents_Tools/isr_profiling/README.md`): the decode-and-publish section averages **286 cycles (0.60 µs)**, worst 578; the whole interrupt averages 860.
- **Goal:** keep every reading in the 8 MB SDRAM: a **6 MB ring, 4.0 s at 48 kHz**. It's split into blocks with a header each (sequence number, timestamp), so later services can address any sample by its absolute number. The per-sample work for regulation should get *cheaper*, not dearer.

### Design decisions
| Topic | Decision | Why |
|---|---|---|
| SPI DMA target | **Unchanged:** DMA1 keeps writing `ADC_reading[8]` in AXI SRAM | DMA1 can't reach the CM7 TCMs; the SPI/DMA re-arm code stays untouched |
| Ping-pong | **AXI SRAM (D1)**, 2 halves × **250 readings** × 32 B = **16 KB**, in a new shared AXI region | every CM7 access in the interrupt is local to D1; MDMA copies within D1 |
| Per-sample work | the interrupt loads the 8 words, decodes them in registers, and stores them into the ping-pong. The filters take the **decoded values from registers**; their state is already in DTCM (`m_filter`, `m_filtered_counts` in CM7 `.bss`). | drops today's 8 cross-domain stores to D2 and 8 read-backs from D2 |
| Block copy | **MDMA**, software-started on each full half (every 5.2 ms), AXI → SDRAM slot | no CPU copy; same bus domain; 5.2 ms to finish |
| CM4 live readers | read the ping-pong as a **500-row ring** (10.4 ms) through the D2→D1 bridge, newest complete row from a per-sample index | per-sample latency kept for the software interlocks; `ADC_buff` is removed, leaving one buffer |
| SDRAM ring | **6 MB at 0xC020_0000: 768 slots of 8 KB**, each one 250-reading block = 4.0 s | leaves 2 MB of SDRAM free; post-trigger and stream granularity of 5.2 ms |
| Control area | in the same shared AXI region, after the ping-pong | one region, mapped identically by both cores |
| CM4 signal | CM7 releases a hardware semaphore per completed block | the consumer spec enables the CM4 interrupt later |

### Options weighed (accesses per sample in the interrupt, caches off)
| Option | Loads | Stores | Extra | MDMA path | Verdict |
|---|---|---|---|---|---|
| Today | 8 AXI + 8 D2 | 8 D2 | — | — | baseline 286 cycles |
| D2 ping-pong, DMA retargeted | 8 D2 | 8 D2 | DMA register write | D2 → FMC (crosses) | about equal to today |
| AXI ping-pong, DMA retargeted | 8 AXI | 8 AXI | DMA register write | AXI → FMC | fast, but changes the DMA re-arm |
| **AXI receive + AXI ping-pong (chosen)** | 8 AXI | 8 AXI | none | AXI → FMC | **fastest; DMA untouched** |
| DTCM ping-pong + latest row for CM4 | 8 AXI | 8 DTCM + 8 AXI | — | DTCM → FMC via AHBS | CM4 loses its history; little gain |
| Cached AXI ping-pong | 8 AXI | 8 cached | 32 KB clean per block | needs cache maintenance | coherency risk; rejected |

### Facts the design relies on, checked in the code
- **Per-sample DMA:** `HAL_GPIO_EXTI_Callback` (BUSY low) re-enables both SPI2 DMA streams and sets CSTART for every conversion. The RX stream is `DMA_NORMAL`, word-aligned, `SPI_DATASIZE_18BIT` (`CM7/application/source/ADC.c`, `CM7/Core/Src/spi.c`).
- **Regulation and filters** run from `ADC_DMA_RX_Complete_Callback` → `Regulator_OnAdcSample()`.
- **Readers of `ADC_buff` / `buff_index`:**
  - CM4: `read_ADC`, `ADC_mean_counts`, `ADC_ring_ms`, `copy_ADC_sample` (`CM4/application/source/ADC.c`);
  - CM7: `read_ADC_raw_count`, `copy_ADC_sample`, and the filter read-back.
- **SDRAM:** initialised by CM4 (`MX_FMC_Init`) before CM7 is released (`shared_data_is_ready()`). 16-bit bus at SDCLK = 240 MHz / 2 = **120 MHz**.
- **AXI SRAM split:** CM7 0x2400_0000 (32 KB), CM4 0x2400_8000 (480 KB, about 97 KB free above `.bss`).
- **Caches:** off on both cores (`ENABLE_DCACHE 0`). `HAL_MDMA_MODULE_ENABLED` is set on CM7; MDMA is unused today.

### Problems found that this spec fixes
1. **The default memory map treats 0xC0000000 as Device memory** on both cores, so unaligned accesses fault. CM7's `MPU_Config()` is commented out.
2. **Both linker scripts place `.sdram` from 0xC0000000 on their own** (CM4 already has `sdram_time_register` there), so the two cores' objects would overlap.
3. **`ADC_data.h` defines `ADC_buff` and `buff_index` as `static` in a header shared by both cores,** so each file that includes it gets a private copy.
4. **The SDRAM refresh count assumes a 90 MHz SDCLK** (`fmc.c:100`), but the clock is 120 MHz. It refreshes about 37% more often than needed.

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | Every ADC reading is stored, decoded as int32 × 8 channels, in an SDRAM ring of 768 blocks × 250 readings (4.0 s at 48 kHz). |
| R2 | Each block carries a header: magic, block sequence, absolute first-sample number, timestamp, sample rate, ADC configuration count, flags, overrun count. Absolute sample = sequence × 250 + offset. |
| R3 | Regulation is never disturbed. Nothing in the per-sample path waits. The measured per-sample cost must not exceed today's (286 mean / 578 worst cycles for the publish section). |
| R4 | CM7 never waits for CM4 or for MDMA. A half that's full while the previous copy is still running is dropped and counted. |
| R5 | CM4's live readers (`REGS.ADC`, software interlocks, calibration) keep per-sample latency, reading the ping-pong. |
| R6 | A shared control area publishes the write position, counters and state, and accepts commands (freeze, re-arm). Fields for the future capture engine and stream read slot are reserved, with a version number. |
| R7 | **Freeze:** on request, CM7 stops starting block copies at the next block boundary, and resumes on re-arm. SPI DMA, the ping-pong and regulation continue. |
| R8 | One definition of every shared buffer and address, in a Common header for both cores, with static asserts. The SDRAM and shared-AXI layout is fixed and checked by both linker scripts. |
| R9 | SDRAM is Normal, non-cacheable memory in the MPU on both cores. The refresh count comes from the real SDCLK. |
| R10 | Short comments on each new block and on each member of new types (house rule). |

## 3. Design

### 3.1 Memory map
| Region | Address | Size | Content |
|---|---|---|---|
| AXI SRAM, CM7 `.ram_data` | 0x2400_0000… | 32 B | `ADC_reading[8]`, the DMA1 target (unchanged) |
| **AXI SRAM, new shared region `AXI_SHARED`** | **0x2407_C000** | 16 KB | `adc_pingpong[2][250][8]` (16 000 B), then `adc_store_ctrl` (< 256 B) |
| AXI SRAM, CM4 `RAM` | 0x2400_8000 | 480 → **464 KB** | shrunk by 16 KB to make room |
| SDRAM | 0xC000_0000 | 1 MB | CM4 general `.sdram` |
| SDRAM | 0xC010_0000 | 1 MB | CM7 general `.sdram` (each core has its own half: both used to start at 0xC000_0000) |
| SDRAM | **0xC020_0000** | **6 MB** | ADC ring: 768 slots × 8 KB |

- **Fixed addresses:** the addresses are constants in `Common/header/adc_store.h`. Both linker scripts declare `AXI_SHARED` (NOLOAD section `.adc_store`) at 0x2407_C000, and `ASSERT` that `RAM` / `.sdram` end before the shared regions.
- **Slot layout:** each slot is 8 192 B = 64 B header + 8 000 B data + 128 B padding, aligned for MDMA bursts; the slot address is a shift.

### 3.2 Per-sample path (CM7, DMA1 TC interrupt)
1. Load the 8 words from `ADC_reading[]`, decode them (sign extension via `m_sign_bit`) into locals, and store the row at `adc_pingpong[pos]`.
2. Step the feedback filters from the locals (no read-back), then regulation, unchanged.
3. DMB, then publish `live_count` (u32 absolute sample counter) and `live_pos` (0..499) in the control area. This replaces `buff_index`.
4. If the row was the last of a half, start the block copy (3.3), **at the very end of the interrupt, after `Regulator_OnAdcSample()`**, so the loop is never delayed by it and the publish-site profile stays comparable.

### 3.3 Block copy (CM7)
- **Start:** if MDMA is idle, start a software-triggered MDMA block transfer: 8 000 B, half → `slot[write_slot].data`, low MDMA priority. If it's busy, drop the block (`blocks_dropped++`, `OVERRUN` flag on the next header) and don't wait.
- **MDMA-complete interrupt** (priority below the ADC interrupt):
  1. Write the slot header.
  2. DMB.
  3. Advance `write_slot` (mod 768) and `blocks_written`.
  4. Release `HSEM_ID_ADC_BLOCK`.
- **Errors:** MDMA errors are counted (`mdma_errors`) and that block is dropped.
- **Timestamp:** CM7 `DWT->CYCCNT`, extended to 64 bits in the MDMA interrupt. It runs every 5.2 ms, against the counter's 8.9 s wrap.

### 3.4 Slot header (64 B)
| Field | Type | Meaning |
|---|---|---|
| magic | u32 | `'ADCB'` |
| version | u16 | layout version, 1 |
| flags | u16 | bit 0 OVERRUN before this block, bit 1 CONFIG changed in this block, bits 2–3 reserved for TRIGGER / INTERLOCK |
| sequence | u32 | block number since boot |
| readings | u16 | 250 |
| channels | u16 | 8 |
| first_sample | u64 | sequence × 250 |
| timestamp | u64 | CM7 cycles at the block's last reading |
| rate_hz | f32 | `SHARED.adc_frequency` |
| config_count | u32 | `ADC_CONFIG_COUNT`, so readers pick the right ranges for volts |
| overrun_total | u32 | blocks dropped since boot |
| reserved | u8[20] | 0 |

The data follows: 250 × 8 int32, channel-interleaved.

### 3.5 Control area (`adc_store_ctrl`, in `AXI_SHARED`)
| Field | Written by | Meaning |
|---|---|---|
| magic, version | CM7 at init | layout check for CM4 |
| live_count, live_pos | CM7 per sample | newest complete reading |
| write_slot, blocks_written | CM7 per block | next slot to fill; total completed |
| blocks_dropped, mdma_errors | CM7 | blocks lost because a copy was still running or failed; frozen blocks are not counted (they show as a sequence gap) |
| state | CM7 | RUNNING / FROZEN (ARMED / TRIGGERED reserved for the capture engine) |
| command | CM4 | NONE / FREEZE / REARM; CM7 clears it when done |
| mode, trig_channel, trig_level, trig_edge, pre_blocks, post_blocks, trig_sample | reserved | for the capture engine (later spec) |
| stream_read_slot | CM4, reserved | for the stream consumer (later spec) |

**Publishing rule:** data first, DMB, then the index; readers trust only fully published indices.

### 3.6 Freeze plumbing (R7)
- **FREEZE:** CM7 finishes the copy in flight, then stops starting new ones and sets `state = FROZEN`. The ring keeps the 4.0 s before it.
- **REARM:** CM7 resumes at the next block boundary. The sequence keeps counting, so the gap shows in the headers.
- **The ping-pong, live readers and regulation are unaffected throughout.**

### 3.7 CM4 changes (live readers only; no consumer or streamer here)
- **Live readers moved to the ping-pong** as a 500-row ring indexed by `live_pos`: `read_ADC`, `ADC_mean_counts`, `ADC_ring_ms`. `ADC_ring_ms` drops to about 10.4 ms.
- **Calibration:** `CAL_WINDOWS` is doubled, keeping the samples per measurement equal to today's (1000-row ring).
- **`ADC_AVERAGE_SAMPLES` limit** in `value_check.c` becomes ≤ 500.
- **`copy_ADC_sample`** (copies 8 bytes instead of 32): fix it, or remove it if nothing live uses it.
- **A console command `ADC:STORE`** prints the control area, checks the newest *n* slot headers for continuity, and compares the newest slot's last reading with the ping-pong.

### 3.8 MPU and SDRAM settings
- **MPU on both cores:** one region for 0xC000_0000, 8 MB: Normal, non-cacheable, shareable, execute-never, with the default map as background. CM7's commented `MPU_Config()` is replaced; CM4 gets the same, early in `main()`.
- **`REFRESH_COUNT`:** from the real SDCLK (120 MHz), with the RM0399 formula.
- **`adc_store.h`** notes that the ping-pong and control area must stay non-cacheable if the D-cache is ever enabled.

## 4. Targets
Each target builds cleanly: CM7 first, then CM4, no new warnings.

- [x] **S0 – Spec in the repo** (2026-12-02).
- [x] **S1 – Memory foundation** (rig 2026-12-03):
  - the MPU SDRAM region on both cores;
  - linker changes: `AXI_SHARED` at 0x2407_C000, CM4 `RAM` 464 KB, `SDRAM` 2 MB, ASSERTs;
  - `Common/header/adc_store.h` with the layout, constants and static asserts;
  - the refresh count from the real clock.
  - *Accept:* a CM4 console test writes and verifies a pattern over the 6 MB ring area, including an unaligned `memcpy`, with no fault. `sdram_time_register` and CM4 RAM use still fine (map check).
  - *Progress 2026-12-02:* implemented on branch `adc/sdram-storage`.
    - **New files:** `Common/header/adc_store.h` (layout, constants, static asserts, every member commented) and `Common/Src/adc_store.c` (`ADC_STORE` in `.adc_store`), built by both cores.
    - **Linker:** `AXI_SHARED` added at 0x2407_C000 on both cores, and CM4 `RAM` is now 464 KB. General `SDRAM` is split per core (CM4 0xC000_0000, CM7 0xC010_0000, 1 MB each), with ASSERTs in both scripts.
    - **Overlap removed:** the two cores' `.sdram` used to overlap at 0xC000_0000 through unused `sdram_data[1000]` arrays in both `main.c` files; those arrays are removed.
    - **MPU:** CM7 keeps CubeMX's background region and adds region 1 for SDRAM; CM4 gets an SDRAM region before `MX_FMC_Init`.
    - **Refresh count:** computed from HCLK (917 at 120 MHz SDCLK).
    - **Test command:** `SDRAM:TEST` in the new `CM4/application/source/adc_store_cli.c`.
    - **Build:** both cores build with no new warnings. The map shows `ADC_STORE` at 0x2407_C000 on both, the CM4 stack ending at 0x2407_C000, and the embedded CM7 image matches.
    - **Not yet on the rig:** the board was disconnected.
- [ ] **S2 – Ping-pong replaces `ADC_buff`:**
  - the decode into the AXI ping-pong, filters fed from registers, `live_count` / `live_pos`;
  - CM7 and CM4 readers moved, calibration windows doubled, the averaging limit updated;
  - `ADC_buff` / `buff_index` / the `static` header definitions removed.
  - *Accept:*
    - the ISR profile shows the per-sample cost at or below today's (286 mean / 578 worst cycles for the publish section);
    - `REGS.ADC` and the interlock readings unchanged on the rig;
    - ADC calibration (commands 10/11) still passes;
    - regulation behaves the same.
- [ ] **S3 – MDMA block copy to the SDRAM ring:**
  - the MDMA channel, the half-boundary kick, the MDMA-complete interrupt, slot headers, the control area, overrun and error handling, the HSEM release, `ADC:STORE`.
  - *Accept:*
    - `blocks_written` rises at `adc_frequency` / 250 (192 per second);
    - 768 consecutive headers are continuous;
    - the newest slot matches the ping-pong;
    - a measured MDMA copy time well inside 5.2 ms;
    - a forced overrun is counted and flagged.
- [x] **S4 – Freeze / re-arm** (rig 2026-12-03):
  - commands through the control area, plus `ADC:STORE FREEZE` / `REARM`.
  - *Accept:* freeze stops copying at a block boundary while `live_count`, `REGS.ADC` and regulation keep running; the frozen ring holds 4.0 s; re-arm resumes, and the sequence shows the gap.
- *Progress 2026-12-02 (S2–S4, not yet on the rig):*
  - **S2:**
    - The CM7 interrupt decodes into locals, stores the row in `ADC_STORE.pingpong`, feeds the filters from the locals, and publishes `live_pos` / `live_count`.
    - `read_ADC_raw_count` reads the newest row.
    - `ADC_buff`, `buff_index`, `Common/header/ADC_data.h`, `ADC_BUFFER_LENGTH`, `ADC_TOTAL_SAMPLE_LENGTH` and both `copy_ADC_sample` are removed. The dead logger's call is replaced by a note.
    - CM4: `read_ADC`, `ADC_mean_counts` and `ADC_ring_ms` read the 500-row ring with a clamped `live_pos`. `CAL_WINDOWS` goes from 8 to 16, and the `ADC_AVERAGE_SAMPLES` limit to 500.
    - CM4 clears the store at boot (`adc_store_clear()`, next to `shared_data_init()`).
    - `.adc_data` is now empty, so `.shared_data` sits at the start of D2 SRAM on both cores (same address, checked in both maps).
  - **S3 and S4** (`CM7/application/source/adc_store_cm7.c`):
    - MDMA channel 0: software request, single-beat words, IRQ priority 3.
    - The module's own busy flag, cleared last in the completion callback, because HAL marks MDMA ready before its callback.
    - Slot header, a DMB, write position, then the release of `HSEM_ID_ADC_BLOCK` (2).
    - Drop and count when busy, with an OVERRUN flag on the next header.
    - CONFIG flag from `SHARED.adc_config_count`.
    - A 64-bit DWT timestamp, extended at block ends; the module enables the DWT itself.
    - FREEZE / REARM applied at block boundaries.
  - **Console:** `ADC:STORE [FREEZE|REARM]` (status, header continuity over the written slots, newest slot vs ping-pong).
  - **`SDRAM:TEST`** now freezes a running store, tests, and re-arms, so it works at any time. It destroys the stored history; the headers read bad until the ring refills (about 4 s).
  - **Build:** both cores build with no new warnings. `MDMA_IRQHandler` resolves to the store's handler, and the embedded CM7 image matches.
  - **Rig checklist:**
    1. Normal boot with the MPU regions (QSPI ID, AD7606C OK).
    2. `SDRAM:TEST` passes.
    3. `ADC:STORE` shows about 192 blocks/s, 768 headers with 0 bad and 0 gaps, and "match".
    4. ISR profile against the 286/578 baseline; MDMA copy time.
    5. `REGS.ADC`, the interlock readings and calibration (10/11) unchanged.
    6. `ADC:STORE FREEZE`, then `REARM`: blocks stop and resume, and one gap appears.
- [x] **S5 – Rig record** (2026-12-03, results above): measured per-sample cost, MDMA copy time, and a 1-hour run with zero drops, recorded in this spec.

## 5. Later (separate specs, using what this one prepares)
- **Capture engine:** M7 trigger evaluation per sample; the interlock input on an M7 timer capture or EXTI for an exact trip sample; scope and post-mortem modes ("interlock always wins"); post-trigger countdown into FREEZE; post-mortem locked until acknowledged.
- **CM4 block consumer:** the HSEM interrupt → a task notification; `stream_read_slot`; reading frozen captures.
- **Streamer:** [udp_streaming.md](../udp_streaming/udp_streaming.md), adapted to read SDRAM blocks.
- **Post-mortem persistence:** copy a frozen capture to QSPI flash.
- **Optional:** pack 18-bit samples into 3 bytes for streaming.

## Scripts

The scripts used for this spec are in this folder. They use the rig addresses: board 10.1.22.208, host 10.1.22.101, USB console `/dev/serial/by-id/usb-STMicroelectronics_SCE2-bCC_235689BC5566-if00`.

- `read_prof.py CM7.elf`: reads the `g_prof_*` ISR statistics from CM7 over SWD (ST-Link, AP 0, hot plug). Needs a build with `ENABLE_ISR_PROFILING` 1.
- `con.py [-t SECONDS] [LINE ...]`: USB console client. Sends each line one character at a time and logs the exchange to `$TMPDIR/sce_console.log`.
- `quiet.sh`: stops the 1 s info page of the USB console (uses `con.py`).
