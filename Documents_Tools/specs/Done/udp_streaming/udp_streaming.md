# Spec: continuous data streaming over UDP (datastream library)

**Status:** Done 2026-12-27 (merged 2026-12-23). No test remains. S7, the DSHub receiver, is work for the DSHub repository. First version approved 2026-12-02 (S0). Revised 2026-12-20 for the SDRAM ADC store; the user approved decisions D0–D13 and the plan on 2026-12-20.

**Script move (2026-12-23, at the merge):** `t4_match.py` (ST4) and `fs2_flood.sh` (ST5) moved to `Documents_Tools/test_scripts/`. Run them from a spec folder; they write into `logs/` of the current folder. The logs in this folder were made with the old copies.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass, and write the date and the commit next to it. Each finding has a test before the change and the same test after the change; record both results here. Logs go into `logs/` of this folder.

## 1. Context
- **Today nothing streams.** The datastream library (submodule `CM4/Middlewares/Third_Party/datastream`, v0.3.6.0, commit 3a3ec7f) and DSHub use only request and response: one 8-byte frame in, one 8-byte frame out.
- **Polling is too slow for waveforms.** DSHub reads a register at most every 50 ms, and CM4 updates `REGS.ADC[]` at 100 Hz from a 48 kS/s source.
- **Goal:** an optional streaming feature in the library. The application registers **block sources**, for example the 8-channel ADC at 48 kS/s. A host subscribes on a **separate UDP port** and receives continuous, sequenced blocks of samples. The sources describe themselves, so a host can find them, select channels, and change or stop a subscription. New sources need no change of the protocol.

### 1.1 Facts found in the code (2026-12-20, master 4e86d04)
| # | Fact | Where |
|---|---|---|
| F1 | The CM7 ring `ADC_buff` of the first version is removed. CM7 stores each reading in an SDRAM ring of 768 slots × 250 readings (4.0 s at 48 kHz). Each slot has a 64 B header: sequence, `first_sample` (= sequence × 250), timestamp, `rate_hz`, `config_count`, `overrun_total`. | `Common/header/adc_store.h:10-12, 41-47, 68-82` |
| F2 | The slot at `ctrl.write_slot` can be in a copy. The readable history is the 767 slots before it. | `adc_store.h:17-18` |
| F3 | CM7 releases HSEM 2 (`HSEM_ID_ADC_BLOCK`) after each block, every 5.2 ms. No CM4 code uses this signal, and CM4 has no HSEM interrupt. | `CM7/application/source/adc_store_cm7.c:150-153` |
| F4 | The control area has the reserved field `stream_read_slot`, written by CM4. FREEZE stops the block copies; the gap shows in the sequence. | `adc_store.h:132`, `adc_sdram_storage.md` 3.6 |
| F5 | Target S3 of the first version is done on master: a failed network buffer request is a counter (`ulNetworkBufferFailures`), not an assert. The 96 KB pool `ucNetworkPackets` is not linked (`niSTATIC_PACKET_POOL 0`). | `CM4/application/header/FreeRTOSIPConfig.h:330-335, 344-350` |
| F6 | 64 network buffers, BufferAllocation_2 (each buffer of 1536 B comes from the heap when the stack needs it), zero copy RX and TX, MTU 1500, at most 16 received packets on one UDP socket. | `FreeRTOSIPConfig.h:103-104, 327-342, 387` |
| F7 | Free heap: 150 544 B at boot, 120 824 B at the minimum under REGRESSION N5. | `Documents_Tools/heap_diagram/heap_section.py:42-43` |
| F8 | Priorities: IP task 11 (`configMAX_PRIORITIES - 2`), Supervisor 7, `[DS] TCP` and `[DS] UDP` 6, TCP CLI 5. | `FreeRTOSIPConfig.h:135`, `CM4/application/header/ds_app_config.h:33-34`, `Common/header/application_config.h:231, 365` |
| F9 | The library has an ESP32 (lwIP) version of each socket call. The datastream tasks start in the network-up hook. | `src/dsUDP.c:14, 291-317`; `CM4/application/source/TCPIP.c:207-208` |
| F10 | Volts = (counts × volts_per_lsb − `ADC_OFFSET`) × `ADC_GAIN`. Thus scale = volts_per_lsb × `ADC_GAIN` and offset = −`ADC_OFFSET` × `ADC_GAIN`. | `CM4/application/source/ADC.c:91-117` |
| F11 | Ports in use: 2007 UDP CLI (optional), 2008 TCP CLI, 2009 TCP datastream, 2011 UDP datastream and TCP log dump, 2013 library CLI (off), 2020 debug log, 2025 firmware update. Port 2012 is free. | `application_config.h:237-342`, `ds_app_config.h:46-47` |
| F12 | Raw data rate: 8 ch × int32 × 48 kHz = 1.536 MB/s ≈ 12.3 Mbit/s. The Ethernet is RMII, 100 Mbit/s full duplex. | `adc_store.h`, `SHARED.adc_frequency` |

**Risk from adc_sdram_storage:** a CM4 read of SDRAM during a block copy made the copy 197–281 µs long (normal 60 µs). The stream task reads 8 KB for each block. Tests T5 and T10 measure the copy time with the stream on.

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | Streaming is a library feature, compiled only with `DS_STREAM_ENABLE` (default 0). It runs in its own task (`dsStreamTaskCreate()`) on its own UDP port (`DS_STREAM_PORT`, default 2012), separate from the request/response link. |
| R2 | The application registers **block sources** at start. Each has an id, a name, a sample type, a channel count, a nominal rate, and for each channel a name, a unit, a scale and an offset. Engineering value = raw × scale + offset. |
| R3 | The library gets the data from the source through a **read callback** (pull) and keeps no copy of the data. The source keeps its frames in its own store (the SCE ADC: the SDRAM ring). |
| R4 | A host finds the sources (DESCRIBE), subscribes to one source with a channel mask, a decimation factor and a decimation mode, renews a **lease**, and unsubscribes, all on the stream port. A new SUBSCRIBE starts a new stream. Data goes unicast to the address of the subscriber. |
| R5 | A lease that is not renewed (default 2 s) stops the stream. One subscriber at a time (D5); the board refuses another host with status FULL. The address of the subscriber (IP and port) identifies it; there is no stream id (D11). |
| R6 | Each data packet has a packet sequence number and the absolute sample index of its first frame. A host finds each loss and gap, and calculates the time axis from the index and the rate. |
| R7 | A datagram has at most 1472 bytes of UDP payload, so there is no IP fragmentation on a 1500-byte MTU. |
| R8 | The stream does not disturb the board. The stream task runs below the request/response tasks. It sends only when at least `DS_STREAM_TX_RESERVE` network buffers are free; else it drops the packet and counts it. The request/response link stays responsive. |
| R9 | The wire format and the descriptors have version numbers. Older hosts ignore unknown fields and sources. A change of a descriptor (for example an ADC range change) shows in the data packets. |
| R10 | It works on both library platforms (FreeRTOS-Plus-TCP and ESP32 lwIP), with the `#if DS_PLATFORM == ESP32` socket wrappers of `src/dsUDP.c`. |
| R11 | SCE firmware: the AD7606C ADC (8 channels, raw signed counts) is source 1, at the full ADC rate, read from the SDRAM ring. The regulation values are source 2, after the spec regulation_store is merged. |
| R12 | CM4 reads the ADC store only through `adc_store.h`. This spec does not change `adc_store.h`, the CM7 store code or the regulation store layout. |

## 3. Decisions (user, 2026-12-20)
| ID | Topic | Decision | Options not chosen |
|---|---|---|---|
| D0 | Spec | Revise this spec; one spec for streaming. | A new spec, and close this one. |
| D1 | Transport | **UDP on its own port 2012.** The board keeps no copy for retransmission; the host sees each loss. A slow host cannot stop the board. | A TCP stream (a slow or lost client stops the stream and holds network buffers, see dump_cable_stall; TCP buffers from the heap). Both UDP and TCP. |
| D2 | Data path | **The stream task reads complete blocks directly from the SDRAM ring**, by `first_sample`, through the read callback of the source (R3). No second ring. | A library ring of 256 KB with one more copy (first version). |
| D2b | Wake | **The CM4 HSEM 2 interrupt sends a task notification** for each block; a 10 ms timeout is the backup. The interrupt is set in code, not in the `.ioc`. | A poll of `blocks_written` every 2 ms. |
| D3 | Sources | **Source 1: ADC raw I32 counts**, 8 ch, 48 kHz, with scale and offset in each channel descriptor; the host calculates volts. **Source 2: regulation values**, a target after regulation_store is merged. | Also an F32 source in volts. ADC only. |
| D3b | Decimation | **Two modes, selected by the subscription:** every Nth reading (PICK) or the mean of N readings (MEAN). | PICK only. MEAN only. |
| D3c | Sample size | **I32 on the wire**, 4 bytes for each sample, as in the ring. | 18-bit samples packed in 3 bytes. |
| D4 | Packet format | **Protocol v1 of section 5**, plus the state of each source (RUNNING or FROZEN) in the STATUS reply. Library version 0.4.0.0. | v1 with no change. |
| D5 | Subscribers | **1.** A second host gets status FULL. | 2; 4. |
| D6 | Protection | **Priority 5** (below `[DS] TCP` and `[DS] UDP` at 6) **and a reserve of 16 free network buffers** before each send. At most one block of packets in each loop of the task (as built: one read of at most 256 frames of 8 channels, D11 A5). | Priority 5 with no reserve. Priority 7–9 (first version). |
| D7 | DSHub | **A separate spec for the DSHub repository.** This spec gives the protocol document and a Python client, and plans the DSHub part (section 7). | A target of this spec. |
| D8 | Stream client | **In the library as `tools/test_stream.py`.** `Documents_Tools/scripts/ds_stream.py` is a small wrapper that calls it from the submodule; the code is not copied. | Only in `Documents_Tools/scripts/`. |
| D9 | Regression | **Add a list "Stream" (ST1–ST4) to `REGRESSION.md`** in S5. | No new list. |
| D10 | Mixed records | **A sample type for each channel** (I32, U32, F32), in the channel descriptor. Each sample is 4 bytes, so the packing does not change. One source carries a full regulation record. | Two sources (F32 values; U32 sample number and flags), joined by index on the host. All channels as F32 (the sample number is not exact above 2^24). |
| D11 | Simplification of the library (user, 2026-12-20, after S1) | **A1** no library ring (the source keeps its own store); **A2** packed structs for the wire messages; **A3** exactly one subscription (no `DS_STREAM_MAX_SUBSCRIBERS`); **A4** no code for a source that breaks its contract; **A5** one read for each loop (`DS_STREAM_WORK_BYTES` 8 KB = 256 frames of 8 channels); **A6** `dsStreamSetState()` in place of a state callback; **B1** each SUBSCRIBE starts a new stream (sequence 0, newest frame); **B2** no stream id (RENEW and UNSUBSCRIBE have no body; new status NOT_SUBSCRIBED). MEAN stays. | Keep the first S1 code (1 078 lines). B3: PICK only. |
| D12 | Sources on the one-store layout (user, 2026-12-22) | **One source with 16 channels: one frame = one 64 B row** of the store. Channels 0–7 ADC0–ADC7 (I32 counts, scale and offset to volts); 8–14 VIN, VOUT, VOUT_REF, P, I, FF, DUTY (F32); 15 FLAGS (U32, `ROW_FLAG_*`, setpoint source in bits 8–11). The host selects channels with the mask; ADC and loop values come at the same index. This replaces source 2 (R11). | Two sources (ADC, LOOP): the host could stream only one at a time (D5). |
| D13 | CPU load (user, 2026-12-22) | **Reduce the CPU in S2b:** the ADC source copies whole rows with one `memcpy` for each block; a library fast path for PICK 1 with all channels selected copies frames in blocks; `dsStream.c` (`DS_STREAM_OPTIMIZE_O2`) and `adc_stream.c` build with `-O2` (`#pragma GCC optimize`, no `.cproject` change). | Measure first, decide later. |
| D14 | Stream priority (user, 2026-12-22, finding F-S2) | **`DS_STREAM_TASK_PRIORITY` 1**, below the ANA board task (2). It replaces the priority 5 of D6. The 2.5 s store gives the slack; frames lost under load are counted (`gap_frames`). | Priority 5 and record only. |
| D15 | Data path under load (user, 2026-12-22, finding F-S4) | **The stream reads only the newest complete block from the AXI ping-pong, never the SDRAM ring.** A late stream continues at the newest block; the rows between are `gap_frames`. The binary search over the SDRAM headers is removed. | No SDRAM while the loop is on; accept and record only. |
| D16 | Live ring (user, 2026-12-23, after T17) | **The ping-pong becomes a "live ring" of `ADC_STORE_LIVE_BLOCKS` = 8 blocks (128 KB, about 41.7 ms).** (a) `AXI_SHARED` moves to 0x2405F000, 132 KB: `SHARED` 4 KB, then the store at 0x24060000; `AXI_FREE` 472 → 376 KB. (b) The stream continues during a store freeze. (c) The other CM4 readers (`REGS.ADC`, calibration, `ADC_AVERAGE_SAMPLES` limit) keep a 500-row window. Names: `live[]`, `m_block`; no "half". The stream reads sample s at `live[(s / 250) % 8].row[s % 250]`, from L − 1749 to L − 1, and checks L again after the copy. Needs the orchestrator's agreement (store files outside the brief). | (a) `SHARED` stays and the store goes below it; (b) stop during a freeze; (c) the readers use 2 000 rows. Fix (a) of T17: a CM4 ring with a copy in the HSEM interrupt. |

## 4. Library design

### 4.1 Files and configuration
- **New files:** `src/dsStream.c` and `include/dsStream.h`, compiled to nothing when `DS_STREAM_ENABLE` is 0.
- **Defaults** in `ds_default_config.h`. The application can change each one in its `ds_app_config.h`:
  - `DS_STREAM_ENABLE` (0), `DS_STREAM_PORT` (2012);
  - `DS_STREAM_TASK_PRIORITY` (`tskIDLE_PRIORITY + 5`), `DS_STREAM_TASK_STACK_SIZE` (256 words, set from the measurement in S4), `DS_STREAM_TASK_NAME` (`"[DS] Stream"`);
  - `DS_STREAM_MAX_SOURCES` (4);
  - `DS_STREAM_LEASE_MS` (2000), `DS_STREAM_FLUSH_MS` (10): the longest time that a partial packet waits;
  - `DS_STREAM_TX_RESERVE` (16): the free network buffers that must stay for the other sockets. FreeRTOS-Plus-TCP only (`uxGetNumberOfFreeNetworkBuffers()`); on ESP32 the check is not compiled;
  - `DS_STREAM_WORK_BYTES` (8192): the static buffer of one read, and thus the most frames in one loop (256 frames of 8 channels).
- **Task creation:** the application calls `dsStreamTaskCreate()` after `dsUDPTaskCreate()` (`CM4/application/source/TCPIP.c:208`).

### 4.2 Source API (`include/dsStream.h`)
```c
typedef enum { DS_ST_I32 = 2, DS_ST_F32 = 3, DS_ST_U32 = 4 } ds_sample_type_t;  /* all 4 bytes (D3c, D10) */
typedef enum { DS_SRC_RUNNING = 0, DS_SRC_FROZEN = 1, DS_SRC_STOPPED = 2 } ds_source_state_t;

typedef struct { const char *name, *unit; ds_sample_type_t type; float scale, offset; } ds_stream_channel_t;

typedef struct {
    uint8_t id; const char *name; uint8_t channels; float rate_hz; ds_stream_channel_t *channel;
    /* Copy at most max_frames frames from index, or from the oldest frame kept after it;
     * *first = index of the first copied frame (never lower than index). Never block. */
    uint32_t (*read)(void *ctx, uint64_t index, void *dst, uint32_t max_frames, uint64_t *first);
    uint64_t (*newest)(void *ctx);           /* index after the newest complete frame */
    void *ctx;
} ds_stream_source_t;

int  dsStreamRegisterSource(ds_stream_source_t *src);  /* before the task starts; returns a handle */
void dsStreamDataReady(void);                          /* task context: wake the stream task */
void dsStreamDataReadyFromISR(BaseType_t *woken);      /* interrupt context */
bool dsStreamIsActive(int handle);                     /* a subscriber? the source can idle */
void dsStreamDescriptorChanged(int handle);            /* scale, offset or rate changed */
void dsStreamSetState(int handle, ds_source_state_t state);
const ds_stream_counters_t *dsStreamGetCounters(int handle);
```
- **Frames:** one frame is one sample of each channel, interleaved. Each sample is 4 bytes; its type comes from the channel descriptor (D10).
- **MEAN mode:** an I32 or F32 channel gives the F32 mean of N samples. A U32 channel (for example flags or a sample number) gives the last sample of the N.
- **Gaps:** when `*first` is higher than the requested index, the frames between are lost (store overrun, FROZEN, or a slow reader). The library writes them in `gap_frames` of the next packet, and starts a new packet and a new decimation group.

### 4.3 Stream task
1. Wait for a notification (`dsStreamDataReady`), or for `DS_STREAM_FLUSH_MS`. When frames waited after the last loop, wait 1 tick only.
2. Read and answer all control datagrams in the socket (section 5.2).
3. Check the lease. Read the source once (at most `DS_STREAM_WORK_BYTES`), apply the channel mask and the decimation, and fill data packets (section 5.3).
- **When a packet is sent:** when it is full, or when its oldest frame is `DS_STREAM_FLUSH_MS` old.
- **Send:** copy mode (`FreeRTOS_sendto` with a send timeout of 0) on FreeRTOS-Plus-TCP; `sendto` with `MSG_DONTWAIT` on ESP32. The task never blocks in a socket call.
- **Reserve (D6):** if fewer than `DS_STREAM_TX_RESERVE` network buffers are free, or the send fails, the library drops the packet and increments `packets_dropped_tx`. The `sequence` of the next packet still increments, so the host sees the loss.

### 4.4 Data rate (SCE ADC: 48 kS/s × 8 ch × I32, 1 subscriber)
| Item | Value (calculated) |
|---|---|
| Payload after the 36-byte data header | 1436 B → 44 frames of 32 B |
| Packets each second, 8 channels | ≈ 1091 |
| Wire rate with the headers | ≈ 13 Mbit/s (13 % of 100 Mbit/s) |
| 4 channels | 89 frames for each packet, ≈ 540 packets/s |
| Decimation 10 | ≈ 109 packets/s |
| Network buffers in flight | about 6 for each block (≈ 9 KB of heap), to measure in S4 |

- **CM4 cost:** each packet is one network buffer from the heap and one message to the IP task. S4 measures the load at about 1100 packets/s.
- **Host:** use `SO_RCVBUF` ≥ 4 MB on the PC; the test client sets it.

## 5. Protocol (stream port, little-endian, all datagrams)

### 5.1 Common header (8 bytes)
| Field | Type | Meaning |
|---|---|---|
| magic | u32 | `'DSST'` |
| version | u8 | protocol version, 1 |
| kind | u8 | message kind (below) |
| flags | u16 | for each kind |

### 5.2 Control messages (host → board; the board answers each one)
The byte layout of each message is in the library: `docs/stream-protocol.md`, and a packed struct for each message in `dsStream.h`. A reply has the kind of its request + 0x80.

| kind | Request body | Reply body |
|---|---|---|
| 1 DESCRIBE | `u8 source_id` (0 or none = list) | status, count; for each source `id, channels, descriptor_version, state, rate_hz, name`. One source: that, plus for each channel `name, unit, type, scale, offset` (32 channels = 1060 B, always one datagram). |
| 2 SUBSCRIBE | `u8 source_id, u8 mode (0 PICK, 1 MEAN), u16 decimation, u32 channel_mask, u16 lease_ms` | `status, lease_ms, channel_mask, decimation, max_frames`. Each SUBSCRIBE starts a new stream (D11 B1). |
| 3 RENEW | — | `status, lease_ms`. |
| 4 UNSUBSCRIBE | — | `status, lease_ms`. |
| 5 STATUS | — | `status, subscribed (0/1), source count`; for each source `state, frames_read, frames_gap, packets_sent, packets_dropped_tx` (D4). |

- **Subscriber identity:** the IP address and the port of the sender (D11 B2). Data goes to that address.
- **Status codes:** OK, BAD_SOURCE, BAD_MASK, FULL (another host subscribes), BAD_VERSION, NOT_SUBSCRIBED (RENEW or UNSUBSCRIBE from another address), BAD_DECIMATION, BAD_REQUEST.
- **No control ownership:** the stream only reads, so it needs no datastream Control. Subscriptions are open on the lab network (authentication is out of scope).

### 5.3 Data packet (board → host, kind 16, 36-byte header)
| Field | Type | Meaning |
|---|---|---|
| header | 8 B | common header; `flags` bit 0 = descriptor changed since the last packet, bit 1 = source FROZEN |
| source_id | u8 | |
| descriptor_version | u8 | increments at `dsStreamDescriptorChanged` |
| reserved | u16 | 0 |
| channel_mask | u32 | channels in the packet, in ascending order |
| decimation | u16 | bits 0–14 factor, bit 15 mode (1 = MEAN) |
| frame_count | u16 | frames in this packet |
| sequence | u32 | +1 for each packet sent *or dropped*; 0 at each SUBSCRIBE |
| first_index | u64 | source sample index of the first frame (before decimation) |
| gap_frames | u32 | frames lost just before this packet (store overrun, FROZEN, slow reader) |
| payload | | `frame_count` × selected channels × 4 bytes, interleaved |

- **Time:** t = first_index / rate_hz + k × decimation / rate_hz.
- **Loss:** a jump in `sequence` is a loss on the network or a drop at the reserve; `gap_frames` > 0 is a loss on the board.

## 6. SCE firmware integration
- **ADC source** (new `CM4/application/source/adc_stream.c/.h`; it reads only `adc_store.h`, R12):
  - *As built (D12, D15):* one source of 16 channels; one frame is one 64 B row of the one-store layout.
  - `read`: only the newest complete block, from the AXI ping-pong half that CM7 does not fill (never the SDRAM ring, D15). The half is used while the store is RUNNING, its header has the block magic, and the newest published sample is in the next block up to its row 248; the check is made before and after the copy. A late task continues at this block; the rows between are `gap_frames`. While FROZEN no rows come; after REARM there is one gap.
  - `newest`: `first_sample + 250` of that half.
  - Descriptor and state: checked at each read and in `newest()` (also before DESCRIBE); `dsStreamSetState()` from `ctrl.state`.
  - Wake: `HSEM2_IRQHandler` with direct register access (the HAL handler turns the interrupt off after each event).
- **Wake (D2b):** the CM4 HSEM 2 interrupt (`HSEM2_IRQn`), set in `adc_stream.c` by direct register access, calls `dsStreamDataReadyFromISR` while a host subscribes. The task timeout is the backup.
- **ADC descriptor:** 8 channels, each `DS_ST_I32` raw signed 18-bit counts, rate from `SHARED.adc_frequency`. For each channel scale = `ADC_volts_per_lsb(ch) × ADC_GAIN[ch]` and offset = −`ADC_OFFSET[ch]` × `ADC_GAIN[ch]` (F10). `dsStreamDescriptorChanged()` when `SHARED.adc_config_count` changes, or after a calibration or a parameter Load.
- **Regulation source (S6):** after regulation_store is merged, through the interface that it gives. Layout from the orchestrator (regulation_store approved 2026-12-20, RS1–RS8; final layout after its merge):
  - one 32-byte record for each loop iteration, 12 kHz at M = 4: vin, vout (filtered, V), setpoint, P, I, feedforward, duty (float32), the ADC sample number (u32), 8 flags;
  - the error is not stored (error = setpoint − vout, calculated by the reader);
  - a 1.5 MB ring at 0xC0080000 with its own fixed-size blocks (not tied to the ADC blocks), 4.03 s of history; records continue with a "loop off" flag while the loop is off.
  - regulation_store changes `adc_store.h`, `adc_store.c`, `adc_store_cm7.c`, `adc_store_cli.c`, CM7 `ADC.c`, `regulator.c` and the three linker scripts. This spec does not change them. `adc_stream.c` (S2) is rebased onto them after that merge.
- **Config:** `DS_STREAM_ENABLE 1`, `DS_STREAM_PORT 2012` in `CM4/application/header/ds_app_config.h`; `dsStreamTaskCreate()` in `TCPIP.c`.

## 7. DSHub receiver (plan only, D7; separate spec in `~/UserWorkspace/dev/dshub`)
- **Stream client** on its own UDP socket, not on the egui thread (DSHub rule): DESCRIBE, SUBSCRIBE, RENEW every lease / 3, one ring buffer for each channel by sample index, loss counters on the display.
- **Binding:** a stream-channel binding, so that `PlotSeries` / MiniPlot can show stream channels. The min/max thinning that exists handles the display.
- **Recording:** binary blocks plus descriptors; CSV export of a selected time window.
- **Profile:** the board gives the descriptors; the profile keeps only the display choices.
- **Input to that spec:** the protocol document of S5 and `tools/test_stream.py`.

## 8. Tests
Board 10.1.22.208, host 10.1.22.101. Shared tests from `Documents_Tools/test_scripts/`, run from this folder. "Confirms" = the result that shows the problem before the change. "Passes" = the result after the change.

| # | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `test_stream.py describe` to UDP 2012; register poll rate with `scripts/dsreg.py` | no reply; at most 20 readings/s of `REGS.ADC` | source 1 "ADC", 8 channels, `rate_hz` = `ADC_FREQUENCY` |
| T2 | 1 subscriber, 8 ch, full rate, 10 min | no stream | no jump in `sequence`; `gap_frames` 0; `first_index` continuous; frame rate = `ADC_FREQUENCY` ± 0.1 % |
| T3 | A second host subscribes while T2 runs (D5) | — | the second host gets FULL; the first stream continues with no gap |
| T4 | Data match: `ADC:STORE FREEZE`, read the slots over SWD, compare with the stream at the same index | — | equal bit for bit; the packets after the freeze have flag FROZEN |
| T5 | CM4 load: `task-stats` run time with no subscriber and with 1 subscriber; `ADC:STORE` copy time | — | values recorded; IDLE keeps at least 50 %; longest copy < 1 ms |
| T6 | Heap and network buffers: `sys-stats` before, during and after a 10-min stream | — | minimum free heap ≥ 32 KB; `ulNetworkBufferFailures` 0; all buffers come back |
| T7 | REGRESSION N1–N4 while the stream runs | — | N1–N4 limits; `tcptest.py pipe` and `single` rates within 10 % of the values with no stream |
| T8 | Stop RENEW | — | the stream stops within lease + 1 s; STATUS gives 0 subscribers |
| T9 | Force a buffer shortage: stream + `netstress.py`, then a test build with a larger reserve | — | the board continues; `packets_dropped_tx` counts; the request/response link answers; no assert |
| T10 | REGRESSION A3 and A5 while the stream runs | — | store 0 drops, 0 MDMA errors; regulation the same as on master |
| T11 | `ADC:STORE FREEZE`, then `REARM`, during a stream | — | `gap_frames` = the frames of the frozen time; the stream continues |
| T12 | Host unit test of `dsStream.c` (gcc on the PC, mock sockets): packing, PICK and MEAN (also a mixed I32/F32/U32 source), mask, sequence, gaps, lease, FULL | — | all pass |
| T13 | ESP32 compile check of the library with `DS_STREAM_ENABLE` 0 and 1 (memory note "ESP32 library build check") | — | no errors, no new warnings |
| T14 | REGRESSION Base B1–B6, N5 and N6 with the stream on | — | Base limits; heap values for the heap diagram |
| T15 | Regulation source (S6): values against the regulation store | — | equal at the same index |

**Blocked:** REGRESSION A6 cannot run, because the 5 V test source is not on ADC7 (user decision 2026-12-17). Open item.

## 9. Targets
Each target builds clean (CM7, then CM4, no new warnings).

- [x] **S0 – Spec in the repo** (2026-12-02).
- [x] **S0b – Spec revision** for the SDRAM store; decisions D0–D11 by the user (2026-12-20).
- [x] **S1 – Library core** (2026-12-20; submodule, local branch `ds/udp-streaming`, version 0.4.0.0; not committed):
  - `src/dsStream.c`, `include/dsStream.h`, `ds_default_config.h`, `CMakeLists.txt`, `CHANGELOG.md`, `README.md`, the example `ds_app_config_example.h`;
  - the source API, the optional ring, the control messages, the data packets, the lease, the reserve; both platforms;
  - `tools/test_stream.py` (DESCRIBE, SUBSCRIBE / RENEW, loss and rate report, `SO_RCVBUF`, record to a file).
  - *Accept:* T12, T13.
  - *Progress 2026-12-20* (submodule branch `ds/udp-streaming` from 3a3ec7f, not committed):
    - **New files:** `include/dsStream.h`, `src/dsStream.c` (core and task), `docs/stream-protocol.md` (the protocol of section 5; written in S1 because the header refers to it), `tools/test_stream.py`, `tests/host/` (unit test, mock headers, device simulator `sim_board.c`, Makefile).
    - **Changed:** `ds_default_config.h` (the options of 4.1), `CMakeLists.txt`, `CHANGELOG.md` (0.4.0.0), `README.md`, `USER_INTEGRATION_GUIDE.md` (section "Streaming (Optional)", with an example store), `examples/ds_app_config_example.h`.
    - **Simplification (D11, user 2026-12-20):** after the first version of S1 (1 078 lines, with a library ring and several subscribers), the user chose A1–A6, B1 and B2. All S1 tests ran again on the simplified code; the results below are from the simplified code.
    - **Send:** copy mode (`FreeRTOS_sendto` with a send timeout of 0) from the packet buffer. Zero copy gives no gain here, because the frames are packed in a static buffer first. S4 measures the CPU load.
    - **Catch-up:** when a read filled the buffer, the task waits only 1 tick, so it reads 256 frames each ms at most (5.3 × the ADC rate) and lower tasks still run. The machine task (priority 4) is below the stream task: S4 checks it (T5).
  - *Results 2026-12-20 (simplified code):*

    | Test | Before (3a3ec7f) | After |
    |---|---|---|
    | Size of `src/dsStream.c` | — | 788 lines (first version: 1 078) |
    | T12 host unit test (`make -C tests/host`), -O2 and ASan + UBSan | no stream code | 355 of 355 checks pass in both builds (`logs/s1_t12_host_test_2026-12-20.log`) |
    | CM4 compile of `dsStream.c` (arm-none-eabi-gcc 14.3, `-Wall -Wextra -Wpedantic`) | — | `DS_STREAM_ENABLE` 1: 0 warnings; -O0 4 972 B code (first version: 7 408 B), -O2 3 232 B; 11 824 B static RAM (first version: 5 696 B; +8 KB read buffer of A5). 0: 0 warnings, 0 B (`logs/s1_arm_compile_2026-12-20.log`) |
    | T13 ESP32 compile (ESP-IDF v5.5.2) | 0 warnings in datastream | stream off: 0 warnings; stream on: 0 warnings, `dsStream.c.obj` 4181 B code, 11828 B static RAM (`logs/s1_t13_esp32_2026-12-20.log`) |
    | Loopback: `test_stream.py` against `sim_board` on 127.0.0.1 | — | 8 × I32 at 48 kHz, 10 s: 10 909 packets, 479 996 frames, 0 lost, 0 gaps, 0 index errors; with CSV, 480 656 frames, all values correct; a second host gets FULL; MEAN 48 of channels 0 and 7: 3 004 frames, all means correct; lease 500 ms with no RENEW: no subscriber at 0.9 s (`logs/s1_loopback_2026-12-20.log`) |

    - **Static RAM:** the 8 KB read buffer (A5) is in the CM4 `.bss`. A device with less RAM can set `DS_STREAM_WORK_BYTES` lower; the task then catches up more slowly after a delay.
- [x] **S2 – SCE ADC source** (2026-12-20, not committed): `CM4/application/source/adc_stream.c/.h`, the HSEM 2 interrupt, the descriptor and its updates, `ds_app_config.h`, `TCPIP.c`.
  - *Accept:* T1, T2, T4, T11.
  - *Progress 2026-12-20* (code and build; not on the rig yet; not committed):
    - **`CM4/application/source/adc_stream.c`, `CM4/application/header/adc_stream.h`** (new):
      - `read`: a binary search over the headers of the 767 readable slots finds the block of the index (about 10 header reads). The slot cannot be calculated from the index, because the block sequence also counts dropped and frozen blocks. Then it copies from that block and the blocks that follow it while `first_sample` continues. A hole (dropped or frozen blocks) ends the read; the next read reports it as a gap. After each block copy it reads the header `sequence` again: a changed value means that CM7 wrote the slot during the copy (the reader was about 4 s late), and those frames are not used.
      - `newest`: `first_sample + 250` of the newest complete slot.
      - Descriptor: at each read, the scale (`ADC_volts_per_lsb(ch) × ADC_GAIN[ch]`), the offset (`−ADC_OFFSET[ch] × ADC_GAIN[ch]`) and the rate (`SHARED.adc_frequency`) are compared with the sent values. A change (range, calibration, parameter Load) calls `dsStreamDescriptorChanged()`, so no other CM4 file changes. The state comes from `ctrl.state` through `dsStreamSetState()`.
      - Wake: `HSEM2_IRQHandler` (direct register access; the HAL handler turns the interrupt off after each event). Priority `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY + 1` (6). It wakes the stream task only while a host subscribes.
    - **`ds_app_config.h`:** `DS_STREAM_ENABLE 1`, `DS_STREAM_PORT 2012`, `DS_STREAM_TASK_PRIORITY 5`. **`TCPIP.c`:** `adc_stream_init()` and `dsStreamTaskCreate()` after `dsUDPTaskCreate()`.
    - **Build tree:** the worktree had no `Release_Combined` makefiles (they are generated and not in git). They were copied from the main checkout with the paths changed, and the two new files were added to `subdir.mk` and `objects.list`. CubeIDE adds them by itself at its next build of the project.
    - **Build check** (`logs/s2_build_2026-12-20.log`), full builds, master 4e86d04 against this branch:

      | Item | master | branch |
      |---|---|---|
      | Warnings CM7 / CM4 | 2 / 40 | 2 / 40 (the same list) |
      | CM7 text / data / bss | 36 044 / 184 / 24 072 | the same |
      | CM4 text / data / bss | 229 484 / 848 / 262 844 | 233 468 / 1 044 / 274 668 (+3 984 / +196 / +11 824) |
      | CM4 D2 RAM free after `.bss` and the main stack | 49.1 KB | 37.1 KB |

    - **Heap (calculated, before the rig):** the task stack (256 words) and its TCB, about 1.1 KB, and one UDP socket. The network buffers in flight are measured in S4.
    - **Rig tests:** T1 and T2 with `tools/test_stream.py`; T4 and T11 with `t4_match.py` (this folder): stream, `ADC:STORE FREEZE`, STATUS, the 6 MB ring over SWD (ST-LINK, hot plug), `ADC:STORE REARM`; compares each streamed frame bit for bit with the dump, and checks the single gap of the freeze.
  - *Rig results 2026-12-20* (ST-LINK, flashed with `flash_stlink.sh`; ds/udp-streaming working tree, switches 0; logs `logs/s2_*`, `logs/t4_t11_*`):
    - **Finding F-S1:** before the first subscription, DESCRIBE gave scale 0 and offset 0 for all channels. Cause: the ADC source updated its descriptor only in `read()`, which runs only during a subscription.
      - *Before* (`logs/s2_t1_boot_2026-12-20_1116.log`): DESCRIBE 1 gives `scale 0.0, offset 0.0` on ADC0–ADC7.
      - *Fix:* the core calls `newest()` before each DESCRIBE reply (documented in `dsStream.h` and the protocol), and `adc_newest()` updates the descriptor. A new host check counts these calls (357 checks, all pass).
      - *After* (`logs/s2_fs1_after_2026-12-20_1117.log`): scale about 7.630e-5 V per count (±10 V range with the calibration gain) and the calibration offsets, descriptor version 1.

    | Test | Before (master) | After (this build) |
    |---|---|---|
    | T1 DESCRIBE on port 2012 | no stream port; `REGS.ADC` only by polling | source 1 "ADC", 8 × I32, 48 000 Hz, RUNNING, scale and offset correct (after F-S1) |
    | T2 1 subscriber, 8 ch, PICK 1, 600 s | no stream | 654 540 packets, 28 799 760 frames, 0 lost, 0 gap frames, 0 index errors; 47 999.5 frames/s (`logs/s2_t2_stream_10min_*.log`) |
    | Volts against `REGS.ADC` (registers 16–23), 2 s mean | — | equal within 0.22 mV on all 8 channels (noise 0.08–0.28 mV) (`logs/s2_volts_vs_regs_*.log`) |
    | T4 stream against the SDRAM ring (`t4_match.py`) | — | 192 000 frames compared, 0 not equal (`logs/t4_t11_2026-12-20_113016.log`) |
    | T11 FREEZE 21.2 s, then REARM | — | exactly one gap: 1 017 250 frames = 4 069 blocks; 0 packets lost, 0 index errors; STATUS gives FROZEN during the freeze; the stream continues after REARM |

    - **Two runs of `t4_match.py` with faults in the script** (logs kept with `_script_fault_` in the name): (1) the script did not renew the lease during the console commands, so the 2 s lease ended, as designed; (2) the script took the rearm time after `con.py` returned. The firmware results of the second run were already correct (one gap of 4 041 blocks).
    - **Measured while the stream ran** (`logs/s2_t2_midrun_stats_*.log`, `logs/s2_end_check_*.log`), input for S4:
      - `[DS] Stream` about 24 % of the CPU while it streams (the project builds with -O0); IDLE 76 %.
      - `[DS] Stream` stack: 73 of 256 words free (28 %), near the 25 % limit of B3. S4 sets the stack.
      - Network buffers: at least 45 of 48 free; 0 buffer failures; 0 TX failures.
      - Minimum free heap 133 696 B at the end (144 536 B at the middle of T2; 147 608 B after the boot).
      - ADC store: 0 drops, 0 MDMA errors; the longest block copy is 198 µs (60 µs with no stream), because CM4 reads the SDRAM at the same time. The limit is 5.2 ms.
      - No restart, `WARNINGS` 0, no new crash record.
    - **Board state at the end:** this build, `ADC:STORE` RUNNING, machine OFF, parameters not changed.
- [x] **S3 – Protection on the rig:** the reserve and its counters. (Tests pass 2026-12-20; see the S3/S4 record below.)
  - *Accept:* T3, T8, T9.
- [x] **S4 – Performance on the rig:** T5, T6, T7, T10. Set the task priority, the stack, `DS_STREAM_FLUSH_MS` and `DS_STREAM_TX_RESERVE` from the results, and record them here. The user measures `sys-stats` and `task-stats` after the boot and after N5 for the heap diagram.
  - *S3/S4 rig record 2026-12-20 and 2026-12-22* (normal build: S2 + F-S1, `DS_STREAM_TX_RESERVE` 16, switches 0; logs `logs/s3_*`, `logs/s4_*`). **The user stopped the tests on 2026-12-22 at A5**, because the ADC store layout changes (regulation_store: one store with 64 B rows). The tests below then run again on the new layout.

    | Test | Result |
    |---|---|
    | Boot (no subscriber) | free heap 149 232 B (master 150 544 B: −1 312 B for the task and its socket); 47 of 48 network buffers free at the minimum; `[DS] Stream` stack 189 of 256 words free |
    | T3 second host | FULL; its RENEW and UNSUBSCRIBE get NOT_SUBSCRIBED; the first stream continues: 959 904 frames in 20 s, 0 lost. **Pass** |
    | T8 lease 1000 ms, no RENEW | last data packet at 0.999 s; then no subscriber; RENEW gets NOT_SUBSCRIBED. **Pass** |
    | T5 CPU (`task-stats` difference over 60 s) | no subscriber: IDLE 99.5 %. PICK 1, 8 ch: `[DS] Stream` 22.1 %, IP-task 2.5 %, EMAC 1.6 %, IDLE 73.5 %. MEAN 48: 19.0 %. PICK 1, 2 ch: 15.8 %. Longest block copy 333 µs. **Pass** (IDLE ≥ 50 %, copy < 1 ms). Most of the cost is the read and the processing of the 48 000 frames each second, not the sends (-O0 build) |
    | T7 N1–N4 without / with the stream | the same: 0 failures, 200 of 200 reconnects, 1 671 / 1 671 single reads/s, 90 000–94 000 / 121 000–132 000 pipelined reads/s; stream 0 lost during the tests. **Pass** |
    | N5 with the stream (T6, T9 part 1) | netstress 1 800 s: 0 errors, 1 of 359 022 pings lost; minimum free heap 122 712 B; minimum 38 free network buffers; 0 buffer failures; stream 1 830 s, 87 840 016 frames, 0 lost, `packets_dropped_tx` 0. After N5: `[DS] Stream` 19 %, IP-task 18 %, IDLE 47 % (since the boot). **Pass** |
    | T9 part 2: temporary build with reserve 47 (not committed; the source was put back before the next build) | 2 packets dropped at the reserve and counted; the host saw exactly 2 sequence jumps, 0 gaps; ping 100 of 100, 1 730 single and 123 000 pipelined reads/s; 0 buffer failures. **Pass** |
    | T10 A3 (store with the stream) | 0 drops and 0 MDMA errors in all runs; longest copy 495 µs (N5). **Pass** |
    | T10 A5 (loop ON, 1.0 V, M = 2 on the board) | **stopped by the user after 41 s.** V_PS_MEAS 0.99994 V; no interlock. See open items O2 and O3 |

    - **Finding F-S2 (open, user decision):** during a UDP flood (netstress phase 2, 300 s), `ANA_I2C_ERRORS` rose by 2 with no stream and by 33 with the stream; with the stream alone (60 s) by 0. During N5 with the stream, `WARNINGS` bit 8 (`ANA_I2C_WARNING_BIT`) latched; the I2C status recovered by itself. Probable cause: the ANA board task (priority 2) gets too little CPU while the IP task and the stream task are busy. Options: less stream CPU; stream priority below the ANA board task; record only (the I2C driver fails under load also without the stream → misc_issues). Logs `logs/s4_ana_i2c_errors_*`, `logs/s4_flood_i2c_*`.
    - **F-S2 fixed (user decision D14, 2026-12-22):** the stream task priority is 1. Flood test (`fs2_flood.sh`: netstress 300 s, flood from 30 s; `logs/fs2_flood_2026-12-22.log`), `ANA_I2C_ERRORS`:

      | Build | No stream | With a 16-ch stream |
      |---|---|---|
      | Old SDRAM read, priority 5 (2026-12-20) | +2 | +33 |
      | Ping-pong read, priority 5 | — | +13 (`WARNINGS` bit 8 latched) |
      | Ping-pong read, priority 1 | 0 | 0 (`WARNINGS` 0) |

      - The stream had 0 loss in both flood runs (14 879 260 frames each), also at priority 1.
      - At priority 1, with the USB console busy (15 × `task-stats` + `sys-stats`) and `tcptest.py`: 5 759 754 frames in 120 s, 0 lost; N4 reconnect 200 of 200, pipelined 72 000–125 000 reads/s, single 1 582 reads/s (1 671 at priority 5, −5 %, inside the 10 % of T7). `logs/fs2_prio1_t2_t7_*`.
    - **Open items:**
      - O1: F-S2: fixed (above).
      - O2: during the 41 s of A5 the stream lost 637 packets (about 1.2 %; 0 gap frames, so the loss is after the read: the reserve or the network). Not analysed.
      - O3: during the same 41 s `MODULATOR_UNDERRUNS` rose from 0 to 10 149. The board had M = 2 (loop at 24 kHz) from the regulation_store work. Not known whether the stream, M = 2 or both cause it. Test it again on the new store, with and without the stream.
      - O4: A5 with the stream for 10 minutes, on the new store.
      - O5: the uptime of `sys-stats` grew about 5 % faster than the wall time (551 s in 525 s); the ADC rate on the host is correct. Outside this spec (misc_issues).
      - O6: the stack of `[DS] Stream` (73 of 256 words free, 28 %) and the CPU cost: set in S4 after the adaptation.
    - **Board state at the end (2026-12-22 09:05):** this build; machine OFF, regulator OFF, `V_PS_SETPOINT` 2.0 again (not saved), `ADC:STORE` RUNNING, `WARNINGS` 0.
- [x] **S2b – Adaptation to the one-store layout** (rig tests pass 2026-12-22) (plan approved by the user 2026-12-22: D12, D13; branch rebased onto master 88e4c86 with no commit): `adc_stream.c` reads the new 64 B rows (8 ADC counts + 8 loop words) in blocks of 250 rows (header 64 B, `first_sample`, `sequence`, `magic`; 480 slots of 16 KB at 0xC0080000, 2.5 s); FREEZE/REARM becomes `ctrl.freeze`. Source 1 (ADC) and source 2 (loop values) come from the same rows. Then T2, T4, T11, and the S3/S4 tests again.
  - *S2b results 2026-12-22* (code on master 88e4c86, not committed; logs `logs/s2b_*`, `logs/t4_t11_2026-12-22_*`):
    - **Code:** `adc_stream.c` reads the 64 B rows (one frame = one row, 16 channels, D12); the library fast path for PICK 1 with all channels; `-O2` for `dsStream.c` (`DS_STREAM_OPTIMIZE_O2 1`) and `adc_stream.c` (D13); `DS_STREAM_TASK_STACK_SIZE` 320 words (256 had 55 free, 21 %, below the 25 % limit of B3; 320 has 119 free, 37 %). `dsreg.py` (shared) got `p:I` and `wp:I=V` for parameters.
    - **Build:** CM7 2 and CM4 40 warnings, the same lists as master 88e4c86; CM7 the same; CM4 +4 416 text, +356 data, +11 824 bss; D2 free 48.2 → 35.3 KB. Host test 366 checks (also ASan + UBSan); ESP32 0 warnings, stream off and on.

    | Test | Result |
    |---|---|
    | T1 DESCRIBE | 16 channels: ADC0–7 I32 with scale and offset, VIN … DUTY F32, FLAGS U32; 48 000 Hz. **Pass** |
    | T2 16 ch, PICK 1, 600 s | 1 309 101 packets, 28 800 222 frames, 0 lost, 0 gaps, 0 index errors, 48 000.4 frames/s. **Pass** |
    | T2 8 ch, 60 s | 2 880 020 frames, 0 lost. **Pass** |
    | T4 (`t4_match.py`, new ring) | 120 000 rows of 16 channels (ADC and loop values) equal to the SDRAM ring bit for bit. **Pass** |
    | T11 freeze 25.7 s | exactly one gap of 4 938 blocks; 0 lost; FROZEN in STATUS. **Pass** |
    | T5 CPU (60 s) | 16 ch PICK 1 (fast path): stream 27.2 %, IP 5.1 %, EMAC 3.4 %, IDLE 63.9 %. 8 ch: stream 28.6 %, IDLE 66.5 %. Longest copy 120 µs. **Pass** (IDLE ≥ 50 %) |
    | Loop values against the registers (2 s mean, loop ON) | VIN 5.99556 / `V_DC_LINK` 5.99566; VOUT 1.00000 / `V_PS_MEAS` 1.00021; DUTY 0.16788 / `PWM_DUTY` 0.16781 |

- [x] **S1b – Effect of the stream on the CM7 interrupt timing (finding F-S3)** (fixed and tested 2026-12-22; T16-P and A5 10 min open) (plan approved by the user 2026-12-22; on the S2b build):
  - *Fact:* during 41 s of A5 with M = 2 and the stream on, `MODULATOR_UNDERRUNS` rose 0 → 10 149; master with M = 2 and no stream gives 0 in 600 s. The counter can count false underruns when the ADC interrupt starts late (`PWM_CheckModulatorProgress()` runs 0.4–0.7 µs before the PWM period boundary; misc_issues M11). The question is how much the stream delays the ADC interrupt, and whether a PWM period is really lost.
  - *Experiment build* (not committed; `CM7/application/source/pwm.c` only, under a local switch): deficit (Σ expected − elapsed when lower), surplus (Σ elapsed − expected when higher), net lost periods (Σ expected − Σ elapsed), and the HRTIM count at the check (min, max, histogram; period 2 000). Read over SWD (hot plug, CM7 ELF symbols).
  - *T16* (same build, A5 set-up: M = 2, 1.0 V live, not saved, loop ON; 120 s each): (a) no subscriber; (b) MEAN 48; (c) PICK 1 all channels; (d) no stream, `netstress.py`; (e) as (c) with M = 4. Record deficit, surplus, net lost, count at the check, `ANA_I2C_ERRORS`, stream counters.
    - Deficit ≈ surplus and net lost 0: no period lost; the result is how far the count at the check moves towards 2 000.
    - Net lost > 0: a real regulation regression.
  - *T16-P* (profiling build, cases a and c): worst-case start latency of the modulator interrupt and duration of the ADC interrupt (`read_prof.py`, REGRESSION A4).
  - *Fix candidates* (user decision after T16): AXI QoS for CM7; a DMA copies the blocks to D2 SRAM; smaller CM4 read pieces; a state rule (state ON: only decimated streams).
  - *Pass:* stream at the full rate, M = 2, 10 minutes: net lost periods 0; the maximum count at the check at least 50 counts below 2 000 (proposed); A4 not higher than master.
  - *T16 results 2026-12-22* (experiment build, A5 set-up, M = 2, 1.0 V, 120 s each; `t16_run.sh`, `t16_read.py`; logs `logs/t16_2026-12-22_1207.log`, `logs/t16_console_2026-12-22_1207.log`):

    | Case | Deficit | Surplus | Net lost | Check count after the period boundary |
    |---|---|---|---|---|
    | a no subscriber | 0 | 0 | 0 | never (1 638–1 746 of 2 000) |
    | b MEAN 48 (SDRAM reads, 16 packets/s) | 77 522 | 77 522 | 0 | yes, up to count 374 of the next period |
    | c PICK 1, 16 ch (2 182 packets/s) | 78 035 | 78 035 | 0 | yes |
    | d network only (netstress, no flood) | 0 | 0 | 0 | never |
    | e as c, M = 4 | 78 048 | 78 048 | 0 | yes |

    - "Net lost" = the change of Σexpected − Σelapsed in the case; the sum has a constant offset of about −12 000 (the read of two 64-bit sums is not at one instant) that does not grow.
    - **Result:** no PWM period is lost; `MODULATOR_UNDERRUNS` here are false counts (misc_issues M11). The cause is the CPU reads of the SDRAM ring by CM4, not the network (b ≈ c; d = 0); M = 2 is not a condition (e).
    - **The real effect:** the ADC interrupt starts later. In case c about 20 % of the checks are after count 1 750, and about 3 % after the period boundary, up to about 630 counts (≈ 1.3 µs at 480 MHz) later than without the stream. Regulation in the same run: VOUT 1.0000 V, no interlock.
    - **Pass criteria:** net lost 0: **pass**. Maximum count at the check 50 counts below 2 000: **fail** (it passes the boundary). A4: not measured (T16-P not run).
    - **Probable mechanism (not proven):** the SPI2 RX DMA (DMA1, D2) writes each ADC reading into AXI SRAM through the D2-to-D1 bridge, which the CM4 SDRAM reads also use; the slow FMC reads keep the bridge busy, so the DMA completes later and the ADC interrupt starts later.
    - **Fix (user decision 2026-12-22, option 1): read the newest block from the AXI ping-pong.** `adc_stream.c` `read_pingpong()`: the half that CM7 does not fill holds block F; the read uses it only while the store is RUNNING, the header has the block magic, and the newest published sample is in block F + 1 up to F + 498 (one sample of margin), checked before and after the copy. All other reads (catch-up, freeze, drop) use the SDRAM ring as before. CM7 and the store do not change. Counters `adc_stream_rows_pingpong` and `adc_stream_rows_sdram` (CM4, read over SWD) show the path.
    - *T16 after the fix 2026-12-22* (experiment image, same set-up; logs `logs/t16_2026-12-22_1228.log`, `logs/t16_console_2026-12-22_1228.log`):

      | Case | Deficit | Surplus | Latest check count | Rows from the ping-pong / SDRAM |
      |---|---|---|---|---|
      | a no subscriber | 0 | 0 | 1 730 | 0 / 0 |
      | b MEAN 48 | 0 | 0 | 1 802 | 5 760 750 / 0 |
      | c PICK 1, 16 ch | 0 | 0 | 1 802 | 5 760 128 / 0 |
      | d network only | 0 | 0 | 1 802 | 0 / 0 |
      | e as c, M = 4 | 0 | 0 | 1 802 | about 5 760 000 / 0 |

      - `MODULATOR_UNDERRUNS` 0 at the end; no check after count 1 875 (11 checks in 1 750–1 874 in case e). The stream moves the latest check by 72 counts (0.15 µs), against about 630 counts (1.3 µs) and the period boundary before the fix.
      - Streams 0 lost; loop values: VIN 5.99573 / `V_DC_LINK` 5.99573, VOUT 1.00000 / `V_PS_MEAS` 0.99950, DUTY 0.16791 / `PWM_DUTY` 0.16800.
      - **Pass criteria:** net lost 0: **pass**. Latest check at least 50 counts before 2 000 (1 802): **pass**. A4: not measured.
    - *Normal image after the fix:* T2 16 ch 120 s, 5 760 018 frames, 0 lost; T4 120 000 rows equal to the SDRAM ring (the rows from the ping-pong are the same data); T11 one gap of 4 942 blocks. **Pass** (`logs/s1b_fix_t2_*`, `logs/t4_t11_2026-12-22_*`).
    - **Open:** T16-P (profiling build, A4), a 10-minute A5 with the stream, F-S2.
- [x] **S5 – Documents and merge check:**
  - the protocol (section 5) in the library repository, `CHANGELOG.md`;
  - `Documents_Tools/scripts/ds_stream.py` (wrapper) and its `README.md` line;
  - the datasheet (port 2012, the feature, the options), `FEATURES.md`;
  - `heap_section.py` (new task `[DS] Stream`, new socket) and `memory_map.html`;
  - `REGRESSION.md` list "Stream" ST1–ST4 (D9);
  - *Accept:* T14 and the merge check.
  - *Documents 2026-12-22 (done, not committed):*
    - Library: `docs/stream-protocol.md` (from S1; DESCRIBE calls `newest()` first), `CHANGELOG.md` 0.4.0.0 (fast path, `DS_STREAM_OPTIMIZE_O2`, the lease test, the STM32H747 numbers), `README.md` (options), `USER_INTEGRATION_GUIDE.md` (priority below tasks that must not wait; read the newest frames from fast RAM). `tools/test_stream.py` got the command `lease SOURCE [MS]`.
    - `Documents_Tools/scripts/ds_stream.py`: a wrapper that runs the library client (D8), and its `README.md` line.
    - `REGRESSION.md`: list "Stream" ST1–ST5 (ST5: A5 with the stream, `MODULATOR_UNDERRUNS` 0, the flood test).
    - `FEATURES.md`: highlight, port 2012, section "Data stream (UDP 2012)" with the measured numbers; removed from "In Development".
    - Datasheet: section "Data stream" (the 16 channels, how to receive, the rules and the test results), port 2012 in "Network services" and in the overview figure, the navigation; build line "master 88e4c86 + udp_streaming" (the orchestrator sets the merge commit).
    - `heap_section.py`: task `[DS] Stream` (320 words; 197 free at boot, calculated; 119 under load, measured with a 16-ch stream), 7 listening sockets, the heap values calculated from the latest measurements and marked "c"; section 5 of `memory_map.html` generated again. `memory_map.html`: CM4 flash 579 KB free, D2 RAM 35.8 KB free, `.bss` 248.5 KB (11.6 KB of it for the stream).
    - **To do in the merge check:** measure `sys-stats` and `task-stats` after the boot and after N5 with the final build, and put the measured values into `heap_section.py` (rule "CM4 heap diagram").
- [x] **S6 – Regulation source:** replaced by D12 (2026-12-22): the loop values are channels 8–15 of source 1, from the same rows. T15 (loop values against the registers): VIN, VOUT and DUTY agree (S2b and T16 records).
- [ ] **S7 – DSHub receiver** (outside this spec since 2026-12-27)**:** write the separate DSHub spec from section 7 (D7). No change in the DSHub repository from this session.

### 9.1 Shared files that this spec changes
- `CM4/application/header/ds_app_config.h` (S2)
- `CM4/application/source/TCPIP.c` (S2)
- the library submodule `CM4/Middlewares/Third_Party/datastream` (S1)
- `Documents_Tools/specs/REGRESSION.md`, the datasheet, `FEATURES.md`, `heap_section.py`, `memory_map.html` (S5)

- D16 (approved 2026-12-23): `Common/header/adc_store.h`, `shared_data.h`, `application_config.h` (comment), `Common/Src/adc_store.c` (comment), the three linker scripts, `CM7/application/source/ADC.c`, `adc_store_cm7.c/.h`, `isr_profile.h` (comment), `CM4/application/source/ADC.c`, `value_check.c`
- `Documents_Tools/test_scripts/`: `t_range.py` and `s2_read.py` moved from the Done folders

Not changed: `FreeRTOSIPConfig.h`, the `.ioc`.

## Merge check 2026-12-22

Final build: the full build of step 0 on master 88e4c86 (S2b, the ping-pong read, `DS_STREAM_TASK_STACK_SIZE` 320, `DS_STREAM_TASK_PRIORITY` 1), switches 0. Lists Base, Network, Stream, ADC (A1, A3, A4, A5) and Memory of `REGRESSION.md`. Logs `logs/merge_check_*`. The user shortened steps 3 and 4 to 20 minutes (A5: 5 minutes, together with ST5).

| # | Result |
|---|---|
| B1 | Clean full builds: CM7 2 and CM4 40 warnings, the same lists as master 88e4c86. CM7 the same; CM4 +4 632 text, +356 data, +11 832 bss. **Pass** |
| B2 | `ping -c 100`: 100 of 100. **Pass** |
| B3 | Boot: no error counter; main stack 676 of 1 536 B free (44 %). `stackrun.py` S0 T1 T2a T3a T3b T3c T3e T3h, then N5: all tasks ≥ 25 % free (lowest IP-task 25.4 %, ADC Cal 25.5 %, USB CLI 26.6 %); `[DS] Stream` 119 of 320 (37 %); `[A] Machine` 59 of 96 by hand (misc M8). T3d (no empty parameter set) and T3g (it writes the rollback bank) not run. `logs/merge_check_b3_stackrun.csv`. **Pass** |
| B4 | `ENABLE_ISR_PROFILING`, `TESTING`, `FAULT_TEST`, `STACK_OVERFLOW_TEST` 0; `NI_TEST` not defined; `pwm.c` unchanged; `DS_STREAM_TX_RESERVE` default 16. **Pass** |
| B5 | 10 crash records before and after (no new record); `WARNINGS` 0 after the boot. **Pass** |
| B6 | `cm7tick.sh 120`: ratio 1.0001. **Pass** |
| N1–N3 | 0 first-attempt failures on 2008, 2011, 2020; synabort then a normal connect; cliout lengths constant; quit 0 of 20 failed. **Pass** |
| N4 | With a 16-ch stream: 200 of 200; 98 000–132 000 pipelined; 1 689 single reads/s. **Pass** |
| N5 | With a 16-ch stream: 0 errors, 0 % ping loss (357 621), minimum free heap 119 336 B, minimum 36 free network buffers, 0 buffer failures; stream 87 839 510 rows, 0 lost. **Pass**, but `ANA_I2C_ERRORS` +4 and `WARNINGS` bit 8 latched (open item O7) |
| N6 | Cable pull of about 20 s by the user during `netstress.py`: link down counted, stack back with no restart, all 48 buffers back, ping 20 of 20. During the pull: buffers 0, 42 buffer failures counted (no assert), minimum free heap 61 152 B. **Pass** |
| ST1 | 600 s, 16 ch: 1 309 080 packets, 28 799 760 rows, 0 lost. **Pass** |
| ST2 | Second host: FULL; the first stream continued with no loss. **Pass** |
| ST3 | `ds_stream.py lease 1 1000`: last data at 0.993 s, `subscribed` 0. **Pass** |
| ST4 | N4 with the stream (above); `t4_match.py`: 120 000 rows equal, one gap of 4 944 blocks. **Pass** |
| ST5 | Loop on (M = 2, 1.0 V), stream, flood from 60 s (300 s): first `ANA_I2C_ERRORS` +0, **`MODULATOR_UNDERRUNS` 0 → 1 031** (with the same flood and no stream: 0): **fail, finding F-S4**. After the fix D15: underruns 0, stream gaps 12 % under the flood, `ANA_I2C_ERRORS` +2 (O7). **Pass for the underruns; I2C: O7** |
| A1 | `REGS.ADC`: ADC0 5.9969 V (supply), others 0.3–3.3 mV, as before. **Pass** |
| A3 | After N5: RUNNING, 0 dropped, 0 MDMA errors. **Pass** |
| A4 | Profiling builds, loop on, 60 s (branch with a 16-ch stream): master / branch mean and worst: sample_publish 158.2/202 – 158.5/188; adc_filter 130.0/130 – 130.0/134; regulator 248.0/317 – 250.3/311; dma1_s0 871.5/1367 – 871.8/1367; exti1 330.4/390 – 330.4/390. Equal within a few cycles (the CM7 code is the same); not strictly lower (regulator mean +2.3, adc_filter worst +4). Underruns 0 in both. **User decision** |
| A5 | 5 minutes (user): `V_PS_MEAS` 1.00000 V, std 0.11 mV (0.99962–1.00040); duty 0.16787; state ON, no interlock; stream 0 lost. Underruns: see ST5. **Pass** for the regulation |
| M1 | No section moved on CM7; on CM4 only the sections after `.text` and the start of `.bss` (growth); fixed regions unchanged; ASSERTs pass. **Pass** |
| M2 | `memory_map.html` (CM4 flash, D2 RAM, `.bss`) and section 5 generated from `heap_section.py` with the values of this build. **Pass** |

- **Finding F-S4 (blocks the merge):** under a UDP flood the stream task (priority 1) falls behind the store; then `read_pingpong()` cannot be used and the read falls back to the SDRAM ring. Since the boot of this build, 94 695 280 rows came from the ping-pong and 7 544 470 (7 %) from the SDRAM. The SDRAM reads delay the ADC interrupt again (T16), and the counter counts underruns (probably false, M11). The fix waits for the user.
- **F-S4 retest with D15 (2026-12-22 16:20, `logs/merge_check_a5_st5_2026-12-22_1620.log`):** ST5 again (loop on, M = 2, 1.0 V, 16-ch stream, flood from 60 s, 300 s): **`MODULATOR_UNDERRUNS` 0** (before: 1 031); regulation 1.0 V, state ON; ping 0 % loss; netstress 0 errors. The stream lost 1 792 520 of 14 400 010 rows (12 %) as `gap_frames` under the flood, with 0 lost packets and 0 index errors: the cost of D15. `ANA_I2C_ERRORS` +2 and `WARNINGS` bit 8 latched (O7). T2 and T4/T11 of the retest did not run at first (the host was asleep: "Network is unreachable").
- **F-S4 retest part 2 (2026-12-23 07:39, `logs/fs4_retest2_2026-12-23_0739.log`):** the board had restarted during the night (no new crash record); the D15 image flashed again and verified. T2: 16 ch, 120 s, 5 760 216 rows, 0 lost, 0 gaps. T4: 120 000 rows equal to the ring. T11: the freeze behaviour is unchanged with D15: no rows while FROZEN (the read needs RUNNING; STATUS gives FROZEN), and exactly one gap after REARM (4 866 blocks). **F-S4 fixed** (ST5 underruns 0).
- **Test note:** in step 3 the TCP part of `netstress.py` failed (573 connections), because `s2_read.py` held the datastream TCP port 2009 (one client); not a board fault.
- **Open item O7:** `ANA_I2C_ERRORS` +4 during the 30-minute N5 with the stream (the 5-minute floods at priority 1 gave 0 with and without the stream).
- **A6:** not run before the merge (no source on ADC7, user decision). **Run 2026-12-27, pass, on hardware input ADC8** (the user connected a floating battery there, not to ADC7, and accepted this result for A6 on 2026-12-27): after a boot the inputs are on the ADC (`ANA_GPIO_APPLIED` 0x0200). `ADC8_SE` is 1 for codes 3 and 0, and 0 for codes 8 to 11. The settling bit clears in about 0.1 s. The battery reads 3.7759 to 3.7775 V in the codes 8, 9, 10 and 11. The bit `ADC7_SE` followed codes 3 and 9 in A2 on the same day. `logs/a6_adc8_2026-12-27.txt`. **T3d and T3g ran on 2026-12-27:** `[DS] Stream` 257 of 320 words free, but without a subscriber ([interlock_review](../../Pending/interlock_review/interlock_review.md) section 7.12, B3).

## T17: investigation of the gaps and the ANA I2C errors (2026-12-23)

User request: find the step where rows are lost, and the cause of O7; no test longer than 5 minutes. Loop OFF; each run 180 s of `netstress.py` with the flood from 30 s (`t17_run.sh`). Test builds (never committed): `t17_gap_counters.patch` (counters in `adc_stream.c`) and `DS_STREAM_WORK_BYTES` 16384. Log `logs/t17_2026-12-23.log`.

| Run | Build | Stream | Gap rows (of about 8.9 M) | Counters | `ANA_I2C_ERRORS` |
|---|---|---|---|---|---|
| A | counters, 8 KB read buffer | 16 ch PICK 1 | 916 696 | 3 935 gaps; 2 reads for each block; first-read delay ≤ 6 ms (84 % under 1 ms) | +0 |
| B1 | counters, 16 KB read buffer | 16 ch PICK 1 | 825 500 | 2 620 gaps; 1 read for each block | +0 |
| C1 | D15 | none | — | — | +0 |
| C2 | D15 | 16 ch MEAN 48 (16 packets/s) | 1 080 402 | — | +2 (`WARNINGS` bit 8) |
| C3 | D15 | 16 ch PICK 1 | 1 057 018 | — | +0 |

- **Where rows are lost:** in the read from the ping-pong (step 6 of the data path), never on the network (`seq_lost` 0, `packets_dropped_tx` 0). A block must be read within about 5.2 ms (before CM7 fills its half again). Under the flood the stream task (priority 1) does not get the CPU in time; the next read then takes the next block, and the missed rows are a gap.
- **Not the cause:** the packet rate (MEAN 48 at 16 packets/s gives the same 12 % as the full rate) and, only for about 10 %, the split read of a 16 KB block with an 8 KB buffer (B1).
- **The delay histogram** measures from the newest HSEM interrupt, so it cannot show a missed window; the gap counters show them.
- **O7:** the counts are small (+0, +2, +0) and do not follow the packet load. misc M5/M6 record ANA I2C errors during N5 on master too. Result: mostly pre-existing; a small increase with a stream is possible and not proven.
- **Fix options for the gaps (user decision):** more buffer time than one block. (a) The HSEM interrupt copies each complete block into a CM4 ring of several blocks in free AXI SRAM (for example 8 × 16 KB = 41 ms of slack; needs a CM4 section in the linker scripts); (b) a larger CM7 ping-pong of N blocks (changes `adc_store.h`, the CM7 store code and the live readers); (c) accept the gaps under heavy load (counted, documented).

## D16: live ring of 8 blocks (2026-12-23)

Fix of the T17 gaps, option (b), approved by the user and the orchestrator. **D16 changes the layout of the regulation_store spec** (Done): the ping-pong `half[2]` becomes `live[ADC_STORE_LIVE_BLOCKS]` (8 blocks, 128 KB); the ADC store moves to 0x24060000 and `SHARED` to 0x2405F000; `AXI_FREE` becomes 376 KB. The regulation_store record is not changed.

- **CM7:** the block index `m_block` steps modulo 8 after each 250 readings (also for frozen and dropped blocks), so reading n is at `live[(n/250) % 8].row[n % 250]`. MDMA copies each full block to the SDRAM ring, as before. CM7 code +8 B.
- **CM4 live readers** (`REGS.ADC`, `ADC_ring_ms()`, the calibration, the `ADC_AVERAGE_SAMPLES` limit): the newest `ADC_STORE_READER_ROWS` = 500 rows, as before. The calibration now walks back from the newest row.
- **Stream:** reads any row of the last 1750 rows (36 ms) by its sample number; after the copy it checks again that CM7 did not write over the rows (stability check). The stream continues during a store freeze (D16b); the source state is RUNNING.
- **Build:** CM7 2 and CM4 40 warnings, the same lists as master. M1: only `.shared_data` and `.adc_store` are in the moved area; the linker ASSERTs pass (`logs/d16_build_m1_2026-12-23.log`).

| Test (each ≤ 5 min) | Before (D15) | After (D16) | Log |
|---|---|---|---|
| Boot, A1, `ADC:STORE` | — | pass; 479 headers, 0 bad, 0 gaps; source RUNNING | `d16_t1_boot_2026-12-23_0852.log` |
| Flood 185 s (`t17_run.sh`), 16 ch PICK 1 | 1 057 018 gap rows (12 %) | **0 gap rows** of 8 879 728; 0 lost | `t17_2026-12-23.log` |
| T2 120 s, 16 ch | — | 0 lost, 0 gaps | `d16_t3_2026-12-23_0857.log` |
| T4 | bit-exact | 120 000 rows bit-exact, including the loop words | same |
| T11 (freeze) | one gap | no gap; 1 120 460 rows while frozen | same |
| A2 (codes 9 and 0) | master: GAIN_TRIM 7, ADC_GAIN 1.00037 | the same (1.00036); code 0 `ADC_CAL_STATUS` 3 on both builds | `d16_a2_cal_*.log` |
| A4 (profiling, loop on, 60 s) | master `dma1_s0` 871.6 / 1367 cycles | 872.0 / 1370 with a stream; underruns 0 | `d16_a4_2026-12-23_0904.log` |
| A5 + ST5 (5 min, flood, stream) | underruns 0, 12 % gaps | underruns 0, 0 gaps, `ANA_I2C_ERRORS` +0 | `d16_a5_st5_2026-12-23_0911.log` |
| A5b regulation 120 s | 1.00000 V ± 0.4 mV, duty 0.16787 | the same | `d16_a5b_2026-12-23_0918.log` |

- **O7:** one flood run gave `ANA_I2C_ERRORS` +1 (`WARNINGS` bit 8); A5 + ST5 gave +0. The same as T17: small and mostly pre-existing.
- **Test-script fix:** `test_scripts/s2_read.py` crashed on a short TCP read (one `recv(8)`), also on 2026-12-22. It now reads exactly 8 bytes. `t_range.py` and `s2_read.py` moved from the Done folders to `test_scripts/` (user rule, 2026-12-23).

## 10. Out of scope / later
- **Triggered capture** (oscilloscope): a later source kind or host feature.
- **Register-sampling streams, multicast, authentication, TCP stream.**
- **The dead logger and log-dump code** (spec log_dump_source).
