# Spec: parameter sets in the Portenta H7 QSPI flash

**Status:** approved 2026-12-01. Done 2026-12-04: T0–T7 pass. The rig checks for T1–T5 passed on 2026-12-02; T6 (DSHub) and T7 (robustness) passed on 2026-12-04.

## Rig results 2026-12-02
- **Board:** Portenta H7 on the SCE2-CC rig.
- **Tools:** CubeProgrammer CLI over ST-LINK V3; USB console via `SYS:COM`, `REG:R/W`, `PAR:R/W`.
- **Flashing:** works only with connect-under-reset on **AP 3** (`-c port=SWD mode=UR ap=3`). AP 0 (CM7) fails to read the ROM table.
- **Fixed during the test:** the console's `SYS:COM` passed `NULL` as the output pointer, and every handler writes through it. That would hard-fault CM4 on any console command.

| Check | Result |
|---|---|
| T2 JEDEC ID | `0xC22018` (MX25L12833F); init 0 |
| T2 driver self-test (`MX25L_SELFTEST`) | 0 = pass |
| T3 A/B self-test (`AB_SELFTEST`, 20 steps) | 0 = pass |
| T1/T4 first boot, empty store | status 6 DEFAULTS, WARNINGS 64 (defaults bit) |
| Save into set 2 (KP 0.1 → 0.123) | 2 SAVED, valid 0x4, active stays 0 |
| Second / third identical save | 2 SAVED (copy B) / 3 UNCHANGED |
| Reboot, active set 0 still empty | 6 DEFAULTS, valid 0x4, KP 0.1, PARAMS_SET 0 |
| Load set 2 (machine OFF) | 4 LOADED, KP 0.123, active 2 |
| Reboot | 4 LOADED, active 2, PARAMS_SET 2, KP 0.123, WARNINGS 0 |
| Load empty set 5 | command OK (accepted), status 7 REFUSED, KP and active unchanged |
| PARAMS_SET = 9 | reverted to 5 |
| Save into set 5 (copy of set 2) | 2 SAVED, valid 0x24, active stays 2 |
| Reboot after the self-test build | sets intact: LOADED set 2, valid 0x24 |

**Power cuts (T7, part):**
- **Method:** a temporary `AB_CUT_TEST` build paused 3 s inside `ab_write` after the verified erase (point A) and after the verified data, before the commit word (point B). During each pause the board was hard-reset through the ST-LINK (`-hardRst`). The hooks are removed and the normal build is flashed back.

| Cut | Result after boot |
|---|---|
| Save set 2 (KP 0.123 → 0.5), reset at B | 5 RESTORED, WARNINGS 32 (restored bit), KP 0.123, active 2 |
| Repair save of 0.5, reboot | 2 SAVED, then 4 LOADED, KP 0.5, WARNINGS 0 |
| Save KP 0.7, reset at A (target erased) | 4 LOADED, KP 0.5, WARNINGS 0. An erased copy reads as empty, not torn, so no warning |
| Load set 5, reset at B in the system-record write | 4 LOADED, active still 2, KP 0.5 |
| Load set 5 (no cut), reboot; load set 2 back | active 5 survives the reboot (KP 0.123); active back to 2 (KP 0.5) |

**Not yet run on the rig:**
- a cut in the middle of a chip erase or page program (a probe reset can't be timed that finely; the PC sweep's 120 cuts cover it);
- a real power removal, as opposed to an MCU reset;
- 1000-save endurance;
- a layout bump;
- a forced QSPI failure (OFFLINE);
- load refused in STANDBY (skipped: needs the supply on; covered by the PC test);
- the DSHub import of the new profile.

**Retest after the 2026-12-02 review** (`content_valid()` removed, boot scan reads every set, comments tightened):

| Check | Result |
|---|---|
| Boot on records written by the previous build | 4 LOADED set 2, valid 0x24, WARNINGS 0 |
| Save set 2 with KP 0.25; identical saves twice | 2 SAVED; 3 UNCHANGED, 3 UNCHANGED (both copies already valid) |
| Load empty set 7 | 7 REFUSED, KP and active unchanged |
| Load set 5, reboot | 4 LOADED, active 5 persists, KP 0.123 |
| Load set 2 back | 4 LOADED, active 2, KP 0.25 |

**Rig state left behind:** set 2 (KP 0.25) is active; set 5 holds KP 0.123. Both are test values.


How to use this spec: implement one target at a time, in order. Tick a target only when its acceptance checks pass, and note the date and commit next to it.

## 1. Context
- **Today:** parameters (PARS, calibration included) persist in internal STM32H747 flash: `flash_store.c`, bank 1 and bank 2 sector 7. That work is uncommitted. It holds a single copy, and it puts a code bank at risk of stalls.
- **The change:**
  - move persistence to the board's external QSPI NOR flash;
  - hold several **parameter sets** that the user can select, save and load;
  - the **active** set (the last one loaded) is remembered across boots. Selecting a set doesn't activate it; only Load Parameters does;
  - survive power loss or corruption at any instant;
  - the code must be small and easy to follow.
- **Removed:** all internal-flash parameter storage.

### Hardware (Arduino Portenta H7)
| Item | Value | Source |
|---|---|---|
| Chip | Macronix MX25L12833F, 128 Mbit = 16 MB, 3 V | Portenta schematic; comment in `QSPI.c`; Zephyr board DTS |
| Pins | CLK PF10, NCS PG6, IO0 PD11, IO1 PD12, IO2 PF7, IO3 PD13 (QUADSPI bank 1) | ArduinoCore-mbed `pins_arduino.h`, Zephyr DTS, `SCE-CC_Firmware.ioc` |
| Geometry | 256 B page program, 4 KB sector erase (20h), 32/64 KB block erase | MX25L datasheet |
| Endurance | 100 000 erase/program cycles | datasheet PM2517 rev 1.0 |
| Timings (typ / max) | page program 0.33 / 1.2 ms; 4 KB erase 25 / 120 ms; WRSR – / 40 ms; reset recovery up to 100 ms (during a chip erase); READ (03h) ≤ 50 MHz | PM2517 rev 1.0. Driver timeouts: 5 ms, 500 ms, 200 ms, 150 ms |
| QE bit | non-volatile, factory 0. **With QE = 0 the 8-pad package uses IO2 as WP# and IO3 as RESET#**, so QE = 1 is required, not optional. WPSEL (OTP) = 1 would lock every block at power-up; then GBULK (98h) unlocks it. | PM2517 |
| JEDEC ID | `C2 20 18` per the datasheet. Zephyr's DTS lists `66 66 20`, so confirm on the rig (the console prints it). | PM2517 Table 6 |
| Arduino factory layout | MBR plus partitions in 0–14 MB, Wi-Fi image at 15.5 MB. This firmware uses neither. | `QSPIFormat.ino` |

### Review of the existing driver (`CM4/Core/Src/QSPI.c`, 2441 lines)
It's ST's BSP for a **Micron MT25TL01G** (dual-die, 128 MB) patched for the Macronix part. It shouldn't be kept:
1. **Status polling is wrong in QPI mode.** RDSR is sent with a fake 8-bit address (0xC0) on 4 lines and the data on 1 line, so ready-polling isn't reliable. The workaround is `vTaskDelay(500)` after **every 256 B page**. That makes a 4 KB write take about 8 s, and it can't run before the scheduler, which is where boot needs it.
2. **Program and erase failures are never detected.** It looks for Micron flag-status bits; the Macronix security register (RDSCUR 2Bh: P_FAIL, E_FAIL) is never read. The `WriteEnable` result is ignored before an erase.
3. **The erase command uses 4 address lines even in SPI mode.**
4. **The reset sequence polls in the wrong mode between the QPI and SPI resets**, so the SPI reset is skipped on a failure. The flash keeps its QPI state across an MCU warm reset.
5. **QPI mode is entered at init.** A warm reset leaves the chip in QPI, so every later boot depends on that fragile reset path.
6. **Wrong constants:** `SECTOR_SIZE 0x4000` is commented "64 KB". A comment says "the very last byte is not written! WHY???", an unexplained defect.
7. **The ID check result is ignored.** QE and block-protect bits are never checked.
8. **Dead code:** DTR, memory-mapped mode, a demo, a 4 KB TX/RX buffer pair, `print_log` stubs, global context structs.
9. **`console.c` switches the chip to memory-mapped mode** five seconds after boot (`QSPI_demo(4,0)`) and dumps bytes via `qspiPointer`. That locks out every indirect write.

### Alternatives considered
- **ArduinoCore-mbed `QSPIFBlockDevice`:** C++, built on mbed OS and SFDP; it can't be used outside mbed. Arduino forum reports say it's unreliable on the H7.
- **Zephyr `st,stm32-qspi-nor`:** tied to Zephyr's device model.
- **ST BSP components:** no MX25L12833F component exists. ST's `stm32-mx25l512` (same Macronix command family) is the right *model* for structure.
- **littlefs:** power-loss safe and wear-levelling, but about 15–20 KB of code plus RAM buffers, a filesystem to reason about for a few fixed-size records.

**Decision (yours):** a new compact MX25L driver, plus a custom A/B record store.

## 2. Requirements
| ID | Requirement |
|---|---|
| R1 | `FLASH_STORE_SET_COUNT` (default 8) parameter sets, each holding a full `ds_parameters_t` snapshot. |
| R2 | A read/write register `PARAMS_SET` selects the set that Save and Load act on. Selecting has no other effect: it doesn't change PARS, the active set or flash, and it isn't persisted. |
| R3 | **Save Parameters** stores PARS into the selected set, in any machine state. |
| R4 | **Load Parameters** loads the selected set into PARS and makes it the **active set**, persisted in QSPI as the boot set. It's allowed only while `MACHINE_STATE` is OFF or INTERLOCK and no ADC calibration is running. Otherwise it's refused with an error reply and status REFUSED. |
| R5 | Boot loads the active set, and `PARAMS_SET` starts out equal to it. If that set is empty or unusable, boot runs on defaults with `PARAMS_DEFAULTS_WARNING_BIT`. |
| R6 | A power loss or reset at any instant of any write never loses the previous good copy of any set or of the active-set record, and never loads a torn or corrupt record. |
| R7 | If a set's newest copy is damaged (CRC, commit) and the older copy is valid, the older copy is loaded and `PARAMS_RESTORED_WARNING_BIT` is set. The store checks integrity only, not parameter values (**decided 2026-12-02**). |
| R8 | Records written with a different parameter layout (`PARAMETERS_LAYOUT_VERSION`, struct size) are ignored. That set counts as empty. |
| R9 | QSPI faults (no chip, wrong ID, timeout, P_FAIL/E_FAIL, verify mismatch) never hang boot or a task: every wait is bounded. The system runs on defaults, with status OFFLINE or FAILED and a fault warning. |
| R10 | The QSPI is touched only at boot (before the scheduler) and by the low-priority store task, never by the datastream task, CM7 or regulation code. |
| R11 | The datastream board name persists globally, not per set. It's saved with Save Parameters when it changed. |
| R12 | Holding `MEMORY_RESET` for `FLASH_STORE_FACTORY_RESET_MS` (3 s) at boot boots on defaults. Nothing is erased, and the active set stays recorded, so the next boot loads it again. |
| R13 | All internal-flash parameter storage is removed: code, linker regions and sections, asserts tied to it. |
| R14 | Maintainability: the driver is at most about 400 lines with no dead code. Each module has one job. The task-messaging pattern is used (`flash_store_message_t` plus union plus `xTaskMessageWait`). Short comments go on every non-obvious block. |

## 3. Design

### 3.1 Modules
| File | Job |
|---|---|
| `CM4/Core/Src/mx25l.c` + `Inc/mx25l.h` (new, replaces `QSPI.c/.h`) | MX25L12833F over HAL_QSPI **indirect mode, 1-1-1 SPI only** (no QPI, DTR or memory-mapped mode). Records are small, so speed doesn't matter, and plain SPI is the robust choice. |
| `CM4/application/source/ab_record.c` + `header/ab_record.h` (new) | A generic **A/B record pair**: two 4 KB sectors, newest-valid read, power-safe write. It knows nothing about parameters. |
| `CM4/application/source/flash_store.c` + `header/flash_store.h` (rewritten) | The policy: the set map, active set, boot load, validation, the task, request API, datastream hooks, status and warnings. |

### 3.2 Driver API (`mx25l.h`)
```c
typedef enum { MX25L_OK, MX25L_ERR_HAL, MX25L_ERR_TIMEOUT, MX25L_ERR_ID,
               MX25L_ERR_PROGRAM, MX25L_ERR_ERASE, MX25L_ERR_ARG } mx25l_result_t;
mx25l_result_t mx25l_init(void);                 // QUADSPI + chip bring-up, ID check
mx25l_result_t mx25l_read(uint32_t addr, void *dst, uint32_t len);
mx25l_result_t mx25l_program(uint32_t addr, const void *src, uint32_t len); // splits at 256 B pages
mx25l_result_t mx25l_erase_sector(uint32_t addr); // 4 KB, addr sector-aligned
uint32_t       mx25l_jedec_id(void);              // last ID read, for diagnostics
```
- **Init:**
  1. Configure QUADSPI: prescaler for ≤ 30 MHz from the 240 MHz kernel clock, so plain READ (03h, no dummy cycles) is in spec, CS high ≥ 30 ns, FlashSize = 23 (16 MB), MSP pins from the table.
  2. **Reset regardless of the mode the chip is in:** reset-enable and reset (66h/99h) on 4 lines, then on 1 line, with no polling in between. Then poll WIP with a timeout; this covers a reset that interrupted an erase.
  3. Read the JEDEC ID and accept only a table of known IDs (initially `C2 20 18`).
  4. Read the status register. If QE = 0, set it (non-volatile, once), so IO2/IO3 never act as WP#/HOLD#. If BP bits are set, clear them.
- **Program:** WREN (06h), then check that WEL is set. Then PP (02h), poll WIP, read RDSCUR (2Bh) and check P_FAIL.
- **Erase:** WREN, SE (20h), poll WIP, check E_FAIL.
- **WIP polling:** RDSR (05h) under a timeout derived from the datasheet maxima. It uses `vTaskDelay(1)` once the scheduler is running and a busy-wait on `HAL_GetTick` before. There's no fixed delay anywhere.

### 3.3 QSPI map (`application_config.h`)
- `FLASH_STORE_QSPI_BASE = 0x00E00000` (14 MB), region length `0x00100000` (1 MB) reserved for the store.
- This is clear of Arduino's MBR at offset 0 and the Wi-Fi image at 15.5 MB, and leaves 0–14 MB free for future use, such as staging firmware updates.

| Offset in region | Content |
|---|---|
| `0x0000`, `0x1000` | system pair: active set plus board name |
| `0x2000 + k·0x2000`, `+0x1000` | set k pair, k = 0 … SET_COUNT−1 |

8 sets use 72 KB.

### 3.4 Record format (one record per 4 KB sector)
| Offset | Field |
|---|---|
| 0x000 | header (32 B): `magic 'SCER'`, `format u16 = 1`, `kind u16` (SYSTEM / SET), `layout_id u32`, `sequence u32`, `length u32`, `index u32`, reserved |
| 0x020 | payload (`length` bytes). A set holds `ds_parameters_t` (500 B). The system record holds `active_set u32` and `board_name[16]`. |
| 0xFF0 | commit (16 B, in the last page, **written last**): `magic 'CMIT'`, `sequence`, `crc32(header+payload)`, `~crc32` |

- **A copy is valid** when the header magic, format and kind match, the layout_id matches (for SYSTEM, a fixed layout), length ≤ max, the commit magic matches, the commit sequence equals the header sequence, and the CRC and inverse CRC match.
- **Empty** means the header word reads 0xFFFFFFFF.
- **Torn** means not empty and not valid.

### 3.5 A/B pair algorithm (`ab_record.c`)
- **Read:** read both headers and commits; the newest valid copy is the one with the highest sequence. It returns a `{copy, sequence, torn_other}` result. The caller re-reads the payload.
- **Write (payload):**
  1. Choose the target: the empty or invalid copy, otherwise the one with the lower sequence. New sequence = newest valid + 1, or 1 if none.
  2. **Erase the target sector,** then read back all 4 KB as 0xFF and check E_FAIL. A sector is never assumed erased, which handles a weakly erased sector left by a power cut mid-erase.
  3. Program the header and payload pages, then read back and compare.
  4. Program the commit page, then read back and compare.
  5. Any failure leaves the untouched copy as the newest valid one and returns FAILED.
- **Invariant (R6):** the copy not being written is never touched, so at every instant at least the previous good record survives. Power-cut cases:

| Cut during | Target copy | Result at boot |
|---|---|---|
| erase | random or weakly erased → invalid | other copy loads, RESTORED |
| header/payload program | commit missing → invalid | other copy loads, RESTORED |
| commit program | CRC or magic fails → invalid | other copy loads, RESTORED |
| after commit | valid, newer | new copy loads |

- **Wear:** saves alternate between the two sectors, so each sector is erased every second save, about 200 000 saves per set.
- **UNCHANGED:** if the payload equals the newest valid copy **and the other copy is valid too**, nothing is written. A pair with a torn copy is always rewritten, so a save clears the RESTORED condition.
- **Tie:** both copies valid with the same sequence can't happen in normal operation. If it does, copy A wins.
- **Size:** a compile-time assert checks that header + largest payload ≤ 0xFF0, the commit offset.

### 3.6 Boot (`flash_store_boot_load`, from `dsInitializeParameters`, before the scheduler)
1. **QSPI:** `mx25l_init()` (called from `main.c` where `QSPI_Init()` was) failed → OFFLINE, plus the defaults and fault warnings; keep the defaults.
2. **System pair:** the newest valid copy gives the active set and board name. If none, set 0 and no name. A stored index ≥ `FLASH_STORE_SET_COUNT` (the count was lowered) is treated as 0. `PARAMS_SET` and `PARAMS_SET_ACTIVE` are initialised from it directly in `dsInitializeRegisters`, which doesn't go through the write callback.
3. **Factory reset held (R12):** DEFAULTS, plus the defaults warning; stop here.
4. **Active set:** load its newest valid copy (CRC, commit and layout checked; values are not judged).
   - The other copy is torn → RESTORED, plus the restored warning.
   - No valid copy: torn copies → DEFAULTS + restored warning; nothing → DEFAULTS.
   - Otherwise LOADED.
5. **Bitmask:** scan every set to build `PARAMS_SETS_VALID`. A set that fails to read stays clear and raises the fault warning, but the other reads and the active-set load go on.
   - **Value checks removed (2026-12-02):** `content_valid()` only guarded the boot path, while the same values can be written live. The timebase and AD7606C settings are validated where they're used.
   - **Values are checked at write time instead (2026-12-02):** `value_check.c`, through datastream 0.3.4.0's validate hooks, refuses a non-finite float or an out-of-range ADC channel / `ADC_AVERAGE_SAMPLES` from DSHub or the CLI with `VALUE_ERROR`, and nothing is stored. So a saved set holds only checked values, and the CRC brings them back unchanged.
   - **Open hazard:** ADC channel indices and NaN in interlock limits are not limited anywhere yet. That's a separate follow-up covering live writes.
6. **Boot never writes.** A torn copy is replaced by the next save of that set.

### 3.7 Runtime (store task, priority idle+1)
- **Messages** (`flash_store_message_t`): `SAVE`, `LOAD`. One request at a time; a request while one is busy → REFUSED.
- **SAVE:**
  1. Snapshot PARS inside a critical section and write the selected set's pair.
  2. If the board name changed, also write the system pair.
  3. Update `PARAMS_SETS_VALID`.
  4. Status SAVED, UNCHANGED or FAILED.
- **LOAD:** gated before queuing (R4). Read and validate as at boot, then copy into PARS inside a critical section. If the set differs from the active set, write the system pair with `active_set` = this set, so it becomes the boot set. Then set `PARAMS_SET_ACTIVE`. If PARS loaded but the system write failed, the status is FAILED with the fault warning: PARS is live, but the boot set is unchanged, and `PARAMS_SET_ACTIVE` stays as it was. Otherwise the status is LOADED or RESTORED; an empty set → REFUSED, and PARS stays untouched. It replaces the parameters only (**decided 2026-12-01**). The 13 run-time registers seeded from parameters at boot (I/V setpoints, KP/KI/KD, feedforward gain, dI/dt max, trigger period, filter divider, four interlock values, interlock mask) keep their values until the next reboot. The timebase and network also apply at reboot, and the AD7606C settings with ADC_CONFIGURE.
- **Selecting:** `dsRegisterSetCallback` on `PARAMS_SET` only range-checks it (out of range → revert to the old value). There's no message and no flash access. The value is latched into the request when Save or Load is accepted, so changing `PARAMS_SET` while busy doesn't affect the operation in progress.

### 3.8 User interface
- **Commands** (`sys_command_t`). The unused codes 8 and 9 are renamed:
  - `command_LOAD_PARAMETERS = 8`, shown as **"Load Parameters"**;
  - `command_SAVE_PARAMETERS = 9`, shown as **"Save Parameters"**.

  They reply ERROR when refused.
- **Library commands 65001/65000** (DSHub built-ins "Write/Read Flash"): their hooks call the same save and load. The library always replies OK, so a refusal shows only in `PARAMS_STORE_STATUS`. The dashboard uses the new commands.
- **No QSPI access from the datastream task (R10):** every hook only queues a request or returns RAM. `dsWriteBoardNameToFlash` is a no-op, because the name goes with the save. `dsReadBoardNameFromFlash`, which the library calls right after `dsReadParametersFromFlash`, returns the name cached at boot or at the last save.
- **Copying a set:** Save writes the live PARS into whichever set is selected. Selecting set B while running set A, then saving, copies A into B. That's intended, and it's the way to duplicate a set. The active set is unchanged by a save. The dashboard shows `PARAMS_SET` beside `PARAMS_SET_ACTIVE`, so a mismatch is visible before saving or loading.
- **Reset during a save:** `RESET_FIRMWARE` or the watchdog firing mid-save is just another torn write (R6). It isn't blocked.
- **Registers:**

  | Register | Access | Meaning |
  |---|---|---|
  | `PARAMS_SET` | RW | selected set for Save/Load, 0 … SET_COUNT−1, not persisted |
  | `PARAMS_SET_ACTIVE` | RO | the active set: the last one loaded, the boot set. Also reported when boot fell back to defaults; `PARAMS_STORE_STATUS` says DEFAULTS then. |
  | `PARAMS_SETS_VALID` | RO | bit k = set k holds a valid record |
  | `PARAMS_STORE_STATUS` | RO | `flash_store_status_t`: IDLE 0, BUSY 1, SAVED 2, UNCHANGED 3, LOADED 4, RESTORED 5, DEFAULTS 6, REFUSED 7, FAILED 8, OFFLINE 9 |

- **Warnings:** `PARAMS_RESTORED_WARNING_BIT` (5) and `PARAMS_DEFAULTS_WARNING_BIT` (6) are kept. New: `PARAMS_STORE_FAULT_WARNING_BIT`, the next free bit, for OFFLINE or FAILED.

## 4. Targets
Each target builds cleanly: CM7 first, then CM4, with no new warnings.

- [x] **T0 – Spec in the repo.** Saved as `Documents_Tools/specs/parameter_sets_qspi/parameter_sets_qspi.md` (2026-12-01); moved to `specs/Done/` on 2026-12-04.
- [x] **T1 – Remove internal-flash storage (R13).**
  - Strip the internal-flash code from `flash_store.c`, leaving boot on defaults.
  - Remove `USR_FLASH`, `USR_FLASH_BACKUP`, `.usr_flash`, `.usr_flash_backup` and the parameter-sector ASSERTs from `CM4/STM32H747XIHX_FLASH.ld`; keep the CM4/CM7 overlap assert.
  - *Accept:* the map has no `.usr_flash*`; boot shows DEFAULTS.
  - *Progress 2026-12-01:* implemented, and CM7 and CM4 build with no new warnings. The map has no `.usr_flash*`. Still to check on the rig: boot shows DEFAULTS, with the defaults warning. Uncommitted.
- [x] **T2 – MX25L driver (R9, R10, R14).**
  - Add `mx25l.c/.h`; delete `QSPI.c/.h`.
  - Remove the console's memory-mapped demo and `qspiPointer` dump.
  - In `main.c`, call `mx25l_init()`; update the IDE build lists (`subdir.mk`, `objects.list`).
  - Confirm the datasheet timings and fix the timeouts.
  - *Accept:*
    - on the rig, the ID reads as expected (record it in this spec);
    - a temporary self-test (`#ifdef MX25L_SELFTEST`) erases, programs and reads back a sector in the region, and a forced bad address returns an error, not a hang;
    - init works after a warm reset and after a power cycle.
  - *Progress 2026-12-01:* implemented.
    - `mx25l.c/.h` added: 447 lines plus a 65-line self-test, a bit over the "about 400" target because the pin setup lives here.
    - `QSPI.c/.h` removed with `git rm`.
    - The console no longer switches to memory-mapped mode. Its info page now prints `QSPI flash: ID 0x…, init N` (and `QSPI self-test: N` when built with `MX25L_SELFTEST`); N is an `mx25l_result_t`, 0 = OK.
    - `FLASH_STORE_QSPI_BASE/SIZE` added to `application_config.h`.
    - Both cores build. The new and changed files raise no warnings; the `MX25L_SELFTEST` variant compiles cleanly too.
    - **Rig steps:**
      1. Flash a normal build: the console should show ID `0xC22018`, init 0.
      2. Rebuild with `-DMX25L_SELFTEST` (CM4 preprocessor symbols): the console shows self-test 0. This erases the last sector of the store region.
      3. Repeat after a warm reset (RESET_FIRMWARE) and after a power cycle.
    - Uncommitted.
  - *Note for T4:* `mx25l_init()` and boot use `HAL_Delay`/`HAL_GetTick`. If any FreeRTOS object is created before `dsInitialize()`, interrupts stay masked until the scheduler starts. That would freeze the HAL tick: `HAL_Delay` would never return and no timeout could expire, so a dead chip would hang boot (breaking R9). Check the order in `main.c` before T4.
- [x] **T3 – A/B record layer (R6).**
  - Add `ab_record.c/.h` with the format above; reuse `crc32()` from the current `flash_store.c`.
  - *Accept:* self-test cases: empty pair, first write, alternating writes, a corrupted commit falls back, a corrupted payload falls back, sequence ordering.
  - *Progress 2026-12-01:* implemented.
    - `ab_record.c/.h` added. Copies are classified EMPTY / VALID / **FOREIGN** / TORN. FOREIGN means intact but with another kind, layout or index, which is how R8's "counts as empty" works.
    - CRC-32 comes from the module's own `ab_crc32()`; nothing was reused from the old code.
    - **Self-test** (`AB_SELFTEST`) covers 20 steps: the empty pair, first write, alternation, UNCHANGED, the older copy being replaced, a torn commit falling back, the repair write, a torn payload falling back, and foreign layouts. The console prints its result.
    - **Host checks:** the self-test also passed on the PC against a RAM model of NOR flash (erase → 0xFF, program ANDs bits). A host power-cut sweep cut the write at every flash operation, with a partial erase or program and one half-programmed byte, over 40 cut points × 3 starting states. All 120 cases gave the previous payload, or the new one when the write completed; never garbage.
    - Both cores build with no warnings; the self-test variants compile cleanly too.
    - **Rig step:** build with `-DAB_SELFTEST` (it can be combined with `MX25L_SELFTEST`); the console shows `A/B record self-test: 0`. It erases two sectors near the end of the store region.
    - Uncommitted.
- [x] **T4 – Boot load of the active set (R1, R5, R7, R8, R11, R12).**
  - System pair, active-set load, the bitmask, statuses and warnings.
  - *Accept:* boot outcomes LOADED, RESTORED, DEFAULTS and OFFLINE are each produced on the rig.
  - *Progress 2026-12-01:* implemented in `flash_store.c`. The new pieces:
    - **The system record:** `{active_set, board_name[16]}`, kind 1, `FLASH_STORE_SYSTEM_LAYOUT`.
    - **The set pairs:** kind 2, layout `(PARAMETERS_LAYOUT_VERSION << 16) | size`, index k.
    - **Moved over from the old store:** `content_valid()` and the factory-reset hold.
    - **`PARAMS_SETS_VALID` bitmask:** built at boot.
    - **Board name:** restored at boot through `dsReadBoardNameFromFlash`.
    - **New config:** `FLASH_STORE_SET_COUNT` (8) and `FLASH_STORE_SYSTEM_LAYOUT`.
    - **New warning bit:** `PARAMS_STORE_FAULT_WARNING_BIT` (bit 7).
    - **Renumbered `flash_store_status_t`** per 3.8: IDLE 0, BUSY 1, SAVED 2, UNCHANGED 3, LOADED 4, RESTORED 5, DEFAULTS 6, REFUSED 7, FAILED 8, OFFLINE 9. The DSHub profile's status labels are stale until T6.
    - **New accessors:** `flash_store_active_set()` and `flash_store_sets_valid()`, ready for T5's registers.
    - **Warnings by outcome:**

      | Outcome | Status | Warnings |
      |---|---|---|
      | Newest copy loaded | LOADED | none |
      | Older copy used, or the other copy is torn | RESTORED | restored |
      | Nothing of ours (never saved, other layout, or factory reset) | DEFAULTS | defaults |
      | Copies there but none usable | DEFAULTS | defaults + restored |
      | Read error during boot | FAILED | defaults + fault |
      | No chip | OFFLINE | defaults + fault |

    - **Boot order checked:** `dsInitializeParameters` runs right after a `HAL_Delay`, before any FreeRTOS object is created, so the HAL tick is running and every QSPI wait is bounded (resolves the T2 note).
    - **Host test:** 13 boot cases passed on the PC through the real `dsInitializeParameters()` (defaults, then `flash_store_boot_load`), with the real `ab_record.c`, `content_valid()` and AD7606C validation over a RAM model of NOR flash. The cases:
      - offline chip;
      - blank flash;
      - set 0 with no system record;
      - active set 3 with its board name;
      - newest of two copies;
      - torn newest copy → RESTORED;
      - a save repairing the pair;
      - newest copy failing content checks → older copy;
      - both copies failing → defaults;
      - other layout → empty;
      - active set out of range → 0;
      - factory reset;
      - read error → FAILED.
    - **Build:** both cores build with no new warnings, and the embedded CM7 image matches.
    - **Rig check:** a blank region gives DEFAULTS. LOADED and RESTORED need T5's Save, or the T3 self-test sectors.
    - Uncommitted.
- [x] **T5 – Runtime save, load and select (R2, R3, R4, R10).**
  - The task, messages, gating, `dsRegisterSetCallback`, commands 8/9, the 65000/65001 hooks, the four registers plus CSV, the warning bit.
  - *Accept:*
    - selecting alone changes nothing (reboot → same active set);
    - load set B → reboot → set B active;
    - save → reboot → same values;
    - load refused in STANDBY;
    - DSHub stays connected through a save.
  - *Progress 2026-12-01:* implemented.
    - **Registers:** `PARAMS_SET_ACTIVE` and `PARAMS_SETS_VALID` (RO, after `PARAMS_STORE_STATUS`, so `DS_REGISTERS_READ_ONLY_COUNT` is now 65) and `PARAMS_SET` (RW, appended last), with CSV rows. Every RW index moved by 2, so the profile must be regenerated (T6).
    - **Selecting:** `dsRegisterSetCallback` (new, in `registers.c`) only range-checks `PARAMS_SET` and reverts an out-of-range value.
    - **Commands:** codes 8 and 9 are renamed `command_LOAD_PARAMETERS` and `command_SAVE_PARAMETERS`, and handled in `application_commands.c`. They reply ERROR on refusal.
    - **Library hooks (65000/65001):** they call the same requests and never touch the QSPI.
    - **Store task:** `flash_store_message_SAVE/LOAD` through the union and `xTaskMessageWait` pattern. Its stack is now 8 × minimal (512 words); 2 × minimal (128 words) was too small for HAL plus the content checks.
    - **Save:** writes the snapshot into the selected set, then the system record if the board name changed. Outcome: SAVED, UNCHANGED or FAILED (+ fault warning).
      - The first identical re-save after a set's first save still writes, filling the second copy, because UNCHANGED needs both copies valid.
    - **Load:** gated on OFF/INTERLOCK and no calibration. Copies the set into PARS, then writes the system record if the set differs from the active one.
      - Outcome: LOADED, RESTORED (+ restored warning), REFUSED (empty or damaged set, PARS untouched) or FAILED (+ fault warning).
    - **While a request runs:** a second request is refused, and the status keeps showing BUSY.
    - **Host test:** 24 run-time checks passed on the PC, driving the real store task. They cover:
      - save → SAVED, a second identical save filling copy B, a third → UNCHANGED;
      - load refused in STANDBY and during a calibration;
      - load → LOADED with the active set updated, and a reboot loading it with the board name;
      - selecting alone changing nothing across a reboot;
      - an empty set → REFUSED with PARS kept;
      - a request while busy being refused;
      - copying set 2 into 5 while 2 stays active, then loading 5;
      - an erase failure → FAILED + fault, with the previous copy loading after a reboot;
      - a board-name change alone being saved and surviving a reboot.

      The T3 sweep (120 cuts), the A/B self-test and the T4 boot cases (13) still pass.
    - **Build:** both cores build with no new warnings.
    - **Rig steps:**
      1. Set `PARAMS_SET`, then send Save Parameters (9) → SAVED, and the set's bit appears in `PARAMS_SETS_VALID`.
      2. Reboot → LOADED, and `PARAMS_SET_ACTIVE` is unchanged.
      3. Select another set and Load Parameters (8): in STANDBY → command error; when OFF → LOADED, and the next boot loads it.
      4. Check that DSHub stays connected during a save.
    - Uncommitted. DSHub status labels and register indices are stale until T6.
- [x] **T6 – DSHub profile.** (2026-12-04)
  - In `Documents_Tools/dshub/sce2_profile.rs`, the Configuration dashboard gets a "Parameter sets" group: a `PARAMS_SET` selector labelled Set 1–8, Save/Load Parameters buttons, a status LED, the active set, and set-valid LEDs.
  - New status and warning labels, and the Parameters alarm.
  - Regenerate the profile; it must re-import.
  - *Progress 2026-12-01:* implemented in `sce2_profile.rs`.
    - **Configuration dashboard:** the "Flash memory" group is now **"Parameter sets"**. It holds:
      - a `PARAMS_SET` dropdown (Set 1–8);
      - an `PARAMS_SET_ACTIVE` state LED;
      - **Save Parameters** (9) and **Load Parameters** (8) buttons;
      - a `PARAMS_STORE_STATUS` state LED;
      - a `PARAMS_SETS_VALID` matrix ("Saved sets");
      - Reset firmware;
      - a note explaining select / save / load and what takes effect when.
    - **Status labels** renumbered to match the firmware (IDLE … OFFLINE).
    - **Warning bit 7** "Params store fault".
    - **Parameters alarm:** Busy, Restored, Defaults, Refused, Failed (8 and above).
    - **Commands 8/9** added to the command list. The Write/Read Flash buttons are removed. DSHub's built-in 65000/65001 commands still exist; the builder's "every command on a dashboard" check exempts those two only.
    - **Profile regenerated** (96 registers, 125 parameters, 22 commands, 5 dashboards) and installed as `Documents_Tools/SCE2-CC_1.dshub-profile`. The builder's checks passed, including layout and export → import. Bindings match the firmware: `PARAMS_STORE_STATUS` 62, `PARAMS_SET_ACTIVE` 63, `PARAMS_SETS_VALID` 64, `PARAMS_SET` 95. Dead space was not re-measured.
    - **Rig step:** re-import the profile in DSHub.
  - *Rig check 2026-12-04 (home Portenta, CUT_TEST build): pass.*
    - The builder was run again in a scratchpad project. Its output is the same as the repo profile, apart from the time-based widget ids, so the repo copy did not change.
    - The profile imported in DSHub. The "Parameter sets" group showed the start state correctly: saved sets 7 and 8, active Set 8, status LOADED.
    - Save into Set 1: SAVED, and Set 1 appeared in "Saved sets". Two more saves: SAVED, then UNCHANGED.
    - Load Set 7: LOADED, active Set 7, KP 0.3001.
    - Load the empty Set 3: REFUSED, the Parameters alarm showed it, and KP did not change.
    - Load Set 8: active Set 8, KP 0.5999.
- [x] **T7 – Robustness verification on the rig (R6, R7, R9).** (2026-12-04)
  - Power cuts during erase, program and commit: script the save in a loop and pull power; repeat at least 20 times.
  - Every boot loads either the new or the previous copy, never garbage.
  - 1000 save cycles on one set.
  - Layout bump → every set reads empty.
  - QSPI chip held in reset or unpowered (or init forced to fail) → boot on defaults with OFFLINE.
  - *Rig check 2026-12-04 (home Portenta, J-Link; script `cutsweep.py`, logs in `logs/`): pass.* The store was empty at the start, so no user data was at risk.
    - **Method:** the `FLASH_STORE_CUT_TEST` build adds the CLI command `CUT:ARM ms`. It resets the MCU `ms` after the next save or load starts. An MCU reset tears the flash operation too, because `mx25l_init()` sends the chip reset command (`CMD_RST`) at boot. The user agreed to this timer sweep in place of 20 hand power pulls, plus 6 hand pulls.
    - **Timing:** a save takes about 27 ms, and a load about 26 ms.
    - **Cut saves, 1–32 ms, 3 passes (96 cuts):** 1–25 ms → LOADED, old value. 26–28 ms → RESTORED, old value (6 boots), or LOADED. 28–32 ms → LOADED, new value. No failure (`2026-12-04_cutsweep_save_1-32ms_x3.log`).
    - **Cut loads, 1–32 ms, 3 passes (96 cuts):** every boot was LOADED, with the correct value for the active set (Set 8 or Set 7). No failure (`..._load_1-32ms_x3.log`).
    - **Hand power pulls (6):** every boot loaded the last completed save or the save in progress; one was RESTORED with warning 32 (`..._pull_x6.log`). One more real power loss happened when the USB cable was removed during the first sweep; that boot was correct too.
    - **1000 saves on one set (two runs):** the reboot after each run gave LOADED, KP 0.5999 (the last value), warning 0. The script printed FAIL only because one save in each run was not SAVED: it was the first save, which the TCP CLI `quit` defect lost (see below). The first run's last lines are in `..._endure_1000_run1_last-lines.log`.
    - **Layout bump** (`PARAMETERS_LAYOUT_VERSION` 2, no save in that build): DEFAULTS, valid sets 0, warning 64; loads of Set 8 and Set 7 → REFUSED (`2026-12-04_layout_bump.log`).
    - **Init forced to fail** (`MX25L_FORCE_OFFLINE`): status 9 OFFLINE, warning 192 (defaults + store fault), active 0, defaults; save and load → OFFLINE (`2026-12-04_force_offline.log`).
    - **Normal build again** (both switches off): LOADED, active Set 8, valid 0xC1 (Sets 1, 7, 8), KP 0.5999, warning 0; `CUT:ARM` is absent. The two test builds did not change the stored sets (`2026-12-04_normal_build.log`).
    - **Found in the TCP CLI (port 2008), not in the store:** (1) after a connect is abandoned during boot, the server stops accepting until the next reset (one reused socket, an `accept()` with no timeout); (2) after `quit`, the first command of the next session fails; (3) each session takes about 35 KB of heap. The script works around (1) and (2). These defects are fixed in [tcp_servers.md](../tcp_servers/tcp_servers.md) (2026-12-04), so the work-arounds are no longer necessary.
    - **Also fixed:** `prvOpenTCPServerSocket()` in `TCPIP.c` now clears the bind address before use.

## 5. Reused pieces
- `content_valid()`, `crc32()`, the factory-reset hold (`factory_reset_held`, DWT timing), the status and warning plumbing in `registers.c`: from the current `CM4/application/source/flash_store.c`.
- The `adc_cal_is_running()` and machine-state gate pattern: from `command_ADC_CONFIGURE` in `CM4/application/source/application_commands.c`.
- `PARAMETERS_LAYOUT_VERSION`, `DS_PARAMETERS_T_SIZE`: `Common/header/application_config.h`.
- datastream hooks `dsWrite/ReadParametersToFlash`, `dsWrite/ReadBoardNameFromFlash`, `dsRegisterSetCallback`, `dsInitializeParameters`: `CM4/application/source/parameters.c` and `registers.c`.

## 6. Out of scope
- Set names or labels.
- Migrating records across layout changes.
- Quad or memory-mapped reads.
- Applying a loaded timebase without a reboot.
- Using the rest of the QSPI, such as firmware-update staging.

## Scripts

The scripts used for this spec are in this folder. They use the rig addresses: board 10.1.22.208, host 10.1.22.101, USB console `/dev/serial/by-id/usb-STMicroelectronics_SCE2-bCC_235689BC5566-if00`.

- `con.py [-t SECONDS] [LINE ...]`: USB console client. Sends each line one character at a time and logs the exchange to `$TMPDIR/sce_console.log`.
- `quiet.sh`: stops the 1 s info page of the USB console (uses `con.py`).
- `st.sh`: one-line snapshot of the store: status, active, valid, selected set, warnings, machine state and the KP parameter.
- `reboot.sh`: firmware reset (system command 255), waits for the USB console, then runs `quiet.sh`.
- `cut.sh A|B CMD [KP]`: power-cut test. Starts a save (9) or load (8), hard-resets through the ST-Link in pause window A (after the erase) or B (data written, before the commit), then shows what the boot did. Needs the `AB_CUT_TEST` build.
- `cli.py CMD ...` and `usb.py CMD ...`: send CLI commands on a USB serial port (`/dev/ttyACM1` and `/dev/ttyACM0`; edit the port).
- `tcli.py CMD ...`: send CLI commands over the TCP CLI (port 2008).
- `ds.py`: binary datastream (port 2009) checks of the write-time value limits: refused writes (`VALUE_ERROR`), good writes and a read-only register.

- `cutsweep.py MODE ...`: T7 tests over the TCP CLI: `setup`, `save`/`load FIRST LAST [PASSES]` (timer cuts; needs the `FLASH_STORE_CUT_TEST` build), `pull N` (hand power cuts), `endure N`, `state`. Results go to stdout; keep them in `logs/`.
- `jf.sh`: builds CM7 then CM4 (Release_Combined), flashes the CM4 hex with the SEGGER J-Link, and resets. Build logs go to `$TMPDIR`.

`cli.py`, `usb.py`, `tcli.py` and `ds.py` come from the session that added the write-time value limits.
