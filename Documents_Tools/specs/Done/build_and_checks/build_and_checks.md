# Spec: a build that Git can reproduce, and one script for all computer checks

**Status:** Done, 2027-01-02. All targets and tests pass.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**Source:** the check of an external opinion on the firmware (2027-01-01). The user approved this draft.

**In scope:** how the two cores are compiled and linked, and the checks that need no board.
**Not in scope:** the firmware code, the compiler options, the linker scripts and the tests on a board.

## 1. Problem

Facts from master `4503114` (version 0.33). S0 confirms each one before a change.

- **F1: Git does not have the build.** `build.sh` uses the makefiles in `CM4/Release_Combined` and `CM7/Release_Combined`. STM32CubeIDE writes them, and `.gitignore` excludes them. A new clone or a new worktree cannot build until somebody runs the IDE or copies these folders.
- **F2: the build files have absolute paths.** 29 of them contain the path of the main checkout. A copy in a worktree must get a new path in each file, or it compiles the files of the main checkout.
- **F3: a new source file needs work by hand.** `objects.list` and the `subdir.mk` of the folder must get the new file at each merge. If not, the link fails. Two cases: `event_history.c` and `task_message.c`. The branch of `usb_console` has one more.
- **F4: old objects stay after a clean** (misc_issues M2). `make clean` does not delete the objects of `CM4/application/source`. A user must delete them first. An old object can stay in a build, and the count of warnings is then not correct.
- **F5: the compile list for the editor comes from the same makefiles.** `gen_compile_commands.py` (110 lines) reads a dry run of `make`.
- **F6: no script runs all computer checks.** Four host tests and seven check scripts are in `test_scripts/`. On 2027-01-01 all 11 passed, in less than 10 s together. A person must know each one and start it. More host tests are in `duty_resolution_test/`, `feedback_filter_test/`, `waveform_test/` and `test_scripts/panel_host/`.
- **F7: the CubeMX generator is not a solution now.** A full generation of master removes code that the firmware needs (misc_issues M12). Do not use it to make the CMake files.
- **Goal:** one command builds the same firmware from a new clone. One command runs all checks that need no board.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | A new clone with its submodule builds both cores with one command. No IDE window, no copied folder and no path to change is necessary. |
| R2 | A build in a worktree uses only the files of that worktree. |
| R3 | A new source file needs at most one change in one file, and that file is in Git. |
| R4 | The new build gives the same firmware as the present build: the same compiler version, options, defines, source files and link sequence. S0 first finds which bytes change between two builds of the same source. All other bytes are equal. |
| R5 | A clean build deletes all objects. The count of warnings is correct. |
| R6 | The CM4 build always contains the CM7 image of the same build. |
| R7 | The user can still open, build and debug the project in STM32CubeIDE. |
| R8 | One script runs all computer checks, shows one line for each, and returns an error if one fails. It needs no board and no network, and it changes no file in Git. |
| R9 | `build.sh`, the flash scripts, `make_image.py` and `gen_compile_commands.py` keep their use, or the README tells the new use. |

## 3. Decisions

**The user decided on 2027-01-01:** BC1 **(c)**, all others **(a)**. BC1 (c) replaces the recommendation of the draft: S0 showed that (a) does not meet R4, and a makefile keeps the present compile lines with no added option (F10). The user wants complete compatibility with STM32CubeIDE, so BC9 and BC10 came in addition.

| ID | Subject | Options |
|---|---|---|
| BC1 | The build | (a) **S0 tries the IDE without a window (`headless-build.sh` of CubeIDE 2.3.0): it can possibly make the makefiles again from the `.cproject` files, which are in Git. If it meets R1 to R6, use it. If not, use (b)** (recommended: possibly the smallest change). (b) CMake files, written by hand, one target for each core. (c) One makefile, written by hand. (d) Put the present makefiles in Git, with relative paths. |
| BC2 | The source list, if BC1 is (b) or (c) | (a) **A list of files in Git** (recommended: the list shows each file, and a file that is not finished does not compile). (b) All files of a folder. |
| BC3 | STM32CubeIDE | (a) **It stays for debug, and it can build as today; the script is the official build** (recommended). (b) The IDE uses the new build. |
| BC4 | The present build | (a) **Keep it until the comparison of R4 passes, then remove it from the scripts** (recommended). (b) Keep both. |
| BC5 | The check script | (a) **The quick checks always; the slower host tests with an option** (recommended). (b) All, always. |
| BC6 | GitHub Actions | (a) **Not in this spec: first the script, then decide** (recommended). It needs the compiler on a server. Its start must be the push, because the project uses no pull requests. (b) Add it here. |
| BC7 | `feedback_filter_test` fails (F12) | (a) **Not in the check script; record an issue in misc_issues** (recommended: the correction needs new reference numbers for 48 kHz). (b) Correct it in this spec. |
| BC8 | The source list of the IDE (F8) | (a) **Exclude `datastream/tests` in `CM4/.cproject`, in all configurations** (recommended: R7 needs it). (b) Record an issue only. |
| BC9 | CubeIDE and the makefile can become different | (a) **An IDE check as an option of the check script: the headless CubeIDE builds a scratch clone, and the script compares the source files, the options and the images.** |
| BC10 | The link sequence | (a) **The sequence of CubeIDE, so both builds give equal images. First compare the makefile with the present build in the present sequence (R4), then change the sequence. First check that CubeIDE gives the same sequence in each clone.** The addresses in the official image change one time. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the change if |
|---|---|---|---|
| T1 | New clone in an empty folder, with the submodule, then the build command | the build fails | both cores build, with the same count of warnings as the main checkout |
| T2 | Build in a worktree with one changed line; look for the path of the main checkout in the build log | the path is there | no path of the main checkout; the change is in the image |
| T3 | Add an empty source file with one function that `main.c` calls, then build | the link fails | it builds, after at most one change in one file |
| T4 | Build the same source two times with the present build, then one time with the new build. Compare the images, the map files and the compile lines | — | only the bytes that also change between two present builds are different |
| T5 | Change `shared_data.h`, build, clean, then count the objects | objects stay after the clean (M2) | 0 objects after the clean; both cores compile again after the change |
| T6 | Change one line in CM7, then build one time | — | the CM4 image has the new CM7 image |
| T7 | Put one fault in the source for each check of the check script, one at a time | no common script finds it | the script names the failed check and returns an error |
| T8 | Open, build and debug the project in STM32CubeIDE (the user) | — | it works as before |
| T9 | On a board: REGRESSION B1 to B6 and P1 with the new build; install it with `fw_update.py` | — | pass |

## 5. Targets

- [x] **S0 – Confirm** (2027-01-01). Run T1, T2, T3 and T5 on master. Try BC1 (a) in a new clone. Find which bytes change between two builds (T4). Record the results.
- [x] **S1 – Plan and decisions** BC1–BC10, with the user (2027-01-01).
- [x] **S2 – The check script** (2027-01-01). It does not depend on the build. *Accept:* T7.
- [x] **S3 – The build** (2027-01-02). *Accept:* T1 to T6.
- [x] **S4 – The other scripts and the IDE** (2027-01-02). `build.sh`, the flash scripts, the compile list for the editor. *Accept:* T8.
- [x] **S5 – Records** (2027-01-02). `README.md` of the scripts, REGRESSION B1, the tracker, misc_issues M2 (Done). *Accept:* T9.

## 6. Files

New build files at the location of BC1; `Documents_Tools/scripts/build.sh`, `build_flash_jlink.sh`, `build_flash_stlink.sh`, `README.md`; the new check script in `Documents_Tools/scripts/`; `Documents_Tools/gen_compile_commands.py`; `.gitignore`; `Documents_Tools/specs/REGRESSION.md`; `SPECS_TRACKER.md`; `misc_issues.md` (M2).

**Other specs:**
- `task_files` divides large source files, so it adds many files. F3 costs more time there. This spec is better before `task_files`.
- This spec changes no firmware code, so it can run at the same time as a spec that changes the firmware. T9 needs the rig for a short time only.
- It does not repair M12 (the CubeMX generation).

## 7. Results

### S0 – Before the change (master `ee48636`, 2027-01-01)

Logs: `logs/s0_present_build.txt`, `logs/s0_headless.txt`, `logs/s0_checks.txt`. The scratch tools are in `scripts/`.

| Test | Result with the present build |
|---|---|
| T1 | Confirmed: in a new clone, `build.sh` stops with "CM7/Release_Combined: No such file or directory". |
| T2 | Confirmed, and the build gives no error. With the copied makefiles, 238 compile lines contain the main checkout. An `#error` line in a header of the clone had no effect. A change in `Common/Src` was not in the objects. Only the change in `CM4/application/source` was compiled. |
| T3 | Confirmed: the link fails with "undefined reference". |
| T4 | Two builds are equal in all bytes: bin, hex, elf, map and list. They are also equal to the main checkout. **No byte changes always, so R4 means fully equal images.** CM7 37 092 bytes, CM4 823 524 bytes, 2 and 37 warnings. |
| T5 | Confirmed: after the clean, 43 CM4 objects and 1 CM7 object stay. M2 names only the 38 objects of `application/source`. The next "clean" build shows 35 CM4 warnings, not 37. |

**BC1 (a), the headless build of CubeIDE:** it starts without a display, makes the makefiles from `.cproject`, and takes a new source file with no change. But it does not meet the requirements:

- CM4 does not build on master. The IDE also takes the PC tests of the datastream submodule (`tests/host`), and they do not compile for the board (F8).
- The link sequence is different, so the images are different (R4). The reference objects give the same images as the IDE when they are linked in the sequence of the IDE. The IDE also adds `-ftls-model=local-exec`, which changes no byte.
- It changed two files in Git (`.settings/language.settings.xml`).
- Each clone needs its own IDE workspace. The object of an excluded folder stays after a clean build.

**New findings**

- **F8: the IDE can no longer make a correct CM4 build on master.** The cause is the source list in `CM4/.cproject`. The present makefiles are older than the tests in the submodule. The fault comes when the IDE makes the makefiles again. This is a risk for R7 and T8. Found in a scratch workspace, not in the workspace of the user.
- **F9: `cm7_code.c` reads the CM7 image from a fixed path,** `CM7/Release_Combined/`. A build into a different folder can take an old CM7 image with no error (R6).
- **F10: the CM4 image contains 49 relative source paths** (`../Middlewares/...`, for the crash record). A build that gives absolute source paths to the compiler, as CMake does, changes the image, and the image then depends on the folder of the clone. The option `-fmacro-prefix-map` corrects the path in the text (tested with `tasks.c`).
- **F11: no script in `Documents_Tools` has the execute permission in Git.** In a new clone, `build.sh` gives "Permission denied".
- **F12: `feedback_filter_test` fails on master.** It compares with numbers for an ADC rate of 15 kHz. The ADC rate is 48 kHz now. The other tests pass.
- **F13: `check_ports.py` stops with a Python error if the submodule is not there.**

### S2 – The check script (2027-01-01)

`Documents_Tools/scripts/check_all.sh`. Log: `logs/s2_t7.txt`. The faults of T7 are in `scripts/faults.sh`.

- **Before:** no common script. A person had to know and start 11 quick checks and 7 slow checks.
- **After:** 11 quick checks in 2.5 s, all 18 checks in 79 s. No file in Git changes, and no test program stays, also after an interrupt.
- **T7: pass.** One fault for each of the 18 checks: the script names the check, shows its message and returns 1. For the 11 quick checks, all 11 ran each time, and only the correct one failed.
- The first fault for `panel_p3c` was not found: it changed a text on two pages that this test does not read. A fault on the page that it tests was found.
- Without the submodule the script stops and tells the command to get it (F13). `check_control.py` alone reads fewer files then, with no error.
- `feedback_filter_test` is not in the script (BC7, misc_issues M38).

### S3 – The build (2027-01-02)

Log: `logs/s3_build.txt`. New files: `Makefile`, `CM7/sources.list` and `CM4/sources.list`. `build.sh` starts the makefile and keeps its use. The objects go to `CM?/Build/`, the products stay in `CM?/Release_Combined/`.

| Test | Before | After |
|---|---|---|
| T1 | a new clone does not build | one command builds both cores, 2 and 37 warnings, images equal to the reference |
| T2 | 238 compile lines contain the main checkout | 0; an `#error` in a header of the clone stops the build |
| T3 | the link fails; changes in 2 files that are not in Git | one line in `sources.list`, which is in Git |
| T4 | two present builds are equal | bin and hex equal to the present build, in the present link sequence; the same sources and options |
| T5 | 43 CM4 objects and 1 CM7 object stay after the clean | 0 objects; a change of `shared_data.h` compiles 7 CM7 files and 14 CM4 files |
| T6 | — | one build: 1 CM7 file and `cm7_code.c` compiled, the CM4 image contains the new CM7 image |

- **CubeIDE and the makefile now make equal images** (bin and hex, both cores). CubeIDE gave the same link sequence in two clones with different paths: by folder, then by file name. The lists use this sequence (BC10).
- **The image changes one time.** Only the link sequence is different from 0.34: the sections have the same addresses and sizes, and the symbols have the same names, types and sizes. 7 CM7 symbols and 969 CM4 symbols have a different address. The orchestrator decides about the version number.
- BC8: `Third_Party/datastream/tests` is excluded in all 4 configurations of `CM4/.cproject`. This moved from S4, because CubeIDE cannot build CM4 without it. Only `Release_Combined` was built.
- BC9: `check_all.sh --ide` starts `check_ide.py`. It builds a copy with CubeIDE in a temporary workspace, and compares source files, options, link sequence and images (about 2 minutes). A run with 4 faults found all 4.
- The makefile stops if the compiler version is not 14.3.1, or if the submodule is not there.
- If CubeIDE writes a CM7 image in `Release_Combined`, the next build replaces it, also in the CM4 image (F9). Tested with a false CM7 image.
- **F14: CubeIDE 2.3.0 adds `-ftls-model=local-exec` and `-z noexecstack`.** The present makefiles do not have them. They change no byte, so the makefile does not use them.

### S4 – The other scripts and the IDE (2027-01-02)

Log: `logs/s4_scripts.txt`.

- **`build_flash_jlink.sh` starts `build.sh`.** Before, it had its own build with the makefiles of CubeIDE. Tested with a stub in place of the J-Link program: it gets the correct hex file, and it does not start after a build error. The flash on a board is part of T9.
- **`gen_compile_commands.py` reads the `Makefile`.** It works in a new clone with no build. The list is equal to the old list: 234 files, the same options and the same include sequence. The other configurations still use the makefiles of CubeIDE.
- **The scripts that a user starts have the execute permission in Git** (F11): 72 files and the 2 new ones.
- **T8, the build: pass** (the user, 2027-01-02). In the CubeIDE window, both cores build in a scratch clone. The bin and hex files of both cores are equal to the files of the `Makefile`.
- **T8, the debug session: the first run failed** (the user, 2027-01-02). The program did not stop at `main`, and a pause showed it in `WWDG_RST_IRQHandler` at 0x1BC0.
- **F15: the launch file `(CM7+CM4 Combined) Release M4 Master` debugs the wrong core with the J-Link.** It gives the device `STM32H747XI`, and the J-Link uses CM7 for this name. So CM7 ran the CM4 program. Evidence: the stack pointer 0x20001C58 is `_estack` of CM7, and 0x1BC0 is `Default_Handler` of CM7. The option "stop at main" is also off (`setStopAt` is `false`). The file is the same on master since `3033ac0` (2026-12-05), so the new build is not the cause. **Corrected (approved by the user):** device `STM32H747XI_M4`, and "stop at main" on.
- **T8, the debug session with the corrected settings: pass** (the user, 2027-01-02). It stops at `main` (`main.c` line 294) with the stack pointer 0x30048000, which is `_estack` of CM4. A breakpoint in a task works. After it, the board starts normally, with no new crash record.

### T9 – On a board (2027-01-02)

Log: `logs/t9_board.txt`. Board: Portenta H7 Lite, UID 002E0025 3033510B 34323437, **without the ANA board**. Before the test: version 0.33 in bank 2, 0.32 in bank 1.

| Check | Result |
|---|---|
| B1 | pass: clean build with 2 and 37 warnings; `build_flash_jlink.sh` flashed the image, and the verification passed. All bytes of the hex file are in bank 2 |
| B2 | pass: 100 of 100 |
| B3 | pass: all error counters 0. The lowest free stack is 27 % (`[A] TCP DEBUG C`), MSP 40 %. `stackrun.py` and N5 were not run, because no task changed |
| B4 | pass: all test switches off |
| B5 | pass: no new crash record (7 old ones before and after), WARNINGS 0x100 |
| B6 | pass in the second run: ratio 1.0000 in 150 s. The first run gave 0.9987 in 120 s, with equal rates against the host clock (1.0005 and 1.0004) |
| `fw_update.py --apply` | pass: bank 1 active, equal to the `.bin` in all 823 524 bytes |
| `fw_update.py --rollback` | pass: bank 2 active again |
| P1 | pass (Save approved by the user): saved into register set 2, which was empty; after a restart and a load, parameter 12 has the saved value (8.75). Then the boot set 7 was loaded again: after one more restart, all 137 parameters are equal to before |

Not tested, because this board has no ANA board and no load: real ADC readings and a real output. The machine stayed in INTERLOCK.

Set 2 of this board ("Set 3" in the console) now holds the test copy of P1. After T9, both banks have the new build. It shows version 0.34.
