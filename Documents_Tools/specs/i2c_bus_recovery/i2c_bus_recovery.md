# Spec: ANA board I2C bus recovery and error reports

**Status:** draft 2026-12-03. Do this after [memory_layout.md](../Done/memory_layout/memory_layout.md) is finished. Decisions IB1 and IB2 (section 4) are open. No target has started.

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

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | At boot, before the first ANA board transfer, CM4 finds a stuck bus (SDA or SCL low with no transfer) and recovers it: up to 9 SCL pulses until SDA is high, then a STOP. |
| R2 | When a transfer fails at run time, the ANA Board task does the same recovery before it tries again. The recovery has a rate limit (decision IB2), so a missing board does not keep the bus busy. |
| R3 | The ANA board I2C state is visible: a `WARNINGS` bit while the expander or the TMP117 does not answer, and counters for failed transfers and recoveries (decision IB1 says where). |
| R4 | The ADC calibration checks that its input switch reached the expander before it measures. If it did not, the calibration stops with a new status (for example 6, FAILED_I2C) and leaves the trims and offsets unchanged. |
| R5 | If the AD7606C reset pulse in `ana_board_init()` fails, CM4 tries the recovery and the pulse again before it releases CM7. If it still fails, CM4 sets the warning of R3 and continues the boot. |
| R6 | The recovery uses only the I2C1 pins (PB6, PB7) as open-drain GPIO for the pulses, then returns them to I2C1 and re-initialises the peripheral. It does not change the I2C timing or other users of I2C1. |
| R7 | Short comments on the new and changed blocks (house rule). |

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

### 3.2 Where it runs

| Place | When |
|---|---|
| CM4 `main.c`, after `MX_I2C1_Init()` and before `ana_board_init()` | always, at boot |
| `ana_board_init()` | if the AD7606C reset pulse fails: recover, then pulse again (R5) |
| ANA Board task | after a failed transfer, at most once per rate-limit period (R2, decision IB2) |

### 3.3 Reports

- **New status register or fields** (decision IB1): `ANA_I2C_STATUS` (0 OK, 1 expander does not answer, 2 TMP117 does not answer, 3 bus stuck), `ANA_I2C_ERRORS` (failed transfers since boot) and `ANA_I2C_RECOVERIES` (recoveries since boot).
- **Warning bit:** `ANA_I2C_WARNING_BIT` in `WARNINGS` (the next free bit after `PARAMS_STORE_FAULT_WARNING_BIT`), set while `ANA_I2C_STATUS` is not 0.
- **Applied outputs:** the task publishes the output word that the expander has accepted (`ANA_GPIO_APPLIED`, or a sequence counter). The calibration waits for this value to equal its request, with a timeout of 500 ms (R4).
- **DSHub profile:** new registers go through `Documents_Tools/dshub/sce2_profile.rs`, then the profile is generated again.

## 4. Decisions for the user

| ID | Question | Recommendation |
|---|---|---|
| IB1 | Where do the I2C status and counters go: new registers (`ANA_I2C_STATUS`, `ANA_I2C_ERRORS`, `ANA_I2C_RECOVERIES`, `ANA_GPIO_APPLIED`), or only a `WARNINGS` bit and a console command? | New registers plus the warning bit, so DSHub shows the state. |
| IB2 | Run-time recovery rate limit: once per failed transfer, or at most once per second? | At most once per second. A missing ANA board then costs 10 ms of bus time per second, not per 100 ms poll. |

## 5. Targets

- [ ] **T0 – Decisions IB1 and IB2 recorded.**
- [ ] **T1 – Recovery at boot:**
  - `ana_i2c_recover()` (section 3.1), called in CM4 `main.c` before `ana_board_init()`; the retry of the AD7606C reset pulse (R5).
  - *Accept:*
    - a stuck bus, made on purpose (reset the MCU with SWD during a TMP117 read, or hold SDA low with a test build), is released at the next boot without a power cycle: `ANA_TEMPERATURE` is a number, and calibration passes;
    - a normal boot is not slower by more than 1 ms.
- [ ] **T2 – Recovery at run time and reports:**
  - the task recovery with the rate limit; the status, counters, warning bit and applied outputs of section 3.3; the DSHub profile generated again.
  - *Accept:*
    - with SDA held low for 5 s at run time: the warning bit and `ANA_I2C_STATUS` 3 are set, the recovery count rises by at most 1 per second, CM4 keeps running, and all of it clears within 2 s after SDA is released;
    - with the ANA board cable removed: status 1, no CM4 halt, and the ANA Board task stack high-water mark does not fall (see [machine_task.md](../machine_task/machine_task.md) section 1.1).
- [ ] **T3 – Calibration checks the switch:**
  - the calibration waits for the applied outputs (R4), and the new FAILED_I2C status.
  - *Accept:*
    - with a stuck bus, command 10 ends with FAILED_I2C within 1 s, and the trims stay as they were;
    - with a good bus, commands 10 and 11 give status 2, as in section 1.1.
