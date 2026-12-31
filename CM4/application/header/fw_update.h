/*
 * fw_update.h
 *
 * Firmware update: download into the QSPI slot NEW, then (target T8) a copy
 * into the inactive flash bank and a bank swap. Image format: fw_image.h.
 * Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md
 *
 * The protocol core (this module) does not know the transport. A transport
 * (fw_update_tcp.c) gives it the received bytes and sends its replies.
 */

#ifndef FW_UPDATE_H_
#define FW_UPDATE_H_

#include <stdbool.h>
#include <stdint.h>

#include <FreeRTOS.h>
#include <task.h>

#include "fw_image.h"
#include "apptypes.h"

extern TaskHandle_t xCreatedFwUpdateTask;

/* Boot, before the scheduler, after mx25l_init() and before dsInitialize():
 * read the update record. Never writes. */
void fw_update_boot(void);

/* Physical bank that runs the code: 1 or 2 (from SWAP_BANK). */
uint32_t fw_update_active_bank(void);

/* WARNINGS bits that the boot found (FW_UPDATE_WARNING_BIT or 0). */
uint32_t fw_update_boot_warnings(void);

/* Boot values of the FW_* registers (registers.c calls these). */
uint32_t fw_update_boot_state(void);
uint32_t fw_update_staged_version(void);
uint32_t fw_update_other_version(void);
uint32_t fw_update_last_result(void);
uint32_t fw_update_last_error(void);

void task_app_fw_update_create(void);

/* Apply (command 20) and rollback (command 21): machine_command(machine_message_INSTALL_FIRMWARE or
 * _ROLL_BACK_FIRMWARE), in OFF or INTERLOCK. These functions are the part of the update in it,
 * only for m_rules[] in machine.c:
 * start       there is an image, and no download or installation runs: reserve the update and
 *             send the message. Only the Machine task calls it
 * ..._refused the work does not come: show it in FW_UPDATE_ERROR
 * is_working  from start until the work ended. The machine stays in OFF or INTERLOCK */
refusal_t fw_update_start(fw_update_message_t message);
void      fw_update_install_refused(refusal_t why);
void      fw_update_rollback_refused(refusal_t why);
bool      fw_update_is_working(void);

/* ------------------------------------------------------------------------ *
 * Session interface for a transport. All calls come from the update task.
 * ------------------------------------------------------------------------ */

/* Send one reply to the client. Returns false if the send failed. */
typedef bool (*fw_update_send_t)(const fw_reply_t *reply, void *ctx);

/* A client connected: start a new session. */
void fw_update_session_begin(fw_update_send_t send, void *ctx);

/* Bytes from the client. Returns false when the session must end (the image
 * is staged, or an error was replied). */
bool fw_update_session_data(const uint8_t *data, uint32_t len);

/* No data came in the last receive time. Returns false on a timeout. */
bool fw_update_session_tick(void);

/* The transport ends the session (client gone, or replaced). A download that
 * did not finish ends with `reason`. */
void fw_update_session_end(fw_error_t reason);

/* TCP transport (fw_update_tcp.c), port FW_UPDATE_PORT. */
void fw_update_tcp_open(void);
/* Serve one waiting client to the end of its session. False if none waits.
 * fw_update_message_CLIENT_CONNECTED tells the task that a client connected. */
bool fw_update_tcp_serve(void);

#endif /* FW_UPDATE_H_ */
