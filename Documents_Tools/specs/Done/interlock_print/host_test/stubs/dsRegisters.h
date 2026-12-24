/* Host stub: only the registers that interlock_text.c reads. */
#pragma once
#include <stdint.h>
typedef struct { struct { uint32_t INTERLOCKS, FIRST_INTERLOCK, SECOND_INTERLOCK, WARNINGS,
                 FIRST_INTERLOCK_TIME, SECOND_INTERLOCK_TIME; } byName; } regs_stub_t;
extern regs_stub_t REGS;
