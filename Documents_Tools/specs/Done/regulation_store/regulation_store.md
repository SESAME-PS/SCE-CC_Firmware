# Spec: voltage-loop values in the ADC store

**Status:** Done 2026-12-27 (merged 2026-12-22). No test remains, see section 9. Branch `adc/regulation-store`.

User request (2026-12-20): "store the regulation values (error, integrator output, proportional output, feedforward output and filtered measurements, etc.) into the external RAM along with the ADC values."

Based on [adc_sdram_storage](../../Done/adc_sdram_storage/adc_sdram_storage.md), which stored the ADC readings only.

## 1. Problems (master 4e86d04)
The voltage loop runs in the ADC interrupt, every M readings. It wrote its values only to `SHARED`, as the newest value.

| # | Problem | Test |
|---|---|---|
| P1 | No history. CM4 copies `SHARED` to the registers at about 100 Hz, but the loop runs at 12 to 48 kHz. | T1 |
| P2 | No time alignment. No value tells which ADC reading an iteration used. | T1 |
| P3 | No consistent set. A read can mix the values of two iterations. | T2 |

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | The SDRAM keeps the loop values next to the ADC reading that they belong to. |
| R2 | All loop values of a row come from one iteration. |
| R3 | It works for each M. M can change from run to run (user, 2026-12-20). |
| R4 | While the loop is off, the filtered `vin` and `vout` continue, and the other loop values are 0. |
| R5 | The interrupt never waits. The CPU does not copy the blocks. A lost block is counted. |
| R6 | The cost stays in the limits of section 4. The regulation does not change. |
| R7 | Keep it simple: no code, field or flag that repeats what the data already shows (user, 2026-12-20 and 2026-12-22). |

## 3. Design: one store
One row = one ADC reading and the loop values at that reading. `vin` and `vout` are new in each row (user, 2026-12-22: measure them once, in one place). The other loop values stay the same until the next regulation sample.

| Part | Layout (`Common/header/adc_store.h`) |
|---|---|
| Row, 64 B | 8 ADC counts, then `vin`, `vout`, `vout_ref`, `proportional`, `integrator`, `feedforward`, `duty`, `flags` |
| Block, 16 064 B | header (64 B) + 250 rows |
| Header | magic, sequence, first sample (u64), ADC rate, ADC configuration count, dropped blocks |
| Ping-pong | 2 blocks in AXI SRAM at 0x2407_8000, then the control area (32 KB in total) |
| Ring | 480 slots of 16 KB in SDRAM at 0xC008_0000 (7.5 MB). Readable: 479 blocks = 2.495 s at 48 kHz |

**One ADC interrupt:**
1. `ADC.c`: write the 8 counts into the row, publish `live_pos`, run the filters.
2. `regulator.c`: measure `vin` and `vout`. Every M readings, run the loop with them, or set the loop terms to 0 if it is off. Copy the loop values into the row.
3. `ADC.c`: after the last row of a half, call `adc_store_block_full()`. It writes the header and starts one MDMA copy.

The MDMA interrupt then publishes the slot. `ADC:STORE FREEZE` sets one field, `ctrl.freeze`; CM7 follows it at the next block.

**How to read it:**
- error = `vout_ref` − `vout` of a regulation sample: the same float32 operation as in `controller.c`, so it is exact.
- M is the number of rows between two regulation samples.
- `flags`, 0 while the loop is off:

| Bits | Flag | Meaning |
|---|---|---|
| 0 | `ROW_FLAG_REGULATION` | regulation sample: the loop ran on this reading |
| 1 | `ROW_FLAG_LOOP_ON` | the loop is on |
| 2 | `ROW_FLAG_DUTY_MIN` | the duty is at its lower limit |
| 3 | `ROW_FLAG_DUTY_MAX` | the duty is at its upper limit |
| 8–11 | `ROW_REF_SOURCE` | source of the setpoint: 0 = `V_PS_SETPOINT`; 1–6 = waveform generator, the value of `WAVEFORM_MODE` |

- A lost or frozen block: a gap in `sequence`.

**Memory that moved:** `SHARED` 0x2407_B000 → 0x2407_7000, so that the free AXI area stays in one piece. `AXI_FREE` 488 → 472 KB. CM4 `.sdram` 1 MB → 512 KB (4 B used). CM7 has no SDRAM area any more (0 B were used); a reference to an object in its `.sdram` stops the link.

## 4. Decisions of the user
| Date | Decision |
|---|---|
| 2026-12-20 | First plan approved: a second store for the loop values, with its own ring and MDMA channel. |
| 2026-12-20 | The first cost limits (regulator + 40 cycles) were replaced by the limits below. |
| 2026-12-20 | "Too many flags … keep it simple stupid." |
| 2026-12-22 | `vin` and `vout` are measured once for each ADC reading, before the loop decision, not in two places. |
| 2026-12-22 | A flags word in each row, with the source of the setpoint, the regulation sample mark and more. It replaces the iteration counter, so the row stays 64 B. |
| 2026-12-22 | **One store** in place of two. The history of the ADC readings goes from 4.0 s to 2.5 s. The layout change breaks the udp_streaming code that is not merged yet; the user accepts this. |

**Cost limits** (CM7 cycles, against a master profiling build at the same M, loop on at 1.0 V):

| Site | Limit |
|---|---|
| regulator | mean + 215; worst + 175; worst elapsed + 175 |
| whole ADC interrupt (`dma1_s0`) | mean + 190; worst elapsed + 360 |
| `sample_publish`, `adc_filter` | not higher |
| block copy | below 10 % of a block (520 µs) |

**The first design (two stores)** was built and tested on 2026-12-20. It worked at M = 1, 2 and 4, but each loop iteration cost 207 cycles more, and `adc_store_cm7.c` grew from 251 to 489 code lines. It is replaced and not in the repository.

## 5. Tests and results
Supply 6.0 V, loop at 1.0 V. Scripts in section 7, logs in `logs/`. "Before" is master (build e133d39, the same code as 4e86d04), 2026-12-20. "After" is this branch, 2026-12-22.

| # | Test | Before | After | Pass |
|---|---|---|---|---|
| T1 | What a user can see of the loop (`rs_live.py t1`) | 95 different values/s of 24 000 iterations/s: 1 in 252; no sample number | each regulation sample is in the ring, in the row of its reading | yes |
| T2 | Consistent sets | 91 of 1 000 register sets mixed (9.1 %, up to 1.54 mV) | `duty` = clamp(ff + P + I) bit for bit, and one `kp`, in all regulation samples: 59 875 (M = 2), 119 750 (M = 1), 29 937 (M = 4) | yes |
| T4 | Continuity of 479 blocks | — | no gap; one M in the capture | yes, at M = 1, 2, 4 |
| T5 | Alignment: the filter computed again on the host from the ADC counts | — | the same bits as `vin` and `vout` in each of 114 749 rows; different at ± 1 row | yes, at M = 1, 2, 4 and through a stop |
| T6 | Interrupt cost | see below | see below | yes, with note 1 |
| T7 | Block copy | 60 µs (8 000 B), longest 283 µs | 120 µs (16 064 B); longest 120 µs in the 10-minute run; longest 523 µs while CM4 read the ring | 3 µs over; accepted, note 2 |
| T8 | Drop path (`rs_drop.sh`, `m_copy_busy` forced over SWD) | — | 214 blocks dropped and counted; then the store continues, 0 bad headers | yes |
| T9 | Freeze and re-arm | — | the ring stops; 1 gap after the re-arm; 0 gaps after one turn of the ring | yes |
| T10 | Loop off, and a stop | — | off: `vin` and `vout` live, the others 0. One change on → off in the capture | yes |
| T12 | Flags | — | sine 1.0 ± 0.1 V: source 1 in all 59 875 samples. 0.2 V: duty minimum in all samples (0.30 V at the output). 1.0 V: source 0, no limit. Loop off: 0 | yes; the duty-maximum flag was not tested on the board, because it needs about 5.7 V at the output |
| T11 | Regulation, 600 s (REGRESSION A5) | mean 0.999999 V, sd 0.544 mV, 0.99819 to 1.00148 V; 0 underruns, 0 interlocks | mean 0.999999 V, sd 0.233 mV, 0.99892 to 1.00072 V; 0 underruns, 0 interlocks; 0 blocks lost | yes; note 3 |

**T6, mean / worst / worst elapsed, 120 s each** (logs `r1_t6_*`, `t13_m1_t6_prof_master_*`, `s7_t6_*`):

| Site | Master, M = 2 | Branch, M = 2 | Master, M = 1 | Branch, M = 1 | Largest increase | Limit |
|---|---|---|---|---|---|---|
| regulator | 297.1 / 356 / 445 | 247.9 / 333 / 418 | 297.0 / 360 / 447 | 252.6 / 311 / 399 | − 44 / − 23 / − 27 | + 215 / + 175 / + 175 |
| `dma1_s0` | 846.5 / 1 292 / 1 381 | 938.0 / 1 367 / 1 454 | 1 055.8 / 1 298 / 1 385 | 1 112.6 / 1 373 / 1 462 | + 91 / + 75 / + 77 | + 190 / — / + 360 |
| `sample_publish` | 155.1 / 189 | 158.2 / 188 | 155.2 / 189 | 158.2 / 188 | **+ 3.1** / − 1 | not higher |
| `adc_filter` | 125.0 / 153 | 130.0 / 150 | 125.0 / 125 | 130.0 / 158 | **+ 5.0** / + 33 | not higher |

**Notes:**
1. `sample_publish` and `adc_filter` are 3 and 5 cycles (6 and 10 ns) above master on the mean. The filter code did not change; the compiler uses the registers of this function in a different way. The worst case of `adc_filter` changes from run to run (master 125 and 153, branch 130 to 159). **Accepted by the user 2026-12-22.**
2. The copy is long only while CM4 reads the ring (`ADC:STORE`, a capture check). A block is lost only when a copy takes longer than 5 200 µs. **Accepted by the user 2026-12-22.**
3. The standard deviation is smaller than on 2026-12-20. This spec did not change the loop, so the cause is probably the supply or the environment. It was not examined.

## 6. Finding F1: `MODULATOR_UNDERRUNS` counts false underruns (on master too)
- **Seen:** 12 and 25 underruns in two profiling runs of an earlier state of this branch. Also 1 to 3 in some later runs of this branch, and 13 in the profiling run at M = 1. The 10-minute run of the final build shows 0.
- **Cause:** `PWM_CheckModulatorProgress()` (`pwm.c:234`) expects 10 PWM periods between two iterations (M = 2). It runs at timer count 1 670 to 1 802 of 2 000, near the end of a period. If the interrupt comes a little later, one iteration sees 9 periods and another sees 11. The 9 is counted; the 11 is ignored.
- **Proof** (`logs/s2_underrun_exp*`): normal builds of master and of this branch: 0 underruns, 0 surplus periods. With a delay of 290 cycles before the check: 151 underruns and 148 surplus periods in 30 s (read one after the other). So no period was lost in this run.
- **The rare ones** (1 to 3 in a run) were not caught with the counters: 14.5 million checks in 600 s gave 0 underruns, but the latest check was at count 1 974 of 2 000 (`s7_underrun_exp_a5_*`). A slightly later one gives a false underrun.
- **Not fixed here:** the orchestrator has the finding for its own item.

## 7. Scripts
| Script | Use |
|---|---|
| `rs_live.py on / off / state / set / sine / t1 / t2 / a5` | loop start and stop at 1.0 V, the setpoints of T12, T1, T2 (before), A5. Datastream over UDP, because the TCP server takes one client |
| `rs_ring.py CM7.elf [DIR] [--offline]` | reads a frozen store over SWD and checks T2, T4 and T5 |
| `rs_drop.sh CM7.elf` | T8 |
| `rs_adc.py` | mean of `REGS.ADC` (REGRESSION A1) |
| `rs_mset.py` | saves another M in parameter set 4 and loads a set. A Save (9) does not change the boot set; a Load (8) does |

## 8. Merge check
Build of this branch on master 4e86d04, 2026-12-22. Lists: Base, ADC, Memory layout, C1 and N5.

| # | Result |
|---|---|
| B1 | Clean full build: CM7 2 and CM4 40 warnings, the same as master. Text: CM7 36 044 → 35 668 B, CM4 229 484 → 229 372 B. CM4 RAM + 728 B. Code lines: `adc_store_cm7.c` 251 → 104 |
| B2 | 100 of 100 pings |
| B3 | Boot: no error counter above 0; minimum free MSP 676 of 1 536 B (44 %). `stackrun.py` (S0, T1, T2a, T3a, T3b, T3c, T3e, T3h, N5): each task has at least 25 % free, except `[A] ADC Cal` with 22.9 %, the same as on master (misc_issues M4). S0 to T3h ran on the build before the flags |
| B4 | All test switches off. `ADC_STORE_TEST_OVERRUN` is removed |
| B5 | No new crash record (10 old ones); `WARNINGS` 0 |
| B6 | CM7/CM4 tick ratio 1.0000 |
| A1 | `REGS.ADC` the same as before the flash, within 0.6 mV |
| A2 | Commands 10 and 11: DONE with ADC7 at code 3 and at code 9; `ANA_GPIO_APPLIED` the same before and after (build before the flags) |
| A3 | After the 30-minute stress test: RUNNING, 383 202 blocks, 0 dropped, 0 MDMA errors, no gap |
| A4 | T6, with note 1 |
| A5 | T11 |
| A6 | Not run (open item) |
| M1 | Both maps: `.shared_data` 0x2407_7000, `.adc_store` 0x2407_8000, CM4 `.sdram` 0xC000_0000; the ASSERTs pass |
| M2 | Memory map refreshed. The heap diagram did not change: no task, stack, heap or network change |
| C1 | `help`, `sys-stats`, `task-stats`, `ADC:STORE` on the USB console and the TCP CLI: complete |
| N5 | 30 minutes: 0 errors, 0 of 359 107 pings lost, minimum free heap 120 856 B, 0 network buffer failures |
| — | Host test of the waveform generator: 1 969 checks pass |

## 9. Open items
- **The duty-maximum flag** (`ROW_FLAG_DUTY_MAX`) was not tested on the board: it needs about 5.7 V at the output (T12). **Tested 2026-12-27, pass:** setpoint 5.9 V for 3 s, duty 0.95, output 5.65 V. The flag was set in all 144 480 samples at 0.95 duty and in no other sample ([interlock_review](../../Pending/interlock_review/interlock_review.md) section 7.12, `logs/pending_ana_dmax_flags.txt` there).
- **REGRESSION A6** did not run before the merge: there was no source on ADC7 (user decision 2026-12-17). **Run 2026-12-27, pass, on hardware input ADC8** (the user connected a floating battery there, not to ADC7, and accepted this result for A6 on 2026-12-27): see [udp_streaming](../udp_streaming/udp_streaming.md), `logs/a6_adc8_2026-12-27.txt` there.
- **T3d and T3g of `stackrun.py`** were not run: they write a parameter set and a firmware image, and this spec does not change that code. **Run 2026-12-27** ([interlock_review](../../Pending/interlock_review/interlock_review.md) section 7.12, B3).
- **With a stream subscriber:** measure the block copy time again after udp_streaming is merged (request of the orchestrator). **Measured 2026-12-27:** last copy 120 µs; the longest was 383 µs before the stream and did not rise in 3 minutes of a 16-channel stream with the loop on. 0 blocks dropped.
- **Parameter set 4** holds the test values (M = 1). It was empty before; no set is empty now.
- `Done/register_parameter_duplicates/t_dup.py` has the old address of `SHARED`.
