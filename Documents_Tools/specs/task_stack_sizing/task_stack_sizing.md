# Spec: stack sizes of all tasks

**Status:** draft 2026-12-13. Decisions TS1–TS5 are open. No target has started.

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

## 3. Decisions (open)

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

- [ ] **K0 – Confirm.** Run T1, T2 and T3 on master. Record the worst case of each task.
- [ ] **K1 – Decisions** TS1–TS5, from the K0 data.
- [ ] **K2 – New sizes** in `application_config.h` (and `ds_app_config.h` for the datastream tasks, if their sizes are there). *Accept:* T1, T2, T3 pass.
- [ ] **K3 – Overflow detection** (TS4). *Accept:* T4 passes.
- [ ] **K4 – MSP** (TS5). *Accept:* T6 recorded.
- [ ] **K5 – Records.** `heap_section.py` and memory map section 5 with measured values; REGRESSION B3 refers to the T3 script; the tracker. *Accept:* T5, T7 pass.

## 6. Files

`Common/header/application_config.h` (shared file: ask the orchestrator), `CM4/application/header/FreeRTOSConfig.h` (TS4), `CM4/Core/Src/main.c` (the overflow hook), the datastream task sizes (`ds_app_config.h` or the library defaults), the linker scripts only if TS5 needs it (shared files), `Documents_Tools/heap_diagram/heap_section.py`, `Documents_Tools/memory_map.html`, `Documents_Tools/specs/REGRESSION.md`. Scripts and `logs/` in this folder.

**Note:** this spec changes `application_config.h`, a shared file. Only one session at a time may hold it.
