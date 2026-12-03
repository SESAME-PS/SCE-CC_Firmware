# Spec: continuous data streaming over UDP (datastream library)

**Status:** approved 2026-12-02. S0 is done; S1–S6 are open.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass, and note the date and commit next to it.

## 1. Context
- **Today nothing streams.** The datastream library (submodule `CM4/Middlewares/Third_Party/datastream`, v0.3.5.0) and DSHub are strictly request/response: one 8-byte frame in, one 8-byte frame out.
- **Polling is too slow for waveforms:** DSHub sees an ADC reading at most every 50 ms, and the firmware updates `REGS.ADC[]` at 100 Hz from a 48 kS/s source.
- **Goal:** a separate, optional streaming feature in the library. Applications register **block sources**, for example the 8-channel ADC at 48 kS/s. Hosts subscribe on a **separate UDP port** and receive continuous, sequenced sample blocks. Sources describe themselves, so hosts can discover them, choose channels, and change or stop a subscription later. New sources can be added without changing the protocol.

### What exists, and the limits found
| Item | State | Consequence |
|---|---|---|
| ADC ring (`Common/header/ADC_data.h`) | `int32 ADC_buff[1000][8]` in D2 SRAM, written by CM7's DMA callback; 16-bit `buff_index` only | 20.8 ms deep at 48 kHz, and no sequence counter: a reader can't detect a missed lap |
| ADC rate | `F_ADC = 240 kHz / ADC_FREQ_DIVIDER` = 48 kHz today; achieved rate in `SHARED.adc_frequency` | raw 8 ch × int32 = 1.536 MB/s ≈ 12.3 Mbit/s |
| Ethernet | RMII, 100 Mbit/s full duplex | the stream fits the wire easily; the CM4 per-packet cost is the limit to measure |
| FreeRTOS-Plus-TCP | 64 network buffers, BufferAllocation_2 (heap), zero copy on, 8 RX / 16 TX DMA descriptors, MTU 1500 | `iptraceFAILED_TO_OBTAIN_NETWORK_BUFFER()` = `configASSERT(0)`: running out of buffers **crashes** the board |
| Memory | heap 200 KB; ~97 KB AXI RAM free; SDRAM 8 MB almost unused; ~96 KB static `ucNetworkPackets` apparently unused | room for stream rings |
| Old logger / oscilloscope | task never created; `copy_ADC_sample` copies 8 bytes; dump sends one TCP call per value | not a base for streaming; out of scope here |
| Ports in use | 2008 TCP CLI, 2009 TCP datastream, 2011 UDP datastream + TCP log dump, 2013 library CLI, 2020 debug, 2025 firmware download | **2012** is free for the stream port |

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | Streaming is a library feature, compiled only with `DS_STREAM_ENABLE` (default 0). It runs in its own task (`dsStreamTaskCreate()`) on its own UDP port (`DS_STREAM_PORT`, default 2012), separate from the request/response link. |
| R2 | The application registers **block sources** at start-up. Each has an id, name, sample type, channel count, nominal rate, and per-channel name, unit, scale and offset. Engineering value = raw × scale + offset. |
| R3 | The application pushes samples with a non-blocking call from task context. The call never waits on the network; when there's no room, samples are dropped and counted. |
| R4 | A host discovers the sources (DESCRIBE), subscribes to one source with a channel selection and a decimation factor, renews a **lease**, changes the subscription, and unsubscribes, all on the stream port. Data goes unicast to the subscriber's address. |
| R5 | A lease that isn't renewed (default 2 s) stops that stream by itself. At most `DS_STREAM_MAX_SUBSCRIBERS` (default 2) at once; extra subscribers are refused. |
| R6 | Every data packet carries a packet sequence number and the source's absolute sample index of its first frame, so a host detects loss and gaps exactly and rebuilds the time axis from index and rate. |
| R7 | Datagrams never exceed 1472 bytes of UDP payload, so there's no IP fragmentation on a 1500-byte MTU. |
| R8 | Streaming must not disturb the board: the producer never blocks, and network-buffer exhaustion drops a packet and is counted, never asserts. The request/response link stays responsive. |
| R9 | Wire format and descriptors are versioned. Unknown fields or sources are ignored by older hosts, and a source's descriptor change (for example an ADC range change) is visible in the data packets. |
| R10 | It works on both library platforms (FreeRTOS-Plus-TCP and ESP32 lwIP), following the existing `#if DS_PLATFORM == ESP32` socket wrappers in `src/dsUDP.c`. |
| R11 | SCE firmware: the AD7606C ADC (8 channels, raw signed counts) is source 1, at the full ADC rate, with gap detection back to the CM7 ring. |

## 3. Library design

### 3.1 Files and configuration
- **New files:** `src/dsStream.c` and `include/dsStream.h`, compiled to nothing unless `DS_STREAM_ENABLE == 1`.
- **Defaults** in `ds_default_config.h`, each overridable in the app's `ds_app_config.h`, like the existing options:
  - `DS_STREAM_PORT` (2012), `DS_STREAM_TASK_PRIORITY`, `DS_STREAM_TASK_STACK_SIZE`, `DS_STREAM_TASK_NAME`;
  - `DS_STREAM_MAX_SOURCES` (4), `DS_STREAM_MAX_SUBSCRIBERS` (2);
  - `DS_STREAM_LEASE_MS` (2000), `DS_STREAM_FLUSH_MS` (5): the longest a partial packet waits before it's sent;
  - `DS_STREAM_RING_SECTION` (optional linker section for the source rings, e.g. SDRAM).
- **Task creation:** the application calls `dsStreamTaskCreate()` next to `dsTCPTaskCreate()` / `dsUDPTaskCreate()` (`CM4/application/source/TCPIP.c:284`).

### 3.2 Source API
```c
typedef enum { DS_ST_I16 = 1, DS_ST_I32 = 2, DS_ST_F32 = 3 } ds_sample_type_t;

typedef struct {
    const char *name;           /* e.g. "AIN1" */
    const char *unit;           /* e.g. "V" */
    float       scale;          /* engineering = raw * scale + offset */
    float       offset;
} ds_stream_channel_t;

typedef struct {
    uint8_t                    id;          /* 1..254, unique */
    const char                *name;        /* e.g. "ADC" */
    ds_sample_type_t           type;
    uint8_t                    channels;    /* 1..32 */
    float                      rate_hz;     /* nominal frames per second */
    const ds_stream_channel_t *channel;     /* [channels] */
    void                      *ring;        /* storage supplied by the app */
    uint32_t                   ring_frames; /* capacity in frames (power of two) */
} ds_stream_source_t;

int  dsStreamRegisterSource(ds_stream_source_t *src);                    /* before the task starts */
uint32_t dsStreamWrite(int handle, const void *frames, uint32_t count,
                       uint64_t first_index);                            /* non-blocking; returns frames taken */
bool dsStreamIsActive(int handle);                                       /* any subscriber? lets the producer idle */
void dsStreamDescriptorChanged(int handle);                              /* scale/rate changed: bumps the descriptor version */
```
- **Frames:** one frame is one sample of every channel, interleaved.
- **Ring:** each source has a single-producer, single-consumer ring of frames, so no lock is needed. The producer is the application task; the consumer is the stream task.
- **`first_index`:** the producer passes the absolute sample index of the first frame. A jump in the index is recorded as a gap, which covers samples lost *before* the library.

### 3.3 Stream task
- **Two jobs:**
  1. Serve control datagrams on the stream port (section 4.2).
  2. For each active subscription, drain the source ring, apply the channel mask and decimation, and pack frames into data packets (section 4.3).
- **When packets go out:** a packet is sent when full, or when its oldest frame is `DS_STREAM_FLUSH_MS` old.
- **Leases:** checked on every loop.
- **Priority:** below the IP task and above the request/response tasks. In the SCE firmware that's 7–9; the exact value is set in T4 from measurements.
- **Several subscribers on one source** each get their own read position, so the ring keeps the oldest unread frame. A slow subscriber only drops its own data.
- **Sending:** `FreeRTOS_sendto` with zero copy where the platform supports it (`FreeRTOS_GetUDPPayloadBuffer`), copy mode otherwise.
- **Send failure** (no buffer): the packet is dropped, `tx_dropped` is incremented, and the next packet's sequence still advances, so the host sees the loss.

### 3.4 Throughput budget (SCE ADC: 48 kS/s × 8 ch × int32)
| Item | Value |
|---|---|
| Packet payload after the 36-byte data header | 1436 B → 44 frames of 32 B |
| Packets per second, all 8 channels | ≈ 1091 (one subscriber) |
| Wire rate incl. headers | ≈ 13 Mbit/s (13% of 100 Mbit/s) |
| Data packet header | 36 B (2.5%) |
| 4 channels selected | 89 frames/packet, ≈ 540 packets/s |
| Decimation 10 | ≈ 109 packets/s |

- **CM4 cost:** each packet is a network-buffer allocation plus an IP-task hop. About 1100 packets/s per subscriber is the number to verify on the rig (T4).
- **Two subscribers double the packet rate.**
- **Host side:** recommend `SO_RCVBUF` ≥ 4 MB on the PC; the test client sets it.

## 4. Protocol (stream port, little-endian, all datagrams)

### 4.1 Common header (8 bytes)
| Field | Type | Meaning |
|---|---|---|
| magic | u32 | `'DSST'` |
| version | u8 | protocol version, 1 |
| kind | u8 | message kind (below) |
| flags | u16 | per kind |

### 4.2 Control messages (host → board, each answered)
| kind | Request body | Reply |
|---|---|---|
| 1 DESCRIBE | `u8 source_id` (0 = list) | List: per source `id, name, type, channels, rate_hz, descriptor_version`. One source: that, plus per channel `name, unit, scale, offset`. Spans several datagrams if needed (`flags` = part/last). |
| 2 SUBSCRIBE | `u8 source_id, u32 channel_mask, u16 decimation, u16 lease_ms` | ACK: `status, stream_id, actual lease_ms`. Also used to **change** an existing subscription from the same address, and to renew. |
| 3 RENEW | `u8 stream_id` | ACK `status`. |
| 4 UNSUBSCRIBE | `u8 stream_id` | ACK `status`. |
| 5 STATUS | — | Library counters: subscribers, per source `frames_written, frames_dropped_ring, packets_sent, packets_dropped_tx`. |

- **Subscriber identity:** the sender's IP and port. Data goes to that address.
- **Status codes:** OK, BAD_SOURCE, BAD_MASK, FULL (too many subscribers), BAD_VERSION, BAD_STREAM.
- **No control ownership:** streaming only reads, so no datastream Control is needed. Subscriptions are open on the lab network (out of scope: authentication).

### 4.3 Data packet (board → host, kind 16)
| Field | Type | Meaning |
|---|---|---|
| header | 8 B | common header; `flags` bit 0 = descriptor changed since the last packet |
| stream_id | u8 | subscription |
| source_id | u8 | |
| sample_type | u8 | as `ds_sample_type_t` |
| descriptor_version | u8 | increments on `dsStreamDescriptorChanged` |
| channel_mask | u32 | channels present, in ascending order |
| decimation | u16 | |
| frame_count | u16 | frames in this packet |
| sequence | u32 | per stream, +1 per packet sent *or dropped* |
| first_index | u64 | source sample index of the first frame (before decimation) |
| gap_frames | u32 | frames lost just before this packet (ring overrun or producer gap) |
| payload | | `frame_count` × selected channels × sample size, interleaved |

- **The host rebuilds time** from the sample index: t = first_index / rate_hz + k × decimation / rate_hz.
- **Loss detection:**
  - a jump in `sequence` → lost on the network;
  - `gap_frames` > 0 → lost on the board.

## 5. SCE firmware integration
- **ADC sequence counter:** CM7 adds a `u32 adc_sample_count`, incremented with `buff_index` in `ADC_DMA_RX_Complete_Callback` (`CM7/application/source/ADC.c`), placed next to the ring. CM4 can then tell how many rows it missed and pass exact `first_index` values.
- **ADC stream producer** (new CM4 task, or a periodic job in an existing high-priority task):
  - every ≤ 5 ms (the ring is 20.8 ms deep), copy the new rows to `dsStreamWrite(adc, rows, n, index)`;
  - idle when `dsStreamIsActive()` is false;
  - a missed lap goes through as an index jump.
- **ADC source descriptor:**
  - 8 channels, `DS_ST_I32` raw signed 18-bit counts, rate from `SHARED.adc_frequency`;
  - per channel, scale = `ADC_volts_per_lsb(ch) × ADC_GAIN[ch]` and offset = `−ADC_OFFSET[ch] × ADC_GAIN[ch]`, matching `read_ADC()` (`CM4/application/source/ADC.c:133-136`);
  - `dsStreamDescriptorChanged()` after an AD7606C configure (range change) or a calibration.
- **Ring storage:** 8192 frames × 32 B = 256 KB in SDRAM (`DS_STREAM_RING_SECTION`), ≈ 170 ms of slack at 48 kHz.
- **Network hardening:**
  - `iptraceFAILED_TO_OBTAIN_NETWORK_BUFFER()` in `CM4/application/header/FreeRTOSIPConfig.h` becomes a counter, not `configASSERT(0)`;
  - confirm whether the 96 KB `ucNetworkPackets` is used, and reclaim it if not;
  - set the stream task priority from measurements.
- **Config:** `DS_STREAM_ENABLE 1` and `DS_STREAM_PORT 2012` in `CM4/application/header/ds_app_config.h`.

## 6. DSHub receiver (separate repo `~/UserWorkspace/dev/dshub`, its own targets)
- **Stream client** on its own UDP socket, off the egui thread (DSHub rule):
  - DESCRIBE after connecting to a board that answers on the stream port;
  - subscribe and renew every lease / 3;
  - one ring buffer per channel, timed by sample index;
  - loss counters shown.
- **Binding:** a stream-channel binding (a new `Space::Stream` or a separate binding type) so `PlotSeries` / MiniPlot can show stream channels. The existing min/max thinning (`src/ui/panes.rs`) handles display.
- **Recording:** binary, raw blocks plus descriptors; a CSV export for a selected time window. The current one-row-per-sample CSV recorder can't keep up with 400 kS/s.
- **Profile:** descriptors come from the board, so the profile stores only display choices: which channels, colours, window.

## 7. Targets
Each target builds cleanly (CM7, then CM4, no new warnings).

- [x] **S0 – Spec in the repo:** `Documents_Tools/specs/udp_streaming/udp_streaming.md` (2026-12-02).
- [ ] **S1 – Library streaming core** (datastream submodule, new version 0.4.0.0, since the protocol is new):
  - `dsStream.c/.h`, the config options, source API and rings, control messages, data packets, leases;
  - both platforms;
  - a Python client `tools/test_stream.py` (DESCRIBE, SUBSCRIBE/RENEW, loss and rate report, SO_RCVBUF).
  - *Accept:* a host test of ring, packing, decimation, sequence and gaps; a lease expiry stops the stream.
- [ ] **S2 – Firmware ADC source:**
  - the CM7 sample counter, the CM4 producer, the source descriptor and its updates, the SDRAM ring, the config.
  - *Accept:* `test_stream.py` receives 8 channels at the reported `adc_frequency`, scaled volts match `REGS.ADC[]`, and no gaps over 10 minutes with one subscriber.
- [ ] **S3 – Network hardening:** buffer exhaustion counted, not asserted; reclaim `ucNetworkPackets` if unused.
  - *Accept:* force exhaustion (several subscribers, small buffer count): the board keeps running, drops are counted, the request/response link still works.
- [ ] **S4 – Rig performance:** CM4 load (run-time stats), packet rate, loss with 1 and 2 subscribers, 8 channels and with a channel subset; DSHub polling and regulation unaffected. Set the task priority, `DS_STREAM_FLUSH_MS` and the ring size from the results, and record them here.
- [ ] **S5 – Protocol docs:** section 4 into the datastream repo and DSHub `PROTOCOL.md`, plus a CHANGELOG entry.
- [ ] **S6 – DSHub receiver** (DSHub repo): client, ring buffers, stream plot binding, binary recorder, loss display.

## 8. Out of scope / later
- **Triggered capture** (oscilloscope): a later source kind or host-side feature.
- **Regulation signals at full rate:** needs CM7 to publish a ring like the ADC's; it then becomes another source.
- **Register-sampling streams, multicast, authentication, TCP fallback.**
- **Fixing the dead logger / log-dump code** (separate cleanup).
