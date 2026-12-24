# Spec: catch and report all failure hooks

**Status:** Closed 2026-12-15. F0–F6 done. Open item: the Reset part of T6 (spec machine_task, test MB2).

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
| CM7 `HardFault_Handler` | reads the fault registers into locals, `BKPT #0` (as CM4) | nothing is recorded; the HRTIM continues with the last duty (F0, T3) |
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

## 3. Decisions (user, 2026-12-14, after F0)

| ID | Subject | Options |
|---|---|---|
| FH1 | Scope | (a) **The FreeRTOS hooks, `configASSERT`, the create calls, the CPU fault handlers and `Error_Handler`, on both cores** (recommended: the failures of task_stack_sizing ended in these handlers). (b) The FreeRTOS hooks only. |
| FH2 | Action on a fatal failure | (a) **Record, safe state, then reset. The board starts in OFF and reports the failure** (recommended: no dead board; the supply does not start again without an operator command). (b) Record, safe state, then halt until a power cycle. (c) Halt if a debugger is connected (`C_DEBUGEN`), else reset. |
| FH3 | Safe state of the power stage | (a) **The fault code on either core turns off the HRTIM outputs with direct register writes, as the first step** (recommended). (b) Stop only the core that failed. |
| FH4 | Malloc failure | (a) **Count, record the task and size, set a WARNINGS bit, and continue. The caller handles the NULL** (recommended: keeps the network buffer case recoverable). (b) Each malloc failure is fatal. |
| FH5 | Storage of the record | (a) **A crash record in SRAM4 (D3, 0x3800_0000, not used today), in a NOLOAD section that a reset does not clear** (recommended). (b) The same, plus a copy in the QSPI flash at the next boot, so the record stays after a power loss. |
| FH6 | Create calls | (a) **Check each create call. A failure at boot is fatal, with a record** (recommended). (b) No change. |
| FH7 | Watchdog | (a) **Not in this spec: a separate spec for the IWDG** (recommended). (b) Add the IWDG in this spec. |

**Decided:**
- **FH1 (a):** all hooks, `configASSERT`, the create calls, the four CPU fault handlers and `Error_Handler`, on both cores. F0 showed that a CM7 bad access goes to `MemManage_Handler`.
- **FH2 (c):** record, safe state, then halt if a debugger is connected (`C_DEBUGEN`), else a system reset. The board starts in OFF and reports the failure.
- **FH3 (a):** the fault code on either core turns off the HRTIM outputs TA1 and TA2 with a direct register write, as its first step.
- **FH4 (a):** count, record the task and the size, set a WARNINGS bit, and continue.
- **FH5 (b):** the record in SRAM4, and at the next boot a copy in the QSPI flash, so that the record stays after a power loss. The QSPI keeps a log of many reports (user, 2026-12-14): an append-only ring of 128 B records (sequence number, CRC) in 2 sectors of its own at 0x0031_0000. It keeps the newest 32 to 64 reports.
- **FH6 (a):** check each create call; a failure at boot is fatal, with a record.
- **FH7 (a):** the IWDG is a separate spec.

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

- [x] **F0 – Confirm.** Run T1–T5 on master (a test build with `FAULT_TEST` 1). Record the results. *Done 2026-12-14: all five tests confirm the problem (section 7).*
- [x] **F1 – Decisions** FH1–FH7. *Done 2026-12-14 (section 3).*
- [x] **F2 – Crash record.** The SRAM4 area (FH5), the record type in `Common/header`, the boot report: `FW:CRASH`, the debug log, the status register, the WARNINGS bit. *Accept:* T2 record shown after a reset. *Done 2026-12-14: T2, T2b pass (section 7).*
- [x] **F3 – FreeRTOS hooks.** The malloc failed hook (FH4), the stack overflow hook to the record, `vAssertCalled` to the record. *Accept:* T1, T2, T4. *Done 2026-12-14: T1, T2, T4 pass.*
- [x] **F4 – Fault handlers and safe state.** HardFault, MemManage, BusFault, UsageFault and `Error_Handler` on both cores; the HRTIM outputs off (FH3); the action of FH2. *Accept:* T3, T5 (`Error_Handler`). *Done 2026-12-14: T3 (both cores, both paths), T5 pass.*
- [x] **F5 – Create calls.** Check each create call (FH6). *Accept:* T5 (create). *Done 2026-12-14: T5 passes. 19 checks changed in 15 files, 2 checks added (timer start, debug log queue). The 5 create calls in the datastream library (a separate repository) are not changed.*
- [x] **F6 – Records.** `FEATURES.md`, REGRESSION, the memory map (SRAM4), the register files and the DSHub profile, the tracker. *Accept:* T6, T7; the profile check passes. *Done 2026-12-15: T7 passes; the profile check passes (96 registers, 5 dashboards). T6: the bits stay set; the Reset part is open (machine_task MB2).*

## 6. Files

`CM4/Core/Src/main.c`, `CM7/Core/Src/main.c`, `CM4/Core/Src/stm32h7xx_it.c`, `CM7/Core/Src/stm32h7xx_it.c`, a new `Common/header/crash_record.h` and its source file, `CM4/application/header/FreeRTOSConfig.h`, the files with create calls, `Common/header/apptypes.h` (WARNINGS bits 10 and 11), the register files (`ds_sce2_cc_registers.h`, the descriptions csv, `registers.c`), the `FW:` console commands, `Documents_Tools/dshub/sce2_profile.rs`, `Documents_Tools/features/FEATURES.md`, `Documents_Tools/specs/REGRESSION.md`, `Documents_Tools/memory_map.html`. Scripts and `logs/` in this folder.

**Changed (2026-12-15):** new `Common/header/crash_record.h`, `Common/Src/crash_record.c` (both cores), `CM4/application/header/crash_log.h`, `CM4/application/source/crash_log.c`; the 5 linker scripts (`RAM_D3`, `.crash_record`); `stm32h7xx_it.c` and `main.c` of both cores; `FreeRTOSConfig.h` (`traceMALLOC`); `flash_store.c/.h` (crash log requests, boot copy); `registers.c`, `ds_sce2_cc_registers.h`, the descriptions csv; `apptypes.h`; `taskstats.c` (malloc line); `TCPIP.c` (boot line, queue check); 14 files with `CREATE_FAILED()`; `application_config.h` (`FAULT_TEST` 0). `g_stack_overflow_task` is removed: `Done/task_stack_sizing/overflow.sh` no longer applies; `FW:CRASH` shows the task name. The makefiles (not in git) need `crash_record.c` (both cores) and `crash_log.c` (CM4) in `subdir.mk` and `objects.list`.

**Shared files:** the linker scripts (all five, for the SRAM4 section) and `application_config.h` (the `FAULT_TEST` switch). Ask the orchestrator before a change.

**Note:** a new status register moves the register indices. Host scripts must take the indices from the header.

## 7. Results

### F0 – master 4f951eb, test build `FAULT_TEST` 1 (2026-12-14)

| Test | Result on master | Log |
|---|---|---|
| T1 malloc | 146 blocks of 1 KB, then NULL. Free heap 151 048 → 368 B. No counter, no report, no WARNINGS bit. "Network Buffer Failures" stays 0. Only "Minimum Free Heap" (368) shows it. The board continues. | `logs/f0_t1_malloc.log` |
| T2 assert | CM4 halts in `vAssertCalled` (no ping, no console). After a reset: no file, no line, no record. | `logs/f0_t2_assert.log` |
| T3 CM4 | Lockup: DHCSR `S_LOCKUP` set, PC in `HardFault_Handler` at `BKPT`. CFSR 0x8200 (precise bus fault), BFAR 0x6000_0000, HFSR `FORCED`. Nothing recorded. CM7 continues. | `logs/f0_t3_cm4.log` |
| T3 CM7 | CM7 stays in the empty loop of `MemManage_Handler` (CFSR 0x82, MMFAR 0x6000_0000: the CM7 MPU). With `REGULATOR_ENABLE` 1, HRTIM `OENR` = 0x0B before and after the fault (TA1, TA2, TB2 on, also 5 s later). CM4 does not see it: `REGULATOR_STATE` stays 3. | `logs/f0_t3_cm7.log` |
| T4 overflow | `STACK_OVERFLOW_TEST` 1, a float register write over UDP: CM4 halts in `vApplicationStackOverflowHook`, name "[DS] UDP". After a reset the name is empty. | `logs/f0_t4_overflow.log` |
| T5 `Error_Handler` | CM4 halts in `Error_Handler` (no ping). No record. | `logs/f0_t5_error.log` |
| T5 create | `xQueueCreate` too large: NULL handle, no report, the code continues. | `logs/f0_t5_create.log` |

**Findings of F0 (in addition to section 1):**
- The malloc failed hook is empty in effect: `ipconfigHAS_PRINTF` is 0, so `FreeRTOS_printf` compiles to nothing.
- A CM7 fault leaves the power stage on with a fixed duty and no regulation. CM4 does not find it. This is the largest risk.
- The CM7 MPU sends a bad access to `MemManage_Handler`, not to `HardFault_Handler`. Thus all four fault handlers need the new code.
- Clean build of master in a worktree: CM7 6 warnings, CM4 43 (the same 43 with the F0 test code).

**Test method.** `FAULT:TEST MALLOC|ASSERT|HARDFAULT [addr]|HARDFAULT7|ERROR|CREATE` (CM4 console). `HARDFAULT` reads 0x6000_0000 (FMC bank 1, not configured). `HARDFAULT7` writes a magic word at the end of the 4 KB SHARED area (0x2407_BFFC, not in `shared_data_t`); the CM7 main loop then reads 0x6000_0000. Scripts: `swdstate.sh CM4|CM7` (DHCSR, PC, LR, xPSR, fault registers, HRTIM `OENR` over SWD), `dsreg.py` (register read and write over TCP or UDP), `con.py` (USB console).

### After the fix – build rtos/failure-hooks, test build `FAULT_TEST` 1 (2026-12-14)

| Test | Before (master) | After | Log |
|---|---|---|---|
| T1 malloc | no counter, no report | `sys-stats`: "Malloc Failures: 1 (last: 1032 B, task [A] USB CLI)"; WARNINGS bit 11 (0x800); the board continues | `logs/after_t1_malloc.log` |
| T2 assert | halt; no record | reset; `FW:CRASH`: `#1 CM4 ASSERT task=[A] USB CLI main.c:757`; `CRASH_COUNT` 1, `CRASH_CAUSE` 1; WARNINGS bit 10 | `logs/after_t2_assert.log` |
| T2b power loss | — | 2 records in the log, then a power cycle (user): the same 2 records; no false record from the random SRAM4 content | `logs/after_t2b_power.log` |
| T3 CM4, no debugger | lockup at `BKPT` | `OENR` 0x0B before; reset; the board starts in OFF (`OENR` 0x08, `REGULATOR_ENABLE` 0); record `HARDFAULT`, PC 0x081025B4 (`prvFaultTest`, the bad read), CFSR 0x8200, BFAR 0x6000_0000; the boot line in the debug log | `logs/after_t3_cm4.log` |
| T3 CM4, debugger | — | `dbghold.sh CM4`: DHCSR C_DEBUGEN 1; the core halts in `finish()`; `OENR` 0x08 (TA1, TA2 off) | `logs/after_t3_cm4_debugger.log` |
| T3 CM7, no debugger | MemManage loop; `OENR` 0x0B stays | `OENR` 0x0B before; reset; `OENR` 0x08, `REGULATOR_ENABLE` 0; record `CM7 MEMMANAGE`, PC 0x00001666 (the bad read), CFSR 0x82, MMFAR 0x6000_0000 | `logs/after_t3_cm7.log` |
| T3 CM7, debugger | — | `dbghold.sh CM7`: the core halts in `MemManage_Handler` → `finish()`; `OENR` 0x08 | `logs/after_t3_cm7_debugger.log` |
| T4 overflow | halt; the name is lost at a reset | reset; record `STACK_OVERFLOW`, task "[DS] UDP" | `logs/after_t4_overflow.log` |
| T5 `Error_Handler` | halt; no record | reset; record `ERROR_HANDLER`, PC 0x081025D5 (`prvFaultTest`, the caller) | `logs/after_t5.log` |
| T5 create | NULL handle; the code continues | reset; record `CREATE`, `main.c` line 788 | `logs/after_t5.log` |
| T6 WARNINGS | — | bits 10 and 11 set (0xC00); they stay for 30 s and after `FW:CRASH CLR`. The operator Reset (system command 5) cannot be tested: it fails `configASSERT(xTaskToNotify)` (finding F-A). **Open item:** the Reset part of T6 moves to spec machine_task, test MB2 | `logs/after_t6_warnings.log` |
| Crash loop | — | `MX25L_FORCE_OFFLINE` (no copy possible): crash 1 `HARDFAULT`, crash 2 `ASSERT`, crash 3 `ERROR`. After crash 3 the core halts in `finish()` (C_DEBUGEN 0, no ping), `OENR` 0x08. The slot keeps the first record (`HARDFAULT`, its PC), `count` 3, `last_cause` 7, `last_pc` of the `Error_Handler` caller. The next boot with the QSPI copies it as `#6 ... n=3` | `logs/after_crash_loop.log` |
| Reset scope | — | a CM4 crash resets CM7 too: the CM7 tick goes from 119 562 to 50 499 ms | `logs/after_reset_scope.log` |

**Findings after the fix:**
- **F-A (in master, spec machine_task fault A):** the operator Reset (system command 5 over datastream) notifies the machine task, which is not created. `configASSERT(xTaskToNotify)` fails in `tasks.c` line 7845. On master this halts CM4 with the interrupts off; now the board records it and resets (`logs/after_t6_warnings.log`). Thus no operator Reset works today, and the WARNINGS bits clear only at a reboot.
- **F-B:** C_DEBUGEN stays set after a debugger disconnects. Only a power-on reset clears it. After a debug session, a crash therefore halts the core (FH2 c) until the next power cycle. Seen in T2b: a CM7 crash halted CM7 and its record stayed in SRAM4.
- **F-C (in master):** the CM7 HAL tick runs 3.75 times too fast (79 323 ms of `uwTick` in 21.1 s; CM4: 1.00). The CM7 `uptime_ms` in a record is in CM7 ticks (`logs/after_reset_scope.log`).
- **F-D (test build only):** the AXI SRAM (64-bit ECC) lost the last 32-bit write of CM7 at the reset. The CM7 test word stayed set, and CM7 crashed again at the next boot (record #7 of run 1, `logs/after_t3_cm7.log`). The test build now clears the word at the CM4 boot. The crash records are in SRAM4 (32-bit): each record passed its CRC check after the reset.
- **F-E:** the CubeIDE `clean` rule does not delete the objects of `CM4/application/source`. A full build of master gives CM7 6 and CM4 44 warnings (not 40). REGRESSION B1 now tells this.

**T7 – REGRESSION, release build (`FAULT_TEST` 0), 2026-12-14/15:**

| # | Result | Log |
|---|---|---|
| B1 | no new warning (CM4 44 → 40, CM7 6 → 2); sizes below | — |
| B2 | 100 of 100 | `logs/t7_base.log` |
| B3 | no error counters; `stackrun.py run`: each task ≥ 25.4 % free (the same values as task_stack_sizing); `Minimum Free MSP` 660 of 1536 B (43 %) | `logs/t7_stackrun.log`, `logs/t7_run.csv` |
| B4 | `FAULT_TEST` 0, `STACK_OVERFLOW_TEST` 0, the other switches off | — |
| N1–N3 | 100 of 100 first attempts on 2008, 2011, 2020; synabort then a normal connect: ok; output lengths constant; 0 of 20 failed first commands | `logs/t7_network.log` |
| N4 | 200 of 200; 77 225–123 970 reads/s pipelined; 1 763 reads/s single | `logs/t7_network.log` |
| N5 | 30 minutes: no halt, 0 errors, 0 % ping loss (358 724 pings), minimum free heap 118 256 B, 0 network buffer failures; all stacks ≥ 25 % (`stackrun.py read N5`) | `logs/t7_n5_netstress.log` |
| P1, P3 | set 7: save, reboot, load with `CONTROL` + `SYS:COM 8` on the TCP CLI: parameter 12 = 8.75 (saved value); boot set 0 loaded again: 8.5 | `logs/t7_console_params.log` |
| P2 | 0 failures | `logs/t7_console_params.log` |
| C1 | TCP CLI: `help` (with `FW:CRASH`), `sys-stats`, `task-stats` complete. USB console: see F-F, F-G | `logs/t7_console_params.log` |
| C2 | empty line and long line as in the spec tcp_servers | `logs/t7_network.log` |

**More findings (in master, outside this spec):**
- **F-F:** an empty line on the USB console suspends the USB Info task (`vTaskSuspend`). If that task holds `UART_mutex` at that time, the USB CLI waits for the mutex with no time limit, and the USB console is dead until a reset (`logs/t7_console_params.log`: USB Info "S", USB CLI "B").
- **F-G:** on 2026-12-15 the USB console did not answer after a flash, on this build and on the master build the same way (`logs/usb_console_check.log`). The TCP CLI worked.
- **F-H (real-world evidence of F-A, machine_task fault A / MB2):** records #4 and #5 (`ASSERT tasks.c:7845`, task "[DS] TCP") came from the DSHub of the user on port 2009: a system command 1–7 from a client made a crash record and a reset, as designed. Before this spec the board halted until a power cycle.
- **Note:** `pset.py` saved into set 7, which held saved data before the test (`PARAMS_SETS_VALID` 0xA5). Its newest copy is now the test values. `pset.py` now refuses a set that holds data.

**Sizes (full builds, master 4f951eb → this spec):** CM4 text 222 516 → 228 548 B (+6 032), .bss 241 152 → 242 296 B (+1 144) and 1 280 B in SRAM4; CM7 text 34 708 → 36 012 B (+1 304), 1 280 B in SRAM4. Warnings: CM4 44 → 40, CM7 6 → 2 (the unused fault register variables are gone); no new warning.

**machine_task MB2 (2026-12-17):** pass. WARNINGS bits 10 and 11 stay set until the operator Reset; the Reset clears them and makes no crash record ([machine_task](../../Pending/machine_task/machine_task.md), 6.1). The T6 Reset part is done.
