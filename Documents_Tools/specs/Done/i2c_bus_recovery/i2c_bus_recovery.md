# Spec: ANA board I2C bus recovery and error reports

**Status:** Done 2026-12-27, merged 2026-12-06 (draft 2026-12-03, active 2026-12-06). R8 passed on 2026-12-27. Branch `i2c/bus-recovery`. Open items in section 6.5.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it.

## 1. Problem

Found in the M5 rig checks (memory_layout.md, M5).

### 1.1 What happened

- **ADC calibration failed** on every build (M5, M4 and the M1 sources, which passed earlier on the same day):
  - command 10 gave `ADC_CAL_STATUS` 3 (DONE_LIMITS), with all offset trims (parameters 96–103) at −128;
  - command 11 refused its result, and the firmware offsets stayed at 0.
- **`ANA_TEMPERATURE` (register 29) read `nan`.**
- **The I2C1 bus was stuck.** Read over SWD:
  - GPIOB IDR 0xC058: SCL (PB6) high, SDA (PB7) low;
  - I2C1 ISR 0x1: the peripheral was idle, but it could not start a transfer.
- **An MCU reset did not clear it.** Many builds were flashed with `-rst`, and the bus stayed stuck.
- **A full power cycle cleared it.** After the power cycle:
  - `ANA_TEMPERATURE` read 43.1 °C;
  - command 10 gave status 2 (DONE), with offset trims of 1 and 2;
  - command 11 gave status 2, with firmware offsets of −69 to +33 µV and gains of 0.99994 to 1.000002.

### 1.2 Cause

- A slave on the ANA board (the TCA9555 expander or the TMP117) holds SDA low. This is the usual result of a reset in the middle of a read: the slave waits for more clock pulses to send the rest of its byte.
- The slaves get their power from the board, not from the MCU, so an MCU reset does not reset them.
- On that day, the board was flashed and reset many times while the ANA Board task polled the bus every 100 ms. So a reset during a transfer was likely.
- The firmware has no bus recovery. `MX_I2C1_Init()` (CM4 `main.c`) starts the peripheral on a stuck bus, and every transfer then fails after `ANA_I2C_TIMEOUT_MS` (10 ms).

### 1.3 Effects

- **The failure is silent.** `ana_board.c` only keeps an `expander_ok` flag inside the task. No register, warning bit or log line shows that the expander or the TMP117 does not answer. The only sign is `ANA_TEMPERATURE` = `nan`.
- **The calibration measures the wrong input.** `adc_cal.c` writes `ANA_GPIO_OUTPUTS` and assumes that the ANA Board task applies it within 100 ms. It does not check that the write reached the expander. With a stuck bus, the "GND" step measures the 2.5 V source, the trims run to their limit, and the result is DONE_LIMITS instead of a clear "I2C failed".
- **The AD7606C reset at boot is lost.** `ana_board_init()` pulses `ANA_GPIO_ADC_RST` through the expander before CM4 releases CM7. With a stuck bus, the ADC does not get its full reset, and nothing reports this.
- **All other expander outputs are frozen** at their last state (range relays, calibration switches, and other ANA board controls).

### 1.4 New finding F-new (2026-12-06): ANA board power loss

- The ANA board lost power or contact (a bad connector) while the MCU ran. Measured over SWD:
  - I2C1 idle (ISR 0x1, BUSY 0), SCL and SDA both high, `hi2c1.ErrorCode` 0x4 (AF, NACK);
  - `ANA_TEMPERATURE` nan, `ADC_CONFIG_STATUS` 3 (ID_MISMATCH, `ADC_ID` 0);
  - ADC BUSY (PK1) low all the time, ADC store `live_count` 0.
- Nothing reported the failure.
- When the contact came back, the I2C recovered by itself (the task tries again). But CM7 does not program the AD7606C again after a board power loss. The chip runs at its power-on defaults until a configure request comes.
- This is a NACK case, not a stuck SDA (section 1.1). It is the same case as the T2 check "cable removed".

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | At boot, before the first ANA board transfer, CM4 finds a stuck bus (SDA or SCL low with no transfer) and recovers it: up to 9 SCL pulses until SDA is high, then a STOP. |
| R2 | When a transfer fails at run time, the ANA Board task does the same recovery before it tries again. The recovery has a rate limit (decision IB2), so a missing board does not keep the bus busy. |
| R3 | The ANA board I2C state is visible: a latched `WARNINGS` bit when the expander or the TMP117 does not answer (only the operator Reset clears it; user decision 2026-12-07), and counters for failed transfers and recoveries (decision IB1 says where). |
| R4 | The ADC calibration checks that its input switch reached the expander before it measures. If it did not, the calibration stops with a new status (for example 6, FAILED_I2C) and leaves the trims and offsets unchanged. |
| R5 | If the AD7606C reset pulse in `ana_board_init()` fails, CM4 tries the recovery and the pulse again before it releases CM7. If it still fails, CM4 sets the warning of R3 and continues the boot. |
| R6 | The recovery uses only the I2C1 pins (PB6, PB7) as open-drain GPIO for the pulses, then returns them to I2C1 and re-initialises the peripheral. It does not change the I2C timing or other users of I2C1. |
| R7 | Short comments on the new and changed blocks (house rule). |
| R8 | (F-new) CM4 finds an ANA board power loss: the expander answers again, but its direction register is back at the power-on value 0xFFFF. CM4 then configures the expander, pulses ADC_RST, and asks CM7 to program the AD7606C again. The configure request is sent only in the machine states OFF and INTERLOCK (user decision 2026-12-06). Until then, `ANA_I2C_STATUS` is 4 (ADC setup pending) and the warning of R3 stays set. |

## 3. Design

### 3.1 Bus recovery function

`ana_i2c_recover()` in `ana_board.c` (or a small `i2c_recovery.c` if decision IB1 adds other buses):

1. `HAL_I2C_DeInit(&hi2c1)`.
2. Set PB6 and PB7 as open-drain outputs, both released (high).
3. If SDA is high and SCL is high, go to step 6.
4. Send up to 9 SCL pulses at about 100 kHz (5 µs low, 5 µs high). Stop when SDA reads high.
5. Send a STOP: SDA low, SCL high, then SDA high.
6. Return PB6 and PB7 to the I2C1 alternate function, then call `MX_I2C1_Init()`.
7. Return true if SDA and SCL are both high, else false.

- **SCL held low** (a slave stretches the clock without end) cannot be fixed by the master. The function returns false, and the warning of R3 stays set.
- **Timing:** the delay loop uses the CM4 cycle counter (`DWT->CYCCNT`) or a short busy loop, because the function also runs before the scheduler starts.

**As built (2026-12-06):**
- The function is `ana_i2c_recover()` in `ana_board.c`. No other bus needs it, so there is no `i2c_recovery.c`.
- Steps 1 and 6 do not call `HAL_I2C_DeInit()` or `MX_I2C1_Init()`. Those call the MSP init, which puts an `RCC_PeriphCLKInitTypeDef` on the stack. The ANA Board task has only 29 words free. Instead:
  - step 1 clears PE, and the pins go to GPIO mode with direct `MODER` writes;
  - step 6 sets the pins back to AF4, resets I2C1 with `RCC APB1LRSTR`, and calls `HAL_I2C_Init()` with the handle in the READY state (no MSP init). The analog filter on and digital filter 0 are the reset values, the same as `MX_I2C1_Init()`.
- The delay uses `DWT->CYCCNT` as a difference. It does not clear the counter (`flash_store.c` also uses it).
- `ANA_I2C_RECOVERIES` counts the calls that found a line low (pulses sent, or SCL held low). A call on a free bus (a NACK case) is not counted.
- The PMIC (address 0x08, `initPMIC()`) is also on I2C1. So the boot call is before `initPMIC()`, not only before `ana_board_init()`.

### 3.2 Where it runs

| Place | When |
|---|---|
| CM4 `main.c`, after `MX_I2C1_Init()` and before `ana_board_init()` | always, at boot |
| `ana_board_init()` | if the AD7606C reset pulse fails: recover, then pulse again (R5) |
| ANA Board task | after a failed transfer, at most once per rate-limit period (R2, decision IB2) |

**Run-time rules (as built):**
- While the I2C is not OK, the task uses the bus only once a second (IB2). The first retry is at the next poll (100 ms), then once a second.
- A failed TMP117 alone (both lines high) does not make the retries rate-limited: it is read once a second only, and the expander must follow `ANA_GPIO_OUTPUTS` at once.
- After a failure, the task reads the TCA9555 direction registers before it configures the expander again. The power-on value 0xFFFF means a board power loss (R8). Then the task pulses ADC_RST (2 ticks) and marks the AD7606C setup as pending.
- The configure request needs a 208-byte `ad7606c_settings_t` on the stack. The ANA Board task does not have this space, so it asks the ADC calibration task (`adc_cal_request_setup()`, message `adc_cal_message_ADC_SETUP`). That task refuses while a calibration runs; the ANA Board task then tries again at the next poll.
- The ANA Board task state is in a static struct, not on the stack. Its stack frame stays at 24 bytes, as on master (`ana_board.su`).

### 3.3 Reports

- **New status register or fields** (decision IB1): `ANA_I2C_STATUS` (0 OK, 1 expander does not answer, 2 TMP117 does not answer, 3 bus stuck, 4 ADC setup pending (R8)), `ANA_I2C_ERRORS` (failed transfers since boot) and `ANA_I2C_RECOVERIES` (recoveries since boot).
- **Warning bit:** `ANA_I2C_WARNING_BIT` in `WARNINGS` (the next free bit after `PARAMS_STORE_FAULT_WARNING_BIT`), set when `ANA_I2C_STATUS` is not 0. It latches: the firmware never clears it. Only the operator Reset clears it, and the task sets it again if the fault is still there (user decision 2026-12-07). `ANA_I2C_STATUS` shows the present state.
- **Applied outputs:** the task publishes the output word that the expander has accepted (`ANA_GPIO_APPLIED`; 0xFFFFFFFF while the expander does not answer). The calibration waits for this value to equal its request, with a timeout of 500 ms (R4).
- **Register indices (as built):** read-only, after `PARAMS_SETS_VALID`: `ANA_I2C_STATUS` 65, `ANA_I2C_ERRORS` 66, `ANA_I2C_RECOVERIES` 67, `ANA_GPIO_APPLIED` 68. `DS_REGISTERS_READ_ONLY_COUNT` 65 → 69. The read/write registers move up by 4.
- **DSHub profile:** new registers go through `Documents_Tools/dshub/sce2_profile.rs`, then the profile is generated again.

## 4. Decisions for the user

| ID | Question | Recommendation |
|---|---|---|
| IB1 | Where do the I2C status and counters go: new registers (`ANA_I2C_STATUS`, `ANA_I2C_ERRORS`, `ANA_I2C_RECOVERIES`, `ANA_GPIO_APPLIED`), or only a `WARNINGS` bit and a console command? | New registers plus the warning bit, so DSHub shows the state. |
| IB2 | Run-time recovery rate limit: once per failed transfer, or at most once per second? | At most once per second. A missing ANA board then costs 10 ms of bus time per second, not per 100 ms poll. |

**Decisions (user, 2026-12-06):**
- **IB1:** new registers plus the warning bit (the recommendation).
- **IB2:** at most once per second (the recommendation).
- **F-new:** added as requirement R8.
- **Warnings latch (2026-12-07):** no warning or interlock is reset by the firmware itself. The user or the operator is the only source of a reset. The I2C warning bit is set only; build v3 cleared it when the status went back to 0, build v4 does not.
- **R8 machine states:** the automatic AD7606C configure request is sent only in OFF or INTERLOCK. In other states it waits, because CM7 stops the voltage loop during a configure.

## 5. Targets

- [x] **T0 – Decisions IB1 and IB2 recorded.** 2026-12-06. Also F-new as R8 (section 4).
- [x] **T1 – Recovery at boot:** 2026-12-06, build v2. Results in section 6.
  - `ana_i2c_recover()` (section 3.1), called in CM4 `main.c` before `ana_board_init()`; the retry of the AD7606C reset pulse (R5).
  - *Accept:*
    - a stuck bus, made on purpose (reset the MCU with SWD during a TMP117 read, or hold SDA low with a test build), is released at the next boot without a power cycle: `ANA_TEMPERATURE` is a number, and calibration passes;
    - a normal boot is not slower by more than 1 ms.
- [x] **T2 – Recovery at run time and reports:** 2026-12-06, builds v2 and v3. Results in section 6.
  - the task recovery with the rate limit; the status, counters, warning bit and applied outputs of section 3.3; the DSHub profile generated again.
  - *Accept:*
    - with SDA held low for 5 s at run time: the warning bit and `ANA_I2C_STATUS` 3 are set, the recovery count rises by at most 1 per second, CM4 keeps running, and the status clears within 2 s after SDA is released. The warning bit stays set until the operator Reset (changed 2026-12-07, warnings latch);
    - with the ANA board cable removed: status 1, no CM4 halt, and the ANA Board task stack high-water mark does not fall (see [machine_task.md](../machine_task/machine_task.md) section 1.1).
- [x] **T3 – Calibration checks the switch:** 2026-12-06, build v3. Results in section 6.
  - the calibration waits for the applied outputs (R4), and the new FAILED_I2C status.
  - *Accept:*
    - with a stuck bus, command 10 ends with FAILED_I2C within 1 s, and the trims stay as they were;
    - with a good bus, commands 10 and 11 give status 2, as in section 1.1.

## 6. Test results (2026-12-06)

Rig: the ANA board and the AD7606C fitted, ST-LINK V3. Before: master 8fc9dcf. After: branch `i2c/bus-recovery`. Build v2 for the stuck-SDA tests (boot, run time, SDA on GND). Build v3 (v2 plus the expander read once a second and the delay loop limit, section 6.4) for the unplug and calibration tests. Machine state OFF in all tests. Logs are in `logs/`.

### 6.1 Test tools

| Script | What it does |
|---|---|
| `stuck.sh` | Makes a real slave-held SDA. It halts CM4, then bit-bangs over SWD (openocd) a read of the TCA9555 config register and stops in the data byte. The expander then holds SDA low with SCL high. Then: `reset`, `run` (run-time test) or `none`. |
| `bootstuck.sh` | `stuck.sh none`, then an NRST reset with CM4 halted at the reset vector. It reads SCL/SDA there, then lets CM4 boot. |
| `swdregs.sh` | Reads IDR and the I2C and ADC registers over SWD (fast, no console). |
| `monitor.sh`, `regs.sh`, `caltest.sh` | Console reads of the same registers; `caltest.sh` runs command 10 or 11 and follows `ADC_CAL_STATUS`. |
| `flash.sh`, `con.py` | Flash a combined CM4 hex; console helper. |

- The TMP117 cannot hold the bus in this test: it has an SMBus timeout and releases SDA after about 30 ms of SCL low. SWD writes are slower than that. The TCA9555 has no timeout.
- `STM32_Programmer_CLI -w32` reads each write back and stops at a mismatch, so BSRR writes do not work with it. `stuck.sh` uses openocd.

### 6.2 Results

| Test | Before (master) | After (v2 / v3) |
|---|---|---|
| Stuck SDA at boot | `stuck.sh reset`: the bus was free after boot, and nothing showed the fault. The reset alone does not free the bus: with CM4 held at the reset vector after an NRST reset, SDA stays low (measured with the hardware reset, which does not depend on the firmware). So the master boot frees it later; the probable cause is the clocks of its first I2C transfers (PMIC, expander) that lose arbitration. Which transfers failed was not measured. Nothing reports the fault. | `bootstuck.sh`: SDA low at the reset vector (IDR 0x50) and at the call of `ana_i2c_recover()`. After the boot: `ANA_I2C_RECOVERIES` 1, `ANA_I2C_ERRORS` 0 (the PMIC and expander transfers all passed), status 0, 27.1 °C. **Pass.** |
| Stuck SDA at run time (`stuck.sh run`) | SDA low for about 5 s, `ANA_TEMPERATURE` nan, `WARNINGS` 0. | Cleared at once: errors +1, recoveries +1, status 0 at the first sample. **Pass.** |
| SDA on GND (user), run time | SDA low, temperature nan, `WARNINGS` 0. | Held for about 12 s: `WARNINGS` bit 8 (256), status 3, applied outputs 0xFFFFFFFF; recoveries 3 → 13 in about 10 s (1 per second); errors stay at 2 (no transfers while stuck). CM4 runs. Clears within 0.4 s after the release. **Pass.** |
| ANA board unplugged and connected again (user) | `WARNINGS` 0 and `ADC_CONFIG_STATUS` 1 during the loss. `ADC_CONFIG_COUNT` stays 7 after the return: the chip is not programmed again. | Status 1, warning bit 8, applied 0xFFFFFFFF, about 2 failed transfers per second, no recoveries (lines high). On the return: `ADC_CONFIG_COUNT` 1 → 2 (R8: ADC_RST pulse and configure), `ADC_CONFIG_STATUS` 1, `ADC_ID` 50, status 0. **Pass.** |
| Command 10 with SDA on GND (user) | Status 3 (DONE_LIMITS), all eight offset trims −128. | Status 6 (FAILED_I2C) less than 0.5 s after the command; trims unchanged (1 1 1 1 2 1 2 2). **Pass.** |
| Commands 10 and 11, good bus | — | Both status 2 (DONE). Trims after command 10: 0 1 0 0 1 1 1 1. **Pass.** |
| Warning latch (build v4, 2026-12-07, `stuck.sh run`) | — | After the recovery: status 0, `WARNINGS` 256 stays set. **Pass.** The Reset (`SYS:COM 5`) could not be checked: it halts CM4 (see section 6.5). |
| ANA Board task stack | Frame 24 bytes (`ana_board.su`). 54 words free after boot and a calibration. | Frame 24 bytes. 52 words free after boot; 50 after the fault tests. |
| Boot time | — | Calculated: about 10 µs on a free bus, about 0.12 ms on a stuck bus (9 pulses of 10 µs and a STOP). Below 1 ms. |

### 6.3 Regression checks (2026-12-07, build v4 = commit 6f59f4f)

| # | Result |
|---|---|
| A2 | Commands 10 and 11 both DONE (section 6.2, build v3; v4 changes only the warning bit). **Pass.** |
| B2 | `ping -c 100 10.1.22.208` after the last board reset: 100 of 100, average 0.48 ms (`logs/regression_b2_ping.log`). **Pass.** |
| P2 | `ds_p2.py`: NaN, infinity and an out-of-range value are refused with status −10; the stored values do not change; a good value is accepted; writes to the read-only registers 31, 65 (`ANA_I2C_STATUS`) and 68 (`ANA_GPIO_APPLIED`) give −5, and their values do not change (`logs/regression_p2_ds.log`). **Pass.** |

- `Done/parameter_sets_qspi/ds.py` writes to register 79 by number. On this branch, 79 is `DAC_SETPOINT[1]`, not `V_PS_INTERLOCK_VAL` (now 83). Do not run the old script on this branch: it writes 6.0 to a DAC setpoint. `ds_p2.py` is the copy with index 83. Other tools that use register numbers (not names) must also change.

### 6.4 Gap found by the tests

- Build v2 missed a board loss: the expander gets a write only when the outputs change, so only the TMP117 failed (status 2), and R8 did not run (`logs/v2_unplug_gap_expander_not_polled.log`).
- Build v3 reads the expander direction registers once a second, with the temperature. A failed read, or a value other than 0x0000, starts the restore path, which finds the power loss. The same test then passed.
- During the debug tests, the firmware hung once after openocd disconnected in the middle of the boot. A probable cause is the DWT delay loop when TRCENA is cleared. The delay now also has a loop-count limit.

### 6.5 Open items

- **The operator Reset halts CM4 (found 2026-12-07, also on master).** `SYS:COM 5` sends a notify to the machine task, but `xCreatedMachineTask` is NULL (the task is not created). `configASSERT` in `xTaskGenericNotify` stops CM4 with the interrupts off. This is fault A of the draft spec [machine_task.md](../machine_task/machine_task.md). Until it is fixed, a latched warning (also the I2C bit of this spec) clears only at a reboot.

- R8 in a running state (status 4: the configure waits for OFF or INTERLOCK) is checked by code review only. The test needs the supply to run. **Tested 2026-12-27, pass, with a changed behaviour:** since interlock_review, a board power loss in ON gives INTERLOCK, so the configure runs at once and does not wait for OFF ([interlock_review](../../Pending/interlock_review/interlock_review.md) section 7.12, T3).
- The ANA Board task stack: 23 % free at REGRESSION N5 on master (machine_task.md section 1.1). This spec does not make the frame larger, but it does not fix the margin. A larger `ANA_BOARD_TASK_STACK_SIZE` (+32 words) is proposed to the orchestrator (`application_config.h` was held by another session). Done after the merge (2026-12-07): `ANA_BOARD_TASK_STACK_SIZE` is now 160 words.
- A run-time FAILED_I2C at step 2 or 3 of command 10 restores the trims, but `ADC_OFFSET` / `ADC_GAIN` stay at 0 / 1 (as for the other failures before this spec). Step 1 fails before anything changes.

**machine_task MB1 (2026-12-17):** pass. The I2C warning (bit 8) stays set after the fault clears, CM4 continues, and only the operator Reset clears it ([machine_task](../machine_task/machine_task.md), 6.1).
