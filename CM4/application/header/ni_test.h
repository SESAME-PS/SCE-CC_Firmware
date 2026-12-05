/*
 * ni_test.h
 *
 * Test build of the STM32Hxx network driver (switch NI_TEST in
 * application_config.h). It counts the driver events and makes faults on
 * purpose, so that the tests can confirm each finding before its fix.
 * These test counters are not the permanent counters of finding F11.
 * Spec: Documents_Tools/specs/Done/network_interface/network_interface.md, section 6.
 */

#ifndef NI_TEST_H
#define NI_TEST_H

#include <stdint.h>
#include "application_config.h"

#ifdef NI_TEST

#include "FreeRTOS.h"

/* The test build uses the permanent driver counters (eth_counters.h); it
 * also counts the test-only fields in them. */
#include "eth_counters.h"
typedef eth_counters_t ni_test_counters_t;

/* A snapshot for the CLI command NET:STAT. */
typedef struct
{
    ni_test_counters_t cnt;     /* the event counters */
    uint32_t free_netbuf;       /* free network buffers now */
    uint32_t min_netbuf;        /* lowest free network buffer count */
    uint32_t tx_sem;            /* free TX descriptor count (xTXDescriptorSemaphore), 16 when idle */
    uint32_t tx_dma_owned;      /* TX descriptors that the DMA owns now */
    uint32_t tx_desc0_set;      /* TX descriptors with a buffer address (DESC0 != 0) */
    uint32_t cur_tx;            /* TxDescList.CurTxDesc */
    uint32_t tail_tx;           /* TxDescList.TailTxDesc */
    uint32_t dma_cur_tx;        /* index of the descriptor in ETH_DMACCATDR (F7) */
    uint32_t rx_dma_owned;      /* RX descriptors that the DMA owns now */
    uint32_t macpfr;            /* ETH_MACPFR (F4: PM is bit 4) */
    uint32_t maccr;             /* ETH_MACCR (F6: IPC is bit 27) */
    uint32_t dmacsr;            /* ETH_DMACSR */
    uint32_t gstate;            /* HAL gState */
    uint32_t init_status;       /* driver init state: 0 init, 1 pass, 2 failed (F8) */
} ni_test_stat_t;

/* Faults that NET:FAULT makes on purpose. */
typedef enum
{
    ni_fault_FBE,       /* point the RX descriptors at a bad address: fatal bus error (T5) */
    ni_fault_MAC,       /* put the HAL in its MAC-error state (T5) */
    ni_fault_RBU,       /* stop the RX processing for ms (RX ring full, T13) */
    ni_fault_TXHOLD,    /* stop the TX-complete processing for ms (T12) */
    ni_fault_MUTEX,     /* hold xTransmissionMutex in the calling task for ms (T22) */
    ni_fault_TXFAIL,    /* the next n sends act as if HAL_ETH_Transmit_IT() failed (T21) */
} ni_fault_t;

/* T15: Supervisor poll timing (supervisor.c). */
extern volatile uint32_t ulNiSupGapMaxMs;   /* longest gap between two 10 ms polls, ms */
extern volatile uint32_t ulNiSupLate;       /* gaps over 15 ms (a missed period) */

/* Fill a snapshot of the counters and the driver state. */
void vNiTestGetStat( ni_test_stat_t * pxStat );

/* Clear the event counters. */
void vNiTestClear( void );

/* Ask the EMAC task to make a fault. ms is used by RBU, TXHOLD and MUTEX. */
void vNiTestFault( ni_fault_t eFault, uint32_t ulMs );

#endif /* NI_TEST */

#endif /* NI_TEST_H */
