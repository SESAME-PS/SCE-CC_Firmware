/*
 * sdcard_logger.c
 *
 *  Created on: Jul 4, 2024
 *      Author: skjaf
 */

#include <TCPDebugLog.h>
#include "sdcard_logger.h"

// #include "string.h"
#include "fatfs.h"

#include "main.h"

#include "printf.h"
#include "string.h"
#include "application_config.h"
#include "crash_record.h"
#include "rtc_time.h"


TaskHandle_t xCreatedAppSDCardLoggerTask;

const char headerString[] = "出力日時,実行モード,実行中処理,庫内温度TP1,庫内温度TP2,庫内温度平均,品温PT3,品温PT4,品温PT5,品温PT6,品温PT7,品温PT8,冷媒温度TE1,冷媒温度TE2,冷媒温度TE3,冷媒温度TE4,低圧圧力PE1,低圧圧力PE2,低圧圧力PE3,低圧圧力PE4,蒸発温度PE1,蒸発温度PE2,蒸発温度PE3,蒸発温度PE4,冷凍機,霜取ヒーター,ドアヒーター,電磁弁,膨張弁開度１,膨張弁開度２,膨張弁開度３,膨張弁開度４,風速,異常内容００,異常内容０１,異常内容０２,異常内容０３,異常内容０４,異常内容０５\r\n";

char debugString[DEBUG_MAX_MESSAGE_SIZE] = ""; // Error

typedef enum {
    filenameTimestamp,
    logEntryTimestamp
}timeStamp_t;

/* The file name or the line time from the RTC (spec rtc_timestamps), UTC.
 * Not set (TS7): "NOTSET_<uptime s>.csv" and "NOTSET +<uptime s>". */
static void generateTimestamp(char* fileName, timeStamp_t type)
{
    const uint32_t now = rtc_time_now_s();
    const unsigned long up = (unsigned long)(xTaskGetTickCount() / configTICK_RATE_HZ);

    if (now == 0u)
    {
        if (type == logEntryTimestamp)
            sprintf(fileName, "NOTSET +%lu", up);
        else if (type == filenameTimestamp)
            sprintf(fileName, "NOTSET_%lu.csv", up);
        return;
    }

    rtc_time_parts_t p;
    rtc_time_split(now, &p);
    if (type == logEntryTimestamp)
        sprintf(fileName, "%04u-%02u-%02u %02u:%02u:%02u", (unsigned)p.year, (unsigned)p.month, (unsigned)p.day,
                (unsigned)p.hour, (unsigned)p.minute, (unsigned)p.second);
    else if (type == filenameTimestamp)
        sprintf(fileName, "%04u%02u%02u_%02u%02u%02u.csv", (unsigned)p.year, (unsigned)p.month, (unsigned)p.day,
                (unsigned)p.hour, (unsigned)p.minute, (unsigned)p.second);
}

static void generateLogEntry(char* entry)
{
    char timestamp[24] = "";

    generateTimestamp(timestamp, logEntryTimestamp);
    sprintf(entry, "%s,%s\r\n",
                    timestamp, "new log entry data..."); 
}

static void read_rc(FRESULT rc, char *error)
{
	const char *str =
		"OK\0" "DISK_ERR\0" "INT_ERR\0" "NOT_READY\0" "NO_FILE\0" "NO_PATH\0"
		"INVALID_NAME\0" "DENIED\0" "EXIST\0" "INVALID_OBJECT\0" "WRITE_PROTECTED\0"
		"INVALID_DRIVE\0" "NOT_ENABLED\0" "NO_FILE_SYSTEM\0" "MKFS_ABORTED\0" "TIMEOUT\0"
		"LOCKED\0" "NOT_ENOUGH_CORE\0" "TOO_MANY_OPEN_FILES\0" "INVALID_PARAMETER\0";
	uint32_t i;

	for (i = 0; (FRESULT)i != rc && *str; i++) {
		while (*str++) ;
	}
	strcpy(error, str);
}
static void close_file(const char *filename, FIL *file)
{
    FRESULT res;    // FatFs function common result code
    char error[100] = ""; // Error

    sprintf(debugString, "Closing file: %s\n\r", filename);
    print_debug(debugString);
    res = f_close(file);
    if( res != FR_OK)
    {
        // Not able to open for some reason, this should not happen if file system is loaded 
        read_rc(res, error);
        sprintf(debugString, "File (%s) close Error: %d, %s.\n\r", filename, res, error);
        print_debug(debugString);
        
    }
    else
    {
        sprintf(debugString, "%s closed successfully\n\n\r", filename);
        print_debug(debugString);
    }
    vTaskDelay( 100 );
}

static void open_file(const char *filename, FIL *file)
{
    FRESULT res;    // FatFs function common result code
    char error[100] = ""; // Error

    sprintf(debugString, "Opening new file: %s\n\r", filename);
    print_debug(debugString);
#if 0
    res = f_open(file, filename, FA_OPEN_APPEND | FA_WRITE);
    if( res != FR_OK)
    {
        // Not able to open for some reason, this should not happen if file system is loaded 
        read_rc(res, error);
        sprintf(debugString, "File (%s) open Error: %d, %s.\n\r", filename, res, error);
        print_debug(debugString);
        
        // try to close the file
        close_file(filename, file);
    }
    else
    {
        sprintf(debugString, "%s opened successfully\n\n\r", filename);
        print_debug(debugString);
    }
#endif

    while( ( res = f_open( file, filename, FA_OPEN_APPEND | FA_WRITE ) ) != FR_OK )
    {
        // Not able to open for some reason, this should not happen if file system is loaded 
        read_rc(res, error);
        sprintf(debugString, "File (%s) open Error: %d, %s.\n\r", filename, res, error);
        print_debug(debugString);
        
        // try to close the file
        close_file(filename, file);
    }

    sprintf(debugString, "%s opened successfully\n\n\r", filename);
    print_debug(debugString);
    vTaskDelay( 100 );
}


static void write_line_to_file(FIL *file, char *line, char *filename)
{
    FRESULT res;    // FatFs function common result code
    UINT byteswritten; // Number of bytes written
    char error[100] = ""; // Error
    
#if 0
    //Write to the text file
    res = f_write(file, line, strlen(line), &byteswritten);
    if((byteswritten == 0) || (res != FR_OK))
    {
        read_rc(res, error);
        sprintf(debugString, "File (%s) Write Error: %d, %s.\n\n\r", filename, res, error);
        print_debug(debugString);

        print_debug("Closing the file then reopening it to fix issue.\n\r");
        close_file(filename, file);
        open_file(filename, file);
        // Could not write for some reason or another, don't return after this line to close file
    }else
    {
        print_debug("Line written successfully\n\n\r");
    }
#endif
    while(1)
    {
        res = f_write(file, line, strlen(line), &byteswritten);
        if((byteswritten == 0) || (res != FR_OK))
        {
            read_rc(res, error);
            sprintf(debugString, "File (%s) Write Error: %d, %s.\n\n\r", filename, res, error);
            print_debug(debugString);

            print_debug("Closing the file then reopening it to fix issue.\n\r");

            close_file(filename, file);
            open_file(filename, file);
            // Could not write for some reason or another, don't return after this line to close file
        }
        else
        {
            break;
        }
    }

    print_debug("Line written successfully\n\n\r");
    vTaskDelay( 100 );

    // sync the contents of the file
    f_sync(file);
    vTaskDelay( 100 );
}

uint16_t	uiSDLogYear    = 0, uiSDLogMonth    = 0, uiSDLogDay    = 0, uiSDLogHour    = 0, uiSDLogMin    = 0, uiSDLogSec    = 0;
//uint16_t	uiSDLogYearOld = 0, uiSDLogMonthOld = 0, uiSDLogDayOld = 0, uiSDLogHourOld = 0, uiSDLogMinOld = 0, uiSDLogSecOld = 0;
uint16_t	uiSDLogElapSecUpper16 = 0, uiSDLogElapSecUnder16 = 0;
extern	uint64_t	tim1msCounterMax;
static void task_sdcard_logger(void *p)
{
	(void)p;
    /* this is to get around compiler complaining about improper type of variable
   * complain from xTaskNotifyWait */
    union {
        uint32_t xReceived_message;
        sdcard_logger_message_t Received_message;
    } message;

    FIL file;                           // file object for sdcard
    char currentFileName[30] = "";
    char line[256] = "";

    // wait time before starting to log
    vTaskDelay(SDCARD_LOGGER_BOOT_WAIT);

    // mount sdcard device
    if(SD_card_detected != 1)
	{
        // sd card not inserted or not detected, suspend task and dont allow for writes
        sprintf(debugString, "SD card not detected, suspending task\n\r");
        print_debug(debugString);
        vTaskSuspend(NULL);
    }
    else
    {
        MX_FATFS_Init();
    }

    // Generate the first file name
    generateTimestamp(currentFileName, filenameTimestamp);
    // create the first file
    open_file(currentFileName, &file);
    print_debug("Writing header line\n\r");
    write_line_to_file(&file, (char *)headerString, currentFileName);

    for (;;) {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        switch (message.Received_message) 
        {
            case sdcard_logger_message_new_file:                       // a new file is to be started, generate it's name then write to it (notice no break) 
                // close previous file first
                close_file(currentFileName, &file);
                // generate new file name
                generateTimestamp(currentFileName, filenameTimestamp);
                // open new file
                open_file(currentFileName, &file);
                
                print_debug("Writing header line\n\r");
                // write header to new file
                write_line_to_file(&file, (char *)headerString, currentFileName);

                // Output the first line
                generateLogEntry(line);
                
                sprintf(debugString, "Writing the following line:\n\r%s", line);
                print_debug(debugString);
                write_line_to_file(&file, line, currentFileName);
            case sdcard_logger_message_new_log:
                if (strcmp(currentFileName, "") != 0)
                {
                    generateLogEntry(line);
                    
                    sprintf(debugString, "Writing the following line:\n\r%s", line);
                    print_debug(debugString);
                    write_line_to_file(&file, line, currentFileName);
                }
                break;
            default:
                break;
        }
    }
}


/**
 * \brief Create OS task for writing freezer log files to sdcard
 */
void task_app_sdcard_logger_create(void)
{
	/* Create task to make led1 blink */
	if (xTaskCreate(task_sdcard_logger, SDCARD_LOGGER_NAME, SDCARD_LOGGER_STACK_SIZE, NULL, SDCARD_LOGGER_STACK_PRIORITY, &xCreatedAppSDCardLoggerTask) != pdPASS) {
		CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
	}
}

