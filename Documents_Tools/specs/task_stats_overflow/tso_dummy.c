/*
 * Test build only (spec task_stats_overflow, T1 and T2). Not part of the firmware.
 * Adds one idle task, so that CM4 has 19 tasks (master has 18).
 * The linker option -Wl,--wrap=vRegisterTaskStats_CLICommands sends the call
 * from application_commands.c to this function. make_tso_build.sh adds it.
 */
#include "FreeRTOS.h"
#include "task.h"

void __real_vRegisterTaskStats_CLICommands( void );

/* The dummy task blocks for all time. It uses no CPU time. */
static void prvTsoDummyTask( void *pvParameters )
{
    ( void ) pvParameters;
    for( ;; )
    {
        vTaskDelay( portMAX_DELAY );
    }
}

void __wrap_vRegisterTaskStats_CLICommands( void )
{
    __real_vRegisterTaskStats_CLICommands();
    ( void ) xTaskCreate( prvTsoDummyTask, "TSO dummy", 128, NULL, tskIDLE_PRIORITY, NULL );
}
