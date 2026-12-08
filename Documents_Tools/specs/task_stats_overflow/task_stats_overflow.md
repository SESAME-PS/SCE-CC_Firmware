# Spec: task-stats overflows the console output buffers

**Status:** Done 2026-12-08 (waits for the merge). Created and started 2026-12-08, branch `cli/task-stats-overflow`, base master `e0da178`. Decision TSO1 = A (2026-12-08). Source: finding F1 of the firmware_update spec (hand-over note of 2026-12-08). The user decided that this fix is its own spec.

**Merge order:** this fix must reach master before or with `fw/firmware-update`. That branch adds a 19th task. Without this fix, the USB console of master stops after one `task-stats`.

## 1. Facts (master `e0da178`)

- `CM4/application/source/taskstats.c`: `taskStats(char *)` and `systemStats(char *)` write with `strcpy` and `sprintf`. They have no length check.
- Callers:
  - the CLI commands `task-stats` and `sys-stats` (`prvTaskStats`, `prvSystemStats` in `taskstats.c`). They get `xWriteBufferLen`, but they do not pass it on.
  - the USB console info page, `_os_show_statistics()` in `console.c`: `taskStats(szList2)`, with `static char szList2[1024]`.
- Output buffers (all static `.bss`, not heap):
  - `console.c`: `cOutputString[cmdUART_MAX_OUTPUT_SIZE]`, 1 024 bytes (USB console).
  - `TCPConsole.c`: `cOutputString[cmdMAX_OUTPUT_SIZE]`, 1 024 bytes (TCP CLI).
  - `console.c`: `szList1[1024]`, `szList2[1024]` (info page).
- The table has two header lines (about 130 bytes) and one line of about 45–50 bytes for each task.
  - 18 tasks (master): about 980 bytes. It fits.
  - 19 tasks (`fw/firmware-update` adds `[A] FW Update`): about 1 028 bytes and the end byte. It overflows by about 5 bytes.
- What the overflow overwrites (T6 `.elf` of `fw/firmware-update`):
  - after the USB buffer: `xCreatedAppUSBInfoTask`, `xCreatedAppUSBCLITask`, `UART_mutex`. The USB console stops until a reset. T1 of this spec found more: the next USB receive interrupt notifies the overwritten task handle, `configASSERT` in `xTaskGenericNotifyFromISR()` calls `vAssertCalled()`, and **all of CM4 stops** (no ping, no TCP).
  - after the TCP CLI buffer: `xCreatedAppTCPCLITask`. The code does not use it after the start, so the TCP CLI continues to work. The fault is hidden.
- The CLI framework (`FreeRTOS_CLI.c`) uses only the length that the console gives to `FreeRTOS_CLIProcessCommand()`. Its own `cOutputBuffer` (`configCOMMAND_INT_MAX_OUTPUT_SIZE`, 400) is not used by these consoles. The middleware copy `TCPCommandConsole.c` (also 1 024) is in `objects.list`, but no code starts it, and the linker removes its buffer.
- `str_write()` (USB) and `FreeRTOS_send()` (TCP) send `strlen()` bytes. A 2 KB string is permitted on both paths (`CDC_Transmit_HS` takes a `uint16_t` length).

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | `taskStats()` and `systemStats()` never write more than the buffer length that the caller gives, the end byte included. |
| R2 | When the buffer is full, the output stops at the end of a full line, and the last line is `...`. A line is never cut in the middle. |
| R3 | All callers give the real buffer length (`xWriteBufferLen`, `sizeof(szList2)`). |
| R4 | The USB console and the TCP CLI show the full table for at least 30 tasks (output buffers 2 048 bytes). |
| R5 | The output text for a table that fits does not change. |
| R6 | No change to shared files (`application_config.h`, `FreeRTOSIPConfig.h`, linker scripts, `.ioc`), and no change to the heap. |

## 3. Decision for the user

### TSO1 – Info page buffer `szList2`

The info page (`console.c`, toggled with an empty line) also writes the table into `szList2[1024]`. With R1–R3 it does not overflow, but with 19 tasks the last task line becomes `...`.

**Decision: A** (user, 2026-12-08).

| Option | Description |
|---|---|
| A (recommended) | Make `szList2` 2 048 bytes too. The info page shows the full table. +1 KB static RAM (total +3 KB). |
| B | Keep `szList2` at 1 024 bytes. The info page cuts the table with `...` at 19 tasks and more. Total +2 KB. |

## 4. Changes

1. `taskstats.c`:
   - `void taskStats(char *pcWriteBuffer, size_t xBufferLen)` and `void systemStats(char *pcWriteBuffer, size_t xBufferLen)`.
   - Each line goes into a small local line buffer with `snprintf`. The line is added to the output only if the line and the `...\r\n` marker both fit. If not, the function adds `...\r\n` and stops.
   - `prvTaskStats` and `prvSystemStats` pass `xWriteBufferLen`.
2. `taskstats.h`: the new prototypes (`systemStats` is added to the header, it was only in the `.c` file).
3. `console.c`: `taskStats(szList2, sizeof(szList2))`; `cmdUART_MAX_OUTPUT_SIZE` 1 024 → 2 048; `szList2` per TSO1.
4. `TCPConsole.c`: `cmdMAX_OUTPUT_SIZE` 1 024 → 2 048.

Files permitted: the four files above, this spec folder, `SPECS_TRACKER.md`. Added by the orchestrator on 2026-12-08: `Documents_Tools/heap_diagram/heap_section.py` and the section 5 that it generates in `memory_map.html`.

## 5. Tests

| ID | Test | Before (expected) | After (pass) |
|---|---|---|---|
| T1 | Rig, USB console, 19 tasks: test build of master with one idle dummy task (section 5.1). Reset, wait 48 s. One `con.py` call with `sys-stats` and `task-stats`. 30 s later, `con.py sys-stats`. | the second call gets no answer; the console stays dead until a reset | both calls answer; the table shows 19 tasks |
| T2 | Rig, TCP CLI port, 19 tasks (same build): `task-stats`, then `sys-stats`, on one connection. Check the ELF: the symbol after the TCP `cOutputString`. | the reply is longer than 1 023 bytes (overflow, hidden) | the full table; the reply length is below 2 048 |
| T3 | Host test (section 5.2): `taskStats()` and `systemStats()` with 19 and 40 fake tasks, buffer lengths 2 048, 1 024, 300 and 64, and guard bytes after the buffer. | 1 024 with 19 tasks: the guard bytes change | the guard bytes never change; a full table is the same text as before (R5); a small buffer ends with a full line and `...` (R2) |
| T4 | Clean CM7 and CM4 builds (`Release_Combined`) | — | no errors, no new warnings |
| T5 | `.map` and `size`: CM4 `.bss` | — | +2 KB (TSO1 = B) or +3 KB (TSO1 = A); no other section changes; heap the same |
| T6 | Regression C1 (`help`, `sys-stats`, `task-stats` on the USB console and the TCP CLI) and B3, on the normal build (18 tasks) | — | pass |

### 5.1 Dummy task test build (T1, T2)

The committed code does not change. A test file in this spec folder, `tso_dummy.c`, gives `__wrap_vRegisterTaskStats_CLICommands()`. It calls the real function, then creates one task ("TSO dummy", 128 words) that blocks for all time. The copied makefile adds `tso_dummy.o` and the linker option `-Wl,--wrap=vRegisterTaskStats_CLICommands`. The same test build, with this spec's fix, gives the "after" results.

### 5.2 Host test (T3)

`host_test/` in this spec folder: `taskstats.c` is compiled with the host `gcc` and small stub headers (FreeRTOS, FreeRTOS+TCP, `eth_counters.h`, `printf.h`). The stubs give fake task data. The test runs on master's `taskstats.c` (before) and on the fixed file (after).

## 6. Results (2026-12-08)

The 19-task test build is master (before) or the fix (after), with the dummy task of section 5.1. Logs are in `logs/`.

| ID | Before | After | Result |
|---|---|---|---|
| T1 | Call 1 answers (1 478 characters, 19 tasks). Call 2 gets no answer, and the board does not answer ping. CM4 PC = `vAssertCalled()` (main.c:711), LR = `xTaskGenericNotifyFromISR()`. Two runs, the same result (`t1_t2_before.log`, `t1_t2_before_run1.log`). | Both calls answer (call 2: 460 characters); ping OK (`t1_t2_after.log`). | Pass |
| T2 | TCP reply 1 028 bytes for a 1 024-byte buffer; the TCP CLI continues to work (`t2_before_tcp_only.log`). In the ELF, `xCreatedAppTCPCLITask` is directly after the buffer. | Full table, 1 028 bytes in a 2 048-byte buffer (`t1_t2_after.log`). | Pass |
| T3 | 19 tasks in 1 024 bytes: 1 028 bytes written, guard bytes changed. 10 of 20 cases changed the guard bytes (`t3_old.log`). | 0 of 20 cases. Small buffers end with `...`. The full texts are the same as before (`t3_old_ref.txt` = `t3_new_ref.txt`) (`t3_new.log`). | Pass |
| T4 | CM4 44, CM7 6 warning lines. | CM4 41, CM7 6; no new warning; none in the changed files (`t4_t5_build.log`). | Pass |
| T5 | CM4 `.bss` 232 016 bytes, text 215 044. | `.bss` 235 088 (+3 072), text 215 052 (+8). `ucHeap` the same (200 KB). | Pass |
| T6 | — | C1: `help`, `sys-stats`, `task-stats` complete on the USB console and the TCP CLI, no "not recognised". B3: no error counter above 0; the lowest task stack margin is 34 % (`[DS] UDP`, 43 of 128 words free, the same as master) (`t6_regression_after.log`). | Pass |

Info page (TSO1 = A): with 19 tasks, the page shows the full table, with no `...` (`info_page_after.log`).

**Stack cost** of the 160-byte line buffer in `prvStatsLine()` (the same command sequence on master and on the fix; words free, `stack_master.log`, `stack_fixed.log`):

| Task | Stack (words) | Master | Fix |
|---|---|---|---|
| `[A] TCP CLI` | 384 | 234 | 190 (49 %) |
| `[A] USB CLI` | 640 | 498 | 448 (70 %) |
| `[A] USB Info` | 384 | 166 | 160 (42 %) |

No stack size or heap value changes. The free-stack values in `heap_diagram/heap_section.py` for these three tasks are now about 45 words too high (see section 7).

## 7. Memory map and heap diagram

- `heap_diagram/heap_section.py` (orchestrator decision, 2026-12-08): the TCP CLI, USB CLI and USB Info lines have the boot values measured on the fix build (291, 457, 361 words free). The N5 values are the master N5 values minus the measured difference of the table above (176, 407, 355), marked "c". The script regenerated section 5 of `memory_map.html`.
- The other sections of `memory_map.html` (CM4 `.bss` +3 KB) are not changed here. The orchestrator refreshes them later.
