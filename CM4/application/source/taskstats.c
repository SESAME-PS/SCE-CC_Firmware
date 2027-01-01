/*
 * taskstats.c
 *
 * Created: 3/22/2021 1:14:38 PM
 *  Author: Sofian
 */ 

#include "taskstats.h"
#include "console.h"
#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_CLI.h"
#include "FreeRTOS_IP.h"
#include "NetworkBufferManagement.h"
#include "application_config.h"   /* NI_TEST switch */
#include "eth_counters.h"         /* network driver counters (sys-stats) */
#include "msp_fill.h"             /* main stack use (sys-stats) */
#include "crash_log.h"            /* malloc failures (sys-stats) */
#include "task_message.h"         /* messages between tasks (sys-stats) */

#include <stdarg.h>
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

/* The last line of a cut output (spec task_stats_overflow, R2). */
static const char pcStatsCutLine[] = "...\r\n";

/* Longest line of the stats output, end byte included. The longest line is
"--- Network errors: ..." with six 10-digit numbers: about 140 bytes. */
#define statsMAX_LINE_LEN    ( 160u )

/* Output buffer of taskStats() and systemStats(), with its length. */
typedef struct
{
    char * pcBuffer;    /* start of the output buffer */
    size_t xLen;        /* buffer length, end byte included */
    size_t xUsed;       /* bytes written, end byte not included */
    BaseType_t xFull;   /* pdTRUE after the cut line is written */
} stats_writer_t;

static void prvStatsInit( stats_writer_t * pxWriter, char * pcBuffer, size_t xLen )
{
    pxWriter->pcBuffer = pcBuffer;
    pxWriter->xLen = xLen;
    pxWriter->xUsed = 0u;
    pxWriter->xFull = pdFALSE;

    /* Make sure the write buffer does not contain a string. */
    if( xLen > 0u )
    {
        pcBuffer[ 0 ] = ( char ) 0x00;
    }
}

/*
 * Add one formatted line to the output. The line is added only if the line
 * and the cut line both fit in the buffer. If not, the cut line is added and
 * all later lines are ignored. Thus a line is never cut in the middle.
 */
static void prvStatsLine( stats_writer_t * pxWriter, const char * pcFormat, ... )
{
    char cLine[ statsMAX_LINE_LEN ];
    va_list xArgs;
    int lLen;
    size_t xLineLen;

    /* After the cut, ignore all lines. */
    if( pxWriter->xFull != pdFALSE )
    {
        return;
    }

    va_start( xArgs, pcFormat );
    lLen = vsnprintf( cLine, sizeof( cLine ), pcFormat, xArgs );
    va_end( xArgs );

    /* A format error gives no line. A line that is too long for cLine is
    cut by vsnprintf(): use the part that fits. */
    if( lLen < 0 )
    {
        return;
    }
    xLineLen = strlen( cLine );

    if( ( pxWriter->xUsed + xLineLen + sizeof( pcStatsCutLine ) ) <= pxWriter->xLen )
    {
        /* The line and a later cut line fit: add the line. */
        memcpy( &pxWriter->pcBuffer[ pxWriter->xUsed ], cLine, xLineLen + 1u );
        pxWriter->xUsed += xLineLen;
    }
    else
    {
        /* The buffer is full: add the cut line if it fits, then stop. */
        if( ( pxWriter->xUsed + sizeof( pcStatsCutLine ) ) <= pxWriter->xLen )
        {
            memcpy( &pxWriter->pcBuffer[ pxWriter->xUsed ], pcStatsCutLine, sizeof( pcStatsCutLine ) );
            pxWriter->xUsed += sizeof( pcStatsCutLine ) - 1u;
        }
        pxWriter->xFull = pdTRUE;
    }
}

/* Network buffer requests that failed (the frame was dropped), counted by
iptraceFAILED_TO_OBTAIN_NETWORK_BUFFER() in FreeRTOSIPConfig.h. */
volatile uint32_t ulNetworkBufferFailures = 0u;

void systemStats( char * pcWriteBuffer, size_t xBufferLen )
{
    stats_writer_t xWriter;
    eth_counters_t xEth;

    prvStatsInit( &xWriter, pcWriteBuffer, xBufferLen );

    prvStatsLine( &xWriter, "--- Number of tasks: \t\t\t%u\r\n", (unsigned int)uxTaskGetNumberOfTasks() );
    prvStatsLine( &xWriter, "--- Free Heap: \t\t\t\t%d\r\n", (int)xPortGetFreeHeapSize() );
    prvStatsLine( &xWriter, "--- Minimum Free Heap: \t\t\t%d\r\n", (int)xPortGetMinimumEverFreeHeapSize() );
    prvStatsLine( &xWriter, "--- Free Network Buffers: \t\t%d\r\n", (unsigned int)uxGetNumberOfFreeNetworkBuffers() );
    prvStatsLine( &xWriter, "--- Minimum Free Network Buffers: \t%d\r\n", (unsigned int)uxGetMinimumFreeNetworkBuffers() );
    prvStatsLine( &xWriter, "--- Network Buffer Failures: \t\t%lu\r\n", (unsigned long)ulNetworkBufferFailures );
    prvStatsLine( &xWriter, "--- Malloc Failures: \t\t\t%lu (last: %lu B, task %s)\r\n", (unsigned long)crash_log_malloc_count(),
                  (unsigned long)crash_log_malloc_size(), crash_log_malloc_task() );
    prvStatsLine( &xWriter, "--- Task Messages: \t\t\trefused %lu\r\n", (unsigned long)task_message_refused() );
    // Lines that were refused and outputs that were cut, on both consoles (spec usb_console)
    const console_counters_t xConsole = console_counters();
    prvStatsLine( &xWriter, "--- Console: \t\t\t\tbusy %lu, output dropped %lu\r\n",
                  (unsigned long)xConsole.busy, (unsigned long)xConsole.dropped );

    /* Network driver counters (spec network_interface, F11). */
    vEthCountersGet( &xEth );
    prvStatsLine( &xWriter, "--- Network RX: frames %lu, lost %lu (no buffer %lu, queue %lu, missed %lu), RBU %lu\r\n",
                  (unsigned long)xEth.rx_frames,
                  (unsigned long)(xEth.rx_lost_nobuf + xEth.rx_lost_queue + xEth.rx_missed),
                  (unsigned long)xEth.rx_lost_nobuf, (unsigned long)xEth.rx_lost_queue,
                  (unsigned long)xEth.rx_missed, (unsigned long)xEth.rbu );
    prvStatsLine( &xWriter, "--- Network TX: frames %lu, time-outs %lu, failures %lu, longest wait %lu ms\r\n",
                  (unsigned long)xEth.tx_frames,
                  (unsigned long)(xEth.tx_sem_timeout + xEth.tx_mutex_timeout),
                  (unsigned long)xEth.tx_hal_fail, (unsigned long)xEth.tx_wait_max_ms );
    prvStatsLine( &xWriter, "--- Network errors: DMA %lu (FBE %lu), MAC %lu, restarts %lu, init failures %lu, link down %lu\r\n",
                  (unsigned long)xEth.dma_err, (unsigned long)xEth.dma_fbe, (unsigned long)xEth.mac_err,
                  (unsigned long)xEth.err_restart, (unsigned long)xEth.init_fail, (unsigned long)xEth.link_down );

    // Lowest free main stack (interrupts) since the boot (spec task_stack_sizing, TS5)
    prvStatsLine( &xWriter, "--- Minimum Free MSP [bytes]: \t\t%lu of %lu\r\n",
                  (unsigned long)msp_free_bytes(), (unsigned long)msp_size_bytes() );
    prvStatsLine( &xWriter, "--- Time since startup [s]: \t\t%0.4f\r\n", fGetRunTimeCounterValueInSeconds() );
}

void taskStats( char * pcWriteBuffer, size_t xBufferLen )
{
    stats_writer_t xWriter;
    TaskStatus_t * pxTaskStatusArray;
    UBaseType_t uxArraySize, x;
    uint64_t ulTotalTime, ulStatsAsPercentage;
    char cStatus;
    char cPercent[ 16 ];

    /*
     * Based on vTaskGetRunTimeStats() of FreeRTOS. It calls
     * uxTaskGetSystemState() and formats the result as a table: task names,
     * states, priorities, free stack, task numbers and CPU time.
     * The CLI commands and the USB info page use it; they have a low priority.
     * Each line is checked against the buffer length (prvStatsLine()).
     */
    prvStatsInit( &xWriter, pcWriteBuffer, xBufferLen );

    /* Take a snapshot of the number of tasks in case it changes while this
     * function is executing. */
    uxArraySize = uxTaskGetNumberOfTasks();

    /* Allocate an array index for each task. */
    pxTaskStatusArray = pvPortMalloc( uxArraySize * sizeof( TaskStatus_t ) ); /*lint !e9079 All values returned by pvPortMalloc() have at least the alignment required by the MCU's stack and this allocation allocates a struct that has the alignment requirements of a pointer. */

    if( pxTaskStatusArray != NULL )
    {
        /* Generate the (binary) data. */
        uxArraySize = uxTaskGetSystemState( pxTaskStatusArray, uxArraySize, &ulTotalTime );

        /* For percentage calculations. */
        ulTotalTime /= 100UL;

        /* Avoid divide by zero errors. */
        if( ulTotalTime > 0UL )
        {
            prvStatsLine( &xWriter, "Tasks Name\tState\tPri\tStack\tNum\tAbs. Time [ms]\t%% Time\r\n" );
            prvStatsLine( &xWriter, "**********************************************************************\r\n" );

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
                 * This is rounded down to the nearest integer. A task that
                 * used less than 1 % shows "<1%". */
                ulStatsAsPercentage = pxTaskStatusArray[ x ].ulRunTimeCounter / ulTotalTime;
                if( ulStatsAsPercentage > 0UL )
                {
                    snprintf( cPercent, sizeof( cPercent ), "%u%%", ( unsigned int ) ulStatsAsPercentage );
                }
                else
                {
                    snprintf( cPercent, sizeof( cPercent ), "<1%%" );
                }

                /* The task name is padded with spaces so that the columns line up. */
                prvStatsLine( &xWriter, "%-*s\t%c\t%u\t%u\t%u\t%-16.1f%s\r\n",
                              ( int ) ( configMAX_TASK_NAME_LEN - 1 ),
                              pxTaskStatusArray[ x ].pcTaskName,
                              cStatus,
                              ( unsigned int ) pxTaskStatusArray[ x ].uxCurrentPriority,
                              ( unsigned int ) pxTaskStatusArray[ x ].usStackHighWaterMark,
                              ( unsigned int ) pxTaskStatusArray[ x ].xTaskNumber,
                              (( float ) pxTaskStatusArray[ x ].ulRunTimeCounter) / 10.0,
                              cPercent );
            }
        }
        else
        {
            mtCOVERAGE_TEST_MARKER();
        }

        /* Free the array again. */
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
    ( void ) pcCommandString;
    configASSERT( pcWriteBuffer );

    /* taskStats() checks each line against xWriteBufferLen. */
    taskStats( pcWriteBuffer, xWriteBufferLen );
    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

static BaseType_t prvSystemStats( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    configASSERT( pcWriteBuffer );

    /* systemStats() checks each line against xWriteBufferLen. */
    systemStats( pcWriteBuffer, xWriteBufferLen );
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
