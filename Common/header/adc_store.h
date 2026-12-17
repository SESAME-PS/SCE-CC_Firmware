/*
 * adc_store.h
 *
 * Layout of the ADC sample store, shared by both cores.
 * Spec: Documents_Tools/specs/Done/adc_sdram_storage/adc_sdram_storage.md
 *
 *   AXI SRAM 0x2407C000 (16 KB)  ping-pong of 2 x 250 readings + control area
 *   SDRAM    0xC0000000 (1 MB)   CM4 general .sdram
 *   SDRAM    0xC0100000 (1 MB)   CM7 general .sdram
 *   SDRAM    0xC0200000 (6 MB)   ring of 768 slots, one 250-reading block each
 *
 * CM7 decodes each reading into the ping-pong; MDMA copies every full half into
 * the next SDRAM slot. CM4 reads live samples from the ping-pong and (later)
 * blocks from the ring.
 *
 * Rules:
 *   - Publish data first, then a DMB, then the index; trust only published indices.
 *   - The slot at ctrl.write_slot may be mid-copy: readable history is the
 *     ADC_STORE_SLOTS - 1 slots before it (oldest one is overwritten next).
 *   - Control-area fields are 32-bit, single writer each (see shared_data.h).
 *   - Caches are off. If the D-cache is ever enabled, the AXI region and the
 *     SDRAM must stay non-cacheable on CM7 (MPU), or be maintained explicitly.
 */

#ifndef ADC_STORE_H_
#define ADC_STORE_H_

#include <stdint.h>

/* Sizes. ADC_STORE_CHANNELS is tied to ADC_CHANNELS by a static assert in each
 * core's ADC code (this header stays free of application_config.h). */
#define ADC_STORE_CHANNELS          8u
#define ADC_STORE_READINGS          250u        /* readings per block / ping-pong half */
#define ADC_STORE_HALVES            2u
#define ADC_STORE_LIVE_ROWS         (ADC_STORE_HALVES * ADC_STORE_READINGS)

/* Fixed addresses, identical for both cores; the linker scripts assert them. */
#define ADC_STORE_AXI_BASE          0x2407C000u
#define ADC_STORE_AXI_SIZE          0x00004000u /* 16 KB */
#define ADC_STORE_RING_BASE         0xC0200000u
#define ADC_STORE_RING_SIZE         0x00600000u /* 6 MB */
#define ADC_STORE_SLOT_SIZE         0x00002000u /* 8 KB */
#define ADC_STORE_SLOTS             (ADC_STORE_RING_SIZE / ADC_STORE_SLOT_SIZE)

#define ADC_STORE_BLOCK_MAGIC       0x42434441u /* "ADCB" in memory order */
#define HSEM_ID_ADC_BLOCK           2u          /* released by CM7 after each block (0 is the boot semaphore) */
#define ADC_STORE_CTRL_MAGIC        0x4C525443u /* "CTRL" in memory order */
#define ADC_STORE_VERSION           1u

/* One reading: every channel at one sample instant, decoded signed counts. */
typedef struct
{
    int32_t ch[ADC_STORE_CHANNELS];
} adc_reading_t;

/* Slot header flags. */
#define ADC_BLOCK_FLAG_OVERRUN      (1u << 0)   /* blocks were dropped just before this one */
#define ADC_BLOCK_FLAG_CONFIG       (1u << 1)   /* the AD7606C was reconfigured during this block */
#define ADC_BLOCK_FLAG_TRIGGER      (1u << 2)   /* reserved: capture trigger in this block */
#define ADC_BLOCK_FLAG_INTERLOCK    (1u << 3)   /* reserved: interlock trip in this block */

/* Header at the start of every SDRAM slot (64 bytes). Written once the block's
 * data has landed, before the write index moves. */
typedef struct
{
    uint32_t magic;             /* ADC_STORE_BLOCK_MAGIC */
    uint16_t version;           /* ADC_STORE_VERSION */
    uint16_t flags;             /* ADC_BLOCK_FLAG_* */
    uint32_t sequence;          /* block number since boot */
    uint16_t readings;          /* ADC_STORE_READINGS */
    uint16_t channels;          /* ADC_STORE_CHANNELS */
    uint64_t first_sample;      /* absolute sample number of reading 0 = sequence * readings */
    uint64_t timestamp;         /* CM7 cycle count at the block's last reading */
    float    rate_hz;           /* sample rate (SHARED.adc_frequency) */
    uint32_t config_count;      /* ADC_CONFIG_COUNT: which AD7606C ranges apply */
    uint32_t overrun_total;     /* blocks dropped since boot */
    uint8_t  reserved[20];      /* 0 */
} adc_block_header_t;

/* One SDRAM slot: header, one block of readings, padding to the slot size. */
typedef struct
{
    adc_block_header_t header;
    adc_reading_t      data[ADC_STORE_READINGS];
    uint8_t            pad[ADC_STORE_SLOT_SIZE - sizeof(adc_block_header_t)
                           - ADC_STORE_READINGS * sizeof(adc_reading_t)];
} adc_slot_t;

/* Store state (adc_store_ctrl_t.state). */
typedef enum
{
    adc_store_state_STOPPED   = 0,      /* not started yet */
    adc_store_state_RUNNING   = 1,      /* copying every block */
    adc_store_state_FROZEN    = 2,      /* copies stopped; the ring holds the history */
    adc_store_state_ARMED     = 3,      /* reserved: capture engine */
    adc_store_state_TRIGGERED = 4,      /* reserved: capture engine */

    adc_store_state_dummy     = 0xFFFFFFFF
} adc_store_state_t;

/* Command from CM4 (adc_store_ctrl_t.command); CM7 clears it when done. */
typedef enum
{
    adc_store_command_NONE   = 0,
    adc_store_command_FREEZE = 1,       /* stop copying at the next block boundary */
    adc_store_command_REARM  = 2,       /* resume copying at the next block boundary */
    adc_store_command_TEST_OVERRUN = 3, /* test only (ADC_STORE_TEST_OVERRUN): make the next copy long */

    adc_store_command_dummy  = 0xFFFFFFFF
} adc_store_command_t;

/* Control area, after the ping-pong. All fields 32-bit (no tearing). */
typedef struct
{
    uint32_t magic;             /* ADC_STORE_CTRL_MAGIC once CM7 has initialised the store */
    uint32_t version;           /* ADC_STORE_VERSION */
    uint32_t live_count;        /* CM7: readings since boot (wraps at 2^32) */
    uint32_t live_pos;          /* CM7: newest complete ping-pong row, 0..ADC_STORE_LIVE_ROWS-1 */
    uint32_t write_slot;        /* CM7: next SDRAM slot to fill */
    uint32_t blocks_written;    /* CM7: blocks completed since boot */
    uint32_t blocks_dropped;    /* CM7: blocks lost (copy busy); frozen blocks show as gaps */
    uint32_t mdma_errors;       /* CM7: MDMA transfer errors */
    uint32_t state;             /* CM7: adc_store_state_t */
    uint32_t command;           /* CM4: adc_store_command_t */
    uint32_t mode;              /* reserved: capture mode */
    uint32_t trig_channel;      /* reserved: trigger channel */
    float    trig_level;        /* reserved: trigger level, counts */
    uint32_t trig_edge;         /* reserved: trigger edge */
    uint32_t pre_blocks;        /* reserved: blocks kept before the trigger */
    uint32_t post_blocks;       /* reserved: blocks recorded after the trigger */
    uint32_t trig_block;        /* reserved: block holding the trigger */
    uint32_t trig_offset;       /* reserved: trigger reading within that block */
    uint32_t stream_read_slot;  /* reserved: CM4 stream consumer position */
    uint32_t copy_cycles_last;  /* CM7: last block copy, start to completion, CM7 cycles */
    uint32_t copy_cycles_max;   /* CM7: longest block copy since boot, CM7 cycles */
    uint32_t reserved[11];      /* 0; keeps the area 128 bytes */
} adc_store_ctrl_t;

/* Everything in the shared AXI region. */
typedef struct
{
    adc_reading_t    pingpong[ADC_STORE_HALVES][ADC_STORE_READINGS];
    adc_store_ctrl_t ctrl;
} adc_store_axi_t;

_Static_assert(sizeof(adc_reading_t) == 32u, "a reading is 8 x int32");
_Static_assert(sizeof(adc_block_header_t) == 64u, "slot header must be 64 bytes");
_Static_assert(sizeof(adc_slot_t) == ADC_STORE_SLOT_SIZE, "slot must fill its size exactly");
_Static_assert(ADC_STORE_SLOTS == 768u, "6 MB / 8 KB");
_Static_assert(sizeof(adc_store_ctrl_t) == 128u, "control area size");
_Static_assert(sizeof(adc_store_axi_t) <= ADC_STORE_AXI_SIZE, "AXI region too small");

/* The shared AXI block (Common/Src/adc_store.c, section .adc_store). */
extern volatile adc_store_axi_t ADC_STORE;

/* Zero the shared AXI block. CM4 calls it at boot, before CM7 is released, so
 * nothing reads a stale index from the previous run (the section is NOLOAD). */
void adc_store_clear(void);

/* The SDRAM ring. */
#define ADC_STORE_RING  ((volatile adc_slot_t *)ADC_STORE_RING_BASE)

#endif /* ADC_STORE_H_ */
