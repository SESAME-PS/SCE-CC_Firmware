/*
 * taskstats.c
 *
 * Created: 3/22/2021 1:14:38 PM
 *  Author: Sofian
 */ 

#include "taskstats.h"
#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_CLI.h"
#include "FreeRTOS_IP.h"
#include "NetworkBufferManagement.h"
#include "application_config.h"   /* NI_TEST switch */
#include "eth_counters.h"         /* network driver counters (sys-stats) */

#include <stdint.h>
#include <string.h>

#include "printf.h"

/*
 * Macros used by vListTask to indicate which state a task is in.
 */
#define tskRUNNING_CHAR      ( 'X' )
#define tskBLOCKED_CHAR      ( 'B' )
#define tskREADY_CHAR        ( 'R' )
#define tskDELETED_CHAR      ( 'D' )
#define tskSUSPENDED_CHAR    ( 'S' )

/*************************************
    CLI commands callback functions
 ************************************/

/*
 * Implements printing the FreeRTOS task stats.
 */
static BaseType_t prvTaskStats( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implements printing the FreeRTOS system stats.
 */
static BaseType_t prvSystemStats( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/* Structure that defines the "task-stats" command line command.  This generates
a table that gives information on each task in the system. */
static const CLI_Command_Definition_t TaskStats =
{
    "task-stats", /* The command string to type. */
    "\r\ntask-stats:\r\n Displays a table showing the state of each FreeRTOS task\r\n",
    prvTaskStats, /* The function to run. */
    0 /* No parameters are expected. */
};

/* Structure that defines the "task-stats" command line command.  This generates
a table that gives information on each task in the system. */
static const CLI_Command_Definition_t SystemStats =
{
    "sys-stats", /* The command string to type. */
    "\r\nsys-stats:\r\n Print FreeRTOS statistics\r\n",
    prvSystemStats, /* The function to run. */
    0 /* No parameters are expected. */
};

static char * prvWriteNameToBuffer( char * pcBuffer,
                                    const char * pcTaskName )
{
    size_t x;

    /* Start by copying the entire string. */
    strcpy( pcBuffer, pcTaskName );

    /* Pad the end of the string with spaces to ensure columns line up when
        * printed out. */
    for( x = strlen( pcBuffer ); x < ( size_t ) ( configMAX_TASK_NAME_LEN - 1 ); x++ )
    {
        pcBuffer[ x ] = ' ';
    }

    /* Terminate. */
    pcBuffer[ x ] = ( char ) 0x00;

    /* Return the new end of string. */
    return &( pcBuffer[ x ] );
}

/* Network buffer requests that failed (the frame was dropped), counted by
iptraceFAILED_TO_OBTAIN_NETWORK_BUFFER() in FreeRTOSIPConfig.h. */
volatile uint32_t ulNetworkBufferFailures = 0u;

void systemStats( char * pcWriteBuffer)
{
    /* Make sure the write buffer does not contain a string. */
    *pcWriteBuffer = ( char ) 0x00;
    sprintf(pcWriteBuffer, "--- Number of tasks: \t\t\t%u\r\n", (unsigned int)uxTaskGetNumberOfTasks());
    pcWriteBuffer += strlen(pcWriteBuffer);
    sprintf(pcWriteBuffer, "--- Free Heap: \t\t\t\t%d\r\n", (int)xPortGetFreeHeapSize());
    pcWriteBuffer += strlen(pcWriteBuffer);
    sprintf(pcWriteBuffer, "--- Minimum Free Heap: \t\t\t%d\r\n", (int)xPortGetMinimumEverFreeHeapSize());
    pcWriteBuffer += strlen(pcWriteBuffer);
    sprintf(pcWriteBuffer, "--- Free Network Buffers: \t\t%d\r\n", (unsigned int)uxGetNumberOfFreeNetworkBuffers());
    pcWriteBuffer += strlen(pcWriteBuffer);
    sprintf(pcWriteBuffer, "--- Minimum Free Network Buffers: \t%d\r\n", (unsigned int)uxGetMinimumFreeNetworkBuffers());
    pcWriteBuffer += strlen(pcWriteBuffer);
    sprintf(pcWriteBuffer, "--- Network Buffer Failures: \t\t%lu\r\n", (unsigned long)ulNetworkBufferFailures);
    pcWriteBuffer += strlen(pcWriteBuffer);
    {
        /* Network driver counters (spec network_interface, F11). */
        eth_counters_t xEth;

        vEthCountersGet( &xEth );
        sprintf(pcWriteBuffer, "--- Network RX: frames %lu, lost %lu (no buffer %lu, queue %lu, missed %lu), RBU %lu\r\n",
                (unsigned long)xEth.rx_frames,
                (unsigned long)(xEth.rx_lost_nobuf + xEth.rx_lost_queue + xEth.rx_missed),
                (unsigned long)xEth.rx_lost_nobuf, (unsigned long)xEth.rx_lost_queue,
                (unsigned long)xEth.rx_missed, (unsigned long)xEth.rbu);
        pcWriteBuffer += strlen(pcWriteBuffer);
        sprintf(pcWriteBuffer, "--- Network TX: frames %lu, time-outs %lu, failures %lu, longest wait %lu ms\r\n",
                (unsigned long)xEth.tx_frames,
                (unsigned long)(xEth.tx_sem_timeout + xEth.tx_mutex_timeout),
                (unsigned long)xEth.tx_hal_fail, (unsigned long)xEth.tx_wait_max_ms);
        pcWriteBuffer += strlen(pcWriteBuffer);
        sprintf(pcWriteBuffer, "--- Network errors: DMA %lu (FBE %lu), MAC %lu, restarts %lu, init failures %lu, link down %lu\r\n",
                (unsigned long)xEth.dma_err, (unsigned long)xEth.dma_fbe, (unsigned long)xEth.mac_err,
                (unsigned long)xEth.err_restart, (unsigned long)xEth.init_fail, (unsigned long)xEth.link_down);
        pcWriteBuffer += strlen(pcWriteBuffer);
    }
    sprintf(pcWriteBuffer, "--- Time since startup [s]: \t\t%0.4f\r\n", fGetRunTimeCounterValueInSeconds());
    pcWriteBuffer += strlen(pcWriteBuffer);
}

void taskStats( char * pcWriteBuffer )
{
    TaskStatus_t * pxTaskStatusArray;
    UBaseType_t uxArraySize, x;
    uint64_t ulTotalTime, ulStatsAsPercentage;
    char cStatus;

    uint32_t uxCurrentNumberOfTasks = (unsigned int)uxTaskGetNumberOfTasks();

    /*
        * PLEASE NOTE:
        *
        * This function is provided for convenience only, and is used by many
        * of the demo applications.  Do not consider it to be part of the
        * scheduler.
        *
        * vTaskList() calls uxTaskGetSystemState(), then formats part of the
        * uxTaskGetSystemState() output into a human readable table that
        * displays task names, states and stack usage as well as cpu time usage.
        *
        * vTaskList() has a dependency on the sprintf() C library function that
        * might bloat the code size, use a lot of stack, and provide different
        * results on different platforms.  An alternative, tiny, third party,
        * and limited functionality implementation of sprintf() is provided in
        * many of the FreeRTOS/Demo sub-directories in a file called
        * printf-stdarg.c (note printf-stdarg.c does not provide a full
        * snprintf() implementation!).
        *
        * It is recommended that production systems call uxTaskGetSystemState()
        * directly to get access to raw stats data, rather than indirectly
        * through a call to vTaskList().
        *

        * Note on note:
        * This function is only used by the DEBUG info task, which has very low priority,
        * this on top of being initially disabled until user asks for it.
    */
    /* Make sure the write buffer does not contain a string. */
    *pcWriteBuffer = ( char ) 0x00;

    /* Take a snapshot of the number of tasks in case it changes while this
        * function is executing. */
    uxArraySize = uxCurrentNumberOfTasks;

    /* Allocate an array index for each task.  NOTE!  if
        * configSUPPORT_DYNAMIC_ALLOCATION is set to 0 then pvPortMalloc() will
        * equate to NULL. */
    pxTaskStatusArray = pvPortMalloc( uxCurrentNumberOfTasks * sizeof( TaskStatus_t ) ); /*lint !e9079 All values returned by pvPortMalloc() have at least the alignment required by the MCU's stack and this allocation allocates a struct that has the alignment requirements of a pointer. */

    if( pxTaskStatusArray != NULL )
    {
        /* Generate the (binary) data. */
        uxArraySize = uxTaskGetSystemState( pxTaskStatusArray, uxArraySize, &ulTotalTime );

        /* For percentage calculations. */
        ulTotalTime /= 100UL;

        /* Avoid divide by zero errors. */
        if( ulTotalTime > 0UL )
        {
            
            strcpy(pcWriteBuffer, "Tasks Name\tState\tPri\tStack\tNum\tAbs. Time [ms]\t% Time\r\n");
            pcWriteBuffer += strlen(pcWriteBuffer);
            strcpy(pcWriteBuffer, "**********************************************************************\r\n");
            pcWriteBuffer += strlen(pcWriteBuffer);            
            
            /* Create a human readable table from the binary data. */
            for( x = 0; x < uxArraySize; x++ )
            {
                switch( pxTaskStatusArray[ x ].eCurrentState )
                {
                    case eRunning:
                        cStatus = tskRUNNING_CHAR;
                        break;

                    case eReady:
                        cStatus = tskREADY_CHAR;
                        break;

                    case eBlocked:
                        cStatus = tskBLOCKED_CHAR;
                        break;

                    case eSuspended:
                        cStatus = tskSUSPENDED_CHAR;
                        break;

                    case eDeleted:
                        cStatus = tskDELETED_CHAR;
                        break;

                    case eInvalid: /* Fall through. */
                    default:       /* Should not get here, but it is included
                                    * to prevent static checking errors. */
                        cStatus = ( char ) 0x00;
                        break;
                }

                /* What percentage of the total run time has the task used?
                    * This will always be rounded down to the nearest integer.
                    * ulTotalRunTimeDiv100 has already been divided by 100. */
                ulStatsAsPercentage = pxTaskStatusArray[ x ].ulRunTimeCounter / ulTotalTime;

                /* Write the task name to the string, padding with spaces so it
                    * can be printed in tabular form more easily. */
                pcWriteBuffer = prvWriteNameToBuffer( pcWriteBuffer, pxTaskStatusArray[ x ].pcTaskName );


                if( ulStatsAsPercentage > 0UL )
                {
                    #ifdef portLU_PRINTF_SPECIFIER_REQUIRED
                        {
                            sprintf( pcWriteBuffer, "\t%lu\t\t%lu%%\r\n", pxTaskStatusArray[ x ].ulRunTimeCounter, ulStatsAsPercentage );
                        }
                    #else
                        {
                            /* sizeof( int ) == sizeof( long ) so a smaller
                                * printf() library can be used. */
                            sprintf( pcWriteBuffer, "\t%c\t%u\t%u\t%u\t%-16.1f%u%%\r\n", 
                                                    cStatus,
                                                    ( unsigned int ) pxTaskStatusArray[ x ].uxCurrentPriority,
                                                    ( unsigned int ) pxTaskStatusArray[ x ].usStackHighWaterMark,
                                                    ( unsigned int ) pxTaskStatusArray[ x ].xTaskNumber,
                                                    (( float ) pxTaskStatusArray[ x ].ulRunTimeCounter) / 10.0,
                                                    ( unsigned int ) ulStatsAsPercentage ); /*lint !e586 sprintf() allowed as this is compiled with many compilers and this is a utility function only - not part of the core kernel implementation. */
                        }
                    #endif
                }
                else
                {
                    /* If the percentage is zero here then the task has
                        * consumed less than 1% of the total run time. */
                    #ifdef portLU_PRINTF_SPECIFIER_REQUIRED
                        {
                            sprintf( pcWriteBuffer, "\t%lu\t\t<1%%\r\n", pxTaskStatusArray[ x ].ulRunTimeCounter );
                        }
                    #else
                        {
                            /* sizeof( int ) == sizeof( long ) so a smaller
                                * printf() library can be used. */
                            sprintf( pcWriteBuffer, "\t%c\t%u\t%u\t%u\t%-16.1f<1%%\r\n", 
                                                    cStatus,
                                                    ( unsigned int ) pxTaskStatusArray[ x ].uxCurrentPriority,
                                                    ( unsigned int ) pxTaskStatusArray[ x ].usStackHighWaterMark,
                                                    ( unsigned int ) pxTaskStatusArray[ x ].xTaskNumber,
                                                    (( float ) pxTaskStatusArray[ x ].ulRunTimeCounter) / 10.0); /*lint !e586 sprintf() allowed as this is compiled with many compilers and this is a utility function only - not part of the core kernel implementation. */
                        }
                    #endif
                }

                pcWriteBuffer += strlen( pcWriteBuffer );                                                                                                                                                                                                /*lint !e9016 Pointer arithmetic ok on char pointers especially as in this case where it best denotes the intent of the code. */
            }
        }
        else
        {
            mtCOVERAGE_TEST_MARKER();
        }

        /* Free the array again.  NOTE!  If configSUPPORT_DYNAMIC_ALLOCATION
            * is 0 then vPortFree() will be #defined to nothing. */
        vPortFree( pxTaskStatusArray );
    }
    else
    {
        mtCOVERAGE_TEST_MARKER();
    }
}

/*----------------------------------------------------------*/

static BaseType_t prvTaskStats( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    /* Remove compile time warnings about unused parameters, and check the
    write buffer is not NULL.  NOTE - for simplicity, this example assumes the
    write buffer length is adequate, so does not check for buffer overflows. */
    ( void ) pcCommandString;
    ( void ) xWriteBufferLen;
    configASSERT( pcWriteBuffer );
    
    taskStats(pcWriteBuffer);
    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

static BaseType_t prvSystemStats( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    /* Remove compile time warnings about unused parameters, and check the
    write buffer is not NULL.  NOTE - for simplicity, this example assumes the
    write buffer length is adequate, so does not check for buffer overflows. */
    ( void ) pcCommandString;
    ( void ) xWriteBufferLen;
    configASSERT( pcWriteBuffer );
    
    systemStats(pcWriteBuffer);
    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

/*-----------------------------------------------------------*/

#ifdef NI_TEST
/* Test build of the network driver (spec network_interface, section 6).
 * NET:STAT prints the test counters and the driver state as key=value pairs.
 * NET:STAT CLR clears the counters. NET:FAULT makes a fault on purpose. */
#include "ni_test.h"
#include <stdlib.h>

static BaseType_t prvNetStat( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    static ni_test_stat_t xStat;   /* static: too large for the CLI task stack */
    BaseType_t xLen = 0;
    const char *pcArg = FreeRTOS_CLIGetParameter( pcCommandString, 1, &xLen );
    const ni_test_counters_t *c = &xStat.cnt;

    vNiTestGetStat( &xStat );
    snprintf( pcWriteBuffer, xWriteBufferLen,
              "NI rx=%lu mc=%lu csum=%lu csum_pass=%lu frag_pass=%lu other_ip_pass=%lu\r\n"
              "NI lost_nobuf=%lu lost_queue=%lu missed=%lu rbu=%lu\r\n"
              "NI tx=%lu sem_to=%lu mutex_to=%lu hal_fail=%lu cfg_unlocked=%lu wait_max_ms=%lu\r\n"
              "NI dma_err=%lu fbe=%lu mac_err=%lu link_down=%lu link_up=%lu init_fail=%lu restart=%lu\r\n"
              "NI netbuf=%lu netbuf_min=%lu tx_sem=%lu tx_owned=%lu tx_desc0=%lu cur_tx=%lu tail_tx=%lu dma_tx=%lu rx_owned=%lu\r\n"
              "NI macpfr=0x%08lX maccr=0x%08lX dmacsr=0x%08lX gstate=0x%02lX init=%lu\r\n"
              "NI sup_gap_max_ms=%lu sup_late=%lu\r\n",
              (unsigned long)c->rx_frames, (unsigned long)c->rx_mcast, (unsigned long)c->rx_csum_err,
              (unsigned long)c->rx_csum_err_pass, (unsigned long)c->rx_frag_pass, (unsigned long)c->rx_other_ip_pass,
              (unsigned long)c->rx_lost_nobuf, (unsigned long)c->rx_lost_queue, (unsigned long)c->rx_missed,
              (unsigned long)c->rbu,
              (unsigned long)c->tx_frames, (unsigned long)c->tx_sem_timeout, (unsigned long)c->tx_mutex_timeout,
              (unsigned long)c->tx_hal_fail, (unsigned long)c->tx_cfg_unlocked, (unsigned long)c->tx_wait_max_ms,
              (unsigned long)c->dma_err, (unsigned long)c->dma_fbe, (unsigned long)c->mac_err,
              (unsigned long)c->link_down, (unsigned long)c->link_up, (unsigned long)c->init_fail, (unsigned long)c->err_restart,
              (unsigned long)xStat.free_netbuf, (unsigned long)xStat.min_netbuf, (unsigned long)xStat.tx_sem,
              (unsigned long)xStat.tx_dma_owned, (unsigned long)xStat.tx_desc0_set, (unsigned long)xStat.cur_tx,
              (unsigned long)xStat.tail_tx, (unsigned long)xStat.dma_cur_tx, (unsigned long)xStat.rx_dma_owned,
              (unsigned long)xStat.macpfr, (unsigned long)xStat.maccr, (unsigned long)xStat.dmacsr,
              (unsigned long)xStat.gstate, (unsigned long)xStat.init_status,
              (unsigned long)ulNiSupGapMaxMs, (unsigned long)ulNiSupLate );

    /* "CLR" clears the counters after this snapshot. */
    if( ( pcArg != NULL ) && ( strncmp( pcArg, "CLR", 3 ) == 0 ) )
    {
        vNiTestClear();
        ulNiSupGapMaxMs = 0u;
        ulNiSupLate = 0u;
    }
    return pdFALSE;
}

static BaseType_t prvNetFault( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    BaseType_t xLen = 0, xLenMs = 0;
    const char *pcArg = FreeRTOS_CLIGetParameter( pcCommandString, 1, &xLen );
    const char *pcMs = FreeRTOS_CLIGetParameter( pcCommandString, 2, &xLenMs );
    const uint32_t ulMs = ( pcMs != NULL ) ? ( uint32_t ) strtoul( pcMs, NULL, 10 ) : 1000u;

    /* Map the fault name to the driver fault. */
    if( ( pcArg != NULL ) && ( strncmp( pcArg, "FBE", 3 ) == 0 ) )
    {
        vNiTestFault( ni_fault_FBE, 0u );
    }
    else if( ( pcArg != NULL ) && ( strncmp( pcArg, "MAC", 3 ) == 0 ) )
    {
        vNiTestFault( ni_fault_MAC, 0u );
    }
    else if( ( pcArg != NULL ) && ( strncmp( pcArg, "RBU", 3 ) == 0 ) )
    {
        vNiTestFault( ni_fault_RBU, ulMs );
    }
    else if( ( pcArg != NULL ) && ( strncmp( pcArg, "TXHOLD", 6 ) == 0 ) )
    {
        vNiTestFault( ni_fault_TXHOLD, ulMs );
    }
    else if( ( pcArg != NULL ) && ( strncmp( pcArg, "MUTEX", 5 ) == 0 ) )
    {
        vNiTestFault( ni_fault_MUTEX, ulMs );
    }
    else if( ( pcArg != NULL ) && ( strncmp( pcArg, "TXFAIL", 6 ) == 0 ) )
    {
        vNiTestFault( ni_fault_TXFAIL, ulMs );   /* ulMs is a count here */
    }
    else
    {
        snprintf( pcWriteBuffer, xWriteBufferLen, "use NET:FAULT FBE|MAC|RBU [ms]|TXHOLD [ms]|MUTEX [ms]|TXFAIL [n]\r\n" );
        return pdFALSE;
    }
    snprintf( pcWriteBuffer, xWriteBufferLen, "fault %.*s %lu ms requested\r\n", (int)xLen, pcArg, (unsigned long)ulMs );
    return pdFALSE;
}

static const CLI_Command_Definition_t NetStat =
{
    "NET:STAT",
    "\r\nNET:STAT [CLR] :\r\n Test build: network driver counters and state. CLR clears the counters.\r\n",
    prvNetStat,
    -1
};

static const CLI_Command_Definition_t NetFault =
{
    "NET:FAULT",
    "\r\nNET:FAULT FBE|MAC|RBU [ms]|TXHOLD [ms]|MUTEX [ms]|TXFAIL [n] :\r\n Test build: make a network driver fault on purpose.\r\n",
    prvNetFault,
    -1
};
#endif /* NI_TEST */

void vRegisterTaskStats_CLICommands( void )
{
    /* Register all the command line commands defined immediately above. */
    FreeRTOS_CLIRegisterCommand( &TaskStats );
    FreeRTOS_CLIRegisterCommand( &SystemStats );
#ifdef NI_TEST
    FreeRTOS_CLIRegisterCommand( &NetStat );
    FreeRTOS_CLIRegisterCommand( &NetFault );
#endif
}
