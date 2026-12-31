/* PC harness of control_panel.c: the few FreeRTOS, socket and firmware names that it uses.
 * All stub headers of this folder include this one. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
typedef long BaseType_t; typedef unsigned long UBaseType_t; typedef uint32_t TickType_t;
typedef void *TaskHandle_t; typedef void (*TaskFunction_t)(void *);
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
#define tskIDLE_PRIORITY 0
#define configTICK_RATE_HZ 1000
#define configMINIMAL_STACK_SIZE 128
#define pdMS_TO_TICKS(x) ((TickType_t)(x))
void taskENTER_CRITICAL(void); void taskEXIT_CRITICAL(void);
#define portTICK_PERIOD_MS 1u
TickType_t xTaskGetTickCount(void); void vTaskDelay(TickType_t t);
BaseType_t xTaskCreate(TaskFunction_t f, const char *n, int stack, void *p, int prio, TaskHandle_t *h);
/* sockets */
typedef struct host_socket *Socket_t; typedef const struct host_socket *ConstSocket_t;
#define FREERTOS_INVALID_SOCKET ((Socket_t)-1)
struct freertos_sockaddr { uint8_t sin_len, sin_family; uint16_t sin_port; struct { uint32_t ulIP_IPv4; } sin_address; };
typedef struct { int32_t lTxBufSize, lTxWinSize, lRxBufSize, lRxWinSize; } WinProperties_t;
#ifndef _SOCKLEN_T_DECLARED
typedef unsigned int host_socklen_t;
#define socklen_t host_socklen_t
#endif
enum { FREERTOS_AF_INET = 2, FREERTOS_SOCK_STREAM = 1, FREERTOS_IPPROTO_TCP = 6, FREERTOS_SO_RCVTIMEO = 1, FREERTOS_SO_WIN_PROPERTIES = 2, FREERTOS_SO_WAKEUP_CALLBACK = 3, FREERTOS_SHUT_RDWR = 2, FREERTOS_MSG_DONTWAIT = 1 };
#define ipconfigTCP_MSS 1460
#define FreeRTOS_htons(x) (x)
Socket_t FreeRTOS_socket(int a, int b, int c); BaseType_t FreeRTOS_bind(Socket_t s, struct freertos_sockaddr *a, socklen_t n);
BaseType_t FreeRTOS_listen(Socket_t s, BaseType_t n); Socket_t FreeRTOS_accept(Socket_t s, struct freertos_sockaddr *a, socklen_t *n);
BaseType_t FreeRTOS_setsockopt(Socket_t s, int l, int o, const void *v, size_t n);
BaseType_t FreeRTOS_recv(Socket_t s, void *p, size_t n, int f); BaseType_t FreeRTOS_send(Socket_t s, const void *p, size_t n, int f);
BaseType_t FreeRTOS_shutdown(Socket_t s, int h); BaseType_t FreeRTOS_closesocket(Socket_t s);
BaseType_t FreeRTOS_issocketconnected(Socket_t s); BaseType_t FreeRTOS_tx_space(ConstSocket_t s); BaseType_t FreeRTOS_tx_size(ConstSocket_t s);
BaseType_t xSocketValid(ConstSocket_t s); uint32_t FreeRTOS_GetIPAddress(void); const char *FreeRTOS_inet_ntoa(uint32_t ip, char *b);
/* firmware */
#define CREATE_FAILED() abort()
typedef enum { ds_control_UNDECIDED, ds_control_TCP_DATASTREAM, ds_control_UDP_DATASTREAM, ds_control_TCP_CLI = 101, ds_control_USB, ds_control_DUMMY = 0xFF } ds_control_interface_t;
extern struct { struct { volatile uint32_t CONTROL_INTERFACE; } byName; } SYS_REGS;
#include "ds_sce2_cc_registers.h"
#include "ds_sce2_cc_parameters.h"
extern union { ds_register_names_t byName; volatile uint32_t byAddress[sizeof(ds_register_names_t) / 4]; } REGS;
typedef union { ds_parameter_names_t byName; uint32_t byAddress[sizeof(ds_parameter_names_t) / 4]; } ds_parameters_t;
extern ds_parameters_t PARS;
bool ADC_readings_ok(void); bool ana18b_ready(void); bool ana18b_is_working(void);
/* task messages */
extern TaskHandle_t xCreatedSupervisorTask;
enum { eSetValueWithOverwrite = 3 };
BaseType_t xTaskNotify(TaskHandle_t task, uint32_t value, int action);
BaseType_t xTaskNotifyWait(uint32_t clear1, uint32_t clear2, uint32_t *value, TickType_t t);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
BaseType_t xTaskNotifyStateClearIndexed(TaskHandle_t task, UBaseType_t index);
BaseType_t xTaskNotifyIndexed(TaskHandle_t task, UBaseType_t index, uint32_t value, int action);
BaseType_t xTaskNotifyWaitIndexed(UBaseType_t index, uint32_t clear1, uint32_t clear2, uint32_t *value, TickType_t t);
#define portYIELD_FROM_ISR(x) (void)(x)
/* system commands */
typedef struct { int16_t val; const char *string; } reply_t; typedef uint16_t ds_sys_command_t;
enum { SYS_COMMAND_OK_REPLY_VAL = 0, SYS_COMMAND_ERROR_REPLY_VAL = -1, WRITE_REGISTER_OK_REPLY_VAL = 2, WRITE_PARAMETER_OK_REPLY_VAL = 4 };
void dsSetParameter(uint16_t address, uint32_t value, reply_t *reply);
void dsSetRegister(uint16_t address, uint32_t value, reply_t *reply);
bool dsProcessSysCommand(ds_sys_command_t command, uint32_t in, uint32_t *out, reply_t *reply);
bool dsProcessControlInterfaceCommand(void); bool dsReleaseOwnControl(void); bool dsControlClientLost(void); bool dsRegisterControlTask(TaskHandle_t h, ds_control_interface_t t, const char *n);
BaseType_t print_debug(char *s);
