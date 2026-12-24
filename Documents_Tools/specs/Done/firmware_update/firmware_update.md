# Spec: firmware update over the network

**Status:** Closed 2026-12-13, branch `fw/firmware-update` (rebased onto `4728fdd`). Decisions U1–U10 recorded 2026-12-07 (section 5). Plan approved by the user 2026-12-07 (T1). All targets pass. Open: the STATE refusal and the apply and rollback in INTERLOCK (T8) cannot be tested until the machine task exists (machine_task fault A).

**User rule for this spec:** the spec session presents a written plan, and gets the approval of the user, **before** it changes any code. A brief from the orchestrator does not replace this approval.

Input: the draft of 2026-12-07 (R1–R12, U1–U6) and [firmware_download.md](../firmware_download/firmware_download.md) (defects F1–F6 of the old server).

## 1. Facts (master `e0da178`, 2026-12-07)

### 1.1 Internal flash and boot
- 2 banks of 1 MB, sectors of 128 KB. Bank 1 (0x08000000) holds the original Portenta bootloader. This firmware never writes bank 1 today.
- Bank 2 (`CM4/STM32H747XIHX_FLASH.ld`):

| Sector | Address | Use today |
|---|---|---|
| 0–5 | 0x08100000–0x081BFFFF | CM4 image (region `FLASH`, 768 KB with sector 6). Used: about 177 KB (`_sidata` = 0x0812BFF8 + `.data`). |
| 6 | 0x081C0000–0x081DFFFF | CM7 image (region `CM7_FLASH`). `cm7_code.c` puts the CM7 `.bin` (35 KB) into the CM4 image. |
| 7 | 0x081E0000–0x081FFFFF | Not used. |

- One combined file holds both cores: `SCE-CC_Firmware_CM4.bin` (821 268 bytes, 0x08100000 to the end of the CM7 code).
- CM4 boots first, at `BOOT_CM4_ADD0` (0x08100000 expected; read on the rig in T2). `SystemInit()` sets the CM4 `VTOR` to `FLASH_BANK2_BASE` (0x08100000).
- CM4 `main()` sets the CM7 boot address to `cm7_code_start` (0x081C0000) with `HAL_SYSCFG_CM7BootAddConfig()`, then starts CM7.
- CM7 copies its vector table and hot code to ITCM and DTCM. Most of its `.text` and `.rodata` stays in flash. **An erase in the bank that runs the code stalls CM7** (read while write in the same bank). An erase in the other bank does not stall it (the two banks have separate controllers; T7 confirms this on the rig).
- **Bank swap:** the option bit `SWAP_BANK` exchanges the addresses of the two banks. With `SWAP_BANK` = 1, physical bank 1 is at 0x08100000 and physical bank 2 at 0x08000000. The same binary, linked for 0x08100000, runs from either bank. The boot address and all addresses in the code stay the same.
- The firmware already reads `SWAP_BANK` (`console.c`, `bootSwapped`). The CLI command `FIRMWARE:RESET` (`prvFirmwareResetCommand()`, `application_commands.c`) was written to toggle `SWAP_BANK`, but its calls are commented out. It calls `HAL_FLASH_OB_Unlock()` and never locks the option bytes again.
- A 1 MB backup of bank 1 is in `Documents_Tools/portenta_backup/`. In it, the Portenta bootloader uses 34 024 bytes of sector 0 (stack 0x200012A8, reset 0x08000299). Sectors 1–6 are erased. Sector 7 (0x080E0000) holds 1 152 bytes of data. This plan erases only sectors 0–6, so that data stays. The probe can write the backup again to restore the bootloader.
- Recovery path today: the ST-LINK or J-Link probe (`STM32_Programmer_CLI -w`, `JLinkExe loadfile`), or the Portenta bootloader (DFU). T2 checks if the Portenta bootloader can still run with the boot address of this firmware.

### 1.2 QSPI flash (MX25L12833F, 16 MB)
- Erase unit 4 KB, program unit 256 B. Driver `CM4/Core/Src/mx25l.c` (indirect mode, plain SPI).
- Map: 0–14 MB free (old Arduino partitions, not used by this firmware); parameter store 0x00E00000–0x00EFFFFF; 0x00F00000–0x00FFFFFF free (self-test sectors at the end of the store; Wi-Fi image area at 15.5 MB).
- `ab_record.c` writes A/B record pairs with a CRC-32. A power cut during a write leaves the old copy valid.
- `mx25l.c` and `ab_record.c` are not thread-safe. Only the flash store task (and boot code before the scheduler) uses the QSPI. The memory map (section 4) records this rule.

### 1.3 Commands, control and warnings
- `sys_command_t` (`Common/header/apptypes.h`): values 1–19 and 255. Values 20 and up are free.
- `dsProcessUserSysCommand()` accepts a command only when `dsCheckTaskWritePermission()` is true (the interface in control). Some commands also check `MACHINE_STATE` (for example `adc_cal_allowed()`).
- `WARNINGS` bits 0–8 are used (`apptypes.h`). Bit 9 is free. The firmware only sets these bits; only the operator Reset clears them.
- No watchdog (IWDG) is used today.

## 2. The existing code, and what this spec does with it

The firmware_download spec (decision FD1 = A, merged in master `4cefa52`, 2026-12-07) removed the old download server. This spec does not use any part of it.

| Item | What it is | Decision | Why |
|---|---|---|---|
| `CM4/application/source/firmware.c` | TCP server on port 2025. Never started. Flash calls commented out. Its erase range (bank 2, sectors 0–6) was the running image. Defects F1–F6. | **Removed** by firmware_download | Nothing was reusable: old socket pattern (F2), data loss when TCP split a chunk (F5), no header, no CRC, no apply step (F6), wrong target address (R1). The new `fw_update.c` is written new. |
| `CM4/application/header/firmware.h` | One prototype, `task_app_firmware_create()`. | **Removed** by firmware_download | Replaced by the new `fw_update.h`. |
| `#include "firmware.h"` in `CM4/Core/Src/main.c` | Include only; no call. | **Removed** by firmware_download | This spec adds `#include "fw_update.h"` and the task create call. |
| `prvOpenTCPServerSocket()`, `prvGracefulShutdown()` in `TCPIP.c` and `TCPIP.h` | Old server helpers, used only by `firmware.c`. | **Removed** by firmware_download | The new server uses `tcp_server.c` (R8). |
| `prvOpenUDPServerSocket()` in `TCPIP.c` and `TCPIP.h` | No user. | **Keep** (out of scope) | Not part of the update path. Follow-up item: remove it in a separate change. |
| `FIRMWARE_*` macros in `application_config.h` | Task settings, port 2025, timeout 10 s, `FIRMWARE_DL_FLASH_ADDRESS`, `FIRMWARE_SECTORS`. | **Removed** by firmware_download | This spec adds a new block `FW_UPDATE_*`. It uses port 2025 and a 10 s timeout again. |
| `FLASH_CHUNK_SIZE`, `FLASH_BYTES_PER_CHUNK`, `FLASH_CHUNKS_PER_BANK`, `FLASH_CHUNKS_PER_SECTOR`, `FLASH_PARS_PER_CHUNK` (`application_config.h` lines 138–142) | Old internal-flash settings. No user since `firmware.c` was removed. | **Remove** in target T4 (shared file: ask the orchestrator) | Dead code. The install code uses the HAL constant `FLASH_NB_32BITWORD_IN_FLASHWORD`. |
| `prvFirmwareResetCommand()` (CLI `FIRMWARE:RESET`) in `application_commands.c` | Reset, with a bank swap that is commented out. Leaves the option bytes unlocked. | **Change** | The swap moves into `fw_update.c`, with the image checks (R3). The CLI command keeps only the reset. The option-byte unlock goes away. |
| `bootSwapped` in `console.c` | Reads `SWAP_BANK` for the console. | **Keep** | It becomes a call to `fw_update_active_bank()`, so there is one place that reads the bank state. |

## 3. Goal

Update the combined CM4+CM7 image over Ethernet, without a probe, so that:
- the board can always boot, also after a power cut or a cable pull at any time;
- the update follows the general behavior of this firmware (R6–R11).

## 4. Requirements

### Safety
| ID | Requirement |
|---|---|
| R1 | The firmware never erases or writes the bank that it runs from. It writes only the other (inactive) bank. |
| R2 | A power cut, a reset or a cable pull at any step leaves a bootable image: the old one or the complete new one. The probe path stays. |
| R3 | The image is checked with its length and CRC-32 after the download, before the copy, and after the copy into the inactive bank. The bank swap happens only after the last check passes. |
| R4 | The image has a header: magic, header version, board ID, firmware version, load address, length, CRC-32 of the payload, CRC-32 of the header. A post-build script makes it. A wrong magic, board, address or length is refused before any write. |
| R5 | The new image is staged in the QSPI flash first (FD3 = B). Then it is copied into the inactive bank. Then a bank swap and a reset start it (U2 = D). |

### General behavior of the firmware
| ID | Requirement |
|---|---|
| R6 | The apply step is a system command (`command_FIRMWARE_APPLY` = 20). It is accepted only from the interface in control, only in OFF or INTERLOCK (U4 = B), and only when a checked image is staged. The download itself does not change the output and does not need control. |
| R7 | The state and the result are in datastream registers. A failed install sets `FW_UPDATE_WARNING_BIT` (bit 9). The firmware never clears it; only the operator Reset does. A failed download only sets `FW_UPDATE_ERROR`. |
| R8 | The network transport uses the `tcp_server` module: one client, no port lock, same-IP takeover. The receive path collects full 4 KB blocks, independent of how TCP splits the data. |
| R9 | All QSPI access goes through the flash store task (U7 = A). A download never corrupts a parameter set. A parameter save never corrupts the staged image. |
| R10 | The new task uses the `<task>_message_t` enum + union + `xTaskMessageWait` pattern. Its settings are in `application_config.h`. The heap diagram is updated with values measured after the boot and after REGRESSION N5. |
| R11 | Regulation on CM7 is not disturbed during the download (QSPI only) or during the copy into the inactive bank (other bank, measured in T7). |
| R12 | A host tool (Python) sends the image, shows the progress, and can send the apply and rollback commands. |

## 5. Decisions of the user

**Recorded 2026-12-07:**

| ID | Decision | Effect on the plan |
|---|---|---|
| U1 | **A and C.** TCP port 2025 in this spec. USB CDC in a later spec. | The protocol core (`fw_update.c`) has no socket calls. This spec has one transport: `fw_update_tcp.c`. A later spec adds a USB CDC transport with no change to the core. |
| U2 | **D (the user, 2026-12-07).** One binary. No separate loader. The update code is part of the firmware. It copies the image from the QSPI into the other flash bank, then a bank swap makes the board boot from that bank. | No loader, no move of the application, no change of the linker scripts. Sections 6.1 and 6.4. The earlier options A (loader in sector 0, separate binary) and A' (loader in sector 0, inside the binary) are dropped. A' had a 2–4 s window without boot code when the loader changed; D has no such window. |
| U3 | **A**, then changed by U2 = D: the old image stays in the other bank, so the QSPI slot PREVIOUS is not necessary. | One QSPI slot NEW and the record pair. See U10. |
| U4 | **B.** The apply step is accepted in OFF or INTERLOCK. | The apply check, and a second check just before the swap (step A6). |
| U5 | **B.** Manual rollback now. Automatic rollback (IWDG) is a later spec. | `command_FIRMWARE_ROLLBACK` = 21: a bank swap back to the old image, no copy. |
| U6 | **A.** Length and CRC-32, no signature. | Section 6.2. |
| U7 | **A.** The flash store task does all QSPI work. | Section 6.3. |
| U8 | Replaced by U2 = D (the user's answer). | No sector-0 rewrite exists any more. |
| U9 | **A.** Use all of bank 1 for the second image, if T2 shows that the Portenta bootloader does not run with the current boot address. If T2 shows that it runs, the session asks the user again before any write to bank 1. | T7 writes bank 1 only after T2. |
| U10 | **A.** One QSPI slot NEW and the record pair. | Section 6.1. |

The options as they were presented:

| ID | Question | Options | Recommendation |
|---|---|---|---|
| U9 | Bank 1 holds the Portenta bootloader at its start. With a bank swap, the image must start at the start of bank 1 (offset 0), so the first update erases the Portenta bootloader. | **A:** use all of bank 1 for the second image. Recovery without the firmware: the probe, or the STM32 ROM bootloader (USB DFU, with the BOOT0 pin, if the carrier gives access to it). **B:** keep the Portenta bootloader. Then bank 1 cannot hold the same binary; the board needs a second build linked for bank 1 (two binaries), or a loader again. | **A**, if T2 shows that the Portenta bootloader does not run with the current boot address (then it is not a recovery path today). T2 comes before any write to bank 1. |
| U10 | QSPI slots with the bank swap | **A:** one slot NEW (1 MB) and the record pair. **B:** keep slot PREVIOUS too: a third copy of the old image, for the case that the other bank is erased by a failed install. | **A.** A failed install only damages the inactive bank; the active bank, which runs, is never touched. |

## 6. Plan

### 6.1 Flash and QSPI map

The two banks are slot A (physical bank 2) and slot B (physical bank 1). The active slot is at 0x08100000; the inactive slot is at 0x08000000.

| Area | Address in the current map | Size | Written by |
|---|---|---|---|
| Active image (runs) | 0x08100000–0x081DFFFF (sectors 0–6) | 896 KB | Never at run time. Probe only. |
| Inactive image | 0x08000000–0x080DFFFF (sectors 0–6 of the other bank) | 896 KB | `fw_update` install (step A2–A3), probe |
| Sector 7 of both banks | 0x080E0000, 0x081E0000 | 128 KB each | Not used |
| QSPI slot NEW | 0x00100000–0x001FFFFF | 1 MB | `fw_update` (via the flash store task) |
| QSPI update record (A/B pair) | 0x00300000, 0x00301000 | 2 × 4 KB | Flash store task |

The image is the full binary: the bank bytes from 0x08100000 to the end of the CM7 code (both cores), at most 896 KB. No linker script changes.

### 6.2 Image format (`Common/header/fw_image.h`)

A 64-byte header, little endian, then the payload:

| Offset | Field | Value |
|---|---|---|
| 0 | `magic` | `"SCFW"` (0x57464353) |
| 4 | `header_version`, `header_size` | 1, 64 |
| 8 | `board_id` | a fixed value for SCE2-CC |
| 12 | `fw_version` | `DS_FIRMWARE_VERSION` (an integer; `FW_VERSION` is a float) |
| 16 | `load_address` | 0x08100000 |
| 20 | `length` | payload length in bytes (at most 896 KB) |
| 24 | `payload_crc32` | CRC-32 (IEEE, the same function as `ab_record.c`) |
| 28 | `build_time` | Unix time |
| 32 | `git_hash` | 8 bytes, short hash |
| 40 | reserved | 0 |
| 60 | `header_crc32` | CRC-32 of bytes 0–59 |

A post-build script (`make_image.py`) reads the CM4 `.bin` and writes `SCE-CC_Firmware.fwu`. The probe still flashes the same `.bin` or `.hex` as today.

### 6.3 Download protocol (port 2025, U1 = A)

1. The host connects and sends the 64-byte header.
2. The board checks the header (R4), and checks that no install runs. It replies with an 8-byte status (`code`, `value`). On a refusal it closes the session. An accepted header marks the NEW slot as empty.
3. The host sends the payload as a byte stream. The board collects 4 KB blocks and sends each full block to the flash store task (erase, program, read back). It replies with the offset after each block.
4. After the last byte, the board compares the CRC-32 of the data with the header. On a match it writes the update record: state STAGED, version, length, CRC. It replies OK.
5. No data for `FW_UPDATE_TIMEOUT_MS` (10 s), a cable pull, or a same-IP takeover cancels the download. The NEW slot stays empty. A second client from another IP gets a FIN (tcp_server).

Replies (`fw_reply_t`, 8 bytes, little endian: `kind` u16, `code` u16, `value` u32):

| `kind` | When | `code` | `value` |
|---|---|---|---|
| 1 HEADER | after the header | 0 = accepted, else the error | the payload length |
| 2 PROGRESS | after each staged 4 KB block | 0 | bytes staged |
| 3 DONE | at the end | 0 = STAGED, else the error | the CRC, or the bytes staged |

Error codes (`fw_error_t`, also in `FW_UPDATE_ERROR`): 1 BAD_MAGIC, 2 BAD_HEADER_CRC, 3 BAD_HEADER_VERSION, 4 BAD_BOARD, 5 BAD_ADDRESS, 6 BAD_LENGTH, 7 BAD_VECTORS, 8 BAD_CRC, 9 TOO_MUCH_DATA, 10 TIMEOUT, 11 CONNECTION_LOST, 12 REPLACED, 13 QSPI, 14 RECORD, 15 BUSY. A header error keeps a staged image; an error after an accepted header leaves the slot empty (state IDLE).

### 6.4 Apply sequence (all in the running firmware)

`command_FIRMWARE_APPLY` (datastream and CLI) starts it. The `fw_update` task does the steps; the network and the other tasks continue. Each line gives what a power cut at that step causes.

| Step | Action | A power cut here causes |
|---|---|---|
| A0 | Check: interface in control, OFF or INTERLOCK, state STAGED. Reply "accepted". | Nothing. |
| A1 | Read the NEW slot (through the flash store task) and check its CRC again. | Nothing written. The old image boots. The record stays STAGED. |
| A2 | Erase sectors 0–6 of the inactive bank. | The active bank is unchanged: the old image boots. Record STAGED: the operator can apply again. |
| A3 | Program the inactive bank from the NEW slot, 4 KB at a time. Progress in `FW_UPDATE_PROGRESS`. | Same as A2. |
| A4 | Check the CRC over the inactive bank, and the vector table (stack pointer in RAM, reset vector in range). Bad: state FAILED, set the warning. Stop. | Same as A2. |
| A5 | Write the record: state SWAPPING, the new slot, the version and CRC of both images. | Same as A2. At the next boot, the firmware sees SWAPPING but the active image has the old CRC: it writes state INSTALL_READY. |
| A6 | Check OFF or INTERLOCK again. Not allowed now: state INSTALL_READY, no reset (a new apply command then does only A6). Allowed: toggle `SWAP_BANK`, launch the option bytes, reset. | The option-byte write is short. T8 tests a reset at this step. RM0399 is read in T2 for the behavior of an interrupted option-byte write. |
| A7 | The new image boots from the other bank. It sees SWAPPING and its own CRC matches: state INSTALLED. | The record stays SWAPPING; A7 runs again at the next boot. |

**Rollback** (`command_FIRMWARE_ROLLBACK`, same control and state checks): check the CRC of the inactive bank against the record. Good: toggle `SWAP_BANK` and reset. No copy is necessary.

The firmware reads the record at boot and shows it in the registers. A FAILED result sets `FW_UPDATE_WARNING_BIT` once; the bit stays until the operator Reset.

### 6.5 Registers, commands and warning

- New registers: `FW_UPDATE_STATE`, `FW_UPDATE_PROGRESS`, `FW_UPDATE_ERROR`, `FW_ACTIVE_BANK`, `FW_STAGED_VERSION`, `FW_OTHER_VERSION` (the image in the inactive bank), `FW_LAST_RESULT`. The running version stays `FIRMWARE_VERSION`.
- New system commands: `command_FIRMWARE_APPLY` = 20, `command_FIRMWARE_ROLLBACK` = 21.
- New warning: `FW_UPDATE_WARNING_BIT` = bit 9.
- CLI commands: `FW:STATUS` (read only, T6), `FW:APPLY`, `FW:ROLLBACK` (T8, same checks as the system commands). `FIRMWARE:RESET` is renamed `FW:RESET` (decision of the user, 2026-12-13): all firmware commands start with `FW:`. The test-build commands keep the prefix `FWT:`, so that a test build is clear at once.
- The 7 new RO registers go at the end of the RO section (`DS_REGISTERS_READ_ONLY_COUNT` 69 → 76). Thus each RW register number goes up by 7. The DSHub profile reads the numbers from the header; host scripts must take the numbers from `ds_sce2_cc_registers.h` (REGRESSION P2).
- The DSHub profile is made again with `Documents_Tools/dshub/sce2_profile.rs`.

### 6.6 Map of the changes

Legend: **S** = shared file, ask the orchestrator first.

| File | Action | What |
|---|---|---|
| `Common/header/application_config.h` **S** | Change | Remove the `FLASH_*CHUNK*` macros (lines 138–142). Add the `FW_UPDATE_*` block (task, stack, port 2025, timeout, socket buffers). |
| `CM4/application/source/fw_update.c`, `CM4/application/header/fw_update.h` | New | Protocol core, independent of the transport (U1): header check, 4 KB block buffer (static), progress. Install (A1–A6), rollback, boot check of the record (A7), `fw_update_active_bank()`. Task with the `fw_update_message_t` pattern. |
| `CM4/application/source/fw_update_tcp.c` | New | TCP transport: `tcp_server` session on port 2025. It gives the received bytes to the core and sends its replies. |
| `CM4/application/source/tcp_server.c`, `CM4/application/header/tcp_server.h` | Change (added in T6) | New `tcp_server_accept_wait()`: an accept with a time limit, so the update task can also act on the apply and rollback messages. `tcp_server_accept()` and the other servers do not change. |
| `Common/header/fw_image.h` | New | Header struct, record struct, states, error codes, QSPI slot addresses, board ID. |
| `Common/header/apptypes.h` | Change | Commands 20 and 21, `FW_UPDATE_WARNING_BIT`, `fw_update_message_t`. |
| `CM4/application/source/flash_store.c`, `flash_store.h` | Change | New requests: stage block, read block, write and read the update record. |
| `CM4/application/source/application_commands.c` | Change | Commands 20 and 21; CLI `FW:APPLY`, `FW:ROLLBACK` (T8; `FW:STATUS` is registered by `fw_update.c`); `prvFirmwareResetCommand()` keeps only the reset (section 2). |
| `CM4/application/source/console.c` | Change | `bootSwapped` from `fw_update_active_bank()`. |
| `CM4/application/header/ds_sce2_cc_registers.h`, `ds_sce2_cc_register_descriptions.csv`, `CM4/application/source/registers.c` | Change | New registers. |
| `Documents_Tools/dshub/sce2_profile.rs` | Change | New registers; run it again. |
| `CM4/Core/Src/main.c` | Change | Include `fw_update.h`; create the task; boot check of the record. |
| `CM4/.cproject` | Change | Post-build step: run `make_image.py`. |
| `Documents_Tools/fw_update/make_image.py`, `Documents_Tools/fw_update/fw_update.py` | New | Image tool and host tool. They stay outside the spec folder because the build and the operators use them after the spec is finished. |
| `Documents_Tools/specs/Done/firmware_update/` (this spec, test scripts, `logs/`) | New | Tests and logs. |
| `Documents_Tools/heap_diagram/heap_section.py`, `Documents_Tools/memory_map.html` | Change | New task and socket; flash map (two image slots, bank swap); QSPI map (slot, record). |
| `Documents_Tools/specs/REGRESSION.md` | Change | New list for the firmware update. |
| `Documents_Tools/specs/SPECS_TRACKER.md` | Change | Row and brief. |

Not changed: all linker scripts, the startup files, `system_stm32h7xx_dualcore_boot_cm4_cm7.c`, `cm7_code.c`, `mx25l.c`, `ab_record.c`, `TCPIP.c`, `TCPIP.h`, `FreeRTOSIPConfig.h`, the `.ioc`, `machine.c`, and the option bytes other than `SWAP_BANK`.

### 6.7 Targets and tests

Each target has a test that fails before and passes after. The tests record both results in this spec.

- [x] **T0 – Decisions U1–U10 recorded,** 2026-12-07 (section 5).
- [x] **T1 – Plan approved by the user,** 2026-12-07.
- [x] **T2 – Facts on the rig (read only),** 2026-12-07, ST-LINK V3, `STM32_Programmer_CLI mode=HOTPLUG`, board on master `e0da178`. No write.
  - Option bytes: `BCM4` = 1, `BCM7` = 0, `BOOT_CM4_ADD0` = 0x08100000, `BOOT_CM7_ADD0` = 0x08000000, `SWAP_BANK` = 0, RDP level 0. CM4 boots bank 2 directly; CM7 does not boot by itself. **The Portenta bootloader never runs.** The condition of U9 = A is met. Log: `logs/t2_option_bytes.log`.
  - Bank 1 on this board is not the same as the copy in `Documents_Tools/portenta_backup/` (another board). Here the bootloader uses 31 900 bytes of sector 0 (stack 0x20001218, reset 0x08000299). Sectors 1–6 are erased. Sector 7 holds 800 bytes. A copy of this bank 1 is in `logs/t2_bank1_0x08000000_1MB.bin` (SHA-256 `508444dc…b475ad`), as the recovery source for this board.
  - QSPI 0x00100000–0x00301FFF: not read. The firmware has no QSPI read command, and the brief excludes the external loader. T5 reads the area before the first erase.
  - RM0399 (section 4.3.13, option bytes): a reset or a power cut during an option-byte change keeps the old value, so step A6 is safe. `SWAP_BANK` also exchanges the flash register sets: the `FLASH_BANK_1` registers of the HAL always control the bank at 0x08000000, which is the inactive bank.
- [x] **T3 – Image tool,** 2026-12-07. `Documents_Tools/fw_update/make_image.py` (make and `--check`) and `Common/header/fw_image.h`; the script reads the constants from the header file. Before: no image tool and no header format. After: `test_make_image.py` with the release `.bin` (821 268 bytes): 13 of 13 cases pass. The good image is accepted. The tool refuses a wrong magic, header CRC, header version, board ID or load address, and a length that is too large. It also refuses a short, long or header-only file, a flipped payload bit, a binary that is too large, and a binary with no vector table. `fw_image.h` compiles for Cortex-M4 (64-byte static assert). Log: `logs/t3_make_image.log`.
- [x] **T4 – Dead `FLASH_*CHUNK*` macros removed,** 2026-12-07. The `FW_UPDATE_*` block is added in `application_config.h`, in the place of the old Firmware Download block. Before: `grep` finds the five macros in `application_config.h` and no user. After: no macro. Build: the same sizes as master (CM4 text 215 044, data 808, bss 250 740; CM7 text 34 652). The first warning count in the T4 log came from incremental builds (the generated `make clean` keeps the object files). The full builds of T5 (`logs/t5_build.log`, with T4 in them) give 50 warnings, the same set as master. Log: `logs/t4_flash_chunk_macros.log`.
- [x] **T5 – QSPI staging in the flash store task,** 2026-12-07. Test: stage 896 KB of a known pattern, read back, CRC equal; a parameter save during the staging; both are correct after a reboot.
  - Code (2026-12-07): `flash_store.c` gets the requests `flash_store_fw_stage()`, `_read()`, `_record_write()`, `_record_read()` (message `flash_store_message_FW`). Each request has its own pending flag, so a parameter request and a firmware request that come together are both done. The caller waits on a semaphore. `fw_image.h` gets the QSPI map and `fw_record_t`. The test commands `FWT:SCAN`, `FWT:STAGE`, `FWT:CHECK`, `FWT:REC` compile only with `FW_STAGE_TEST`.
  - Build: full builds give no new warning (50 = 50 of master). CM4 text +552, data +4, bss +288 bytes. Two semaphores on the heap: about 160 bytes (calculated). Log: `logs/t5_build.log`.
  - Before (2026-12-07, board on master `e0da178`): `t5_stage.py --before`: the board does not know `FWT:SCAN`, `FWT:STAGE`, `FWT:REC` ("Command not recognised"). There was no staging path. Log: `logs/t5_before.log`.
  - QSPI before the first write (test build, read only): 0x00100000–0x00301FFF holds only 0xFF (0 bytes not 0xFF; CRC 0x2FFBE658 = the CRC of 0x202000 bytes of 0xFF on the host). The update record reads as empty. Thus the area is free, and no data of another user is lost. Log: `logs/t5_qspi_before_write.log`.
  - After (2026-12-07, T5 test build, `t5_stage.py`): 10 of 10 checks pass. A 896 KB pattern is staged in 7.6 s and read back in 0.8 s with no bad page; the board CRC 0x37299CBD is equal to the host CRC. The record is written and read back. A parameter save into the spare set 7 (decision of the user) starts 3 s into the staging and ends with status 2 (saved) during the staging; the old set is selected again. After a reboot: the pattern, the record (state 1), and the parameter store (status 4 loaded, `PARAMS_SETS_VALID` 0x25 → 0xA5, no parameter warning) are correct. At the end the record is set to state 0 (IDLE). Log: `logs/t5_stage.log`.
  - A first run (`logs/t5_stage_run1_script_fault.log`) had two faults in the test script, not in the firmware: the register parser did not count array fields, and a second datastream connection was closed (one client). Effect on the board: for about 8 s the register `TRIG_PERIOD` held the raw value 7, then its old value (1.0) was written back; it is only copied from the parameters at boot. No parameter save ran in that run. Both faults are corrected.
  - Set 7 now holds a copy of the live parameters (the save of the test). The board runs master `e0da178` again (flashed after the test).
- [x] **T6 – Download task and registers,** 2026-12-08. Tests: a good download (STAGED, CRC equal, time recorded); short, too large, wrong CRC, wrong board: refused; cable pull; second client; timeout; same-IP takeover. Regulation check during a download (REGRESSION lists for the regulator).
  - Code (2026-12-08): `fw_update.c` (protocol core, boot read of the record, task, `FW:STATUS`), `fw_update_tcp.c` (transport), `tcp_server_accept_wait()`, 7 registers, `FW_UPDATE_WARNING_BIT`, `Documents_Tools/fw_update/fw_update.py` (host tool), `t6_download.py` (test). `fw_update.py` was checked on the host against a local mock of the protocol.
  - Build: full builds, 50 warnings = master, none new. CM4 text +2 744 B, bss +6 064 B against master (the 4 KB block buffer and a 1 460 B receive buffer). DSHub profile: 107 registers (100 before), the kit check passes; without the time-stamp widget ids the committed profile is the same as a new run on master, so the diff is only this change. Log: `logs/t6_build.log`.
  - Before (board on master `e0da178`): port 2025 refuses the connection; no download path. Log: `logs/t6_before.log`.
  - After (T6 build, `t6_download.py`, 2026-12-08): 21 of 21 checks pass. A good download takes 7.6 s (106 KB/s, 200 progress replies); the registers show STAGED, the length, version 0x0010 and no error. During it `MODULATOR_UNDERRUNS` stays 0 → 0, and the longest of 75 datastream reads takes 4 ms. The six header errors are refused with their codes, and the staged image stays. No vector table, a wrong payload CRC and too much data each end with their code, and the slot is empty (IDLE) after them. A lost client gives CONNECTION_LOST; a pause gives TIMEOUT after 10.8 s; in a takeover by the same host the old session ends and the new one stages the image. Log: `logs/t6_download.log`.
  - Second client from another IP: not tested here (decision of the orchestrator, 2026-12-08). The tcp_servers spec covers this path of `tcp_server.c`, which T6 does not change.
  - Stats after the test (TCP CLI): `[A] FW Update` 295 of 384 words free; minimum free heap 108 880 B; 0 network buffer failures. Log: `logs/t6_stats_after_test.log`. The heap diagram first had the new task and listen socket as calculated values.
  - Register numbers: the 7 RO registers go at the end of the RO section, so each RW register number goes up by 7 (for example `PARAMS_SET` 99 → 106). Accepted by the orchestrator, 2026-12-08. Host scripts must take the numbers from `ds_sce2_cc_registers.h`.
  - Heap measurement (2026-12-08, T6 normal build, run by this session with the agreement of the user): free heap 50 s after boot 143 416 B (calculated before: 143 328 B); REGRESSION N5 (`netstress.py 1800 1530 --usb`): no halt, 0 errors, 0 % ping loss (359 486 packets), 4 696 of 4 696 UDP bursts complete; minimum free heap after N5 121 624 B (master: 119 480 B; the traffic peak varies from run to run). `[A] FW Update`: 311 words free at boot, 305 after N5, of 384. `heap_section.py` now has these values as measured ("m"). Logs: `logs/t6_heap_boot.log`, `logs/t6_n5_netstress.log`, `logs/t6_heap_after_n5.log` (empty: see F1), `logs/t6_heap_after_n5_tcp.log`.
  - During N5 the USB console stopped. This is finding F1 (section 7).
- [x] **T7 – Write to the inactive bank,** 2026-12-08. Only after U9 (condition met in T2). Copy a staged image into the inactive bank at run time with `install_copy()` (steps A1–A4, the code of T8), with `SWAP_BANK` = 0. Tests: the active bank CRC does not change; the inactive bank has the CRC of the image; an ST-LINK read-back of 0x08000000 is the image payload; the CM7 ISR maxima (profiling build) and `MODULATOR_UNDERRUNS` do not change during the erase and the program; the datastream answers. The case `SWAP_BANK` = 1 needs a valid image in bank 1 first, so T8 and T10 test it (the first swap, then the swap back).
  - Code (2026-12-08): `inactive_erase()`, `inactive_program()`, `bank_crc()`, `install_copy()` in `fw_update.c`; error codes 16 NOT_STAGED, 17 FLASH, 18 VERIFY. Test commands `FWT:CRC`, `FWT:COPY` only with `FW_FLASH_TEST`. The normal build has one new warning until T8 calls `install_copy()` (no commit before T8). The test image is built from a scratch copy with `ENABLE_ISR_PROFILING` = 1 (the shared file in the worktree does not change).
  - Option bytes before the first write: `SWAP_BANK` 0, `BCM4` 1, `BOOT_CM4_ADD0` 0x0810, RDP 0 (`logs/t7t8_option_bytes_before.log`).
  - Before (board on master): `FWT:CRC` and `FWT:COPY` are not known; bank 1 is equal to the T2 copy (Portenta bootloader). Log: `logs/t7_before.log`.
  - After (T7 test build with profiling, `t7_bank.py`): 9 of 9 checks pass. The copy of 821 268 bytes (erase sectors 0–6, program, check) takes 11.1 s. The active bank CRC stays 0xFFA2F4CF; the inactive bank has the CRC of the image (0xB2AFEEEA); the ST-LINK read-back of 0x08000000 is equal to the payload. CM7: the modulator ISR maximum stays 69 cycles and its entry latency 62 cycles (about 3.4 million more runs during the test); `MODULATOR_UNDERRUNS` 0 → 0. The ADC ISRs do not run on this rig (no ADC board), so they were not measured. The longest of 113 datastream reads during the copy takes 7 ms. Log: `logs/t7_bank.log`.
  - This was the first write to bank 1: the Portenta bootloader there is erased (U9 = A). The copy for a restore is `logs/t2_bank1_0x08000000_1MB.bin`.
- [ ] **T8 – Apply, install and swap.** (Done 2026-12-08 except the INTERLOCK and STATE cases, which need the machine task.) Tests: a good update and a reboot into the new version from the other bank; apply accepted in OFF and in INTERLOCK; apply refused when not in control, in STANDBY or TRIGON, or with nothing staged; a state change to STANDBY during A2–A5 gives INSTALL_READY and no reset; a reset at each step A1–A7 (test build switch `FW_UPDATE_TEST_RESET_STEP`, off in the final build) and two real power cuts (A3 and A6) by the user: the board boots a valid image each time. Copy time recorded.
  - Code (2026-12-08): `fw_update.c`: `fw_update_request_apply()` / `_rollback()` (A0: OFF or INTERLOCK, the state, one request at a time), `do_apply()` (A1–A4 with `install_copy()`, then A5–A6), `do_rollback()`, `start_swap()`, `swap_banks()` (RM0399 sequence: `HAL_FLASHEx_OBProgram()`, then `HAL_FLASH_OB_Launch()`, then reset), `boot_after_swap()` (A7: the bank is the swap target → INSTALLED or ROLLED_BACK, else the state before the swap). The task waits for a client at most 500 ms, then takes the apply and rollback messages (`fw_update_message_t`). The record gets `swap_kind`, `swap_target`, `return_state` (`FW_RECORD_LAYOUT` 2); `bank_crc32[]` covers sectors 0–6 of a bank, so a rollback image can be checked without its length. State 8 ROLLED_BACK; errors 19 STATE, 20 NO_ROLLBACK. A copy fault sets `FW_UPDATE_WARNING_BIT`; a bad staged image (BAD_CRC, QSPI) sets state FAILED (new download needed); a failed copy keeps STAGED (apply again). `application_commands.c`: commands 20, 21; CLI `FW:APPLY`, `FW:ROLLBACK`; `FIRMWARE:RESET` is a plain reset now (renamed `FW:RESET` on 2026-12-13) (the old commented swap code and the open option-byte lock are gone). `fw_update.py --apply / --rollback`. DSHub: 24 commands, buttons in the Firmware update group. Reset points 1–6 (`FWT:CUTAT n`) only with `FW_UPDATE_TEST_RESET`.
  - Build: full builds, 50 warnings = master, none new. CM4 text 222 348 B (+7 304 against master).
  - Step A7 has no reset test: its only write is one A/B record write, which the parameter_sets_qspi spec tested with a cut sweep (`ab_record.c`).
  - Before (board on master): command 20 is refused (-1); `FW:APPLY` is not known. Log: `logs/t8_before.log`.
  - Run 1 (`logs/t8_apply_run1_standby_halt.log`): the test sent STANDBY (command 2); CM4 halted in `vAssertCalled()` from `xTaskGenericNotify()` (`configASSERT(xTaskToNotify)`), because `xCreatedMachineTask` is never created. This is fault A of the machine_task spec, also on master: commands 1, 2, 3 and 5 halt CM4, and `MACHINE_STATE` always stays OFF. The test no longer sends commands 1–5. Also, the probe writes the `.hex` (the gap before the CM7 code stays 0xFF) while an install writes the `.bin` payload (zeros in the gap), so the test takes the bank CRC of the probe-written image from the board.
  - After, run 2 (T8 test image A 0x0010 and B 0x0011, `t8_apply.py`): 20 of 20 checks pass. Refusals: apply with nothing staged (NOT_STAGED), rollback with no rollback image (NO_ROLLBACK), apply not in control (reply -6). A reset at each step: steps 1–4 → A runs in bank 2, state STAGED; steps 5 and 6 → A runs in bank 2, state INSTALL_READY; `SWAP_BANK` stays 0. Install from INSTALL_READY → bank 1, INSTALLED, `FW_OTHER_VERSION` 0x0010, `SWAP_BANK` 1. Rollback → bank 2, ROLLED_BACK, `FW_OTHER_VERSION` 0x0011, `SWAP_BANK` 0. Install from STAGED (copy, check and swap: 14.3 s) → bank 1, INSTALLED; rollback → bank 2. Log: `logs/t8_apply.log`.
  - Option bytes after the test and the master flash: all 25 lines equal to the copy before (`logs/t7t8_option_bytes_after.log`). Physical bank 1 holds test image B; it does not run while `SWAP_BANK` = 0.
  - Real power cuts (2026-12-08, `t8_powercut.py`, the user cut and restored the board power; test images A and B rebuilt with `FWT:HOLDAT`): 12 of 12 checks pass. Cut 1 came 9.8 s after the apply, with the progress still 0: during the erase of the inactive bank. The MCU lost power (the USB console device was gone; uptime after the cut 8.4 s). A booted in bank 2, state STAGED, `SWAP_BANK` 0; one more apply installed B (bank 1), and the rollback brought A back. Cut 2 came in a 30 s hold just after the record SWAPPING, before the option-byte write (uptime after it 9.0 s): A booted in bank 2, state INSTALL_READY, `SWAP_BANK` 0; the apply after it (only the check and the swap) installed B, and the rollback brought A back. Option bytes after the test and the master flash: all 25 lines equal. Log: `logs/t8_powercut.log`; `logs/t8cut_option_bytes_before.log`, `_after.log`.
  - A power cut during the option-byte programming itself (a few milliseconds) cannot be made by hand. That moment is covered only by RM0399 ("the original option byte value is kept"), not by a test. The reset at step 6 tests the moment just before it.
  - Open: the STATE refusal and the apply and rollback in INTERLOCK: not testable until the machine task exists (machine_task fault A).
- [x] **T9 – Rollback and failed install,** 2026-12-08. Tests: the rollback command starts the old image (swap back, no copy); a forced bad CRC after the copy (test switch) gives FAILED, the warning, and no swap.
  - With the bank swap (U2 = D) there is no PREVIOUS slot: the old image stays in the other bank, and the rollback command (T8) swaps back. T9 tests a failed install instead. Test build command `FWT:FAULT n` makes the next apply fail once: 1 = one byte changes on its way into the bank; 2 = one byte of the first slot read changes.
  - Before: there is no install path on master (T8 "before": command 20 is refused).
  - After (`t9_fault.py`, test images A 0x0010 and B 0x0011, rebased onto `4728fdd`): 11 of 11 checks pass. Fault 1: VERIFY after 10.1 s, no swap and no reset, state STAGED, last result FAILED, `WARNINGS` 0x300 (bit 9 set); bit 9 is still set 5 s later, after a refused rollback (NO_ROLLBACK: the inactive bank is no longer a rollback image); a new apply works (bank 1, INSTALLED). Fault 2: BAD_CRC, state FAILED, bit 9 set; the apply is refused (NOT_STAGED); a new download gives STAGED again. After each reboot (the good apply, the rollback) `WARNINGS` is 0x100 (only the ANA I2C bit of this rig): bit 9 latches until the operator Reset or a reboot; the record keeps the last result and error across reboots (`FW_LAST_RESULT`). Log: `logs/t9_fault.log`.
- [x] **T10 – Host tool end to end,** 2026-12-08. Test: `fw_update.py` updates the board from the release build, twice in sequence (slot A to B, then B to A).
  - After (`t10_tool.py`, release builds R1 0x0010 and R2 0x0011, rebased onto `4728fdd`; R1 written with the probe): `fw_update.py IP R2.fwu --apply` → bank 1, INSTALLED (24 s from the start of the download to the new image: 7.2 s download, then copy, check, swap, boot); `fw_update.py IP R1.fwu --apply` → bank 2, INSTALLED (25 s); `SWAP_BANK` 0 at the end. The tool shows the progress in steps of 10 % and the registers before and after. Log: `logs/t10_tool.log`.
  - USB console with 19 tasks (after the task_stats_overflow fix): the first call, about 10 s after the last reset, returned only 1 018 characters (the USB device of the board is enumerated again after each reset, so the first reply was cut on the PC side); the next call was complete, and a recheck gave 3 of 3 complete calls with all 19 tasks (1 481 characters). Log: `logs/t10_usb_console_recheck.log`.
  - Option bytes before T9 and after the master flash: all 25 lines equal (`logs/t9t10_option_bytes_before.log`, `_after.log`).
- [x] **T11 – Finish,** 2026-12-13. REGRESSION lists for TCP, QSPI, boot and N5. `sys-stats` and `task-stats` after the boot and after N5 (the user measures). Heap diagram, memory map, tracker.
  - Final normal build: rebased onto `4728fdd` (with the task_stats_overflow fix), CM4 hex md5 `e8db991b…`. All REGRESSION items of the changed areas, run by this session (decision of the orchestrator, 2026-12-08):
  - Base: B1 full builds, 50 warnings = master `4728fdd`, none new; CM4 text 222 332 B, data 812 B, bss 259 916 B (master 215 052 / 808 / 253 812); CM7 unchanged. B2 ping 100 of 100. B3 USB console: no error counter above 0; every task stack has at least 25 % free except `[DS] UDP` (25 of 128 words after N5, the same value as on master). B4: all test switches off; no `-D` test switch in the build. Logs: `logs/t11_b2_ping.log`, `logs/t11_b4_switches.log`, `logs/t11_boot_usb.log`.
  - Network: N1 `reconnect` 100 of 100 first attempts on ports 2008, 2011, 2020 and the new 2025; N2 after 200 `synabort` connects a normal connect works; N3 `cliout 20` output lengths constant, `quit 20` 0 failures; N4 `reconnect 200` 200 of 200, `pipe 96 5` 77 000–107 000 reads/s, `single 2000` 1 748 reads/s; N5 30 minutes: no halt, 0 errors, 0 % ping loss (359 803 packets), 4 774 of 4 774 UDP bursts complete, minimum free heap 115 352 B; N6 a 25 s cable pull during `netstress.py`: link down 0 → 1, 48 network buffers free, 0 buffer failures, ping works (a first run is not counted: the user could not pull the cable as asked). Logs: `logs/t11_network_n1_n3_c2.log`, `logs/t11_network_n4.log`, `logs/t11_n5_netstress.log`, `logs/t11_n6_cable.log`. In both N6 runs the UDP counters of `netstress.py` stopped after the pull while TCP went on; the board answered all TCP requests, so this is the behaviour of the host script.
  - Parameters (`t11_params.py`, register numbers from the header): P1 save into set 7, reboot, load set 7: the value comes back, then set 0 is active again; P2 NaN and infinity refused (-10), writes to read-only registers refused (-5), also to the new `FW_UPDATE_STATE` and `FW_LAST_RESULT`, a good value accepted (2); P3 select, save and load over the TCP CLI. A first run had a wrong check in the script (it expected 0 for an accepted register write; the library replies 2) and is kept as `logs/t11_params_run1_check_fault.log`. Log: `logs/t11_params.log`. Set 7 (the spare set) holds the test value of parameter 17.
  - Console: C1 `help`, `sys-stats`, `task-stats` complete on the USB console and the TCP CLI (19 tasks); C2 `emptyline` and `longline` as in the tcp_servers spec. Logs: `logs/t11_boot_usb.log`, `logs/t11_c1_tcp.log`, `logs/t11_network_n1_n3_c2.log`.
  - Memory layout: M1 only the sections after `.text` move (the code is larger); `.cm7_code` (0x081C_0000), the shared block, the ADC store and the start of `.data` and `.bss` are unchanged, and the CM7 sections are equal to master; the linker ASSERTs pass. M2 `memory_map.html`: the QSPI rows (update slot, record), the bank 1 row (second image slot), and section 5 generated again. Log: `logs/t11_m1_sections.log`.
  - Heap measurement (final build): free heap 50 s after boot 143 400 B; minimum free heap after N5 115 352 B; `[A] FW Update` 307 words free at boot, 301 after N5, of 384. All values in `heap_section.py` are measured ("m"). Logs: `logs/t11_heap_boot.log`, `logs/t11_heap_after_n5.log`.
  - Option bytes before T11 and after the master flash: all 25 lines equal. The board runs the `4728fdd` firmware.
  - After T11 (2026-12-13, decision of the user): `FIRMWARE:RESET` is renamed `FW:RESET`. Only the command string and its help text change (CM4 text −8 B); a full build gives 50 warnings, none new, and the image has only `FW:RESET`, `FW:STATUS`, `FW:APPLY`, `FW:ROLLBACK`. Not tested again on the board.

**Caution:** do not write bank 1 before T2 is done and U9 is decided. The first write erases the Portenta bootloader. Keep the probe connected for all tests from T7 on.

### 6.8 Rig time

About four sessions of one to two hours: T2 (30 min, read only), T5–T6 (2 h), T7–T8 (2 h, with the user for the power cuts), T9–T11 (2 h plus the 30-minute N5 run).

## 7. Findings during the work

| ID | Finding | Test before | Fix | Test after |
|---|---|---|---|---|
| F1 | `taskStats()` (`taskstats.c`) writes the task table with no length check. With 19 tasks (T6 adds `[A] FW Update`) the table is about 1 028 bytes, plus its end marker. The USB console output buffer `cOutputString[1024]` (`console.c`) then overflows by about 5 bytes, onto `xCreatedAppUSBInfoTask` and `xCreatedAppUSBCLITask`, and the USB console stops. The TCP CLI buffer (`TCPConsole.c`, also 1 024 bytes) overflows too, onto `xCreatedAppTCPCLITask`, which is not used after the start, so the TCP CLI still works. The console info page (`szList2[1024]`) has the same risk. | T6 build, after a reset: one `con.py` call with `sys-stats` and `task-stats`, then `sys-stats` 30 s later: no answer. Master `e0da178` (18 tasks): both calls answer. Symbol order from the `.elf`. Log: `logs/f1_usb_taskstats_before.log`, `logs/t6_usb_console_master.log`. | Not in this spec: the user decided on 2026-12-08 that a separate spec fixes F1 (proposed fix: a length for `taskStats()` / `systemStats()` with `snprintf` and a clean cut, and 2 048-byte output buffers for the USB console and the TCP CLI). **Merge order:** the F1 fix must be on master before this spec, or merge with it; otherwise the USB console of master stops after one `task-stats`. | — |

## Scripts

| Script | Use |
|---|---|
| `test_make_image.py BIN` | T3: image tool cases (host only). |
| `t11_params.py IP` | T11: REGRESSION P1–P3 with the new register numbers. |
| `t11_n6_cable.py` | T11: REGRESSION N6, a cable pull during `netstress.py` (interactive). |
| `t10_tool.py IP R1.fwu R2.fwu` | T10: `fw_update.py --apply` in both directions with release builds, USB console with 19 tasks. |
| `t9_fault.py IP A.fwu B.fwu` | T9: a failed copy and a bad staged image (`FWT:FAULT`), the warning latch. |
| `t8_powercut.py IP B.fwu` | T8: two real power cuts by the operator (interactive, in a terminal): during the erase/copy, and before the option-byte write. |
| `t8_apply.py IP A.fwu B.fwu [--before]` | T8: refusals, a reset at steps 1–6, install from INSTALL_READY and from STAGED, rollback in INTERLOCK and OFF, `SWAP_BANK` over SWD. |
| `t7_bank.py IP FILE.fwu CM7.elf [--before]` | T7: copy into the inactive bank, both bank CRCs, CM7 ISR profile, ST-LINK read-back. |
| `t6_download.py IP FILE.fwu [--before]` | T6: download cases, registers, CM7 counter and datastream during a download. |
| `t5_stage.py IP [--before]` | T5: staging, read-back, record, parameter save during the staging, reboot (test build `FW_STAGE_TEST`). |
| `build_compare.sh ROOT TAG` | Full CM7 + CM4 build (object files deleted first), sorted warnings and sizes, to compare with master. |

The run logs are in `logs/`.

**machine_task MB3 (2026-12-17):** pass. Apply and rollback are refused with STATE (19) in STANDBY and ON; apply is accepted in INTERLOCK and installs (bank 2 → 1, INSTALLED). Rollback in INTERLOCK: same gate, not sent ([machine_task](../../Pending/machine_task/machine_task.md), 6.1). The T8 STATE and INTERLOCK cases are done.
