/*
 * logger.c
 * 
 * This is a FreeRTOS task that gets triggered using FreeRTOS timer to store a log of the ADC readings
 * 
 * Created: 2/14/2021 3:01:03 PM
 *  Author: Sofian
 */ 

/* Standard includes. */

#include "logger.h"

#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

/* FreeRTOS+CLI includes. */
#include "FreeRTOS_CLI.h"

/* FreeRTOS+TCP includes. */
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"

/* app includes. */
#include "application_config.h"
#include "ADC.h"
#include "dsRegisters.h"
#include "dsParameters.h"
#include "TCPIP.h"
#include "tcp_server.h"
#include "printf.h"
#include "crash_record.h"

#define LOG_DUMP_BUFFER_LENGTH 20
// Task handle
TaskHandle_t     xCreatedLoggerTask;
TaskHandle_t     xCreatedLogDumpTask;

// Memory to store ADC readings
static int16_t  logger_buff[LOGGER_BUFFER_LENGTH][ADC_CHANNELS];
static volatile uint32_t logger_index;
static volatile uint32_t postevent_index;

/*
 * The task handling the ADC logger
 */
static void prvLoggerTask( void *pvParameters );

/*
 * The task handling the log dump
 */
static void prvLogDumpTask( void *pvParameters );

// create the logger task
void task_app_logger_create(void)
{
    /* Create the task that handles the CLI. */
    if (xTaskCreate(prvLoggerTask, LOGGER_TASK_NAME, LOGGER_TASK_STACK_SIZE, NULL, LOGGER_TASK_PRIORITY, &xCreatedLoggerTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

// create the logger task
void task_app_log_dump_create(void)
{
    /* Create the task that handles the CLI. */
    if (xTaskCreate(prvLogDumpTask, LOG_DUMP_TASK_NAME, LOG_DUMP_TASK_STACK_SIZE, ( void * ) LOG_DUMP_PORT, LOG_DUMP_TASK_PRIORITY, &xCreatedLogDumpTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

static void prvLoggerTask( void *pvParameters )
{
    /* this is to get around compiler complaining about improper type of variable 
     * complain from xTaskNotifyWait */
    union {
    uint32_t            xReceived_message;
    logger_message_t    Received_message;
    } message;

    // initialize state to IDLE
    REGS.byName.LOGGER_STATE = logger_state_OFF;
    // initialize logger buffer index
    logger_index = 0;

    for( ;; )
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        switch (message.Received_message)
        {
            case logger_message_START:
                if ( (REGS.byName.LOGGER_STATE == logger_state_OFF) || (REGS.byName.LOGGER_STATE == logger_state_INTERLOCK) )
                {
                    while (REGS.byName.LOG_DUMP_STATE == log_dump_DUMPING)
                        vTaskDelay(portTICK_PERIOD_MS * 50);                   
                    logger_index = 0;
                    REGS.byName.LOGGER_STATE = logger_state_ON;
                }
                break;
            case logger_message_STOP:
                if (REGS.byName.LOGGER_STATE == logger_state_ON)
                {
                    REGS.byName.LOGGER_STATE = logger_state_OFF;
                }
                break;
            case logger_message_INTERLOCK:
                if (REGS.byName.LOGGER_STATE == logger_state_ON)
                {
                    postevent_index = 0;
                    REGS.byName.LOGGER_STATE = logger_state_POSTMORTEM;
                }
                break;
            case logger_message_OSCILLOSCOPE_ENABLE:
                if (REGS.byName.LOGGER_STATE == logger_state_OFF)
                    {
                        REGS.byName.LOGGER_STATE = logger_state_OSCILLOSCOPE_OFF;
                    }
                break;
            case logger_message_OSCILLOSCOPE_ARM:
                if ( (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_OFF) ||
                     (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_FINISHED) )
                    {
                        postevent_index = 0;
                        REGS.byName.LOGGER_STATE = logger_state_OSCILLOSCOPE_ON;
                    }
                break;
            case logger_message_OSCILLOSCOPE_STOP:
                if ( (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_ON) ||
                     (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_TRIGERRED) )
                    {
                        REGS.byName.LOGGER_STATE = logger_state_OSCILLOSCOPE_OFF;
                    }
                break;
            case logger_message_OSCILLOSCOPE_DISABLE:
                if ( (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_OFF) ||
                     (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_ON) ||
                     (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_TRIGERRED) ||
                     (REGS.byName.LOGGER_STATE == logger_state_OSCILLOSCOPE_FINISHED) )
                    {
                        REGS.byName.LOGGER_STATE = logger_state_OFF;
                    }
                break;
            case logger_message_RESET:
                if (REGS.byName.LOGGER_STATE == logger_state_INTERLOCK)
                {
                    postevent_index = 0;
                    REGS.byName.LOGGER_STATE = logger_state_OFF;
                }
                break;
            // This needs to be changed and handled by the M4 after filtering the data
            case logger_message_POLL:
				if ( (REGS.byName.LOGGER_STATE == logger_state_ON) || (REGS.byName.LOGGER_STATE == logger_state_POSTMORTEM) )
                {
                    // Dead path (the logger task is never created). Captures will
                    // come from the ADC store (adc_store.h) in the capture-engine spec.
                    logger_index++;
                    if (logger_index == LOGGER_BUFFER_LENGTH)
                    {
                        logger_index = 0;
                    }
                    
                    if (REGS.byName.LOGGER_STATE == logger_state_POSTMORTEM)
                    {
                        postevent_index++;
                        if (postevent_index == LOGGER_INTERLOCK_LENGTH)
                        {
                            REGS.byName.LOGGER_STATE = logger_state_INTERLOCK;
                        }
                    }
                }
            default:
                break;
        }
    }
}
/*-----------------------------------------------------------*/

logger_state_t get_logger_state(void)
{
    return REGS.byName.LOGGER_STATE;
}

const char * get_logger_state_string(void)
{
    switch (REGS.byName.LOGGER_STATE)
    {
        case logger_state_ON:
            return "ON";
            break;
        case logger_state_OFF:
            return "OFF";
            break;
        case logger_state_POSTMORTEM:
            return "POSTMORTEM";
            break;
        case logger_state_INTERLOCK:
            return "INTERLOCK";
            break;
        default:
            return "";
            break;
    }
}

/* Dump output is collected and sent in chunks of LOG_DUMP_SEND_CHUNK bytes
(spec dump_cable_stall, D1). Before, each value was one FreeRTOS_send() and so
one TCP segment. A lost client then held all the TCP segment descriptors that
every socket shares, and no TCP server could send data for about 60 s. */
typedef struct
{
    Socket_t   xSocket;
    size_t     uxUsed;
    BaseType_t xFailed;
    char       cData[ LOG_DUMP_SEND_CHUNK ];
} log_dump_writer_t;

/* Static, so that the chunk is not on the task stack. */
static log_dump_writer_t xDumpWriter;

static void prvDumpStart( log_dump_writer_t * pxWriter, Socket_t xSocket )
{
    pxWriter->xSocket = xSocket;
    pxWriter->uxUsed = 0U;
    pxWriter->xFailed = pdFALSE;
}

static void prvDumpFlush( log_dump_writer_t * pxWriter )
{
    if( ( pxWriter->xFailed == pdFALSE ) && ( pxWriter->uxUsed > 0U ) )
    {
        int32_t lSent = FreeRTOS_send( pxWriter->xSocket, pxWriter->cData, pxWriter->uxUsed, 0 );

        /* A failed or short send: the client is lost, or it did not read for the
        send timeout (ipconfigSOCK_DEFAULT_SEND_BLOCK_TIME). End the dump. */
        if( lSent != ( int32_t ) pxWriter->uxUsed )
        {
            pxWriter->xFailed = pdTRUE;
        }
    }

    pxWriter->uxUsed = 0U;
}

static void prvDumpWrite( log_dump_writer_t * pxWriter, const void * pvData, size_t uxLength )
{
    /* Send the chunk first if the new data does not fit. */
    if( ( pxWriter->uxUsed + uxLength ) > sizeof( pxWriter->cData ) )
    {
        prvDumpFlush( pxWriter );
    }

    if( pxWriter->xFailed == pdFALSE )
    {
        memcpy( &pxWriter->cData[ pxWriter->uxUsed ], pvData, uxLength );
        pxWriter->uxUsed += uxLength;
    }
}

/* Send the rest of the dump and give the result as an lSent value. */
static int32_t prvDumpEnd( log_dump_writer_t * pxWriter )
{
    prvDumpFlush( pxWriter );
    return ( pxWriter->xFailed == pdFALSE ) ? 0 : -1;
}

static void prvLogDumpTask( void *pvParameters )
{
    char        cInputBuffer[LOG_DUMP_BUFFER_LENGTH];
    char        cOutputBuffer[LOG_DUMP_BUFFER_LENGTH];
    int32_t     lBytes, lSent;
    Socket_t    xConnectedSocket;
    tcp_server_t xServer;
    tcp_server_event_t xEvent;
    static const tcp_server_config_t xConfig =
    {
        .lRxBufSize = LOG_DUMP_RX_BUFFER_SIZE,
        .lRxWinSize = LOG_DUMP_RX_WINDOW_MSS,
        .lTxBufSize = LOG_DUMP_TX_BUFFER_SIZE,
        .lTxWinSize = LOG_DUMP_TX_WINDOW_MSS
    };
	float		reading = 0;
    uint32_t    offsetIndex = 0;

    // Assign pointer to relevant locations in buffer for faster processing
    float * outputValue;
    
    REGS.byName.LOG_DUMP_STATE = log_dump_UNDEFINED;

    // use the first 4 bytes of the output buffer
    outputValue = ((void *) cOutputBuffer);

    /* One listen socket for the life of the task. The port number is passed
    in the task parameter. */
    tcp_server_open( &xServer, ( uint16_t ) ( ( uint32_t ) pvParameters ) & 0xffffUL, &xConfig );

    for( ;; )
    {
        memset( cInputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
        memset( cOutputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
        lSent = 0;
        
        REGS.byName.LOG_DUMP_STATE = log_dump_WAITING_CONNECTION;

        /* Wait for a client (or take the one that waits already). */
        xConnectedSocket = tcp_server_accept( &xServer );

        REGS.byName.LOG_DUMP_STATE = log_dump_CONNECTED;

        /* Process the socket as long as it remains connected. */
        while( lSent >= 0 )
        {
            
            offsetIndex = 0;
            
            /* Receive data on the socket. */
            lBytes = FreeRTOS_recv( xConnectedSocket, cInputBuffer, LOG_DUMP_BUFFER_LENGTH, 0 );

            // only process the packet if the size is correct
            if( lBytes == 2 )
            {
                // characters 1 can only be \n or \r
                if ( !(cInputBuffer[1] == '\n') || (cInputBuffer[1] == '\r') )
                    {
                        sprintf(cOutputBuffer, "TERMINATION ERROR\n");
                        lSent = FreeRTOS_send( xConnectedSocket, cOutputBuffer,  strlen( ( const char * ) cOutputBuffer), 0 );
                    }
                // command length is correct
                else
                {
                    switch (cInputBuffer[0])
                    {
                        // read logged raw ADC values in volts
                        case '1':
                            if ( (REGS.byName.LOGGER_STATE == logger_state_OFF) || (REGS.byName.LOGGER_STATE == logger_state_INTERLOCK) )
                            {
                                REGS.byName.LOG_DUMP_STATE = log_dump_DUMPING;
                                prvDumpStart( &xDumpWriter, xConnectedSocket );
                                for (uint32_t channel = 0 ; ( channel < ADC_CHANNELS ) && ( xDumpWriter.xFailed == pdFALSE ) ; channel++)
                                {
                                    for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                    {
                                        offsetIndex = logger_index + index;
                                        if (offsetIndex >= LOGGER_BUFFER_LENGTH)
                                        {
                                            offsetIndex = offsetIndex - LOGGER_BUFFER_LENGTH;
                                        }
                                        reading = (float) (logger_buff[offsetIndex][channel] * ADC_volts_per_lsb(channel));
                                        sprintf(cOutputBuffer, "%f\n", reading);
                                        prvDumpWrite( &xDumpWriter, cOutputBuffer, strlen( ( const char * ) cOutputBuffer ) );
                                    }
                                    prvDumpWrite( &xDumpWriter, "\n", 1 );
                                }
                                lSent = prvDumpEnd( &xDumpWriter );
                                REGS.byName.LOG_DUMP_STATE = log_dump_CONNECTED;
                            }
                            else
                            {
                                sprintf(cOutputBuffer, "LOGGER RUNNING ERROR\n");
                                lSent = FreeRTOS_send( xConnectedSocket, cOutputBuffer,  strlen( ( const char * ) cOutputBuffer), 0 );
                            }
                            break;
                        // Read scaled measurements
                        case '2':
                            if ( (REGS.byName.LOGGER_STATE == logger_state_OFF) || (REGS.byName.LOGGER_STATE == logger_state_INTERLOCK) )
                            {
                                REGS.byName.LOG_DUMP_STATE = log_dump_DUMPING;
                                prvDumpStart( &xDumpWriter, xConnectedSocket );
                                for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                {
                                    reading = (float) (logger_buff[index][PARS.byName.I_PS_ADC_CH] * ADC_volts_per_lsb(PARS.byName.I_PS_ADC_CH) * ADC_I_PS_scale);
                                    sprintf(cOutputBuffer, "%f\n", reading);
                                    prvDumpWrite( &xDumpWriter, cOutputBuffer, strlen( ( const char * ) cOutputBuffer ) );
                                }
                                prvDumpWrite( &xDumpWriter, "\n", 2 );
                                for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                {
                                    reading = (float) (logger_buff[index][PARS.byName.V_PS_ADC_CH] * ADC_volts_per_lsb(PARS.byName.V_PS_ADC_CH) * ADC_V_PS_scale);
                                    sprintf(cOutputBuffer, "%f\n", reading);
                                    prvDumpWrite( &xDumpWriter, cOutputBuffer, strlen( ( const char * ) cOutputBuffer ) );
                                }
                                prvDumpWrite( &xDumpWriter, "\n", 2 );
                                for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                {
                                    reading = (float) (logger_buff[index][PARS.byName.I_GUN_ADC_CH] * ADC_volts_per_lsb(PARS.byName.I_GUN_ADC_CH) * ADC_I_GUN_scale);
                                    sprintf(cOutputBuffer, "%f\n", reading);
                                    prvDumpWrite( &xDumpWriter, cOutputBuffer, strlen( ( const char * ) cOutputBuffer ) );
                                }
                                prvDumpWrite( &xDumpWriter, "\n", 2 );
                                lSent = prvDumpEnd( &xDumpWriter );
                                REGS.byName.LOG_DUMP_STATE = log_dump_CONNECTED;
                            }
                            else
                            {
                                sprintf(cOutputBuffer, "LOGGER RUNNING ERROR\n");
                                lSent = FreeRTOS_send( xConnectedSocket, cOutputBuffer,  strlen( ( const char * ) cOutputBuffer), 0 );
                            }
                            break;
                        // read logged raw ADC values in volts
                        case '3':
                            if ( (REGS.byName.LOGGER_STATE == logger_state_OFF) || (REGS.byName.LOGGER_STATE == logger_state_INTERLOCK) )
                            {
                                REGS.byName.LOG_DUMP_STATE = log_dump_DUMPING;
                                prvDumpStart( &xDumpWriter, xConnectedSocket );
                                for (uint32_t channel = 0 ; ( channel < ADC_CHANNELS ) && ( xDumpWriter.xFailed == pdFALSE ) ; channel++)
                                {
                                    for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                    {
                                        offsetIndex = logger_index + index;
                                        if (offsetIndex >= LOGGER_BUFFER_LENGTH)
                                        {
                                            offsetIndex = offsetIndex - LOGGER_BUFFER_LENGTH;
                                        }
                                        *outputValue = (float) (logger_buff[offsetIndex][channel] * ADC_volts_per_lsb(channel));
                                        prvDumpWrite( &xDumpWriter, cOutputBuffer, sizeof( float ) );
                                    }
                                }
                                lSent = prvDumpEnd( &xDumpWriter );
                                REGS.byName.LOG_DUMP_STATE = log_dump_CONNECTED;
                            }
                            else
                            {
                                sprintf(cOutputBuffer, "LOGGER RUNNING ERROR\n");
                                lSent = FreeRTOS_send( xConnectedSocket, cOutputBuffer,  strlen( ( const char * ) cOutputBuffer), 0 );
                            }
                            break;
                        // Read scaled measurements
                        case '4':
                            if ( (REGS.byName.LOGGER_STATE == logger_state_OFF) || (REGS.byName.LOGGER_STATE == logger_state_INTERLOCK) )
                            {
                                REGS.byName.LOG_DUMP_STATE = log_dump_DUMPING;
                                prvDumpStart( &xDumpWriter, xConnectedSocket );
                                for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                {
                                    offsetIndex = logger_index + index;
                                    if (offsetIndex >= LOGGER_BUFFER_LENGTH)
                                    {
                                        offsetIndex = offsetIndex - LOGGER_BUFFER_LENGTH;
                                    }
                                    
                                    *outputValue = ( (float) (logger_buff[offsetIndex][PARS.byName.I_PS_ADC_CH] * ADC_volts_per_lsb(PARS.byName.I_PS_ADC_CH) ) * ADC_I_PS_scale);
                                    prvDumpWrite( &xDumpWriter, cOutputBuffer, sizeof( float ) );
                                }
                                for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                {
                                    offsetIndex = logger_index + index;
                                    if (offsetIndex >= LOGGER_BUFFER_LENGTH)
                                    {
                                        offsetIndex = offsetIndex - LOGGER_BUFFER_LENGTH;
                                    }

                                    *outputValue = ( (float) (logger_buff[offsetIndex][PARS.byName.V_PS_ADC_CH] * ADC_volts_per_lsb(PARS.byName.V_PS_ADC_CH) ) * ADC_V_PS_scale);
									prvDumpWrite( &xDumpWriter, cOutputBuffer, sizeof( float ) );
                                }
                                for (uint32_t index = 0 ; ( index < LOGGER_BUFFER_LENGTH ) && ( xDumpWriter.xFailed == pdFALSE ) ; index ++)
                                {
                                    offsetIndex = logger_index + index;
                                    if (offsetIndex >= LOGGER_BUFFER_LENGTH)
                                    {
                                        offsetIndex = offsetIndex - LOGGER_BUFFER_LENGTH;
                                    }

                                    *outputValue = ( (float) (logger_buff[offsetIndex][PARS.byName.I_GUN_ADC_CH] * ADC_volts_per_lsb(PARS.byName.I_GUN_ADC_CH) ) *ADC_I_GUN_scale);
                                    prvDumpWrite( &xDumpWriter, cOutputBuffer, sizeof( float ) );
                                }
                                lSent = prvDumpEnd( &xDumpWriter );
                                REGS.byName.LOG_DUMP_STATE = log_dump_CONNECTED;
                            }
                            else
                            {
                                sprintf(cOutputBuffer, "LOGGER RUNNING ERROR\n");
                                lSent = FreeRTOS_send( xConnectedSocket, cOutputBuffer,  strlen( ( const char * ) cOutputBuffer), 0 );
                            }
                            break;
                        default:
                            sprintf(cOutputBuffer, "COMMAND ERROR\n");
                            lSent = FreeRTOS_send( xConnectedSocket, cOutputBuffer,  strlen( ( const char * ) cOutputBuffer), 0 );
                            break;
                    }
                }
                // clear input and output buffers
                memset( cInputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
                memset( cOutputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
            }
            // something is recieved but size is incorrect
            else if ( lBytes > 0 )
            {
                sprintf(cOutputBuffer, "LENGTH ERROR\n");
                /* Send the output as prepared above. */
                lSent = FreeRTOS_send( xConnectedSocket, cOutputBuffer,  strlen( ( const char * ) cOutputBuffer), 0 );
                
                // clear input and output buffers
                memset( cInputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
                memset( cOutputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
            }
            else if ( lBytes < 0 )
            {
                /* The client closed the connection, or a socket error. */
                break;
            }
            // lBytes == 0: the receive timeout (TCP_SERVER_ACCEPT_POLL_MS) expired with no data.

            /* Look for a waiting client: refuse another host, or let the same
            host take the session over. A dump does not call this, so during a
            dump a waiting client is handled when the dump ends. */
            xEvent = tcp_server_poll( &xServer );
            if ( xEvent == tcp_server_CLIENT_LEFT )
            {
                break;
            }
            if ( xEvent == tcp_server_REPLACED )
            {
                /* A new session on a new socket: start it as after an accept. */
                xConnectedSocket = xServer.xClient;
                memset( cInputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
                memset( cOutputBuffer, 0x00, LOG_DUMP_BUFFER_LENGTH );
                REGS.byName.LOG_DUMP_STATE = log_dump_CONNECTED;
            }
        }

        /* Close the client. The listen socket stays open. */
        tcp_server_close( &xServer );
    }
}
/*-----------------------------------------------------------*/
