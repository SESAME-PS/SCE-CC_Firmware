# Spec: CM7 HAL tick runs 3.75 times too fast

**Status:** Done 2026-12-17 (branch `cm7/hal-tick`). K0–K3 pass. CT1 = (d): CM7 waits for the HSEM 0 release before `HAL_Init()`.

**Script move (2026-12-23):** `t_range.py` (from `Done/adc_input_range`) and `s2_read.py` (from `Done/adc_sdram_storage`) moved to `Documents_Tools/test_scripts/` (spec udp_streaming). Run the copy there; it writes its records into `logs/` of the current folder. The logs in this folder were made with the old copy.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. Rule: present the plan to the user and get approval before any file change (`CLAUDE.md`, plan first).

## 1. Problem

Found in [failure_hooks](../failure_hooks/failure_hooks.md), section 7 (finding F-C). In master b10c9df.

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

## 3. Decisions

| ID | Subject | Options |
|---|---|---|
| CT1 | Fix | Options before K0: (a) CM7 calls `SystemCoreClockUpdate()` before `HAL_Init()`; (b) CM4 publishes the clock values in SHARED; (c) a fixed TIM5 prescaler. K0 showed that (a) changes nothing (section 7). Options after K0: (d) CM7 waits for the HSEM 0 release before `HAL_Init()`; (e) CM7 sets the tick again after the shared-data wait; (c). **Decision (user, 2026-12-17): (d).** After the STOP wait, CM7 stays in a loop until its HSEM 0 flag (`HSEM->C1ISR`) is set. CM4 releases HSEM 0 only after `SystemClock_Config()` and `PeriphCommonClock_Config()`. |

## 4. Tests

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | `cm7tick.sh`: read `uwTick` of both cores over SWD at a start and after about 20 s | CM7/CM4 ratio ≈ 3.75 | ratio 1.000 ± 0.001 |
| T2 | Read `SystemCoreClock`, `SystemD2Clock` and the TIM5 prescaler of CM7 over SWD | the values are not the real clocks (480 MHz, 240 MHz) | the values are the real clocks |
| T3 | List each `HAL_Delay`, HAL time-out and `uwTick` use in CM7 code; check each one with the new tick | — | no wait is too long for its context (R3) |
| T4 | A CM7 crash (failure_hooks T3, test build): `FW:CRASH` | the uptime is 3.75 times too large | the uptime matches the real time |
| T5 | REGRESSION Base, ADC calibration and the regulator start | — | pass |

## 5. Targets

- [x] **K0 – Confirm.** Run T1 and T2 on master. Record the cause. *Done 2026-12-17, master 72847f3 (section 7).*
- [x] **K1 – Decision** CT1. *Done 2026-12-17: (d).*
- [x] **K2 – Fix.** *Accept:* T1, T2, T3. *Done 2026-12-17 (section 7).*
- [x] **K3 – Records.** The tracker; REGRESSION B gets T1. *Accept:* T4, T5. *Done 2026-12-17 (section 7).*

## 6. Files

Changed: `CM7/Core/Src/main.c`, `Documents_Tools/specs/REGRESSION.md` (B6), `Documents_Tools/datasheet/SCE-CC_datasheet.html` (safety line), `SPECS_TRACKER.md`. Not changed (CT1 is not b or c): `stm32h7xx_hal_timebase_tim.c`, `shared_data.h`. Scripts and `logs/` in this folder: `cm7tick.sh` (T1, both cores and the host clock; new version of `Done/failure_hooks/cm7tick.sh`) and `clk7.sh` (T2).

**Shared files:** none, unless CT1 is b.

## 7. Results

### K0 – Confirm (2026-12-17, master 72847f3, full build CM7 2 / CM4 40 warnings)

| Test | Result on master | Log |
|---|---|---|
| T1 | CM7 `uwTick` +454 572 ms in 121.21 s: rate 3.7504. CM4: rate 1.0000. **Ratio CM7/CM4 3.7507 (FAIL)** | `logs/k0_t1_master.log` |
| T2 | Real clocks from RCC: SYSCLK PLL1 480 MHz, HCLK (D2) 240 MHz, PCLK1 120 MHz, TIM5 clock 240 MHz. CM7 `SystemCoreClock` and `SystemD2Clock` **64 MHz**. TIM5 PSC **63**, ARR 999: counter 3.75 MHz, tick 0.267 ms **(FAIL)** | `logs/k0_t2_master.log` |

**Cause (confirmed).** The probable cause of section 1 is not correct:

- `HAL_Init()` on CM7 already calculates `SystemCoreClock` and `SystemD2Clock` from the RCC registers, before `HAL_InitTick()`. A call to `SystemCoreClockUpdate()` before `HAL_Init()` thus changes nothing.
- The CM7 values are 64 MHz, the HSI value. So, when CM7 ran `HAL_Init()`, the RCC still had the reset clock (HSI). CM7 ran `HAL_Init()` **before** CM4 ran `SystemClock_Config()`.
- Thus the STOP wait of CM7 (`HAL_PWREx_EnterSTOPMode(..., PWR_STOPENTRY_WFE, PWR_D1_DOMAIN)`, one `WFE`) ends before CM4 releases HSEM 0. The code does not check that the release occurred. A comment in CM4 `main.c` (`shared_data_init()`) records the same behaviour: the STOP/HSEM handshake "does NOT reliably hold CM7 back".
- Then CM4 sets PLL1. TIM5 gets 240 MHz, but its prescaler stays at 64 − 1. 240 / 64 = 3.75.

**Why the STOP wait ends early (probable mechanism, SWD evidence; added after the orchestrator request).** `SystemInit()` of CM7 (`Common/Src/system_stm32h7xx_dualcore_boot_cm4_cm7.c`) sets `SCB->SCR` `SEVONPEND`. With this bit, each interrupt that becomes pending makes a wake event for `WFE`, also an interrupt that is not enabled. CM4 starts its HAL tick (TIM4, IRQ 30) in `HAL_Init()`, before `SystemClock_Config()`. The CM7 NVIC also sees the TIM4 line. SWD on CM7: `SCB_SCR` 0x10 (`SEVONPEND`), `NVIC_ISPR0` 0x5000_0000 (TIM4 and TIM2 pending), `NVIC_ISER0` 0x0000_1880 (not enabled on CM7) (`logs/k0_sevonpend.log`). The fix does not depend on the wake reason: CM7 now checks the HSEM 0 flag itself.

### K2 – Fix (2026-12-17, CT1 = d)

Change: `CM7/Core/Src/main.c`, after `HAL_PWREx_EnterSTOPMode()`: a loop until `__HAL_HSEM_GET_FLAG(HSEM_ID_0)` is set. Full build: CM7 2, CM4 40 warnings (no new warnings).

| Test | Before (master 72847f3) | After (fix) | Log |
|---|---|---|---|
| T1 ratio CM7/CM4 (120 s) | 3.7507 | **1.0001** (CM7 rate 1.0001, CM4 1.0000 against the host) — PASS | `logs/k2_t1_fix.log` |
| T2 `SystemCoreClock` / `SystemD2Clock` | 64 / 64 MHz | **480 / 240 MHz** = the real clocks — PASS | `logs/k2_t2_fix.log` |
| T2 TIM5 PSC, tick | 63, 0.267 ms | **239, 1.000 ms** — PASS | `logs/k2_t2_fix.log` |

After the fix, CM7 `uwTick` is about 1.1 s behind CM4 `uwTick`: CM7 starts its tick only after CM4 sets the clocks.

**T3 – each CM7 delay, HAL time-out and `uwTick` use.** All values are now 3.75 times longer than on master: they are now the values in the code. `HAL_Delay(n)` waits n + 1 ticks.

| Use | File | Before → after | Check (R3) |
|---|---|---|---|
| `HAL_Delay(10)` × 4 in the start | `main.c` | 2.9 → 11 ms each | Before the loop and the ADC start. CM7 start about 32 ms longer. OK |
| Shared-data wait, 10 s fault net | `main.c` | 2.7 → 10 s | CM4 publishes ready at the end of its start; more margin now. OK |
| Housekeeping 10 ms: `Regulator_ApplyConfig()`, `Regulator_FollowEnable()`, `ADC_ServiceConfigRequest()` | `main.c` | 2.7 → 10 ms (375 → 100 Hz, the rate in the comment) | A stop from CM4 (`SHARED.regulator_enable` = 0, for example an interlock from the Supervisor at 50 ms) reaches the loop in ≤ 10 ms (before: ≤ 2.7 ms). The over-voltage check in the ADC interrupt does not use the tick and does not change. OK |
| LED 500 ms | `main.c` | 133 → 500 ms (1 Hz blink, as the comment) | OK |
| Idle rate latch 1 s (profiling build only) | `main.c` | 0.27 → 1 s | `g_idle_rate` is now loops per second, as the comment says. OK |
| `HAL_Delay(1)` in `ADC_ServiceConfigRequest()` and `ADC_Init()` | `ADC.c` | 0.3–0.5 → 1–2 ms | The loop is off and CONVST is stopped in this pause. OK |
| `HAL_Delay(2)` after the restart | `ADC.c` | 0.5–0.8 → 2–3 ms | Now "several samples" at the slowest F_ADC, as the comment says. CM4 waits up to 1000 ms for a pass (`CAL_CONFIG_TIMEOUT_MS`). OK |
| SPI time-out 5 ms (`HAL_SPI_TransmitReceive`) | `ad7606c.c` | 1.3 → 5 ms | Only on a failed transfer. The configure stops at the first failure: at most about 3 time-outs (≤ 18 ms) in the main loop, with the loop off. OK |
| Crash record `uptime_ms = uwTick` | `Common/Src/crash_record.c` | 3.75 × too large → ms | R4, test T4 |
| HAL drivers: `HAL_HRTIM`, `HAL_DMA`, `HAL_SPI` init and abort time-outs | HAL | 3.75 × longer | Used only on an error. `MX_I2C1_Init()` and `MX_FMC_Init()` are not called on CM7. OK |

T3 result: no wait is too long for its context. **PASS.**

**T3 addition – CM7 start code in the early window** (orchestrator request, 2026-12-17). On master, CM7 ran this code while CM4 was still in its clock set-up (HSI). With the fix, all code after the HSEM 0 wait runs after CM4 `SystemClock_Config()` and `PeriphCommonClock_Config()`.

| CM7 start code | Depends on the clock or on CM4 set-up? | Covered |
|---|---|---|
| `SystemInit()` (startup): resets RCC (`CFGR` 0, PLLs off, HSI on), FMC bank set-up, `SEVONPEND` | Writes RCC. It runs at the CM7 start, which CM4 makes before its clock set-up. A CM7 crash resets the whole system (T4: CM4 also restarted), so it never runs after the clock set-up | Not changed; no risk found. Only a CM7-only core reset from a debugger would stop the PLL |
| `msp_fill()`, vector table to ITCM, `MPU_Config()`, caches, HSEM notification, STOP | No | Runs before the wait, as on master |
| `HAL_Init()`: `SystemCoreClock`, `SystemD2Clock`, TIM5 prescaler | Yes: reads RCC | **Fixed** (T1, T2) |
| `HAL_MspInit()`, `MX_GPIO_Init()`, `MX_DMA_Init()` | No: clock enables in the CM7 RCC registers (CM4 uses the `RCC_C2` registers) | Yes (now after the wait) |
| `MX_SPI2_Init()`, `MX_SPI5_Init()` | The SPI2 kernel clock (PLL2) comes from CM4 `PeriphCommonClock_Config()`. The init only writes the SPI registers (fixed prescaler); the first transfer is after the shared-data wait | Yes |
| `MX_HRTIM_Init()` → `HAL_HRTIM_MspInit()` → `HAL_RCCEx_PeriphCLKConfig(HRTIM1 = CPU clock)` | Yes: a read-modify-write of `RCC->CFGR` (`HRTIMSEL`). On master, it could occur at the same time as the write of `RCC->CFGR` (`SW`) in CM4 `SystemClock_Config()`, and one write could be lost. On master the result was correct (`CFGR` 0x0000_401B: `HRTIMSEL` 1, `SW` PLL1) | **Fixed**: now always after the CM4 clock set-up |
| HRTIM period and compare values | The values are in timer counts. `HRTIM_ApplyBootConfig()` sets the prescalers from SHARED after the shared-data wait | Yes |
| Reads of SHARED and of the SDRAM (ADC store) | CM4 clears SHARED before it starts CM7 and publishes the ready flag at the end of its start. CM7 reads SHARED and the ADC store only after `shared_data_is_ready()` | Yes, by the existing wait (not changed). The 10 s fault net is now real 10 s |
| `MX_FMC_Init()`, `MX_I2C1_Init()`, `SystemClock_Config()`, `PeriphCommonClock_Config()` in CM7 `main.c` | — | Not called on CM7 |
| Other uses of `SystemCoreClock`, `SystemD2Clock`, `HAL_RCC_Get…Freq()` in CM7 code | Only the TIM5 time base. The PWM and ADC frequencies use fixed constants | — |

### K3 – Records (2026-12-17)

- `REGRESSION.md`: Base gets **B6**, the T1 check (`cm7tick.sh 120`, ratio 1.000 ± 0.001).
- Datasheet (user decision 2026-12-17): the safety line now says that an interlock stops the loop within 20 ms (the supervisor 10 ms cycle, then the CM7 10 ms housekeeping). Before the fix, the CM7 part was 2.7 ms because of the fast tick. `FEATURES.md` does not change.

**T4 – CM7 crash uptime** (test build: the fix + `FAULT_TEST` 1, not committed; ST-LINK flash, then a power cycle by the user). `sys-stats` gave a CM4 time since startup of 26.258 s, then at once `FAULT:TEST HARDFAULT7`. The record: `CM7 MEMMANAGE up=26.154s pc=0x00001688`, CFSR 0x82, MMFAR 0x6000_0000. The CM7 uptime agrees with the real time (CM7 starts its tick about 1 s after CM4). On master the value is 3.75 times too large (`Done/failure_hooks/logs/after_reset_scope.log`: 79 323 ms in 21.1 s). The board restarted in OFF. **PASS.** Log: `logs/k3_t4_crash_uptime.log`.

**T5 – REGRESSION Base, ADC calibration, regulator start** (the fix build, `FAULT_TEST` 0, ST-LINK flash).

| # | Result | Log |
|---|---|---|
| B1 | Full build (all `*.o` deleted). Master 72847f3: CM7 2 / CM4 40 warnings, CM7 text 36 012 B, CM4 text 229 452 B. Fix: CM7 2 / CM4 40 warnings, CM7 text 36 044 B (+32), CM4 text 229 484 B (+32, the CM7 image). PASS | `logs/k3_t5_b1_build.log` |
| B2 | ping 100 of 100. PASS | `logs/k3_t5_base.log` |
| B3 | `sys-stats`: 0 network buffer failures, 0 malloc failures, 0 lost frames, 0 network errors; free heap 150 432 B; `Minimum Free MSP` 616 of 1 536 B (40 %). No task or stack changed: `stackrun.py` not needed. PASS | `logs/k3_t5_base.log` |
| B4 | `NI_TEST` off, `FAULT_TEST` 0, `STACK_OVERFLOW_TEST` 0. PASS | `logs/k3_t5_base.log` |
| B5 | `FW:CRASH` 10 records (the 10th is the T4 test), `CRASH_COUNT` (register 77) 10, `WARNINGS` 0. No new record after the boot. PASS | `logs/k3_t5_base.log` |
| B6 | `cm7tick.sh 120`: ratio 0.9995. PASS | `logs/k3_t5_base.log` |
| A2 | `t_range.py a_t7 3` and `a_t7 9`: commands 10 and 11 give `ADC_CAL_STATUS` 2 (DONE) in each code, as on master; `ANA_GPIO_APPLIED` the same before and after (0x0280 at code 3, 0x0200 at code 9). PASS. Note: the 5 V test source was not on ADC7 at this time (ADC7 0.003 V in code 9; 5.05 V on 2026-12-16). The test of A2 does not need the source | `logs/k3_t5_a2_calibration.txt` |
| A5 | Loop ON (commands 2, 3) at the current setpoint 2.0 V (set 0), supply 6.0 V, 600 s, `Done/adc_sdram_storage/s2_read.py 600 5` (2 843 samples): `V_PS_MEAS` mean 2.00000 V, std. dev. 0.17 mV, min/max 1.99950 / 2.00060 V; `PWM_DUTY` 0.33505 (= 2.0 / 6.0); `MACHINE_STATE` 4 and `REGULATOR_STATE` 3 in all samples; `INTERLOCKS` 0; `MODULATOR_UNDERRUNS` 0. ADC store: 186 516 blocks, 0 dropped, 0 MDMA errors, 0 bad headers, 0 gaps. After commands 2, 1: OFF, `REGULATOR_STATE` 0, `WARNINGS` 0, `CRASH_COUNT` 10 (no new crash). The same behaviour as the S2 run on master (adc_sdram_storage, 1.0 V: std. dev. 0.64 mV). PASS | `logs/k3_t5_a5_run.log`, `logs/k3_t5_a5_regulation.csv` |

T4 and T5 pass. **K3 done.**
