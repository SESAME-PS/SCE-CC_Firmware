/*
    This file has been modified to suite the application of the AGPS.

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

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

/* FreeRTOS+CLI includes. */
#include "FreeRTOS_CLI.h"

/* FreeRTOS+TCP includes. */
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"

#include "TCPConsole.h"
#include "console.h"
#include "TCPIP.h"
#include "tcp_server.h"

#include "datastream.h"

#include "application_config.h"

/* Dimensions the buffer into which input characters are placed. */
#define cmdMAX_INPUT_SIZE	CONSOLE_LINE_SIZE

/* Dimensions the buffer into which string outputs can be placed. */
#define cmdMAX_OUTPUT_SIZE	2048

/* Dimensions the buffer passed to the recv() call. */
#define cmdSOCKET_INPUT_BUFFER_SIZE 60

/* DEL acts as a backspace. */
#define cmdASCII_DEL		( 0x7F )

/* The maximum time to wait for a closing socket to close. */
// #define cmdSHUTDOWN_DELAY	( pdMS_TO_TICKS( 5000 ) )

static TaskHandle_t         xCreatedAppTCPCLITask;

/*
 * The task that runs FreeRTOS+CLI.
 */
static void prvTCPCommandInterpreterTask( void *pvParameters );

/*-----------------------------------------------------------*/

/*
 * Various buffers used by the command line interpreter.
 */
static char cOutputString[ cmdMAX_OUTPUT_SIZE ], cLocalBuffer[ cmdSOCKET_INPUT_BUFFER_SIZE ];
static char cInputString[ cmdMAX_INPUT_SIZE ], cLastInputString[ cmdMAX_INPUT_SIZE ];

/* Const messages output by the command console. */
static const char * const pcWelcomeMessage = "AGPS command server.\r\nType \"help\" to view a list of registered commands.\r\nType quit to end a session.\r\n";

/* pdTRUE when the current line has more characters than cInputString can hold
(with its terminating NUL). The line is then dropped at its newline. */
static BaseType_t xLineTooLong = pdFALSE;

/* The client did not read for CONSOLE_WAIT_MS: do not wait for it again until it reads. */
static bool xClientStalled = false;

/**
 * \brief Create OS task for console input/output
 */
void task_app_TCP_CLI_create(void)
{
    /* Create the task that handles the CLI. */
    if (xTaskCreate(
            prvTCPCommandInterpreterTask, TCP_CLI_TASK_NAME, TCP_CLI_TASK_STACK_SIZE, ( void * ) TCP_CLI_PORT, TCP_CLI_TASK_PRIORITY, &xCreatedAppTCPCLITask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }

    /* Register the TCP console task with datastream system */
    dsRegisterControlTask(xCreatedAppTCPCLITask, ds_control_TCP_CLI, TCP_CLI_TASK_NAME);
}


/* Start a new session: clear all the input state, so that nothing from an
earlier session (for example "quit" or a part of a line) is used. */
static void prvResetSession( char *pcInputIndex )
{
    *pcInputIndex = 0;
    xLineTooLong = pdFALSE;
    xClientStalled = false;
    memset( cInputString, 0x00, cmdMAX_INPUT_SIZE );
    memset( cLastInputString, 0x00, cmdMAX_INPUT_SIZE );
}

/* The client does not read for more than CONSOLE_WAIT_MS: then a send returns, so
 * that the command does not keep the other console waiting. */
static void prvSetSendTimeout( Socket_t xSocket )
{
    TickType_t xTimeout = pdMS_TO_TICKS( CONSOLE_WAIT_MS );

    FreeRTOS_setsockopt( xSocket, 0, FREERTOS_SO_SNDTIMEO, &xTimeout, sizeof( xTimeout ) );
}

/* The TCP client of console_run(). */
typedef struct
{
    Socket_t xSocket;
    int32_t  lSent;         /* negative: the connection is lost */
} tcp_client_t;

static bool prvTCPSend( const char *pcText, void *pvContext )
{
    tcp_client_t *pxClient = pvContext;
    const int32_t lLength = ( int32_t ) strlen( pcText );

    if( lLength == 0 )
    {
        return true;
    }
    pxClient->lSent = FreeRTOS_send( pxClient->xSocket, pcText, ( size_t ) lLength,
                                     xClientStalled ? FREERTOS_MSG_DONTWAIT : 0 );
    xClientStalled = ( pxClient->lSent != lLength );
    if( !xClientStalled )
    {
        return true;
    }
    console_count_dropped();
    if( pxClient->lSent == -pdFREERTOS_ERRNO_ENOSPC )
    {
        /* The client is connected but does not read: keep the session. */
        pxClient->lSent = 0;
    }
    return false;
}

void prvTCPCommandInterpreterTask( void *pvParameters )
{
    int32_t lBytes, lByte, lSent;
    char cRxedChar, cInputIndex = 0;
    Socket_t xConnectedSocket;
    tcp_server_t xServer;
    tcp_server_event_t xEvent;
    static const tcp_server_config_t xConfig =
    {
        .lRxBufSize = TCP_CLI_RX_BUFFER_SIZE,
        .lRxWinSize = TCP_CLI_RX_WINDOW_MSS,
        .lTxBufSize = TCP_CLI_TX_BUFFER_SIZE,
        .lTxWinSize = TCP_CLI_TX_WINDOW_MSS
    };

    /* One listen socket for the life of the task. The port number is passed
    in the task parameter. */
    tcp_server_open( &xServer, ( uint16_t ) ( ( uint32_t ) pvParameters ) & 0xffffUL, &xConfig );

    for( ;; )
    {
        /* Wait for a client (or take the one that waits already). */
        xConnectedSocket = tcp_server_accept( &xServer );
        prvResetSession( &cInputIndex );
        prvSetSendTimeout( xConnectedSocket );

        /* Send the welcome message. */
        lSent = FreeRTOS_send( xConnectedSocket,  ( void * ) pcWelcomeMessage,  strlen( pcWelcomeMessage ), 0 );

        /* Process the socket as long as it remains connected. */
        while( lSent >= 0 )
        {
            /* Receive data on the socket. A return of 0 is the receive timeout
            (TCP_SERVER_ACCEPT_POLL_MS): no data. */
            lBytes = FreeRTOS_recv( xConnectedSocket, cLocalBuffer, sizeof( cLocalBuffer ), 0 );

            if( lBytes < 0 )
            {
                /* The client closed the connection, or a socket error. */
                break;
            }

            /* Process each received byte in turn. */
            lByte = 0;
            while( lByte < lBytes )
            {
                /* The next character in the input buffer. */
                cRxedChar = cLocalBuffer[ lByte ];
                lByte++;

                /* Newline characters are taken as the end of the command
                string. */
                if( cRxedChar == '\n' )
                {
                    /* A line that was too long for the buffer: drop all of it,
                    do not run only a part of it. */
                    if( xLineTooLong != pdFALSE )
                    {
                        xLineTooLong = pdFALSE;
                        cInputIndex = 0;
                        memset( cInputString, 0x00, cmdMAX_INPUT_SIZE );
                        lSent = FreeRTOS_send( xConnectedSocket, ( void * ) pcConsoleLineTooLong, strlen( pcConsoleLineTooLong ), 0 );
                        if( lSent < 0 )
                        {
                            break;
                        }
                        continue;
                    }

                    /* See if the command is empty, indicating that the last
                    command is to be executed again. */
                    if( cInputIndex == 0 )
                    {
                        /* An empty line with no earlier command in this
                        session: nothing to do. */
                        if( cLastInputString[ 0 ] == 0x00 )
                        {
                            continue;
                        }

                        /* Copy the last command back into the input string. */
                        strcpy( cInputString, cLastInputString );
                    }

                    /* If the command was "quit" then close the console. */
                    if( strcmp( cInputString, "quit" ) == 0 )
                    {
                        /* Fake an error code so the outer loop exits on the
                        assumption there was an error on the socket.  The
                        socket will then be shut down gracefully. */
                        lSent = -1;
                        break;
                    }

                    /* Process the input string received prior to the
                    newline. */
                    {
                        tcp_client_t xClient = { xConnectedSocket, 0 };

                        ( void ) console_run( cInputString, cOutputString, cmdMAX_OUTPUT_SIZE, prvTCPSend, &xClient );
                        lSent = xClient.lSent;
                    }

                    if( lSent >= 0 )
                    {
                        /* All the strings generated by the command
                        processing have been sent.  Clear the input string
                        ready to receive the next command.  Remember the
                        previous command so it can be executed again by
                        pressing [ENTER]. */
                        strcpy( cLastInputString, cInputString );
                        cInputIndex = 0;
                        memset( cInputString, 0x00, cmdMAX_INPUT_SIZE );
                    }

                    if( lSent < 0 )
                    {
                        /* Socket closed? */
                        break;
                    }
                }
                else
                {
                    if( cRxedChar == '\r' )
                    {
                        /* Ignore the character.  Newlines are used to
                        detect the end of the input string. */
                    }
                    else if( ( cRxedChar == '\b' ) || ( cRxedChar == cmdASCII_DEL ) )
                    {
                        /* Backspace was pressed.  Erase the last character
                        in the string - if any. */
                        if( cInputIndex > 0 )
                        {
                            cInputIndex--;
                            cInputString[ ( int ) cInputIndex ] = '\0';
                        }
                    }
                    else
                    {
                        /* A character was entered.  Add it to the string
                        entered so far.  When a \n is entered the complete
                        string will be passed to the command interpreter. */
                        if( ( cRxedChar >= ' ' ) && ( cRxedChar <= '~' ) )
                        {
                            /* Keep the last byte of cInputString for the
                            terminating NUL. More characters make the line too
                            long. */
                            if( cInputIndex < ( cmdMAX_INPUT_SIZE - 1 ) )
                            {
                                cInputString[ ( int ) cInputIndex ] = cRxedChar;
                                cInputIndex++;
                            }
                            else
                            {
                                xLineTooLong = pdTRUE;
                            }
                        }
                    }
                }
            }

            /* The session ended in the byte loop ("quit" or a send error). */
            if( lSent < 0 )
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
                /* A new session on a new socket: start it as after an accept.
                It must take the control itself. */
                dsControlClientLost();
                xConnectedSocket = xServer.xClient;
                prvResetSession( &cInputIndex );
                prvSetSendTimeout( xConnectedSocket );
                lSent = FreeRTOS_send( xConnectedSocket,  ( void * ) pcWelcomeMessage,  strlen( pcWelcomeMessage ), 0 );
            }
        }

        /* The session ended: the next client must take the control itself. */
        dsControlClientLost();

        /* Close the client. The listen socket stays open. */
        tcp_server_close( &xServer );
    }
}
/*-----------------------------------------------------------*/






