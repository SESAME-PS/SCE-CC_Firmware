/*
 * flash.c
 *
 * Created: 2/7/2021 3:29:12 PM
 *  Author: Sofian.jafar
 */ 

#include "parameters.h"
#include "dsParameters.h"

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

#define PARAMETERS_FLASH_SECTOR FLASH_SECTOR_7
#define PARAMETERS_FLASH_BANK   FLASH_BANK_2
#define FLASH_BYTE_ALIGNMENT    32

// A pointer to the last valid parameters in flash 
static ds_parameters_t *flashParameters = NULL;
static uint32_t    ds_parameters_t_aligned_size = 0;

// The whole flash sector (used for user data), all flash storage must be aligned to the size of the chunk (256 bits = 32 bytes)
uint8_t user_flash_region[FLASH_SECTOR_SIZE] __attribute__( ( section(".usr_flash" ) , aligned(FLASH_BYTE_ALIGNMENT)));

typedef enum {
	quickWriteReady,
	quickWritten
}quickWriteState_t;

static quickWriteState_t quickwritestate = quickWriteReady;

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

static void     initialize_parameters_in_flash(void);

static ds_parameters_t* findLastValidParametersAddress(void);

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


/*************************************
        Function definitions
 ************************************/
/*
 * write parameters struct to flash
 */
void vWriteParametersToFlash(ds_parameters_t * parList, erase_flash_t erase)
{
    // find the last valid parameters address in the flash
    if (flashParameters == NULL)
    {
        flashParameters = findLastValidParametersAddress();
    }

    // read the last write count and increment it if it is not zero
//    if (PARS.byName.PARAMETERS_SETS_IN_FLASH == 0)
//    {
//        PARS.byName.PARAMETERS_SETS_IN_FLASH = 1;
//    }
//    else
//    {
//        PARS.byName.PARAMETERS_SETS_IN_FLASH = flashParameters->PARAMETERS_SETS_IN_FLASH + 1;
//    }

    HAL_FLASH_Unlock();

    // check if the flash is being erased or not
    if (erase == ERASE_FLASH)
    {
        // Check if there's enough space to write at least 2 new sets of data
        if ( ( (uint32_t)(flashParameters) + 2 * (uint32_t)ds_parameters_t_aligned_size) >
                                            (uint32_t)&user_flash_region[FLASH_SECTOR_SIZE - 1])
        {
            // erase whole sector as we have fully filled it
            FLASH_Erase_Sector(PARAMETERS_FLASH_SECTOR, PARAMETERS_FLASH_BANK, VOLTAGE_RANGE_2);
            // reset the flash data pointer
            flashParameters = (ds_parameters_t*)&user_flash_region[0];
            // reset the parameters count
//            PARS.byName.PARAMETERS_SETS_IN_FLASH = 1;
        }

        // flash can be written quickly now
        quickwritestate = quickWriteReady;
    }
    else if (quickwritestate == quickWritten) // if written quickly previously do not write again
    {
    	return;
    }
    else // flash is being written without erase, this is to indicate this
    {
    	quickwritestate = quickWritten;
    }

    // set the pointer to the new write position
    flashParameters = (ds_parameters_t *) ((uint32_t) flashParameters + ds_parameters_t_aligned_size);

    // write the marker in order to detect the memory location
//    PARS.byName.PARAMETERS_INITIALIZATION_MARKER = FLASH_PARS_MARKER;

    // flash is programmed in chunks at a time so program it accordingly
    for ( uint32_t i = 0; i < DS_PARAMETERS_T_SIZE; i++ )
    {
        if ( i % ( FLASH_BYTES_PER_CHUNK ) == 0 )
        {
            HAL_FLASH_Program(FLASH_TYPEPROGRAM_FLASHWORD, 
                              ((uint32_t)flashParameters) + i,               // starting address of every 256bit aligned chunk of flash data
                              ((uint32_t)parList) + i);                       // starting address of corresponding flash data in ram
        }
    }

    
    HAL_FLASH_Lock();
}

/**
 * @brief Reads the flash parameters by copying the parameters stored in flash to RAM.
 *
 * This function copies the parameters stored in the flash memory to the RAM. The parameters
 * in RAM can then be used and modified by the system. The parameters in flash are aligned
 * to 32 bytes, while the parameters in RAM are aligned to 4 bytes.
 *
 * @return void
 */
void vReadParametersFromFlash(ds_parameters_t * parList)
{
    // find the last valid parameters address in the flash sector
    if (flashParameters == NULL)
    {
        flashParameters = findLastValidParametersAddress();
    }
    
    // read the flash sector into the parameters struct
    memcpy((void *)parList, (void *)flashParameters, sizeof(ds_parameters_t));
}

/**
 * @brief Finds the last valid parameters location in flash memory.
 *
 * This function searches for the last occurrence of valid parameters in the flash sector by:
 * - Calculating aligned size of parameters structure (PARAMETERS_T_SIZE + alignment padding)
 * - Scanning flash sector in aligned chunks
 * - Validating each chunk by checking PARAMETERS_INITIALIZATION_MARKER against FLASH_PARS_MARKER
 * - If no valid parameters found, returns base address of flash sector
 *
 * @return ds_parameters_t* Pointer to the last valid parameters structure in flash
 *                      If no valid parameters found, returns pointer to start of flash sector
 */

ds_parameters_t* findLastValidParametersAddress(void)
{
    ds_parameters_t* lastVlidParameterAddress = NULL;

   ds_parameters_t_aligned_size = DS_PARAMETERS_T_SIZE + (FLASH_BYTE_ALIGNMENT - (DS_PARAMETERS_T_SIZE % FLASH_BYTE_ALIGNMENT));
    // search for valid flash parameters starting at the beginning of the flash sector
    for (size_t offset = 0; offset < FLASH_SECTOR_SIZE; offset += ds_parameters_t_aligned_size)
    {
       ds_parameters_t* entry = (ds_parameters_t*)&user_flash_region[offset];
        // check if this location has a valid parameter struct
//        if (entry->PARAMETERS_INITIALIZATION_MARKER == FLASH_PARS_MARKER)
//        {
//            lastVlidParameterAddress = entry;
//        }
    }

    // if flash parameters not found then use the base address as a starting point
    if (lastVlidParameterAddress == NULL)
    {
        lastVlidParameterAddress = (ds_parameters_t*)&user_flash_region[0];
    }
    return lastVlidParameterAddress;
}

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

void vRegisterParameters_CLICommands( void )
{
    /* Register all the command line commands defined immediately above. */
    FreeRTOS_CLIRegisterCommand( &writeParameter );
    FreeRTOS_CLIRegisterCommand( &readParameter );
}

// TODO: implement a function to reset parameters to default values once system is defined
void init_Parameters(void)
{
    // detect the reset button pressed for at least 0.5s
    // TODO: check if this value is correct
	int64_t resetButtonCounter = 10000;
	while ( (get_pin(MEMORY_RESET_GPIO_Port, MEMORY_RESET_Pin) == GPIO_PIN_RESET) && (resetButtonCounter > 0) )
	{
		resetButtonCounter--;
	}

	// check if reset button was pressed for 5 seconds
	if (resetButtonCounter <= 0)
	{
		// reinitialize all values
		initialize_parameters_in_flash();
	}
    else // if reset button was not pressed, then find last valid parameters
    {
        // read the last valid parameters from flash
        flashParameters = findLastValidParametersAddress();
    }
    
    // Check if parameters are initialized, if not then initialize them with defaults
//    if (flashParameters->PARAMETERS_INITIALIZATION_MARKER != FLASH_PARS_MARKER)
//    {
//        initialize_parameters_in_flash();
//    }
    
    // read stored parameters to be used
    vReadParametersFromFlash(&PARS);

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

    parList->byName.I_PS_INTERLOCK_VAL                = 8.5f;
    parList->byName.V_PS_INTERLOCK_VAL                = 6.0f;
    parList->byName.RESISTANCE_HIGH_INTERLOCK_VAL  = 5;
    parList->byName.RESISTANCE_LOW_INTERLOCK_VAL   = 0.1f;
    parList->byName.INTERLOCKS_MASK                    = 0xFFFFFFFF;
    
    unset_bit(parList->byName.INTERLOCKS_MASK, RESISTANCE_INTERLOCK_BIT);
    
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

//    parList->byName.PARAMETERS_SETS_IN_FLASH           = 0;
    parList->byName.DEVICE_ID                          = DEFAULT_DEVICE_ID;
//    parList->byName.PARAMETERS_INITIALIZATION_MARKER   = FLASH_parList_MARKER;

    // TODO: enable writing to flash later
    // vWriteParametersToFlash(&parList, ERASE_FLASH);

    // register all commands for parameter handling
    vRegisterParameters_CLICommands();
}
