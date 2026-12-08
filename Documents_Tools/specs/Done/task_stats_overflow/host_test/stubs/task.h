/* Host test stub of task.h (spec task_stats_overflow, T3). */
#ifndef TASK_H
#define TASK_H
#include "FreeRTOS.h"
typedef enum { eRunning = 0, eReady, eBlocked, eSuspended, eDeleted, eInvalid } eTaskState;
typedef struct
{
    const char *pcTaskName;
    UBaseType_t xTaskNumber;
    eTaskState eCurrentState;
    UBaseType_t uxCurrentPriority;
    configRUN_TIME_COUNTER_TYPE ulRunTimeCounter;
    uint16_t usStackHighWaterMark;
} TaskStatus_t;
UBaseType_t uxTaskGetNumberOfTasks(void);
UBaseType_t uxTaskGetSystemState(TaskStatus_t *pxTaskStatusArray, UBaseType_t uxArraySize,
                                 configRUN_TIME_COUNTER_TYPE *pulTotalRunTime);
#endif
