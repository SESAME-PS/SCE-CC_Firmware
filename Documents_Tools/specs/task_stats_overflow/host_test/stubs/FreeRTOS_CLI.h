/* Host test stub of FreeRTOS_CLI.h (spec task_stats_overflow, T3). */
#ifndef FREERTOS_CLI_H
#define FREERTOS_CLI_H
#include "FreeRTOS.h"
typedef BaseType_t (*pdCOMMAND_LINE_CALLBACK)(char *, size_t, const char *);
typedef struct
{
    const char *pcCommand;
    const char *pcHelpString;
    pdCOMMAND_LINE_CALLBACK pxCommandInterpreter;
    int8_t cExpectedNumberOfParameters;
} CLI_Command_Definition_t;
BaseType_t FreeRTOS_CLIRegisterCommand(const CLI_Command_Definition_t *pxCommandToRegister);
#endif
