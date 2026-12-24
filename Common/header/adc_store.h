/*
 * adc_store.h
 *
 * Layout of the ADC store, shared by both cores: each ADC reading, with the
 * voltage-loop values at that reading.
 * Specs: Documents_Tools/specs/Done/adc_sdram_storage/adc_sdram_storage.md
 *        Documents_Tools/specs/Pending/regulation_store/regulation_store.md
 *        Documents_Tools/specs/Pending/udp_streaming/udp_streaming.md (D16: the live ring of 8 blocks)
 *
 *   AXI SRAM 0x24060000 (128 KB)  live ring of 8 blocks + control area
 *   SDRAM    0xC0000000 (512 KB)  CM4 general .sdram
 *   SDRAM    0xC0080000 (7.5 MB)  ring of 480 slots, one block each (2.5 s at 48 kHz)
 *
 * A block is a header and 250 rows. CM7 fills the blocks of the live ring in
 * turn. When a block is full, MDMA copies it, header included, into the next
 * SDRAM slot, while CM7 fills the next block of the live ring. A row stays in
 * the live ring for ADC_STORE_LIVE_ROWS readings (41.7 ms at 48 kHz): the
 * stream reads it there (adc_stream.c on CM4).
 *
 * Rules:
 *   - Publish data first, then a DMB, then the index; trust only published indices.
 *   - The slot at ctrl.write_slot may be mid-copy: readable history is the
 *     ADC_STORE_SLOTS - 1 slots before it.
 *   - live_pos is published before the loop runs: the loop values of the newest
 *     row can still be old. Read them from the row before it.
 *   - Control-area fields are 32-bit, single writer each (see shared_data.h).
 *   - Caches are off. If the D-cache is ever enabled, the AXI region and the
 *     SDRAM must stay non-cacheable on CM7 (MPU), or be maintained explicitly.
 */

#ifndef ADC_STORE_H_
#define ADC_STORE_H_

#include <stdint.h>

/* Sizes. ADC_STORE_CHANNELS is tied to ADC_CHANNELS by a static assert in each
 * core's ADC code (this header stays free of application_config.h). */
#define ADC_STORE_CHANNELS      8u
#define ADC_STORE_READINGS      250u        /* rows in a block */
#define ADC_STORE_LIVE_BLOCKS   8u          /* blocks in the live ring (AXI SRAM); the SDRAM ring has ADC_STORE_SLOTS */
#define ADC_STORE_LIVE_ROWS     (ADC_STORE_LIVE_BLOCKS * ADC_STORE_READINGS)   /* rows in the live ring */
/* Window of the CM4 live readers (REGS.ADC mean, calibration, ADC_AVERAGE_SAMPLES
 * limit): 500 rows, as before the live ring had 8 blocks. The window stays far
 * from the oldest rows, which CM7 writes again while a reader reads. */
#define ADC_STORE_READER_ROWS   500u

/* Fixed addresses, identical for both cores; the linker scripts assert them. */
#define ADC_STORE_AXI_BASE      0x24060000u
#define ADC_STORE_AXI_SIZE      0x00020000u /* 128 KB */
#define ADC_STORE_RING_BASE     0xC0080000u
#define ADC_STORE_RING_SIZE     0x00780000u /* 7.5 MB */
#define ADC_STORE_SLOT_SIZE     0x00004000u /* 16 KB */
#define ADC_STORE_SLOTS         (ADC_STORE_RING_SIZE / ADC_STORE_SLOT_SIZE)

#define ADC_STORE_BLOCK_MAGIC   0x32434441u /* "ADC2" in memory order */
#define HSEM_ID_ADC_BLOCK       2u          /* released by CM7 after each block (0 is the boot semaphore) */

/* Row flags (loop_values_t.flags). */
#define ROW_FLAG_REGULATION     (1u << 0)   /* regulation sample: the loop ran on this reading */
#define ROW_FLAG_LOOP_ON        (1u << 1)   /* the loop is on */
#define ROW_FLAG_DUTY_MIN       (1u << 2)   /* the duty is at its lower limit */
#define ROW_FLAG_DUTY_MAX       (1u << 3)   /* the duty is at its upper limit */
#define ROW_REF_SOURCE_SHIFT    8u          /* source of vout_ref, 4 bits: 0 = V_PS_SETPOINT, */
#define ROW_REF_SOURCE_MASK     0xFu        /*   1..6 = waveform generator, the WAVEFORM_MODE */

/* Values of the voltage loop. vin and vout are new in each row. The other values
 * stay the same until the next regulation sample; they are 0 while the loop is off. */
typedef struct
{
    float    vin;               /* filtered DC link voltage at this reading, V */
    float    vout;              /* filtered output voltage at this reading, V */
    float    vout_ref;          /* setpoint, V; error = vout_ref - vout of the regulation sample */
    float    proportional;      /* duty term */
    float    integrator;        /* duty term, after the clamp */
    float    feedforward;       /* duty term, gain applied */
    float    duty;              /* duty written to the PWM */
    uint32_t flags;             /* ROW_FLAG_*, and the source of vout_ref */
} loop_values_t;

/* One row: every channel at one sample instant, and the loop values. */
typedef struct
{
    int32_t       ch[ADC_STORE_CHANNELS];   /* decoded signed counts */
    loop_values_t loop;
} adc_row_t;

/* Block header (64 bytes). CM7 writes it when the block is full. */
typedef struct
{
    uint32_t magic;             /* ADC_STORE_BLOCK_MAGIC */
    uint32_t sequence;          /* block number since boot; dropped and frozen blocks count too */
    uint64_t first_sample;      /* absolute sample number of row 0 = sequence * ADC_STORE_READINGS */
    float    rate_hz;           /* sample rate (SHARED.adc_frequency) */
    uint32_t config_count;      /* ADC_CONFIG_COUNT: which AD7606C ranges apply */
    uint32_t blocks_dropped;    /* blocks lost since boot, before this one */
    uint32_t reserved[9];       /* 0 */
} adc_block_header_t;

typedef struct
{
    adc_block_header_t header;
    adc_row_t          row[ADC_STORE_READINGS];
} adc_block_t;

typedef enum
{
    adc_store_state_STOPPED = 0,            /* not started yet */
    adc_store_state_RUNNING = 1,            /* copying every block */
    adc_store_state_FROZEN  = 2,            /* copies stopped; the ring holds the history */

    adc_store_state_dummy   = 0xFFFFFFFF
} adc_store_state_t;

/* Control area, after the live ring. */
typedef struct
{
    uint32_t live_count;        /* CM7: readings since boot (wraps at 2^32) */
    uint32_t live_pos;          /* CM7: newest complete reading, 0..ADC_STORE_LIVE_ROWS-1 */
    uint32_t write_slot;        /* CM7: next SDRAM slot to fill */
    uint32_t blocks_written;    /* CM7: blocks completed since boot */
    uint32_t blocks_dropped;    /* CM7: blocks lost (copy still running or failed) */
    uint32_t mdma_errors;       /* CM7: MDMA transfer errors */
    uint32_t copy_cycles_last;  /* CM7: last block copy, start to completion, CM7 cycles */
    uint32_t copy_cycles_max;   /* CM7: longest block copy since boot, CM7 cycles */
    uint32_t state;             /* CM7: adc_store_state_t */
    uint32_t freeze;            /* CM4: 1 = stop copying at the next block boundary, 0 = copy */
} adc_store_ctrl_t;

/* Everything in the shared AXI region. */
typedef struct
{
    adc_block_t      live[ADC_STORE_LIVE_BLOCKS];   /* the live ring; block b holds readings with (n / 250) % 8 == b */
    adc_store_ctrl_t ctrl;
} adc_store_axi_t;

_Static_assert(sizeof(adc_row_t) == 64u, "a row is 16 words");
_Static_assert(sizeof(adc_block_header_t) == 64u, "block header size");
_Static_assert(sizeof(adc_block_t) <= ADC_STORE_SLOT_SIZE, "a block must fit in its slot");
_Static_assert(sizeof(adc_store_axi_t) <= ADC_STORE_AXI_SIZE, "AXI region too small");
_Static_assert(ADC_STORE_READER_ROWS + ADC_STORE_READINGS <= ADC_STORE_LIVE_ROWS, "reader window too close to the oldest rows");

/* The shared AXI block (Common/Src/adc_store.c, section .adc_store). */
extern volatile adc_store_axi_t ADC_STORE;

/* Zero the shared AXI block. CM4 calls it at boot, before CM7 is released, so
 * nothing reads a stale index from the previous run (the section is NOLOAD). */
void adc_store_clear(void);

/* A block in the SDRAM ring. */
static inline volatile adc_block_t *adc_store_slot(uint32_t slot)
{
    return (volatile adc_block_t *)(ADC_STORE_RING_BASE + (slot * ADC_STORE_SLOT_SIZE));
}

/* A row of the live ring by its live position (0..ADC_STORE_LIVE_ROWS-1). */
static inline volatile adc_row_t *adc_live_row(uint32_t pos)
{
    return &ADC_STORE.live[pos / ADC_STORE_READINGS].row[pos % ADC_STORE_READINGS];
}

#endif /* ADC_STORE_H_ */
