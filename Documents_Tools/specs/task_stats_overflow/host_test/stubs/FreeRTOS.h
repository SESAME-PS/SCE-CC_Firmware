/* Host test stub of FreeRTOS.h (spec task_stats_overflow, T3). */
#ifndef FREERTOS_H
#define FREERTOS_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
typedef long BaseType_t;
typedef unsigned long UBaseType_t;
typedef uint64_t configRUN_TIME_COUNTER_TYPE;
#define configMAX_TASK_NAME_LEN (16)
#define configASSERT(x) do { if (!(x)) abort(); } while (0)
#define mtCOVERAGE_TEST_MARKER()
#define pdFALSE ((BaseType_t)0)
#define pdTRUE  ((BaseType_t)1)
#define pvPortMalloc malloc
#define vPortFree free
size_t xPortGetFreeHeapSize(void);
size_t xPortGetMinimumEverFreeHeapSize(void);
float fGetRunTimeCounterValueInSeconds(void);
#endif
