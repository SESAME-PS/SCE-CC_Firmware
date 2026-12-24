# Spec: stack sizes of all tasks

**Status:** done 2026-12-14 (branch `rtos/task-stack-sizing`). K0–K5 done. Every CM4 task has ≥ 25 % free at the measured worst case; the main stack of each core has ≥ 43 % free.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

- **Facts (master 93d2183):**
  - The task stack sizes in `Common/header/application_config.h` are multiples of `configMINIMAL_STACK_SIZE` (64 words). Most of them were set long ago, with no measurement.
  - Memory map section 5 (`heap_section.py`) gives the free stack of each task at boot and after REGRESSION N5. N5 is a network stress test. It does not run all code paths of each task.
  - **Found in register_parameter_duplicates (2026-12-13):** one float parameter write over the TCP datastream (command 4) takes the `[DS] TCP` stack from 41–51 to **7 free words of 128 (5 %)**. Master has the same result. N5 does not show it. REGRESSION B3 (25 % free) fails.
  - `[DS] UDP` has 25 of 128 words free after N5 (20 %), below the 25 % limit (udp_request_bursts follow-up).
  - Some tasks have much more stack than they use: for example `[A] SDCard Logger` 960 words (536 free), `[A] Flash store` 512 (479 free), `[A] TCP DEBUG CLI` 512 (419 free). Each task stack comes from the FreeRTOS heap.
  - `configCHECK_FOR_STACK_OVERFLOW` is 1. Method 1 checks only the stack pointer at a task switch. Method 2 also checks the last 16 bytes of the stack, so it finds more overflows.
  - The `[A] Machine` task is not created today (machine_task fault A). Its size (`MACHINE_TASK_STACK_SIZE`, 128 words) is not measured.
  - The main stack (MSP, used by the interrupts) is 1 KB on each core (`_Min_Stack_Size` in the linker scripts). Nobody measured its use.
- **Goal:** each task gets a stack size from a measured worst case, with a fixed margin. Tasks that need more get more. Tasks that have too much give the heap back.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Each CM4 task stack has its worst-case use measured, with a test that runs all of its code paths (section 4). |
| R2 | Each stack size = worst case + margin (TS1), rounded up (TS2). After the change, each task has at least 25 % free at the worst case (REGRESSION B3). |
| R3 | The `[DS] TCP` and `[DS] UDP` tasks pass R2 after a parameter write, a register write, a bad write and N5. |
| R4 | The heap has at least the same free space as before at boot and after N5, or the user accepts the difference (TS3). |
| R5 | A stack overflow is found and reported, not silent (TS4). |
| R6 | `heap_section.py` and memory map section 5 show the new sizes and the measured values (CLAUDE.md "CM4 heap diagram"). The user measures `sys-stats` and `task-stats` after the boot and after N5. |
| R7 | The worst-case test stays in the spec folder, so a later spec can run it again. REGRESSION B3 refers to it. |

## 3. Decisions (taken 2026-12-13 by the user: option (a) for each, from the K0 data)

| ID | Subject | Options |
|---|---|---|
| TS1 | Margin over the measured worst case | (a) **The larger of 25 % and 32 words** (recommended: matches B3, and small stacks keep room for an interrupt frame and a library call). (b) 50 % for the network and datastream tasks, 25 % for the others. |
| TS2 | Rounding | (a) **Up to a multiple of 32 words** (recommended). (b) Up to a multiple of `configMINIMAL_STACK_SIZE` (64 words), as today. |
| TS3 | Tasks with too much stack | (a) **Make them smaller to the same rule, and give the space back to the heap** (recommended). (b) Make only the small stacks larger; do not change the others. |
| TS4 | Overflow detection | (a) **`configCHECK_FOR_STACK_OVERFLOW` 2, and the hook stores the task name and halts in a known place** (recommended). (b) Keep method 1. |
| TS5 | Main stack (MSP) of CM4 and CM7 | (a) **Measure it with a fill pattern and record it; change it only if it has less than 25 % free** (recommended). (b) Not in this spec. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `[DS] TCP`: one float parameter write, one register write, one bad write (NaN), then `task-stats` on the TCP CLI | free < 25 % of 128 (7 words today) | free ≥ 25 % |
| T2 | `[DS] UDP`: the same writes over UDP, then N5 | free < 25 % | free ≥ 25 % |
| T3 | Worst-case run for each task: all CLI commands of the USB and TCP consoles (with `task-stats`, `sys-stats`, `REG:R/W`, `ADC:STORE`, `FW:STATUS`), a firmware download (port 2025), a parameter Save and Load, an ADC calibration, an ANA board I2C fault, a log dump, the debug log, a cable pull (N6), then N5. Read `task-stats` after each step | any task below 25 % free | every task ≥ 25 % free and ≤ the TS3 rule |
| T4 | Overflow detection: a test build with one task stack made too small | method 1 misses it, or no report | the hook reports the task name (TS4) |
| T5 | Heap: `sys-stats` free heap at boot and the minimum after N5 | — | R4 |
| T6 | MSP: fill pattern on both cores, then T3 (TS5) | free < 25 % | recorded; ≥ 25 % |
| T7 | REGRESSION Base and Network lists | — | pass |

## 5. Targets

- [x] **K0 – Confirm.** Run T1, T2 and T3 on master. Record the worst case of each task. *Done 2026-12-13 (section 8): F1 found on master; worst cases measured on the M512 build.*
- [x] **K1 – Decisions** TS1–TS5, from the K0 data. *Done 2026-12-13: option (a) for each.*
  - TS1 (a): free ≥ the larger of 25 % and 32 words: size ≥ used / 0.75 and size ≥ used + 32.
  - TS2 (a): round up to a multiple of 32 words.
  - TS3 (a): tasks with too much stack get smaller; the space goes back to the heap.
  - TS4 (a): `configCHECK_FOR_STACK_OVERFLOW` 2; the hook stores the task name and halts.
  - TS5 (a): measure the MSP of both cores with a fill pattern; change it only below 25 % free.
  - Sizes from this rule (words): `[DS] UDP` 192, `[DS] TCP` 192, `IP-task` 224, `EMAC-task` 128, `[A] SDCard Logger` 576, `[A] USB CLI` 320, `[A] Flash store` 192, `[A] TCP DEBUG CLI` 128, `[A] TCP CLI` 352, `[A] FW Update` 128, `[A] USB Info` 384, `[A] Log Dump` 224, `[A] ADC Cal` 192, `[A] ANA Board` 160, `Tmr Svc` 96. No change: `[A] Supervisor` 128, `[A] LED1/2` 64, `IDLE` 64 (`configMINIMAL_STACK_SIZE`, used by other sizes). Total 5 728 → 3 808 words (7.5 KB back to the heap).
- [x] **K2 – New sizes** in `application_config.h`, and `DS_TCP_TASK_STACK_SIZE` / `DS_UDP_TASK_STACK_SIZE` in `ds_app_config.h` for the datastream tasks (F3). Remove the unused "TCP/UDP Datastream control interface" blocks from `application_config.h` (F3; the orchestrator gave the file 2026-12-13). *Accept:* T1, T2, T3 pass; F1 test T2a passes. *Done 2026-12-14 (section 8): every task ≥ 25 % free.*
- [x] **K3 – Overflow detection** (TS4). *Accept:* T4 passes. *Done 2026-12-14: method 2; the hook stores the name in `g_stack_overflow_task` and halts; test switch `STACK_OVERFLOW_TEST` (0) in `ds_app_config.h`; `overflow.sh` reads the result over SWD.*
- [x] **K4 – MSP** (TS5). *Accept:* T6 recorded. *Done 2026-12-14: fill pattern (`Common/header/msp_fill.h`) at the start of `main()` on both cores; `sys-stats` line `Minimum Free MSP`; `msp.sh` reads both cores over SWD. Before: CM4 14 %, CM7 20 % free. `_Min_Stack_Size` 0x400 → 0x600 in the 5 linker scripts (user decision: 1.5 KB on each core). After: CM4 ≥ 656 of 1536 B free (43 %), CM7 724 of 1536 B (47 %).*
- [x] **K5 – Records.** `heap_section.py` and memory map section 5 with measured values; REGRESSION B3 refers to the T3 script; the tracker. *Accept:* T5, T7 pass. *Done 2026-12-14: heap diagram and memory map (D2, DTCM, section 5), REGRESSION B3, `FEATURES.md`, the tracker.*

## 6. Files

Changed: `Common/header/application_config.h`, `CM4/application/header/ds_app_config.h`, `FreeRTOSIPConfig.h`, `FreeRTOSConfig.h`, `CM4/Core/Src/main.c`, `CM7/Core/Src/main.c`, `CM4/application/source/taskstats.c`, new `Common/header/msp_fill.h`, the 5 linker scripts (`CM4/STM32H747XIHX_FLASH.ld`, `_RAM.ld`; `CM7/STM32H747XIHX_FLASH.ld`, `_FLASH_BANK1.ld`, `_RAM.ld`), the host stub `specs/Done/task_stats_overflow/host_test/stubs/msp_fill.h` (the host test passes: `logs/host_taskstats_after.log`), and the records below. Scripts here: `stackrun.py`, `overflow.sh`, `msp.sh`, `build.sh`, `con.py`, `netstress.py` (starts its UDP and ping load again after a cable pull).

Planned list:

`Common/header/application_config.h` (shared file: ask the orchestrator), `CM4/application/header/FreeRTOSConfig.h` (TS4), `CM4/Core/Src/main.c` (the overflow hook), the datastream task sizes (`ds_app_config.h` or the library defaults), the linker scripts only if TS5 needs it (shared files), `Documents_Tools/heap_diagram/heap_section.py`, `Documents_Tools/memory_map.html`, `Documents_Tools/specs/REGRESSION.md`. Scripts and `logs/` in this folder.

**Note:** this spec changes `application_config.h`, a shared file. Only one session at a time may hold it.

## 7. Findings

| ID | Finding | Test before the fix | Test after the fix |
|---|---|---|---|
| F1 | **`[DS] UDP` stack overflow.** The datastream requests over UDP (T2a) take the `[DS] UDP` task to 0 free words of 128. The task writes below its stack: over the heap block header of the stack and the tail of the `[DS] TCP` TCB, which is directly below. The next parameter Save over TCP gave a HardFault in `xTaskPriorityDisinherit` in `[DS] TCP`; the board stopped (no ping, no console). | master 73862b2, 2026-12-13: `stackrun.py run` → T2a 0 free, crash at T3d (`logs/k0_master_run.log`, `logs/k0_master_crash.log`) | K2 build 2026-12-14: T2a then T3d, no crash; `[DS] UDP` 55 of 192 free (29 %) (`logs/k2_run.log`) |
| F2 | **The overflow hook does not stop.** `vApplicationStackOverflowHook` in `CM4/Core/Src/main.c` calls `configASSERT(true)`, which never fires. An overflow found by method 1 is silent. | master: the F1 overflow was silent, the board crashed later (`logs/k0_master_crash.log`) | T4 2026-12-14: PC in `vApplicationStackOverflowHook`, `g_stack_overflow_task` = "[DS] UDP" (`logs/t4_after.log`) |
| F3 | **Unused datastream defines.** The two blocks "TCP/UDP Datastream control interface" in `application_config.h` (`*_DATASTREAM_TASK_STACK_SIZE`, `_TASK_PRIORITY`, `_TASK_NAME`, `_PORT`) are not used anywhere; some values are wrong (UDP port 2010, the real one is 2011). User decision 2026-12-13: remove both blocks. The datastream library uses `DS_TCP_TASK_STACK_SIZE` / `DS_UDP_TASK_STACK_SIZE` (default 128 words in `ds_default_config.h`), which `ds_app_config.h` can set. | `grep` over the repository and the datastream library: no user of the 8 defines | K2: both blocks removed; a pointer to `ds_app_config.h` stays; the build passes |

## 8. Results

### K0 on master 73862b2 (2026-12-13), `stackrun.py`

Lowest free stack (words) after each step. The board crashed at T3d (F1), so T3d–T3h, T3f, T3i and N5 did not run on master. Record: `logs/k0_master.csv`.

| Task | Size | Lowest free | Free % | Step |
|---|---|---|---|---|
| `[DS] UDP` | 128 | **0** | **0 %** | T2a |
| `[DS] TCP` | 128 | **7** | **5 %** | T1 |
| `[A] USB Info` | 384 | 116 | 30 % | T3a (info page) |
| `[A] TCP CLI` | 384 | 143 | 37 % | T3b |
| `[A] Log Dump` | 256 | 105 | 41 % | T3c |
| other 14 tasks | — | — | 49–94 % | — |

### K0 on the measurement build M512 (2026-12-13)

M512 = master 73862b2 with `DS_TCP_TASK_STACK_SIZE` and `DS_UDP_TASK_STACK_SIZE` 512 in `ds_app_config.h` (user decision 2026-12-13; not committed). The other tasks have their master sizes. All steps ran from one boot; no crash. Records: `logs/k0_m512.csv`, `logs/k0_m512_run.log`, `logs/k0_m512_t3f.log`, `logs/k0_m512_n5.log`.

- **Probes** (`stackrun.py probe tcp|udp`, one request kind at a time from a fresh boot; `logs/k0_m512_probe_*.log`): the register write is the deepest request on both links. `[DS] UDP` uses 137 words, `[DS] TCP` 121 words. Thus 128 words overflow on UDP (F1) and leave 7 free on TCP.
- **T3f:** `stuck.sh run` (SDA held low by the TCA9555): `ERRORS=2`, `RECOVERIES=1`, `I2C_STATUS=0` after the recovery.
- **T3i + N5:** the user pulled the cable for about 20 s at about 690 s into N5. **Limit:** the UDP and ping threads of `netstress.py` stopped at the cable pull; only the TCP load ran for the full 30 minutes. Minimum free heap 109 176 B, 0 buffer failures.
- **Not run:** the commands in the `stackrun.py` header (reset, machine and logger commands, test commands); `write` on the SD card (no file commands in this build).

**Worst case of each task.** "Used" is the larger value of the master run and the M512 run (the info page and the TCP CLI gave higher values on master).

| Task | Size now | Used (words) | Free now | Step |
|---|---|---|---|---|
| `[DS] UDP` | 128 | **137** | **overflow** | register write (T2a) |
| `[DS] TCP` | 128 | **121** | **5 %** | register write (T1) |
| `[A] ADC Cal` | 192 | 144 | **25.0 %** | ADC calibration (T3e) |
| `[A] USB Info` | 384 | 268 | 30 % | info page (T3a) |
| `[A] TCP CLI` | 384 | 241 | 37 % | TCP CLI commands (T3b) |
| `[A] ANA Board` | 160 | 101 | 37 % | N5 |
| `[A] Log Dump` | 256 | 151 | 41 % | log dumps (T3c) |
| `[A] Supervisor` | 128 | 71 | 45 % | N5 |
| `IP-task` | 384 | 167 | 57 % | N5 |
| `[A] SDCard Logger` | 960 | 424 | 56 % | boot |
| `[A] USB CLI` | 640 | 235 | 63 % | N5 |
| `Tmr Svc` | 128 | 45 | 65 % | N5 |
| `[A] LED1`, `[A] LED2` | 64 | 23 | 64 % | boot |
| `EMAC-task` | 256 | 71 | 72 % | N5 |
| `[A] Flash store` | 512 | 135 | 74 % | Save and Load (T3d) |
| `[A] FW Update` | 384 | 93 | 76 % | download (T3g) |
| `IDLE` | 64 | 13 | 80 % | boot |
| `[A] TCP DEBUG CLI` | 512 | 93 | 82 % | boot |

### K2 + K3 build (2026-12-14)

Branch `rtos/task-stack-sizing` (not committed): the sizes of rule TS1, method 2, the hook, the MSP fill. Records: `logs/k2.csv`, `logs/k2_run.log`, `logs/k2_probe_udp.log`, `logs/k2_t3f.log`, `logs/k2_n5.log`.

- **First run not valid:** DSHub of the user was connected to port 2009; the datastream task serves one client, so each test connection was closed (`logs/k2_dshub_conflict*`). Not a firmware fault. The run was repeated with DSHub closed.
- **N5:** `netstress.py` now starts its UDP and ping load again after a cable pull. 30 minutes: 0 buffer failures, 4 578 of 4 585 UDP bursts complete, 0 % ping loss after the pull. Minimum free heap 121 376 B (M512 build: 109 176 B).
- **Cable pull:** about 36 s into N5. `link down` stayed 0: the pull was shorter than the 15 s PHY check. N6 is not complete.

| Task | Size | Used | Free | Step |
|---|---|---|---|---|
| `IP-task` | 224 | 167 | 25.4 % | N5 |
| `[A] SDCard Logger` | 576 | 424 | 26.4 % | boot |
| `[A] USB CLI` | 320 | 235 | 26.6 % | N5 |
| `[A] ADC Cal` | 192 | 141 | 26.6 % | T3e |
| `[A] FW Update` | 128 | 93 | 27.3 % | T3g |
| `[A] TCP DEBUG CLI` | 128 | 93 | 27.3 % | boot |
| `[DS] UDP` | 192 | 137 | 28.6 % | T2a |
| `[A] Flash store` | 192 | 135 | 29.7 % | T3g |
| `[A] Log Dump` | 224 | 151 | 32.6 % | T3c |
| `[A] ANA Board` | 160 | 101 | 36.9 % | N5 |
| `[A] USB Info` | 384 | 242 | 37.0 % | T3a |
| `[DS] TCP` | 192 | 121 | 37.0 % | T1 |
| `[A] TCP CLI` | 352 | 198 | 43.8 % | T3b |
| `EMAC-task` | 128 | 71 | 44.5 % | N5 |
| `[A] Supervisor` | 128 | 71 | 44.5 % | T3c |
| `Tmr Svc` | 96 | 45 | 53.1 % | N5 |
| `[A] LED1`, `[A] LED2` | 64 | 23 | 64.1 % | boot |
| `IDLE` | 64 | 13 | 79.7 % | boot |

**MSP (T6, before the TS5 change):** CM4 144 of 1024 B free (14 %); CM7 212 of 1024 B free (20 %). Both below 25 %: TS5 changes `_Min_Stack_Size` (K4).

### Final build (K2 + K3 + K4, 2026-12-14)

The same as the K2 build, plus `_Min_Stack_Size` 0x600. Records: `logs/k4.csv`, `logs/k4_run.log`, `logs/k4_t3f.log`, `logs/k4_n5.log`, `logs/k5_boot_stats.log`. DSHub closed.

- **Build:** clean; CM7 6, CM4 40 warnings (master: 6, 44). The linker ASSERTs pass. The build links with the scripts of the branch. CM4: MSP 0x3004_7A00–0x3004_7FFF, `.bss` end 0x3003_B380 (no change). CM7: MSP 0x2000_1678–0x2000_1C77, `_estack` 0x2000_1C78, above it only the empty `._dtcram`.
- **Full sequence + T3f:** no error. **N5 + N6:** cable pull > 20 s (`link down 2`), 30 minutes: 0 buffer failures, 0 RX frames lost, 0 TX failures, 4 779 of 4 790 UDP bursts complete, 0 % ping loss.
- **Every task ≥ 25 % free** (the same values as the K2 build ± 6 words). Lowest: `IP-task` 57 of 224 (25.4 %), `[A] SDCard Logger` 26.4 %, `[A] USB CLI` and `[A] ADC Cal` 26.6 %.
- **MSP (T6):** CM4 656 of 1536 B free at the worst (43 %; the boot is the worst case), 684 after N5; CM7 724 of 1536 B (47 %).
- **Heap (T5, R4):** free 53 s after the boot 143 400 → **151 080 B** (+7 680 B, the stacks of rule TS1); minimum free after the worst-case run and N5 115 352 → **123 032 B**. Total task stacks 5 728 → 3 808 words.

| Test | Before (master 73862b2) | After (final build) |
|---|---|---|
| T1 `[DS] TCP` after a register write | 7 of 128 free (5 %) | 71 of 192 (37 %) |
| T2 `[DS] UDP` after the UDP requests and N5 | 0 of 128, overflow and crash (F1) | 55 of 192 (29 %), no crash |
| T3 every task, worst case | 2 tasks below 25 % | all ≥ 25.4 % |
| T4 overflow | silent; crash later | halt in the hook, name `[DS] UDP` |
| T5 free heap at boot / minimum | 143 400 / 115 352 B | 151 080 / 123 032 B |
| T6 MSP CM4 / CM7 | 14 % / 20 % free | 43 % / 47 % free |
| T7 REGRESSION Base + Network | — | B1, B2, B3, N5, N6 pass (this section) |

## 9. Open items and follow-ups

- **Tasks that the firmware does not create** (Machine, Logger, PS, Regulator, UDP CLI): their sizes did not change and are not measured. Measure each one with `stackrun.py` when a spec creates it (for example machine_task).
- **F4 (follow-up):** `vApplicationMallocFailedHook` in CM4 `main.c` also calls `configASSERT(true)`, so a failed allocation is silent. Not in the scope of this spec.
- **Measurement method:** the high-water mark shows only the paths that the test runs, and an interrupt at the deepest point can add up to 26 words. The 32-word minimum of TS1 covers that. Run `stackrun.py` again after a spec that changes a task (REGRESSION B3).

**machine_task MB5 (2026-12-17):** pass. `[A] Machine`: 37 words used at the worst case → 96 words by TS1/TS2; 59 free (61 %) in the final build. All other tasks ≥ 25 % after the run and N5 ([machine_task](../../Pending/machine_task/machine_task.md), 6.1).
