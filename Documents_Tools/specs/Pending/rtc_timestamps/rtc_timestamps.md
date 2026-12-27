# Spec: use the RTC time in the firmware

**Status:** Pending (merged 2026-12-24). No test remains in this spec since 2026-12-27; the user decides about Done. S0–S2e and S3 done; T6 (ADC anchor) passed on 2026-12-27 on a board with the ANA board and a working RTC; T2, T3 (SD card) moved to the spec sd_logger on 2026-12-27; the second interlock time passed in interlock_print. Decisions TS1–TS7 approved by the user on 2026-12-24. Branch `rtc/timestamps`. It uses the RTC of the spec `rtc_enable` (merged 2026-12-24, master 9d2c0e0).

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

- **Facts (checked again on master 9d2c0e0, after `rtc_enable`):**
  - **Time function:** `rtc_time_get()` (`CM4/application/source/rtc_time.c`) gives the UTC time (UNIX seconds and ms) and its validity. It takes a mutex, so it is for tasks only. Nothing in the firmware uses it yet, except the registers `RTC_TIME` and `RTC_STATUS` and the console `RTC:GET`.
  - **SD card files:** `get_fattime()` returns 0 (`CM4/FATFS/App/fatfs.c:50`, `_FS_NORTC` 0 in `CM4/FATFS/Target/ffconf.h:224`), so FatFs gives each file a date of 0.
  - **SD logger:** `generateTimestamp()` (`CM4/application/source/sdcard_logger.c:33`) does not give a fixed date. It is a counter that starts at 2024-07-11 22:38:00 and adds 2 s at each call. The year becomes 25 at the first call, and `% 12` and `% 31` can give month 0 and day 0. The log lines are placeholders ("new log entry data...") under a header of another product.
  - **Crash records:** a record has only `uptime_ms`, the HAL tick of the core (`Common/header/crash_record.h:75`). It has `reserved[4]` (0). The QSPI log keeps 32–64 records (`crash_log.c`), so after some restarts the operator cannot say when a crash occurred. The fatal path (`Common/Src/crash_record.c`) must not call the HAL or a blocking RTOS function, and it also runs on CM7.
  - **A/B records:** the header of each QSPI A/B copy (`ab_header_t`, `ab_record.c:22`) has `reserved[2]` (0). The parameter sets, the system record and the firmware update record use it. No record has a time.
  - **Interlocks:** `FIRST_INTERLOCK` and `SECOND_INTERLOCK` (`supervisor.c:86`) have no time.
  - **ADC store:** the block header has `first_sample` and `rate_hz` (`Common/header/adc_store.h:92`), but no wall-clock time. The stream packets have `first_index` (the same sample number). A capture or a stream has a sample time since the boot only.
  - **Logs:** the debug log (TCP 2020, `print_debug()` in `TCPDebugLog.c:242`, and the crash boot line in `crash_log.c:153`) has no time. Its users today: the SD logger (19 calls), `tcp_server.c:125`, the crash boot line. The USB info screen (`console.c:344`) shows only the uptime.
  - The draft named `sdram_time_register` (`console.c:70`) as a time user. It is only a test value of the SDRAM. It is not in this spec.
- **Goal:** each place that records an event or data gives the real time (UTC) when the RTC time is valid, and shows clearly when it is not set.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | `rtc_time_get()` of `rtc_enable` is the one time function of the tasks. The fatal path uses a copy of the time that CM4 writes into `SHARED` at 100 Hz. |
| R2 | When the RTC time is not valid, each user writes a clear "not set" value (decision TS7), never a false date. |
| R3 | The users of decision TS1 give the real time within ± 1 s of the RTC (the ADC anchor: ± 10 ms). |
| R4 | A change of a stored record format (crash log, A/B record) has a version, and the firmware still reads the old records. |
| R5 | No user reads the RTC in an interrupt of CM7 or in the ADC interrupt. The regulation does not change (REGRESSION A4, A5). |

## 3. Decisions (approved 2026-12-24)

| ID | Subject | Decision |
|---|---|---|
| TS1 | Users of the time | All 9: (1) the crash records; (2) the FAT file date (`get_fattime()`); (3) the SD logger file names and lines; (4) a time prefix on the debug log (TCP 2020) messages; (5) a UTC line on the USB info screen; (6) the time of the parameter Save; (7) the time of the last firmware update step; (8) the time of the first **and the second** interlock (user extension); (9) the ADC time anchor. The CLI replies get no prefix: the test scripts parse them. |
| TS2 | ADC time anchor | (a) CM4 calculates each second the sample number at the start of the current RTC second, from `live_count` and the RTC ms. Two read-only registers. CM7 and the block layout do not change. |
| TS3 | Network time (SNTP) | (a) Not in this spec. |
| TS4 | Resolution | (a) Seconds for the records, the files and the registers; milliseconds for the debug log and the anchor calculation. |
| TS5 | Crash record format | (c) `reserved[0]` becomes `unix_s` (UTC, 0 = not known) and `reserved[1]` becomes `version` (1 = has the time). The size (128 B) and the CRC rule do not change. Old records have 0 and read as "time not known". The same rule for the A/B header: `reserved[0]` becomes `write_time` (0 = not known). |
| TS6 | Registers | Six new read-only registers after `RTC_STATUS`: `FIRST_INTERLOCK_TIME`, `SECOND_INTERLOCK_TIME`, `PARAMS_SAVE_TIME`, `FW_UPDATE_TIME`, `ADC_ANCHOR_TIME`, `ADC_ANCHOR_SAMPLE`. The read-only count 81 → 87; all read/write numbers move by +6. Only the operator Reset (command 5) clears the interlock times, as it clears the interlocks. |
| TS7 | "Not set" values | Registers, FAT date and crash time: 0. Debug log line: `+<uptime s>.<ms>s ` in place of the ISO time. SD logger file: `NOTSET_<uptime s>.csv`; line: `NOTSET +<uptime s>`. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Crash record: `FAULT_TEST` build, `FAULT:TEST ASSERT` (CM4) and `FAULT:TEST HARDFAULT7` (CM7), then `FW:CRASH` | the record has only the uptime | the record has the time of the crash ± 1 s; the old records are still listed, as "time not known" |
| T2 | SD card: write a file, read its date on a PC | date 0 (1980-01-01) | the file date ± 2 s (FAT resolution) |
| T3 | SD logger: read a new log line and the file name | counter date from 2024-07-11 22:38 | the real time ± 1 s |
| T4 | Debug log: read the TCP 2020 messages (the crash boot line, a `tcp_server` message) | no time | the line starts with the ISO time ± 1 s |
| T5 | Events: Save a parameter set (command 9) and install a firmware image (`fw_update.py --apply`); read `PARAMS_SAVE_TIME`, `FW_UPDATE_TIME` and `FW:STATUS`; reboot and read again | no time | the time of the event ± 1 s; after a reboot the time is still there |
| T6 | ADC anchor: `ADC_ANCHOR_TIME` and `ADC_ANCHOR_SAMPLE` against `RTC_TIME` and the stream `first_index` | no wall-clock time | the anchor gives the time of a sample within ± 10 ms |
| T7 | Time not set (`RTC_BKP0R` = 0 over SWD, then a reset) | — | each user shows "not set" (TS7), never a false date |
| T8 | REGRESSION Base, A4, A5, N1–N5, the firmware update, the stack run (B3), RT1–RT3 | — | pass, no new warnings |
| T9 | Interlocks: command 4 (interlock), read `FIRST_INTERLOCK_TIME`; a second interlock source if possible, read `SECOND_INTERLOCK_TIME`; command 5 | no time | the time of each interlock ± 1 s; a time stays until command 5, and command 5 clears it |

## 5. Targets

- [x] **S0 – Confirm.** (2026-12-24) T1, T4, T5, T6, T9 on master. T2, T3: no SD card (OI1).
- [x] **S1 – Decisions** TS1–TS7 (2026-12-24, the user).
- [x] **S2a – Crash records** (TS5): the time word in `SHARED`, the record fields, `FW:CRASH` and the boot line. *Accept:* T1, T7. (2026-12-24, PASS)
- [x] **S2b – Debug log and USB screen.** *Accept:* T4, T7. (2026-12-24, PASS; the USB page read 2026-12-24, OI3)
- [x] **S2c – Save and update times** (A/B header, `PARAMS_SAVE_TIME`, `FW_UPDATE_TIME`, `FW:STATUS`). *Accept:* T5, T7. (2026-12-24, PASS; F3)
- [x] **S2d – Interlock times.** *Accept:* T9, T7. (2026-12-24, first interlock PASS; second PASS in interlock_print, OI4)
- [x] **S2e – ADC anchor.** *Accept:* T6, T7. (2026-12-24: code done, F1 and F2 fixed, T7 PASS; 2026-12-27: T6 PASS)
- [ ] **S2f – SD card** (`get_fattime()`, the logger). *Accept:* T2, T3, T7. (2026-12-24: code done; T2, T3 open, OI1)
- [x] **S3 – Records.** (2026-12-24) The tracker, `FEATURES.md`, the datasheet (the new registers, the moved numbers, the log and record formats), the DSHub profile builder, REGRESSION, the heap diagram if a stack changes. *Accept:* T8.

## 6. Files

`Common/header/crash_record.h`, `Common/Src/crash_record.c`, `Common/header/shared_data.h` (both cores); `CM4/application/source/crash_log.c`, `rtc_time.c`/`.h`, `TCPDebugLog.c`, `console.c`, `ab_record.c`/`.h`, `flash_store.c`, `fw_update.c`, `supervisor.c`, `registers.c`, `CM4/application/header/ds_sce2_cc_registers.h` and the register descriptions, `CM4/FATFS/App/fatfs.c`, `CM4/application/source/sdcard_logger.c`; the datasheet, `FEATURES.md`, `Documents_Tools/dshub/sce2_profile.rs`, `REGRESSION.md`. Scripts: use `Documents_Tools/scripts/` and `Documents_Tools/test_scripts/` first; scripts for this spec only and `logs/` in this folder.

**Shared files:** `crash_record.h`, `crash_record.c` and `shared_data.h` (both cores), the register table (all read/write numbers move by +6).

## 7. Results

Test board: Portenta H7 without the ANA board, no battery, no SD card, J-Link; 2026-12-24. Builds: before = master 9d2c0e0 with `FAULT_TEST` 1 (md5 29071777); after = `rtc/timestamps` with `FAULT_TEST` 1 (md5 45401ff3, for T1), then the normal build (md5 e2e27cc2, then 79a9663a after the fix of F2, then 824dabea after the fix of F4, then 8d18b477 after the fix of F5; the final build). Tests with the shared script `test_scripts/rtc_stamps.py` (new, REGRESSION RT5–RT8) from this folder. The RTC was set with an integer second, so the RTC is 0.13–0.44 s behind the host in these runs (`rtc_resets.py` measurement); the limits apply to the RTC (R3).

### Before / after

| Test | Before (master) | After (`rtc/timestamps`) | Log |
|---|---|---|---|
| T1 crash records | `FW:CRASH`: `#1 CM4 ASSERT up=26.418s ...`, `#2 CM7 MEMMANAGE up=6.987s ...`: the uptime only | `#3 CM4 ASSERT at 2026-12-24T07:59:44Z up=45.905s` (command at host 07:59:45.04; RTC 0.43 s behind), `#4 CM7 MEMMANAGE at 2026-12-24T07:59:52Z` (host 07:59:52.46). The old records #1, #2 read "at time not known". **PASS** | `t1_before.txt`, `t1_after.txt`, `t1_t4_after.txt` |
| T2 FAT file date | not run: no SD card on the board ("SD card not detected") | not run (open item OI1) | `rtc_stamps_20261224_040618.txt` |
| T3 SD logger | not run: no SD card | not run (OI1) | — |
| T4 debug log | `SD card not detected, suspending task`: no time | `2026-12-24T07:59:55.035Z CRASH at the last run: CM7 MEMMANAGE at 2026-12-24T07:59:52Z ...` and `2026-12-24T07:59:58.285Z SD card not detected ...`. The lines are queued until the client connects, so the check is against the event: the crash line is the network start 2.6 s after the crash, the SD line is 5 s after the scheduler start (`SDCARD_LOGGER_BOOT_WAIT`). **PASS** | `rtc_stamps_20261224_040618.txt`, `t1_t4_after.txt` |
| T5 Save | no register (master 83 is `DAC_SETPOINT[0]`) | two Saves of set 7 (user approval: KD +1e-6, then KD back; set 7 ends with its old values): `PARAMS_SAVE_TIME` 08:08:07Z and 08:08:10Z at host 08:08:08.38 and 08:08:10.59. After command 255: 08:08:10Z. **PASS** | `rtc_stamps_20261224_110810.txt`, `rtc_stamps_20261224_110826.txt` |
| T5 update | `FW:STATUS` with no time | `fw_update.py --apply` (bank 1 → 2): `FW_UPDATE_TIME` 0 → 08:03:10Z = the INSTALLED write at the boot after the swap (boot at about 08:03:10Z). After command 255: the same. **PASS** | `t5_update_after.txt` |
| T6 ADC anchor | no register (master 85, 86 are RW) | 2026-12-24: not run, no ADC readings without the ANA board; the anchor reads 0 (F1). 2026-12-27 (third board, MCU UID 00310017 3033510B 34323437, ANA board, master, hex md5 eb03eca2): `anchor:20`: 21 anchors, 48 000 samples per second, residuals 0.00 ms, the stream index fits. The fit cannot show a constant offset, and the 3.9 ms step of the RTC ms value can hide a slow drift. Thus `anchorabs:40` (new) compares the anchor with the RTC ms value on the board: 700 reads, each with limits 3.9 ms wide (median); a constant error of −2.32 to −1.38 ms fits all reads (limit 10 ms). **PASS**. Condition: C_DEBUGEN was possibly on (ST-LINK used after the last power cut); it has an effect only at a fault, and the board answered in the full test. The log `rtc_stamps_20261227_152932.txt` has a FAIL line for `RTC_TIME` − host (−1.542 s, limit 1.5 s). It is not part of T6, which compares the anchor with the RTC. The register shows whole seconds (up to 1 s), and the three `regs` reads together put the RTC 0.54 to 0.95 s behind the host. The time was set before this test (in rtc_enable), and this test did not set it again. | `rtc_stamps_20261224_110138.txt`, `rtc_stamps_20261227_153005.txt`, `rtc_stamps_20261227_153116.txt` |
| T7 not set | — | after a power cut (no battery) and after `RTC_BKP0R` = 0 over SWD: `RTC_STATUS` 0x3, `RTC_TIME`, interlock and anchor times 0; debug log `+5.000s SD card not detected ...`; `FW:STATUS` "last step time not known". The stored Save and update times stay (they are times of past events). **PASS**. USB info page (OI3, 2026-12-24): "UTC time: not set" after a power cut, and `2026-12-24T11:40:22Z` (one line each second) after `RTC:SET` on the USB console. **PASS** | `t7_not_set_after.txt`, `t7_bkp0r_swd.txt`, `oi3_usb_info_not_set.txt`, `oi3_usb_info_set.txt` |
| T9 interlocks | command 4: `FIRST_INTERLOCK` 0x8000, no time register (master 81 is `V_PS_SETPOINT`) | `FIRST_INTERLOCK_TIME` 08:00:42Z at host 08:00:42.84; the same after 1 s; command 5 clears both times. **PASS**; again PASS after the F5 fix (build 8d18b477). `SECOND_INTERLOCK_TIME`: PASS later, in interlock_print (OI4) | `t9_before.txt`, `t9_after.txt` |

### Findings

- **F1 – The first anchor code gave a false anchor without readings.** Test before the fix (build 45401ff3): without the ANA board the ADC does not convert (`ADC:STORE`: RUNNING, `live_count` 0), and `ADC_ANCHOR_SAMPLE` read 4294967152 (= −144) with a valid `ADC_ANCHOR_TIME`. Fix: no anchor (0) when no reading came since the anchor of the last second. Test after the fix (same board): `ADC_ANCHOR_TIME` and `ADC_ANCHOR_SAMPLE` 0 with the time valid. Log `rtc_stamps_20261224_110008.txt` (before), `rtc_stamps_20261224_110138.txt` (after).
- **F2 – A float in the timer task cost the Tmr Svc stack.** The anchor code used `SHARED.adc_frequency` (float) in the 100 Hz timer callback. Then the timer task uses the FPU, and each switch saves the FPU registers on its stack. Test before the fix (build e2e27cc2): Tmr Svc 22 of 96 words free 28 s after the boot, 7 words after 72 s (rule: 25 %, rtc_enable: 44). Fix: integers only; the rate is the count of readings since the anchor of the last second (error below 0.1 ms). `objdump`: no FPU instruction in `rtc_time.o`. Test after the fix (build 79a9663a): 40 words free 78 s after the boot. Logs `t8_b3_b5_c1_boot.txt`, `t8_b3_tmrsvc_e2e27cc2_72s.txt`, `t8_b3_boot_79a9663a.txt`.
- **F3 – An update record write at the boot would have no time.** Found in the code review before the tests: `fw_update_boot()` (it writes the INSTALLED record after a bank swap) ran before `rtc_time_init()`. Fix: `rtc_time_init()` runs before `fw_update_boot()`, and the RTC mutex is created later, in `rtc_time_register_cli()`, because a FreeRTOS call before the scheduler masks the interrupts (rtc_enable F3). Test after: T5 update (the boot write has the time), RT1–RT3 pass.
- **F4 – The time prefix of the debug log takes 16 words from the SD logger stack.** Found by `stackrun.py` (B3, OI3): `[A] SDCard Logger` has 136 of 576 words free from the boot (23.6 %, below 25 %); rtc_enable had 152 (26.4 %). Cause: `print_debug()` now calls `rtc_time_get()` and a second `snprintf()` with 7 arguments on the stack of the task that calls it; the SD logger calls it at the boot ("SD card not detected"). The other tasks that call `print_debug()` stay above 25 %. Fix (the user chose it, 2026-12-24): `SDCARD_LOGGER_STACK_SIZE` 576 → 608 words (`application_config.h`, +128 B heap). Test after (the same `stackrun.py` steps from a fresh boot, build 824dabea): 168 of 608 words free (27.6 %); all other tasks at least 25 %; minimum free heap 129 784 B, no allocation failure. **PASS** (`f4_stackrun_after.csv`, `f4_stackrun_after_out.txt`, `f4_sysstats_after.txt`).
- **F5 – The interlock time could delay the stop of the CM7 loop.** Found in the merge check of the orchestrator. `storeInterlockOrder()` (supervisor.c) called `rtc_time_now_s()`, which waits for the RTC lock with no time limit. In the supervisor poll, `checkInterlocks()` runs before `writeSharedData()`, which stops the CM7 loop. When `RTC:SET` or command 22 holds the lock, the stop waits too (the HAL limit is 1 000 ms for each wait in the set). Before: the code path is the evidence (the user chose this, 2026-12-24; no test build that holds the lock). Fix: `storeInterlockOrder()` reads `SHARED.rtc_unix_s` for both interlock times. It needs no lock, it is 0 when the time is not valid, and it is at most about 10 ms old. The `rtc_time.h` include of supervisor.c is removed. Test after (build 8d18b477): T9 PASS (`FIRST_INTERLOCK_TIME` − host = −0.08 s, it stays, command 5 clears both times); T7 PASS (after `RTC_BKP0R` = 0 over SWD and a reset: command 4 gives `FIRST_INTERLOCK_TIME` 0); B1 PASS (all `*.o` deleted: CM7 2, CM4 41 warnings, none in supervisor.c). Logs `f5_update_8d18b477.txt`, `rtc_stamps_20261224_162818.txt`, `f5_t7_bkp0r_swd.txt`, `rtc_stamps_20261224_162849.txt`.
- **Design notes.** The A/B header format number (`AB_FORMAT`) does not change: a new number would make the old copies TORN. The field was reserved and 0, so old copies read "not known" (R4). A Save with unchanged values writes nothing (`AB_UNCHANGED`), so `PARAMS_SAVE_TIME` does not change. The crash time comes from `SHARED.rtc_unix_s` (CM4 writes it at 100 Hz); it is at most about 10 ms old while the timer task runs.

### T8 – Regression (build 79a9663a unless named)

| Check | Result |
|---|---|
| B1 | Clean build: CM7 2, CM4 41 warnings, the same list as master. The F4 build (824dabea) and the F5 build (8d18b477) with all `*.o` deleted: CM7 2, CM4 41. A build after only `make clean` gave 39: it did not compile `printf.c` and `stm32h7xx_hal_rtc.c` again (misc_issues M2), so their 2 warnings were not in the log. CM4 text 237 356 → 238 660 B, data 1 204 → 1 196 B, bss 387 908 → 388 748 B (two boot lines of the crash log, +800 B). CM7 text 35 676 → 35 692 B (the crash time). The clean build gives the same hex (79a9663a) |
| B2 | ping 100 of 100 (build e2e27cc2) |
| B3 | No error counter above 0. Tmr Svc 40 of 96 words free after the boot (rtc_enable 44) and 35 after N5 (rtc_enable 39); `Minimum Free MSP` 644 of 1 536 B. `stackrun.py run S0 T1 T2a T3a T3b T3c T3h` on the USB console from a fresh boot (T3d Save, T3e calibration and T3g image download left out: no Save and no flash in this run): all tasks at least 25 % free except `[A] SDCard Logger`, 136 of 576 words (23.6 %) from the boot (rtc_enable 152, 26.4 %). **FAIL: F4.** The first B3 record said "each task at least 25 %": that was wrong, the boot records already had 136. After the F4 fix (build 824dabea): 168 of 608 words (27.6 %), every task at least 25 %. **PASS** | `oi3_stackrun.csv`, `oi3_stackrun_out.txt`, `t8_b3_boot_79a9663a.txt`, `f4_stackrun_after.csv` |
| B4 | `FAULT_TEST` 0 and all test switches 0 in the commit (the `FAULT_TEST` builds were for T1 only) |
| B5 | no new crash record after the boots of the normal build (`CRASH_COUNT` 4: the 4 T1 records); WARNINGS 0x100 (ANA I2C, no ANA board) |
| B6 | ratio CM7/CM4 1.0002, PASS |
| C1 | `help` on the TCP CLI and on the USB console complete (`RTC:GET`, `RTC:SET`, `FW:CRASH` present); `sys-stats` and `task-stats` complete on USB; no "not recognised". `RTC:SET` on the USB console sets the time (status 0x7). **PASS** | `oi3_c1_usb.txt` |
| P2 | 0 failures (register numbers by name) |
| N1–N4 | 100/100 on 2008, 2011, 2020; synabort OK; cliout and quit OK; 200/200, 96 pipelined in 1.3 ms, 1 621 reads/s single |
| N5 | `netstress.py 1800 1530` (TCP console, no USB console): 1 800 s, no halt, 0 errors, ping loss 1 of 357 835, minimum free heap 121 488 B, no allocation failure |
| RT1 | `RCC_BDCR` 0x00008127 |
| RT2 | without control: −6; 100: −1; with control: `RTC_TIME` = the set value, `RTC_STATUS` 0x7 |
| RT3 | pin, command 255, `FW:RESET`, firmware update: the offset changes by 3 ms or less; status 0x7 |
| A1, A4, A5 | not run: they need the ANA board (OI5). The CM7 change is only in the fatal path (2 stores) |

Logs `t8_*.txt`, `rtc_resets_*.txt`.

### Heap diagram

`heap_section.py`: Tmr Svc measured (40 / 35 words free); SD logger 608 words, 168 free at the boot (measured), 168 under N5 (calculated), and the heap values 128 B lower (calculated, F4); no new task, stack, socket or heap object (the RTC mutex is only created later). `memory_map.html` section 5 generated again.

### Records on the board

`FAULT:TEST` left 4 records in the QSPI crash log of the test board: #1 CM4 ASSERT and #2 CM7 MEMMANAGE (master build, no time), #3 CM4 ASSERT at 07:59:44Z and #4 CM7 MEMMANAGE at 07:59:52Z.

### Open items

- **OI1 – T2, T3 (SD card) not run:** the test board has no SD card. Run them on a board with an SD card. 2026-12-27: postponed by the user. With an SD card in the second work board, the board did not start (misc_issues M22). **Moved on 2026-12-27 by the user** to [sd_logger](../../sd_logger/sd_logger.md) (RS1, RS2; the SD part of T7 is RS3), because that spec is not finished. They do not hold this spec open.
- **OI2 – T6 (ADC anchor):** done 2026-12-27 on the third board (ANA board and working RTC). PASS.
- **OI3 – USB console checks:** done 2026-12-24. The info page line (T7) and C1 pass. B3 `stackrun.py` found F4, fixed and tested (PASS). T3d, T3e and T3g of `stackrun.py` were not run (no Save, no flash in this run). They ran on 2026-12-27 ([interlock_review](../interlock_review/interlock_review.md) section 7.12, B3).
- **OI4 – `SECOND_INTERLOCK_TIME`: closed, PASS on 2026-12-24** in the spec [interlock_print](../../Done/interlock_print/interlock_print.md): the soft interlock, then the V_PS interlock from a live limit; −0.091 s from the host; command 5 clears both times.
- **OI5 – REGRESSION A1, A4, A5:** run on 2026-12-27 on master ([interlock_review](../interlock_review/interlock_review.md) section 7.12), with the RTC stopped.
