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
#include "supervisor.h"
#include "ps.h"
#include "dsRegisters.h"
#include "taskstats.h"
#include "filemanager.h"
#include "main.h"

#include "printf.h"
#include "shared_data.h"
#include "rtc_time.h"
#include "adc_store_cli.h"
#include "ad7606c_params.h"
#include "ana18b.h"
#include "fw_update.h"
#include "interlock_text.h"
#include "event_history.h"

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
static BaseType_t prvStateHistoryCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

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
    "\r\nCONTROL [1|TAKE|0|RELEASE]:\r\n Take the write control for this interface (also with no parameter), or release it.\r\n",
    prvControl_Command, /* The function to run. */
    -1 /* no parameter, or one. */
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

/* "STATE:GENERAL": the states and the interlock and warning bits as numbers,
in one line for a script. */
static const CLI_Command_Definition_t GeneralStateRead =
{
    "STATE:GENERAL",
    "\r\nSTATE:GENERAL :\r\n Get the status in one line: the states of Machine, PS, Regulator, Logger and Supervisor (decimal), then INTERLOCKS, WARNINGS, FIRST_INTERLOCK and SECOND_INTERLOCK (hex).\r\n",
    prvGeneralStateReadCommand, /* The function to run. */
    0 /* No parameters are expected. */
};

/* "STATE:GENERAL:S": the same status as text for a person. */
static const CLI_Command_Definition_t GeneralStateReadString =
{
    "STATE:GENERAL:S",
    "\r\nSTATE:GENERAL:S :\r\n Get the status as text: the task states, the active interlocks and warnings by name, and the first and second interlock with their UTC times.\r\n",
    prvGeneralStateReadStringCommand, /* The function to run. */
    0 /* No parameters are expected. */
};

/* "STATE:HISTORY": the interlocks, warnings, Resets and starts with their times. */
static const CLI_Command_Definition_t StateHistory =
{
    "STATE:HISTORY",
    "\r\nSTATE:HISTORY [n] :\r\n History of the interlocks, warnings, Resets and starts, newest first. n: start at event n and go back.\r\n",
    prvStateHistoryCommand, /* The function to run. */
    -1 /* The number is optional. */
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
    FreeRTOS_CLIRegisterCommand( &StateHistory );
    vRegisterTaskStats_CLICommands();
    vRegisterAdcStore_CLICommands();

    if (SD_card_detected == 1)
    {
        vRegisterFileManagerCLICommands();
    }
}
/*-----------------------------------------------------------*/

// The functions for sending a command to the system
/* The reply to a system command, with the reason if it is refused. */
static void write_reply( char *buffer, size_t length, const reply_t *reply, uint32_t why )
{
    if (reply->val == SYS_COMMAND_ERROR_REPLY_VAL)
    {
        snprintf(buffer, length, "Command error: %s\r\n", machine_refusal_text((refusal_t)why));
    }
    else
    {
        snprintf(buffer, length, "%s", reply->string);
    }
}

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
    write_reply(pcWriteBuffer, xWriteBufferLen, &reply, out_value);

    return pdFALSE;
}

/* True if the parameter (not terminated, length n) is one of the two words. */
static bool prvIsWord( const char *pcParameter, BaseType_t n, const char *pcDigit, const char *pcWord )
{
    return ((n == (BaseType_t)strlen(pcDigit)) && (strncmp(pcParameter, pcDigit, (size_t)n) == 0)) ||
           ((n == (BaseType_t)strlen(pcWord)) && (strncmp(pcParameter, pcWord, (size_t)n) == 0));
}

// Take or release the write control. The values are the same as in datastream type 5.
static BaseType_t prvControl_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    BaseType_t n = 0, xExtra = 0;
    const char *pcParameter = FreeRTOS_CLIGetParameter(pcCommandString, 1, &n);
    const bool take = (pcParameter == NULL) || prvIsWord(pcParameter, n, "1", "TAKE");

    ( void ) xWriteBufferLen;
    // A wrong or a second parameter changes nothing.
    if ( (!take && !prvIsWord(pcParameter, n, "0", "RELEASE")) ||
         (FreeRTOS_CLIGetParameter(pcCommandString, 2, &xExtra) != NULL) )
    {
        strcat( pcWriteBuffer, PARAMETERS_ERROR.string);
        return pdFALSE;
    }

    if ( !(take ? dsProcessControlInterfaceCommand() : dsReleaseControl()) )
    {
        strcat( pcWriteBuffer, CONTROL_INTERFACE_ERROR.string);
        return pdFALSE;
    }
    
    strcat( pcWriteBuffer, CONTROL_INTERFACE_OK.string);

    return pdFALSE;
}

/* The client in control left or is lost (TCP datastream, TCP CLI, control
 * panel), or the USB console was quiet for too long. The machine keeps its
 * state. In ON, a warning stays until the operator Reset (spec control_release,
 * CR5). No print_debug() here: it needs too much stack for the datastream task. */
void dsControlLostCallback(ds_control_interface_t controlType)
{
    ( void ) controlType;

    // A client can send ON and close at once. The Machine task has a lower
    // priority than the datastream task: give it time to go to ON first.
    if (get_machine_state() == machine_state_STANDBY)
    {
        vTaskDelay(pdMS_TO_TICKS(CONTROL_LOST_WAIT_MS));
    }
    if (get_machine_state() == machine_state_ON)
    {
        setAlarm(event_WARNING, CONTROL_LOST_WARNING_BIT);
    }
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

/* FW:APPLY / FW:ROLLBACK: the same as commands 20 and 21. The reply means "accepted";
 * FW_UPDATE_STATE and FW_UPDATE_ERROR give the outcome. */
static BaseType_t prvFirmwareRequest( char *pcWriteBuffer, size_t xWriteBufferLen, sys_command_t command )
{
    uint32_t why = 0u;
    reply_t  reply;

    configASSERT( pcWriteBuffer );
    dsProcessSysCommand((ds_sys_command_t)command, 0u, &why, &reply);
    write_reply(pcWriteBuffer, xWriteBufferLen, &reply, why);
    return pdFALSE;
}

static BaseType_t prvFirmwareApplyCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    return prvFirmwareRequest(pcWriteBuffer, xWriteBufferLen, command_FIRMWARE_APPLY);
}

static BaseType_t prvFirmwareRollbackCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    return prvFirmwareRequest(pcWriteBuffer, xWriteBufferLen, command_FIRMWARE_ROLLBACK);
}

// implement general state read command
static BaseType_t prvGeneralStateReadCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    configASSERT( pcWriteBuffer );

    snprintf(pcWriteBuffer, xWriteBufferLen, "%d %d %d %d 0x%08lX 0x%08lX 0x%08lX 0x%08lX\n\r",
             get_machine_state(), get_ps_state(), get_logger_state(), get_supervisor_state(),
             (unsigned long)REGS.byName.INTERLOCKS, (unsigned long)REGS.byName.WARNINGS,
             (unsigned long)REGS.byName.FIRST_INTERLOCK, (unsigned long)REGS.byName.SECOND_INTERLOCK);

    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

// The history of the interlocks and warnings. One reply with no state between
// two calls, because both consoles share one command interpreter.
static BaseType_t prvStateHistoryCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    BaseType_t n = 0;
    const char *pcFrom = FreeRTOS_CLIGetParameter(pcCommandString, 1, &n);

    event_history_write(pcWriteBuffer, xWriteBufferLen, (pcFrom != NULL) ? (uint32_t)strtoul(pcFrom, NULL, 10) : 0u);
    return pdFALSE;
}

// implement general state read string command
static BaseType_t prvGeneralStateReadStringCommand( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    configASSERT( pcWriteBuffer );
    
    snprintf(pcWriteBuffer, xWriteBufferLen, "Machine:    %s \n\rPS:         %s \n\rLogger:     %s \n\rSupervisor: %s \n\r",
                            get_machine_state_string(), get_ps_state_string(), get_logger_state_string(), get_supervisor_state_string());

    // The interlocks and the warnings by name (spec interlock_print). The text
    // fits in one reply: both consoles have a buffer of 2048 characters.
    const size_t used = strlen(pcWriteBuffer);
    (void)interlock_text_write(&pcWriteBuffer[used], xWriteBufferLen - used);

    /* There is no more data to return after this single string, so return
    pdFALSE. */
    return pdFALSE;
}

/* Do a system command, or tell why not. The commands of the Machine have their rules in
 * m_rules[] (machine.c). "Accepted" is not "done": the registers show the result. */
static refusal_t do_sys_command(sys_command_t command)
{
    switch (command)
    {
        case command_OFF:                       return machine_command(machine_message_GO_TO_OFF);
        case command_STANDBY:                   return machine_command(machine_message_GO_TO_STANDBY);
        case command_ON:                        return machine_command(machine_message_GO_TO_ON);
        case command_INTERLOCK:                 return machine_command(machine_message_SET_SOFT_INTERLOCK);
        case command_RESET:                     return machine_command(machine_message_RESET);
        case command_CALIBRATE_ADC:             return machine_command(machine_message_CALIBRATE_ADC_CHIP);
        case command_CALIBRATE_ADC_FIRMWARE:    return machine_command(machine_message_CALIBRATE_ADC_FIRMWARE);
        case command_ADC_CONFIGURE:             return machine_command(machine_message_CONFIGURE_ADC);
        case command_LOAD_PARAMETERS:           return machine_command(machine_message_LOAD_PARAMETERS);
        case command_FIRMWARE_APPLY:            return machine_command(machine_message_INSTALL_FIRMWARE);
        case command_FIRMWARE_ROLLBACK:         return machine_command(machine_message_ROLL_BACK_FIRMWARE);

        // These have no rule for the machine state.
        case command_SAVE_PARAMETERS:
            return flash_store_request_save(&PARS);
        case command_ADC_RESTORE_DEFAULTS:
            // Parameters only: the chip is untouched until ADC_CONFIGURE, and flash until a Save.
            ad7606c_params_set_defaults(&PARS);
            return refusal_NONE;
        case command_SET_TIME:
            return rtc_time_set(REGS.byName.RTC_SET_TIME) ? refusal_NONE : refusal_CLOCK;
        case command_RESET_FIRMWARE:
            HAL_NVIC_SystemReset();
            return refusal_NONE;

        // The logger and the oscilloscope have no task (the ADC store replaces them), and
        // remote and local need the PS pins (spec machine_task, MT4).
        default:
            return refusal_NOT_AVAILABLE;
    }
}

/* The datastream library calls this for all interfaces, after it checked the control. The
 * value of the reply is the reason (refusal_t), 0 = accepted. */
bool dsProcessUserSysCommand(ds_sys_command_t command, uint32_t inValue, uint32_t *outValue, reply_t *reply)
{
    const refusal_t why = do_sys_command((sys_command_t)command);

    (void)inValue;
    *outValue = (uint32_t)why;
    *reply    = (why == refusal_NONE) ? SYS_COMMAND_OK : SYS_COMMAND_ERROR;
    return true;    // the reply is complete: with false, the library sets the value to 0
}
