/* Host test stub (spec task_stats_overflow, T3). */
#ifndef NBM_H
#define NBM_H
#include "FreeRTOS.h"
UBaseType_t uxGetNumberOfFreeNetworkBuffers(void);
UBaseType_t uxGetMinimumFreeNetworkBuffers(void);
#endif
