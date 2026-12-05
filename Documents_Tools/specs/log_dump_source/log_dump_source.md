# Spec: data source of the log dump (`logger_buff` is never written)

**Status:** draft 2026-12-05, from follow-up 7.1 of [dump_cable_stall](../Done/dump_cable_stall/dump_cable_stall.md) (section 8). Decision LD1 is open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem
- **Facts:**
  - `logger_buff` (`int16_t [LOGGER_BUFFER_LENGTH 4096][ADC_CHANNELS]`, 64 KB, static in `CM4/application/source/logger.c`) is only read: by the log dump on port 2011 (`prvLogDumpTask`) and by the interlock dump code.
  - The only writer was `copy_ADC_sample()` in `prvLoggerTask`. Nothing calls `task_app_logger_create()`, so that task never runs. Commit 59cb497 (adc_sdram_storage) removed the copy from that dead path, with the comment "Captures will come from the ADC store (adc_store.h) in the capture-engine spec".
  - So the log dumps always send zeros, on every rig.
  - Before 090d5d4 the compiler kept `logger_buff` as an all-zero array in flash. With the new dump code it removed the array, and the CM4 image is 65 KB smaller.
- **Goal:** the log dump sends real ADC data, or it is removed.

## 2. Decision (open)
| ID | Subject | Options |
|---|---|---|
| LD1 | Data source for the log dump | (a) **Read from the ADC store in SDRAM** (`adc_store.h`: 4.0 s of all readings, 768 blocks, with headers). Remove `logger_buff` and `prvLoggerTask`. The dump reads the newest N readings, or a frozen capture (recommended: one buffer, no extra RAM, the data already exists). (b) Start the logger task again and fill `logger_buff` from the ping-pong (64 KB of RAM, a second copy of the data). (c) Remove the log dump (port 2011) and the interlock dump. |

## 3. Requirements (for LD1 (a))
| ID | Requirement |
|---|---|
| R1 | A log dump sends real readings: the same values as `REGS.ADC` within noise, at the ADC rate, in the old dump format. |
| R2 | The dump never stops the ADC store or the regulation. It reads only fully published blocks (the publishing rule of adc_sdram_storage, readable history 767 slots). |
| R3 | The dump code handles a FROZEN store (a capture) and a RUNNING store. |
| R4 | `logger_buff`, `prvLoggerTask` and its create function are removed, if nothing else needs them. |

## 4. Tests
| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | A log dump on port 2011 (`tcpsrv_test.py` or a dump client) with a known input on one ADC channel | all values are 0 | the values match `REGS.ADC` |
| T2 | A dump while the store runs, and a dump of a frozen store (`ADC:STORE FREEZE`) | — | continuous data; no gap inside a dump except where the headers show one |
| T3 | A dump during regulation (work rig with the ANA board) | — | ADC store: 0 blocks dropped; regulation the same |
| T4 | REGRESSION.md Base, Network (N1–N3) and ADC lists | — | pass |

## 5. Targets
- [ ] **D0 – Confirm.** Run T1 on master. Record the result. List all readers of `logger_buff` and the dump formats.
- [ ] **D1 – Decision LD1.**
- [ ] **D2 – New data source** (as LD1). *Accept:* T1 and T2 pass.
- [ ] **D3 – Remove the dead code.** *Accept:* the build is clean; the RAM and flash sizes are recorded.
- [ ] **D4 – Record.** *Accept:* T3 and T4 pass.

## 6. Files
`CM4/application/source/logger.c`, `CM4/application/header/logger.h`, `Common/header/adc_store.h` (read only), `Common/header/application_config.h`. Note: the spec adc_sdram_storage is active and owns the ADC store files. Start this spec after it is merged.
