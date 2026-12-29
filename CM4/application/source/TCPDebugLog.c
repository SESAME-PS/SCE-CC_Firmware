/*
    This file has been modified to suite the application of the portenta board.

    All rights reserved.

    FreeRTOS V9.0.0 - Copyright (C) 2016 Real Time Engineers Ltd.
    All rights reserved

    VISIT http://www.FreeRTOS.org TO ENSURE YOU ARE USING THE LATEST VERSION.

    This file is part of the FreeRTOS distribution.

    FreeRTOS is free software; you can redistribute it and/or modify it under
    the terms of the GNU General Public License (version 2) as published by the
    Free Software Foundation >>!AND MODIFIED BY!<< the FreeRTOS exception.

    ***************************************************************************
    >>!   NOTE: The modification to the GPL is included to allow you to     !<<
    >>!   distribute a combined work that includes FreeRTOS without being   !<<
    >>!   obliged to provide the source code for proprietary components     !<<
    >>!   outside of the FreeRTOS kernel.                                   !<<
    ***************************************************************************

    FreeRTOS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE.  Full license text is available on the following
    link: http://www.freertos.org/a00114.html

    ***************************************************************************
     *                                                                       *
     *    FreeRTOS provides completely free yet professionally developed,    *
     *    robust, strictly quality controlled, supported, and cross          *
     *    platform software that is more than just the market leader, it     *
     *    is the industry's de facto standard.                               *
     *                                                                       *
     *    Help yourself get started quickly while simultaneously helping     *
     *    to support the FreeRTOS project by purchasing a FreeRTOS           *
     *    tutorial book, reference manual, or both:                          *
     *    http://www.FreeRTOS.org/Documentation                              *
     *                                                                       *
    ***************************************************************************

    http://www.FreeRTOS.org/FAQHelp.html - Having a problem?  Start by reading
    the FAQ page "My application does not run, what could be wrong?".  Have you
    defined configASSERT()?

    http://www.FreeRTOS.org/support - In return for receiving this top quality
    embedded software for free we request you assist our global community by
    participating in the support forum.

    http://www.FreeRTOS.org/training - Investing in training allows your team to
    be as productive as possible as early as possible.  Now you can receive
    FreeRTOS training directly from Richard Barry, CEO of Real Time Engineers
    Ltd, and the world's leading authority on the world's leading RTOS.

    http://www.FreeRTOS.org/plus - A selection of FreeRTOS ecosystem products,
    including FreeRTOS+Trace - an indispensable productivity tool, a DOS
    compatible FAT file system, and our tiny thread aware UDP/IP stack.

    http://www.FreeRTOS.org/labs - Where new FreeRTOS products go to incubate.
    Come and try FreeRTOS+TCP, our new open source TCP/IP stack for FreeRTOS.

    http://www.OpenRTOS.com - Real Time Engineers ltd. license FreeRTOS to High
    Integrity Systems ltd. to sell under the OpenRTOS brand.  Low cost OpenRTOS
    licenses offer ticketed support, indemnification and commercial middleware.

    http://www.SafeRTOS.com - High Integrity Systems also provide a safety
    engineered and independently SIL3 certified version for use in safety and
    mission critical applications that require provable dependability.

    1 tab == 4 spaces!
*/

/* Standard includes. */
#include <stdint.h>
#include "crash_record.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <TCPDebugLog.h>

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "queue.h"

/* FreeRTOS+CLI includes. */
#include "FreeRTOS_CLI.h"

/* FreeRTOS+TCP includes. */
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"

#include "TCPIP.h"
#include "tcp_server.h"
#include <stdlib.h>

#include "application_config.h"
#include "rtc_time.h"
#include "fw_version.h"

/* Dimensions the buffer into which string outputs can be placed. */
#define debugMAX_OUTPUT_SIZE	DEBUG_MAX_MESSAGE_SIZE

/* DEL acts as a backspace. */
#define cmdASCII_DEL		( 0x7F )

/* The maximum time to wait for a closing socket to close. */
// #define cmdSHUTDOWN_DELAY	( pdMS_TO_TICKS( 5000 ) )

static TaskHandle_t         xCreatedAppTCPDebugCLITask;

// TCP Debug Queue Handle
QueueHandle_t TCPDebugQueueHandle;

/*
 * The task that runs FreeRTOS+CLI.
 */
static void prvTCPDebugConsoleTask( void *pvParameters );

#if ( TCP_DEBUG_LOG_TEST == 1 )
    /* Defined at the end of the file. */
    static const CLI_Command_Definition_t xDebugTestCommand;
#endif

/*-----------------------------------------------------------*/

/*
 * Various buffers used by the command line interpreter.
 */
static char cOutputString[ debugMAX_OUTPUT_SIZE ];

/* Const messages output by the command console. */
static const char * const pcWelcomeMessage = "SCE2-CC firmware " FW_VERSION_TEXT ", debug output.\r\n";

/**
 * \brief Create OS task for console input/output
 */
void task_app_TCP_Debug_Log_create(void)
{
    #if ( TCP_DEBUG_LOG_TEST == 1 )
        FreeRTOS_CLIRegisterCommand( &xDebugTestCommand );
    #endif

    /* Create the task that handles the CLI. */
    if (xTaskCreate(
            prvTCPDebugConsoleTask, 
            TCP_DEBUG_LOG_TASK_NAME, 
            TCP_DEBUG_LOG_TASK_STACK_SIZE, 
            ( void * ) TCP_DEBUG_LOG_PORT, 
            TCP_DEBUG_LOG_TASK_PRIORITY, 
            &xCreatedAppTCPDebugCLITask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}


void prvTCPDebugConsoleTask( void *pvParameters )
{
    int32_t lSent, lBytes;
    BaseType_t xQueueRead;
    Socket_t xConnectedSocket;
    tcp_server_t xServer;
    tcp_server_event_t xEvent;
    char cDiscard[ 16 ];
    static const tcp_server_config_t xConfig =
    {
        .lRxBufSize = TCP_DEBUG_LOG_RX_BUFFER_SIZE,
        .lRxWinSize = TCP_DEBUG_LOG_RX_WINDOW_MSS,
        .lTxBufSize = TCP_DEBUG_LOG_TX_BUFFER_SIZE,
        .lTxWinSize = TCP_DEBUG_LOG_TX_WINDOW_MSS
    };

    memset( cOutputString, 0x00, debugMAX_OUTPUT_SIZE );

    /* One listen socket for the life of the task. The port number is passed
    in the task parameter. */
    tcp_server_open( &xServer, ( uint16_t ) ( ( uint32_t ) pvParameters ) & 0xffffUL, &xConfig );

    for( ;; )
    {
        /* Wait for a client. While no client is connected, the messages stay
        in the queue (print_debug() drops the oldest one when it is full). */
        xConnectedSocket = tcp_server_accept( &xServer );

        /* Send the welcome message. */
        lSent = FreeRTOS_send( xConnectedSocket,  ( void * ) pcWelcomeMessage,  strlen( pcWelcomeMessage ), 0 );

        /* Process the socket as long as it remains connected. */
        while( lSent >= 0 )
        {
            /* Wait a short time for a message, so that the loop also sees a
            closed client and a waiting client when no message comes. */
            xQueueRead = xQueueReceive( TCPDebugQueueHandle, cOutputString, pdMS_TO_TICKS( TCP_SERVER_ACCEPT_POLL_MS ) );

            if( xQueueRead == pdPASS )
            {
                /* Send the string received from the queue. The last byte of a
                queue item is not always a NUL, so limit the length. */
                lSent = FreeRTOS_send( xConnectedSocket, cOutputString,  strnlen( ( const char * ) cOutputString, debugMAX_OUTPUT_SIZE ), 0 );

                // clear buffer
                memset( cOutputString, 0x00, debugMAX_OUTPUT_SIZE );
                if( lSent < 0 )
                {
                    break;
                }
            }

            /* The client sends nothing useful: read and drop its bytes. A
            negative result is a closed connection (FIN received or an error). */
            do
            {
                lBytes = FreeRTOS_recv( xConnectedSocket, cDiscard, sizeof( cDiscard ), FREERTOS_MSG_DONTWAIT );
            } while( lBytes > 0 );
            if( lBytes < 0 )
            {
                break;
            }

            /* Look for a waiting client: refuse another host, or let the same
            host take the session over. */
            xEvent = tcp_server_poll( &xServer );
            if( xEvent == tcp_server_CLIENT_LEFT )
            {
                break;
            }
            if( xEvent == tcp_server_REPLACED )
            {
                /* A new session on a new socket: start it as after an accept. */
                xConnectedSocket = xServer.xClient;
                lSent = FreeRTOS_send( xConnectedSocket,  ( void * ) pcWelcomeMessage,  strlen( pcWelcomeMessage ), 0 );
            }
        }

        /* Close the client. The listen socket stays open. */
        tcp_server_close( &xServer );
    }
}

// This must be used from a task only
BaseType_t print_debug(char *string)
{
    #if ( TCP_DEBUG_LOG_TASK_CREATE == 1)
        /* Gets the oldest message when the queue is full. Its content is not
        used, so all callers can share it. */
        static char cDropped[ DEBUG_MAX_MESSAGE_SIZE ];
        BaseType_t ret = pdFAIL;
        char debugString[DEBUG_MAX_MESSAGE_SIZE];
        // clear buffer
        memset( debugString, 0x00, DEBUG_MAX_MESSAGE_SIZE );

        if (TCPDebugQueueHandle != NULL)
        {
            /* The time first (spec rtc_timestamps): ISO UTC, or the uptime
            "+s.ms" when the RTC time is not set. Then the text as it is (it
            is not a format string), cut to the size of a queue item. */
            int n = rtc_time_stamp(debugString, DEBUG_MAX_MESSAGE_SIZE);
            n = ((n > 0) && (n < DEBUG_MAX_MESSAGE_SIZE)) ? n : 0;
            snprintf(&debugString[n], (size_t)(DEBUG_MAX_MESSAGE_SIZE - n), "%s", string);

            /* Do not block. When the queue is full, drop the oldest message,
            so that the queue keeps the newest messages (spec tcp_servers, D6). */
            ret = xQueueSendToBack( TCPDebugQueueHandle, ( void * ) debugString, ( TickType_t ) 0 );
            if (ret != pdPASS)
            {
                ( void ) xQueueReceive( TCPDebugQueueHandle, cDropped, ( TickType_t ) 0 );
                ret = xQueueSendToBack( TCPDebugQueueHandle, ( void * ) debugString, ( TickType_t ) 0 );
            }
        }
        return ret;
    #else
        return pdFAIL;
    #endif
}

#if ( TCP_DEBUG_LOG_TEST == 1 )
/* Test command (spec tcp_servers, T5): "debug-test N" sends N numbered
messages with print_debug(). Off in normal builds. */
static BaseType_t prvDebugTestCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    BaseType_t xLength;
    const char *pcParameter = FreeRTOS_CLIGetParameter( pcCommandString, 1, &xLength );
    uint32_t ulCount = ( pcParameter != NULL ) ? ( uint32_t ) strtoul( pcParameter, NULL, 10 ) : 1U;
    char cMessage[ 32 ];

    for( uint32_t i = 0; i < ulCount; i++ )
    {
        snprintf( cMessage, sizeof( cMessage ), "debug-test %lu\n", ( unsigned long ) i );
        print_debug( cMessage );
    }
    snprintf( pcWriteBuffer, xWriteBufferLen, "%lu debug messages sent\r\n", ( unsigned long ) ulCount );
    return pdFALSE;
}

static const CLI_Command_Definition_t xDebugTestCommand =
{
    "debug-test",
    "\r\ndebug-test <N>:\r\n Test only: sends N numbered messages to the TCP debug log\r\n",
    prvDebugTestCommand,
    1
};
#endif
/*-----------------------------------------------------------*/






