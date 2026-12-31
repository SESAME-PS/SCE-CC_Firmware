/*
 * tcp_server.c
 *
 * One-client TCP server for the application servers.
 * Spec: Documents_Tools/specs/Done/tcp_servers/tcp_servers.md
 *
 * The pattern is the one of the datastream TCP server (dsTCP.c, v0.3.5.0):
 * one listen socket with a backlog of 2, a poll of the listen queue from the
 * session loop, and a FIN to a refused client. The difference: a new client
 * from the IP address of the served client replaces the old session (a host
 * that lost its connection can connect again at once).
 */

#include "tcp_server.h"

#include <stdio.h>
#include <string.h>

#include "application_config.h"
#include "TCPDebugLog.h"

/* Send a FIN to a socket, give the IP task time to send it, then free the socket.
 * FreeRTOS_closesocket() alone sends nothing, and the client would wait for
 * its own timeout. The IP task has a higher priority and sends the FIN within
 * the delay. */
static void prvEndConnection(Socket_t xSocket)
{
    FreeRTOS_shutdown(xSocket, FREERTOS_SHUT_RDWR);
    vTaskDelay(pdMS_TO_TICKS(TCP_SERVER_REFUSE_DELAY_MS));
    FreeRTOS_closesocket(xSocket);
}

/* Take a client from the listen queue. Wait at most xTimeout ticks
 * (portMAX_DELAY: until one connects; 0: no wait).
 * Returns the socket, or FREERTOS_INVALID_SOCKET. */
static Socket_t prvAcceptFor(tcp_server_t *pxServer, TickType_t xTimeout, uint32_t *pulIP)
{
    struct freertos_sockaddr xAddress;
    socklen_t xSize = sizeof(xAddress);
    Socket_t xNew;

    /* The receive timeout of a listen socket is the accept() timeout. */
    FreeRTOS_setsockopt(pxServer->xListen, 0, FREERTOS_SO_RCVTIMEO, &xTimeout, sizeof(xTimeout));
    memset(&xAddress, 0, sizeof(xAddress));
    xNew = FreeRTOS_accept(pxServer->xListen, &xAddress, &xSize);

    /* FreeRTOS_accept() returns NULL on a timeout, and FREERTOS_INVALID_SOCKET on an error. */
    if ((xNew == NULL) || (xSocketValid(xNew) != pdTRUE))
    {
        return FREERTOS_INVALID_SOCKET;
    }
    *pulIP = xAddress.sin_address.ulIP_IPv4;
    return xNew;
}

/* Take a client from the listen queue. xWait: wait until one connects. */
static Socket_t prvAccept(tcp_server_t *pxServer, BaseType_t xWait, uint32_t *pulIP)
{
    return prvAcceptFor(pxServer, (xWait != pdFALSE) ? portMAX_DELAY : 0U, pulIP);
}

/* Make xSocket the served client. Its receive timeout makes the session loop
 * call tcp_server_poll() at least every TCP_SERVER_ACCEPT_POLL_MS. */
static void prvServe(tcp_server_t *pxServer, Socket_t xSocket, uint32_t ulIP)
{
    TickType_t xTimeout = pdMS_TO_TICKS(TCP_SERVER_ACCEPT_POLL_MS);

    FreeRTOS_setsockopt(xSocket, 0, FREERTOS_SO_RCVTIMEO, &xTimeout, sizeof(xTimeout));
    pxServer->xClient    = xSocket;
    pxServer->ulClientIP = ulIP;
    pxServer->xLastPoll  = xTaskGetTickCount();
}

static Socket_t prvOpenListenSocket(uint16_t usPort, const tcp_server_config_t *pxConfig)
{
    struct freertos_sockaddr xBindAddress;
    WinProperties_t xWinProps;
    Socket_t xSocket;

    xSocket = FreeRTOS_socket(FREERTOS_AF_INET, FREERTOS_SOCK_STREAM, FREERTOS_IPPROTO_TCP);
    if (xSocketValid(xSocket) != pdTRUE)
    {
        return FREERTOS_INVALID_SOCKET;
    }

    /* Each connected socket copies the sizes from the listen socket. */
    xWinProps.lRxBufSize = pxConfig->lRxBufSize;
    xWinProps.lRxWinSize = pxConfig->lRxWinSize;
    xWinProps.lTxBufSize = pxConfig->lTxBufSize;
    xWinProps.lTxWinSize = pxConfig->lTxWinSize;
    FreeRTOS_setsockopt(xSocket, 0, FREERTOS_SO_WIN_PROPERTIES, &xWinProps, sizeof(xWinProps));

    /* Clear the whole address: FreeRTOS_bind() reads sin_family and sin_address too. */
    memset(&xBindAddress, 0, sizeof(xBindAddress));
    xBindAddress.sin_family = FREERTOS_AF_INET;
    xBindAddress.sin_port   = FreeRTOS_htons(usPort);

    if ((FreeRTOS_bind(xSocket, &xBindAddress, sizeof(xBindAddress)) != 0) ||
        (FreeRTOS_listen(xSocket, TCP_SERVER_LISTEN_BACKLOG) != 0))
    {
        FreeRTOS_closesocket(xSocket);
        return FREERTOS_INVALID_SOCKET;
    }
    return xSocket;
}

void tcp_server_open(tcp_server_t *pxServer, uint16_t usPort, const tcp_server_config_t *pxConfig)
{
    char cMessage[48];

    memset(pxServer, 0, sizeof(*pxServer));
    pxServer->xClient = FREERTOS_INVALID_SOCKET;
    pxServer->xNext   = FREERTOS_INVALID_SOCKET;
    pxServer->usPort  = usPort;

    /* No free socket or memory must not halt the CM4: log, wait, try again. */
    for (;;)
    {
        pxServer->xListen = prvOpenListenSocket(usPort, pxConfig);
        if (pxServer->xListen != FREERTOS_INVALID_SOCKET)
        {
            break;
        }
        snprintf(cMessage, sizeof(cMessage), "TCP port %u: open failed, retry\n", (unsigned)usPort);
        print_debug(cMessage);
        vTaskDelay(pdMS_TO_TICKS(TCP_SERVER_RETRY_MS));
    }
}

Socket_t tcp_server_accept(tcp_server_t *pxServer)
{
    Socket_t xSocket;
    uint32_t ulIP = 0U;

    /* Serve the client that the last session left in xNext, or wait for one. */
    if (pxServer->xNext != FREERTOS_INVALID_SOCKET)
    {
        xSocket = pxServer->xNext;
        ulIP    = pxServer->ulNextIP;
        pxServer->xNext = FREERTOS_INVALID_SOCKET;
    }
    else
    {
        do
        {
            xSocket = prvAccept(pxServer, pdTRUE, &ulIP);
        } while (xSocket == FREERTOS_INVALID_SOCKET);
    }

    prvServe(pxServer, xSocket, ulIP);
    return xSocket;
}

Socket_t tcp_server_accept_now(tcp_server_t *pxServer)
{
    Socket_t xSocket;
    uint32_t ulIP = 0U;

    /* Serve the client that the last session left in xNext, or look for one. */
    if (pxServer->xNext != FREERTOS_INVALID_SOCKET)
    {
        xSocket = pxServer->xNext;
        ulIP    = pxServer->ulNextIP;
        pxServer->xNext = FREERTOS_INVALID_SOCKET;
    }
    else
    {
        xSocket = prvAccept(pxServer, pdFALSE, &ulIP);
        if (xSocket == FREERTOS_INVALID_SOCKET)
        {
            return FREERTOS_INVALID_SOCKET;
        }
    }
    prvServe(pxServer, xSocket, ulIP);
    return xSocket;
}

void tcp_server_on_client(tcp_server_t *pxServer, void (*pxFunction)(Socket_t xSocket))
{
    FreeRTOS_setsockopt(pxServer->xListen, 0, FREERTOS_SO_WAKEUP_CALLBACK, (const void *)pxFunction, sizeof(pxFunction));
}

tcp_server_event_t tcp_server_poll(tcp_server_t *pxServer)
{
    if ((xTaskGetTickCount() - pxServer->xLastPoll) < pdMS_TO_TICKS(TCP_SERVER_ACCEPT_POLL_MS))
    {
        return tcp_server_KEEP;
    }
    pxServer->xLastPoll = xTaskGetTickCount();

    if (pxServer->xNext == FREERTOS_INVALID_SOCKET)
    {
        pxServer->xNext = prvAccept(pxServer, pdFALSE, &pxServer->ulNextIP);
        if (pxServer->xNext == FREERTOS_INVALID_SOCKET)
        {
            return tcp_server_KEEP;     /* nobody waits */
        }
    }

    /* After the client's FIN the state is CLOSE_WAIT, which is not connected:
     * the served client has left, so serve the waiting one next. */
    if (FreeRTOS_issocketconnected(pxServer->xClient) != pdTRUE)
    {
        return tcp_server_CLIENT_LEFT;
    }

    /* Same host again (for example after it lost the connection): the new
     * session replaces the old one at once. */
    if (pxServer->ulNextIP == pxServer->ulClientIP)
    {
        Socket_t xNew = pxServer->xNext;

        pxServer->xNext = FREERTOS_INVALID_SOCKET;
        prvEndConnection(pxServer->xClient);
        prvServe(pxServer, xNew, pxServer->ulNextIP);
        return tcp_server_REPLACED;
    }

    /* Another host: one client at a time, so refuse it. */
    prvEndConnection(pxServer->xNext);
    pxServer->xNext = FREERTOS_INVALID_SOCKET;
    return tcp_server_KEEP;
}

void tcp_server_close(tcp_server_t *pxServer)
{
    TickType_t xStart;

    if (pxServer->xClient == FREERTOS_INVALID_SOCKET)
    {
        return;
    }

    /* Send a FIN, then wait until FreeRTOS_recv() reports the close. */
    FreeRTOS_shutdown(pxServer->xClient, FREERTOS_SHUT_RDWR);
    xStart = xTaskGetTickCount();
    while ((xTaskGetTickCount() - xStart) < pdMS_TO_TICKS(TCP_SERVER_CLOSE_TIMEOUT_MS))
    {
        if (FreeRTOS_recv(pxServer->xClient, NULL, ipconfigTCP_MSS, FREERTOS_MSG_DONTWAIT) < 0)
        {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    FreeRTOS_closesocket(pxServer->xClient);
    pxServer->xClient = FREERTOS_INVALID_SOCKET;
}
