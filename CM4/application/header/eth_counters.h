/*
 * eth_counters.h
 *
 * Event counters of the STM32Hxx network driver (NetworkInterface.c). The
 * driver counts these events in every build; sys-stats shows them (finding
 * F11). The test-only counters are 0 in a normal build: the NI_TEST build
 * (ni_test.h) counts them too.
 * Spec: Documents_Tools/specs/Done/network_interface/network_interface.md.
 */

#ifndef ETH_COUNTERS_H
#define ETH_COUNTERS_H

#include <stdint.h>

typedef struct
{
    uint32_t rx_frames;         /* frames read from the RX ring */
    uint32_t rx_mcast;          /* NI_TEST only: frames with a multicast (not broadcast) destination MAC */
    uint32_t rx_csum_err;       /* NI_TEST only: frames with IPCE or IPHE set in RDES1 (F2) */
    uint32_t rx_csum_err_pass;  /* NI_TEST only: of these, frames sent to the IP task (F2) */
    uint32_t rx_frag_pass;      /* NI_TEST only: IPv4 fragments sent to the IP task (F3) */
    uint32_t rx_other_ip_pass;  /* NI_TEST only: IPv4 unicast for another IP address sent to the IP task (F3) */
    uint32_t rx_lost_nobuf;     /* frames lost: no network buffer for the RX ring */
    uint32_t rx_lost_queue;     /* frames lost: the IP task queue was full */
    uint32_t rx_missed;         /* frames that the DMA or the MTL RX FIFO dropped (DMACMFCR, MTLRQMPOCR) */
    uint32_t rbu;               /* RX buffer unavailable events (DMACSR RBU) */
    uint32_t tx_frames;         /* frames given to HAL_ETH_Transmit_IT() */
    uint32_t tx_sem_timeout;    /* time-outs for a TX descriptor */
    uint32_t tx_mutex_timeout;  /* time-outs for xTransmissionMutex */
    uint32_t tx_hal_fail;       /* HAL_ETH_Transmit_IT() errors */
    uint32_t tx_cfg_unlocked;   /* NI_TEST only: writes of xTxConfig without xTransmissionMutex (F9) */
    uint32_t tx_wait_max_ms;    /* longest time in xSTM32H_NetworkInterfaceOutput(), ms */
    uint32_t dma_err;           /* DMA error callbacks */
    uint32_t dma_fbe;           /* of these, fatal bus errors */
    uint32_t mac_err;           /* MAC error callbacks */
    uint32_t link_down;         /* link-down events */
    uint32_t link_up;           /* link-up events */
    uint32_t init_fail;         /* driver init calls that returned an error */
    uint32_t err_restart;       /* full driver restarts after a DMA or MAC error */
} eth_counters_t;

/* Copy the driver counters (NetworkInterface.c). */
void vEthCountersGet( eth_counters_t * pxCounters );

#endif /* ETH_COUNTERS_H */
