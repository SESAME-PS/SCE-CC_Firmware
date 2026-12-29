# Spec: timing of the ADC interrupt (regulator first, false underruns)

**Status:** draft 2026-12-03. No target has started. The false underruns (misc_issues M11) moved into this spec, and it uses the result of A4 (user, 2026-12-28). [memory_layout](../Done/memory_layout/memory_layout.md) is finished. **Start after the A4 measurement of [interlock_review](../Done/interlock_review/interlock_review.md)**, because A4 can change the interrupt.

How to use this spec: do the targets in order. T1 measures. T2 is done only if the T1 gate is met. T3 (M11) does not depend on the gate. Tick a target only when its acceptance checks pass, and write the date and the commit next to it.

## 1. Question

Is the duty update earlier, in a way that matters, if the CM7 ADC interrupt runs the filters and `Regulator_OnAdcSample()` before it publishes the row to the ping-pong?

### 1.1 The false underruns (from M11)

- `PWM_CheckModulatorProgress()` runs in the ADC interrupt (`Regulator_OnAdcSample()`). It compares the PWM periods since the last check with N × M. At M = 2 it runs only 0.4–0.7 µs before the end of a PWM period. If the interrupt starts a little later, one check sees one period less, and the next check one more. It counts the first as an underrun and ignores the second.
- **Measured:** a build with a delay of 290 cycles gave 151 underruns and 148 surplus periods in 30 s; without the delay 0 and 0. The profiling build of 2026-12-27 counted 150 206 underruns in about 60 s, with a correct regulation.
- **Measured on 2026-12-29 (ps_task, a profiling build):** 1 missing and 1 surplus period in 97 986 checks, and 0 of each in 99 766 checks of the last build. The two counts are equal, so no period was lost. Record: [ps_task](../Done/ps_task/ps_task.md) section 9.12, `logs/mb_test_a4_20261229_121304.txt`.
- **Risk:** false counts hide real underruns. `MODULATOR_UNDERRUNS` is the main health value of the modulator.
- **Relation to the order:** a regulator that runs earlier moves the check away from the period boundary by the same time. This reduces the false counts, but it does not remove the cause.

### 1.2 The longer interrupt (from A4)

A4 on 2026-12-27: the complete interrupt takes 940 cycles (mean), 69 more than on 2026-12-23. `interlock_review` finds the cause and proposes a fix or a new limit. Use its result as the base of T1.

## 2. Current order

**Note, 2026-12-28:** the order in the code is still the same, also after `regulation_store` and `udp_streaming`. The cycles in the table are old. Values of 2026-12-27: publish 162 / 212, filters 128 / 159, regulator 149 / 149. The row now goes into a live ring of 8 blocks, and the regulator also writes the loop values into the row after the publish. T1 measures all values again.

`ADC_DMA_RX_Complete_Callback()` in `CM7/application/source/ADC.c`. Cycle counts are from memory_layout.md section 10 (M4, regulator on, CM7 at 480 MHz):

| Step | Work | Mean / worst cycles |
|---|---|---|
| 1. Publish | load 8 words from `ADC_reading`, decode, store the row in `ADC_STORE.pingpong`, DMB, write `live_pos` / `live_count` | 155.1 / 184 |
| 2. Filters | step 8 biquads from the decoded values | 159.9 / 187 |
| 3. Regulator | `Regulator_OnAdcSample()`; `Regulator_Update()` on every 4th sample sets the duty with `PWM1_SetDutyCycle()` | 299.0 / 299 (on its pass) |
| 4. Kick | at the end of a half: start the MDMA block copy | — |

The filters need the decoded values, so the loads and the decode stay first. Only the 8 ping-pong stores, the DMB and the index writes can move. That is about 80–100 of the 155 cycles.

## 3. Expected effect (estimate, to be measured)

- **Latency:** the duty write happens about 80–100 cycles (0.17–0.21 µs) earlier.
- **PWM quantisation:** a new duty takes effect at the next PWM period (4.17 µs at 240 kHz). The earlier write gains a whole PWM period only when it moves the write across a period boundary: about 4–5 % of regulator passes.
- **Phase at a 1 kHz crossover:** about 0.07°.
- **Jitter:** AXI stalls in the publish (MDMA, CM4, debugger) no longer delay the duty write.
- **CM4 readers:** see each new row up to about 1 µs later on a regulator pass. The interlocks run at 100 Hz, so this does not matter.
- **CPU load:** no change.

## 4. Requirements

| ID | Requirement |
|---|---|
| R1 | The publishing rule stays: row data first, DMB, then `live_pos` / `live_count`. |
| R2 | The MDMA kick stays after the publish of the last row of a half. |
| R3 | The filters and the regulator use the same decoded values as before. Regulation output is the same for the same input. |
| R4 | The ISR mean and worst cost do not increase by more than 5 cycles. |
| R5 | Short comments on the changed blocks (house rule). |
| R6 | `MODULATOR_UNDERRUNS` counts only real lost PWM periods. A late interrupt gives no count (M11). |
| R7 | The readers of the store still get complete rows: the loop values of the newest row are not used before they are written (as `adc_stream.c` does today). |

## 5. Measurement method (T1)

- **New profile points**, behind `ENABLE_ISR_PROFILING` (`isr_profile.h`):
  - `g_prof_duty_latency`: CM7 cycles from the entry of `DMA1_Stream0_IRQHandler` to the `PWM1_SetDutyCycle()` register write, on regulator passes only. Record count, mean, max, and a histogram in 16-cycle bins.
  - `g_prof_duty_phase`: the HRTIM Timer A counter at the duty write, as a fraction of the PWM period. With this value, count the passes where a write X cycles earlier would land in the earlier PWM period.
- **Rig conditions:** the same as memory_layout.md section 10.1: 48 kHz, regulator on at 12 kHz, supply off, about 2 minutes (1.3 M regulator passes). Read with `prof.py`.
- **Two builds:** A = current order. B = the moved order (a test build only).

## 6. Gate for T2

Implement the new order only if all of these are true:

1. B's mean `g_prof_duty_latency` is at least 80 cycles lower than A's.
2. B gains a whole PWM period in at least 20 % of regulator passes, **or** B's worst `g_prof_duty_latency` is at least 100 cycles lower than A's (less jitter).
3. B does not break R4.

Also record `MODULATOR_UNDERRUNS` and the surplus periods for A and B. They are not a part of the gate.

If the gate is not met, record the numbers here, keep the current order, and do T3.

## 7. Targets

- [ ] **T1 – Measure:**
  - add `g_prof_duty_latency` and `g_prof_duty_phase` (they stay, behind the profiling switch);
  - build A and test build B; run both on the rig.
  - *Accept:* both runs recorded here with the counts of section 5; the gate result written down.
- [ ] **T2 – Implement (only if the gate is met):**
  - move the ping-pong stores, the DMB and the index publish after `Regulator_OnAdcSample()`; keep the kick after the publish;
  - *Accept:*
    - the profile matches build B of T1;
    - `ADC:STORE`: 0 dropped, 767 headers, 0 bad, newest slot matches;
    - `REGS.ADC` and `V_PS_MEAS` unchanged;
    - ADC calibration (commands 10 and 11) passes;
    - with the supply on: the same regulation step response as before (scope capture).
- [ ] **T3 – False underruns (M11), independent of the gate:**
  - count the net deficit (expected − elapsed, summed) over many iterations, or check at a point far from the period boundary; keep a separate count of the surplus;
  - *Accept:*
    - before: a build with a 290-cycle delay counts false underruns;
    - after: the same build gives a net deficit of 0 ± 1, and a real lost period (forced) is still counted;
    - REGRESSION A4 and A5 pass.
