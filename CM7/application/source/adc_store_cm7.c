/*
 * adc_store_cm7.c
 *
 * CM7 side of the ADC store (layout and rules: Common/header/adc_store.h).
 *
 * The ADC ISR (priority 1) fills the ping-pong in AXI SRAM. When a half is full,
 * adc_store_block_full() writes its header and starts one MDMA copy into the
 * next SDRAM slot. MDMA_IRQHandler (priority 3) then publishes the slot.
 *
 * Each copy is started with direct register writes, not with HAL_MDMA_Start_IT:
 * the HAL path cost about 300 cycles in the ADC interrupt.
 *
 * Test of the drop path: write 1 into m_copy_busy over SWD, then 0.
 */

#include "adc_store_cm7.h"

#include <stdbool.h>

#include "stm32h7xx_hal.h"
#include "adc_store.h"
#include "shared_data.h"

#define MDMA_CH             MDMA_Channel0
#define MDMA_IRQ_PRIORITY   3u      /* below modulator (0), ADC (1), SPI (2) */
#define MDMA_CLEAR_ALL      (MDMA_CIFCR_CTEIF | MDMA_CIFCR_CCTCIF | MDMA_CIFCR_CBRTIF | \
                             MDMA_CIFCR_CBTIF | MDMA_CIFCR_CLTCIF)
#define STORE               ADC_STORE.ctrl

/* DWT Lock Access Register (see isr_profile.c). */
#define DWT_LAR_ADDR        (*(volatile uint32_t *)(DWT_BASE + 0xFB0UL))
#define DWT_LAR_UNLOCK      0xC5ACCE55UL

static volatile bool m_copy_busy;       /* a copy runs; the MDMA interrupt clears it last */
static uint32_t      m_copy_start;      /* DWT->CYCCNT at the start of the copy */
static uint32_t      m_sequence;        /* number of the next block */

void adc_store_start(void)
{
    __HAL_RCC_MDMA_CLK_ENABLE();
    __HAL_RCC_HSEM_CLK_ENABLE();

    // The copy time needs the cycle counter.
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT_LAR_ADDR      = DWT_LAR_UNLOCK;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;

    // Software-triggered block transfer, word by word (single beats: no burst
    // boundary rules to respect), AXI SRAM -> SDRAM. Set up once.
    MDMA_HandleTypeDef mdma = {
        .Instance = MDMA_CH,
        .Init = {
            .Request              = MDMA_REQUEST_SW,
            .TransferTriggerMode  = MDMA_BLOCK_TRANSFER,
            .Priority             = MDMA_PRIORITY_LOW,
            .Endianness           = MDMA_LITTLE_ENDIANNESS_PRESERVE,
            .SourceInc            = MDMA_SRC_INC_WORD,
            .DestinationInc       = MDMA_DEST_INC_WORD,
            .SourceDataSize       = MDMA_SRC_DATASIZE_WORD,
            .DestDataSize         = MDMA_DEST_DATASIZE_WORD,
            .DataAlignment        = MDMA_DATAALIGN_PACKENABLE,
            .BufferTransferLength = 128u,
            .SourceBurst          = MDMA_SOURCE_BURST_SINGLE,
            .DestBurst            = MDMA_DEST_BURST_SINGLE,
        },
    };
    (void)HAL_MDMA_Init(&mdma);

    HAL_NVIC_SetPriority(MDMA_IRQn, MDMA_IRQ_PRIORITY, 0u);
    HAL_NVIC_EnableIRQ(MDMA_IRQn);

    adc_store_clear();
    STORE.state = adc_store_state_RUNNING;
}

void adc_store_block_full(uint32_t half)
{
    // Every block takes a number, so a dropped or frozen block shows as a gap.
    const uint32_t sequence = m_sequence++;

    // Frozen: the ring keeps its history.
    if (STORE.freeze != 0u)
    {
        STORE.state = adc_store_state_FROZEN;
        return;
    }
    STORE.state = adc_store_state_RUNNING;

    // The previous copy still runs: drop this block, never wait.
    if (m_copy_busy)
    {
        STORE.blocks_dropped++;
        return;
    }

    volatile adc_block_t *block = &ADC_STORE.half[half];
    block->header.magic          = ADC_STORE_BLOCK_MAGIC;
    block->header.sequence       = sequence;
    block->header.first_sample   = (uint64_t)sequence * ADC_STORE_READINGS;
    block->header.rate_hz        = SHARED.adc_frequency;
    block->header.config_count   = SHARED.adc_config_count;
    block->header.blocks_dropped = STORE.blocks_dropped;
    __DMB();                                            // the block is complete before MDMA reads it

    m_copy_busy  = true;
    m_copy_start = DWT->CYCCNT;
    MDMA_CH->CIFCR  = MDMA_CLEAR_ALL;
    MDMA_CH->CBNDTR = sizeof(adc_block_t);              // one block, no repeat
    MDMA_CH->CSAR   = (uint32_t)block;
    MDMA_CH->CDAR   = (uint32_t)adc_store_slot(STORE.write_slot);
    MDMA_CH->CCR   |= MDMA_CCR_TEIE | MDMA_CCR_CTCIE | MDMA_CCR_EN;
    MDMA_CH->CCR   |= MDMA_CCR_SWRQ;                    // software request: go
}

/* The copy is complete, or it failed. */
void MDMA_IRQHandler(void)
{
    const bool failed = (MDMA_CH->CISR & MDMA_CISR_TEIF) != 0u;
    MDMA_CH->CIFCR = MDMA_CLEAR_ALL;

    if (failed)
    {
        // The slot is not published; the next block uses it again.
        MDMA_CH->CCR &= ~MDMA_CCR_EN;
        STORE.mdma_errors++;
        STORE.blocks_dropped++;
    }
    else
    {
        const uint32_t cycles = DWT->CYCCNT - m_copy_start;
        STORE.copy_cycles_last = cycles;
        if (cycles > STORE.copy_cycles_max)
        {
            STORE.copy_cycles_max = cycles;
        }

        // Publish the slot, then wake the block consumer on CM4.
        __DMB();
        STORE.write_slot = (STORE.write_slot + 1u) % ADC_STORE_SLOTS;
        STORE.blocks_written++;
        if (HAL_HSEM_FastTake(HSEM_ID_ADC_BLOCK) == HAL_OK)
        {
            HAL_HSEM_Release(HSEM_ID_ADC_BLOCK, 0u);
        }
    }

    m_copy_busy = false;
}
