# Spec: start the RTC of the STM32H747

**Status:** Done (merged 2026-12-24; the last tests T4, RT1 and RT2 passed and the user closed the spec on 2026-12-27). K0–K4 done. The spec [rtc_timestamps](../rtc_timestamps/rtc_timestamps.md) uses this RTC (Done 2026-12-27).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

- **Facts (master 0677eb8):**
  - The RTC is not on. `HAL_RTC_MODULE_ENABLED` is commented out in `CM4/Core/Inc/stm32h7xx_hal_conf.h:70` and in `CM7/Core/Inc/stm32h7xx_hal_conf.h:70`. The `.ioc` (`SCE-CC_Firmware.ioc`) has no RTC.
  - No low-speed clock is set up. The pins PC14 and PC15 (RCC_OSC32_IN and RCC_OSC32_OUT) are not assigned in the `.ioc`. `SystemClock_Config()` (`CM4/Core/Src/main.c:632`) sets only the HSE (bypass, PH0) for PLL1.
  - It is not known if the board has a 32.768 kHz crystal on PC14/PC15, or a supply on VBAT. The repository does not show it. Target K0 tests it on the board.
  - The firmware has no wall-clock time (the users are listed in the spec `rtc_timestamps`): `get_fattime()` returns 0 (`CM4/FATFS/App/fatfs.c:50`), the SD logger writes a fixed date (`CM4/application/source/sdcard_logger.c:35`), and a crash record has only the uptime (`Common/header/crash_record.h:75`).
- **Goal:** the RTC runs from a precise clock, keeps the time through a reset and a firmware update, and the operator can set and read the date and time (UTC). CM7 and the regulation do not change.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | The RTC runs from the clock of decision RT1. Its rate against a host clock is 1.0000 ± 0.00005 (± 50 ppm) for the LSE. |
| R2 | The time stays correct through a reset (pin, software, command 255) and through a firmware update with a bank swap. The boot code does not set the RTC again when it already runs with a valid time. |
| R3 | If the board has a VBAT supply, the time stays correct through a power cut. If not, the time becomes "not set" after a power cut (R5). |
| R4 | The operator sets the date and time (UTC, UNIX seconds) and reads it, through the interfaces of decision RT2. A set needs the control interface, like a register write. |
| R5 | A status shows the RTC state: running, the clock source, and whether the time is valid or not set (decision RT3). |
| R6 | CM4 owns the RTC (decision RT4). The CM7 regulation, the ADC interrupt and the CM7 tick do not change (REGRESSION A4, A5, B6). |
| R7 | The `.ioc` and the code agree, so a CubeMX code generation does not remove the RTC set-up (decision RT5). |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| RT1 | Clock of the RTC | (a) **The LSE crystal, 32.768 kHz** (recommended, if K0 confirms that the board has it: about ± 20 ppm, and it runs on VBAT). (b) The LSI, about 32 kHz ± 5 % (minutes of error each day). (c) The HSE divided (precise, but it stops when the main power goes off). |
| RT2 | How to set and read the time | (a) **Both:** a read/write register pair with the UNIX time and a system command "set time" (for DSHub and the datastream), and the console commands `RTC:SET` and `RTC:GET` (recommended). (b) Only the register and the command. (c) Only the console. |
| RT3 | Time lost (backup domain without power) | (a) **A status register `RTC_STATUS`** (running, source, valid/not set); not a latched warning (recommended: a lost time is a state, not a fault). (b) A WARNINGS bit, which only the operator Reset clears. |
| RT4 | Owner | (a) **CM4 sets up the RTC and owns it; CM7 does not use it** (recommended). (b) Both cores use it. |
| RT5 | Code | (a) **Change the `.ioc` (RTC on, LSE pins) and keep the generated code the same as CubeMX makes it** (recommended). (b) Code by hand only. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T0 | On master: read `RCC->BDCR` (LSEON, LSERDY, RTCEN, RTCSEL) and the RTC registers over SWD | RTCEN 0, no clock source | — |
| T0b | Test build (never committed): turn on the LSE and wait for `LSERDY` (5 s time-out). Measure the start time. Read `PWR->CR3` and the VBAT state (`HAL_PWREx_GetVBATLevel` or the VBAT ADC channel, if used) | — | Records: the LSE starts, or not; the VBAT state. Decides RT1 |
| T1 | RTC rate: read the RTC time and the host time at the start and after 10 minutes | — | 1.0000 ± 0.00005 (LSE) |
| T2 | Set the time over the datastream (register and command) and over the console; read it back | no interface | the read time is the set time ± 1 s; a set without control is refused |
| T3 | Reset: pin reset, command 255, `NVIC_SystemReset`, and a firmware update with a bank swap (`fw_update.py --apply`) | — | the time is still correct ± 1 s, and the status stays "valid" |
| T4 | Power cut by the operator (about 10 s) | — | recorded: the time kept (VBAT) or the status "not set" |
| T5 | REGRESSION Base, A1, A4, A5, B6 (CM7 tick), N1–N5, the firmware update (T3 above), the stack run (B3) | — | pass, no new warnings, CM7 unchanged |

## 5. Targets

- [x] **K0 – Confirm.** (2026-12-23) T0 and T0b on master and a test build. Record the LSE and VBAT results.
- [x] **K1 – Decisions** (2026-12-23; RT1 changed to the LSE in bypass mode after F2) RT1–RT5, with the K0 results.
- [x] **K2 – RTC set-up.** (2026-12-24; T1 +4.8 ppm, T3 ≤ 3 ms) `.ioc`, `SystemClock_Config()` (LSE), the RTC initialization on CM4 with a check of the backup domain at boot (do not reset a running RTC). *Accept:* T1, T3.
- [x] **K3 – Set and read.** (2026-12-24, T2 pass; 2026-12-27, T4 pass) The registers, the system command and the console commands of RT2, and the status of RT3. *Accept:* T2, T4.
- [x] **K4 – Records.** (2026-12-24; T5 pass for the checks that the home rig can run) The tracker, `FEATURES.md`, the datasheet (registers, command, console commands, status), the DSHub profile builder `Documents_Tools/dshub/sce2_profile.rs` (the register numbers move), REGRESSION (a new RTC check). *Accept:* T5.

## 6. Files

`SCE-CC_Firmware.ioc`; `CM4/Core/Src/main.c`, `CM4/Core/Inc/stm32h7xx_hal_conf.h` (and the generated RTC files if CubeMX makes them); a new `CM4/application/source/rtc_time.c` and `CM4/application/header/rtc_time.h`; the register table (`ds_sce2_cc_registers.h`), the system commands (`apptypes.h`), `application_commands.c`; `Documents_Tools/dshub/sce2_profile.rs` (run it, do not edit the JSON by hand); the datasheet, `FEATURES.md`, `REGRESSION.md`. Scripts: use `Documents_Tools/scripts/` and `Documents_Tools/test_scripts/` first; scripts for this spec only and `logs/` in this folder.

**Shared files:** the `.ioc`, `CM4/Core/Src/main.c`, the register table (all register numbers after the new ones move).

## 7. Results

### K0 – Confirm (2026-12-23, master a933bc0)

New shared script `Documents_Tools/scripts/rtcstate.sh`: it reads and decodes `RCC_BDCR`, `RCC_CSR`, `RCC_RSR`, the RTC APB clock enables, `PWR_CR1/CR2/CR3` and the RTC registers over SWD, with no halt.

| Test | Result | Log |
|---|---|---|
| T0 (master) | `RCC_BDCR` 0x00000000: LSE off, `RTCSEL` 0 (no clock), `RTCEN` 0. The RTC registers have their reset values (`DR` 0x2101, `ISR` 0x07, `PRER` 0x007F00FF). **The problem is confirmed.** | `logs/t0_master.txt` |
| T0b (test build, not committed) | `LSERDY` 717 ms after `LSEON` (crystal mode, drive medium-high). `RCC_BDCR` 0x00000000 → 0x00000013. VBAT monitor (`MONEN` 1): `VBATL` 0, `VBATH` 0. **The conclusion "the board has a crystal" was wrong (finding F2): `LSERDY` shows only that the oscillator sees a signal.** | `logs/t0b_testbuild.txt`, `logs/t0b_testbuild.diff` |
| VBAT, first power cut | Not valid: a cable stayed connected. `LSEON` stayed 1. | `logs/t0_after_powercut.txt` |

### K1 – Decisions (2026-12-23, the user)

- **RT1 (a):** the LSE crystal, 32.768 kHz.
- **RT2 (a):** the read-only registers `RTC_TIME` (UNIX s, UTC) and `RTC_STATUS` after `CRASH_CAUSE`; the read/write register `RTC_SET_TIME` at the end of the read/write block; the system command 22 "set time" (it copies `RTC_SET_TIME` into the RTC, the control interface only); the console commands `RTC:GET` and `RTC:SET`. All read/write register numbers move by +2. The read-only count goes from 79 to 81.
- **RT3 (a):** `RTC_STATUS` only, no WARNINGS bit. Bits: 0 running, 1 source is the LSE, 2 time valid, 3 LSE failure (clock security system).
- **RT4 (a):** CM4 sets up and owns the RTC. CM7 does not use it.
- **RT5 (a):** the `.ioc` change and the code as CubeMX makes it. The STM32Cube FW_H7 V1.13.0 package was not installed. The user approved its download.

### K2 – Findings (2026-12-23)

**K2 generation.** CubeMX 6.18.0 with FW_H7 V1.13.0 (popup answer "Continue", no migration) on two scratch copies: a baseline and an RTC copy. Only the difference goes into the worktree (`logs/cubemx_rtc_generation.patch`): the `.ioc` (RTC in the CortexM4 context, RTC clock LSE 32768 Hz, `MX_RTC_Init` "do not generate call"), `HAL_RTC_MODULE_ENABLED` in the CM4 `stm32h7xx_hal_conf.h`, the LSE in the CM7 `SystemClock_Config()` (not called), the new `CM4/Core/Src/rtc.c` and `Inc/rtc.h`, the RTC HAL driver files, and two driver links in `CM4/.project`. The build: CM7 2 warnings, CM4 41 warnings (+1 in the unchanged ST driver `stm32h7xx_hal_rtc.c:2031`, `RTC_ByteToBcd2`).

**F1 – A full CubeMX generation of master changes more than the RTC.** It removes the CM4 `SystemClock_Config()` (a copy by hand outside the user code sections) and the `HAL_Delay()` calls of the CM4 `main()`, it changes `eth.c`, `spi.c`, `hrtim.c`, `ffconf.h`, `syscall.c`, the CM7 `main.h` and `gpio.c` and `ETH_*_DESC_CNT`, and it writes CRLF line ends. The build would fail. Not in this spec (candidate misc_issues item).

**F2 – No 32.768 kHz clock arrives at PC14 on this board.**
- The schematic (user, 2026-12-23): Y1 is a SiT1532AI-J4-DCC-32.768E MEMS oscillator (LVCMOS output, ±100 ppm), supplied from +VBAT (PMIC VSNVS, 3.0 V). Its output (net "32768Hz") goes to PC14-OSC32_IN. PC15 goes to the connector J2 (GPIO_1). The correct LSE mode is therefore **bypass** (`LSEBYP` 1), not crystal mode.
- Crystal mode (first K2 build): the LSE CSS reports a failure at once (`LSECSSD` 1, `LSERDY` 0). Without the CSS, the RTC rate is 0.154, and TIM16 (TI1 = LSE) measures 4.5–4.8 kHz with a large spread (8-edge period 550–3 400 µs). The drive level does not change it (LOW, MEDIUMLOW, HIGH: 0.154). The method is correct: the LSI measures 32 096–32 099 Hz (248–250 µs). Logs `f2_css_repeat1.txt`, `f2_rate_no_css.txt`, `f2_drive_sweep.txt`, `f2_lse_freq.txt`.
- Bypass mode: the RTC rate is 1.200. TIM16 sees edge intervals of 1–109 µs, and the mean is 24–44 kHz and changes between captures. A TIM16 input filter does not help. Logs `f2_bypass_confirm.txt`, `f2_bypass_edges.txt`.
- PC14 as a GPIO input (LSE off, Schmitt trigger, DWT timing): **0 edges in about 1 s**. With the internal pull-up, PC14 reads 1; with the pull-down, 0 (two cycles). **Nothing drives PC14**: the pin floats, and the LSE input only picked up noise. The MCU VBAT pin (same +VBAT net) has power. Logs `f2_pc14_gpio.txt`, `f2_pc14_pull.txt`.
- +VBAT measured with ADC3 over SWD (channel 17 = VBAT/4, VDDA from VREFINT): **VBAT 3.09 V**, VDDA 3.05 V. The PF1550 datasheet gives VSNVS a fixed 3.0 V (OTP, no I2C setting). The supply of Y1 is correct: the PMIC needs no configuration. Log `f2_vbat_adc.txt` (script `vbat_swd.py`).
- Possible causes (hardware): Y1 is not fitted on this assembly, Y1 is defective, or the path from Y1 to PC14 is open (Y1 has no enable pin). Software cannot repair this. The test code of F2 is kept in `logs/f2_testbuild_rtc_time.c` (TIM16 LSE:MEAS and LSE:EDGES, PC14:SAMPLE) and `logs/pc14_pull.py`.
- The LSE CSS worked correctly: it detected the bad LSE, and the board continued with no RTC (no reset loop).

**F3 – The OI1 fix stopped the boot when the LSE did not get ready.** Before `vTaskStartScheduler()`, FreeRTOS masks the interrupts (the boot code already called its API), so the HAL tick stops and the time-out of the `LSERDY` wait in `rtc_time_init()` never ended. Test before the fix: with the LSE off, no ping, `swdstate.sh CM4` gives PC and LR in `rtc_time_init`. The fix: `HAL_GetTick()` gives the time until the mask, and the DWT cycle counter measures the rest of `LSE_STARTUP_TIMEOUT`. Test after the fix (same build): ping 3/3, uptime 25.6 s, `RTC_STATUS` 0x8 (LSE failure). Log `f3_lse_wait_hang.txt`.

**F2 – resolution: the LSE runs in bypass mode.** The user's statement (2026-12-23): Y1 is a 32.768 kHz oscillator, not a crystal, so the LSE must run in bypass mode. The mbed target `PORTENTA_H7` uses `lse_bypass` 1 for the same reason. CubeMX change (`logs/cubemx_lse_bypass.patch`): PC14 `LSE-External-Clock-Source` (BYPASS Clock Source), PC15 free, no LSE drive; the CM7 `SystemClock_Config()` (not called) gets `RCC_LSE_BYPASS`. `rtc_time_start()` sets `LSEBYP` before `LSEON`. A backup domain that another firmware left with the LSE in crystal mode, another RTC clock or `LSECSSD` set is reset once at the boot (its time is not valid); `RTC:GET` shows it.
- Board 2 (work rig, after F2 on board 1): an earlier firmware had left the LSE in crystal mode; its RTC ran at 0.999 over 60 s (`logs/b2_t0_before.txt`). It was not flashed (the rig moved).
- Home board (Portenta H7 Lite, no ANA board, no battery, J-Link), clean backup domain (`logs/b3_before.txt`). After the flash: `RCC_BDCR` 0x00008127 (`LSEBYP` 1, `LSECSSON` 1, `LSECSSD` 0, `RTCSEL` LSE), `RTC_STATUS` 0x3 (`logs/b3_k2_first_boot.txt`).

**F4 – A debugger connection on SWD disturbs the LSE input.** Each J-Link connection gives the RTC extra counts (always a gain): +82 ms for several reads at 01:22, +15.6 ms for one buffer read, +285 ms for a burst of 20 connections in 4 s. In the quiet time there is no gain above one RTC step (3.9 ms). Test: `logs/f4_jlink_test.txt` and `logs/t1ref_20261224_014554.csv` (the burst at uptime 2 203–2 207 s, the gain in the interval that ends at 2 210 s). The cause is probably noise on the bypass input from the probe (cable or USB ground). A product has no debugger, so it does not see this. Rule for tests: no SWD access during an RTC rate measurement.

### T1 – RTC rate (home board, 2026-12-24)

- Runs against the host clock (`test_scripts/rtc_rate.py`, J-Link): not usable as a reference. Run 1: the host clock stepped by +547 ms (NTP); before the step −1.5 ppm over 1 590 s (`logs/t1_run1_analysis.txt`). Run 2 (`time.monotonic()`): +0.4 ppm over the first 1 140 s, then jumps from the J-Link reads every 30 s (F4).
- **Reference in the MCU** (test build, never committed: `logs/t1ref_testbuild_rtc_time.c`, read with `t1ref_read.py`): every 10 s the RTC (`SSR`, `TR`, `DR`) and the SysTick time (HSE 25 MHz → PLL1 → 240 MHz) in one critical section.
- **Result: rate RTC/HSE 1.0000048 (+4.8 ppm) over 2 450 s of quiet intervals; blocks +7.1, +5.4 and 0.0 ppm. T1 PASS** (limit ±50 ppm; the HSE tolerance is part of the result). `logs/t1_quiet_rate.txt`. With the J-Link events included: +132.9 ppm (F4).
- The laptop powered off at critical battery at 01:02 and the board restarted; no crash (`CRASH_COUNT` 0).

### T2 – Set and read (home board, 2026-12-24)

Before: master has no RTC register, command or console command (T0). Register numbers of this build: `RTC_TIME` 79, `RTC_STATUS` 80, `RTC_SET_TIME` 97; all read/write registers moved by +2 (`V_PS_SETPOINT` 79 → 81, `PARAMS_SET` 94 → 96).

| Interface | Case | Result |
|---|---|---|
| Datastream TCP 2009 | write `RTC_SET_TIME` and command 22 without control | refused (−6); status stays 0x3 |
| Datastream TCP 2009 | with control, the host time | `RTC_TIME` = the host time (1798066294); `RTC_STATUS` 0x7 |
| Datastream TCP 2009 | 100 and 4102444800 | command 22 refused (−1); the time does not change |
| Console TCP 2008 | `RTC:SET` without `CONTROL` | "Not in Control"; the time does not change |
| Console TCP 2008 | `CONTROL`, `RTC:SET` host − 2 h | the set value reads back exactly |
| Console TCP 2008 | `RTC:SET 12x`, `RTC:SET 99`, `RTC:SET` | refused |

**T2 PASS.** Logs `t2_datastream.txt`, `t2_console.txt`. The USB console was not available at the home rig; it uses the same command code.

### T3 – Resets (home board, 2026-12-24)

`test_scripts/rtc_resets.py` (moved there from this folder as REGRESSION RT3): the RTC offset against the host (RTC:GET with ms) before and after each reset, the status and the uptime.

| Reset | Offset change | Status after |
|---|---|---|
| Reset pin (J-Link `RSetType 2`) | +2 ms | 0x7 |
| Command 255 | +3 ms | 0x7 |
| `FW:RESET` (`NVIC_SystemReset`) | −1 ms | 0x7 |
| Firmware update with a bank swap (`fw_update.py --apply`, bank 2 → 1, INSTALLED) | +1 ms | 0x7 |

**T3 PASS** (limit ±1 s). Logs `t3_resets_*.txt`. The update overwrote bank 1 of the home board (the original bootloader; the user agreed).

### T5 – Regression (home board, rtc/enable build, 2026-12-24)

| Check | Result |
|---|---|
| B1 | CM4 text 233 644 → 237 356 B, data 1 204 → 1 204 B, bss 387 844 → 387 908 B. **CM7 the same** (35 676 / 184 / 136 360 B): the linker removes the CM7 `SystemClock_Config()`. Warnings CM7 2, CM4 41 (+1 in the ST driver `stm32h7xx_hal_rtc.c:2031`). |
| B2 | 100 of 100 |
| B3 | no error counter above 0; each task at least 25 % free. Tmr Svc 44 of 96 words free after the boot (master 60), 39 after N5 (master 51): the 100 Hz RTC update. `Minimum Free MSP` 648 of 1 536 B. `stackrun.py` not run: it needs the USB console (open item) |
| B4 | `FAULT_TEST` 0, `STACK_OVERFLOW_TEST` 0, `NI_TEST` off |
| B5 | no crash record; WARNINGS 0x100 (bit 8, ANA I2C: no ANA board at home); bits 10 and 11 clear |
| B6 | ratio CM7/CM4 1.0006, PASS (`cm7tick.sh`, new `PROBE=jlink`) |
| C1 | `help` complete on the TCP CLI (no USB console at home) |
| P2 | 0 failures (register numbers by name; `WAVEFORM_AMPLITUDE` is 88) |
| N1–N4 | 100/100 on 2008, 2011, 2020; synabort OK; cliout and quit OK; 200/200, pipelined with no gaps, 1 663 reads/s single |
| N5 | 1 800 s, no halt, 0 errors, ping 0 % loss (345 241), minimum free heap 123 048 B, no allocation failure; the RTC stays valid |
| T3 update path | `fw_update.py --apply`: INSTALLED, bank 2 → 1, RTC +1 ms |
| A1, A4, A5 | not run: they need the ANA board (open item). The CM7 image is the same size; the CM7 code does not change |

Logs `t5_base.txt`, `t5_c1_p2_n1n4.txt`, `t5_b6_cm7tick.txt`, `t5_n5_netstress.txt`.

### Records (K4)

The tracker, `FEATURES.md`, the datasheet (registers 79, 80 and 97, the moved numbers, command 22, `RTC:GET`, `RTC:SET`, a section "Real-time clock"), the DSHub profile (builder metadata, command 22, the group "Clock (RTC)"; the profile generated again, its checks pass), REGRESSION (new area RT1–RT4), the heap diagram (Tmr Svc measured; the mutex calculated), the README files (`rtcstate.sh`, `rtc_rate.py`, `rtc_resets.py`, `cm7tick.sh` with the J-Link).

### Pending tests (2026-12-27, a third board, master bb20322, CM4 hex md5 eb03eca2)

The board: a new board with an older firmware (no `RTC:GET`), MCU UID 00310017 3033510B 34323437, supply 3.26 V, option bytes already correct (`BCM4` 1, `BCM7` 0). A copy of its flash was kept outside the repository before the first write. The hex writes only 0x08100000–0x081C8DC0. No battery. The board has the ANA board (`ADC_ID` 50). Master finds no parameter set that it can use: it starts in INTERLOCK with "Default parameters" (`INTERLOCKS` bit 25, `WARNINGS` bit 6) until an operator Reset. The QSPI contents and the parameters of the old firmware were not read before the flash, so it is not known if the store was empty or had sets in an older format. The copy of the internal flash does not contain the QSPI. No Save was sent. Logs `b3w_*.txt`.

**Note – the USB serial number does not identify a board.** `235689BC5566` comes from constants in `CM4/USB_DEVICE/App/usbd_desc.c:72-74`, so it is the same on every board. Use the MCU UID (0x1FF1E800).

| Test | Result |
|---|---|
| RT1, before | `RCC_BDCR` 0x00008103: the old firmware left the LSE in crystal mode (`LSEBYP` 0) with the RTC on it. |
| RT1, after the first boot of master | the backup domain was reset once ("other LSE set-up"); `RCC_BDCR` **0x00008127** (`LSEBYP` 1, `LSECSSON` 1, `LSECSSD` 0, `RTCSEL` LSE); `RTC_STATUS` 0x3. `MX_RTC_Init()` did not stop the boot (M23 did not occur). **PASS** |
| RT2, datastream | without control: write and command 22 refused (−6); with control: `RTC_TIME` (79) = the host time, `RTC_STATUS` 0x7; 100: refused (−1), the time does not change. `RTC_SET_TIME` is 103 on this master. **PASS** |
| RT2, TCP and USB console | `RTC:SET` without `CONTROL`: "Not in Control"; with `CONTROL`: set and valid; `RTC:SET 99`: refused; `RTC:GET` on the USB console: the same time. **PASS** |
| T4 without a battery | the time was valid at the last reading, about 50 s before the cut (the reading directly before the cut returned no text); no ping reply for 18 s, supplies off for about 10 s of it (calculated from the uptime of 13.5 s after the boot); then `RTC_TIME` 0, `RTC_STATUS` 0x3, `RTC:GET` "NOT SET" (no false date); the LSE starts again in bypass mode. **PASS** for this half (R3: "not set" without a supply on VBAT) |
| T4 with a battery, cut 1 | a 3 V cell on LICELL (J6), all supplies off for about **16 s**: offset to the host −0.801 → −0.799 s (**+2 ms**), `RTC_STATUS` 0x7 → 0x7, uptime 297 → 10 s. **PASS** |
| T4 with a battery, cut 2 | supplies off for about **12 s**: offset −0.801 → −0.802 s (**−1 ms**), `RTC_STATUS` 0x7, uptime 30 → 7 s. **PASS** for T4 (about 10 s). The script printed FAIL, because it was started for a cut of 600 s: that long cut was an extra outside the spec, and the operator made a short one |

**T4 PASS** (R3): with a cell on VBAT the time stays correct through a power cut; without it, the same board shows "not set". Not tested: a long time without supplies (only 12 s and 16 s were done), the current from the cell, and its life. Tool: `test_scripts/rtc_resets.py powercut:SECONDS` (new; it takes the off time from the uptime). No SWD access during the cuts (F4). Logs `b3w_t4_battery.txt`, `rtc_resets_20261227_*.txt`.

### Open items

- **OI1 – An LSE failure stops the boot (fixed in this spec: `rtc_time.c`, no Error_Handler; F3 fixed the wait).** In the CubeMX code, `SystemClock_Config()` starts the LSE in the same `HAL_RCC_OscConfig()` call as the HSE and PLL1. If the LSE does not start within `LSE_STARTUP_TIMEOUT` (5 s), the board calls `Error_Handler()`, makes a crash record and resets in a loop. Causes: contamination or humidity on PC14/PC15, a cold start, a defect from production or repair, mechanical damage, ESD. The user decided to fix this in this spec (2026-12-23).
- **OI2 – closed 2026-12-27:** T4 passed with a 3 V cell on LICELL and without a battery (see Pending tests). A long power cut was not tested.
- **OI3 – closed 2026-12-27. Checks that needed other boards.** Not run on 2026-12-24: REGRESSION A1, A4, A5 (need the ANA board), `stackrun.py` (B3) and C1 on the USB console (need the USB console), and RT1/RT2 on the second work board (an earlier firmware left its LSE in crystal mode: the boot reset of the backup domain must correct it). **2026-12-27:** A1, A4, A5 and `stackrun.py` ran ([interlock_review](../../Pending/interlock_review/interlock_review.md) section 7.12), with the RTC stopped. C1 passed in rtc_timestamps (OI3). RT1 and RT2 did not run on the second board: it has a supply fault in its carrier (about 2 V), and `MX_RTC_Init()` stopped its start one time (misc_issues M23). They passed the same day on a third board, whose old firmware had also left the LSE in crystal mode (see Pending tests). **OI3 is closed.**
- **OI4 – First work board: no clock on PC14** (hardware, F2). Y1 is missing, defective, or not connected. On that board `RTC_STATUS` shows the LSE failure and the board runs without the RTC.
- **OI5 – F1:** a full CubeMX generation of master breaks the build (it removes the CM4 `SystemClock_Config()` and other changes by hand). Now misc_issues M12.
- **OI6 – F4:** an SWD debugger adds counts to the RTC. No firmware change; REGRESSION RT4 has the caution.
