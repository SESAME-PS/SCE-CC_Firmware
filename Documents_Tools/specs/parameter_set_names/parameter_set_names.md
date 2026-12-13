# Spec: names for the parameter sets

**Status:** draft 2026-12-13. Decisions SN1–SN5 are open. No target has started.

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

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | Each of the 8 sets has a name of up to N characters (SN2). An empty name shows as "Set k". |
| R2 | The name and the parameters of a set are written together. A power loss during a save gives the old set with its old name, or the new set with its new name, never a mix. |
| R3 | Sets saved by the current firmware still load after the update, with an empty name. No stored set is lost. |
| R4 | Only printable ASCII is accepted (0x20–0x7E). A bad or too long name is refused with a clear status, and nothing is written. |
| R5 | The operator can read the names of all sets and the name of the active set, and can give a name to a set, through the interfaces of SN3. |
| R6 | A name change follows the control rule: only the interface in control can write it. |
| R7 | The feature list, the DSHub profile (`sce2_profile.rs`) and REGRESSION P (parameters) are updated. |

## 3. Decisions (open)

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

## 5. Targets

- [ ] **N0 – Confirm.** Run T1 on master. Record the result.
- [ ] **N1 – Decisions** SN1–SN5.
- [ ] **N2 – Store.** The name in the set record (or the table, SN1), the read of the old layout, and the name check. *Accept:* T2, T3, T4.
- [ ] **N3 – Interfaces.** CLI commands, registers and the rename command (SN3, SN4). *Accept:* T1, T5, T6.
- [ ] **N4 – Host and documents.** DSHub profile (SN5), `FEATURES.md`, REGRESSION P. *Accept:* T7; the profile check passes.

## 6. Files

`CM4/application/source/flash_store.c`, `CM4/application/header/flash_store.h`, `CM4/application/source/parameters.c` (CLI), `CM4/application/source/application_commands.c` (command 22, SN4), `Common/header/apptypes.h` (command and status values), `CM4/application/header/ds_sce2_cc_registers.h`, `ds_sce2_cc_register_descriptions.csv`, `registers.c` and `value_check.c` (SN3), `Documents_Tools/dshub/sce2_profile.rs` and the generated profile, `Documents_Tools/features/FEATURES.md`, `Documents_Tools/specs/REGRESSION.md`. Scripts and `logs/` in this folder. No shared file, unless the set count or the QSPI map changes (`application_config.h`).

**Note:** a new register set moves the read/write register indices again (as in register_parameter_duplicates). Host scripts must take the indices from the header.
