# Spec: names for the parameter sets

**Status:** Closed 2026-12-25 by the user, with the open tests in section 7 (active since 2026-12-24, draft 2026-12-13). Branch `params/set-names`, from master `04c6792`. The user approved the decisions SN1–SN7 and the plan on 2026-12-24. All targets are done and T1–T10 pass (2026-12-25), with the limits in section 7.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

- **Facts (master 74c0597):**
  - The QSPI flash holds 8 parameter sets (`FLASH_STORE_SET_COUNT`), each as an A/B pair of 4 KB sectors (`ab_record.c`). Spec: [parameter_sets_qspi](../Done/parameter_sets_qspi/parameter_sets_qspi.md).
  - Map (`flash_store.c`, from `FLASH_STORE_QSPI_BASE` 0x00E00000): 0x0000 the system record (active set and board name), 0x2000 + k × 0x2000 set k.
  - A set record holds only a `ds_parameters_t` snapshot. Its layout word is `FS_SET_LAYOUT` = (`PARAMETERS_LAYOUT_VERSION` << 16) | size. A record with another layout reads as `SET_EMPTY`.
  - The operator sees a set only as a number 0–7 (`PARAMS_SET`, `PARAMS_SET_ACTIVE`) and a bit mask (`PARAMS_SETS_VALID`). Nothing tells what a set is for.
  - The system record already stores a text: the board name (`board_name[16]`, `FS_NAME_BYTES`). The datastream library reads it at boot (`dsReadBoardNameFromFlash()`). This is the pattern for a stored text.
  - A record payload can be up to `AB_MAX_PAYLOAD` (4 048 B).
  - Registers are 32-bit words. There is no string register today.
- **Goal:** each parameter set has a name that the operator gives, for example "Commissioning 2026-12" or "Low ripple test". The name stays from boot to boot with its set. The operator sees the names of all sets and of the active set.

### 1.1 Corrections to the draft (2026-12-24, master 04c6792)
1. **A layout change can lose a set.** `ab_write()` treats a copy with another layout as "no copy" and erases copy A first. If copy A is the newest, a power cut in the first Save leaves an older copy, or none. The host test T8 confirms it: the newest set is lost at 50 of 51 cut points (after 1 and 3 Saves). SN1 (a) of the draft has this fault.
2. **A rollback loses the sets with SN1 (a).** The old firmware does not know the new layout and starts on the defaults, also for the IP address.
3. System command 22 is in use (RTC time, spec rtc_enable).
4. DSHub and the datastream have no text type.
5. "Set k" is not clear for an empty name: the registers count 0–7, DSHub shows 1–8.
6. Each new parameter made all stored sets read as empty.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Each stored set can have a name of up to 31 characters (SN2). A set with no name shows as "(no name)". |
| R2 | The name and the parameters of a set are written together. A power loss during a save gives the old set with its old name, or the new set with its new name, never a mix. |
| R3 | Sets saved by the current firmware still load after the update, with an empty name. No stored set is lost. |
| R4 | Only printable ASCII is accepted (0x20–0x7E). A bad or too long name is refused with a clear status, and nothing is written. |
| R5 | The operator can read the names of all sets and the name of the active set, and can give a name to a set, through the interfaces of SN3. |
| R6 | A name change follows the control rule: only the interface in control can write it. |
| R7 | The feature list, the datasheet, the DSHub profile (`sce2_profile.rs`) and REGRESSION P (parameters) are updated. |
| R8 | After a rollback to the earlier firmware, the sets still load (added 2026-12-24). |
| R9 | A later spec can add parameters at the end of the list, and the stored sets still load (added 2026-12-24). |

## 3. Decisions

### 3.1 Decisions of the user, 2026-12-24
| ID | Decision |
|---|---|
| SN1 | **(d), new:** the name is a tag with its own CRC at a fixed place (0xFC0) in the sector of the set, written before the commit. One write holds the set and its name. The parameter layout does not change. |
| SN2 | **(a)** 31 characters. |
| SN3 | **(b)** Console only (`PARS:LIST`, `PARS:NAME`, USB and TCP). The datastream cannot send or receive text. No register moves. |
| SN4 | **(a), without registers:** a Save keeps the name of its set. `PARS:NAME` changes only the name, in all machine states. It refuses an empty set. `PARAMS_SAVE_TIME` does not change. No system command is necessary. |
| SN5 | **(b)** DSHub does not show the names. |
| SN6 | **(a), new:** a new parameter goes at the end of the list, with no change of `PARAMETERS_LAYOUT_VERSION`. Shorter sets still load, and the new parameters get their defaults. |
| SN7 | **(b), new:** the consoles count the sets 1–8, as DSHub. The register `PARAMS_SET` stays 0–7. |

### 3.2 Options of the draft

| ID | Subject | Options |
|---|---|---|
| SN1 | Where the name is stored | (a) **In the set record, before the parameters: payload = name + `ds_parameters_t`** (recommended: one A/B write, so R2 holds by design). The set layout word changes; the read accepts the old layout too (no name), so R3 holds. (b) A name table for all 8 sets in the system record. No change to the set format, but the set and its name are two writes, so R2 needs more work. (c) As fields of `ds_parameters_t`. A Save copies it, but the parameter layout changes, and the name shows in the parameter list. |
| SN2 | Maximum length | (a) **31 characters (32 bytes with the end byte)** (recommended). (b) 15 characters, the same as the board name. |
| SN3 | Interfaces | (a) **CLI and registers** (recommended): CLI `PARS:LIST` and `PARS:NAME k "text"`; registers `PARAMS_SET_NAME` (read/write, 8 words, the name for the selected set) and `PARAMS_ACTIVE_NAME` (read-only, 8 words). The register indices move. (b) CLI only. No register change; DSHub cannot show the names. |
| SN4 | When a name is written | (a) **A Save stores `PARAMS_SET_NAME` with the set; a new command "Rename set" (22) writes only the name, and keeps the stored parameters** (recommended). (b) Only a Save writes the name. |
| SN5 | DSHub display | (a) **Show the name as text, if the DSHub profile can show a string from 8 words** (check first in the DSHub documents; do not change `~/UserWorkspace/dev/dshub`). (b) If DSHub cannot, show the names only in the CLI, and record it as a DSHub follow-up. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `PARS:LIST`, `PARS:NAME 3 "Test"` on the USB and TCP consoles | the commands are not known; no name exists | the list shows 8 sets with valid flag, name and the active mark |
| T2 | Save set 3 with a name, reboot, `PARS:LIST`, read the name registers | — | the name is the same after the reboot; the parameters are the same |
| T3 | Power cut during a save with a new name (`FLASH_STORE_CUT_TEST`, `CUT:ARM ms`), at several times | — | after the boot: old set with old name, or new set with new name (R2) |
| T4 | Flash master, save two sets, flash the new build | — | both sets load, with empty names ("Set k") (R3) |
| T5 | Bad names: 32 or more characters, a control character, a byte above 0x7E; a name write from an interface not in control | — | refused with a status; the stored set does not change |
| T6 | Rename (SN4 a): rename set 3, then load it | — | the parameters are the same as before the rename |
| T7 | REGRESSION P1–P3 and Base | — | pass |
| T8 | Host test `ab_host_test.sh` (no rig): simulated flash, power cut at each step, layout change, name write, rename | the newest set is lost at some cut points | 0 sets lost, no mix of set and name |
| T9 | Before the first write: record all sets, the active set, the board name and the IP settings. Save a named set, flash master (rollback), load the set; then flash the new build again | — | master loads the same values; the name is there again in the new build |
| T10 | Host test (no rig): a set with fewer parameters | the set reads as empty | the set loads; the new parameters have their defaults |

**Changes to the draft tests (SN3 b):** T2 has no name registers. In T5, the consoles remove control characters and bytes above 0x7E from each line before a command sees them, so they cannot come into a name.
**T3** resets the MCU during the write. It is not a real power cut.

## 5. Targets

- [x] **N0 – Confirm.** Run T1 on master. Record the result. Done 2026-12-24.
- [x] **N1 – Decisions** SN1–SN7, 2026-12-24.
- [x] **N2 – Store.** The name in the set record (or the table, SN1), the read of the old layout, and the name check. *Accept:* T2, T3, T4, T8, T9, T10. Done 2026-12-25.
- [x] **N3 – Interfaces.** CLI commands `PARS:LIST` and `PARS:NAME` (SN3, SN4). *Accept:* T1, T5, T6. Done 2026-12-24.
- [x] **N4 – Host and documents.** DSHub profile, `FEATURES.md`, datasheet, REGRESSION P. *Accept:* T7; the profile check passes. Done 2026-12-25.

## 6. Files

`CM4/application/source/ab_record.c` and `ab_record.h` (tag, shorter records), `flash_store.c` and `flash_store.h` (names, rename), `parameters.c` (CLI), `Common/header/application_config.h` (rule for new parameters), `Documents_Tools/dshub/sce2_profile.rs` and the generated profile, `FEATURES.md`, the datasheet, `memory_map.html`, `REGRESSION.md`, the new tests `ab_host_test.c`, `ab_host_test.sh` and `pset_names.py` in `Documents_Tools/test_scripts/`. Logs in `logs/`.

## 7. Results

| Test | Before (master 04c6792) | After |
|---|---|---|
| T8 | newest set lost at 50 of 51 cut points after 1 and after 3 Saves (`logs/t8_host_before.txt`) | 0 of 51 lost. Save with a name and rename: 54 cut points each, after 1, 2 and 3 Saves, 0 mixed or lost (`logs/t8_t10_host_after.txt`) |
| T10 | — (the shorter set reads as empty by design) | pass, same log |
| T1 | master 04c6792: both commands are not known on USB and TCP (`logs/n0_t1_master.txt`) | pass: 8 sets, one active mark, the same list on both consoles |
| T2 | — | pass: after a reset and a Load, the name and all 125 values are the same (`logs/t2_t6_board.txt`) |
| T3 | — | pass: 12 resets during a rename and 12 during a Save, at 1 to 40 ms (a write takes about 29 ms). After each boot: the complete old set or the complete new set with its name, 0 mixed or lost (`logs/t3_t5_final.txt`). The first new build gave the same result |
| T4 | — | pass, adapted: the sets 1, 7 and 8 that master stored read correctly and have no name; set 8 loads at the boot with the same 125 values (`logs/t9_t4_board.txt`). Sets 1 and 7 were compared raw, not loaded |
| T5 | — | pass: 32 characters, no quotes, no text, set 0, set 9, an empty set and a client not in control are refused, and nothing is written (`logs/t3_t5_final.txt`) |
| T6 | — | pass: after a rename, the values and `PARAMS_SAVE_TIME` are the same. Limit: the clock of the board was not set, so set 3 has the time 0. T8 shows that a rename keeps a real write time |
| T7 | — | pass: P1–P3 (`logs/t7_p1_p2_p3.txt`), ping 100 of 100, clean build, test switches off, no new crash record. N5: 30 minutes, 0 errors, 0 % ping loss, minimum free heap 123 792 B (`logs/t7_n5.txt`). Each measured stack has at least 25 % free (`logs/t7_after_n5.txt`); the Flash store task has 55 of 192 words free (28.6 %) after Save and rename. Not run: B6 (CM7 code did not change), and in `stackrun.py` the steps T3e (calibration) and T3g (firmware download), because they write values outside the approval of the user |
| T9 | — | pass: after the rollback, master loads the named set with the saved values; in the new build, the name is there again (`logs/t9_t4_board.txt`) |

**Finding in T7: the stack of the Flash store task.** The first new build had only 29 of 192 words free after a Save and a rename (15.1 %, limit 25 %; `logs/t7_stack_before_fix.csv`). Cause: the write now has two functions, and both kept their records on the stack. Correction: the records of a write are static in `ab_record.c`, like the other work buffers there. The task size did not change. After the correction, 64 words are free after a Save (33.3 %).

T1, T2, T4, T6 and T9 used the build before this correction. T8, T10, T3, T5 and T7 ran with the corrected build.

**Restore.** The tests wrote only to set 3 and to the system record. At the end, set 3 was erased with a temporary command of the test build. All 8 set areas have the same CRC as before the tests, and the active set, the board name and the IP settings are the same (`logs/restore_compare.txt`). After a power cycle with master, the board starts in OFF with the same values and no new crash record.

**Limits of the tests**
- T3 resets the MCU. A real power cut during a write was not done on the board. T8 simulates a cut at each write step.
- T4 did not load sets 1 and 7, and T6 did not use a set with a real write time.
- The new profile was not opened in DSHub.
- T1, T2, T4, T6 and T9 were not repeated after the stack correction.

**Flash check.** The code in the flash was read back and compared with the hex file after each flash (`logs/flash_*.txt`).

**Profile:** generated again (DSHub 9cc9d1f): 104 registers, 125 parameters, 23 commands. Two texts changed, and the note is one line higher. The newer DSHub also adds an empty `streamFlags` field.

**Build:** CM7 2 and CM4 41 warnings, the same as master. CM4 code +2.5 KB, static RAM +0.9 KB (8 names, one copy of the default parameters, the work records of a write). No heap change.

## 8. Common layout with interlock_review (agreed 2026-12-24)
The spec interlock_review adds limits as parameters. Its section 3.4 uses the same rule as SN6:
- `PARAMETERS_LAYOUT_VERSION` stays 1. This spec changes no parameter. interlock_review adds its parameters at the end of `ds_parameters_t` and removes, moves or retypes none.
- A stored set of 125 words loads, and the new parameters get the values of `dsInitializeParameters()`. The set gets the full length at its next Save.
- This branch goes into master before the target V4 of interlock_review.
- After a Save with the longer list, a rollback to a build with 125 words reads that set as empty and starts on the defaults, also the IP address.
- Existing parameters keep their stored values. In interlock_review V4, `I_PS_ADC_CH` = 0 means "no current channel", so an old set selects none. New interlock bits start at 16, because a stored `INTERLOCKS_MASK` keeps its old bits.
- interlock_review V4 adds about 7 parameters; the limits have the default 0 (off).

## 9. Notes
- The tag has its own CRC. A damaged tag gives a set with no name; its parameters stay valid.
- A sector of a set with no name is the same as the earlier firmware writes.
- After a rollback, a Save of the old firmware removes the name of that set.
- After a rollback over a build with more parameters, the old firmware reads the longer sets as empty (as before).
- For new parameters: see the rule at `PARAMETERS_LAYOUT_VERSION` in `application_config.h`.
