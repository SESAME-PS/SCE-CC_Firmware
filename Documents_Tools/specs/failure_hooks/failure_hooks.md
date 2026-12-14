# Spec: catch and report all failure hooks

**Status:** draft 2026-12-14. Decisions FH1–FH7 are open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

- **Facts (master 53c94b9, FreeRTOS kernel V11.1.0, heap_4, FreeRTOS+TCP `BufferAllocation_2`):**

| Failure point | Today | Problem |
|---|---|---|
| `vApplicationMallocFailedHook` (`CM4/Core/Src/main.c`) | `FreeRTOS_printf`, then `configASSERT(true)` | `configASSERT(true)` never fails: the failure is silent. The print can need the heap, which is full at that time. |
| `vApplicationStackOverflowHook` | halts, stores the task name in `g_stack_overflow_task` (task_stack_sizing) | a reset loses the name; nothing reports the overflow |
| `configASSERT` → `vAssertCalled` | interrupts off, halt | file and line only in local variables; a reset loses them; marked "TODO: Remove later". Used in the kernel, FreeRTOS+TCP and 8 application files. |
| Create calls (tasks, queues, semaphores, timers): 27 | some results are checked | a failed call that is not checked gives a NULL handle, and the code continues |
| CM4 `HardFault_Handler` (`stm32h7xx_it.c`) | reads the fault registers into locals, `BKPT #0` | with no debugger, `BKPT` in a HardFault gives a lockup; nothing is recorded |
| `MemManage`, `BusFault`, `UsageFault` (both cores) | empty loop | nothing is recorded |
| CM7 `HardFault_Handler` | empty loop | nothing is recorded; the HRTIM continues with the last duty |
| `Error_Handler` (both cores) | interrupts off, loop | nothing is recorded |
| HAL `assert_failed` | empty; `USE_FULL_ASSERT` off | — |

- **Safety:**
  - No watchdog runs on either core. After a halt, the board stays dead until a power cycle.
  - If CM4 halts, CM7 continues to regulate with no supervision.
  - If CM7 halts, the HRTIM continues to make the PWM with the last duty.
- **Network buffers:** with `BufferAllocation_2`, each network buffer comes from `pvPortMalloc`. When the heap is full, the malloc failed hook is called. FreeRTOS+TCP handles the NULL and counts it in `sys-stats` ("Network Buffer Failures"). A rule "each malloc failure is fatal" makes this recoverable case a crash.
- **Seen in task_stack_sizing:** the `[DS] UDP` overflow damaged the `[DS] TCP` TCB and ended as a HardFault in `xTaskPriorityDisinherit`, with no record.
- **Goal:** each failure hook and fault handler gives a known reaction: the power stage goes to a safe state, a record of the failure stays after the reset, and the operator sees the failure at the next boot.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Each FreeRTOS failure hook, `configASSERT`, each CPU fault handler and `Error_Handler` (scope FH1) has a defined reaction. No handler is an empty loop, and no handler is silent. |
| R2 | On a fatal failure, the HRTIM outputs are off before any other step (FH3). |
| R3 | A crash record holds: magic, cause, core, task name, file and line (assert), the fault status registers (`CFSR`, `HFSR`, `MMFAR`, `BFAR`), the PC, LR and xPSR from the stacked frame, the uptime, and a crash count. A reset does not clear it (FH5). |
| R4 | At the next boot, the firmware reports the record: the console command `FW:CRASH`, the debug log, a status register, and a WARNINGS bit. The firmware only sets the bit. Only the operator Reset clears it. |
| R5 | A malloc failure is counted, with the task name and the requested size, and it sets a WARNINGS bit (FH4). It does not halt a recoverable network buffer case. |
| R6 | Each create call at boot is checked. A failure is a fatal failure with a record (FH6). |
| R7 | The fault code uses no heap, no RTOS call and no HAL call. It works with a damaged stack and a damaged heap. |
| R8 | The test switch `FAULT_TEST` is 0 in each committed build. |
| R9 | The feature list, REGRESSION, the memory map (SRAM4 area) and the DSHub profile (new register) are updated. |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| FH1 | Scope | (a) **The FreeRTOS hooks, `configASSERT`, the create calls, the CPU fault handlers and `Error_Handler`, on both cores** (recommended: the failures of task_stack_sizing ended in these handlers). (b) The FreeRTOS hooks only. |
| FH2 | Action on a fatal failure | (a) **Record, safe state, then reset. The board starts in OFF and reports the failure** (recommended: no dead board; the supply does not start again without an operator command). (b) Record, safe state, then halt until a power cycle. (c) Halt if a debugger is connected (`C_DEBUGEN`), else reset. |
| FH3 | Safe state of the power stage | (a) **The fault code on either core turns off the HRTIM outputs with direct register writes, as the first step** (recommended). (b) Stop only the core that failed. |
| FH4 | Malloc failure | (a) **Count, record the task and size, set a WARNINGS bit, and continue. The caller handles the NULL** (recommended: keeps the network buffer case recoverable). (b) Each malloc failure is fatal. |
| FH5 | Storage of the record | (a) **A crash record in SRAM4 (D3, 0x3800_0000, not used today), in a NOLOAD section that a reset does not clear** (recommended). (b) The same, plus a copy in the QSPI flash at the next boot, so the record stays after a power loss. |
| FH6 | Create calls | (a) **Check each create call. A failure at boot is fatal, with a record** (recommended). (b) No change. |
| FH7 | Watchdog | (a) **Not in this spec: a separate spec for the IWDG** (recommended). (b) Add the IWDG in this spec. |

## 4. Tests

The test switch `FAULT_TEST` (0 in each commit) adds the console command `FAULT:TEST <kind>`. Each kind makes one failure.

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `FAULT:TEST MALLOC`: allocate until the heap is full | no counter, no report | the counter, the task name and the WARNINGS bit are set; the board continues |
| T2 | `FAULT:TEST ASSERT`: `configASSERT(0)` | halt; no record after a reset | the record holds the file and line; `FW:CRASH` shows it after the reset |
| T3 | `FAULT:TEST HARDFAULT` on CM4, then on CM7 (a write to a bad address) | lockup or halt; no record | the HRTIM outputs are off (read over SWD); a record; a reset; `FW:CRASH` shows the PC |
| T4 | `STACK_OVERFLOW_TEST` 1 (task_stack_sizing), a register write over UDP | the name is in RAM only; a reset loses it | the record holds the task name after the reset |
| T5 | `FAULT:TEST ERROR` (`Error_Handler`), and `FAULT:TEST CREATE` (a create call that fails) | halt; no record | a record and a reset (FH2) |
| T6 | The WARNINGS bits after T1–T5, then the operator Reset | — | the bits stay set until the Reset; the Reset clears them |
| T7 | REGRESSION Base (with `stackrun.py`), Network and Parameters | — | pass |

## 5. Targets

- [ ] **F0 – Confirm.** Run T1–T5 on master (a test build with `FAULT_TEST` 1). Record the results.
- [ ] **F1 – Decisions** FH1–FH7.
- [ ] **F2 – Crash record.** The SRAM4 area (FH5), the record type in `Common/header`, the boot report: `FW:CRASH`, the debug log, the status register, the WARNINGS bit. *Accept:* T2 record shown after a reset.
- [ ] **F3 – FreeRTOS hooks.** The malloc failed hook (FH4), the stack overflow hook to the record, `vAssertCalled` to the record. *Accept:* T1, T2, T4.
- [ ] **F4 – Fault handlers and safe state.** HardFault, MemManage, BusFault, UsageFault and `Error_Handler` on both cores; the HRTIM outputs off (FH3); the action of FH2. *Accept:* T3, T5 (`Error_Handler`).
- [ ] **F5 – Create calls.** Check each create call (FH6). *Accept:* T5 (create).
- [ ] **F6 – Records.** `FEATURES.md`, REGRESSION, the memory map (SRAM4), the register files and the DSHub profile, the tracker. *Accept:* T6, T7; the profile check passes.

## 6. Files

`CM4/Core/Src/main.c`, `CM7/Core/Src/main.c`, `CM4/Core/Src/stm32h7xx_it.c`, `CM7/Core/Src/stm32h7xx_it.c`, a new `Common/header/crash_record.h` and its source file, `CM4/application/header/FreeRTOSConfig.h`, the files with create calls, `Common/header/apptypes.h` (WARNINGS bits 10 and 11), the register files (`ds_sce2_cc_registers.h`, the descriptions csv, `registers.c`), the `FW:` console commands, `Documents_Tools/dshub/sce2_profile.rs`, `Documents_Tools/features/FEATURES.md`, `Documents_Tools/specs/REGRESSION.md`, `Documents_Tools/memory_map.html`. Scripts and `logs/` in this folder.

**Shared files:** the linker scripts (all five, for the SRAM4 section) and `application_config.h` (the `FAULT_TEST` switch). Ask the orchestrator before a change.

**Note:** a new status register moves the register indices. Host scripts must take the indices from the header.
