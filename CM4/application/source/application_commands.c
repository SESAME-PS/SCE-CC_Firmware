/*
 * application_commands.c
 *
 * Created: 11/8/2018 10:37:30 AM
 *  Author: Sofian.jafar
 */ 


#include "application_commands.h"


/* Standard includes. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"

/* FreeRTOS+CLI includes. */
#include "FreeRTOS_CLI.h"

#include "application_config.h"
#include "dsParameters.h"
#include "flash_store.h"
#include "ADC.h"
#include "machine.h"
#include "logger.h"
#include "regulator.h"
#include "supervisor.h"
#include "ps.h"
#include "dsRegisters.h"
#include "taskstats.h"
#include "filemanager.h"
#include "main.h"

#include "printf.h"
#include "shared_data.h"
#include "adc_store_cli.h"
#include "ad7606c_params.h"
#include "adc_cal.h"
#include "fw_update.h"

#include "stdbool.h"

/*************************************
    CLI commands callback functions
 ************************************/
/*
 * sends a command to the systems.
 */
static BaseType_t prvSYS_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * sets the current interface in control.
 */
static BaseType_t prvControl_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implements the ADCRead command.
 */
static BaseType_t prvADCReadCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implements the firmware reset command.
 */
static BaseType_t prvFirmwareResetCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implement the firmware apply and rollback commands (system commands 20, 21).
 */
static BaseType_t prvFirmwareApplyCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );
static BaseType_t prvFirmwareRollbackCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implements the general status read command.
 */
static BaseType_t prvGeneralStateReadCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implements the general status read command with string output.
 */
static BaseType_t prvGeneralStateReadStringCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*************************************
        CLI commands structures
 ************************************/
/* Structure that defines the "SYS:COM <VALUE>" command line command. */
static const   CLI_Command_Definition_t SetCommand =
{
    "SYS:COM",
    "\r\nSYS:COM <VALUE> :\r\n Send a command to the power supply.\r\n",
    prvSYS_Command, /* The function to run. */
    1 /* one parameters expected. */
};

/* Structure that defines the "CONTROL" command line command. */
static const   CLI_Command_Definition_t ControlCommand =
{
    "CONTROL",
    "\r\nCONTROL :\r\n Sets the current interface as the interface in control.\r\n",
    prvControl_Command, /* The function to run. */
    0 /* one parameters expected. */
};

/* Structure that defines the "ADC:R" command line command.  This
reads the ADC value directly. */
static const CLI_Command_Definition_t ADCRead =
{
    "ADC:R",
    "\r\nADC:R <CH> :\r\n Reads the 16bit ADC value of <CH> in decimal. [0 - 4048]\r\n",
    prvADCReadCommand, /* The function to run. */
    1 /* One parameters is expected, which can take any value. */
};

/* "FW:RESET": reset the firmware (the parameters load again from flash).
All firmware commands start with "FW:" (FW:RESET, FW:STATUS, FW:APPLY,
FW:ROLLBACK). */
static const CLI_Command_Definition_t FirmwareReset =
{
    "FW:RESET",
    "\r\nFW:RESET :\r\n Reset firmware and reload new parameters from flash\r\n",
    prvFirmwareResetCommand, /* The function to run. */
    0 /* No parameters are expected. */
};

/* "FW:APPLY" and "FW:ROLLBACK": the same as system commands 20 and 21. */
static const CLI_Command_Definition_t FirmwareApply =
{
    "FW:APPLY",
    "\r\nFW:APPLY :\r\n Install the staged firmware image: copy it into the inactive bank, swap the banks, reset. OFF or INTERLOCK only.\r\n",
    prvFirmwareApplyCommand,
    0
};

static const CLI_Command_Definition_t FirmwareRollback =
{
    "FW:ROLLBACK",
    "\r\nFW:ROLLBACK :\r\n Swap back to the firmware in the inactive bank, reset. OFF or INTERLOCK only.\r\n",
    prvFirmwareRollbackCommand,
    0
};

/* Structure that defines the "STATE:GENERAL" command line command.  This
combines states of al tasks in one hex value. */
static const CLI_Command_Definition_t GeneralStateRead =
{
    "STATE:GENERAL",
    "\r\nSTATE:GENERAL :\r\n Get a hex number representing the status of the power supply.\r\n",
    prvGeneralStateReadCommand, /* The function to run. */
    0 /* No parameters are expected. */
};

/* Structure that defines the "STATE:GENERAL" command line command.  This
combines states of al tasks in one hex value. */
static const CLI_Command_Definition_t GeneralStateReadString =
{
    "STATE:GENERAL:S",
    "\r\nSTATE:GENERAL:S :\r\n Get string status of the power supply tasks.\r\n",
    prvGeneralStateReadStringCommand, /* The function to run. */
    0 /* No parameters are expected. */
};

void vRegisterApplicationCLICommands( void )
{
    /* Register all the command line commands defined immediately above. */
    FreeRTOS_CLIRegisterCommand( &SetCommand );
    FreeRTOS_CLIRegisterCommand( &ControlCommand );
    FreeRTOS_CLIRegisterCommand( &ADCRead );
    FreeRTOS_CLIRegisterCommand( &FirmwareReset );
    FreeRTOS_CLIRegisterCommand( &FirmwareApply );
    FreeRTOS_CLIRegisterCommand( &FirmwareRollback );
    FreeRTOS_CLIRegisterCommand( &GeneralStateRead );
    FreeRTOS_CLIRegisterCommand( &GeneralStateReadString );
    vRegisterTaskStats_CLICommands();
    vRegisterAdcStore_CLICommands();

    if (SD_card_detected == 1)
    {
        vRegisterFileManagerCLICommands();
    }
}
/*-----------------------------------------------------------*/

// The functions for sending a command to the system
static BaseType_t prvSYS_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    char            *pcCommand, *pcValue;
    BaseType_t      xParameterStringLength;
    uint32_t        value;
    ds_sys_command_t   command;
    reply_t         reply;

    // Obtain the command value.
    pcValue = ( char * ) FreeRTOS_CLIGetParameter
                                    (
                                        pcCommandString,  /* The command string itself. */
                                        2,      /* Return the second parameter. */
                                        &xParameterStringLength /* Store the parameter string length. */
                                    );    
    if( pcValue == NULL )
    {
        /* The value was not specified, so default it to 0 (don't care). */
        value = 0;
    }
    else
    {
        value = strtoul(pcValue, NULL, 0);
    }
    
    // Obtain the command.
    pcCommand = ( char * ) FreeRTOS_CLIGetParameter
                                    (
                                        pcCommandString,  /* The command string itself. */
                                        1,      /* Return the first parameter. */
                                        &xParameterStringLength /* Store the parameter string length. */
                                    );

    /* Sanity check something was returned. */
    configASSERT( pcCommand );
    /* Terminate the string. */
    pcCommand[ xParameterStringLength ] = 0x00;
    
    command = (ds_sys_command_t) atoi(pcCommand);

    // Every handler writes a result here, so it must not be NULL.
    uint32_t out_value = 0;
    dsProcessSysCommand(command, value, &out_value, &reply);

    strcat( pcWriteBuffer, reply.string);

    return pdFALSE;
}

// The functions for taking control of the system
static BaseType_t prvControl_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{    
    if ( !dsProcessControlInterfaceCommand() )
    {
        strcat( pcWriteBuffer, CONTROL_INTERFACE_ERROR.string);
        return pdFALSE;
    }
    
    strcat( pcWriteBuffer, CONTROL_INTERFACE_OK.string);

    return pdFALSE;
}

// use later to implement direct ADC access
static BaseType_t prvADCReadCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    /* Remove compile time warnings about unused parameters, and check the
    write buffer is not NULL.  NOTE - for simplicity, this example assumes the
    write buffer length is adequate, so does not check for buffer overflows. */
    ( void ) pcCommandString;
    ( void ) xWriteBufferLen;
    uint32_t    channel;
    float       ADC_Voltage = 0;
    
    configASSERT( pcWriteBuffer );

    char *pcParameter;
    BaseType_t xParameterStringLength;
    
    pcParameter = ( char * ) FreeRTOS_CLIGetParameter(pcCommandString,         /* The command string itself. */
                                           1,                       /* Return the next parameter. */
                                           &xParameterStringLength  /* Store the parameter string length. */
                                          );
    
    // Terminate char array
    pcParameter[ xParameterStringLength ] = 0x00;

    channel = strtoul(pcParameter, NULL, 0);

    if ( (channel == 0) || (channel > ADC_CHANNELS) )
    {
        strcat( pcWriteBuffer, ADDRESS_OUT_OF_RANGE_ERROR.string);
        return pdFALSE;
    }
    
    ADC_Voltage = read_ADC(channel, 1);

    sprintf(pcWriteBuffer, "%f\n\r", ADC_Voltage);

    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

// Implement Firmware reset command
static BaseType_t prvFirmwareResetCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    ( void ) xWriteBufferLen;
    configASSERT( pcWriteBuffer );

    // A plain reset. The bank swap of the firmware update is in fw_update.c,
    // after the image checks (spec firmware_update).
    if (dsCheckTaskWritePermission())
    {
        HAL_NVIC_SystemReset();
    }
    strcpy(pcWriteBuffer, CONTROL_INTERFACE_ERROR.string);
    return pdFALSE;
}

/* FW:APPLY / FW:ROLLBACK: the interface in control only. The reply means
 * "accepted"; FW_UPDATE_STATE and FW_UPDATE_ERROR give the outcome. */
static BaseType_t prvFirmwareRequest( char *pcWriteBuffer, size_t xWriteBufferLen, bool (*request)(void) )
{
    configASSERT( pcWriteBuffer );

    if (!dsCheckTaskWritePermission())
    {
        strcpy(pcWriteBuffer, CONTROL_INTERFACE_ERROR.string);
    }
    else if (request())
    {
        strcpy(pcWriteBuffer, SYS_COMMAND_OK.string);
    }
    else
    {
        snprintf(pcWriteBuffer, xWriteBufferLen, "%s (error %lu)\r\n", SYS_COMMAND_ERROR.string,
                 (unsigned long)REGS.byName.FW_UPDATE_ERROR);
    }
    return pdFALSE;
}

static BaseType_t prvFirmwareApplyCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    return prvFirmwareRequest(pcWriteBuffer, xWriteBufferLen, fw_update_request_apply);
}

static BaseType_t prvFirmwareRollbackCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    return prvFirmwareRequest(pcWriteBuffer, xWriteBufferLen, fw_update_request_rollback);
}

// implement general state read command
static BaseType_t prvGeneralStateReadCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    /* Remove compile time warnings about unused parameters, and check the
    write buffer is not NULL.  NOTE - for simplicity, this example assumes the
    write buffer length is adequate, so does not check for buffer overflows. */
    ( void ) pcCommandString;
    ( void ) xWriteBufferLen;
    configASSERT( pcWriteBuffer );

    sprintf(pcWriteBuffer, "%d %d %d %d %d\n\r", get_machine_state(), 0, get_regulator_state(), get_logger_state(), get_supervisor_state());

    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

// implement general state read string command
static BaseType_t prvGeneralStateReadStringCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    /* Remove compile time warnings about unused parameters, and check the
    write buffer is not NULL.  NOTE - for simplicity, this example assumes the
    write buffer length is adequate, so does not check for buffer overflows. */
    ( void ) pcCommandString;
    ( void ) xWriteBufferLen;
    configASSERT( pcWriteBuffer );
    
    sprintf(pcWriteBuffer, "Machine:    %s \n\rPS:        %s \n\rRegulator:  %s \n\rLogger:     %s \n\rSupervisor: %s \n\r", 
                            get_machine_state_string(), get_ps_state_string(), get_regulator_state_string(), get_logger_state_string(), get_supervisor_state_string());

    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

/*
 * Conditions both ADC calibrations (commands 10 and 11) need: the supply OFF
 * and the voltage loop off - both requested and actually stopped on CM7 -
 * because the calibration source replaces every input, feedback included; and
 * no ADC configure in flight. adc_cal_start() adds "not already running" and
 * the minimum ADC rate.
 */
static bool adc_cal_allowed(void)
{
    return (REGS.byName.MACHINE_STATE == machine_state_OFF) &&
           (REGS.byName.REGULATOR_ENABLE == 0u) &&
           (SHARED.regulator_status == 0u) &&
           (SHARED.adc_config_request == SHARED.adc_config_handled);
}

bool dsProcessUserSysCommand(ds_sys_command_t command, uint32_t inValue, uint32_t *outValue, reply_t *reply)
{
    // None of these commands returns a value. The library passes an
    // uninitialised variable and sends whatever it holds, so say so here once
    // rather than in every case.
    *outValue = 0;

    if (dsCheckTaskWritePermission())
    {
        switch ((sys_command_t)command)
        {
            case command_STANDBY:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedMachineTask , machine_message_STANDBY   , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_TRIGON:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedMachineTask , machine_message_TRIGON    , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_OFF:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedMachineTask , machine_message_OFF       , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_INTERLOCK:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedSupervisorTask , supervisor_message_SOFT_INTERLOCK , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_RESET:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedMachineTask , machine_message_RESET     , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_START_LOGGER:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedLoggerTask , logger_message_START   , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_STOP_LOGGER:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedLoggerTask , logger_message_STOP    , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_SAVE_PARAMETERS:
                // Into the selected set, any machine state. The reply means
                // "accepted"; PARAMS_STORE_STATUS gives the outcome.
                if (flash_store_request_save(&PARS))
                {
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                *reply = SYS_COMMAND_ERROR;
                return false;
                break;
            case command_LOAD_PARAMETERS:
                // Selected set becomes live and active. Only OFF/INTERLOCK,
                // no calibration running.
                if (flash_store_request_load(&PARS))
                {
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                *reply = SYS_COMMAND_ERROR;
                return false;
                break;
            case command_CALIBRATE_ADC:
                // AD7606C calibration (adc_cal.c). Only with the supply OFF and
                // the voltage loop off - both requested and actually stopped on
                // CM7 - because the calibration source replaces every input,
                // feedback included. Runs in its own task; the reply means
                // "started", and ADC_CAL_STATUS reports the outcome.
                // Also refused below ADC_CAL_MIN_RATE_HZ (adc_cal_start()).
                if (adc_cal_allowed() && adc_cal_start(adc_cal_message_CHIP))
                {
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                *reply = SYS_COMMAND_ERROR;
                return false;
                break;
            case command_CALIBRATE_ADC_FIRMWARE:
                // Firmware fine calibration on top of the chip trims: measures
                // the residual on GND and the reference and sets the ADC_OFFSET /
                // ADC_GAIN parameters. Leaves the chip alone, but needs the same
                // conditions as command 10, because it switches every input to
                // the calibration source too.
                if (adc_cal_allowed() && adc_cal_start(adc_cal_message_FIRMWARE))
                {
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                *reply = SYS_COMMAND_ERROR;
                return false;
                break;
            case command_CONTROL_REMOTE:
                // Read the mode of operation and set power supply to that accordingly, Remote or local
                if ( (REGS.byName.MACHINE_STATE == machine_state_OFF)       || 
                     (REGS.byName.MACHINE_STATE == machine_state_INTERLOCK) ||
                     (REGS.byName.MACHINE_STATE == machine_state_LOCAL) )
                {
                    // Set the power supply to remote mode
                    // notify functions with overwrite, this way this notification has superiority over others
                    xTaskNotify(xCreatedMachineTask , machine_message_REMOTE, eSetValueWithOverwrite);
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                else
                {
                    *reply = SYS_COMMAND_ERROR;
                    return false;
                }
                break;
            case command_CONTROL_LOCAL:
                // Read the mode of operation and set power supply to that accordingly, Remote or local
                if ( (REGS.byName.MACHINE_STATE == machine_state_OFF)       || 
                        (REGS.byName.MACHINE_STATE == machine_state_INTERLOCK) )
                {
                    // Set the power supply to local mode
                    // notify functions with overwrite, this way this notification has superiority over others
                    xTaskNotify(xCreatedMachineTask , machine_message_LOCAL, eSetValueWithOverwrite);
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                else
                {
                    *reply = SYS_COMMAND_ERROR;
                    return false;
                }
                break;
            case command_OSCILLOSCOPE_ENABLE:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedLoggerTask , logger_message_OSCILLOSCOPE_ENABLE  , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_OSCILLOSCOPE_ARM:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedLoggerTask , logger_message_OSCILLOSCOPE_ARM   , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_OSCILLOSCOPE_STOP:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedLoggerTask , logger_message_OSCILLOSCOPE_STOP    , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_OSCILLOSCOPE_DISABLE:
                // notify functions with overwrite, this way this notification has superiority over others
                xTaskNotify(xCreatedLoggerTask , logger_message_OSCILLOSCOPE_DISABLE    , eSetValueWithOverwrite);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_ADC_CONFIGURE:
                // Reprogram the AD7606C from the AD7606_* parameters. Allowed
                // only while the supply is off or interlocked, and refused while
                // a previous request is still in flight. CM7 pauses the voltage
                // loop (buck outputs off) for the few milliseconds it takes and
                // resumes it if it was running. Settings that fail validation
                // are refused here, before anything is sent, so the chip keeps
                // its current configuration.
                // Also refused while a calibration is running: it owns the
                // trims and issues its own configure passes.
                if ( ( (REGS.byName.MACHINE_STATE != machine_state_OFF) &&
                       (REGS.byName.MACHINE_STATE != machine_state_INTERLOCK) ) ||
                     adc_cal_is_running() ||
                     !ad7606c_request_configure(NULL) )
                {
                    *reply = SYS_COMMAND_ERROR;
                    return false;
                }
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_ADC_RESTORE_DEFAULTS:
                // Parameters only: the chip is untouched until ADC_CONFIGURE,
                // and flash until WRITE_FLASH.
                ad7606c_params_set_defaults(&PARS);
                *reply = SYS_COMMAND_OK;
                return true;
                break;
            case command_FIRMWARE_APPLY:
                // Install the staged image (OFF or INTERLOCK). The reply means
                // "accepted"; FW_UPDATE_STATE / FW_UPDATE_ERROR give the outcome.
                if (fw_update_request_apply())
                {
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                *reply = SYS_COMMAND_ERROR;
                return false;
                break;
            case command_FIRMWARE_ROLLBACK:
                // Swap back to the image in the inactive bank (OFF or INTERLOCK).
                if (fw_update_request_rollback())
                {
                    *reply = SYS_COMMAND_OK;
                    return true;
                }
                *reply = SYS_COMMAND_ERROR;
                return false;
                break;
            case command_RESET_FIRMWARE:
                // reset the firmware
                HAL_NVIC_SystemReset();
                return true;
                break;
            default:
                *reply = SYS_COMMAND_ERROR;
                return false;
                break;
        }
    }
    else
    {
        *reply = CONTROL_INTERFACE_ERROR;
        return false;
    }
}
