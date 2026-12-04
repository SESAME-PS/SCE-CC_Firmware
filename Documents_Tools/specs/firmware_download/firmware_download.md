# Spec: firmware download over TCP (port 2025)

**Status:** draft 2026-12-04, created by target T8 of [tcp_servers.md](../Done/tcp_servers/tcp_servers.md) (decision D5). No code is changed. The decisions in section 4 are open.

## 1. Context

`CM4/application/source/firmware.c` has a TCP server for a firmware download on port 2025 (`FIRMWARE_DL_PORT`). The tcp_servers spec did not change it (D5). This spec decides what to do with it.

Facts (2026-12-04, master `efc7c0e` plus the tcp_servers changes):
- No code calls `task_app_firmware_create()`. The task does not run. `main.c` includes `firmware.h` only.
- The flash calls are commented out: `HAL_FLASH_Program()` and `HAL_FLASHEx_Erase()`. Only `HAL_FLASH_Unlock()` runs (it is never locked again).
- The protocol: the client sends `D <size>`. The server "erases" and then accepts the image in chunks of `FLASH_BYTES_PER_CHUNK` (32) bytes. It replies with the remaining byte count after each chunk. There is no CRC, no signature, no image check, no bank swap and no reboot step.
- `FIRMWARE_DL_FLASH_ADDRESS` is 0x08100000, and the erase setup is bank 2, sectors 0–6 (7 × 128 KB, 0x08100000–0x081DFFFF).
- **Caution:** that range is the running firmware. The CM4 image starts at 0x08100000 (`CM4/STM32H747XIHX_FLASH.ld`), and the CM7 image is at 0x081C0000, inside the range. If the flash calls were enabled as they are, a download would erase the code that runs. Bank 1 (0x08000000) holds the original Portenta bootloader (home rig notes).
- The server still uses the old socket pattern of `TCPIP.c` (`prvOpenTCPServerSocket()`, `prvGracefulShutdown()`). It has the defects 2.1 and 2.5 of the tcp_servers spec.

## 2. Defects in the code

| ID | Defect |
|---|---|
| F1 | `lSent` is set to 0 only once, before the `for` loop. After a session ends with `lSent < 0`, each later session closes at once. |
| F2 | Old socket pattern: one aborted connect locks the port (tcp_servers 2.1); reconnect gap (2.5); 35 KB of heap for each session (2.4). |
| F3 | The receive timeout is set on `xListeningSocket` (the same socket only because of `FREERTOS_SO_REUSE_LISTEN_SOCKET`). |
| F4 | `errno` is not set to 0 before `strtoul()`, so an old `errno` value can refuse a correct size. |
| F5 | A chunk of a size other than 32 bytes (or the last remaining bytes) is counted in `flashOffset` but not written and not reported: TCP can split or join chunks, so a real download would lose data. |
| F6 | No image check (CRC or signature), no check of the target range, and no way to start the new image. |

## 3. Requirements (proposed)

| ID | Requirement |
|---|---|
| R1 | A download never erases or writes the running image. |
| R2 | The new image is checked (length and CRC, or a signature, per decision FD2) before the system uses it. |
| R3 | A failed or stopped download leaves the system able to boot the old image. |
| R4 | The server uses the `tcp_server` module (one client, no lock-out). |
| R5 | TCP is a byte stream: the receive path collects the data in full flash words, independent of how TCP splits it. |

## 4. Decisions for the user

### FD1 – Keep the firmware download?

| Option | Description |
|---|---|
| A | Remove `firmware.c`, `firmware.h` and the `FIRMWARE_DL_*` macros. Use the J-Link, the ST-Link or the bootloader for updates. |
| B | Keep the file as it is, and mark it as not used. |
| C | Make a working update path (FD2 and FD3). |

### FD2 – Image check (only for FD1 = C)

| Option | Description |
|---|---|
| A | Length and CRC32 of the image, sent before the data. |
| B | A signature (for example Ed25519) of the image. Needs a key and a signing step in the build. |

### FD3 – Where the new image goes (only for FD1 = C)

| Option | Description |
|---|---|
| A | Bank swap: write the new image into the other bank, then set the swap option and reset. Bank 1 now holds the Portenta bootloader, so this needs a plan for it. |
| B | A staging area in the QSPI flash (MX25L), and a small loader that copies it into bank 2 at boot. |
| C | The Portenta bootloader (DFU) only: no TCP download. Same as FD1 = A. |

## 5. Targets

- [ ] **T0 – Decisions FD1–FD3 recorded.**
- Next targets follow the decisions.

## Scripts

None yet. Put the scripts of this spec in this folder, and the run logs in `logs/`.
