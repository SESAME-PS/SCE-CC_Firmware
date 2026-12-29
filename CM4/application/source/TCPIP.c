/*
 * TCPIP.c
 *
 * Created: 11/17/2018 11:08:12 AM
 *  Author: Sofian.jafar
 */ 

#include <TCPDebugLog.h>
#include "control_panel.h"
#include "crash_log.h"
#include "crash_record.h"
#include "TCPIP.h"
#include "application_config.h"
//#include "console.h"
//#include "driver_init.h"
//#include "utils.h"
#include "LED.h"
#include "parameters.h"
#include "datastream.h"
#include "logger.h"
#include "Rand.h"

#include "dsParameters.h"
#include "dsTCP.h"
#include "dsUDP.h"
#include "dsStream.h"
#include "adc_stream.h"

#include "FreeRTOS_DHCP.h"
#include "NetworkInterface.h"
#include "NetworkBufferManagement.h"
#include "UDPLoggingPrintf.h"
#include "FreeRTOSTimer.h"

#if (USE_IPERF == 1)
    #include "iperf_task.h"
#endif

#include <stdio.h>
#include <string.h>


/* Define names that will be used for DNS, LLMNR and NBNS searches.  This allows
mainHOST_NAME to be used when the IP address is not known.  For example
"ping RTOSDemo" to resolve RTOSDemo to an IP address then send a ping request. */
#define mainHOST_NAME           "SCE2-CC"
#define mainDEVICE_NICK_NAME    "AGPS Power Supply"

/* Each network service needs its own port number. FreeRTOS_bind() fails with no
message if two servers have the same TCP number, so stop the build. TCP and UDP
services do not share a number either (spec network_ports, R2 and R3). Add each new
port here; each line compares one port with all the ports in the lines below it. */
#define PORT_NOT_IN_6(p, a, b, c, d, e, f) \
    (((p) != (a)) && ((p) != (b)) && ((p) != (c)) && ((p) != (d)) && ((p) != (e)) && ((p) != (f)))
_Static_assert((TCP_CLI_PORT != DS_TCP_PORT) && PORT_NOT_IN_6(TCP_CLI_PORT, LOG_DUMP_PORT, DS_UDP_PORT,
    DS_STREAM_PORT, TCP_DEBUG_LOG_PORT, FW_UPDATE_PORT, CONTROL_PANEL_PORT), "TCP_CLI_PORT: another service has this port number");
_Static_assert(PORT_NOT_IN_6(DS_TCP_PORT, LOG_DUMP_PORT, DS_UDP_PORT, DS_STREAM_PORT, TCP_DEBUG_LOG_PORT,
    FW_UPDATE_PORT, CONTROL_PANEL_PORT), "DS_TCP_PORT: another service has this port number");
_Static_assert(PORT_NOT_IN_6(LOG_DUMP_PORT, DS_UDP_PORT, DS_STREAM_PORT, TCP_DEBUG_LOG_PORT, FW_UPDATE_PORT,
    CONTROL_PANEL_PORT, 0), "LOG_DUMP_PORT: another service has this port number");
_Static_assert(PORT_NOT_IN_6(DS_UDP_PORT, DS_STREAM_PORT, TCP_DEBUG_LOG_PORT, FW_UPDATE_PORT, CONTROL_PANEL_PORT,
    0, 0), "DS_UDP_PORT: another service has this port number");
_Static_assert(PORT_NOT_IN_6(DS_STREAM_PORT, TCP_DEBUG_LOG_PORT, FW_UPDATE_PORT, CONTROL_PANEL_PORT, 0, 0, 0),
    "DS_STREAM_PORT: another service has this port number");
_Static_assert(PORT_NOT_IN_6(TCP_DEBUG_LOG_PORT, FW_UPDATE_PORT, CONTROL_PANEL_PORT, 0, 0, 0, 0),
    "TCP_DEBUG_LOG_PORT: another service has this port number");
_Static_assert(FW_UPDATE_PORT != CONTROL_PANEL_PORT, "FW_UPDATE_PORT: CONTROL_PANEL_PORT has the same number");

/* The default IP and MAC address used by the device. The address configuration
defined here will be used if ipconfigUSE_DHCP is 0, or if ipconfigUSE_DHCP is
1 but a DHCP server could not be contacted.  See the online documentation for
more information.  http://www.FreeRTOS.org/tcp */

void TCPIP_init(void)
{
    // Initialize FreeRTOS+TCP parameters
    uint8_t ucIPAddress[ 4 ] = { (uint8_t)PARS.byName.IP_ADDR[0], 
                                 (uint8_t)PARS.byName.IP_ADDR[1], 
                                 (uint8_t)PARS.byName.IP_ADDR[2], 
                                 (uint8_t)PARS.byName.IP_ADDR[3] };
    uint8_t ucNetMask[ 4 ] = { (uint8_t)PARS.byName.NET_MASK[0], 
                               (uint8_t)PARS.byName.NET_MASK[1], 
                               (uint8_t)PARS.byName.NET_MASK[2], 
                               (uint8_t)PARS.byName.NET_MASK[3] };
    uint8_t ucGatewayAddress[ 4 ] = { (uint8_t)PARS.byName.GATEWAY_ADDR[0], 
                                      (uint8_t)PARS.byName.GATEWAY_ADDR[1], 
                                      (uint8_t)PARS.byName.GATEWAY_ADDR[2], 
                                      (uint8_t)PARS.byName.GATEWAY_ADDR[3] };
    uint8_t ucDNSServerAddress[ 4 ] = { (uint8_t)PARS.byName.DNS_SERVER_ADDR[0], 
                                        (uint8_t)PARS.byName.DNS_SERVER_ADDR[1], 
                                        (uint8_t)PARS.byName.DNS_SERVER_ADDR[2], 
                                        (uint8_t)PARS.byName.DNS_SERVER_ADDR[3] };
    
    /* MAC address configuration. */
    uint8_t ucMACAddress[ 6 ] = { (uint8_t)PARS.byName.MAC_ADDR[0],
    							  (uint8_t)PARS.byName.MAC_ADDR[1],
								  (uint8_t)PARS.byName.MAC_ADDR[2],
								  (uint8_t)PARS.byName.MAC_ADDR[3],
								  (uint8_t)PARS.byName.MAC_ADDR[4],
								  (uint8_t)PARS.byName.MAC_ADDR[5] };
    
#if( ipconfigIPv4_BACKWARD_COMPATIBLE != 1 )

    /* The STM32H7 has only 1 interface */
    static NetworkInterface_t xInterface;
    /* The STM32H7 network interface is a multi-interface driver. look at FreeRTOS source examples for ip6 setups */ 
    static NetworkEndPoint_t xEndPoints[ 1 ];

	/* Initialise the STM32H network interface structure. */
    pxSTM32H_FillInterfaceDescriptor( 0, &xInterface );

    FreeRTOS_FillEndPoint( &xInterface, &( xEndPoints[ 0 ] ), ucIPAddress, ucNetMask, ucGatewayAddress, ucDNSServerAddress, ucMACAddress );
    
    // set DHCP flag for endpoint
    #if ( ipconfigUSE_DHCP != 0 )
    {
        if (PARS.byName.USES_DHCP == 1)
            xEndPoints[ 0 ].bits.bWantDHCP = pdTRUE;
        else
            xEndPoints[ 0 ].bits.bWantDHCP = pdFALSE;
    }
    #endif /* ipconfigUSE_DHCP */
	FreeRTOS_IPInit_Multi();

#else

    FreeRTOS_IPInit( ucIPAddress, ucNetMask, ucGatewayAddress, ucDNSServerAddress, ucMACAddress );

#endif
}

Socket_t prvOpenUDPServerSocket( uint16_t usPort )
{
struct freertos_sockaddr xServer;
Socket_t xSocket = FREERTOS_INVALID_SOCKET;

	xSocket = FreeRTOS_socket( FREERTOS_AF_INET, FREERTOS_SOCK_DGRAM, FREERTOS_IPPROTO_UDP );
	if( xSocket != FREERTOS_INVALID_SOCKET)
	{
		/* Zero out the server structure. */
		memset( ( void * ) &xServer, 0x00, sizeof( xServer ) );

		/* Set family and port. */
		xServer.sin_port = FreeRTOS_htons( usPort );

		/* Bind the address to the socket. */
		if( FreeRTOS_bind( xSocket, &xServer, sizeof( xServer ) ) == -1 )
		{
			FreeRTOS_closesocket( xSocket );
			xSocket = FREERTOS_INVALID_SOCKET;
		}
	}

	return xSocket;
}
/*-----------------------------------------------------------*/

/*
 * from FreeRTOS function prototype: Generate psuedo random number
 * prototyped in FreeRTOS_TCP_IP.h
 */
uint32_t ulApplicationGetNextSequenceNumber( uint32_t ulSourceAddress,
                                                    uint16_t usSourcePort,
                                                    uint32_t ulDestinationAddress,
                                                    uint16_t usDestinationPort )
{
    return uxRand();
}

/* 
 * Called by FreeRTOS+TCP when the network connects or disconnects.  Disconnect
 * events are only received if implemented in the MAC driver.
 * prototyped in FreeRTOS_TCP_IP.h
 */
#if ( ipconfigIPv4_BACKWARD_COMPATIBLE == 1 )
    void vApplicationIPNetworkEventHook( eIPCallbackEvent_t eNetworkEvent )
#else
    void vApplicationIPNetworkEventHook_Multi( eIPCallbackEvent_t eNetworkEvent,
                                                   struct xNetworkEndPoint * pxEndPoint )
#endif
{
    static BaseType_t xTasksAlreadyCreated = pdFALSE;

    FreeRTOS_printf( ( "vApplicationIPNetworkEventHook: event %ld\n", eNetworkEvent ) );

    /* If the network has just come up...*/
    if( eNetworkEvent == eNetworkUp )
    {
        /* Create the tasks that use the IP stack if they have not already been
        created. */
        if( xTasksAlreadyCreated == pdFALSE )
        {
            /* Tasks that use the TCP/IP stack can be created here. */

            /* Start a new task to fetch logging lines and send them out. */
            #if( mainCREATE_UDP_LOGGING_TASK == 1 )
            {
                vUDPLoggingTaskCreate();
            }
            #endif

            #if( ( mainCREATE_FTP_SERVER == 1 ) || ( mainCREATE_HTTP_SERVER == 1 ) )
            {
                /* Let the server work task now it can now create the servers. */
                xTaskNotifyGive( xServerWorkTaskHandle );
            }
            #endif

            #if( mainCREATE_TCP_ECHO_CLIENT_TASKS_SINGLE == 1 )
            {
                vStartTCPEchoClientTasks_SingleTasks( mainECHO_CLIENT_TASK_STACK_SIZE, mainECHO_CLIENT_TASK_PRIORITY );
            }
            #endif

            #if( mainCREATE_SIMPLE_TCP_ECHO_SERVER == 1 )
            {
                vStartSimpleTCPServerTasks( mainECHO_SERVER_STACK_SIZE, mainECHO_SERVER_TASK_PRIORITY );
            }
            #endif

            /* Register commands with the FreeRTOS+CLI command
            interpreter via the TCP port specified by the
            TCP_CLI_PORT constant. If other commands need 
            to be registerd, their respective tasks should/could register them */
            vRegisterTCPCLICommands();
            
            // create the tasks that use the IP stack
            task_app_TCP_CLI_create();
            // create the datastream tasks
            dsTCPTaskCreate();
            dsUDPTaskCreate();
            // the data stream: register the ADC source, then start the task
            adc_stream_init();
            dsStreamTaskCreate();
            
            task_app_log_dump_create();
            task_app_control_panel_create();

            #if ( TCP_DEBUG_LOG_TASK_CREATE == 1 )
				{
                    /* creation of TCPDebugQueue */
                    TCPDebugQueueHandle = xQueueCreate(TCPDebugQueue_SIZE, DEBUG_MAX_MESSAGE_SIZE);
                    if (TCPDebugQueueHandle == NULL)
                    {
                        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
                    }
                    /* The crash record of the last run, as the first message. */
                    crash_log_send_boot_line();
					/* Create the task that handles the CLI. */
					task_app_TCP_Debug_Log_create();
				}
			#endif
            
            #if (USE_IPERF == 1)
                vIPerfInstall();
            #endif
            
            xTasksAlreadyCreated = pdTRUE;
        }

        // indicate that ethernet is connected using the LED, also after a link loss
        task_app_led_set_delay(LED1_INDEX, LED_ETH_CONNECTED_PERIOD_0_MS, LED_ETH_CONNECTED_PERIOD_1_MS);
    }
    else /* If the network has went down...*/
    if( eNetworkEvent == eNetworkDown )
    {
        /* The network has gone down.  Stop any tasks that are using the
        network. */

        // indicate that ethernet is disconnected using the LED
        task_app_led_set_delay(LED1_INDEX, LED_STARTUP_PERIOD_0_MS, LED_STARTUP_PERIOD_1_MS);
    }
}
/*-----------------------------------------------------------*/

/*
 * Declared extern in FreeRTOS_DNS.h
 */
#if ( ipconfigIPv4_BACKWARD_COMPATIBLE == 1 )
    BaseType_t xApplicationDNSQueryHook( const char * pcName )
#else
    BaseType_t xApplicationDNSQueryHook_Multi( struct xNetworkEndPoint * pxEndPoint, const char * pcName )
#endif
{
	BaseType_t xReturn;

    /* Determine if a name lookup is for this node.  Two names are given
    to this node: that returned by pcApplicationHostnameHook() and that set
    by mainDEVICE_NICK_NAME. */
    if( strcmp( pcName, pcApplicationHostnameHook() ) == 0 )
    {
        xReturn = pdPASS;
    }
    else if( strcmp( pcName, mainDEVICE_NICK_NAME ) == 0 )
    {
        xReturn = pdPASS;
    }
    else
    {
        xReturn = pdFAIL;
    }

    return xReturn;
}
/*-----------------------------------------------------------*/

/*
 * Declared in FreeRTOS_IP.h
 */
const char *pcApplicationHostnameHook( void )
{
    /* Assign the name "rtosdemo" to this network node.  This function will be
    called during the DHCP: the machine will be registered with an IP address
    plus this name. */
    return mainHOST_NAME;
}
/*-----------------------------------------------------------*/

#if ( ipconfigIPv4_BACKWARD_COMPATIBLE == 1 )
    eDHCPCallbackAnswer_t xApplicationDHCPHook( eDHCPCallbackPhase_t eDHCPPhase, uint32_t ulIPAddress )
#else
    eDHCPCallbackAnswer_t xApplicationDHCPHook_Multi( eDHCPCallbackPhase_t eDHCPPhase, struct xNetworkEndPoint * pxEndPoint, IP_Address_t * ulIPAddress )
#endif

{
    // makes sure that DHCP is used.
    #if ( ipconfigUSE_DHCP != 0 )
    {
        if (PARS.byName.USES_DHCP == 1)
            return eDHCPContinue;
        else
            return eDHCPUseDefaults;
    }
    #else
    {
        return eDHCPUseDefaults;
    }
    #endif /* ipconfigUSE_DHCP */

}

// required for checking TCPIP random number generator
BaseType_t xApplicationGetRandomNumber( uint32_t * pulNumber )
{
    *pulNumber = uxRand();

    return pdTRUE;
}
