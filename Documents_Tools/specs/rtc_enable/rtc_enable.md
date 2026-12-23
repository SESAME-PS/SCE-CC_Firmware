# Spec: start the RTC of the STM32H747

**Status:** draft 2026-12-23. Decisions RT1–RT5 are open. No target has started. The spec `rtc_timestamps` uses this RTC and starts after this spec is merged.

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

- [ ] **K0 – Confirm.** T0 and T0b on master and a test build. Record the LSE and VBAT results.
- [ ] **K1 – Decisions** RT1–RT5, with the K0 results.
- [ ] **K2 – RTC set-up.** `.ioc`, `SystemClock_Config()` (LSE), the RTC initialization on CM4 with a check of the backup domain at boot (do not reset a running RTC). *Accept:* T1, T3.
- [ ] **K3 – Set and read.** The registers, the system command and the console commands of RT2, and the status of RT3. *Accept:* T2, T4.
- [ ] **K4 – Records.** The tracker, `FEATURES.md`, the datasheet (registers, command, console commands, status), the DSHub profile builder `Documents_Tools/dshub/sce2_profile.rs` (the register numbers move), REGRESSION (a new RTC check). *Accept:* T5.

## 6. Files

`SCE-CC_Firmware.ioc`; `CM4/Core/Src/main.c`, `CM4/Core/Inc/stm32h7xx_hal_conf.h` (and the generated RTC files if CubeMX makes them); a new `CM4/application/source/rtc_time.c` and `CM4/application/header/rtc_time.h`; the register table (`ds_sce2_cc_registers.h`), the system commands (`apptypes.h`), `application_commands.c`; `Documents_Tools/dshub/sce2_profile.rs` (run it, do not edit the JSON by hand); the datasheet, `FEATURES.md`, `REGRESSION.md`. Scripts: use `Documents_Tools/scripts/` and `Documents_Tools/test_scripts/` first; scripts for this spec only and `logs/` in this folder.

**Shared files:** the `.ioc`, `CM4/Core/Src/main.c`, the register table (all register numbers after the new ones move).

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
