/* Host stub of Common/header/msp_fill.h (spec task_stack_sizing): fixed values. */
#ifndef MSP_FILL_H_
#define MSP_FILL_H_
#include <stdint.h>
static inline uint32_t msp_free_bytes(void) { return 640u; }
static inline uint32_t msp_size_bytes(void) { return 1024u; }
#endif
