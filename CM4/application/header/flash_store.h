/*
 * flash_store.h
 *
 * Parameter sets with their names, and the board name, in the QSPI flash.
 * Spec: Documents_Tools/specs/Done/parameter_sets_qspi/parameter_sets_qspi.md
 *
 * Outcomes show in PARAMS_STORE_STATUS (flash_store_status_t) and in the
 * PARAMS_*_WARNING_BIT bits of WARNINGS.
 */

#ifndef FLASH_STORE_H_
#define FLASH_STORE_H_

#include <stdbool.h>
#include <stdint.h>

#include <FreeRTOS.h>
#include <task.h>

#include "apptypes.h"
#include "dsParameters.h"
#include "fw_image.h"
#include "crash_record.h"
#include "event_history.h"

#define FLASH_STORE_NAME_BYTES  32u     /* name of a set: 31 characters and the end byte */

extern TaskHandle_t xCreatedFlashStoreTask;

void task_app_flash_store_create(void);

/* Boot, before the scheduler and after mx25l_init(): replace `pars` (holding
 * the defaults) with the active set, and read the board name. Never writes.
 * MEMORY_RESET held for FLASH_STORE_FACTORY_RESET_MS skips the load. */
void flash_store_boot_load(ds_parameters_t *pars);

/* What boot did: PARAMS_STORE_STATUS value and WARNINGS bits. */
flash_store_status_t flash_store_boot_status(void);
uint32_t             flash_store_boot_warnings(void);
/* True if the boot found no usable set, so the board runs on the defaults. */
bool                 flash_store_boot_on_defaults(void);

/* Active (boot) set, and the sets holding a valid copy (bit k = set k). */
uint32_t flash_store_active_set(void);
uint32_t flash_store_sets_valid(void);
/* UTC write time (UNIX s) of the active set's stored copy, 0 = not known
 * (spec rtc_timestamps): the PARAMS_SAVE_TIME register at boot. */
uint32_t flash_store_active_save_time(void);
/* UTC write time (UNIX s) of the firmware update record, 0 = not known:
 * the FW_UPDATE_TIME register at boot. */
uint32_t flash_store_fw_record_time(void);

/* Save Parameters: snapshot `pars` and the board name into the selected set
 * (PARAMS_SET). Any machine state, so it does not go through the Machine. Returns at
 * once: refusal_NONE = accepted. PARAMS_STORE_STATUS gives the result. */
refusal_t flash_store_request_save(const ds_parameters_t *pars);

/* Load Parameters: machine_command(machine_message_LOAD_PARAMETERS) loads the selected set into
 * PARS and makes it the active set. These functions are the part of the store in it,
 * only for m_rules[] in machine.c:
 * start_load the flash answers and no other request runs: reserve the store and send the Load.
 *            Only the Machine task calls it
 * refused    the Load does not come: show it in PARAMS_STORE_STATUS
 * is_loading from start_load until the Load is finished */
refusal_t flash_store_start_load(void);
void      flash_store_load_refused(refusal_t why);
bool      flash_store_is_loading(void);

/* True if PARAMS_SET may select `set`. Selecting has no other effect. */
bool flash_store_select(uint32_t set);

/* Names of the parameter sets (spec parameter_set_names). A Save keeps the
 * name of its set. `set` is 0..FLASH_STORE_SET_COUNT-1; the consoles and DSHub
 * show 1..8. */

/* True if `name` is a permitted name: at most 31 printable ASCII characters. */
bool flash_store_name_ok(const char *name);

/* Give a stored set a new name ("" removes it). The parameters and the save
 * time of the set do not change. Any machine state. Waits for the write; task
 * context only, never from the store task. The caller checks the control.
 * SAVED, UNCHANGED, REFUSED (empty set, bad set number or name), BUSY (a save
 * or a load is in progress), FAILED or OFFLINE. */
flash_store_status_t flash_store_rename(uint32_t set, const char *name);

/* Copy the name of a set, "" if it has none. */
void flash_store_set_name(uint32_t set, char name[FLASH_STORE_NAME_BYTES]);

/* Board name from the system record, or NULL if none is stored. */
const char *flash_store_board_name(void);

/* ------------------------------------------------------------------------ *
 * Firmware update (fw_image.h): the QSPI slot NEW and the update record.
 * Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md (U7 = A)
 *
 * The store task does the QSPI work, so the update and the parameter sets
 * never use the chip at the same time. Each call blocks the calling task
 * until the work is done. Call from task context, never from the store task.
 * Before the scheduler starts, the record read and write work directly.
 * ------------------------------------------------------------------------ */
typedef enum
{
    fw_store_OK = 0,
    fw_store_EMPTY,             /* record read: no valid copy */
    fw_store_FLASH_ERROR,       /* the QSPI driver failed */
    fw_store_VERIFY_ERROR,      /* the read-back differs from the data */
    fw_store_ARG,               /* offset or length outside the slot, or not aligned */
    fw_store_OFFLINE            /* the QSPI flash is not available */
} fw_store_result_t;

/* Erase the 4 KB sector at `offset` in the slot NEW, program `len` bytes
 * (1..4096) of `data`, and read them back. `offset` is 4 KB aligned. */
fw_store_result_t flash_store_fw_stage(uint32_t offset, const void *data, uint32_t len);

/* Read `len` bytes (1..4096) at `offset` in the slot NEW. */
fw_store_result_t flash_store_fw_read(uint32_t offset, void *dst, uint32_t len);

/* Write the update record as the new newest copy. */
fw_store_result_t flash_store_fw_record_write(const fw_record_t *record);

/* Read the newest valid update record. fw_store_EMPTY: none was written. */
fw_store_result_t flash_store_fw_record_read(fw_record_t *record);

/* Crash log (crash_log.h), through the store task. Read the record at ring
 * index 0..CRASH_LOG_RECORDS-1: fw_store_OK if it is valid, fw_store_EMPTY if
 * not. Task context only. */
fw_store_result_t flash_store_crash_read(uint32_t index, crash_record_t *record);

/* Event `seq` of the history (event_history.h) from the flash: fw_store_OK, or
 * fw_store_EMPTY if there is no such record. Task context only. */
fw_store_result_t flash_store_history_read(uint32_t seq, event_t *event);

/* Erase the crash log. Task context only. */
fw_store_result_t flash_store_crash_clear(void);

#endif /* FLASH_STORE_H_ */
