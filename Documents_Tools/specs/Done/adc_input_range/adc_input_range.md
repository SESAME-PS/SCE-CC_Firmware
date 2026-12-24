# Spec: single-ended and differential input range of the ANA board ADC

**Status:** done 2026-12-17. R0–R5 are done. T6 passed in machine_task MB6 (2026-12-17). The `[DS] TCP` stack reading of 35 words free and the ADC Cal stack margin are misc_issues M3 and M4.

**Script move (2026-12-23):** `t_range.py` of this spec moved to `Documents_Tools/test_scripts/` (spec udp_streaming). Run the copy there; it writes its records into `logs/` of the current folder. The logs in this folder were made with the old copy.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first). Ask the user for the decisions **one at a time**, after the tests of R0, each with the test results that apply to it.

## 1. Problem

### 1.1 The hardware (schematic `Documents_Tools/SCE2-ANA18b_SCH_v1.1.pdf`)

- **Input switches (page 2).** Each of the 8 channels has one ADG1436 dual SPDT switch (U1–U8), then an 8.2 kΩ series resistor in each leg and a 1 nF capacitor across the legs, then the AD7606C-18 (U10) inputs `Vx+` / `Vx-`.

  | Switch | Pin | Connects to the ADC leg | Control |
  |---|---|---|---|
  | A | D1 → `ADCx+` leg | S1B = the input `ADCx+`; S1A = the common calibration line | IN1 = `ADC_CAL` (one line for all 8 channels) |
  | B | D2 → `ADCx-` leg | S2B = the input `ADCx-` (differential); S2A = AGND (single ended) | IN2 = `ADCx_SE` (one line for each channel) |

- **Calibration source.** U9A sets the common calibration line to the 2.5 V reference or to 0 V (`ADC_CAL_2.5V/0V`).
- **GPIO controller (page 4).** A TCA9555 (U24, I2C address 0x20, on the isolated I2C bus, `GPIO_INT` to the MCU):

  | Pin | Net | Firmware bit (`ana_board.h`) |
  |---|---|---|
  | P00 | `ADC_RST` | `ANA_GPIO_ADC_RST` (bit 0) |
  | P01–P07, P10 | `ADC1_SE`–`ADC8_SE` | `ANA_GPIO_ADC1_SE`–`ANA_GPIO_ADC8_SE` (bits 1–8) |
  | P11 | `ADC_CAL_2.5V/0V` | `ANA_GPIO_ADC_CAL_2V5_GND` (bit 9) |
  | P12 | `ADC_CAL` | `ANA_GPIO_ADC_CAL` (bit 10) |
  | P13–P15 | `DAC_RST`, `DAC_TC/SB`, `DAC_M/Z` | bits 11–13 |
  | P16, P17 | `GPIO_14`, `GPIO_15` | bits 14, 15 |

- **ADC range codes (AD7606C registers 0x03–0x06, 4 bits for each channel; `Common/header/ad7606c_settings.h`):** 0 ±2.5 V, 1 ±5 V, 2 ±6.25 V, 3 ±10 V, 4 ±12.5 V, 5 0–5 V, 6 0–10 V, 7 0–12.5 V (single ended); 8 ±5 V, 9 ±10 V, 10 ±12.5 V, 11 ±20 V (differential). Reset value: 3.

### 1.2 The firmware (master 9d480a9)

- The range of each channel is the parameter `AD7606_RANGE[8]` (`ds_sce2_cc_parameters.h:79`). CM7 programs it into the chip (`CM7/application/source/ad7606c.c`), and both cores scale with `ad7606c_volts_per_lsb()`.
- The input switches are raw bits of the **register** `ANA_GPIO_OUTPUTS`. The ANA board task (`ana_board.c`) writes them to the TCA9555 and publishes the accepted value in `ANA_GPIO_APPLIED`.
- Boot default of `ANA_GPIO_OUTPUTS`: 0x05FE = all `ADCx_SE` set and `ADC_CAL` set (`ana_board.h:53–57`).
- The calibration (`adc_cal.c:161`, `select_source()`) sets `ADC_CAL` to "route all eight inputs to the calibration source", and sets `ADC_CAL_2V5_GND` for 0 V.

### 1.3 Findings (each one needs the test of section 4 before a fix)

| ID | Finding |
|---|---|
| F1 | The input switches and the range code are not linked. An operator can set a differential range (8–11) with `ADCx-` on AGND, or a single-ended range (0–7) with a signal on `ADCx-`. Nothing checks it. |
| F2 | `ANA_GPIO_OUTPUTS` is a register, not a parameter. The input mode is not kept from boot to boot, and it is not in a parameter set. This is against the one-source rule (spec register_parameter_duplicates). |
| F3 | **Possible conflict on `ADC_CAL`.** The boot default sets `ADC_CAL`, and `adc_cal.c` says that a set `ADC_CAL` routes all inputs to the calibration source. If both are true, after each boot all 8 channels measure the calibration line, not the inputs. |
| F4 | The level of `ADCx_SE` that selects AGND is not confirmed (ADG1436 truth table and a board test). |

- **Goal:** the operator selects, for each channel, one input mode and range. The firmware sets the ADC range code and the input switch to agree, in a safe sequence, and keeps the setting in the parameter set.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | For each channel, the range code and the `ADCx-` switch always agree: codes 0–7 with `ADCx-` on AGND, codes 8–11 with `ADCx-` on the input. |
| R2 | The setting is a parameter: it stays from boot to boot and is saved and loaded with a parameter set. |
| R3 | A mode change uses a safe sequence and marks the channel readings as not valid until they settle. |
| R4 | A mode change of the loop channels (0 Vin, 1 Vout) is refused while the regulator runs. |
| R5 | The levels of `ADC_CAL` and `ADCx_SE` are confirmed on the board, and the boot default puts the inputs (not the calibration line) on the ADC. |
| R6 | The calibration works in each range, single ended and differential, and restores the switches after it. |
| R7 | The DSHub profile, `FEATURES.md`, REGRESSION and the tracker are updated. |

## 3. Decisions (asked one at a time, after R0)

| ID | Subject | Options |
|---|---|---|
| IR1 | Where the setting is kept | (a) **One parameter for each channel: the mode and range code 0–11 (the AD7606C code). The firmware derives the `ADCx_SE` switch from it** (recommended: one source, no mismatch possible). (b) Two parameters (mode, range) with a value check that refuses a mismatch. (c) Keep the raw register; only add a check. |
| IR2 | Who drives the switches | (a) **The ANA board task sets the SE bits from the parameter. The SE bits of `ANA_GPIO_OUTPUTS` become read-only; the register keeps the DAC and spare lines** (recommended). (b) Keep the SE bits writable, as a test override. |
| IR3 | Sequence of a mode change | (a) **Differential → single ended: first the switch, then the range code. Single ended → differential: first the range code, then the switch. Readings not valid until they settle. Refuse channels 0 and 1 while the regulator runs** (recommended). (b) No sequence; only a settle flag. |
| IR4 | Calibration | (a) **During a calibration, put `ADCx-` on AGND for each channel, keep its range code, calibrate each channel in its own range, then restore the switches** (recommended). (b) Calibrate only single-ended ranges. |
| IR5 | Levels and names | (a) **Confirm the levels of `ADC_CAL` and `ADCx_SE` on the board, then name the bits by their function (for example `ADCx_DIFF`), and correct the boot default if F3 is confirmed** (recommended). (b) Keep the names; only add comments. |
| IR6 | Default after boot (no stored set) | (a) **±10 V single ended on all channels, as today** (recommended). (b) A default for each channel from its use in the hardware. |

### 3.1 Decisions taken

| ID | Decision (date) | Note |
|---|---|---|
| IR1 | **(a)** 2026-12-16 | The existing parameter `AD7606_RANGE[8]` (code 0–11) is the one source. The firmware derives `ADCx_SE` from it: codes 0–7 single ended, 8–11 differential. No new parameter, thus `PARAMETERS_LAYOUT_VERSION` does not change. A differential input in a single-ended range is not possible. |
| IR2 | **(a), extended by the user** 2026-12-16 | The firmware drives all expander lines; no ANA board GPIO is writable from a register (also the DAC lines, for the future DAC work). The ANA board task sets the SE bits from `ADC_RANGE_APPLIED`. `ADC_RST`, `ADC_CAL` and `ADC_CAL_2V5_GND` are set only by the firmware (boot, the board power recovery, the calibration). The register view becomes read-only; the plan for R2–R5 gives the register change. |
| IR3 | **(a)** 2026-12-16 | Differential → single ended: the switch to AGND first, then the code. Single ended → differential: the code first, then the switch. Between the steps the channel is always "differential code, minus leg on AGND" (in specification, F6). The sequence runs in command 18 and at boot. The changed channels are marked not valid until they settle (the time is measured in R3). Command 18 and Load are already refused outside OFF and INTERLOCK on master, for all channels. |
| IR4 | **(a)** 2026-12-16 | During a calibration all `ADCx_SE` = 1 (minus leg on AGND); each channel keeps its range code and is calibrated in it. At the end the switches follow the range codes again. Limits: no offset on the unipolar codes 5–7 (as on master); a less accurate gain at ±20 V (2.5 V = 12.5 % of full scale). |
| IR5 | **(a')** 2026-12-16 (R0 changed the option: T1 shows the names are correct) | Keep the names; write the measured levels in the comments of `ana_board.h`. Boot default: `ADC_CAL` = 0 (inputs on the ADC), SE bits from the range codes of the active set, `ADC_CAL_2V5_GND` = 1 (idle calibration line at 0 V). |
| IR6 | **(a)** 2026-12-16 | The compiled default stays ±10 V single ended (code 3) on all channels (`AD7606C_SETTINGS_DEFAULT`). A stored set keeps its own codes. |

## 4. Tests

Run on the rig that has the ANA board, with a known DC voltage source (and a second source or a divider for differential inputs).

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Levels (F3, F4): known DC on `ADC3+` and on `ADC3-`; set each of `ADC_CAL`, `ADC_CAL_2.5V/0V`, `ADC3_SE` to 0 and 1 in turn; read channel 3 | the levels are not as the names say | the levels are known and recorded; the names and the comments agree |
| T2 | Boot default (F3): boot, then read all channels with known inputs | the channels read the calibration line | the channels read their inputs |
| T3 | Mismatch (F1): set a differential range with `ADC3_SE` on AGND, and a single-ended range with `ADC3-` on the input; known differential voltage | a wrong reading is accepted with no refusal or warning | the mismatch cannot be set (IR1) |
| T4 | Boot to boot (F2): set a mode, save the set, reboot, read the switches and the range | the switch setting is lost | the setting comes back with the set |
| T5 | Each of the 12 codes on one channel, known voltage | — | the reading is in the expected error of each range |
| T6 | Mode change on channel 0 or 1 while the regulator runs | the change is accepted | the change is refused |
| T7 | Calibration (commands 10 and 11) in one single-ended range and one differential range | — | both pass; the switches are restored |
| T8 | REGRESSION Base, Parameters, the ADC calibration | — | pass |

### 4.1 Results of R0 (master 9d480a9, 2026-12-16)

Setup: a 5 V source, floating, as a differential input on ADC7 (J1 B16 +, B17 −) = `REGS.ADC[6]`, switch bit `ADC7_SE`. The other inputs have no source. Machine state OFF. Script `t_range.py`; logs `logs/r0_t1.txt` to `logs/r0_t4.txt`. Build: CM7 2 warnings, CM4 40 (clean build).

| Test | Result | Finding |
|---|---|---|
| T2 | After a boot (`ANA_GPIO_APPLIED` 0x05FE) all 8 channels read 2.500–2.502 V: the calibration line. Clear `ADC_CAL`: the open channels read 1.90–1.95 V; clear `ADC7_SE` too: ADC7 reads 5.051 V. | **F3 confirmed** |
| T1 | `ADC_CAL` = 1 puts the calibration line on all 8 channels. `ADC_CAL_2V5_GND`: 0 = 2.5 V, 1 = 0 V. `ADC7_SE` = 0: ADC7 reads the source (5.051 V); `ADC7_SE` = 1: the source is disconnected, ADC7 reads the open-leg level (1.948 V). With `ADC_CAL` = 1: `SE` = 1 gives 2.502 V / 0.000 V, `SE` = 0 gives 0.151 V / −1.927 V (the open `ADC7-` leg). | **F4: the levels agree with the names** (`ADCx_SE` = 1 is single ended). Only the boot default is wrong. |
| T3 | Code 9 (±10 V differential) with `ADC7_SE` = 1: command 18 OK, `ADC_CONFIG_STATUS` 1 (OK), `WARNINGS` 0, reading 2.004 V (source 5.05 V). Code 3 (±10 V single ended) with `ADC7_SE` = 0: also accepted, reading 5.048 V. Reference: code 9 with `SE` = 0: 5.051 V. | **F1 confirmed**: a mismatch is accepted with no refusal and no warning. |
| T4 | `ADC7_SE` cleared (0x057E), Save into set 6 (status 2), Load set 6 (status 4): the register stays 0x057E. After a reset (command 255): `ANA_GPIO_OUTPUTS` 0x05FE, ADC7 reads 2.502 V. | **F2 confirmed**: the switch setting is lost at each boot and is not in the set. |

Other results:

- **F5.** An input leg with no source floats at about 1.94 V (not 0 V). A disconnected leg is not a zero reading.
- **F6.** In all ranges the chip measures V+ − V− (code 3 with `SE` = 0 read the full 5.048 V). Thus a mismatch gives a wrong reading only because of the switch: a differential code with `ADCx-` on AGND loses the minus input.
- **F7.** The active set 0 has `AD7606_RANGE` = 9 (differential) on all 8 channels, but the boot sets all `ADCx_SE` = 1: on master the board starts with a mismatch on every channel.
- **Open item: T6 is blocked.** To run the regulator, T6 needs command 2 or 3, and on master these stop CM4 (machine_task fault A). T6 stays in this spec as an open test; it is also machine_task MB6.
- **Settle time** (`t_range.py settle`, `logs/r0_settle.txt`). SE → differential: the reading goes to 5.047 V within one sample (< 5 ms) after the expander applied the switch (80 ms after the write: the 100 ms task poll). Differential → SE: the disconnected leg floats and never settles (1.63–2.29 V). The "not valid" time after a switch change is set to 100 ms.
- **F8 (T7 before, `logs/r0_t7.txt`).** Calibration with ADC7 at code 9 and `ADC7_SE` = 0 (differential, as master permits): command 10 ends DONE_LIMITS, ADC7 trims at their limits (offset 2 → 127, gain 7 → 63); after the calibration ADC7 reads 5.321 V for 5.048 V (+5.4 %). Command 11 cannot repair it (DONE_LIMITS). Cause: the calibration does not put `ADCx-` on AGND. The Load of set 0 and command 18 restored the trims.
- During the idle time after T4, the ANA board I2C had 3 errors and 3 recoveries (`WARNINGS` bit 8 latched, `ANA_I2C_STATUS` 0). Not caused by this spec; reported to the orchestrator.
- Set 6 was empty before T4 (`PARAMS_SETS_VALID` 0xA7). It now holds the test copy (0xE7). Set 0 is active again.

### 4.2 Results after the fix (branch ana/adc-input-range, 2026-12-16)

Same setup as R0. Logs `logs/after_t*.txt`; the build of each run is the build of this branch on that date.

| Test | Before (master) | After |
|---|---|---|
| T1 | levels measured (4.1) | `ana_board.h` gives the measured levels; the names agree (review) |
| T2 | all 8 channels read 2.50 V (calibration line) after a boot | `ANA_GPIO_APPLIED` 0x0200 (`ADC_CAL` 0, line at 0 V, all channels differential as set 0 requires); ADC7 reads 5.051 V |
| T3 | a mismatch is accepted (code 9 with `ADC7_SE` = 1 reads 2.00 V for 5.05 V) | the switch follows each code (3, 9, 0, 11, 9): `ADC7_SE` 1 for codes 0 and 3, 0 for codes 9 and 11; code 9 and 11 read 5.050 / 5.052 V. A write to `ANA_GPIO_APPLIED` is refused (status −5); `ANA_GPIO_OUTPUTS` does not exist. |
| T3 sequence (IR3) | — | Diff → SE: `ADC7_SE` = 1 at 7 ms, the code changes at 11–15 ms. SE → diff: the switch follows the chip within 6–9 ms after command 18 (first version of the code: 100 ms, at the next poll; see below). `ADC_INPUT_SETTLING` is set from the request until 100 ms after the switch. |
| T4 | the switch setting is lost at each boot | code 3 saved in set 6, reset: code 3 and `ADC7_SE` = 1 (0x0280) come back; Load of set 0 and command 18: code 9, `ADC7_SE` = 0, 5.051 V |
| T5 | — | `logs/after_t5.txt`. Codes 0–7 (source minus on AGND): 2.501 (code 0, clips), 5.002 (1, clips), 5.044 (2, 3, 4), 5.002 (5, clips), 5.015 (6), 5.008 (7) V, `ADC7_SE` = 1. Codes 8–11 (floating differential source): 5.002 (8, clips), 5.047, 5.048, 5.049 V, `ADC7_SE` = 0. Codes 6 and 7 are 0.6–0.7 % low: the trims of set 0 come from a calibration at code 9; a range change needs a new calibration (T7). The first two runs had a wiring fault (notes in the log). |
| T6 | — | **open**: needs the regulator in a running state; commands 2 and 3 stop CM4 on master (machine_task fault A). Moved to machine_task MB6. |
| T7 | code 9: DONE_LIMITS, trims 127 / 63, ADC7 5.321 V for 5.048 V (+5.4 %), 21 s | code 9: commands 10 and 11 DONE, trims 1 / 7, ADC7 5.047 V; code 3: both DONE; `ANA_GPIO_APPLIED` restored after each run (0x0200, 0x0280); a run takes 4.5 s + 2.0 s |

**T8 (REGRESSION, `logs/t8.txt`, `logs/b3_*`):**

| Check | Result |
|---|---|
| B1 | clean build (all `*.o` deleted): CM7 2, CM4 40 warnings, the same as master. Sizes against master 9d480a9: CM4 text +592 B, data +36 B, bss +40 B; CM7 the same |
| B2 | 100 of 100 pings |
| B3 | worst-case run from a fresh boot (`logs/b3_stackrun.csv`) and N5: every task ≥ 25 % free. `[A] ANA Board` 65 of 160 words free after the run, 55 (34 %) after N5. `[A] ADC Cal` 48 of 192 (25.0 %; before 51): at the limit of the rule. Main stack 660 of 1536 B free (43 %). **Command 18** (never in the B3 run; `stack18.sh`, `logs/stack18.txt`): 39 range changes from a fresh boot leave `[DS] TCP` 69 of 192 words free on the branch, 82 on master (the switch wait costs 13 words; 36 % free). **Not explained:** once, after the T5 runs and the wiring changes, `[DS] TCP` showed 35 words free (18 %, `logs/b3_after_cmd18.txt`); not reproduced with command 18, the T5 sequence, p2.py or P3 (69–80 free). Reported as an open item. |
| N5 | 30 minutes: no halt, 0 errors, 0 % ping loss (358 532), minimum free heap 121 360 B, 0 malloc and 0 network buffer failures |
| B4 | `FAULT_TEST`, `TESTING`, `STACK_OVERFLOW_TEST` 0; `NI_TEST` not defined |
| B5 | `FW:CRASH`: 6 records, the same as before this spec. `WARNINGS` bit 8 (ANA I2C) is latched: 3 I2C errors during the wiring changes of T5 (also seen on master during R0, 4.1). Bits 10 and 11 clear |
| A1 | ADC7 reads the source as on master (5.05 V). The other channels differ by design: on master they read the calibration line after a boot (F3) |
| A2 | T7: commands 10 and 11 DONE in code 3 and in code 9 |
| A3 | `ADC:STORE` after 45 minutes: RUNNING, 0 blocks dropped, 0 MDMA errors, 0 bad headers, 0 gaps |
| A4 | not run: the CM7 code is not changed (same size; only an inline function in a shared header) |
| A5 | not run: the regulator needs the power stage and a running state (machine_task fault A on master) |
| P1 | T4: a code saved in a set comes back after a reset |
| P2 | `p2.py`: 0 failures; a write to `ANA_GPIO_APPLIED` is refused (−5) |
| P3 | TCP CLI: select set 6, Save (2), Load (4), active 6; select 0, Load (4), active 0 |

Notes:

- The first version of the code switched a channel to differential only at the next 100 ms poll, and `ADC_INPUT_SETTLING` was 0 in that time (T3 trace, `logs/after_t3.txt`, first run). Fixed: a channel whose switch does not yet agree with its requested code is marked settling, and the task polls every 5 ms for at most 1 s after a request. The temperature and the retry periods count only full poll periods.
- In the T3 trace the register `ADC_RANGE_APPLIED` changes some milliseconds after the switch. This register is a copy that the supervisor makes every 50 ms. The ANA board task reads `SHARED.adc_range_applied`, which CM7 writes only after the chip programming verified (`CM7/application/source/ADC.c`). Thus the switch always follows the code in the chip.

## 5. Targets

- [x] **R0 – Confirm.** Run T1–T4 on master. Record the results. *Done 2026-12-16, section 4.1.*
- [x] **R1 – Decisions** IR1–IR6, one at a time. *Done 2026-12-16, section 3.1.*
- [x] **R2 – Parameter and value check** (IR1, IR6). *Accept:* T3, T4. *Done 2026-12-16: `AD7606_RANGE` is the one source; `ad7606c_validate()` already refuses codes above 11.*
- [x] **R3 – Switches from the parameter, with the sequence** (IR2, IR3, IR5). *Accept:* T1, T2, T5, T6. *Done 2026-12-16; T6 open (machine_task MB6).*
- [x] **R4 – Calibration** (IR4). *Accept:* T7. *Done 2026-12-16.*
- [x] **R5 – Records.** DSHub profile (a list of mode and range for each channel), `FEATURES.md`, REGRESSION, the tracker. *Accept:* T8; the profile check passes. *Done 2026-12-16: profile 96 registers, 125 parameters, 24 commands, check passes; REGRESSION A2 changed, A6 new.*

## 6. Files

`CM4/application/source/ana_board.c`, `CM4/application/header/ana_board.h`, `Common/header/ad7606c_settings.h`, `CM4/application/source/ad7606c_params.c`, `CM4/application/source/adc_cal.c`, the parameter and register files (`ds_sce2_cc_parameters.h`, `ds_sce2_cc_registers.h`, the descriptions csv, `registers.c`, `parameters.c`, `value_check.c`), `CM7/application/source/ADC.c` (only if the scale path changes), `Documents_Tools/dshub/sce2_profile.rs` and the generated profile, `Documents_Tools/features/FEATURES.md`, `Documents_Tools/specs/REGRESSION.md`. Scripts and `logs/` in this folder.

**Note:** a new parameter changes the stored parameter layout (`PARAMETERS_LAYOUT_VERSION`). Old sets must still load (see parameter_sets_qspi).

## 7. Changes (branch ana/adc-input-range)

| File | Change |
|---|---|
| `Common/header/ad7606c_settings.h` | the code also selects the input switch; `ad7606c_range_is_differential()` |
| `CM4/application/header/ana_board.h`, `source/ana_board.c` | measured levels in the comments; boot value 0x03FE; the task derives the outputs from the range codes and the calibration (`ana_board_target()`); `ana_board_request_ranges()`, `ana_board_set_calibration()`, `ana_board_wait_applied()`; `ADC_INPUT_SETTLING`; fast poll while a switch waits for CM7 |
| `CM4/application/source/ad7606c_params.c`, `header/ad7606c_params.h` | command 18 and the calibration set the switches before the request to CM7 |
| `CM4/application/source/adc_cal.c` | the calibration source through `ana_board_set_calibration()`; all `ADCx-` on AGND during a run; no register write |
| `CM4/Core/Src/main.c` | the boot codes go to the ANA board task |
| `ds_sce2_cc_registers.h`, the descriptions csv, `registers.c` | `ANA_GPIO_OUTPUTS` (RW) removed; `ADC_INPUT_SETTLING` (RO) added after `ANA_GPIO_APPLIED`: the RO registers after it and the RW registers before `REGULATOR_ENABLE` move up by 1. `ds_sce2_cc_parameters.h`: comment only; `PARAMETERS_LAYOUT_VERSION` not changed |
| `Documents_Tools/dshub/sce2_profile.rs`, `SCE2-CC_1.dshub-profile` | "ADC board lines" from `ANA_GPIO_APPLIED`; the two calibration dropdowns removed; "Input settling" matrix; range names SE / Diff |
| `FEATURES.md`, `REGRESSION.md`, `SPECS_TRACKER.md` | records |

**machine_task MB6 (2026-12-17):** pass. In ON (the CM7 loop runs), ADC configure (18) and Load Parameters (8) are refused, and the ADC ranges do not change ([machine_task](../../Pending/machine_task/machine_task.md), 6.1). T6 is done.
