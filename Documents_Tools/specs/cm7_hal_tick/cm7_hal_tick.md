# Spec: CM7 HAL tick runs 3.75 times too fast

**Status:** draft 2026-12-15. Decision CT1 is open. No target has started.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

Found in [failure_hooks](../Done/failure_hooks/failure_hooks.md), section 7 (finding F-C). In master b10c9df.

- **Measured:** the CM7 `uwTick` counted 79 323 ms in 21.1 s of real time: 3.75 times too fast. The CM4 tick is correct (1.00) (`failure_hooks/cm7tick.sh`, `failure_hooks/logs/after_reset_scope.log`).
- **The CM7 time base is TIM5** (`CM7/Core/Src/stm32h7xx_hal_timebase_tim.c`). `HAL_InitTick()` computes the TIM5 prescaler from `HAL_RCC_GetPCLK1Freq()` (1 MHz counter, period 1000).
- **The CM7 start order** (`CM7/Core/Src/main.c`): CM7 waits in STOP mode, CM4 sets the clocks, then CM7 wakes and calls `HAL_Init()`. CM7 does not call `SystemClock_Config()`.
- **Probable cause (not confirmed):** `HAL_Init()` on CM7 reads a clock value that is not the real clock: for example `SystemCoreClock` or `SystemD2Clock` from the reset values, not updated after CM4 set the PLL. 3.75 = 240 / 64 (APB timer clock versus HSI). The tests of K0 must confirm the cause before the fix.
- **Effects:** on CM7, each `HAL_Delay()` and each HAL time-out (SPI, I2C, the HSEM wait) is 3.75 times shorter than its value. The CM7 uptime in a crash record is in these ticks. The voltage loop does not use this tick (it runs in the ADC interrupt).
- **Goal:** the CM7 HAL tick is 1 ms, to ±0.1 %.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | The CM7 HAL tick is 1 ms ±0.1 %, measured against the CM4 tick or a host clock. |
| R2 | The CM7 clock values (`SystemCoreClock`, `SystemD2Clock`) are the real values after CM4 sets the clocks. |
| R3 | Each CM7 time-out and delay that the fix changes is checked: it must not now be too long for its use (for example a wait inside the ADC path). |
| R4 | The crash record of CM7 gives the uptime in ms (failure_hooks). |

## 3. Decisions (open)

| ID | Subject | Options |
|---|---|---|
| CT1 | Fix | (a) **CM7 calls `SystemCoreClockUpdate()` after the wake from STOP and before `HAL_Init()`** (recommended, if K0 confirms the cause: one line, the CubeMX dual-core pattern). (b) CM4 publishes the clock values in SHARED, and CM7 uses them. (c) Compute the TIM5 prescaler from a fixed value. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `cm7tick.sh`: read `uwTick` of both cores over SWD at a start and after about 20 s | CM7/CM4 ratio ≈ 3.75 | ratio 1.000 ± 0.001 |
| T2 | Read `SystemCoreClock`, `SystemD2Clock` and the TIM5 prescaler of CM7 over SWD | the values are not the real clocks (480 MHz, 240 MHz) | the values are the real clocks |
| T3 | List each `HAL_Delay`, HAL time-out and `uwTick` use in CM7 code; check each one with the new tick | — | no wait is too long for its context (R3) |
| T4 | A CM7 crash (failure_hooks T3, test build): `FW:CRASH` | the uptime is 3.75 times too large | the uptime matches the real time |
| T5 | REGRESSION Base, ADC calibration and the regulator start | — | pass |

## 5. Targets

- [ ] **K0 – Confirm.** Run T1 and T2 on master. Record the cause.
- [ ] **K1 – Decision** CT1.
- [ ] **K2 – Fix.** *Accept:* T1, T2, T3.
- [ ] **K3 – Records.** The tracker; REGRESSION B gets T1. *Accept:* T4, T5.

## 6. Files

`CM7/Core/Src/main.c`, `CM7/Core/Src/stm32h7xx_hal_timebase_tim.c` (only if CT1 is c), `Common/header/shared_data.h` (only if CT1 is b), `Documents_Tools/specs/REGRESSION.md`. Scripts and `logs/` in this folder (copy `cm7tick.sh` from `Done/failure_hooks`).

**Shared files:** none, unless CT1 is b.
