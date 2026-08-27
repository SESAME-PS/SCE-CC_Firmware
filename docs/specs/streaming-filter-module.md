# A streaming filter module that can actually be called

Status: implemented
Harness: `Documents_Tools/feedback_filter_test/`
Branch: regulator/loop-tuning
Depends on: nothing
Followed by: `feedback-anti-alias-filter.md`, which is the change that uses it

## Problem Statement

There is a digital filter in this firmware that has never filtered anything.

`filter.c` implements a single-stage transposed direct-form II biquad. `ADC.c`
declares one instance per ADC channel and loads coefficients into every one of
them at init. Nothing calls the filter. The instances are written once and never
read. A second object, `m_biquad_coeffs`, is defined with a different coefficient
set again and is not referenced anywhere at all — `-Wall` has been reporting it as
`-Wunused-variable` for as long as it has existed, and the warning has been living
in the build output unattended.

The two initialisations disagree about which filter this is meant to be: the array
takes the 1000 Hz coefficients and the instances take the 100 Hz ones. Nobody has
had to reconcile them because neither has ever had an effect.

That would be harmless dead code if the code were sound, and it is not. Four
things in it are actively wrong, and every one of them is a trap for whoever calls
this first.

**The header disables compiler warnings for every file that includes it.**
`filter.h` opens with `#pragma GCC diagnostic push` and three `ignored` pragmas —
`-Wconversion`, `-Wsign-conversion`, `-Wunused-parameter` — and never pops. A
`push` without a `pop` does not end at the end of the header; it ends at the end
of the translation unit. `ADC.c` includes `filter.h` near the top, so the whole of
`ADC.c` after that point compiles with those three warnings silently off. This is
the most damaging defect in the file and it has nothing to do with filtering.

**The filter body is compiled at `-O0` by a pragma.** `filter.c` wraps the
function in `#pragma GCC optimize("O0")`. In the shipped Release object that
produces 55 instructions, 23 of them stack and struct spills, for five
floating-point operations of arithmetic — the struct pointer is reloaded from the
frame before every single member access. The same arithmetic compiled normally
and inlined is about 16 instructions per channel, using four `vfma.f32` and one
`vmul.f32`, which is optimal. The pragma buys nothing and costs roughly a factor
of four.

**The instances are `volatile` and the function is not.** `iir_inst[]` is declared
`volatile`, but `arm_biquad_cascade_df2T_f32()` takes a plain pointer, so any real
call has to cast the qualifier away. `volatile` is also the wrong tool for the job
it appears to be doing: it forces every coefficient and state member back through
memory on each access and defeats keeping them in FPU registers, while providing
none of the ordering that cross-context sharing actually needs. This codebase
already has a convention for that, stated at length in `ADC_data.h` — one writer,
naturally aligned objects, and an explicit barrier where publication order
matters.

**It occupies CMSIS's names without being CMSIS.** `arm_biquad_cascade_df2T_f32`
and `arm_biquad_cascade_df2T_instance_f32` are real CMSIS-DSP symbols with a
documented signature and struct layout, and this file defines both with a
different signature and a different layout. Linking CMSIS-DSP for anything else —
an FFT, a PID, a matrix routine — collides. A developer who knows CMSIS will read
the call site and expect block processing over `numStages` sections, and get one
sample through one section.

Underneath the naming, the structure is also not what it claims. `IIR_ORDER`,
`IIR_NUMSTAGES` and a `[5*IIR_NUMSTAGES]` array describe a cascade; the code
implements exactly one section and ignores the rest. Setting `IIR_ORDER` to 4
compiles cleanly and is silently wrong. The doc comments are inherited CMSIS text
describing pointers into coefficient arrays — "points to the array of state
coefficients. The array is of length 2*numStages" — for struct members that are
now plain values.

Finally, the coefficients themselves are wrong for this board. Every entry in
`IIR_COEFFS_*` reproduces, to five significant figures, a bilinear second-order
Butterworth designed at **fs = 10 kHz**. The ADC runs at 7.5 kHz. Every label is
33% optimistic — the "100 Hz" set is a 75 Hz filter. And since `ADC_FREQ_DIVIDER`
is settable from 1 to 128, a corner frequency written in Hz into a compile-time
constant cannot be right at more than one setting. The `TODO` in `init_SPI_ADC()`
saying the coefficients ought to come from shared memory is aimed at a real
problem and at the wrong solution.

## Solution

Replace the file with a filter module built the way the other pure modules in this
tree are built — no HAL dependency, no RTOS dependency, host-compilable, tested by
a harness that compiles the same source the firmware compiles.

The module does one thing: it steps a second-order section, one sample in and one
sample out, and it can prime that section so its first output equals its first
input exactly. Its coefficients come from a small table of compile-time constants,
selected by an integer, in which **the corner is expressed as a fraction of the
sample rate rather than as a frequency in Hz**. That single change makes the
coefficients constants that are correct at every sample rate the timing chain can
produce, which is what removes the need for runtime design, for `tanf()`, for
publishing five floats into an interrupt, and for the whole class of bug the
existing 10 kHz table is an instance of.

Nothing that runs changes. Nothing calls the current filter, so nothing can
notice. This spec exists so the change that *does* call it — the next one — is a
change to the measurement chain and not simultaneously a rewrite of the thing
doing the measuring.

The reasoning behind the biquad, the corner, and the table lives in
`docs/adr/0003-filter-the-feedback-with-a-biquad-at-the-adc-rate.md`.

## User Stories

### Being able to use it at all

1. As a firmware developer, I want the filter to be callable with a single sample
   and get a single sample back, so that using it in an interrupt does not require
   staging values through memory.
2. As a firmware developer, I want the filter's state and its coefficients to be
   ordinary objects with no type qualifiers imposed on the caller, so that the call
   site does not have to cast anything away to compile.
3. As a firmware developer, I want the filter to be inlinable, so that its cost is
   the arithmetic it performs and not a function call plus a memory round trip.
4. As a firmware developer, I want the module to compile on a host with nothing but
   C99 and libm, so that its behaviour can be measured rather than argued about.
5. As a firmware developer, I want the module free of any hardware abstraction
   layer dependency, so that it sits alongside the other pure modules and the
   harness compiles the same source the firmware does.

### Not being lied to by the code

6. As a firmware developer, I want the module's symbols not to collide with
   CMSIS-DSP's, so that linking that library later is possible and cannot silently
   bind to a different struct layout.
7. As a firmware developer, I want the type and function names to describe what the
   code actually implements, so that nobody reads a cascade interface and gets a
   single section.
8. As a firmware developer, I want the doc comments to describe the members that
   exist, so that reading the header is not misleading.
9. As a firmware developer, I want a configuration that the implementation cannot
   honour to fail at compile time rather than silently do something else, so that
   an order or stage count the code does not support cannot be selected.
10. As a firmware developer, I want the header to leave the including file's
    warning settings exactly as it found them, so that including a filter cannot
    disable diagnostics for unrelated code.
11. As a firmware developer, I want the build to be free of the unused-variable
    warning this module introduced, so that the warning output is worth reading.

### Coefficients that are right

12. As a control engineer, I want the filter's corner expressed as a fraction of
    the sample rate, so that it is correct at every ADC divider rather than at one.
13. As a control engineer, I want the available corners to be a small explicit set
    with their responses documented, so that choosing one is choosing a known
    behaviour rather than a number.
14. As a firmware developer, I want the coefficients to be compile-time constants,
    so that no interrupt ever reads a partially updated coefficient set and no
    housekeeping path has to call a transcendental function.
15. As a control engineer, I want the coefficients to be derived and checked
    against an independent design rather than transcribed, so that a table that
    was designed for the wrong sample rate cannot happen twice.
16. As a firmware developer, I want the design ratio of each table entry recorded
    next to its coefficients, so that the entry can be re-derived without knowing
    where it came from.

### State that behaves

17. As a control engineer, I want to be able to prime the filter so its first
    output equals its first input, so that starting it mid-signal produces no
    transient.
18. As a control engineer, I want priming to be exact regardless of coefficient
    rounding, so that the first output is the input and not almost the input.
19. As a firmware developer, I want a reset that is distinct from a prime, so that
    "start from nothing" and "start from here" are separate and deliberate choices.
20. As a control engineer, I want the section to be stable for every table entry by
    construction, so that there is no selectable configuration in which it can run
    away.
21. As a control engineer, I want the filter's DC gain to be unity for every entry,
    so that inserting it cannot introduce a calibration error.

### Knowing what it costs

22. As a firmware developer, I want the module's cost stated in instructions from
    the real toolchain at the real optimisation level, so that budgeting it against
    an interrupt is arithmetic rather than guesswork.
23. As a firmware developer, I want the cost of filtering all channels rather than
    a subset stated, so that the decision to filter all of them is checkable.

## Implementation Decisions

### The module

- One header and one source file replacing `filter.h` and `filter.c`, named for
  what they contain rather than for the library they were adapted from. The ARM
  BSD attribution stays — the transposed direct-form II arrangement came from
  there — but the symbols do not.
- Types are named to this codebase's convention, with the `_t` suffix the other
  application types use (`waveform_cfg_t`, `buck_controller_t`,
  `isr_profile_stat_t`), and describe a single second-order section rather than a
  cascade.
- The step function takes an instance pointer and a sample by value and returns
  the filtered sample by value. It is `static inline` in the header, so the ADC
  interrupt gets the arithmetic and nothing else. There is no block-processing
  entry point; nothing in this firmware processes blocks.
- No `volatile` anywhere in the module. Where the filter is used across contexts,
  that is the caller's problem and the caller solves it the way `ADC_data.h`
  describes.
- `#pragma GCC optimize` does not appear. Neither does an unpopped diagnostic
  `push`; if the module needs a diagnostic suppression at all it is scoped to the
  construct that needs it and popped immediately, and the expectation is that it
  needs none.
- A `_Static_assert` rejects any configuration the implementation does not
  actually support, so a stage count or order the code ignores cannot be selected
  silently. This follows the existing use of `_Static_assert` in `ADC.c` tying
  `ADC_CHANNELS` to `SHARED_ADC_CHANNELS`.

### Coefficients

- Coefficients are a table of compile-time constant sets, indexed by an enumerated
  corner. Each entry's corner is a fraction of the sample rate — the set is
  `F_ADC/8`, `F_ADC/16`, `F_ADC/32`, `F_ADC/64`, `F_ADC/128` — so `fc/fs` is a
  constant and the coefficients are correct at every rate the timing chain
  produces. The values are in ADR 0003.
- Each entry is a bilinear-transformed second-order Butterworth. The design ratio
  is recorded beside the coefficients so any entry can be re-derived from the
  header alone.
- The sign convention is CMSIS's — the denominator is `1 - a1·z⁻¹ - a2·z⁻²`, so
  `a1` and `a2` are stored negated relative to the textbook form. This is stated
  in the header because it is the single most common way to get a biquad wrong,
  and the harness checks it by measuring rather than by reading.
- The default entry is `F_ADC/32`. It is the entry that pairs with the default
  regulation divider of 4 under the `F_ADC/(8M)` rule, and at the default dividers
  it reproduces the existing boxcar's phase almost exactly.
- No coefficients in Hz, no runtime design, no coefficients in shared memory. The
  `TODO` proposing the last of those is removed along with the code it annotates.

### Priming

- `filter_prime(inst, x)` sets the state so the next output is exactly `x`:

      d1 = (1 - b0) * x
      d2 = (b2 + a2) * x

  The `d1` form is chosen deliberately over the algebraically equivalent
  `(b1 + b2 + a1 + a2) * x`. Both are correct in exact arithmetic — they are equal
  because unity DC gain means the five coefficients sum to one — but only the
  first makes the first output *exactly* `x` in float32 regardless of how the
  coefficients rounded, because `y = b0·x + (1 - b0)·x` collapses independently of
  every other coefficient. With the table's float32 values the sum identity holds
  to 3.4e-08, so the primed steady state drifts by that much per sample, which is
  nothing; the point is that the first sample is exact by construction rather than
  by luck.
- `filter_reset(inst)` zeroes the state. It exists and is separate, because
  "start from nothing" is occasionally what is wanted and silently conflating it
  with priming is how a startup transient gets hidden.

### Removal from ADC.c

- `iir_inst[]`, `m_biquad_coeffs`, the `IIR_ORDER` / `IIR_NUMSTAGES` macros, the
  eleven `IIR_COEFFS_*` sets and the initialisation loop in `init_SPI_ADC()` all
  go. None of them is read.
- `ADC.c` keeps including the new filter header only if it uses it. In this spec
  it does not, so the include goes too, and the file's warning settings return to
  whatever the build actually specifies.
- Restoring `-Wconversion` and `-Wsign-conversion` over `ADC.c` may surface
  pre-existing warnings that the unpopped pragma has been hiding. Those are
  reported, not fixed here, unless a fix is a one-line cast that is obviously
  correct. Silencing them by restoring the pragma is not an option.

## Testing Decisions

### What makes a good test here

The same standard the duty-modulator harness set. Tests exercise the module
through its public interface and check a property of the result, never an internal
variable. Expected values are computed independently in double precision from the
mathematical definition — evaluating `H(z)` on the unit circle, or transforming a
Butterworth prototype — never taken from the module under test, so a shared
misunderstanding cannot pass. Tests are properties over swept ranges rather than
hand-picked cases. The harness exits non-zero on any failure so it works as a
regression gate.

### Prior art

`Documents_Tools/waveform_test` and `Documents_Tools/duty_resolution_test` are the
model and should be followed closely: compile the real firmware module rather than
a copy, organise cases into numbered check families, emit a CSV for plotting
alongside human-readable traces, require nothing but C99 and libm, and record in
the README the mistakes the harness itself made.

### Checks

**Coefficient table.** For every entry: unity DC gain to float tolerance; the
measured −3 dB frequency matches the entry's design ratio; the pole radius is
strictly inside the unit circle; and the whole coefficient set matches an
independently computed bilinear Butterworth at that ratio. This last one is the
check that would have caught the 10 kHz table, and it is the reason it exists.

**Response.** For every entry, the magnitude and phase of the module's actual
impulse response — obtained by running the module, not by evaluating a formula —
match `H(e^{jω})` computed independently, across the full band. This catches a
sign-convention error in a way that reading the header cannot.

**Priming.** For every entry, `filter_prime(inst, x)` followed by a step with the
same `x` returns exactly `x`, bit for bit, over a swept range of `x` including
negatives and the extremes of the ADC's range. Then, driven with a constant `x`,
the output stays within a small multiple of the coefficient-sum residual of `x`
over a long run — i.e. the primed steady state is a steady state.

**Reset and settling.** From reset, the step response settles to unity within the
time the entry's corner predicts, and never overshoots more than a second-order
Butterworth should.

**Stability and conditioning.** Long runs at each entry under white input, a
constant, and a square wave, checking the state stays bounded and no limit cycle
appears at the float32 noise floor. The narrowest entry, `F_ADC/128`, is where
this matters and it is exercised hardest.

**Anti-alias behaviour, against the boxcar it replaces.** This is the check the
next spec's claims rest on, so it belongs here where the module is under test
rather than there where the wiring is. For each entry and each decimation ratio:
the worst gain over the bands that fold into the control band; the gain at the
image of a 12.7 kHz resonance; the phase lag at a crossover expressed as a
fraction of the loop rate; and the same four figures for a boxcar of the length
the firmware uses today, computed by the same code path so the comparison is
like-for-like. The harness prints the table in ADR 0003 and fails if it does not
reproduce it.

**Cost.** Not a runtime check. The harness's README records the instruction counts
from the real cross-toolchain at the project's own flags, for one channel and for
all eight, so the figure the next spec budgets against is one somebody can
reproduce.

### Compile-time variants

At minimum, build the harness once per table entry so that every selectable
configuration is under test rather than only the default.

## Out of Scope

- Calling the filter from anything. Wiring it into the ADC interrupt, removing the
  boxcar and retuning around it are the next spec. This one deliberately ends with
  a module that compiles, is tested, and is used by nobody.
- Any change to `read_ADC()`, to `Regulator_Update()`, or to the control loop.
- Any change to CM4, to the datastream register map, or to shared memory. No
  parameter is added here; the corner is selected in firmware and the operator
  cannot see it yet.
- Cascaded sections. The module implements one, asserts that one is what was asked
  for, and does not pretend to more.
- Fixed-point arithmetic. ADR 0003 records why this filter is float where the duty
  modulator is not.
- Enabling the AD7606C's oversampling, and `ad7606_init()` generally. Related,
  separately worthwhile, not this.
- Removing the diagnostics that restoring `-Wconversion` over `ADC.c` may expose.

## Further Notes

### The unpopped pragma is the finding, not the filter

If only one thing in this spec is done, it should be the `#pragma GCC diagnostic
push` in `filter.h`. Everything else here is dead code being tidied before it is
brought to life. That one line has been actively degrading the diagnostics on a
live, interrupt-driven, DMA-touching source file for as long as it has been there,
and it does it invisibly — there is no warning for a warning that was not emitted.
It is worth checking whether any other header in this tree does the same thing.

### Why the corner is a ratio, and why that was not the first design

The first version of this design had the coefficients computed at runtime from a
corner in Hz, in `Regulator_ApplyConfig()`, published to the interrupt through a
two-slot ping-pong like the duty command's. It works, and it is more machinery
than the problem deserves. Expressing the corner as a fraction of the sample rate
makes `fc/fs` constant, and everything downstream of that — the transcendental
call, the handoff, the tearing question, the bump when the corner changes —
stops existing. The lesson generalises: the existing table was wrong because it
described the filter in units the filter does not have. A digital filter's corner
is a ratio, and writing it in Hz is what let it be right at 10 kHz and shipped at
7.5 kHz.

### One number here is a prediction

The instruction counts are measured — they come from the project's own toolchain
at the project's own flags. The *cycle* figures derived from them are not, and ADR
0002 is a cautionary tale about the difference: its prediction from instruction
counts came within 2% of the rig, but only because an over-estimate of the body
and an under-estimate of exception entry happened to cancel. Report instructions
as measured and cycles as estimated, and let the profiling build settle it.
