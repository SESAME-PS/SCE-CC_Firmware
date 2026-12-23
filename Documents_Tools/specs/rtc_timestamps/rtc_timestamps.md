# Spec: use the RTC time in the firmware

**Status:** draft 2026-12-23. Decisions TS1–TS5 are open. No target has started. **Starts after the spec `rtc_enable` is merged:** it needs the running RTC, its status and its interfaces.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

- **Facts (master 0677eb8, before `rtc_enable`):**
  - **SD card files:** `get_fattime()` returns 0 (`CM4/FATFS/App/fatfs.c:50`, `_FS_NORTC` 0 in `CM4/FATFS/Target/ffconf.h:224`), so FatFs gives each file a date of 0.
  - **SD logger:** `generateTimestamp()` (`CM4/application/source/sdcard_logger.c:33`) uses a fixed date, 2024-07-11 22:38:00, with the note "TODO: Replace with RTC time".
  - **Crash records:** a record has only `uptime_ms`, the HAL tick of the core (`Common/header/crash_record.h:75`). The QSPI log keeps 32–64 records (`crash_log.c`), so after some restarts the operator cannot say when a crash occurred.
  - **Console uptime:** `sdram_time_register` (`CM4/application/source/console.c:70`) holds the uptime from the TIM2 run-time counter, which runs 5.1 % fast (misc_issues M10).
  - **ADC store:** the block header has `first_sample` and `rate_hz` (`Common/header/adc_store.h:87`), but no wall-clock time. A capture or a stream has a sample time since the boot only.
  - **Logs:** the debug log (TCP 2020, `console.c`) and the console lines have no time.
- **Goal:** each place that records an event or data gives the real time (UTC) when the RTC time is valid, and shows clearly when it is not set.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | One function gives the time (UTC, UNIX seconds, and milliseconds if decision TS4 needs it) and its validity, from the RTC of `rtc_enable`. All users call it. |
| R2 | When the RTC time is not valid, each user writes a clear "not set" value (for example 0 or a flag), never a false date. |
| R3 | The users of decision TS1 give the real time within ± 1 s of the RTC. |
| R4 | A change of a stored record format (crash log, parameter store, A/B record) has a version, and the firmware still reads the old records. |
| R5 | No user reads the RTC in an interrupt of CM7 or in the ADC interrupt. The regulation does not change (REGRESSION A4, A5). |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| TS1 | Users of the time | Choose any of: (1) **crash records** (UNIX time with the uptime); (2) **SD card**: `get_fattime()` and the SD logger; (3) **logs**: the debug log (TCP 2020) and the console lines start with the time; (4) **events**: the time of the last parameter Save and of the last firmware install, in their records and in registers; (5) **ADC store**: a time anchor (sample number ↔ RTC time). Recommended: **1–5**. |
| TS2 | Time anchor of the ADC store (if TS1 has 5) | (a) **In the control area: the RTC time and the sample number at one moment, updated each second by CM4** (recommended: no CM7 change, the block layout stays). (b) A UNIX time field in each block header, written by CM7 (CM7 then needs the time). |
| TS3 | Time from the network (SNTP) | (a) **Not in this spec; a later spec** (recommended: the operator sets the time with `rtc_enable`). (b) An SNTP client in this spec (a new socket and task: heap and stack measurements). |
| TS4 | Resolution | (a) **Seconds for the records and files; milliseconds for the logs and the ADC anchor** (recommended). (b) Seconds everywhere. |
| TS5 | Crash record format (if TS1 has 1) | (a) **Add a UNIX time field and a record version; read the old records as "time not known"** (recommended). (b) Put the time in a reserved field, with no version change. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | Crash record: `FAULT_TEST` build, `FAULT:TEST ASSERT`, then `FW:CRASH` | the record has only the uptime | the record has the time of the crash ± 1 s; the old records are still listed |
| T2 | SD card: write a file, read its date on a PC | date 0 (1980-01-01) | the file date ± 2 s (FAT resolution) |
| T3 | SD logger: read a new log line | fixed date 2024-07-11 22:38 | the real time ± 1 s |
| T4 | Logs: read the debug log (TCP 2020) and a console line | no time | the line starts with the time; ± 1 s |
| T5 | Events: Save a parameter set (command 9) and install a firmware image; read the event registers or records | no time | the time of the event ± 1 s; after a reboot the time is still there |
| T6 | ADC anchor: compare the anchor with the RTC and with the sample number of a capture | no wall-clock time | the anchor gives the time of a sample within ± 10 ms |
| T7 | Time not set (backup domain without power, or before the first set) | — | each user shows "not set", never a false date |
| T8 | REGRESSION Base, A4, A5, N1–N5, the firmware update, the stack run (B3) | — | pass, no new warnings |

## 5. Targets

- [ ] **S0 – Confirm.** After the merge of `rtc_enable`: T1–T6 on master. Record the results.
- [ ] **S1 – Decisions** TS1–TS5.
- [ ] **S2 – Time function** (R1, R2) and the users of TS1, one target for each user. *Accept:* the test of each user and T7.
- [ ] **S3 – Records.** The tracker, `FEATURES.md`, the datasheet (new registers or fields, the console and log format), the DSHub profile builder if registers change, the memory map if a layout changes, REGRESSION. *Accept:* T8.

## 6. Files

To be fixed with TS1. Probably: `CM4/FATFS/App/fatfs.c`, `CM4/application/source/sdcard_logger.c`, `crash_log.c` and `Common/header/crash_record.h`, `console.c`, the flash store and A/B records (`flash_store.c`, `ab_record.c`, `fw_update.c`) for TS1-4, `Common/header/adc_store.h` and `CM4/application/source/adc_store_cli.c` for TS1-5, the register table, the datasheet, `FEATURES.md`, `sce2_profile.rs`, `REGRESSION.md`. Scripts: use `Documents_Tools/scripts/` and `Documents_Tools/test_scripts/` first; scripts for this spec only and `logs/` in this folder.

**Shared files:** `crash_record.h` (both cores), `adc_store.h` (both cores, if TS2 is b), the register table.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
