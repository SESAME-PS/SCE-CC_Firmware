/*
 * ad7606c_params.h
 *
 * The AD7606_* datastream parameters <-> ad7606c_settings_t.
 *
 * The parameters are what the operator edits and what will be stored in flash;
 * ad7606c_settings_t is what crosses to CM7 in shared memory. These two
 * functions are the only place the field-by-field mapping lives, and the
 * defaults come from AD7606C_SETTINGS_DEFAULT, so there is one definition of
 * them for boot, for the parameter initialiser and for a restore-defaults
 * command.
 */

#ifndef AD7606C_PARAMS_H_
#define AD7606C_PARAMS_H_

#include <stdbool.h>

#include "dsParameters.h"
#include "ad7606c_settings.h"

/* Write the compiled defaults into the AD7606_* parameters. Touches nothing else. */
void ad7606c_params_set_defaults(ds_parameters_t *pars);

/* Copy the AD7606_* parameters into a settings block, unvalidated - CM7
 * validates, because it is the side that must never trust shared memory. */
void ad7606c_params_to_settings(const ds_parameters_t *pars, ad7606c_settings_t *settings);

/* The AD7606_* parameters pass ad7606c_validate(). */
bool ad7606c_params_valid(void);

/*
 * Ask CM7 to program the chip from the current AD7606_* parameters. Returns
 * false - and sends nothing - if a request is already in flight or the
 * parameters fail ad7606c_validate(), or if the ANA board expander does not
 * apply the input switches within ANA_SWITCH_TIMEOUT_MS; otherwise the
 * request number, for ad7606c_wait_configured(), goes in *request. Sets the
 * input switches first (spec adc_input_range, IR3), so it blocks for up to
 * ANA_SWITCH_TIMEOUT_MS. Only the ANA18b task calls it: the Machine checked the
 * state before.
 */
bool ad7606c_request_configure(uint32_t *request);

/*
 * Wait up to timeout_ms for CM7 to finish `request`. Returns the resulting
 * ad7606c_status_t, or ad7606c_status_BUSY on timeout. Blocking; task context.
 */
uint32_t ad7606c_wait_configured(uint32_t request, uint32_t timeout_ms);

#endif /* AD7606C_PARAMS_H_ */
