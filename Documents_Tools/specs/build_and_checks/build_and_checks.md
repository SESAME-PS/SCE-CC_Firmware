# Spec: a build that Git can reproduce, and one script for all computer checks

**Status:** Draft, 2027-01-01. Decisions BC1–BC6 are open. No target has started.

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

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| BC1 | The build | (a) **S0 tries the IDE without a window (`headless-build.sh` of CubeIDE 2.3.0): it can possibly make the makefiles again from the `.cproject` files, which are in Git. If it meets R1 to R6, use it. If not, use (b)** (recommended: possibly the smallest change). (b) CMake files, written by hand, one target for each core. (c) One makefile, written by hand. (d) Put the present makefiles in Git, with relative paths. |
| BC2 | The source list, if BC1 is (b) or (c) | (a) **A list of files in Git** (recommended: the list shows each file, and a file that is not finished does not compile). (b) All files of a folder. |
| BC3 | STM32CubeIDE | (a) **It stays for debug, and it can build as today; the script is the official build** (recommended). (b) The IDE uses the new build. |
| BC4 | The present build | (a) **Keep it until the comparison of R4 passes, then remove it from the scripts** (recommended). (b) Keep both. |
| BC5 | The check script | (a) **The quick checks always; the slower host tests with an option** (recommended). (b) All, always. |
| BC6 | GitHub Actions | (a) **Not in this spec: first the script, then decide** (recommended). It needs the compiler on a server. Its start must be the push, because the project uses no pull requests. (b) Add it here. |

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

- [ ] **S0 – Confirm.** Run T1, T2, T3 and T5 on master. Try BC1 (a) in a new clone. Find which bytes change between two builds (T4). Record the results.
- [ ] **S1 – Plan and decisions** BC1–BC6, with the user.
- [ ] **S2 – The check script.** It does not depend on the build. *Accept:* T7.
- [ ] **S3 – The build.** *Accept:* T1 to T6.
- [ ] **S4 – The other scripts and the IDE.** `build.sh`, the flash scripts, the compile list for the editor. *Accept:* T8.
- [ ] **S5 – Records.** `README.md` of the scripts, REGRESSION B1, the tracker, misc_issues M2 (Done). *Accept:* T9.

## 6. Files

New build files at the location of BC1; `Documents_Tools/scripts/build.sh`, `build_flash_jlink.sh`, `build_flash_stlink.sh`, `README.md`; the new check script in `Documents_Tools/scripts/`; `Documents_Tools/gen_compile_commands.py`; `.gitignore`; `Documents_Tools/specs/REGRESSION.md`; `SPECS_TRACKER.md`; `misc_issues.md` (M2).

**Other specs:**
- `task_files` divides large source files, so it adds many files. F3 costs more time there. This spec is better before `task_files`.
- This spec changes no firmware code, so it can run at the same time as a spec that changes the firmware. T9 needs the rig for a short time only.
- It does not repair M12 (the CubeMX generation).

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
