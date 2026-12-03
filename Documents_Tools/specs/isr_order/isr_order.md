# Spec: regulator before the ping-pong publish in the ADC interrupt

**Status:** draft 2026-12-03. Do this after [memory_layout.md](../Done/memory_layout/memory_layout.md) is finished. No target has started.

How to use this spec: do the targets in order. T1 measures. T2 is done only if the T1 gate is met. Tick a target only when its acceptance checks pass, and write the date and the commit next to it.

## 1. Question

Is the duty update earlier, in a way that matters, if the CM7 ADC interrupt runs the filters and `Regulator_OnAdcSample()` before it publishes the row to the ping-pong?

## 2. Current order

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

If the gate is not met, record the numbers here, close this spec, and keep the current order.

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
