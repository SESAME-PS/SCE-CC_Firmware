/*
 * console.c
 *
 * Task for handling all UART over USB
 * 
 * Created: 01/15/2020 12:31:46 AM
 *  Author: Sofian.jafar
 */ 


#include "console.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "usbd_cdc_if.h"

#include "stdio.h"

#include "application_commands.h"
#include "taskstats.h"
#include "application_config.h"

#include "stm32h747xx.h"
#include "TCPIP.h"
#include "ADC.h"
#include "machine.h"
#include "supervisor.h"
#include "logger.h"
#include "ps.h"
#include "dsRegisters.h"
#include "mx25l.h"
#ifdef AB_SELFTEST
#include "ab_record.h"
#endif
#include "shared_data.h"
#include "ad7606c_settings.h"
#include "crash_record.h"
#include "rtc_time.h"
#include "fw_version.h"
#include "interlock_text.h"

/* Dimensions the buffer into which input characters are placed. */
#define cmdUART_MAX_INPUT_SIZE	60

/* Dimensions the buffer into which string outputs can be placed. */
#define cmdUART_MAX_OUTPUT_SIZE	2048

/* DEL acts as a backspace. */
#define cmdASCII_DEL		( 0x7F )

static SemaphoreHandle_t                UART_mutex;

// Task handles
TaskHandle_t xCreatedAppUSBCLITask;
TaskHandle_t xCreatedAppUSBInfoTask;

/*
 * Various buffers used by the command line interpreter.
 */
static char cOutputString[ cmdUART_MAX_OUTPUT_SIZE ];
static char cInputString[ cmdUART_MAX_INPUT_SIZE ];

/* Const messages output by the command console. */
static const char * const pcNewLine = "\r\n";

/* variable used for storing Boot Swap Status */
uint32_t bootSwapped;

/* sdram test register for storing time in seconds */
uint32_t sdram_time_register __attribute__( ( section( ".sdram" ), aligned( 8 ) ) );

/* Time of the last received character (USB CLI task). */
static TickType_t m_last_input;

/* The firmware cannot see that the USB client is gone. So the console loses the
 * write control after USB_CLI_CONTROL_TIMEOUT_MS with no received character. It
 * has an effect only in the task that has the control: the USB CLI task. */
static void control_timeout_check(void)
{
    if ((xTaskGetTickCount() - m_last_input) >= pdMS_TO_TICKS(USB_CLI_CONTROL_TIMEOUT_MS))
    {
        (void)dsControlClientLost();
    }
}

/**
 * \brief Dump statistics to console
 */
static void _os_show_statistics(void);

static bool UART_mutex_take(void);
static void UART_mutex_give(void);
static void str_write(const char *s);
static void char_write(const char s);

static void task_app_usb_info_pause(bool pause)
{
    if (pause)
    {
        vTaskSuspend(xCreatedAppUSBInfoTask);
    }
    else
    {
        vTaskResume(xCreatedAppUSBInfoTask);
    }
}

/**
 * OS task that monitor console inputs and do actions
 */
static void prvAppUSBCLITask(void *pvParameters)
{
    char        cRxedChar;
    uint8_t     ucInputIndex = 0;
    BaseType_t  xReturned;
    bool        ucUSBInfoSuspended = false;

    union {
    uint32_t                xReceived_message;
    usbd_cdc_input_char_t   *RxData;
    } message;

	( void ) pvParameters;

    // clear the output string buffer
    memset( cOutputString, 0x00, cmdUART_MAX_OUTPUT_SIZE );
    // clear the input string buffer
    memset( cInputString, 0x00, cmdUART_MAX_INPUT_SIZE );

    // The info page is off after a boot: suspend the info task, so that it
    // uses no CPU time. An empty line (ENTER) turns the page on and off.
    task_app_usb_info_pause(true);
    ucUSBInfoSuspended = true;
    
	vTaskDelay(portTICK_PERIOD_MS * 5000);

    // remove all unhandled notifications
    xTaskNotifyStateClear( xCreatedAppUSBCLITask );

    for( ;; )
	{
		/* Wait for the next character.  The while loop is used in case
		INCLUDE_vTaskSuspend is not set to 1 - in which case portMAX_DELAY will
		be a genuine block time rather than an infinite block time. */
        // cRxedChar = char_read();

        // wait for data to be received
        while (xTaskNotifyWait(0xffffffff, 0xffffffff, &message.xReceived_message,
                               pdMS_TO_TICKS(USB_CLI_CONTROL_TIMEOUT_MS)) != pdTRUE)
        {
            control_timeout_check();
        }
        m_last_input = xTaskGetTickCount();
        
        cRxedChar = message.RxData->inputChar;

		/* Ensure exclusive access to the UART Tx. */
		if( UART_mutex_take() )
		{
			/* Echo the character back. */
            char_write(cRxedChar);

			/* Was it the end of the line? */
			if( ( cRxedChar == '\n' ) || ( cRxedChar == '\r' ) )
			{
				/* Just to space the output from the input. */
                str_write(pcNewLine);

				/* See if the command is empty, indicating that info task is
                to be toggled. */
				if( ucInputIndex == 0 )
				{
					// toggle the Info task display
					if (ucUSBInfoSuspended)
                    {
                        task_app_usb_info_pause(false);
                        ucUSBInfoSuspended = false;
                    }
                    else
                    {
                        task_app_usb_info_pause(true);
                        ucUSBInfoSuspended = true;
                    }
				}
                else
                {
                    /* Pass the received command to the command interpreter.  The
                    command interpreter is called repeatedly until it returns
                    pdFALSE	(indicating there is no more output) as it might
                    generate more than one string. */
                    do
                    {
                        /* Get the next output string from the command interpreter. */
                        cOutputString[ 0 ] = 0x00;
                        xReturned = FreeRTOS_CLIProcessCommand( cInputString, cOutputString, cmdUART_MAX_OUTPUT_SIZE );

                        /* Write the generated string to the UART. */
                        str_write(cOutputString);

                    } while( xReturned != pdFALSE );
                }

				/* All the strings generated by the input command have been
				sent.  Clear the input string ready to receive the next command.*/
				ucInputIndex = 0;
				memset( cInputString, 0x00, cmdUART_MAX_INPUT_SIZE );
			}
			else
			{
				if( cRxedChar == '\r' )
				{
					/* Ignore the character. Newlines are used to
					detect the end of the input string. */
				}
				else if( ( cRxedChar == '\b' ) || ( cRxedChar == cmdASCII_DEL ) )
				{
					/* Backspace was pressed.  Erase the last character in the
					string - if any. */
					if( ucInputIndex > 0 )
					{
						ucInputIndex--;
						cInputString[ ucInputIndex ] = '\0';
					}
				}
				else
				{
					/* A character was entered.  Add it to the string entered so
					far.  When a \n is entered the complete	string will be
					passed to the command interpreter. */
					if( ( cRxedChar >= ' ' ) && ( cRxedChar <= '~' ) )
					{
						if( ucInputIndex < cmdUART_MAX_INPUT_SIZE )
						{
							cInputString[ ucInputIndex ] = cRxedChar;
							ucInputIndex++;
						}
					}
				}
			}

			/* Must ensure to give the mutex back. */
			UART_mutex_give();
		}
	}
}

/**
 * OS task that monitor system status and show statistics every second
 */
static void prvAppUSBInfoTask(void *p)
{
    (void)p;
    
    vTaskDelay(portTICK_PERIOD_MS * 5000);
    static FLASH_OBProgramInitTypeDef OBInit;

    /* Get the Dual boot configuration status */
    HAL_FLASHEx_OBGetConfig(&OBInit);
    bootSwapped = (OBInit.USERConfig & OB_SWAP_BANK_ENABLE)>> FLASH_OPTSR_SWAP_BANK_OPT_Pos;

    vTaskDelay(1);


    for (;;) {
        
        if (UART_mutex_take()) 
            {
                sdram_time_register = (uint32_t) fGetRunTimeCounterValueInSeconds();
                _os_show_statistics();
                UART_mutex_give();
            }
        vTaskDelay(portTICK_PERIOD_MS * 1000);
    }
}

static void UART_mutex_create(void)
{
    UART_mutex = xSemaphoreCreateMutex();

    if (UART_mutex == NULL) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

static bool UART_mutex_take(void)
{
    return xSemaphoreTake(UART_mutex, ~0);
}

static void UART_mutex_give(void)
{
    xSemaphoreGive(UART_mutex);
}

/**
 * \brief Write string to console
 */
static void str_write(const char *s)
{
	uint32_t trialCount = 0;

    while (CDC_Transmit_HS((uint8_t *)s, (uint16_t) strlen(s)) == USBD_BUSY)
    {   
        vTaskDelay(1);
        trialCount++;
        /* If there were more than 10 unsuccessful trials it means the USB is not connected
           Try again in 1 seconds */
        if (trialCount > 10)
        {
            trialCount = 0;
            vTaskDelay(1000);
            control_timeout_check();    /* with no cable, the task stays in this loop */
        }
    }
}

/**
 * \brief Write character to console
 */
static void char_write(const char s)
{
	uint32_t trialCount = 0;

	while (CDC_Transmit_HS((uint8_t *)&s, 1) == USBD_BUSY)
    {   
        vTaskDelay(1);
        trialCount++;
        /* If there were more than 10 unsuccessful trials it means the USB is not connected
           Try again in 1 seconds */
        if (trialCount > 10)
        {
            trialCount = 0;
            vTaskDelay(1000);
            control_timeout_check();    /* with no cable, the task stays in this loop */
        }
    }
}

/**
 * \brief Dump statistics to console
 */
static void _os_show_statistics(void)
{
    // create two buffers to alternate between them so that USB does not mix data.
    // szList2 holds the task table: 2048 bytes give the full table for about 40 tasks.
    static char szList1[1024], szList2[2048];
    uint32_t ulIPAddress, ulNetMask, ulGatewayAddress, ulDNSServerAddress;
    char cBuffer[ 16 ];
    BaseType_t linkStatus = pdFALSE;

    /* Make sure the write buffer does not contain a string. */
    szList1[0] = ( char ) 0x00;
    sprintf(szList1, "%c%c%c%c", 0x1B, '[', '2', 'J');
    str_write(szList1);
    sprintf(szList2, "--- Number of tasks: \t\t\t%u\r\n", (unsigned int)uxTaskGetNumberOfTasks());
    str_write(szList2);
    sprintf(szList1, "--- Free Heap: \t\t\t\t%d\r\n", (int)xPortGetFreeHeapSize());
    str_write(szList1);
    sprintf(szList2, "--- Minimum Free Heap: \t\t\t%d\r\n", (int)xPortGetMinimumEverFreeHeapSize());
    str_write(szList2);
    sprintf(szList1, "--- Free Network Buffers: \t\t%d\r\n", (unsigned int)uxGetNumberOfFreeNetworkBuffers());
    str_write(szList1);
    sprintf(szList2, "--- Minimum Free Network Buffers: \t%d\r\n", (unsigned int)uxGetMinimumFreeNetworkBuffers());
    str_write(szList2);
    sprintf(szList1, "--- Time since startup [s]: \t\t%0.4f\r\n", fGetRunTimeCounterValueInSeconds());
    str_write(szList1);
    {
        // UTC time (spec rtc_timestamps), or "not set"
        char when[24] = "not set";
        const uint32_t now = rtc_time_now_s();
        if (now != 0u)
        {
            (void)rtc_time_format_iso(when, sizeof(when), now);
        }
        sprintf(szList1, "--- UTC time: \t\t\t\t%s\r\n", when);
        str_write(szList1);
    }
    str_write("--- Firmware: \t\t\t\tSCE2-CC " FW_VERSION_TEXT "\r\n");
    str_write("\nTasks Statistics:\r\n");
    taskStats(szList2, sizeof(szList2));
    str_write(szList2);

    /* Print out the network configuration, which may have come from a DHCP
    server. */
    #if ( ipconfigIPv4_BACKWARD_COMPATIBLE == 1 )
	{
		FreeRTOS_GetAddressConfiguration( &ulIPAddress, &ulNetMask, &ulGatewayAddress, &ulDNSServerAddress );
        linkStatus = xGetPhyLinkStatus();
	}
	#else
	{
		// Get endpoint to read network configuration
		NetworkEndPoint_t * pxEndPoint;
		/* Get the first end-point. */
		pxEndPoint = FreeRTOS_FirstEndPoint( NULL );

		FreeRTOS_GetEndPointConfiguration( &ulIPAddress, &ulNetMask, &ulGatewayAddress, &ulDNSServerAddress, pxEndPoint );
        linkStatus = xGetPhyLinkStatus( pxEndPoint->pxNetworkInterface );
	}
	#endif /* ipconfigIPv4_BACKWARD_COMPATIBLE */


    if (linkStatus == pdTRUE)
    {
        sprintf(szList1, "\r\nPhy Link UP\r\n");
    }
    else
    {
        sprintf(szList1, "\r\nPhy Link DOWN\r\n");
    }
    str_write(szList1);
    
    str_write("IP Address: ");
    FreeRTOS_inet_ntoa( ulIPAddress, cBuffer );
    str_write(cBuffer);
    str_write("\n\rNet mask:   ");
    FreeRTOS_inet_ntoa( ulNetMask, cBuffer );
    str_write(cBuffer);
    str_write("\n\rGateway:    ");
    FreeRTOS_inet_ntoa( ulGatewayAddress, cBuffer );
    str_write(cBuffer);
    str_write("\n\rDNS server: ");
    FreeRTOS_inet_ntoa( ulDNSServerAddress, cBuffer );
    str_write(cBuffer);
    str_write("\n\n\r");

    // AD7606C configuration result, as CM7 left it at boot (see ad7606c_settings.h)
    sprintf(szList2, "AD7606C: %s  detail 0x%02lX  ID 0x%02lX  STATUS 0x%02lX  DIAG_ERR 0x%02lX  OPEN 0x%02lX  OV 0x%02lX  UV 0x%02lX\r\n\n",
            ad7606c_status_string(SHARED.adc_config_status),
            SHARED.adc_config_detail, SHARED.adc_id, SHARED.adc_status_reg,
            SHARED.adc_digital_diag_err, SHARED.adc_open_detected,
            SHARED.adc_ov_err, SHARED.adc_uv_err);
    str_write(szList2);

    // print ADC readings
    str_write("ADC Readings:\r\n");
    str_write("CH1\t\tCH2\t\tCH3\t\tCH4\t\tCH5\t\tCH6\t\tCH7\t\tCH8\r\n");
    sprintf(szList2, "%.6f\t%.6f\t%.6f\t%.6f\t%.6f\t%.6f\t%.6f\t%.6f\r\n\n", read_ADC(0, 1), read_ADC(1, 1), read_ADC(2, 1), read_ADC(3, 1), read_ADC(4, 1), read_ADC(5, 1), read_ADC(6, 1), read_ADC(7, 1));
    str_write(szList2);

    #if (ADC_CHANNELS == 12)
        str_write("CH7\t\tCH8\t\tCH9\t\tCH10\t\tCH11\t\tCH12\r\n");
        sprintf(szList1, "%.6f\t%.6f\t%.6f\t%.6f\t%.6f\t%.6f\r\n\n", read_ADC(6, 1), read_ADC(7, 1), read_ADC(8, 1), read_ADC(9, 1), read_ADC(10, 1), read_ADC(11, 1));
        str_write(szList1);
    #endif

    // print power supply values
    str_write("I_PS\t\tV_PS\t\tI_GUN\r\n");
    // sprintf(szList2, "%.6f\t%.6f\t%.6f\r\n\n", read_I_ps(), read_V_ps(), read_I_GUN());
    // str_write(szList2);

    //print states of the system
    str_write("Machine\t\tPS\t\tLogger\t\tSupervisor\r\n");
    sprintf(szList1, "%-8.11s\t%-8.11s\t%-8.11s\t%-8.11s\r\n", get_machine_state_string(), get_ps_state_string(), get_logger_state_string(), get_supervisor_state_string());
    str_write(szList1);

    // interlocks and warnings by name, the same text as STATE:GENERAL:S
    (void)interlock_text_write(szList2, sizeof(szList2));
    str_write(szList2);

    sprintf(szList1, "\rThis is Bank %lu \r\n", bootSwapped);
    str_write(szList1);

    // print SDRAM test register
    sprintf(szList2, "SDRAM timer register: %lu \r\n", sdram_time_register);
    str_write(szList2);

    // QSPI flash bring-up (mx25l_result_t: 0 = OK); the chip itself belongs to
    // the flash store, so nothing is read from it here.
    sprintf(szList2, "QSPI flash: ID 0x%06lX, init %d\r\n", mx25l_jedec_id(), (int)mx25l_status());
    str_write(szList2);
#ifdef MX25L_SELFTEST
    sprintf(szList2, "QSPI self-test: %d\r\n", (int)mx25l_selftest_result);
    str_write(szList2);
#endif
#ifdef AB_SELFTEST
    sprintf(szList2, "A/B record self-test: %lu (0 = pass, else failed step)\r\n", ab_selftest_result);
    str_write(szList2);
#endif
    str_write("\r\n");

    str_write("--- Press ENTER to stop the info print\r\n");

    str_write(cInputString);
}

#define _SPRINTF_OVERRIDE 0
#if _SPRINTF_OVERRIDE
/* Override sprintf implement to optimize */

static const unsigned m_val[] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u, 10000u, 1000u, 100u, 10u, 1u};
int                   sprintu(char *s, unsigned u)
{
    char tmp_buf[12];
    int  i, n = 0;
    int  m;

    if (u == 0) {
        *s = '0';
        return 1;
    }

    for (i = 0; i < 10; i++) {
        for (m = 0; m < 10; m++) {
            if (u >= m_val[i]) {
                u -= m_val[i];
            } else {
                break;
            }
        }
        tmp_buf[i] = m + '0';
    }
    for (i = 0; i < 10; i++) {
        if (tmp_buf[i] != '0') {
            break;
        }
    }
    for (; i < 10; i++) {
        *s++ = tmp_buf[i];
        n++;
    }
    return n;
}

int sprintf(char *s, const char *fmt, ...)
{
    int     n = 0;
    va_list ap;
    va_start(ap, fmt);
    while (*fmt) {
        if (*fmt != '%') {
            *s = *fmt;
            s++;
            fmt++;
            n++;
        } else {
            fmt++;
            switch (*fmt) {
            case 'c': {
                char valch = va_arg(ap, int);
                *s         = valch;
                s++;
                fmt++;
                n++;
                break;
            }
            case 'd': {
                int vali = va_arg(ap, int);
                int nc;

                if (vali < 0) {
                    *s++ = '-';
                    n++;
                    nc = sprintu(s, -vali);
                } else {
                    nc = sprintu(s, vali);
                }

                s += nc;
                n += nc;
                fmt++;
                break;
            }
            case 'u': {
                unsigned valu = va_arg(ap, unsigned);
                int      nc   = sprintu(s, valu);
                n += nc;
                s += nc;
                fmt++;
                break;
            }
            case 's': {
                char *vals = va_arg(ap, char *);
                while (*vals) {
                    *s = *vals;
                    s++;
                    vals++;
                    n++;
                }
                fmt++;
                break;
            }
            default:
                *s = *fmt;
                s++;
                fmt++;
                n++;
            }
        }
    }
    va_end(ap);
    *s = 0;
    return n;
}
#endif /* _SPRINTF_OVERRIDE */

/**
 * \brief Create OS task for console input/output
 */
static void task_app_usb_CLI_create(void)
{
    /* Create the task that handles the CLI. */
    if (xTaskCreate(
            prvAppUSBCLITask, USB_CLI_TASK_NAME, USB_CLI_TASK_STACK_SIZE, NULL, USB_CLI_TASK_PRIORITY, &xCreatedAppUSBCLITask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }

    /* Register the USB console task with datastream system */
    dsRegisterControlTask(xCreatedAppUSBCLITask, ds_control_USB, USB_CLI_TASK_NAME);
}

/**
 * \brief Create OS task for system status on debug UART
 */
static void task_app_usb_info_create(void)
{
    /* Create task to monitor processor activity */
    if (xTaskCreate(
            prvAppUSBInfoTask, USB_INFO_TASK_NAME, USB_INFO_TASK_STACK_SIZE, NULL, USB_INFO_TASK_STACK_PRIORITY, &xCreatedAppUSBInfoTask)
        != pdPASS) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

void usb_uart_start(void)
{
    UART_mutex_create();

    // maintain order in creating the tasks here because the CLI taks suspends info task
    task_app_usb_info_create();
    task_app_usb_CLI_create();
}
