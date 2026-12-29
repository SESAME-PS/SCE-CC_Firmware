# Project rules

## Spec tracker

`Documents_Tools/specs/SPECS_TRACKER.md` tracks all specs. Keep it current:

1. When you create a spec, add a row to the overview table and a one-line brief under "Draft specs". Write the date of creation.
2. When the work on a spec starts, change its status to Active and move its brief to "Active specs".
3. When a spec is finished and no test remains, change its status to Done. When tests remain, the user decides: Pending (the spec waits for the tests, in `specs/Pending/`) or Closed (finished with the item left open, in `specs/Done/`). Write the date of implementation and the main result in the table.
4. For a finished spec, write a short record: a brief of one or two lines, and two to five benefits that it brought to the system. Use measured numbers (before → after) where the spec has them. Write the remaining tests of a Pending spec, and the open items of a Closed spec.
5. Keep the tracker short. Do not copy the details of the spec. A human reader must see the state of all specs in less than a minute.
6. Update the tracker in the same commit as the spec change.

## Feature list

`Documents_Tools/features/FEATURES.md` is the official feature list of the firmware. It reads like a product feature list from a company. Later it becomes a PDF.

1. When a spec adds, changes or removes a feature that a user can see, update the feature list in the same commit.
2. List only features that work on master. Put planned features under "In development", and move them up when they are finished.
3. Use measured numbers from the specs. Do not claim more than the tests show.
4. Change the release and the date at the top at each update.

## Firmware version

`Common/header/fw_version.h` holds the version number of the firmware, and only this file. The format is `X.YZ`, for example 0.31. `CHANGELOG.md` lists all versions (user rule, 2026-12-29).

1. The orchestrator sets the number at each merge that changes the firmware. A spec session does not change it.
2. Each merge that changes the firmware adds 1 to the last digit (0.31 → 0.32, 0.39 → 0.40). The user decides a larger step: ask when old clients, scripts or stored parameter sets do not work without a change. Documents, scripts and specs only: no new number.
3. In the same commit, add the version to `CHANGELOG.md` with the changes that a user can see, and set it in `FEATURES.md` and the datasheet.
4. After the user approves the commit, set the git tag `v<X.YZ>`.
5. The name of the board is **SCE2-CC**. The file and folder names with `SCE-CC` stay.

## Datasheet

`Documents_Tools/datasheet/SCE-CC_datasheet.html` is the datasheet and operator reference of the firmware, in an infographic style. It shows the features, the options and how to use them. Keep it current at all times (user rule, 2026-12-17).

1. When a spec adds, changes or removes a feature, a command, a console command, a register, a parameter, a state rule, a port or a procedure, update the datasheet in the same commit.
2. Give the register and parameter numbers of the build. When a number moves, correct it in the datasheet.
3. Show only what works on master. Use measured numbers from the specs.
4. Change the master commit and the date in the header and the footer at each update.
5. Write the text in ASD-STE100 Simplified Technical English. Do not write rig names.
6. The orchestrator refreshes the published artifact copy at the merge.

## CM4 heap diagram

Section 5 of `Documents_Tools/memory_map.html` shows how the CM4 FreeRTOS heap is used, and the stack of each task. Keep it current at all times.

1. `Documents_Tools/heap_diagram/heap_section.py` generates the section. Change the data in the script, run it, then refresh the published copy. Do not edit the section by hand.
2. Each task has one line in `TASKS`. When a change adds or removes a task, or changes a stack size, update the script in the same commit.
3. Also update the script when a change affects other heap users: the heap size, the network buffers, the sockets and their buffers, queues or timers.
4. Give each value at boot and under the highest load (REGRESSION N5, the 30-minute stress test).
5. If the change can make a considerable difference to the measured values, ask the user to measure: `sys-stats` and `task-stats` after the boot and after N5. Examples: a new task, a new socket or server, a change to the network buffers, or a stack or heap change of more than about 5 %.
6. Otherwise, a calculated value is permitted. Mark it as calculated (source `"c"` in the script).
7. Give the build and the date of the values. Do not name a rig.

## Spec orchestration

One session is the **orchestrator**. It writes or starts the specs, starts one **spec session** for each spec, gives out the rig, checks the finished work, and merges it. Decisions O1–O8 of 2026-12-05.

### Rules for a spec session
1. Work on one spec only, on your own branch `<area>/<task>` in your own worktree, from the latest master.
   **Plan first:** before you change a file, present a plan to the user and get the user's approval. Do this for each spec and for each later change of the plan (user rule, 2026-12-07).
2. Change only the files that your brief permits, and only in your own worktree, never in the main checkout. Commit only on your own branch, never on `master`.
3. Confirm each finding with a test before the fix. Run the same test after the fix. Record both results in the spec.
4. Keep the scripts and `logs/` in the spec folder. Update the spec tracker.
   **Shared scripts:** use the tools in `Documents_Tools/scripts/` and the tests in `Documents_Tools/test_scripts/` first. Do not write a new script for a job that one of them does. If a spec needs more, improve the shared script there, keep its old use working, and update its `README.md`. Put only scripts for one spec in the spec folder. Run the shared tests from the spec folder, so that the records go into its `logs/` (user rule, 2026-12-17).
   **Scripts from a Done spec:** never run a script from a `specs/Done/` or `specs/Pending/` folder, because it writes its records there. To use one, move it with `git mv` into `Documents_Tools/test_scripts/`, make it write its records into `logs/` of the current folder, update `REGRESSION.md` and the `README.md`, and run it from there. The other Done scripts stay as the record of their logs (user rule, 2026-12-23).
   **Test dashboard:** during rig tests, run `Documents_Tools/scripts/testdash.py` and write each step into `logs/dash_status.txt`. Put `[rig]` in the step line only while you hold the rig (user rule, 2026-12-23).
5. Ask the user before your commit. Make one commit for the finished spec, on your branch (O2).
6. **Do not merge into master. Do not push.** Only the orchestrator merges and pushes (O4).
7. **The rig is shared.** Ask the orchestrator for the rig before you flash or test. Tell it when you stop, and which build is on the board.
8. Ask the user directly for rig actions (cable, sudo, power). Tell the orchestrator about the request too (O3).
9. Report to the orchestrator: at each finished target, at each decision for the user, when you are blocked, and when the spec is finished.
   **Blocked tests:** if a test cannot run because a feature is missing (for example the machine task, machine_task fault A), record it in your spec as an open item and report it to the orchestrator. Do not drop the test (user rule, 2026-12-14).
10. After a merge to master, rebase your branch when the orchestrator tells you.

### Rules for the orchestrator
1. At most **2** active spec sessions (O1). No file is locked, because each session works in its own worktree (user rule, 2026-12-15). Before a merge, rebase the branch onto master and repair the conflicts that remain. Tell the other sessions which files changed, also the files that many specs change (`application_config.h`, `FreeRTOSIPConfig.h`, the `.ioc`, the linker scripts).
2. Give the rig to one session at a time.
3. Before a merge, check: the targets and their before/after results; the full diff (no test switches on, no debug code, no files outside the brief); a clean CM7 and CM4 build with no new warnings; the regression lists in `Documents_Tools/specs/REGRESSION.md` for the changed areas (O5); the spec, its logs, the tracker, and the memory map if the layout changed; the commit text.
4. Merge: rebase onto master, run the tests again if master changed, fast-forward only. Push only when the user says "push" (O4).
5. After a merge: tell the other active sessions to rebase; delete the branch; move the spec folder to `specs/Done` or `specs/Pending` (rule 8); update the tracker; archive the session after the user agrees.
   **Worktree:** when you archive a finished spec session, also delete its worktree and its branch. First check that the worktree has no changes (`git -C <worktree> status --porcelain` gives nothing) and that its commit is in master. Then run `git worktree remove --force <worktree>` (`--force` is needed because of the submodule) and `git worktree prune`. If the worktree has changes, do not delete it: tell the user what is in it, and ask (user rule, 2026-12-15).
6. Tell the user in one line about each request from a session for a user action or decision.
7. When a session reports a blocked test, add it as a test to the open spec that can run it. Tests that need the machine task go to `machine_task`. If no open spec fits, ask the user (user rule, 2026-12-14).
8. **Remaining tests (Pending or Closed):** when a spec comes back finished, check if tests remain, for any reason (no hardware, a missing feature, a step that was left out). If tests remain, show them to the user with the reason for each. Then ask: close the spec, or send it to `specs/Pending` to wait for the tests. Never choose this alone. A Pending spec stays in `specs/Pending` until its tests pass, or until the user decides that it is finished. Then move it to `specs/Done` (user rule, 2026-12-24).
   **Open sessions of Pending specs:** the session of a Pending spec that is not archived can finish the remaining tests of its spec. The user triggers it, in that session or through the orchestrator. The session first moves its branch to the latest master, then asks the orchestrator for the rig. It writes its records into the `specs/Pending/` folder of the spec. If the session is archived, start a new session for the tests (user rule, 2026-12-27).
