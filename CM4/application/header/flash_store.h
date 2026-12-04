/*
 * flash_store.h
 *
 * Parameter sets and the board name in the QSPI flash.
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

extern TaskHandle_t xCreatedFlashStoreTask;

void task_app_flash_store_create(void);

/* Boot, before the scheduler and after mx25l_init(): replace `pars` (holding
 * the defaults) with the active set, and read the board name. Never writes.
 * MEMORY_RESET held for FLASH_STORE_FACTORY_RESET_MS skips the load. */
void flash_store_boot_load(ds_parameters_t *pars);

/* What boot did: PARAMS_STORE_STATUS value and WARNINGS bits. */
flash_store_status_t flash_store_boot_status(void);
uint32_t             flash_store_boot_warnings(void);

/* Active (boot) set, and the sets holding a valid copy (bit k = set k). */
uint32_t flash_store_active_set(void);
uint32_t flash_store_sets_valid(void);

/* Save Parameters: snapshot `pars` and the board name into the selected set
 * (PARAMS_SET). Any machine state. Returns at once; false if refused. */
bool flash_store_request_save(const ds_parameters_t *pars);

/* Load Parameters: load the selected set into `pars` and make it the active
 * set. Only in OFF/INTERLOCK with no calibration running. Returns at once;
 * false if refused. An empty set is refused later, leaving `pars` alone. */
bool flash_store_request_load(ds_parameters_t *pars);

/* True if PARAMS_SET may select `set`. Selecting has no other effect. */
bool flash_store_select(uint32_t set);

/* Board name from the system record, or NULL if none is stored. */
const char *flash_store_board_name(void);

#endif /* FLASH_STORE_H_ */
