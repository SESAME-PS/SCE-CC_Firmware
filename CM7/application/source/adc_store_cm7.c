/*
 * adc_store_cm7.c
 *
 * CM7 side of the ADC store (spec: Documents_Tools/specs/Done/adc_sdram_storage/adc_sdram_storage.md).
 *
 * The ADC ISR fills the ping-pong in AXI SRAM; at the end of each half it calls
 * adc_store_half_complete(), which starts a software-triggered MDMA copy of the
 * half into the next SDRAM slot. The MDMA-complete interrupt writes the slot
 * header, publishes the new write position and signals CM4 through a hardware
 * semaphore. Nothing here waits: a half that arrives while a copy is still
 * running, or while the store is frozen, is not copied.
 *
 * Contexts: adc_store_half_complete() runs in the ADC ISR (priority 1);
 * copy_complete() / copy_error() run in MDMA_IRQHandler (priority 3).
 * m_copy_busy is set by the first and cleared last by the second, so a new copy
 * never starts until the previous slot's header and write position are complete.
 *
 * HAL_MDMA_Init() configures the channel once; each copy is then started with a
 * few direct register writes (start_copy) and finished by our own interrupt
 * handler, instead of HAL_MDMA_Start_IT / HAL_MDMA_IRQHandler: the HAL path cost
 * about 300 cycles in the ADC interrupt.
 */

#include "adc_store_cm7.h"

#include <stdbool.h>
#include <string.h>

#include "stm32h7xx_hal.h"
#include "adc_store.h"
#include "shared_data.h"
#include "application_config.h"

#define ADC_STORE_MDMA_IRQ_PRIORITY     3u      /* below modulator (0), ADC (1), SPI (2) */
#define ADC_STORE_MDMA_CHANNEL          MDMA_Channel0
#define ADC_STORE_MDMA_CLEAR_ALL        (MDMA_CIFCR_CTEIF | MDMA_CIFCR_CCTCIF | MDMA_CIFCR_CBRTIF | \
                                         MDMA_CIFCR_CBTIF | MDMA_CIFCR_CLTCIF)
#define ADC_STORE_DMB()                 __asm volatile ("dmb 0xF" ::: "memory")

/* DWT Lock Access Register (see isr_profile.c). */
#define DWT_LAR_ADDR    (*(volatile uint32_t *)(DWT_BASE + 0xFB0UL))
#define DWT_LAR_UNLOCK  0xC5ACCE55UL

static MDMA_HandleTypeDef m_mdma;

#if ADC_STORE_TEST_OVERRUN
/* Test only. A forced long copy moves 8000 B from one fixed word to one fixed
 * word (no address increment, so it writes only the first word of the slot)
 * and repeats the block ADC_STORE_TEST_REPEATS times. At about 62 us for each
 * block, it runs for about 6 ms, longer than the 5.2 ms of one half. */
#define ADC_STORE_TEST_REPEATS  100u
static uint32_t      m_ctcr_normal;         /* channel CTCR as HAL_MDMA_Init() set it */
static bool          m_test_long_copy;      /* the next copy is the long test copy */
#endif

/* The copy in flight, captured when it was started (ADC ISR context). */
typedef struct
{
    uint32_t slot;          /* destination slot */
    uint32_t sequence;      /* block number of the half being copied */
    uint64_t timestamp;     /* CM7 cycles at the block's last reading */
    float    rate_hz;       /* sample rate at the block end */
    uint32_t config_count;  /* AD7606C configuration count at the block end */
    uint16_t flags;         /* ADC_BLOCK_FLAG_* for its header */
} copy_t;

static copy_t            m_copy;
static uint32_t          m_copy_start;      /* DWT->CYCCNT when the copy in flight was started */
static uint32_t          m_copy_max;        /* longest copy since boot, cycles */
static volatile bool     m_copy_busy;       /* a copy is running; cleared last by the MDMA callbacks */
static uint32_t          m_sequence;        /* next block number (counts dropped and frozen blocks too) */
static uint32_t          m_write_slot;      /* next slot to fill */
static uint32_t          m_blocks_written;
static uint32_t          m_blocks_dropped;
static uint32_t          m_mdma_errors;
static bool              m_frozen;
static bool              m_overrun_pending; /* a block was dropped since the last header */
static uint32_t          m_last_config;     /* config count at the previous block end */
static uint32_t          m_cycles_last;     /* DWT->CYCCNT at the previous block end */
static uint32_t          m_cycles_high;     /* upper 32 bits of the extended cycle count */

/* ------------------------------------------------------------------------ */

/* Make sure the cycle counter runs (isr_profile_init() does the same when
 * profiling is compiled in). It is never reset here. */
static void cycle_counter_enable(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT_LAR_ADDR      = DWT_LAR_UNLOCK;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;
}

/* 64-bit cycle count, extended at each block end. Block ends are 5 ms apart,
 * far below the counter's 8.9 s wrap. */
static uint64_t cycles64(void)
{
    const uint32_t now = DWT->CYCCNT;
    if (now < m_cycles_last)
    {
        m_cycles_high++;
    }
    m_cycles_last = now;
    return ((uint64_t)m_cycles_high << 32) | now;
}

static void publish_counters(void)
{
    ADC_STORE.ctrl.blocks_dropped = m_blocks_dropped;
    ADC_STORE.ctrl.mdma_errors    = m_mdma_errors;
}

/* Header of the slot just filled, then the new write position, then the CM4
 * signal - in that order (adc_store.h publishing rule). */
static void copy_complete(void)
{
    volatile adc_block_header_t *h = &ADC_STORE_RING[m_copy.slot].header;

    // Copy time, start to this interrupt (wraps safely in 32 bits).
    const uint32_t cycles = DWT->CYCCNT - m_copy_start;
    if (cycles > m_copy_max)
    {
        m_copy_max = cycles;
    }
    ADC_STORE.ctrl.copy_cycles_last = cycles;
    ADC_STORE.ctrl.copy_cycles_max  = m_copy_max;

    h->magic         = ADC_STORE_BLOCK_MAGIC;
    h->version       = ADC_STORE_VERSION;
    h->flags         = m_copy.flags;
    h->sequence      = m_copy.sequence;
    h->readings      = ADC_STORE_READINGS;
    h->channels      = ADC_STORE_CHANNELS;
    h->first_sample  = (uint64_t)m_copy.sequence * ADC_STORE_READINGS;
    h->timestamp     = m_copy.timestamp;
    h->rate_hz       = m_copy.rate_hz;
    h->config_count  = m_copy.config_count;
    h->overrun_total = m_blocks_dropped;
    for (uint32_t i = 0u; i < sizeof(h->reserved); i++)
    {
        h->reserved[i] = 0u;
    }

    ADC_STORE_DMB();
    m_write_slot = (m_write_slot + 1u) % ADC_STORE_SLOTS;
    m_blocks_written++;
    ADC_STORE.ctrl.write_slot     = m_write_slot;
    ADC_STORE.ctrl.blocks_written = m_blocks_written;

    // Wake CM4's block consumer (later spec); harmless while it isn't listening.
    if (HAL_HSEM_FastTake(HSEM_ID_ADC_BLOCK) == HAL_OK)
    {
        HAL_HSEM_Release(HSEM_ID_ADC_BLOCK, 0u);
    }

    m_copy_busy = false;
}

/* A failed copy: the slot keeps whatever it held and is not published. */
static void copy_error(void)
{
    m_mdma_errors++;
    m_overrun_pending = true;
    publish_counters();
    m_copy_busy = false;
}

/* Our channel's interrupt: an error, or the whole block copied. */
void MDMA_IRQHandler(void)
{
    MDMA_Channel_TypeDef *ch  = ADC_STORE_MDMA_CHANNEL;
    const uint32_t        isr = ch->CISR;

    if (isr & MDMA_CISR_TEIF)
    {
        ch->CIFCR = ADC_STORE_MDMA_CLEAR_ALL;
        ch->CCR  &= ~MDMA_CCR_EN;
        copy_error();
    }
    else if (isr & MDMA_CISR_CTCIF)
    {
        ch->CIFCR = ADC_STORE_MDMA_CLEAR_ALL;
        copy_complete();
    }
}

/* Start one block copy on the pre-configured channel: clear old flags, set
 * length and addresses, enable the two interrupts, enable, request. */
static void start_copy(uint32_t src, uint32_t dst, uint32_t bytes)
{
    MDMA_Channel_TypeDef *ch = ADC_STORE_MDMA_CHANNEL;

    ch->CIFCR  = ADC_STORE_MDMA_CLEAR_ALL;
#if ADC_STORE_TEST_OVERRUN
    // Test copy: repeated block mode, fixed addresses, no address update.
    if (m_test_long_copy)
    {
        m_test_long_copy = false;
        ch->CTCR   = (m_ctcr_normal & ~(MDMA_CTCR_TRGM | MDMA_CTCR_SINC | MDMA_CTCR_DINC)) | MDMA_CTCR_TRGM_1;
        ch->CBRUR  = 0u;
        ch->CBNDTR = (bytes & MDMA_CBNDTR_BNDT) | ((ADC_STORE_TEST_REPEATS - 1u) << MDMA_CBNDTR_BRC_Pos);
    }
    else
    {
        ch->CTCR   = m_ctcr_normal;
        ch->CBNDTR = bytes & MDMA_CBNDTR_BNDT;      // one block, no repeat
    }
#else
    ch->CBNDTR = bytes & MDMA_CBNDTR_BNDT;          // one block, no repeat
#endif
    ch->CSAR   = src;
    ch->CDAR   = dst;
    ch->CCR   |= MDMA_CCR_TEIE | MDMA_CCR_CTCIE | MDMA_CCR_EN;
    ch->CCR   |= MDMA_CCR_SWRQ;                     // software request: go
}

/* ------------------------------------------------------------------------ */

void adc_store_start(void)
{
    __HAL_RCC_MDMA_CLK_ENABLE();
    __HAL_RCC_HSEM_CLK_ENABLE();
    cycle_counter_enable();

    // Software-triggered block transfer, word by word (single beats: no burst
    // boundary rules to respect), AXI SRAM -> SDRAM, lowest MDMA priority.
    m_mdma.Instance                      = ADC_STORE_MDMA_CHANNEL;
    m_mdma.Init.Request                  = MDMA_REQUEST_SW;
    m_mdma.Init.TransferTriggerMode      = MDMA_BLOCK_TRANSFER;
    m_mdma.Init.Priority                 = MDMA_PRIORITY_LOW;
    m_mdma.Init.Endianness               = MDMA_LITTLE_ENDIANNESS_PRESERVE;
    m_mdma.Init.SourceInc                = MDMA_SRC_INC_WORD;
    m_mdma.Init.DestinationInc           = MDMA_DEST_INC_WORD;
    m_mdma.Init.SourceDataSize           = MDMA_SRC_DATASIZE_WORD;
    m_mdma.Init.DestDataSize             = MDMA_DEST_DATASIZE_WORD;
    m_mdma.Init.DataAlignment            = MDMA_DATAALIGN_PACKENABLE;
    m_mdma.Init.BufferTransferLength     = 128u;
    m_mdma.Init.SourceBurst              = MDMA_SOURCE_BURST_SINGLE;
    m_mdma.Init.DestBurst                = MDMA_DEST_BURST_SINGLE;
    m_mdma.Init.SourceBlockAddressOffset = 0;
    m_mdma.Init.DestBlockAddressOffset   = 0;
    (void)HAL_MDMA_Init(&m_mdma);                   // channel set-up only; copies use start_copy()
#if ADC_STORE_TEST_OVERRUN
    m_ctcr_normal    = ADC_STORE_MDMA_CHANNEL->CTCR;
    m_test_long_copy = false;
#endif

    HAL_NVIC_SetPriority(MDMA_IRQn, ADC_STORE_MDMA_IRQ_PRIORITY, 0u);
    HAL_NVIC_EnableIRQ(MDMA_IRQn);

    // State, then the control area; the magic goes last so CM4 sees a complete area.
    m_copy_busy       = false;
    m_sequence        = 0u;
    m_write_slot      = 0u;
    m_blocks_written  = 0u;
    m_blocks_dropped  = 0u;
    m_mdma_errors     = 0u;
    m_frozen          = false;
    m_overrun_pending = false;
    m_last_config     = SHARED.adc_config_count;
    m_cycles_last     = DWT->CYCCNT;
    m_cycles_high     = 0u;
    m_copy_max        = 0u;

    memset((void *)ADC_STORE.pingpong, 0, sizeof(ADC_STORE.pingpong));
    ADC_STORE.ctrl.version        = ADC_STORE_VERSION;
    ADC_STORE.ctrl.live_count     = 0u;
    ADC_STORE.ctrl.live_pos       = 0u;
    ADC_STORE.ctrl.write_slot     = 0u;
    ADC_STORE.ctrl.blocks_written = 0u;
    ADC_STORE.ctrl.command        = adc_store_command_NONE;
    publish_counters();
    ADC_STORE.ctrl.state          = adc_store_state_RUNNING;
    ADC_STORE_DMB();
    ADC_STORE.ctrl.magic          = ADC_STORE_CTRL_MAGIC;
}

void adc_store_half_complete(uint32_t half)
{
    const uint32_t sequence = m_sequence++;
    const uint64_t now      = cycles64();
    const uint32_t config   = SHARED.adc_config_count;
    const bool     config_changed = (config != m_last_config);
    m_last_config = config;

    // Commands from CM4, applied at this block boundary.
    const uint32_t command = ADC_STORE.ctrl.command;
    if (command == adc_store_command_FREEZE)
    {
        m_frozen = true;
        ADC_STORE.ctrl.state   = adc_store_state_FROZEN;
        ADC_STORE.ctrl.command = adc_store_command_NONE;
    }
    else if (command == adc_store_command_REARM)
    {
        m_frozen = false;
        ADC_STORE.ctrl.state   = adc_store_state_RUNNING;
        ADC_STORE.ctrl.command = adc_store_command_NONE;
    }
#if ADC_STORE_TEST_OVERRUN
    else if (command == adc_store_command_TEST_OVERRUN)
    {
        // The copy started at this boundary is the long one; the next block drops.
        m_test_long_copy = true;
        ADC_STORE.ctrl.command = adc_store_command_NONE;
    }
#endif

    // Frozen: the ring keeps its history; the sequence still counts, so the
    // gap shows in the headers after re-arm.
    if (m_frozen)
    {
        return;
    }

    // Previous copy still running: drop this block, never wait.
    if (m_copy_busy)
    {
        m_blocks_dropped++;
        m_overrun_pending = true;
        publish_counters();
        return;
    }

    m_copy.slot         = m_write_slot;
    m_copy.sequence     = sequence;
    m_copy.timestamp    = now;
    m_copy.rate_hz      = SHARED.adc_frequency;
    m_copy.config_count = config;
    m_copy.flags        = (uint16_t)((m_overrun_pending ? ADC_BLOCK_FLAG_OVERRUN : 0u) |
                                     (config_changed    ? ADC_BLOCK_FLAG_CONFIG  : 0u));
    m_overrun_pending   = false;
    m_copy_busy         = true;
    m_copy_start        = DWT->CYCCNT;

    start_copy((uint32_t)&ADC_STORE.pingpong[half][0],
               (uint32_t)&ADC_STORE_RING[m_copy.slot].data[0],
               ADC_STORE_READINGS * sizeof(adc_reading_t));
}
