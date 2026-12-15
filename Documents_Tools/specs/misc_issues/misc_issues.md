# Spec: small issues (miscellaneous)

**Status:** open list, created 2026-12-15. This spec collects small issues that do not need a spec of their own.

How to use this spec:
- **Add an issue:** give it the next ID (M1, M2, ...), the date, the source, the facts and a test. Set its status to Open.
- **Fix issues:** a spec session takes one or more Open issues. It presents a plan and gets the user's approval first (`CLAUDE.md`, plan first). For each issue: the test before the fix, the same test after, both results in this file.
- **Close an issue:** set its status to Done (or Won't fix, with the reason and the user's decision), with the date and the commit.
- **Move an issue out:** if an issue becomes large, or touches safety, write a spec for it, and set its status here to Moved, with a link.
- This spec stays open in the tracker. Its status is Active while a session works on it, else Draft.

## Issues

| ID | Date | Title | Source | Status |
|---|---|---|---|---|
| M1 | 2026-12-15 | AXI SRAM loses the last CM7 write at a reset | failure_hooks F-D | Open |
| M2 | 2026-12-15 | CubeIDE `clean` does not delete the CM4 application objects | failure_hooks F-E | Open |

### M1 – AXI SRAM loses the last CM7 write at a reset

- **Facts:** in the failure_hooks test build, CM7 wrote a test word in AXI SRAM (64-bit ECC), then the fatal path reset the board. After the reset, the word still had its old value, so CM7 crashed again at the next boot (record #7 of run 1, `Done/failure_hooks/logs/after_t3_cm7.log`). **Probable cause (to confirm with the test):** the AXI SRAM ECC works on 64-bit words, so a 32-bit write can stay in the ECC write buffer until the next write. A reset loses it (see RM0399, the AXI SRAM ECC section). The crash records are in SRAM4 (32-bit ECC), so the records are not affected.
- **State today:** the test build clears the word at the CM4 boot. The release build has no data that must survive a reset in AXI SRAM. The SHARED block and the ADC store control area are in AXI SRAM, but a reset starts them again.
- **Risk:** a later change that keeps data across a reset in AXI SRAM, or that reads the last value of a word after a fault, can get an old value.
- **Proposed action:** a comment in `shared_data.h` and `adc_store.h` ("AXI SRAM: the last 32-bit write can be lost at a reset; write 64-bit words, or write a second word in the same 64 bits, for data that must survive a reset"), and the same note in `memory_map.html`.
- **Test:** test build: CM7 writes a 32-bit word with a known value, then a system reset; read the word over SWD. Confirms if the old value is read. After the action: a 64-bit write (or a dummy write) keeps the value.

### M2 – CubeIDE `clean` does not delete the CM4 application objects

- **Facts:** `make clean` in `CM4/Release_Combined` does not delete the objects of `CM4/application/source`. So a "clean" build compiles only part of CM4 again, and gives fewer warnings (40) than a full build (44 on master 4f951eb). REGRESSION B1 now tells this.
- **Risk:** a warning count from a "clean" build is not the real count, and an old object can stay in a build after a header change.
- **Proposed action:** `build.sh clean` (in `Done/task_stack_sizing`) also deletes `CM4/Release_Combined/application/**/*.o` and `*.d`. Make one build script for all specs in `Documents_Tools/` (for example `Documents_Tools/build.sh`), and record the new warning baseline.
- **Test:** `build.sh clean`, then count the `.o` files in `CM4/Release_Combined/application/source` (confirms if they are not 0), and the warnings. After the action: 0 objects after clean; the full count of warnings.
