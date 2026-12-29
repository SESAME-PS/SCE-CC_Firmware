/*
 * registers.c
 *
 * Created: 3/16/2021 1:51:55 PM
 *  Author: Sofian
 */ 

#include "registers.h"

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_CLI.h"
//#include "FreeRTOSIPConfig.h"

/* Standard includes. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Other includes. */
#include <math.h>
#include "printf.h"
#include "fw_version.h"
#include "ana_board.h"
#include "application_config.h"
#include "dsParameters.h"
#include "application_commands.h"

#include "dsRegisters.h"
#include "flash_store.h"
#include "fw_update.h"
#include "crash_log.h"
#include "value_check.h"

// Union used to read and write parameters as binary
union Register
{
    uint32_t    ivalue;
    float       fvalue;
};

/*
 * Register the commands for flash handling
 */
static void     vRegisterRegisters_CLICommands( void );

/*************************************
    CLI commands callback functions
 ************************************/

/*
 * Implements set register value as an integer.
 */
static BaseType_t  prvwrite_Register( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implements read register value as an integer.
 */
static BaseType_t  prvread_Register( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*************************************
        CLI commands structures
 ************************************/
/* Structure that defines the "PAR:W:INT <LIST> <ADDRESS> <VALUE> <DataType:i,f>" command line command. */
static const   CLI_Command_Definition_t writeRegister =
{
    "REG:W",
    "\r\nREG:W <ADDRESS> <VALUE> <DataType:i,f>:\r\n Write Integer[i] or Float[f] into <ADDRESS>ed location in register struct.\r\n",
    prvwrite_Register, /* The function to run. */
    3 /* two parameters expected. */
};

/* Structure that defines the "PAR:R <LIST> <ADDRESS> <DataType:i,f>" command line command. */
static const   CLI_Command_Definition_t readRegister =
{
    "REG:R",
    "\r\nREG:R <ADDRESS> <DataType:i,f> :\r\n Read Integer[i] or Float[f] from <ADDRESS>ed location in temp register struct.\r\n",
    prvread_Register, /* The function to run. */
    2 /* one parameter expected. */
};

/*************************************
        Function definitions
 ************************************/

static BaseType_t prvwrite_Register( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    char            *pcAddress, *pcValue, *pcDataType;
    BaseType_t      xParameterStringLength;
    uint32_t        address;
    union Register  reg;
    reply_t         reply;    

    /* Obtain the data type for value to be written in that address. 
    Getting last parameter because text needs to be nulled at the end*/
    pcDataType = ( char * ) FreeRTOS_CLIGetParameter
                                    (
                                        pcCommandString,  /* The command string itself. */
                                        3,      /* Return the second parameter. */
                                        &xParameterStringLength /* Store the parameter string length. */
                                    );

    /* Sanity check something was returned. */
    configASSERT( pcDataType );
    
    /* this should be either i or f, give error if anything else. */
    if ( xParameterStringLength != 1)
    {
        strcat( pcWriteBuffer, SYNTAX_ERROR.string);
        return pdFALSE;
    }
    
    /* Obtain the value to be written in that address. 
    Getting value first because text needs to be nulled at the end*/
    pcValue = ( char * ) FreeRTOS_CLIGetParameter
                                    (
                                        pcCommandString,  /* The command string itself. */
                                        2,      /* Return the second parameter. */
                                        &xParameterStringLength /* Store the parameter string length. */
                                    );

    /* Sanity check something was returned. */
    configASSERT( pcValue );
    /* Terminate the string. */
    pcValue[ xParameterStringLength ] = 0x00;
    
    if (pcDataType[0] == 'i')
    {
        reg.ivalue = strtoul(pcValue, NULL, 0);
    }
    else if (pcDataType[0] == 'f')
    {
        reg.fvalue = strtof(pcValue, NULL);
    }
    else
    {
        strcat( pcWriteBuffer, SYNTAX_ERROR.string);
        return pdFALSE;
    }
    
    /* Obtain the address of the parameter. */
    pcAddress = ( char * ) FreeRTOS_CLIGetParameter
                                (
                                    pcCommandString,  /* The command string itself. */
                                    1,      /* Return the first parameter. */
                                    &xParameterStringLength /* Store the parameter string length. */
                                );

    /* Sanity check something was returned. */
    configASSERT( pcAddress );
    /* Terminate the string. */
    pcAddress[ xParameterStringLength ] = 0x00;
    address = strtoul(pcAddress, NULL, 0);
    
    dsSetRegister((uint16_t)address, reg.ivalue, &reply);

    strcat( pcWriteBuffer, reply.string);

    return pdFALSE;
}

static BaseType_t  prvread_Register( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    char            *pcAddress, *pcDataType;
    BaseType_t      xParameterStringLength;
    uint32_t        address;
    union Register  reg;
    reply_t         reply;

    /* Obtain the data type for value to be written in that address. 
    Getting last parameter because text needs to be nulled at the end*/
    pcDataType = ( char * ) FreeRTOS_CLIGetParameter
                                    (
                                        pcCommandString,  /* The command string itself. */
                                        2,      /* Return the second parameter. */
                                        &xParameterStringLength /* Store the parameter string length. */
                                    );

    /* Sanity check something was returned. */
    configASSERT( pcDataType );
    
    /* this should be either i or f, give error if anything else. */
    if ( xParameterStringLength != 1)
    {
        strcat( pcWriteBuffer, SYNTAX_ERROR.string);
        return pdFALSE;
    }

    /* Obtain the address of the parameter. */
    pcAddress = ( char * ) FreeRTOS_CLIGetParameter
                                (
                                    pcCommandString,  /* The command string itself. */
                                    1,      /* Return the first parameter. */
                                    &xParameterStringLength /* Store the parameter string length. */
                                );

    /* Sanity check something was returned. */
    configASSERT( pcAddress );
    /* Terminate the string. */
    pcAddress[ xParameterStringLength ] = 0x00;
    address = strtoul(pcAddress, NULL, 0);

    reg.ivalue = dsGetRegister((uint16_t)address, &reply);
    
    if (reply.val == READ_REGISTER_OK.val)
    {
        if (pcDataType[0] == 'i')
        {
            sprintf(pcWriteBuffer, "%lu\r\n", reg.ivalue);
        }
        else if (pcDataType[0] == 'f')
        {
            sprintf(pcWriteBuffer, "%e\r\n", reg.fvalue);
        }
        else
        {
            strcat( pcWriteBuffer, SYNTAX_ERROR.string);
        }
    }
    else
    {
        strcat( pcWriteBuffer, reply.string);
    }
    
    return pdFALSE;
}

void vRegisterRegisters_CLICommands( void )
{
    /* Register all the command line commands defined immediately above. */
    FreeRTOS_CLIRegisterCommand( &writeRegister );
    FreeRTOS_CLIRegisterCommand( &readRegister );
}

// The first read/write register is V_PS_SETPOINT. A wrong count refuses writes to
// it, or permits writes to a status register.
_Static_assert((offsetof(ds_register_names_t, V_PS_SETPOINT) / sizeof(uint32_t)) == DS_REGISTERS_READ_ONLY_COUNT,
               "DS_REGISTERS_READ_ONLY_COUNT must change with the register map");

void dsInitializeRegisters(ds_registers_t * regList)
{
    regList->byName.FIRMWARE_VERSION                   = FW_VERSION_FLOAT;
    
    regList->byName.INTERLOCKS                         = NO_INTERLOCKS;
    regList->byName.FIRST_INTERLOCK                    = NO_INTERLOCKS;
    regList->byName.SECOND_INTERLOCK                   = NO_INTERLOCKS;
    regList->byName.FIRST_INTERLOCK_TIME               = 0;
    regList->byName.SECOND_INTERLOCK_TIME              = 0;

    // Starts with whatever the parameter boot load has to report (restored an
    // older record / running on defaults); Reset clears it like any warning.
    regList->byName.WARNINGS                           = NO_WARNINGS | flash_store_boot_warnings() |
                                                         ana_board_boot_warnings() |
                                                         fw_update_boot_warnings() |
                                                         crash_log_boot_warnings();

    // The registers that start from a parameter; a Load Parameters sets
    // them again (flash_store.c). Gains, filter divider and interlock limits
    // have no register: the firmware reads the parameters. After WARNINGS,
    // because it can set a warning.
    registers_parameters_loaded(&PARS);

    // ADC board: the temperature reads NaN until the TMP117 first answers.
    // The expander outputs have no register: the firmware sets them
    // (spec adc_input_range); ANA_GPIO_APPLIED shows them.
    regList->byName.ANA_TEMPERATURE                    = NAN;
    // ANA board I2C: the boot result of ana_board_init(). Nothing is applied
    // until the task has configured the expander on its first pass.
    regList->byName.ANA_I2C_STATUS                     = ana_board_i2c_status();
    regList->byName.ANA_I2C_ERRORS                     = ana_board_i2c_errors();
    regList->byName.ANA_I2C_RECOVERIES                 = ana_board_i2c_recoveries();
    regList->byName.ANA_GPIO_APPLIED                   = ANA_GPIO_APPLIED_NONE;
    regList->byName.ADC_INPUT_SETTLING                 = 0;

    // The voltage loop starts off; the operator turns it on.
    regList->byName.ADC_CAL_STATUS                     = 0;   // adc_cal_status_IDLE
    // What the parameter boot load did; runs after dsInitializeParameters().
    regList->byName.PARAMS_STORE_STATUS                = flash_store_boot_status();
    // The selection starts on the active set (set directly: no callback at boot).
    regList->byName.PARAMS_SET_ACTIVE                  = flash_store_active_set();
    regList->byName.PARAMS_SETS_VALID                  = flash_store_sets_valid();
    regList->byName.PARAMS_SET                         = flash_store_active_set();
    // Firmware update: what the update record said at boot (fw_update_boot()).
    regList->byName.FW_UPDATE_STATE                    = fw_update_boot_state();
    regList->byName.FW_UPDATE_PROGRESS                 = 0;
    regList->byName.FW_UPDATE_ERROR                    = fw_update_last_error();
    regList->byName.FW_ACTIVE_BANK                     = fw_update_active_bank();
    regList->byName.FW_STAGED_VERSION                  = fw_update_staged_version();
    regList->byName.FW_OTHER_VERSION                   = fw_update_other_version();
    regList->byName.FW_LAST_RESULT                     = fw_update_last_result();
    // The Flash store task sets both from the QSPI crash log when it starts.
    regList->byName.CRASH_COUNT                        = 0;
    regList->byName.CRASH_CAUSE                        = crash_log_boot_cause();
    // Times (spec rtc_timestamps): the flash store sets the save and update
    // times from the A/B headers; rtc_time.c sets the ADC anchor each second.
    regList->byName.PARAMS_SAVE_TIME                   = flash_store_active_save_time();
    regList->byName.FW_UPDATE_TIME                     = flash_store_fw_record_time();
    regList->byName.ADC_ANCHOR_TIME                    = 0;
    regList->byName.ADC_ANCHOR_SAMPLE                  = 0;

    vRegisterRegisters_CLICommands();
}

void registers_parameters_loaded(const ds_parameters_t *pars)
{
    // The live setpoint starts at the value of the loaded set. The operator
    // may change it later; Save Parameters does not store it.
    // A Load does not go through the write check, so limit the value here
    // (spec ps_task, PT15). The maximum is last: it wins if the range is wrong.
    const float setpoint = fminf(pars->byName.V_PS_SETPOINT_MAX,
                                 fmaxf(pars->byName.V_PS_SETPOINT, pars->byName.V_PS_SETPOINT_MIN));

    REGS.byName.V_PS_SETPOINT = setpoint;
    // No lock here: the callers are the boot (no tasks yet) and do_load(),
    // which is in a critical section.
    if (setpoint != pars->byName.V_PS_SETPOINT)
    {
        REGS.byName.WARNINGS |= SETPOINT_LIMITED_WARNING_BIT;
    }
}

/* datastream hook, called before a writable register is written from DSHub or
 * REG:W; false refuses it with VALUE_ERROR (value_check.c). */
bool dsRegisterValidateCallback(uint16_t address, uint32_t value)
{
    return value_check_register(address, value);
}

/* datastream hook, called after a read/write register is written; `address`
 * is the register's word index. */
void dsRegisterSetCallback(uint16_t address, uint32_t oldValue, uint32_t newValue)
{
    // PARAMS_SET: an out-of-range set is put back. Selecting does nothing else.
    if ((address == offsetof(ds_register_names_t, PARAMS_SET) / sizeof(uint32_t)) &&
        !flash_store_select(newValue))
    {
        REGS.byName.PARAMS_SET = oldValue;
    }
}
