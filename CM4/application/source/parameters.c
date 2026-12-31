/*
 * parameters.c
 *
 * Parameter defaults, the PAR:R / PAR:W and PARS:LIST / PARS:NAME CLI
 * commands, and the datastream flash hooks, which hand over to flash_store.c.
 *
 * Created: 2/7/2021 3:29:12 PM
 *  Author: Sofian.jafar
 */ 

#include "parameters.h"
#include "dsParameters.h"
#include "dsRegisters.h"

/* FreeRTOS includes. */
#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_CLI.h"
#include "FreeRTOSIPConfig.h"

/* Standard includes. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Other includes. */
#include "printf.h"
#include "application_config.h"
#include "gpio.h"
#include "application_commands.h"
#include "main.h"
#include "Rand.h"
#include "ad7606c_params.h"
#include "flash_store.h"
#include "value_check.h"
#include "ps.h"
#include "machine.h"

// Union used to read and write parameters as binary
union Parameter
{
    uint32_t    ivalue;
    float       fvalue;
};

/*************************************
    Static functions prototypes
 ************************************/
/*
 * Register the commands for flash handling
 */
static void     vRegisterParameters_CLICommands( void );


/*************************************
    CLI commands callback functions
 ************************************/

/*
 * Implements set parameter value as an integer.
 */
static BaseType_t  prvwrite_Parameter( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implements read parameter value as an integer.
 */
static BaseType_t  prvread_Parameter( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*
 * Implement the commands for the names of the parameter sets.
 */
static BaseType_t  prvSetList_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );
static BaseType_t  prvSetName_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString );

/*************************************
        CLI commands structures
 ************************************/
/* Structure that defines the "PAR:W:INT <LIST> <ADDRESS> <VALUE> <DataType:i,f>" command line command. */
static const   CLI_Command_Definition_t writeParameter =
{
    "PAR:W",
    "\r\nPAR:W <ADDRESS> <VALUE> <DataType:i,f>:\r\n Write Integer[i] or Float[f] into <ADDRESS>ed location in parameter <LIST>.\r\n",
    prvwrite_Parameter, /* The function to run. */
    3 /* two parameters expected. */
};

/* Structure that defines the "PAR:R <LIST> <ADDRESS> <DataType:i,f>" command line command. */
static const   CLI_Command_Definition_t readParameter =
{
    "PAR:R",
    "\r\nPAR:R <ADDRESS> <DataType:i,f> :\r\n Read Integer[i] or Float[f] from <ADDRESS>ed location in parameter <LIST>.\r\n",
    prvread_Parameter, /* The function to run. */
    2 /* one parameter expected. */
};

/* "PARS:LIST": the parameter sets with their names. The sets are 1 to 8 as in
DSHub; the register PARAMS_SET counts 0 to 7 (decision SN7). */
static const   CLI_Command_Definition_t listSets =
{
    "PARS:LIST",
    "\r\nPARS:LIST :\r\n List the parameter sets 1 to 8: stored or empty, name, active set, selected set. The register PARAMS_SET is the set number minus 1.\r\n",
    prvSetList_Command,
    0
};

/* "PARS:NAME <SET> "<TEXT>"": give a stored set a name. */
static const   CLI_Command_Definition_t nameSet =
{
    "PARS:NAME",
    "\r\nPARS:NAME <SET 1-8> \"<TEXT>\" :\r\n Name a stored parameter set (at most 31 characters, \"\" removes the name). The parameters do not change. The interface in control only.\r\n",
    prvSetName_Command,
    -1 /* the text can contain spaces: the function checks the parameters. */
};


/*************************************
        Function definitions
 ************************************/
static BaseType_t prvwrite_Parameter( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    char            *pcAddress, *pcValue, *pcDataType;
    BaseType_t      xParameterStringLength;
    uint32_t        address;
    union Parameter par; 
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
        par.ivalue = strtoul(pcValue, NULL, 0);
    }
    else if (pcDataType[0] == 'f')
    {
        par.fvalue = strtof(pcValue, NULL);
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

    dsSetParameter((uint16_t)address, par.ivalue, &reply);
    
    strcat( pcWriteBuffer, reply.string);

    return pdFALSE;
}

static BaseType_t  prvread_Parameter( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    char            *pcAddress, *pcDataType;
    BaseType_t      xParameterStringLength;
    uint32_t        address;
    union Parameter par;
    reply_t    reply;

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

    par.ivalue = dsGetParameter((uint16_t)address, &reply);

    if (reply.val == READ_PARAMETER_OK.val)
    {
        if (pcDataType[0] == 'i')
        {
            sprintf(pcWriteBuffer, "%lu\r\n", par.ivalue);
        }
        else if (pcDataType[0] == 'f')
        {
            sprintf(pcWriteBuffer, "%e\r\n", par.fvalue);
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

static BaseType_t prvSetList_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    ( void ) pcCommandString;
    char            name[FLASH_STORE_NAME_BYTES];
    const uint32_t  valid    = REGS.byName.PARAMS_SETS_VALID;
    size_t          used     = (size_t) snprintf( pcWriteBuffer, xWriteBufferLen, "Set  Stored  Name\r\n" );

    /* One line for each set. The active set is the one that boot loads. */
    for ( uint32_t k = 0; ( k < FLASH_STORE_SET_COUNT ) && ( used < xWriteBufferLen ); k++ )
    {
        const bool stored = ( valid & ( 1u << k ) ) != 0;
        flash_store_set_name( k, name );
        used += (size_t) snprintf( pcWriteBuffer + used, xWriteBufferLen - used, "%3lu  %-6s  %s%s%s\r\n",
                                   (unsigned long)( k + 1 ), stored ? "yes" : "empty",
                                   !stored ? "-" : ( name[0] != '\0' ) ? name : "(no name)",
                                   ( k == REGS.byName.PARAMS_SET_ACTIVE ) ? "  [active]" : "",
                                   ( k == REGS.byName.PARAMS_SET ) ? "  [selected]" : "" );
    }
    return pdFALSE;
}

static BaseType_t prvSetName_Command( char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString )
{
    BaseType_t      xParameterStringLength;
    char            name[FLASH_STORE_NAME_BYTES];
    const char      *pcSet = FreeRTOS_CLIGetParameter( pcCommandString, 1, &xParameterStringLength );
    const char      *pcResult;

    if ( !dsCheckTaskWritePermission() )
    {
        strcpy( pcWriteBuffer, CONTROL_INTERFACE_ERROR.string );
        return pdFALSE;
    }

    /* The text is between the first quote after the set number and the last
    quote of the line, so it can hold spaces and quotes. */
    const char *pcFirst = NULL, *pcLast = NULL, *pcEnd = NULL;
    if ( pcSet != NULL )
    {
        pcFirst = pcSet + xParameterStringLength;
        while ( *pcFirst == ' ' )
        {
            pcFirst++;
        }
        pcLast = strrchr( pcFirst, '"' );
        /* Only spaces can come after the last quote. */
        pcEnd = ( pcLast != NULL ) ? pcLast + 1 : pcFirst;
        while ( *pcEnd == ' ' )
        {
            pcEnd++;
        }
    }
    if ( ( pcSet == NULL ) || ( xParameterStringLength != 1 ) ||
         ( pcSet[0] < '1' ) || ( pcSet[0] >= (char)( '1' + FLASH_STORE_SET_COUNT ) ) ||
         ( *pcFirst != '"' ) || ( pcLast == pcFirst ) || ( *pcEnd != '\0' ) )
    {
        snprintf( pcWriteBuffer, xWriteBufferLen, "Error: use PARS:NAME <SET 1-8> \"<TEXT>\"\r\n" );
        return pdFALSE;
    }

    const uint32_t  k      = (uint32_t)( pcSet[0] - '1' );
    const size_t    length = (size_t)( pcLast - pcFirst ) - 1u;
    if ( length < sizeof( name ) )
    {
        memcpy( name, pcFirst + 1, length );
        name[length] = '\0';
    }
    if ( ( length >= sizeof( name ) ) || !flash_store_name_ok( name ) )
    {
        snprintf( pcWriteBuffer, xWriteBufferLen, "Error: a name has at most %u printable ASCII characters. Nothing is written.\r\n",
                  (unsigned)( sizeof( name ) - 1u ) );
        return pdFALSE;
    }

    /* This waits for the write (less than 1 s). */
    switch ( flash_store_rename( k, name ) )
    {
        case flash_store_status_SAVED:      pcResult = "name stored";                               break;
        case flash_store_status_UNCHANGED:  pcResult = "the name is the same, nothing is written";  break;
        case flash_store_status_REFUSED:    pcResult = "Error: the set is empty, save it first";    break;
        case flash_store_status_BUSY:       pcResult = "Error: the parameter store is busy";        break;
        case flash_store_status_OFFLINE:    pcResult = "Error: the QSPI flash is offline";          break;
        default:                            pcResult = "Error: the flash write failed";             break;
    }
    snprintf( pcWriteBuffer, xWriteBufferLen, "Set %lu: %s\r\n", (unsigned long)( k + 1 ), pcResult );
    return pdFALSE;
}

void vRegisterParameters_CLICommands( void )
{
    /* Register all the command line commands defined immediately above. */
    FreeRTOS_CLIRegisterCommand( &writeParameter );
    FreeRTOS_CLIRegisterCommand( &readParameter );
    FreeRTOS_CLIRegisterCommand( &listSets );
    FreeRTOS_CLIRegisterCommand( &nameSet );
}

void dsInitializeParameters(ds_parameters_t * parList)
{
    // set all parameters to zero
    *parList = (const ds_parameters_t){ 0 };

    parList->byName.I_PS_MAX                       = 15;
    parList->byName.V_PS_MAX                       = 20;
    parList->byName.I_PS_MAX                          = 8;
    parList->byName.I_PS_MIN                          = 0;
    parList->byName.I_PS_SETPOINT                     = 0;
    parList->byName.V_PS_MAX                          = 6;
    parList->byName.V_PS_MIN                          = 0;
    parList->byName.V_PS_SETPOINT                     = 1;

    parList->byName.TRIG_PERIOD                        = 1;
    parList->byName.DI_DT_MAX                          = 0.0125f;
    
    /* Voltage-loop tuning. These are the values CM7's PI actually runs on - the
     * REGULATOR_KP/KI in CM7's regulator.c only apply for the ~10 ms before the
     * first Regulator_ApplyConfig() pulls these across.
     *
     * Sized against the measured plant (L = 4.7 uH, C = 33.5 uF, synchronous buck
     * in forced CCM, Vin ~ 5.1 V). At crossover the plant is a pure gain of Vin,
     * because the 1875 Hz loop rate caps crossover near 190 Hz while f_LC is
     * 12.7 kHz. So:
     *   KI = 2*pi*f_c / Vin   -> f_c ~ 100 Hz at KI = 123
     *   KP chosen for KP*Vin ~ 1.5, putting the PI zero below crossover.
     *
     * KP is deliberately NOT pushed to the ~2.0 that a decade-below-crossover zero
     * would give: the output filter is lightly damped (Q ~ 12 with real DCR/ESR)
     * and its 12.7 kHz resonance aliases to ~1450 Hz at the 1875 Hz sample rate,
     * right at the edge of the control band. High proportional gain acting on that
     * folded content is the likely instability mode on this stage.
     *
     * NOTE: raise KI in stages on new hardware (1 -> 10 -> 50 -> 123), watching for
     * ring. The previous value of 0.01 gave a ~20 second integral time constant,
     * which is what made the output step rather than regulate. */
    parList->byName.KP                         = 0.1f;
    parList->byName.KI                         = 20.0f;
    parList->byName.KD                         = 0;
    parList->byName.FEEDFORWARD_GAIN           = 1.0f;

    parList->byName.I_PS_INTERLOCK_VAL                = 7.5f;    // below I_PS_MAX: the +/-10 V range ends at I_PS_MAX
    parList->byName.V_PS_INTERLOCK_VAL                = 6.0f;
    // Reserved: the resistance interlock was removed (spec interlock_review). The
    // parameters stay, so that the stored sets keep their layout.
    parList->byName.RESISTANCE_HIGH_INTERLOCK_VAL  = 5;
    parList->byName.RESISTANCE_LOW_INTERLOCK_VAL   = 0.1f;
    parList->byName.INTERLOCKS_MASK                    = 0xFFFFFFFF;

    // Normal DC link: about 6 V. 0 = the limit is off.
    parList->byName.DC_LINK_LOW_WARNING_VAL            = 5.5f;
    parList->byName.DC_LINK_LOW_INTERLOCK_VAL          = 5.0f;
    parList->byName.DC_LINK_HIGH_WARNING_VAL           = 6.5f;
    parList->byName.DC_LINK_HIGH_INTERLOCK_VAL         = 7.0f;
    // Start values: the board measured about 43 degC in use.
    parList->byName.ANA_TEMP_WARNING_VAL               = 60.0f;
    parList->byName.ANA_TEMP_INTERLOCK_VAL             = 70.0f;
    parList->byName.ANA_FAULT_TIME                     = 3.0f;
    // Range of the setpoint and the waveform: a buck converter on a 6 V supply.
    parList->byName.V_PS_SETPOINT_MAX                  = 6.0f;
    parList->byName.V_PS_SETPOINT_MIN                  = 0.0f;
    parList->byName.V_PS_ERROR_LIMIT                   = 0.1f;
    parList->byName.V_PS_LIMITED_TIME                  = 1.0f;
    parList->byName.V_PS_SIGNAL_TOLERANCE              = 0.3f;
    
    parList->byName.I_PS_ADC_CH                       = 0;
    parList->byName.V_PS_ADC_CH                       = 1;
    parList->byName.I_GUN_ADC_CH                       = 4;
    parList->byName.DAC1_FB_ADC_CH                     = 6;
    parList->byName.DAC2_FB_ADC_CH                     = 7;
    parList->byName.DAC3_FB_ADC_CH                     = 8;
    parList->byName.DAC4_FB_ADC_CH                     = 9;

    parList->byName.ADC_AVERAGE_SAMPLES                = 20;

    for (uint32_t i = 0; i < (sizeof(parList->byName.ADC_OFFSET) / 4); i++ )
    {
        parList->byName.ADC_OFFSET[i] = 0;
        parList->byName.ADC_GAIN[i] = 1;
    }
    
    parList->byName.I_PS_DAC_CH                       = 0;
    parList->byName.V_PS_DAC_CH                       = 1;

    parList->byName.USES_DHCP                          = 0;
    
    parList->byName.IP_ADDR[0]                         = configIP_ADDR0;
    parList->byName.IP_ADDR[1]                         = configIP_ADDR1;
    parList->byName.IP_ADDR[2]                         = configIP_ADDR2;
    parList->byName.IP_ADDR[3]                         = configIP_ADDR3;

    parList->byName.GATEWAY_ADDR[0]                    = configGATEWAY_ADDR0;
    parList->byName.GATEWAY_ADDR[1]                    = configGATEWAY_ADDR1;
    parList->byName.GATEWAY_ADDR[2]                    = configGATEWAY_ADDR2;
    parList->byName.GATEWAY_ADDR[3]                    = configGATEWAY_ADDR3;

    parList->byName.DNS_SERVER_ADDR[0]                 = configDNS_SERVER_ADDR0;
    parList->byName.DNS_SERVER_ADDR[1]                 = configDNS_SERVER_ADDR1;
    parList->byName.DNS_SERVER_ADDR[2]                 = configDNS_SERVER_ADDR2;
    parList->byName.DNS_SERVER_ADDR[3]                 = configDNS_SERVER_ADDR3;

    parList->byName.NET_MASK[0]                        = configNET_MASK0;
    parList->byName.NET_MASK[1]                        = configNET_MASK1;
    parList->byName.NET_MASK[2]                        = configNET_MASK2;
    parList->byName.NET_MASK[3]                        = configNET_MASK3;

    // generate a random sequence for the MAC address
    parList->byName.MAC_ADDR[0]                        = 0x62;
    // do not remove the following lines, they make sure the MAC address is valid
    parList->byName.MAC_ADDR[0]                        = parList->byName.MAC_ADDR[0] & 0xFE; // unicast device bit0 = (0 unicast, 1 multicacst)
    parList->byName.MAC_ADDR[0]                        = parList->byName.MAC_ADDR[0] | 0x02; // Locally adminstred MAC (not globally unique) bit1 = (0 globally unique, 1 locally adminstered)
    parList->byName.MAC_ADDR[1]                        = uxRand() & 0xFF;
    parList->byName.MAC_ADDR[2]                        = uxRand() & 0xFF;
    parList->byName.MAC_ADDR[3]                        = uxRand() & 0xFF;
    parList->byName.MAC_ADDR[4]                        = uxRand() & 0xFF;
    parList->byName.MAC_ADDR[5]                        = uxRand() & 0xFF;

    parList->byName.FILTER_COEFFS[0]                   = 1;
    parList->byName.FILTER_COEFFS[1]                   = 0;
    parList->byName.FILTER_COEFFS[2]                   = 0;
    parList->byName.FILTER_COEFFS[3]                   = 0;
    parList->byName.FILTER_COEFFS[4]                   = 0;

    // Boot-time HRTIM frequency configuration, applied ONCE by CM7 at startup
    // (see hrtim.c / shared_data.h). Seeded from the constants in
    // application_config.h, which are the single definition of these defaults -
    // do NOT write literals here, or the runtime defaults and CM7's compile-time
    // fallbacks will drift apart:
    //   count clock = 480 MHz / 2^PWM_CLOCK_DIVIDER_POWER  (480 MHz at the defaults)
    //   F_PWM  = count clock / PWM_PERIOD_COUNTS           (240.000 kHz)
    //   F_ADC  = F_PWM  / ADC_FREQ_DIVIDER                 (  7.500 kHz)
    //   F_REG  = F_ADC  / REGULATION_FREQ_DIVIDER          (  1.875 kHz)
    parList->byName.PWM_CLOCK_DIVIDER_POWER            = PWM_CLOCK_DIVIDER_POWER_DEFAULT;
    parList->byName.PWM_PERIOD_COUNTS                  = PWM_PERIOD_COUNTS_DEFAULT;
    parList->byName.ADC_FREQ_DIVIDER                   = ADC_FREQ_DIVIDER_DEFAULT;
    parList->byName.REGULATION_FREQ_DIVIDER            = REGULATION_DIVIDER_DEFAULT;

    // Feedback anti-alias filter corner, as a divisor of the ADC sample rate.
    // ZERO IS THE MEANINGFUL DEFAULT here, not an unconfigured value: it selects
    // the automatic F_ADC/(8M) rule, which is what the loop's phase budget was
    // designed around (ADR 0003). A non-zero value overrides it, and CM7 snaps
    // the request to the nearest entry of its coefficient table.
    parList->byName.FEEDBACK_FILTER_DIVIDER            = 32u;

    // AD7606C chip configuration. The values live in AD7606C_SETTINGS_DEFAULT
    // (Common/header/ad7606c_settings.h) so that CM7's fallback and these
    // parameters cannot drift apart - do not write literals here.
    ad7606c_params_set_defaults(parList);

    // Calibration source on the ADC board, used by the AD7606C calibration.
    parList->byName.ADC_CAL_REFERENCE                  = 2.5f;

    parList->byName.DEVICE_ID                          = DEFAULT_DEVICE_ID;

    // Everything above is the defaults. Replace them with the newest stored
    // parameters that validate, unless MEMORY_RESET is held (flash_store.c).
    flash_store_boot_load(parList);

    // register all commands for parameter handling
    vRegisterParameters_CLICommands();
}

/* datastream hook, called after a parameter is written: many parameters are
 * settings of CM7. */
void dsParameterSetCallback(uint16_t address, uint32_t oldValue, uint32_t newValue)
{
    (void)address;
    (void)oldValue;
    (void)newValue;
    ps_settings_changed();
}

/* datastream hook, called before a parameter write from DSHub or PAR:W is
 * stored; false refuses it with VALUE_ERROR (value_check.c). */
bool dsParameterValidateCallback(uint16_t address, uint32_t value)
{
    return value_check_parameter(address, value);
}

/*
 * datastream's flash hooks, used by its WRITE_FLASH (65001) and READ_FLASH
 * (65000) commands. Same as Save/Load Parameters (9/8), but the library always
 * replies OK, so a refusal shows only in PARAMS_STORE_STATUS. None touches the
 * QSPI: they queue a request or return RAM.
 */
void dsWriteParametersToFlash(ds_parameters_t * parList)
{
    (void)flash_store_request_save(parList);
}

void dsWriteBoardNameToFlash(const char* name)
{
    // Nothing to do: a save already stores the board name.
    (void)name;
}

void dsReadParametersFromFlash(ds_parameters_t * parList)
{
    (void)parList;     // always PARS
    (void)machine_command(machine_message_LOAD_PARAMETERS);
}

void dsReadBoardNameFromFlash(char* name, size_t maxLen)
{
    // Cached at boot or the last save; no flash access.
    const char *stored = flash_store_board_name();

    // Only a record that carried a name replaces the compiled-in default.
    if ((stored != NULL) && (stored[0] != '\0') && (maxLen > 0u))
    {
        strncpy(name, stored, maxLen - 1u);
        name[maxLen - 1u] = '\0';
    }
}
