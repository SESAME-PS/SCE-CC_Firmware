/*
 * value_check.h
 *
 * Write-time checks for parameter and register values. datastream calls them
 * through dsParameterValidateCallback() / dsRegisterValidateCallback() before
 * a value from DSHub or the CLI is stored; a refused value is never written
 * and the sender gets VALUE_ERROR.
 *
 * Only these writes are checked. Whole-set loads (boot, Load Parameters) are
 * not: a set can only have been saved from checked values, and the store's
 * CRC guarantees it comes back unchanged.
 */

#ifndef VALUE_CHECK_H_
#define VALUE_CHECK_H_

#include <stdbool.h>
#include <stdint.h>

/* True if `value` may be written to parameter word `address`. */
bool value_check_parameter(uint16_t address, uint32_t value);

/* True if `volts` is in the range V_PS_SETPOINT_MIN to V_PS_SETPOINT_MAX. */
bool value_check_setpoint(float volts);

/* True if `value` may be written to register word `address`. */
bool value_check_register(uint16_t address, uint32_t value);

#endif /* VALUE_CHECK_H_ */
