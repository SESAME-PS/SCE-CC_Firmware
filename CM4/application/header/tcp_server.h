/*
 * tcp_server.h
 *
 * One-client TCP server for the application servers (TCP CLI, log dump,
 * debug log). Spec: Documents_Tools/specs/Done/tcp_servers/tcp_servers.md
 *
 * - One listen socket for the life of the task (no
 *   FREERTOS_SO_REUSE_LISTEN_SOCKET). A connect that the host gives up does
 *   not change it, so the port cannot lock.
 * - One client is served. The session loop calls tcp_server_poll() often.
 *   A second client from another IP address gets a FIN. A new client from
 *   the IP address of the served client replaces the old session.
 */

#ifndef TCP_SERVER_H_
#define TCP_SERVER_H_

#include <stdint.h>

#include <FreeRTOS.h>
#include <task.h>
#include <FreeRTOS_IP.h>
#include <FreeRTOS_Sockets.h>

/* Buffer and window sizes of each session socket. */
typedef struct
{
    int32_t lRxBufSize;     /* bytes */
    int32_t lRxWinSize;     /* MSS */
    int32_t lTxBufSize;     /* bytes */
    int32_t lTxWinSize;     /* MSS */
} tcp_server_config_t;

typedef struct
{
    Socket_t    xListen;    /* listen socket, open for the life of the task */
    Socket_t    xClient;    /* served client, or FREERTOS_INVALID_SOCKET */
    Socket_t    xNext;      /* client taken from the listen queue, not served yet */
    uint32_t    ulClientIP; /* IPv4 address of xClient (network order) */
    uint32_t    ulNextIP;   /* IPv4 address of xNext (network order) */
    TickType_t  xLastPoll;  /* last time tcp_server_poll() looked at the queue */
    uint16_t    usPort;
} tcp_server_t;

/* Result of tcp_server_poll(). */
typedef enum
{
    tcp_server_KEEP = 0,    /* continue the session */
    tcp_server_REPLACED,    /* same-IP takeover: xClient is a new session; reset the session state */
    tcp_server_CLIENT_LEFT  /* the served client has closed: end the session */
} tcp_server_event_t;

/* Open the listen socket. Tries again every TCP_SERVER_RETRY_MS until it works. */
void tcp_server_open(tcp_server_t *pxServer, uint16_t usPort, const tcp_server_config_t *pxConfig);

/* Wait for a client, and make it the served client. Returns xClient.
 * The client socket has a receive timeout of TCP_SERVER_ACCEPT_POLL_MS. */
Socket_t tcp_server_accept(tcp_server_t *pxServer);

/* As tcp_server_accept(), but do not wait: returns FREERTOS_INVALID_SOCKET if
 * no client waits. For a task that waits on its message queue: the function of
 * tcp_server_on_client() sends it a message. */
Socket_t tcp_server_accept_now(tcp_server_t *pxServer);

/* The IP task calls pxFunction when a client connects. It must not wait. */
void tcp_server_on_client(tcp_server_t *pxServer, void (*pxFunction)(Socket_t xSocket));

/* Look at the listen queue (at most once each TCP_SERVER_ACCEPT_POLL_MS).
 * Call it from the session loop after each receive. */
tcp_server_event_t tcp_server_poll(tcp_server_t *pxServer);

/* Close the served client (FIN, then wait for the close, at most
 * TCP_SERVER_CLOSE_TIMEOUT_MS). The listen socket stays open. */
void tcp_server_close(tcp_server_t *pxServer);

#endif /* TCP_SERVER_H_ */
