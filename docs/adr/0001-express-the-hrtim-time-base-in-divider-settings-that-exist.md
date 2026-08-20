# 0001 — Express the HRTIM time base in divider settings the part implements

Status: accepted
Date: 2026-08-21
Supersedes: the "do NOT correct this" comment on `PWM_CLOCK_PRESCALER_DEFAULT`

## Context

The buck PWM time base was configured with `CKPSC = 0`. On the STM32F334 and G4,
that selects the x32 DLL-multiplied clock: a coarse counter at the kernel rate
plus five DLL-driven fine bits, giving compare placement at 1/32 of a kernel
period.

The STM32H7 has no DLL. There is no `DLLCR` register in the CMSIS header for this
part, the HAL only defines `DIV1(5)`, `DIV2(6)` and `DIV4(7)`, and
`IS_HRTIM_PRESCALERRATIO()` rejects everything else — the write only got through
because `USE_FULL_ASSERT` is off.

What the hardware actually does with `CKPSC = 0` was measured on branch
`test/pwm-compare-resolution`: the PWM edges only move when a compare value
crosses a multiple of 32. Intermediate values do nothing. In other words the
coarse behaviour survives — a 480 MHz counter with the compare registers scaled
by 32 — and the five fine bits are inert.

That left the configuration claiming 64000 period counts where the converter had
2000 usable duty steps. Anyone reasoning about duty resolution from the
configuration was wrong by a factor of 32. It is invisible in the switching
frequency, because 64000 is itself a multiple of 32 and 240 kHz comes out exactly
either way, which is why it went unnoticed.

The configuration carried a comment asserting in strong terms that `CKPSC = 0`
was deliberate and must not be "corrected". That comment was **right about the
consequence and wrong about the conclusion**: changing the divider alone would
have divided every frequency in the system by 32, because the period has to
change with it. The author was protecting against a real hazard.

## Decision

Express the same hardware behaviour in terms that are true.

The clock divider parameter becomes an exponent `p` in 0..2, stored as
`CKPSC = 5 + p`. Zero selects the undivided 480 MHz count clock. The period
counts default becomes 2000, which is the number of duty steps the converter
actually has. The compare grid in `pwm.c` is removed entirely, because every
count is now a real tick.

The reserved settings become **unreachable** rather than merely rejected: with
the parameter as an exponent starting at DIV1, there is no value an operator can
enter that selects a setting the part does not implement, and an unset or zeroed
parameter lands on the correct one.

The compare and period minimums are corrected to the values RM0433 gives for the
implemented settings (3, 2, 1 counts at CKPSC 5, 6, 7). The previous `0x60` is
the figure for CKPSC 0..4, where one register count is 1/32 of a kernel period —
the reserved settings' scaling.

The reversal is recorded here rather than made quietly, because a comment that
emphatic will otherwise be restored by the next person who reads the reference
manual and sees CKPSC 5 in the register.

## Why this is behaviour-neutral

Timer A ran at an effective 480 MHz over 2000 coarse counts before, and does so
again. Working the compare arithmetic through, the new values are exactly 1/32 of
the old ones — which is precisely the part the hardware was using:

| | before (`CKPSC = 0`) | after (`CKPSC = 5`) |
|---|---|---|
| nominal count clock | 15.36 GHz | 480 MHz |
| period register | 64000 | 2000 |
| effective counts per period | 2000 | 2000 |
| leading compare | `32000 - 32·floor(W/2)` | `1000 - floor(W/2)` |
| trailing compare | `32000 + 32·ceil(W/2)` | `1000 + ceil(W/2)` |
| switching frequency | 240.000 kHz | 240.000 kHz |
| sample rate | 7.500 kHz | 7.500 kHz |
| loop rate | 1.875 kHz | 1.875 kHz |

The one intentional difference is the CONVST high time, previously a count that
happened to mean 2.08 µs and now specified as 1 µs. The AD7606C samples on the
rising edge, which is unchanged, and both values are far above its minimum.

## This rests on an inference

That the two configurations are behaviourally identical follows from the
reference manual's clock formula extended to the reserved setting, combined with
the measurement that the fine compare bits are inert. It is consistent with the
switching frequency that was measured, but it is **inference about reserved
silicon, not a documented guarantee**.

That is why this change was sequenced first and alone, and why
`docs/procedures/duty-resolution-hardware-verification.md` exists: the checkpoint
after flashing it tests exactly this claim before anything is layered on top.

## Consequences

- The configuration can be reasoned about. The period counts value is the number
  of duty steps, and `timebase_config.h` says so.
- The ADC divider had to move. On the clock divider it was confined to powers of
  two and, with the period now 32x smaller, was about to run out of range. It now
  lives on the CONVST timer's period register and is any integer in 1..128.
- The clock divider exponent's non-zero range is implemented and validated but
  unused. No configuration in scope wants a divided count clock at these
  switching frequencies.
- Parameters were renamed on both cores. This was free only because parameter
  persistence to flash is not enabled; once it is, the same change would need a
  migration.
- `timebase.c` and its host harness exist largely so that this reasoning is
  checkable rather than re-argued: 88,000 checks over the register encoding, the
  achieved frequencies, the rejection behaviour and the register limits.

## Alternatives rejected

**Leave it alone.** The status quo works — the converter switches at 240 kHz. But
it works for a reason nobody can read off the configuration, the duty resolution
is a factor of 32 from what the numbers say, and the duty modulator that follows
depends on knowing the real quantum. Leaving it would have meant building the
modulator on top of a number known to be wrong.

**Keep `CKPSC = 0` and fix only the comment.** Cheaper, and it keeps the
behaviour bit-identical with no inference required. Rejected because the
parameter would still accept reserved values, a zeroed parameter block would
still select one, and the period register would still not mean duty steps — the
comment would be describing a trap rather than removing it.

**Set the divider correctly and accept the frequency change.** This is what the
old comment warns against, and it is genuinely wrong: it divides the switching
frequency, the sample rate and the loop rate by 32 in one step. The period has to
move with the divider, which is exactly what this decision does.
