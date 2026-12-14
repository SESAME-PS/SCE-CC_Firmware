/*
 * msp_fill.h
 *
 * Fill pattern for the main stack (MSP), to measure its highest use
 * (spec task_stack_sizing, TS5). The interrupts use the MSP on both cores;
 * CM7 also runs main() on it.
 *
 * The MSP area is the _Min_Stack_Size bytes below _estack (linker script).
 * msp_fill() writes MSP_FILL_WORD from the bottom of that area up to just
 * below the current stack pointer. Call it once, at the start of main().
 * msp_free_bytes() counts the words that still hold the pattern, from the
 * bottom up: that is the lowest free MSP since the fill.
 * Documents_Tools/specs/Done/task_stack_sizing/msp.sh reads the same value over SWD.
 */

#ifndef MSP_FILL_H_
#define MSP_FILL_H_

#include <stdint.h>

#define MSP_FILL_WORD       0xA5A5A5A5u
#define MSP_FILL_GAP_BYTES  64u     // keep the frame of main() and of this function

extern uint32_t _estack;            // linker symbols: use their addresses only
extern uint32_t _Min_Stack_Size;

static inline uint32_t *msp_bottom(void)
{
    return (uint32_t *)((uint32_t)&_estack - (uint32_t)&_Min_Stack_Size);
}

static inline uint32_t msp_size_bytes(void)
{
    return (uint32_t)&_Min_Stack_Size;
}

static inline void msp_fill(void)
{
    uint32_t sp;
    __asm volatile ("mov %0, sp" : "=r" (sp));
    uint32_t *end = (uint32_t *)((sp - MSP_FILL_GAP_BYTES) & ~3u);

    for (uint32_t *p = msp_bottom(); p < end; p++)
    {
        *p = MSP_FILL_WORD;
    }
}

static inline uint32_t msp_free_bytes(void)
{
    const uint32_t *p   = msp_bottom();
    const uint32_t *top = (const uint32_t *)&_estack;
    uint32_t free_words = 0;

    // Count the pattern words from the bottom; the first other word is the highest use.
    while ((p < top) && (*p == MSP_FILL_WORD))
    {
        free_words++;
        p++;
    }
    return free_words * 4u;
}

#endif /* MSP_FILL_H_ */
