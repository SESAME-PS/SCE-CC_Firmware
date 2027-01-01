/*
 * usb_console.c
 *
 * The USB console: the command line, and the live information page. The
 * commands run in console_run() (console.c), which the TCP console also uses.
 * 
 * Created: 01/15/2020 12:31:46 AM
 *  Author: Sofian.jafar
 */ 


#include "usb_console.h"
#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "FreeRTOS_CLI.h"
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"
#include "NetworkInterface.h"
#include "NetworkBufferManagement.h"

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

/* Dimensions the buffer into which string outputs can be placed. */
#define cmdUART_MAX_OUTPUT_SIZE	2048

/* DEL acts as a backspace. */
#define cmdASCII_DEL		( 0x7F )

/* Bytes that the USB CLI takes from the input at a time. */
#define cmdUART_RX_CHUNK	64

/* Wait for UART_mutex after a first time-out in the same line, so that "console busy"
 * comes soon after the limit CONSOLE_WAIT_MS. */
#define cmdUART_RETRY_MS	200u

/* The USB output: the USB CLI and the live page. Rule: the USB Info task is suspended
 * only by the task that holds this mutex, so it is never suspended while it holds it. */
static SemaphoreHandle_t                UART_mutex;

// Task handles
static TaskHandle_t xCreatedAppUSBCLITask;
static TaskHandle_t xCreatedAppUSBInfoTask;

/*
 * Various buffers used by the command line interpreter.
 */
static char cOutputString[ cmdUART_MAX_OUTPUT_SIZE ];
static char cInputString[ CONSOLE_LINE_SIZE ];
static char cRxChunk[ cmdUART_RX_CHUNK ];
/* The echo of a chunk. */
static char cEcho[ cmdUART_RX_CHUNK + 1 ];

/* State of the input line (USB CLI task). */
static uint8_t m_index;            /* characters in cInputString */
static bool    m_too_long;         /* the line has more characters than cInputString can hold */
static bool    m_lock_failed;      /* UART_mutex was busy for a part of this line */
static bool    m_last_was_cr;      /* CR LF is one line end */
static bool    m_info_on;          /* the live page is on */

/* The client did not read: drop the rest of this output. The holder of UART_mutex uses it. */
static bool    m_output_cut;
/* The USB has still not sent the last text: do not wait for it again. */
static bool    m_tx_stalled;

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

static bool UART_mutex_take(TickType_t wait);
static void UART_mutex_give(void);
static bool usb_write(const char *s, size_t len);
static void str_write(const char *s);

/* Start a new output: a command, or one live page. */
static void output_begin(void)
{
    m_output_cut = false;
}

/* Call it only while the task holds UART_mutex (see there). */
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

/* The USB CLI as the client of console_run(). */
static bool usb_send(const char *text, void *context)
{
    (void)context;
    str_write(text);
    return !m_output_cut;
}

/* A line is complete: run it, or switch the live page with an empty line. The task
 * holds UART_mutex. */
static void line_end(void)
{
    output_begin();
    str_write(pcNewLine);

    if (m_too_long)
    {
        str_write(pcConsoleLineTooLong);
    }
    else if (m_index == 0u)
    {
        m_info_on = !m_info_on;
        task_app_usb_info_pause(!m_info_on);
    }
    else
    {
        (void)console_run(cInputString, cOutputString, cmdUART_MAX_OUTPUT_SIZE, usb_send, NULL);
    }

    m_index    = 0u;
    m_too_long = false;
    memset(cInputString, 0x00, CONSOLE_LINE_SIZE);
}

/* One character inside a line. */
static void line_char(char c)
{
    if ((c == '\b') || (c == cmdASCII_DEL))
    {
        // Backspace: remove the last character, if any.
        if (m_index > 0u)
        {
            m_index--;
            cInputString[m_index] = '\0';
        }
    }
    else if ((c >= ' ') && (c <= '~'))
    {
        // The last byte of cInputString stays 0: it ends the string.
        if (m_index < (CONSOLE_LINE_SIZE - 1u))
        {
            cInputString[m_index] = c;
            m_index++;
        }
        else
        {
            m_too_long = true;
        }
    }
}

/* A line is complete, but the live page or the other console holds UART_mutex for too
 * long: tell the user, and do not run the line. */
static void line_refuse(void)
{
    console_count_busy();
    (void)usb_write(pcNewLine, strlen(pcNewLine));
    (void)usb_write(pcConsoleBusy, strlen(pcConsoleBusy));
    m_index       = 0u;
    m_too_long    = false;
    m_lock_failed = false;
    memset(cInputString, 0x00, CONSOLE_LINE_SIZE);
}

/* Take UART_mutex for the received bytes. */
static bool input_lock(void)
{
    const bool locked = UART_mutex_take(pdMS_TO_TICKS(m_lock_failed ? cmdUART_RETRY_MS : CONSOLE_WAIT_MS));

    m_lock_failed = !locked;
    if (locked)
    {
        output_begin();
    }
    return locked;
}

/* Process the received bytes: collect the echo, and send it at each line end and at
 * the end of the bytes. Without UART_mutex, the characters have no echo, but the line
 * keeps them. Only a complete line can be refused, so no part of it remains. */
static void process_input(const char *data, size_t n)
{
    size_t echo   = 0u;
    bool   locked = false;
    bool   tried  = false;              // input_lock() was called for this line

    for (size_t i = 0u; i < n; i++)
    {
        const char c       = data[i];
        const bool is_end  = (c == '\r') || (c == '\n');
        const bool is_crlf = (c == '\n') && m_last_was_cr;

        m_last_was_cr = (c == '\r');
        if (is_crlf)
        {
            continue;                   // the second byte of a line end: it needs no lock
        }
        if (!tried)
        {
            locked = input_lock();
            tried  = true;
        }
        if (locked)
        {
            cEcho[echo] = c;
            echo++;
        }

        if (!is_end)
        {
            line_char(c);
        }
        else if (locked)
        {
            cEcho[echo] = '\0';
            str_write(cEcho);
            echo = 0u;
            line_end();
            output_begin();
        }
        else
        {
            line_refuse();
            tried = false;              // try again for the next line
        }
    }

    if (locked)
    {
        cEcho[echo] = '\0';
        str_write(cEcho);
        UART_mutex_give();
    }
}

/**
 * OS task that monitor console inputs and do actions
 */
static void prvAppUSBCLITask(void *pvParameters)
{
	( void ) pvParameters;

    // The info page is off after a boot: suspend the info task, so that it
    // uses no CPU time. An empty line (ENTER) turns the page on and off.
    (void)UART_mutex_take(portMAX_DELAY);
    task_app_usb_info_pause(true);
    UART_mutex_give();

    for( ;; )
	{
        const size_t n = CDC_Read_HS(cRxChunk, sizeof(cRxChunk), pdMS_TO_TICKS(USB_CLI_CONTROL_TIMEOUT_MS));

        if (n == 0u)
        {
            control_timeout_check();
            continue;
        }
        m_last_input = xTaskGetTickCount();
        process_input(cRxChunk, n);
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
        
        if (UART_mutex_take(portMAX_DELAY))
            {
                sdram_time_register = (uint32_t) fGetRunTimeCounterValueInSeconds();
                output_begin();
                _os_show_statistics();
                UART_mutex_give();
            }
        vTaskDelay(portTICK_PERIOD_MS * 1000);
    }
}

static void UART_mutex_create(void)
{
    UART_mutex = xSemaphoreCreateMutex();


    if ((UART_mutex == NULL) || !CDC_RxCreate()) {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}

static bool UART_mutex_take(TickType_t wait)
{
    return xSemaphoreTake(UART_mutex, wait) == pdTRUE;
}

static void UART_mutex_give(void)
{
    xSemaphoreGive(UART_mutex);
}

/* Send len bytes (at most APP_TX_DATA_SIZE). Wait at most CONSOLE_WAIT_MS until the
 * host has read the last text. false: it did not read, or there is no host. */
static bool usb_write(const char *s, size_t len)
{
    const TickType_t start = xTaskGetTickCount();
    uint8_t          result;

    while ((result = CDC_Transmit_HS((uint8_t *)s, (uint16_t)len)) == USBD_BUSY)
    {
        // After one time-out, do not wait again until the host reads.
        if (m_tx_stalled || ((xTaskGetTickCount() - start) >= pdMS_TO_TICKS(CONSOLE_WAIT_MS)))
        {
            m_tx_stalled = true;
            return false;
        }
        vTaskDelay(1);
    }
    if (result == USBD_OK)
    {
        m_tx_stalled = false;
    }
    return result == USBD_OK;
}

/**
 * \brief Write string to console. The task holds UART_mutex. If the host does not
 * read, the rest of this output is dropped and counted one time.
 */
static void str_write(const char *s)
{
    const size_t len = strlen(s);

    if ((len == 0u) || m_output_cut)
    {
        return;
    }
    if (!usb_write(s, len))
    {
        m_output_cut = true;
        console_count_dropped();
    }
}

/**
 * \brief Dump statistics to console
 */
static void _os_show_statistics(void)
{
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

#if (USB_CONSOLE_TEST == 1)
/* Test build: CON:HOLD ms holds UART_mutex for ms. The command itself holds the
 * command lock. The USB console holds UART_mutex already when it runs a command. */
static BaseType_t prvHoldCommand(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(cmd, 1, &len);
    const bool take = (xTaskGetCurrentTaskHandle() != xCreatedAppUSBCLITask);

    if (take)
    {
        (void)xSemaphoreTake(UART_mutex, portMAX_DELAY);
    }
    vTaskDelay(pdMS_TO_TICKS(strtoul(arg, NULL, 0)));
    if (take)
    {
        UART_mutex_give();
    }
    snprintf(out, max, "hold done\r\n");
    return pdFALSE;
}

static const CLI_Command_Definition_t HoldCommand =
{
    "CON:HOLD", "\r\nCON:HOLD <ms>:\r\n Test build: hold the locks of the consoles\r\n", prvHoldCommand, 1
};
#endif

void usb_uart_start(void)
{
#if (USB_CONSOLE_TEST == 1)
    FreeRTOS_CLIRegisterCommand(&HoldCommand);
#endif
    UART_mutex_create();

    // maintain order in creating the tasks here because the CLI taks suspends info task
    task_app_usb_info_create();
    task_app_usb_CLI_create();
}
