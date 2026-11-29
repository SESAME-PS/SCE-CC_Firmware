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

#include "dsParameters.h"
#include "ad7606c_settings.h"

/* Write the compiled defaults into the AD7606_* parameters. Touches nothing else. */
void ad7606c_params_set_defaults(ds_parameters_t *pars);

/* Copy the AD7606_* parameters into a settings block, unvalidated - CM7
 * validates, because it is the side that must never trust shared memory. */
void ad7606c_params_to_settings(const ds_parameters_t *pars, ad7606c_settings_t *settings);

#endif /* AD7606C_PARAMS_H_ */
