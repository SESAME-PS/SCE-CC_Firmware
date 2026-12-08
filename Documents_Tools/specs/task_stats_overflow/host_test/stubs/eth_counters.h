/* Host test stub of eth_counters.h (spec task_stats_overflow, T3). */
#ifndef ETH_COUNTERS_H
#define ETH_COUNTERS_H
#include <stdint.h>
typedef struct
{
    uint32_t rx_frames, rx_lost_nobuf, rx_lost_queue, rx_missed, rbu;
    uint32_t tx_frames, tx_sem_timeout, tx_mutex_timeout, tx_hal_fail, tx_wait_max_ms;
    uint32_t dma_err, dma_fbe, mac_err, err_restart, init_fail, link_down;
} eth_counters_t;
void vEthCountersGet(eth_counters_t *p);
#endif
