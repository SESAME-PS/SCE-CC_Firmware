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
| M2 | 2026-12-15 | CubeIDE `clean` does not delete the CM4 application objects | failure_hooks F-E | Done in build_and_checks (2027-01-02) |
| M3 | 2026-12-16 | `[DS] TCP` stack went down to 18 % free one time | adc_input_range | Open |
| M4 | 2026-12-16 | `[A] ADC Cal` stack is below the 25 % limit | adc_input_range, adc_sdram_storage | Open |
| M5 | 2026-12-16 | ANA board I2C errors during wiring changes | adc_input_range | Open |
| M6 | 2026-12-17 | WARNINGS bit 8 (ANA I2C) set during the stack run and N5 | machine_task F12 | Open |
| M7 | 2026-12-17 | `V_PS_MEAS` is old while the CM7 loop is off | machine_task F13 | Done in interlock_review (2026-12-25) |
| M8 | 2026-12-17 | `stackrun.py` has no stack size for `[A] Machine` | adc_sdram_storage merge check | Open |
| M9 | 2026-12-17 | Board restart with no crash record | adc_sdram_storage merge check | Moved to [core_supervision](../core_supervision/core_supervision.md) (F7), 2026-12-28 |
| M10 | 2026-12-20 | CM4 run-time counter (TIM2) runs 5.1 % fast | udp_streaming S2 rig test | Open |
| M11 | 2026-12-22 | `MODULATOR_UNDERRUNS` counts false underruns when the ADC interrupt is late | regulation_store, udp_streaming F-S3 | Moved to [isr_order](../isr_order/isr_order.md) (T3), 2026-12-28 |
| M12 | 2026-12-24 | A full CubeMX generation of master breaks the build | rtc_enable F1 | Open |
| M13 | 2026-12-24 | `build_flash_jlink.sh` prints "flash done" when nothing was written | link_loss_detection OI4 | Open |
| M14 | 2026-12-24 | A J-Link session that ends without `exit` leaves the CM4 halted | link_loss_detection | Open |
| M15 | 2026-12-24 | A Save and command 19 are accepted during an ADC calibration | code review | Open |
| M16 | 2026-12-24 | `ADC:R` refuses channel 0 and accepts channel 8 | code review | Open |
| M17 | 2026-12-24 | The stream reading index is wrong after a pause of more than 24.8 hours | code review | Open |
| M18 | 2026-12-24 | Old text: comments, `FEATURES.md`, REGRESSION numbers, script notes | code review, link_loss_detection | Open |
| M19 | 2026-12-24 | Unused tasks and 14 `.bak` files in git | code review | Open |
| M20 | 2026-12-24 | A new worktree cannot build at once | link_loss_detection | Open |
| M21 | 2026-12-25 | The register description table has no line for `RTC_SET_TIME` | parameter_set_names | Open |
| M22 | 2026-12-27 | With an SD card, the board does not start (CM7 waits 10 s, the card start takes 37 s) | pending tests | Moved to [sd_logger](../sd_logger/sd_logger.md) (F8), 2026-12-28 |
| M23 | 2026-12-27 | A failed `HAL_RTC_Init()` stops the CM4 start | pending tests | Moved to [core_supervision](../core_supervision/core_supervision.md) (F9), 2026-12-28 |
| M24 | 2026-12-27 | `[A] Machine` stack: the first ON takes 34 words more, near the 25 % limit | tcp_control_panel | Done in tcp_control_panel (2026-12-28, `efd3824`) |
| M25 | 2026-12-28 | All boards have the same USB serial number | orchestrator check | Moved to [network_identity](../network_identity/network_identity.md) (F6), 2026-12-28 |
| M26 | 2026-12-28 | Crash records: all 23 have an explanation, but a record does not show its build | tcp_control_panel, user request | Moved to [core_supervision](../core_supervision/core_supervision.md) (F10), 2026-12-28 |
| M27 | 2026-12-28 | Two Portenta boards failed: find the cause and repair them | user | Open |
| M28 | 2026-12-29 | The default ADC range does not agree with the wiring, and one Reset accepts it | interlock_review | Open |
| M29 | 2026-12-29 | **Safety, high:** a short or an overload of the output does not stop the converter | ps_task F22 | Open |
| M30 | 2026-12-29 | ADC readings that stop in ON: no safe board test | ps_task | Open |
| M31 | 2026-12-29 | ADC interrupt time with `REGULATION_FREQ_DIVIDER` = 1 is not measured | ps_task T16 | Open |
| M32 | 2026-12-29 | V_PS signal shorted to 0 V or stuck: tested only on the computer | ps_task T6 | Open |
| M33 | 2026-12-29 | Over-voltage below the negative limit: tested only on the computer | ps_task PT18 | Open |
| M34 | 2026-12-29 | V_PS open at 1.0 V and DC link wire open: not repeated with the final build | ps_task T4, T7 | Open |
| M35 | 2026-12-29 | A name question from the network (LLMNR) restarted CM4: stack overflow in the IP-task | network_ports F9 | Done in version 0.3 |
| M36 | 2026-12-30 | Two tasks can claim the `[A] ADC Cal` task at the same time | code review (task map) | Repaired by task_messages (S6): only the Machine gives work to the task. Tested with a simulated power loss. A real power cut of the ANA board is open |
| M37 | 2027-01-01 | The size check of the shared memory accepts a 64-bit field | check of an external opinion | Open |
| M38 | 2027-01-01 | `feedback_filter_test` compares with values for the old ADC rate, and fails | build_and_checks F12 | Open |

### M1 – AXI SRAM loses the last CM7 write at a reset

- **Facts:** in the failure_hooks test build, CM7 wrote a test word in AXI SRAM (64-bit ECC), then the fatal path reset the board. After the reset, the word still had its old value, so CM7 crashed again at the next boot (record #7 of run 1, `Done/failure_hooks/logs/after_t3_cm7.log`). **Probable cause (to confirm with the test):** the AXI SRAM ECC works on 64-bit words, so a 32-bit write can stay in the ECC write buffer until the next write. A reset loses it (see RM0399, the AXI SRAM ECC section). The crash records are in SRAM4 (32-bit ECC), so the records are not affected.
- **State today:** the test build clears the word at the CM4 boot. The release build has no data that must survive a reset in AXI SRAM. The SHARED block and the ADC store control area are in AXI SRAM, but a reset starts them again.
- **Risk:** a later change that keeps data across a reset in AXI SRAM, or that reads the last value of a word after a fault, can get an old value.
- **Proposed action:** a comment in `shared_data.h` and `adc_store.h` ("AXI SRAM: the last 32-bit write can be lost at a reset; write 64-bit words, or write a second word in the same 64 bits, for data that must survive a reset"), and the same note in `memory_map.html`.
- **Test:** test build: CM7 writes a 32-bit word with a known value, then a system reset; read the word over SWD. Confirms if the old value is read. After the action: a 64-bit write (or a dummy write) keeps the value.

### M2 – CubeIDE `clean` does not delete the CM4 application objects

- **Result (2027-01-02, build_and_checks):** `build.sh` uses the new `Makefile`, not the makefiles of CubeIDE. After `make clean`, 0 objects of this build stay (before: 44). A full build gives 2 (CM7) and 37 (CM4) warnings.

- **Facts:** `make clean` in `CM4/Release_Combined` does not delete the objects of `CM4/application/source`. So a "clean" build compiles only part of CM4 again, and gives fewer warnings (40) than a full build (44 on master 4f951eb). REGRESSION B1 now tells this.
- **Risk:** a warning count from a "clean" build is not the real count, and an old object can stay in a build after a header change.
- **Proposed action:** `Documents_Tools/scripts/build.sh clean` also deletes `CM4/Release_Combined/application/**/*.o` and `*.d`. Record the new warning baseline. (The shared build script exists since 2026-12-17.)
- **Test:** `build.sh clean`, then count the `.o` files in `CM4/Release_Combined/application/source` (confirms if they are not 0), and the warnings. After the action: 0 objects after clean; the full count of warnings.

### M3 – `[DS] TCP` stack went down to 18 % free one time

- **Facts:** after the adc_input_range T5 runs and a wiring change, `task-stats` showed `[DS] TCP` with 35 of 192 words free (18 %). All repeat tests gave 69–82 words free. Command 18 over the datastream was not in `stackrun.py` before; it uses 13 words more than on master (69 against 82 words free). Source: `Done/adc_input_range/logs/stack18.txt`.
- **Risk:** the task can be near the 25 % limit, or below it, in a sequence that no test covers.
- **Proposed action:** add command 18, the parameter Load and the calibration commands over the datastream to `stackrun.py`. Find the sequence that gives the low value. Then set the stack size from the measured value.
- **Test:** `stackrun.py` with the new steps, the N5 stress test and a DSHub connection. Confirms if a value below 48 words free occurs. After the action: at least 25 % free in all steps.
- **Seen again 2026-12-27** (master eb03eca2): 35 of 192 words free (18.2 %) after the 30-minute N5; 71 before it. `Done/interlock_review/logs/pending_ana_n5_stats.txt`.
- **Data of 2026-12-27** (tcp_control_panel P4, fresh boot, requests over TCP): 105 → 71 of 192 words free in the step with the first ON, the same on master eb03eca2 and on build 1b04775d. The difference is 34 words, the size of the FPU registers that a context switch saves. In a later run from a fresh boot, step T1 alone (float writes over TCP, no ON) gave the same 105 → 71. So the requests cause it, not the state ON.

### M4 – `[A] ADC Cal` stack is below the 25 % limit

- **Facts:** after adc_input_range, a calibration run (commands 10 and 11) leaves 48 of 192 words free (25.0 %). Before the spec: 51 words. Source: `Done/adc_input_range/logs/b3_stackrun.csv`, step T3e.
- **Facts (2026-12-17, adc_sdram_storage merge check, step T3e):** master 2df7854 leaves 44 of 192 words free (22.9 %); the adc_sdram_storage build leaves 42 (21.9 %). The task code is the same in both builds, so the 2 words are a change of the exception frame. The value is now below the limit on master. Sources: `Done/adc_sdram_storage/logs/merge_check_master_t3e_stackrun.csv`, `Done/adc_sdram_storage/logs/merge_check_b3_stackrun.csv`.
- **Risk:** a small change in the calibration path can take the task below 25 %.
- **Proposed action:** increase the stack to 208 words (or 224), and update the heap diagram (`heap_section.py`).
- **Test:** calibration commands 10 and 11, then `task-stats`. Confirms 42–48 words free (below or at 25 %). After the action: more than 25 % free.
- **2026-12-27** (master eb03eca2, a calibration with the ANA board): 47 of 192 words free (24.5 %). `Done/interlock_review/logs/pending_ana_stackrun_out.txt`.

### M5 – ANA board I2C errors during wiring changes

- **Facts:** during the adc_input_range wiring changes on the ADC inputs, `ANA_I2C_ERRORS` increased by 3, on master and on the branch. The task recovered each time.
- **Risk:** probably none, if the cause is a disturbance from the wiring. Not known if a disturbance in operation can cause the same errors.
- **Proposed action:** find the cause: the cable, the ground connection or the bus speed. Record the result. Change nothing if the cause is the wiring work only.
- **Test:** connect and disconnect a source on an ADC input 20 times, with the board powered. Read `ANA_I2C_ERRORS` before and after.

### M6 – WARNINGS bit 8 (ANA I2C) set during the stack run and N5

- **Facts:** at the end of the machine_task stack run and N5 (2026-12-17), WARNINGS bit 8 (ANA board I2C) was set with no operator action and no wiring change. It stayed latched until the Reset, which is correct. Source: `Done/machine_task/machine_task.md`, F12.
- **Data, 2026-12-29 (tcp_control_panel 7.15):** `netstress.py`, 2 minutes, build 1b04775d: 8 errors in 10 rounds, from 0 to 4 in one round, with the warnings 8 and 12. `ANA_I2C_STATUS` was 0 after each round, with 0 recoveries. An open panel does not change this (also 8 in 10 rounds).
- **Risk:** an I2C fault under network load can stop the ANA board task from applying a switch change or reading the temperature for a short time.
- **Proposed action:** log `ANA_I2C_STATUS`, `ANA_I2C_ERRORS` and `ANA_I2C_RECOVERIES` during N5. Find the status (1 expander, 2 TMP117, 3 bus stuck) and the time of the error. See also M5.
- **Test:** N5 and the stack run with the I2C registers read once a second. Confirms if `ANA_I2C_ERRORS` increases. After the action: no error in N5, or a known cause and a recorded decision.

### M7 – `V_PS_MEAS` is old while the CM7 loop is off

- **Done:** interlock_review (`903b73b`): CM7 publishes both values for each ADC sample, in all states. Before: 8 V in OFF gave no interlock. After: interlock 2.
- **Facts:** CM7 writes `vout_measured` only in `Regulator_Update()`, which runs only while the loop is on (`CM7/application/source/regulator.c`). With the loop off, `V_PS_MEAS` keeps its last value: with no supply it read exactly 2.000 V. The Supervisor compares this value with the V_PS interlock limit. Source: `Done/machine_task/machine_task.md`, F13.
- **Risk (safety):** in OFF and STANDBY, an overvoltage on the output is not seen by the V_PS interlock. An old high value can also hold an interlock after the cause is gone.
- **Proposed action:** CM7 publishes `vin_measured` and `vout_measured` from each ADC sample (or at its 100 Hz housekeeping) also when the loop is off. Check the same for `I_PS_MEAS`. Because this touches safety, the misc_issues rules say to move it to a spec of its own; the user decides.
- **Test:** loop off (OFF), change the input on the V_PS channel. Confirms if `V_PS_MEAS` does not follow. After the action: `V_PS_MEAS` follows within 10 ms in OFF, STANDBY and ON; an interlock limit below the value trips in OFF.

### M8 – `stackrun.py` has no stack size for `[A] Machine`

- **Facts:** the size table in `test_scripts/stackrun.py` (first in `Done/task_stack_sizing/`) (`MASTER`, `K2`) has no line for the Machine task, which machine_task added (`MACHINE_TASK_STACK_SIZE` 96 words, `application_config.h`). The script checks only the tasks in its table, so it does not check the 25 % limit for this task. Source: the adc_sdram_storage merge check, 2026-12-17.
- **Risk:** a low free stack of the Machine task is not reported by the stack run.
- **Proposed action:** add `"[A] Machine": 96` to the table. Better: read the stack sizes from `application_config.h`, so that the table cannot differ from the build.
- **Test:** `stackrun.py` on master: confirms that `[A] Machine` is not in the result. After the action: the task is in the result, with its percentage free.

### M9 – Board restart with no crash record

- **Facts:** on 2026-12-17 at about 12:51:41, during a pause in the adc_sdram_storage merge check, the board restarted. No test command was in progress. There was no new crash record, and WARNINGS was 0 after the restart. The operator does not know if a reset or a power cycle was done at that time. Source: `Done/adc_sdram_storage/adc_sdram_storage.md`, section "Merge check".
- **Risk:** if the cause is not the operator, a restart that the crash log does not record can occur. The possible causes include a power loss, a brown-out reset, the reset pin, or a watchdog that the crash path does not record.
- **Proposed action:** read the RCC reset flags (`RCC_RSR`: pin, power-on, brown-out, independent watchdog, window watchdog, software) at each boot, and keep the last value in a register or in the crash log. Then a restart always shows its cause.
- **Test:** before the action: a pin reset, a power cycle and a software reset give no different record (confirms). After the action: each of the three restarts shows its own cause.

### M10 – CM4 run-time counter (TIM2) runs 5.1 % fast

- **Facts:** during the udp_streaming S2 tests (2026-12-20), the "Time since startup" of `sys-stats` grew 551 s in 525 s of wall time (+4.95 %). The value comes from `fGetRunTimeCounterValueInSeconds()` (`CM4/Core/Src/tim.c`), which counts TIM2 interrupts as 100 µs each. TIM2 runs from the APB1 timer clock (240 MHz) with prescaler 225 and period 100 (`tim.c`, `MX_TIM2_Init`), so the interrupt rate is 240 MHz / (226 × 101) = 10 514 Hz, not 10 000 Hz: 5.1 % fast. The FreeRTOS tick and the ADC rate are correct (REGRESSION B6, the stream rate 47 999.5 Hz).
- **Risk:** small. The uptime in `sys-stats`, `sdram_time_register` and any CM4 time that uses this counter are 5.1 % too large. The CPU percentages of `task-stats` are ratios, so they are correct.
- **Proposed action:** set TIM2 to prescaler 239 and period 99 (240 MHz / (240 × 100) = 10 kHz) in the `.ioc` and in `tim.c`. Check which other code uses `ullFreeRTOSTimerCount` (for example the CM4 uptime in the crash record).
- **Test:** before: read "Time since startup" twice with 300 s or more of host time between the reads; confirms if the rate is about 1.05. After: the rate is 1.000 ± 0.002.

### M11 – `MODULATOR_UNDERRUNS` counts false underruns when the ADC interrupt is late

- **Facts:** `PWM_CheckModulatorProgress()` (`CM7/application/source/pwm.c:234`) runs in the ADC interrupt and compares the PWM periods since the last check with N × M. At M = 2 it runs at timer count 1 670..1 802 of 2 000, only 200–330 counts (0.4–0.7 µs) before the PWM period boundary. If the interrupt starts a little later, one check sees one period less and the next check one period more. The check counts the deficit as an underrun and ignores the surplus. Source: regulation_store, 2026-12-22.
- **Test (confirms):** an experiment build with a 290-cycle delay before the check gave 151 underruns and 148 surplus periods in 30 s; without the delay 0 and 0 (master and the regulation_store build, 50 s each). So no PWM period was lost. udp_streaming saw 0 → 10 149 underruns in 41 s with its stream on at M = 2: probably the same false count (to confirm in its T16, with the surplus counted).
- **Risk:** the counter is the main health value of the modulator. False counts hide real underruns and give false alarms.
- **Proposed action:** count the net deficit (expected − elapsed, summed) over many iterations, or check at a point far from the period boundary. Keep a separate count of the surplus for diagnostics.
- **Test (after):** the experiment build with the 290-cycle delay gives a net deficit of 0 ± 1; a real lost period (forced) is still counted.
- **2026-12-27** (master eb03eca2, M = 2): 1 underrun in 10 minutes of ON, in the same second as the console command `ADC:STORE`. The profiling build counted about 2 500 each second (150 206 in 60 s). The ADC interrupt is 69 cycles longer than on 2026-12-23, so the margin to the period boundary is smaller. The regulation was correct (1.0001 V). The surplus was not counted, so it is not proved that these counts are false. `Done/interlock_review/logs/pending_ana_a4.txt`.

### M12 – A full CubeMX generation of master breaks the build

- **Facts:** in the spec rtc_enable (2026-12-23), a full CubeMX generation of master removed the CM4 `SystemClock_Config()` (a copy by hand outside the user code sections) and the `HAL_Delay()` calls of the CM4 `main()`. It also changed `eth.c`, `spi.c`, `hrtim.c`, `ffconf.h`, `syscall.c`, the CM7 `main.h` and `gpio.c` and `ETH_*_DESC_CNT`, and it wrote CRLF line ends. The build failed. rtc_enable applied only the RTC and LSE part (`Done/rtc_enable/logs/cubemx_rtc_generation.patch`, `cubemx_lse_bypass.patch`). Source: `Done/rtc_enable/rtc_enable.md`, F1.
- **Risk:** each later `.ioc` change needs a manual merge of the generated code. A person who accepts the full generation loses code that the firmware needs (for example the CM4 clock set-up, which CM7 waits for).
- **Proposed action:** move each change by hand into the USER CODE sections, or into application files, so that a generation keeps it. Make the `.ioc` agree with the code (for example `ETH_*_DESC_CNT`). Record the generator settings (line ends, CubeMX and package versions).
- **Test:** before: a full generation of master into a scratch copy, then `build.sh clean`: the build fails, or `git diff` shows the changes above (confirms). After: the same generation gives no code change except line ends, and the build passes with the same warnings.

### M13 – `build_flash_jlink.sh` prints "flash done" when nothing was written

- **Facts:** the script prints "flash done" always. It does not check the result of `loadfile` and does not compare the flash with the hex file (`Documents_Tools/scripts/build_flash_jlink.sh:10-14`). In link_loss_detection (2026-12-24), one flash of about 39 wrote nothing, and one more probably did the same. Both came a few seconds after another flash. That spec used its own script, which hid the J-Link output. Source: `Done/link_loss_detection/link_loss_detection.md`, OI4.
- **Possible cause (not proved):** `JLinkExe` crashed (segmentation fault) during one flash in interlock_review on 2026-12-25 and wrote nothing. The compare with the hex file found it, and the next flash was correct.
- **Seen again 2026-12-28** (ps_task): directly after a flash, the next J-Link session gave no data in 3 of 3 cases. With a pause of 2 s and a retry it worked. The compare with the hex file found it.
- **Risk:** a test runs on the wrong build, and its result is wrong.
- **Proposed action:** compare the flash with the hex file after each flash, and stop with an error if they differ. Print the J-Link error lines. The flash logs in `Done/parameter_set_names/logs/flash_*.txt` show this comparison (`savebin`, then compare): put the method into the shared script. Check `flash_stlink.sh` in the same way.
- **Test:** before: run the script with a hex file that cannot be written (for example with the J-Link disconnected): it prints "flash done" (confirms). After: an error and a return code that is not 0; a good flash passes 20 of 20 times, also two flashes with no pause.

### M14 – A J-Link session that ends without `exit` leaves the CM4 halted

- **Facts:** when `JLinkExe` only loses its input, it leaves the core halted. `linkloss.py` sends `exit` in all cases. `rtc_rate.py` sends it only at its normal end (`test_scripts/rtc_rate.py:72`), so an error or Ctrl-C before that can halt the CM4. The other scripts were not checked in full.
- **Risk:** the CM4 stops while the CM7 can continue with the outputs on. The fault looks like a firmware fault.
- **Proposed action:** send `exit` in each end path (`atexit`), or use one shared J-Link module for all scripts.
- **Test:** before: stop `rtc_rate.py` with Ctrl-C, then ping the board (confirms if it does not answer). After: the board answers.

### M15 – A Save and command 19 are accepted during an ADC calibration

- **Facts:** `flash_store_request_save()` (`flash_store.c:385`) does not check `ana18b_is_working()` (before 2026-12-30: `adc_cal_is_running()`). A Load does (`flash_store.c:420`). During a chip calibration, the parameters hold trial values of the gain and offset trims (`adc_cal.c:261-497`). Command 19 (`application_commands.c:576`) writes the ADC defaults into the parameters in each state, also during a calibration.
- **Risk:** a Save in this time stores trial trims in a parameter set. After the next Load, the ADC readings, and so the regulated voltage, have an error.
- **Proposed action:** refuse the Save and command 19 while a calibration runs, with the same reply as the Load.
- **Test:** before: start command 10, then send a Save to an empty set: it is accepted (confirms). After: refused; the Save is accepted after the end of the calibration. The user must approve the Save.

### M16 – `ADC:R` refuses channel 0 and accepts channel 8

- **Facts:** the command checks `(channel == 0) || (channel > ADC_CHANNELS)` (`application_commands.c:278`) and gives the number to `read_ADC()`, which counts from 0 (the value check permits 0 to 7). So channel 0 cannot be read, `ADC:R 1` reads the second channel, and channel 8 reads the memory after the 8 channels of the row.
- **Risk:** the operator reads the wrong channel.
- **Proposed action:** the user decides if the command counts from 0 (as the parameters) or from 1 (as the ADC pins V1 to V8). Correct the check, the index and the help text.
- **Test:** `ADC:R` 0 to 9, compared with the `ADC` registers. Before: 0 refused, 8 accepted, the others moved by one (confirms). After: 8 correct channels, the others refused.

### M17 – The stream reading index is wrong after a pause of more than 24.8 hours

- **Facts:** `live_count64()` (`adc_stream.c:117`) finds a wrap of the 32-bit reading counter only when the stream task calls it. The counter wraps after 24.8 h at 48 kHz. If no stream or DESCRIBE runs for longer than one wrap, a wrap can be missed. The comment in the code says that this "only shifts the index of a new stream". The review did not prove that all readers of the index accept the shift.
- **Risk:** small, but the shift can select wrong rows of the store.
- **Proposed action:** call the function at a regular time (for example at the 100 Hz supervision), or let CM7 publish a 64-bit count.
- **Test:** test build with a start value of the counter near 2^32: let it wrap two times with no stream, then start a stream and run `t4_match.py`. Confirms if the index or the rows are wrong. After: they are correct.

### M18 – Old text: comments, `FEATURES.md`, REGRESSION numbers, script notes

- **Facts:**
  - Comments give the old rates 7.5 kHz and 1.875 kHz; the defaults are 48 kHz and 12 kHz (`isr_profile.h:76-100`, `biquad.h:18-199`, `biquad.c:27`, `timebase_config.h:29`, `parameters.c:356`).
  - `FEATURES.md`, "Interlocks", lists gun, spark, resistance, emission and mains interlocks that cannot occur. `interlock_review` removes these bits: check the text after its merge.
  - `FEATURES.md` and the datasheet offer DHCP: see `network_identity` F3.
  - `REGRESSION.md` B1 gives the warnings of an old master (now 2 for CM7 and 41 for CM4). N4 gives about 10 000 reads/s pipelined (measured on 2026-12-24: 73 000–86 000).
  - The README line of `linkloss.py` says "do not run the test dashboard". `[nopoll]` in the step line is sufficient.
- **Risk:** a reader uses a wrong number, or expects a feature that does not exist.
- **Proposed action:** correct each text.
- **Test:** a search for each old number and name. Before: found (confirms). After: 0 found, except in Done and Pending specs.

### M19 – Unused tasks and 14 `.bak` files in git

- **Facts:** no code creates the tasks of `ps.c`, the CM4 `regulator.c` and `logger.c`. Git holds 14 `.bak` files (`git ls-files | grep bak`), for example `CM4/Core/Src/main.c.bak`.
- **Risk:** a reader changes code that does not run. A search gives false results.
- **Proposed action:** delete the `.bak` files. For the tasks, the user decides: `ps.c` belongs to `ps_commands` (PC1), and `logger.c` belongs to `log_dump_source`.
- **Test:** a clean build before and after gives the same hex file (only the `.bak` files deleted).

### M20 – A new worktree cannot build at once

- **Facts:** the two `Release_Combined` folders are not in git, and the datastream submodule is empty in a new worktree. In link_loss_detection, the session copied the folders from the main checkout and replaced the paths, also in `objects.list`.
- **Risk:** lost time in each spec session, and a build that uses files of another checkout if one path stays.
- **Proposed action:** a script `Documents_Tools/scripts/worktree_setup.sh` that sets up the submodule and the two folders, and checks that no path of another checkout stays.
- **Test:** before: `build.sh clean` in a new worktree fails (confirms). After: the script, then `build.sh clean`: the same warnings and the same hex file as in the main checkout.

### M21 – The register description table has no line for `RTC_SET_TIME`

- **Facts:** `ds_sce2_cc_register_descriptions.csv` has no line for the register `RTC_SET_TIME`.
- **Risk:** a reader of the table does not find the register that sets the clock.
- **Proposed action:** add the line. Compare all names of `ds_sce2_cc_registers.h` with the table.
- **Test:** before: the compare shows `RTC_SET_TIME` as missing (confirms). After: no name is missing.

### M22 – With an SD card, the board does not start

- **Facts:** 2026-12-27, the first Lite replacement board (M27), master eb03eca2, an SD card installed for the first time, MCU supply 3.24 V. CM4 stayed in `SD_PowerON()` (`HAL_SD_Init()`): the card answered ACMD41 with OCR 0x00FF8000 (not ready) for up to 65 535 trials, about 37 s. CM7 waits only 10 s for CM4, then calls `Error_Handler()`: a reset loop. One card, one board. The cause of the "not ready" answer is not known.
- **Note, 2026-12-28:** the user reports that this board (the first Lite replacement, M27, MCU UID 002E001F 31305107 30343339) is defective. The defect is possibly the cause of the fault. Do the "before" test again on a good board, before you change the firmware. The wait of up to 37 s for a card that is not ready is in the code for each board.
- **Risk:** a bad or slow SD card stops the full board, also the interlocks and the network.
- **Proposed action:** start the card in the SD logger task, after the scheduler starts, with a time limit. A card fault gives only a warning.
- **Test:** before: the start with this card fails (confirmed). After: the board starts with it, and with no card.

### M23 – A failed `HAL_RTC_Init()` stops the CM4 start

- **Facts:** the same board and day. After the card wait, CM4 stopped in `MX_RTC_Init()` (`rtc.c`) at 39.5 s: `LSERDY` was 1 in bypass mode, but `HAL_RTC_Init()` failed and called `Error_Handler()`. Seen one time. A battery was possibly on VBAT. rtc_enable removed `Error_Handler()` only for a failed LSE.
- **Note, 2026-12-28:** the user reports that this board (the first Lite replacement, M27, MCU UID 002E001F 31305107 30343339) is defective. The defect is possibly the cause of the fault. Do the "before" test again on a good board, before you change the firmware. The call of `Error_Handler()` after a failure is in the code for each board.
- **Risk:** an RTC fault stops the board, although the firmware can run without the RTC.
- **Proposed action:** on a failure, set the RTC failure bits in `RTC_STATUS` and continue. Find the cause on a board with a correct supply.
- **Test:** force the failure in a test build. Before: the board does not start. After: it starts, and `RTC_STATUS` shows the fault.

### M24 – `[A] Machine` stack: the first ON takes 34 words more

- **Facts:** the first STANDBY → ON after a boot calls `supervisor_dc_link_ok()` in the Machine task, which compares floats. From then, each context switch also saves the FPU registers (34 words). Master since 903b73b has this too. Measured on master eb03eca2: 65 → 31 of 96 words free at the first ON; the lowest value of an earlier build was 25 (26 %). Calculated worst case: 22 of 96 words (23 %), below the 25 % limit. N5 and the old `stackrun.py` did not switch to ON, so they did not show it.
- **Repair:** `MACHINE_TASK_STACK_SIZE` 96 → 128 words (user, 2026-12-27). Measured: 97 → 63 of 128 words free at the first ON, lowest value 57 (45 %).
- **Test:** `stackrun.py run T3i`, then `run T3j` (it switches the output ON) from a fresh boot. For M3: `[DS] TCP` also went from 105 to 71 free words in this step, on both builds.

### M25 – All boards have the same USB serial number

- **Facts:** each board shows the USB serial number `235689BC5566`. `Get_SerialNum()` calculates it from the constants `DEVICE_SERIAL0` to `DEVICE_SERIAL2` (`CM4/USB_DEVICE/App/usbd_desc.c:72-74`), not from the unique ID of the MCU. One time, a board was identified incorrectly by this number (December 2026).
- **Risk:** the operator can connect to the wrong board, or a script can flash or test the wrong one. Two boards on one PC have the same name.
- **Until the repair:** identify a board by the unique ID of the MCU (address 0x1FF1E800, 96 bits).
- **Proposed action:** calculate the serial number from the unique ID. **Do not read the ID on CM4 before a test:** each of nine CM4 reads of 0x1FF1E860, in the same memory area, gave a bus fault (M26). Probably CM7 must read the ID and give it to CM4 in the shared memory. The constants are used in the user code section `SerialNum`, so a CubeMX generation keeps the change. The device name on the PC then changes: also correct the default port in `Documents_Tools/scripts/con.py:8`.
- **Test:** read the USB serial number of two boards. Before: the same. After: different, and the same on each board after a restart.

### M26 – Crash records: all 23 have an explanation, but a record does not show its build

- **Question of the user (2026-12-28):** where do the crash records of the boards come from? The lists are from the `tcp_control_panel` logs `p3a_board.txt` (the original Portenta H7, 19 records, read on 2026-12-27) and `p1_board.txt` (the board without the ANA board, 4 records, read on 2026-12-26).
- **Result:** 18 records come from tests, and 5 come from one real fault, which is repaired. No record is without an explanation.

| Board, records | Cause | Proof |
|---|---|---|
| Original H7: #1, #4, #5, #7, #8 | **Real fault, repaired.** A system command notified the Machine task, which did not exist: `ASSERT tasks.c:7845`, task `[DS] TCP` (failure_hooks F-A and F-H). Repaired by machine_task (`93786fa`, 2026-12-17). | The assert is `configASSERT(xTaskToNotify)`. The up times agree with the logs of failure_hooks and regulation_store. |
| Original H7: #2, #3, #6 | Test command `FAULT:TEST HARDFAULT` | The address 0x60000000 is `FAULT_TEST_BAD_ADDR`. The up times agree with the failure_hooks logs. |
| Original H7: #9 | Test command `FAULT:TEST ASSERT` | `main.c:771` is this command in `93786fa`. |
| Original H7: #10 | Test command `FAULT:TEST HARDFAULT7` | CM7, address 0x60000000; also in the regulation_store logs of 2026-12-22. |
| Original H7: #11 to #19 | Test command `VBAT:MEAS` of an rtc_enable test build that was never committed (2026-12-23). It read 0x1FF1E860 (`VREFINT_CAL`) on CM4. | The record of that session shows the calls, with no reply from the board. The order agrees: two calls over USB, one over TCP, then USB; the program address changes after a new build. |
| Board without the ANA board: #1 to #4 | Test commands `FAULT:TEST ASSERT` and `HARDFAULT7` of rtc_timestamps | `main.c:778` and `:782` are this command in `97f3150` and `a42a21d`. #3 and #4 have the time of the test run of 2026-12-24 07:59 UTC. |

- **Not in this result:** the original Portenta H7 disappeared on 2026-12-27 at 15:21, in the step T3b of `stackrun.py`. The user changed the board at about that time. Its crash log was not read after that (M27).
- **Finding:** a CM4 read of 0x1FF1E860 gave a bus fault in 9 of 9 calls. The code on master has no such read. The unique ID is in the same memory area (M25).
- **Risk:** a record does not show which build made it, or if a test command made it. The investigation needed old logs and session records.
- **Action (approved by the user on 2026-12-28, as a later small task):** store the identity of the build and a flag for `FAULT:TEST` in the two reserved words of the record (`crash_record.h`). The size does not change. Increase the record version, so that old records show "build not known". `FW:CRASH` shows both.
- **Test:** before: `FW:CRASH` shows no build (confirmed). After: `FAULT:TEST ASSERT` on two test builds gives records with two different builds and the test flag; an old record still reads correctly.

### M27 – Two Portenta boards failed: find the cause and repair them

- **Facts:** two boards worked with the ANA board and the power stage, one after the other. Both failed and were removed. A third board, a Portenta H7 Lite, is in use now.

| Board | Fault | State |
|---|---|---|
| Original Portenta H7 (UID not recorded) | The RTC has no clock: nothing drives PC14 (rtc_enable F2). `RTC_STATUS` 0xA. All other functions worked. | It has the panel build `1b04775d`, not master. Its crash log was not read after 2026-12-27 15:19 (19 records before). |
| First Lite replacement (UID 002E001F 31305107 30343339) | The user reports a 2 V fault on the power (2026-12-28); not measured by a session. Before this, it did not start with an SD card (M22) and stopped in the RTC start (M23). | Not in use. |

- **Risk:** the cause is not known. If it is in the breakout board, the supply or the wiring, it can also damage the board in use.
- **Proposed action, original H7:** connect it without the power stage. Read the UID and the crash log before the first flash, then write master. 19 records mean that the panel build made no crash. For the clock, examine the oscillator Y1 and its path to PC14.
- **Proposed action, Lite replacement:** do not connect the ANA board or the power stage. Measure each supply of the board, first with no load, and compare the values with a good board. Then repeat M22 and M23 on a good board.
- **Test:** original H7: `RTC_STATUS` is 0xA before the repair and good after it. Lite replacement: each supply has the same value as on a good board, and the board starts with and without an SD card.

### M28 – The default ADC range does not agree with the wiring, and one Reset accepts it

- **Found:** 2026-12-29 (interlock_review, section 7.13), on a board with the ANA board and no stored parameter set.
- **Facts:** the default range code is 3 (single ended, ±10 V). The inputs have differential wiring and need code 9. With the default, and the output off, V_PS read −1.05 V (correct: 0 V) and the DC link 4.9 V (correct: 5.95 V). The interlock "Default parameters" (bit 25) trips at the boot, but one Reset accepts the defaults.
- **Risk:** after this Reset, the state ON is possible with wrong measurements. V_PS reads about 1 V too low, so the output can be too high, and the over-voltage limit trips too late.
- **Proposed action:** (a) make code 9 the default for the inputs with differential wiring; and (b) let the user decide if a Reset can accept default parameters. The PS task can also refuse ON when V_PS is not near 0 V with the output off (see `ps_task`).
- **Test:** a board with no stored set and the ANA board, output off: V_PS and the DC link are wrong before the change, and correct after it. Do not test this in ON.

**M29 to M34 are the open tests of `ps_task`.** The user closed that spec on 2026-12-29 and moved its open tests to this list. When one of these tests runs, the orchestrator opens `ps_task` again and records the result there (user, 2026-12-29). Use a board with the ANA board, and get the user's yes for each ON.

### M29 – A short or an overload of the output does not stop the converter (safety, high)

**CAUTION: do not short or overload the output before this protection works. The power stage can be damaged.**

- **Found:** 2026-12-29 (ps_task F22, `logs/output_short_20261229.txt`).
- **Facts:** the user shorted the output in ON at 0.5 V, for 2.3 s and 25 s. The short had some resistance, so V_PS stayed between 0.483 and 0.513 V. No interlock and no warning came. The output voltage was correct, so the voltage checks and the lost-signal check cannot see this fault.
- **Cause:** no current sensor is connected. `I_PS_ADC_CH` points to the DC link channel, so `I_PS_MEAS` shows no current.
- **Risk:** the current limit of the DC link supply does not protect the output. At a duty of 9 %, 1 A at the input can be about 10 A at the output. The DC link capacitors can give more for a short time.
- **Proposed action:** connect a current sensor, set `I_PS_ADC_CH` to its channel and set the limit `I_PS_INTERLOCK_VAL`. For a quick stop, use the hardware fault input (PP3 of [power_stage_protection](../power_stage_protection/power_stage_protection.md)).
- **Test:** before: confirmed, see the facts. After: first a live limit below the normal load current must stop the output. Then a load above the limit, with a current that the power stage permits. Record the time.

### M30 – ADC readings that stop in ON have no safe board test

- **Facts:** the test build of ps_task has a time limit that switches the output off, but this limit runs in the ADC interrupt. If the readings stop, it stops too. The last board result is the loss of the ANA power in ON, of 2026-12-27.
- **Risk (medium):** the interlock "ADC readings stopped" is not tested with the PS task.
- **Proposed action:** a time limit in the test build that uses a different timer. Test this limit alone first.
- **Test:** stop the readings in ON at 1.0 V: the interlock stops the output before the time limit.

### M31 – ADC interrupt time with `REGULATION_FREQ_DIVIDER` = 1

- **Facts:** with the divider 2, the worst case is 1446 cycles (limit 1500, final build `43a8627e`). With 1, the regulation runs in each interrupt, so no interrupt is free for the moved work.
- **Risk (medium):** the interrupt can be too long, and a sample can be lost. Do not use 1 before this test.
- **Test:** `a4_short.py` with the divider 1. It needs a Save and a restart: ask the user first. Pass: at most 1500 cycles and no lost sample. If it fails, refuse the value 1.

### M32 – V_PS signal shorted to 0 V, or stuck at one value

- **Facts:** calculated with the real code: after a short to 0 V, the output stops in 1.3 to 2.4 ms. A value that is stuck near the setpoint is not found (ps_task R12).
- **Risk (low):** for the check, a short is the same case as an open wire, which passed on a board.
- **Test:** put 1 to 10 kΩ in series in the V_PS plus wire. Short only the measurement input, never the power output (M29). Pass: interlock 26 in some ms.

### M33 – Over-voltage below the negative limit

- **Facts:** calculated only: the limit check trips below −6 V. This buck stage cannot make this voltage in normal operation.
- **Risk (low).**
- **Test:** needs a bipolar supply at the measurement input, with the output off.

### M34 – Two wire tests with the final build of ps_task

- **Facts:** V_PS wire open at 1.0 V (T4) and DC link wire open at 1.0 V (T7) passed with an earlier build: off after 7.4 ms and 2.9 ms. With the final build, V_PS open at 1.7 V (T5) and the Reset with the wire open (T14) passed.
- **Risk (low).**
- **Test:** repeat T4 and T7 with the build on master. Pass: interlock 26 before the time limit.

### M35 – A name question from the network restarts CM4

- **Facts (tested on a board without the ANA board, output off, `test_scripts/name_test.py`):** a computer that asks for the board by its name (LLMNR, UDP 5355, for example `ping SCE2-CC`) restarted CM4. The IP-task had a stack of 224 words. `DNS_ParseDNSReply()` needed 416 bytes for its variables, because it copies the settings of the network end-point, and more than half of them are for IPv6.
- **Risk before (high):** one computer on the network could switch the output off, also by accident. The overflow also damaged other memory: one restart was an assert in `queue.c`.
- **Correction (user, 2026-12-29: the board name must work, and the library code must not change):** `ipconfigUSE_IPv6` is 0, and the stack has 288 words. Both are in `FreeRTOSIPConfig.h`. The board never had an IPv6 address.
- **Result:**

| Test | Before | Version 0.3 |
|---|---|---|
| Questions for `SCE2-CC` | restart after 2 answers (0.2), after 17 (older firmware) | 1001 of 1001 answers, no restart; 34 % of the stack free |
| Questions for a different name | no restart; 21 % free | 47 % free |
| 1001 name answers of other computers | restart | no restart; 30 % free |

- **Other tests of 0.3 (same board):** N1 to N5 and P2 pass. N5 (30 minutes): 0 errors, 1 of 359 585 pings lost, minimum free heap 122 152 bytes, no network buffer failure.
- **Open:** the board with the ANA board still has 0.2. Install 0.3 there before somebody uses the board name.
- **Records:** `logs/M35_*.txt`. New regression step N9.

### M36 – Two tasks can claim the `[A] ADC Cal` task at the same time

- **Facts (from the code of version 0.31, not tested):** `adc_cal_start()` (`adc_cal.c:720`) tests `m_running` and then sets it, with no lock. `adc_cal_request_setup()` (`adc_cal.c:735`) does the same in a critical section.
- **How it can occur:** the USB console (priority 1) sends command 10 or 11. Between the test and the set, the ANA board task (priority 2) sends an ADC setup after a power loss of the board. The setup ends and sets `m_running` to false. The calibration that follows then runs with `m_running` = false.
- **Risk (very improbable, but the effect touches safety):** the Machine, the PS task and the Load use `adc_cal_is_running()`. With a false value they permit ON while the ADC inputs are on the calibration source, so the feedback is not the output voltage.
- **Repair (task_messages, S6, 2026-12-30):** the calibration and the ANA board are one task (`[A] ANA18b`), and only the Machine gives it work, so there is only one claim. Tested (`tasks_test.py loss`): a simulated power loss during a calibration. The setup waits until the calibration ends, and `ana18b_is_working()` stays true. Not tested: a real power cut of the ANA board.
- **Open test:** power stage off. Send command 10 and switch the ANA board power off and on during the calibration. The calibration ends (or fails with `ADC_CAL_STATUS` 6), then one ADC setup comes, and the ANA board interlock stays until the Reset.

### M37 – The size check of the shared memory accepts a 64-bit field

- **Facts:** `shared_data.h` permits only 32-bit fields, because a 64-bit access is two transfers, and the other core can then read a half-written value. The check at the end of the file is `sizeof(shared_data_t) % 4 == 0`. Its comment says that it finds a field that is not 32 bits. A `uint64_t` or a `double` also has a size that 4 divides, so the check accepts it.
- **Test before (2027-01-01, compiler only):** a structure with two `uint32_t` and one `uint64_t` passes the size check. With `_Alignof(...) == 4u`, the compiler refuses it. The present `shared_data_t` passes the new check on both cores, and its size is 500 bytes on each.
- **Risk now:** none. All present fields have 32 bits. The gap has an effect only if a later change adds a 64-bit field.
- **Proposed action:** add `_Static_assert(_Alignof(shared_data_t) == 4u, ...)` next to the size check, and correct the comment. Two fields of 8 or 16 bits can still pass both checks, so the rule in the header stays necessary.
- **Test after:** add a `uint64_t` field to `shared_data_t` in a scratch copy: both cores refuse to compile. Without it, a clean build gives an image with the same code as before.

### M38 – `feedback_filter_test` compares with values for the old ADC rate, and fails

- **Facts:** `Documents_Tools/feedback_filter_test/build.sh` ends with "OVERALL: FAIL" on master `ee48636`. The families A1, A6, A7 and A9 compare with fixed numbers of the ADR for an ADC rate of 15 kHz (a resonance of 12.7 kHz comes to 2300 Hz and then to 425 Hz). The ADC rate is 48 kHz now, and the same resonance comes to 12.7 kHz and then to 700 Hz. Log: `build_and_checks/logs/s0_checks.txt`.
- **Risk:** the test cannot find a real fault of the feedback filter (`biquad.c`), because it always fails. `check_all.sh` does not run it.
- **Proposed action:** calculate the reference values again for 48 kHz and check them against the ADR, or set the fixed numbers for the 15 kHz case only. Then add the test to the slow checks of `check_all.sh`.
- **Test:** `build.sh` returns 0 and "OVERALL: PASS". One wrong coefficient in `biquad.c` makes it fail.
