/* PC names for history_host_test.c: the few FreeRTOS and firmware names that event_history.c uses. */
#ifndef HOST_STUBS_H_
#define HOST_STUBS_H_
#include <stdint.h>
typedef void *TaskHandle_t;
typedef union { struct { uint32_t INTERLOCKS, WARNINGS, FIRST_INTERLOCK, SECOND_INTERLOCK, FIRST_INTERLOCK_TIME, SECOND_INTERLOCK_TIME, MACHINE_STATE, PS_STATE; } byName; } regs_t;
typedef union { struct { uint32_t INTERLOCKS_MASK; } byName; } pars_t;
typedef struct { uint32_t rtc_unix_s; } shared_t;
extern regs_t REGS; extern pars_t PARS; extern shared_t SHARED; extern uint32_t m_tick; extern int m_critical, m_wakes;
extern TaskHandle_t xCreatedFlashStoreTask;
#define xTaskGetTickCount()     m_tick
#define portTICK_PERIOD_MS      1u
#define taskENTER_CRITICAL()    (m_critical++)
#define taskEXIT_CRITICAL()     (m_critical--)
#include "task_message.h"
#undef task_send_once
#define task_send_once(task, message)   (m_wakes++, true)
enum { flash_store_message_SAVE_HISTORY };
#define NO_INTERLOCKS           0u
#define NO_WARNINGS             0u
const char *machine_state_name(uint32_t state);
const char *ps_state_name(uint32_t state);
typedef enum { fw_store_OK = 0, fw_store_EMPTY } fw_store_result_t;
#endif
