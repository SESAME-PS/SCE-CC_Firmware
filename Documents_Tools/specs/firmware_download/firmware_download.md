# Spec: firmware download over TCP (port 2025)

**Status:** done 2026-12-07, branch `fw/firmware-download`. Created 2026-12-04 by target T8 of [tcp_servers.md](../Done/tcp_servers/tcp_servers.md) (decision D5). Decisions in section 4: FD1 = A (remove).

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

### Decisions (2026-12-07, by the user)

| ID | Decision | Effect |
|---|---|---|
| FD1 | **A – Remove** | The firmware download server is removed. Updates use the J-Link, the ST-Link or the Portenta bootloader (DFU). |
| FD2 | A (length + CRC32) – not used now | Preferred option if a later spec makes a TCP update path. |
| FD3 | B (QSPI staging + loader) – not used now | Preferred option if a later spec makes a TCP update path. Bank 1 keeps the Portenta bootloader. |

With FD1 = A, the defects F1–F6 and the requirements R1–R5 go away with the code. A TCP update path needs a new spec.

## 5. Targets

- [x] **T0 – Decisions FD1–FD3 recorded** (2026-12-07).
- [x] **T1 – Remove the firmware download code** (2026-12-07).
  - Remove `CM4/application/source/firmware.c` and `CM4/application/header/firmware.h`.
  - Remove `#include "firmware.h"` in `CM4/Core/Src/main.c`.
  - Remove the `FIRMWARE_DL_*`, `FIRMWARE_SECTORS` and `FIRMWARE_MAX_SIZE` macros in `Common/header/application_config.h` (shared file: the orchestrator gives it).
  - Remove the old socket helpers `prvOpenTCPServerSocket()`, `prvGracefulShutdown()` and `cmdSHUTDOWN_DELAY` in `TCPIP.c` and `TCPIP.h`. Only `firmware.c` used them (defect F2, tcp_servers 2.1).
  - Test: `check.sh` (source references, files, CM4 map file). Before: FAIL. After: PASS. Also a clean CM7 and CM4 build with no new warnings.
  - The task was never created, so the heap, the stacks and the CM4 binary do not change. The heap diagram does not change.
- [x] **T2 – Smoke test on the board** (2026-12-07). No flash was necessary: the T1 binaries are byte-identical to master ea53d48, which the board runs. The board runs, the console and the TCP servers work, and port 2025 does not accept a connection (`check.sh <board-ip>`).

### Results

| Target | Before | After |
|---|---|---|
| T1 | `check.sh` FAIL: 21 source references, 2 files, 294 map lines (`logs/T1_before.log`) | `check.sh` PASS: 0, 0, 0 (`logs/T1_after.log`). Clean CM7 and CM4 build, no new warnings (CM7 6, CM4 44, same lines). Both binaries are byte-identical to master: the linker had discarded the dead code. |
| T2 | — (the task was never created on master) | `check.sh 10.1.22.208` PASS: port 2025 refuses a connection; control ports 2008 and 2009 accept. `task-stats`: 18 tasks, no FIRMWARE DL task (`logs/T2_board.log`). |

## Scripts

- `check.sh [board-ip]` – test of T1/T2. Exit status 0 = PASS. Run it from the repository root after a build.
- `logs/` – the before and after results.

## 6. Follow-up

A working update path needs a new spec (FD2 = A, FD3 = B are the preferred options). The draft `firmware_update` goes to the orchestrator.
