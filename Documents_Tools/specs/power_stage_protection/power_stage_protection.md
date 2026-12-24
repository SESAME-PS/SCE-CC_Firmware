# Spec: protection of the power stage (dead time, hardware fault input, setpoint limit)

**Status:** draft 2026-12-24. Decisions PP1–PP7 are open. No target has started. **Safety.** The user must give the hardware values of section 3.1.

How to use this spec: implement one target at a time. Tick a target only when its acceptance checks pass. Write the date and the commit next to it. When the spec starts, the spec session first checks the facts below on the latest master. Then it presents its plan and the decisions to the user, and waits for the approval before any file change.

**CAUTION: do not connect a supply or a half bridge to the outputs before P2 is finished.** With no dead time, both switches of the bridge can conduct at the same time.

## 1. Problem

Found in the code review of 2026-12-24. All facts are from reading the code of master 2b8aca2. No fact is measured on a board yet.

- **F1: the dead time is zero.** `MX_HRTIM_Init()` enables the dead-time insertion for Timer A, but the rising value and the falling value are both 0 (`CM7/Core/Src/hrtim.c:144-156`). TA2 is the exact inverse of TA1. The datasheet warns the operator (Procedure to go to ON), and `docs/Firmware_regulation-and-timing-reference_rev5.md`, section 9.4, says that a real synchronous buck needs a dead time.
- **F2: no hardware fault input.** `FaultEnable` is `HRTIM_TIMFAULTENABLE_NONE` and `FaultLevel` is `HRTIM_OUTPUTFAULTLEVEL_NONE` (`hrtim.c:117`, `hrtim.c:164`). Only software turns the outputs off. The Supervisor checks the limits each 10 ms.
- **F3: a fixed setpoint has no upper limit.** The value check of `V_PS_SETPOINT` accepts each finite number (`CM4/application/source/value_check.c:58`, `value_check_register()`). The Supervisor copies the value to `SHARED.vout_setpoint`, and CM7 applies it with no limit (`CM7/application/source/regulator.c:460`). Only the waveform generator has a limit (`regulator.c:273`). The duty limits of the controller still apply. The over-voltage interlock acts after the output is already too high.
- **F4: the state of the outputs during a reset and the boot is not recorded.** Before the pin set-up, TA1 (PC6) and TA2 (PC7) are not driven. No document says which resistor or driver holds the gates off in this time.
- **Hardware reference:** `docs/corrector_supply_design_reference_rev14.md` describes a corrector supply with LMG2100 half bridges. These have no overlap protection (section 4.2). Its target dead time is 10 ns plus the isolator skew (section 4.3), and it asks for an analog over-current trip on an HRTIM fault input (section 8). **It is not confirmed that the SCE-CC power stage is the same hardware.**
- **Goal:** the timer hardware prevents an overlap of the switches, a hardware fault turns the outputs off without the CPU, and no setpoint above the limit reaches the loop.

## 2. Requirements

| ID | Requirement |
|---|---|
| R1 | TA1 and TA2 are never active at the same time, at each permitted PWM frequency, prescaler and duty. The dead time is at least the value of the user. |
| R2 | A dead-time value that is not permitted (too small, or too large for the period) is refused. It never becomes 0 silently. |
| R3 | If the hardware has a fault signal: an active signal forces both outputs to the inactive state without the CPU, and the outputs stay off until the operator Reset. |
| R4 | A hardware fault sets an interlock with its own name and time (as `interlock_review` defines). The firmware does not clear it. |
| R5 | A setpoint above the limit, or below 0, never reaches the voltage loop, from any source (register, parameter set, waveform). |
| R6 | The duty that the loop asks for and the duty that the bridge gives agree within a known error. The spec records the effect of the dead time on the duty and its limits. |
| R7 | From power-on to the first ON, and during each reset, both gates are held off. The hardware part that does this is recorded. |

## 3. Decisions

### 3.1 Values that the user must give
1. The power stage type and its driver: does it have its own overlap protection or dead time?
2. The minimum dead time for the rising and the falling edge, or the switch and isolator data to calculate it.
3. Is a fault or over-current signal wired to the MCU? Which pin, and which level is active?
4. Which part holds the gates off while the MCU pins are not driven?

### 3.2 Decisions (open)
| ID | Subject | Options |
|---|---|---|
| PP1 | Dead-time source | (a) **A constant in `application_config.h`, in ns, that the firmware converts to timer counts and checks at the boot** (recommended: no operator can change it to an unsafe value). (b) A parameter with a fixed minimum. It changes the stored parameter layout. |
| PP2 | Lock of the dead time | (a) **Write the HRTIM dead-time lock after the set-up, so that later code cannot change it until a reset** (recommended). (b) No lock. |
| PP3 | Hardware fault input | (a) **Use an HRTIM1 fault input, if the board has the signal** (recommended). (b) Reserve the pin and the code for the next board, and keep the software limit only. (c) Not in this spec. |
| PP4 | Setpoint limit value | (a) **The over-voltage interlock limit, the same value that limits the waveform (`SHARED.vout_setpoint_max`)** (recommended: one limit, no new parameter). (b) A new parameter for the maximum setpoint. |
| PP5 | Setpoint above the limit | (a) **CM4 refuses the write, and CM7 also limits the value** (recommended: the operator gets an error, and a parameter set or an old value is also safe). (b) CM7 limits it with no error. |
| PP6 | Setpoint below 0 | (a) **Refuse** (recommended: a buck converter cannot give it). (b) Limit to 0. |
| PP7 | Compensation of the dead time in the duty | (a) **None; the voltage loop corrects the error. Measure it and record it** (recommended). (b) Add the dead time to the duty command. |

## 4. Tests

No test before P2 uses a bridge or a supply. The tests use the two PWM pins and an oscilloscope of at least 200 MHz with two channels.

| ID | Test | Confirms the problem if | Passes after the fix if |
|---|---|---|---|
| T1 | ON with nothing connected, scope on TA1 and TA2, at the default frequency and at the lowest and highest permitted PWM frequency | the edges of TA1 and TA2 come at the same time (dead time about 0) | both edges have at least the dead time of the user; no overlap |
| T2 | T1 at the lowest duty, 50 % and the highest duty | — | no overlap, and no missing or extra pulse |
| T3 | A dead time of 0 and one that is too large for the period (test build) | — | the firmware refuses to go to ON, or uses the safe default, as decided; it tells the operator |
| T4 | Active fault signal in ON (a jumper; only if PP3 a), CM7 halted with the debugger | the outputs continue | the outputs go off with the CPU halted; the time is measured on the scope |
| T5 | After T4: remove the signal, wait, then Reset | — | the outputs stay off until the Reset; the interlock has its name and time |
| T6 | Write `V_PS_SETPOINT` above the limit, below 0, and Load a set with such a value | the value is accepted and is in `SHARED.vout_setpoint` | refused or limited as PP5 and PP6; the active setpoint is never above the limit |
| T7 | Pins PC6 and PC7 on the scope during a power-on, a pin reset, a software reset and a firmware update | — | no active level on either gate input; the holding part is recorded |
| T8 | Duty resolution and ADC interrupt time (`docs/procedures/duty-resolution-hardware-verification.md`, profiling build) | — | no more than the known error of R6; no longer interrupt time |
| T9 | REGRESSION Base, "ADC and CM7", "Machine states" and "Parameters" | — | pass |

## 5. Targets

- [ ] **P0 – Confirm.** Check the facts on the latest master. Get the values of section 3.1. Run T1, T6 and T7 on master with nothing connected.
- [ ] **P1 – Plan and decisions** PP1–PP7, with the user.
- [ ] **P2 – Dead time** (PP1, PP2, PP7). *Accept:* T1, T2, T3, T8.
- [ ] **P3 – Setpoint limit** (PP4–PP6). *Accept:* T6.
- [ ] **P4 – Hardware fault input** (PP3). *Accept:* T4, T5.
- [ ] **P5 – Records.** Tracker, `FEATURES.md`, the datasheet (the warning at the procedure, limits), `REGRESSION.md`, the timing reference (section 9.4). *Accept:* T7, T9.

## 6. Files

`CM7/Core/Src/hrtim.c` and `SCE-CC_Firmware.ioc` (no full CubeMX generation, misc_issues M12), `CM7/application/source/pwm.c`, `CM7/application/source/regulator.c`, `CM4/application/source/value_check.c`, `supervisor.c`, `Common/header/application_config.h`, `Common/header/application_pins.h` (PP3), `Common/header/apptypes.h` and `interlock_text.c` (R4), the records of P5.

**Other specs:**
- `interlock_review` changes the interlock list, `pwm.c`, `regulator.c` and `supervisor.c`. Start P3 and P4 after its merge.
- `ps_commands` says that the check of a setpoint write uses `V_PS_MAX`. This is not correct today (F3). It must use the limit of this spec.

## 7. Results

(The spec session writes the before/after results, the findings and the open items here.)
