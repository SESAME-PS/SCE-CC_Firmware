/*
 * fw_update_tcp.c
 *
 * TCP transport of the firmware update: one client on FW_UPDATE_PORT
 * (tcp_server.c). It gives the received bytes to the protocol core
 * (fw_update.c) and sends the core's 8-byte replies.
 * Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md (U1 = A)
 */

#include "fw_update.h"

#include "application_config.h"
#include "apptypes.h"
#include "task_message.h"
#include "tcp_server.h"

static tcp_server_t m_server;
static uint8_t      m_rx[1460];         /* one TCP segment */

static bool tcp_send(const fw_reply_t *reply, void *ctx)
{
    tcp_server_t *server = (tcp_server_t *)ctx;
    return FreeRTOS_send(server->xClient, reply, sizeof(*reply), 0) == (BaseType_t)sizeof(*reply);
}

/* The IP task calls it when a client connects. */
static void client_connected(Socket_t socket)
{
    (void)socket;
    (void)task_send_once(task_id_FW_UPDATE, fw_update_message_CLIENT_CONNECTED);
}

void fw_update_tcp_open(void)
{
    static const tcp_server_config_t config =
    {
        .lRxBufSize = FW_UPDATE_RX_BUFFER_SIZE,
        .lRxWinSize = FW_UPDATE_RX_WINDOW_MSS,
        .lTxBufSize = FW_UPDATE_TX_BUFFER_SIZE,
        .lTxWinSize = FW_UPDATE_TX_WINDOW_MSS
    };
    tcp_server_open(&m_server, FW_UPDATE_PORT, &config);
    tcp_server_on_client(&m_server, client_connected);
    // A client that connected before the line above gave no message.
    client_connected(FREERTOS_INVALID_SOCKET);
}

bool fw_update_tcp_serve(void)
{
    if (tcp_server_accept_now(&m_server) == FREERTOS_INVALID_SOCKET)
    {
        return false;
    }
    fw_update_session_begin(tcp_send, &m_server);

    for (;;)
    {
        // A return of 0 is the receive timeout (TCP_SERVER_ACCEPT_POLL_MS): no data.
        const BaseType_t n = FreeRTOS_recv(m_server.xClient, m_rx, sizeof(m_rx), 0);
        if (n > 0)
        {
            if (!fw_update_session_data(m_rx, (uint32_t)n))
            {
                break;
            }
        }
        else if (n < 0)
        {
            // The connection is closed or broken.
            fw_update_session_end(fw_error_CONNECTION_LOST);
            break;
        }
        else if (!fw_update_session_tick())
        {
            break;
        }

        // Look for a waiting client: refuse another host, or let the same host
        // take the session over (the old download ends).
        const tcp_server_event_t event = tcp_server_poll(&m_server);
        if (event == tcp_server_CLIENT_LEFT)
        {
            fw_update_session_end(fw_error_CONNECTION_LOST);
            break;
        }
        if (event == tcp_server_REPLACED)
        {
            fw_update_session_end(fw_error_REPLACED);
            fw_update_session_begin(tcp_send, &m_server);
        }
    }

    // Close the client (FIN, then wait for its close). The listen socket stays open.
    tcp_server_close(&m_server);
    return true;
}
