/*
 * rtc_time.c
 *
 * Real-time clock of the CM4 (spec rtc_enable). See rtc_time.h.
 *
 * The LSE start is here, not in SystemClock_Config(): there a failed LSE
 * calls Error_Handler() and the board resets in a loop (open item OI1).
 * The LSE is an external 32.768 kHz oscillator in bypass mode (finding F2).
 * CubeMX makes MX_RTC_Init() (rtc.c) with "do not generate call": this file
 * calls it only when the LSE runs.
 */

#include "rtc_time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "main.h"
#include "rtc.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "FreeRTOS_CLI.h"
#include "datastream.h"
#include "dsRegisters.h"
#include "crash_record.h"
#include "shared_data.h"
#include "adc_store.h"

/* Mark in RTC_BKP0R: the time was set. A backup-domain reset clears it. */
#define RTC_TIME_VALID_MARK     0x52544331u     /* "RTC1" */
#define RTC_TIME_SECONDS_DAY    86400u

static SemaphoreHandle_t m_mutex;
static uint32_t m_lse_start_tick;
static bool m_lse_start_failed;     /* the LSE did not start at boot */
static bool m_rtc_ready;            /* MX_RTC_Init() done */
static bool m_backup_reset;         /* rtc_time_start() reset the backup domain (wrong LSE set-up) */
static uint32_t m_last_reg_time;    /* RTC_TIME of the last register update */
static uint32_t m_anchor_time;      /* ADC_ANCHOR_TIME of the last anchor update */
static uint32_t m_anchor_count;     /* live_count at the last anchor update */

/* ------------------------------------------------------------------------ *
 * Calendar conversion (proleptic Gregorian, UTC; H. Hinnant's algorithms)
 * ------------------------------------------------------------------------ */

/* Days since 1970-01-01 for a date */
static uint32_t days_from_civil(uint32_t y, uint32_t m, uint32_t d)
{
    y -= (m <= 2u) ? 1u : 0u;
    const uint32_t era = y / 400u;
    const uint32_t yoe = y - era * 400u;
    const uint32_t doy = (153u * ((m > 2u) ? (m - 3u) : (m + 9u)) + 2u) / 5u + d - 1u;
    const uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097u + doe - 719468u;
}

/* Date for days since 1970-01-01 */
static void civil_from_days(uint32_t days, uint32_t *y, uint32_t *m, uint32_t *d)
{
    const uint32_t z = days + 719468u;
    const uint32_t era = z / 146097u;
    const uint32_t doe = z - era * 146097u;
    const uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const uint32_t mp = (5u * doy + 2u) / 153u;
    *d = doy - (153u * mp + 2u) / 5u + 1u;
    *m = (mp < 10u) ? (mp + 3u) : (mp - 9u);
    *y = yoe + era * 400u + ((*m <= 2u) ? 1u : 0u);
}

/* ------------------------------------------------------------------------ *
 * Access lock: a mutex after the scheduler start, nothing before it
 * ------------------------------------------------------------------------ */

static bool rtc_lock(TickType_t wait)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
    {
        return true;
    }
    return (xSemaphoreTake(m_mutex, wait) == pdTRUE);
}

static void rtc_unlock(void)
{
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
    {
        (void)xSemaphoreGive(m_mutex);
    }
}

/* ------------------------------------------------------------------------ *
 * Boot
 * ------------------------------------------------------------------------ */

void rtc_time_start(void)
{
    HAL_PWR_EnableBkUpAccess();
    m_lse_start_tick = HAL_GetTick();

    /* The board has a 32.768 kHz oscillator (SiT1532, not a crystal) on
     * PC14: the LSE runs in bypass mode. A backup domain that another
     * firmware set up in another way (crystal mode, another RTC clock) or
     * with an LSE failure seen by the clock security system (LSECSSD) cannot
     * become correct without a backup-domain reset: these bits change only
     * after it. Its time is not valid in these cases, so nothing is lost. */
    const uint32_t bdcr = RCC->BDCR;
    const uint32_t rtcsel = bdcr & RCC_BDCR_RTCSEL;
    if ((((bdcr & RCC_BDCR_LSEON) != 0u) && ((bdcr & RCC_BDCR_LSEBYP) == 0u)) ||
        ((bdcr & RCC_BDCR_LSECSSD) != 0u) ||
        ((rtcsel != 0u) && (rtcsel != (RCC_RTCCLKSOURCE_LSE & RCC_BDCR_RTCSEL))))
    {
        __HAL_RCC_BACKUPRESET_FORCE();
        __HAL_RCC_BACKUPRESET_RELEASE();
        m_backup_reset = true;
    }

    /* With VBAT, the LSE can still run from the last power-on: keep it.
     * LSEBYP can change only while the LSE is off. */
    if ((RCC->BDCR & RCC_BDCR_LSEON) == 0u)
    {
        SET_BIT(RCC->BDCR, RCC_BDCR_LSEBYP);
        SET_BIT(RCC->BDCR, RCC_BDCR_LSEON);
    }
}

void rtc_time_init(void)
{
    /* Wait for the LSE: the rest of LSE_STARTUP_TIMEOUT after rtc_time_start().
     * The HAL tick stops here: FreeRTOS masks the interrupts until the
     * scheduler starts (finding F3). HAL_GetTick() still gives the time until
     * the mask; the DWT cycle counter measures the rest. */
    const uint32_t elapsed_ms = HAL_GetTick() - m_lse_start_tick;
    const uint32_t rest_ms = (elapsed_ms < LSE_STARTUP_TIMEOUT) ? (LSE_STARTUP_TIMEOUT - elapsed_ms) : 0u;
    const uint32_t rest_cycles = rest_ms * (SystemCoreClock / 1000u);   /* 5000 ms at 240 MHz: below 2^32 */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    const uint32_t c0 = DWT->CYCCNT;
    while (((RCC->BDCR & RCC_BDCR_LSERDY) == 0u) && ((DWT->CYCCNT - c0) < rest_cycles))
    {
    }
    if ((RCC->BDCR & RCC_BDCR_LSERDY) == 0u)
    {
        /* No RTC in this run. The board continues (OI1). */
        m_lse_start_failed = true;
        return;
    }

    /* RTCSEL can be written once after a backup-domain reset. Write it here
     * when it is 0: the HAL (HAL_RTC_MspInit) would reset the backup domain
     * first, and the LSE would have to start again. */
    if ((RCC->BDCR & RCC_BDCR_RTCSEL) == 0u)
    {
        __HAL_RCC_RTC_CONFIG(RCC_RTCCLKSOURCE_LSE);
    }

    /* HAL_RTC_Init() does not touch a calendar that is already initialized
     * (INITS): a reset keeps the time. */
    MX_RTC_Init();
    HAL_RCCEx_EnableLSECSS();
    m_rtc_ready = true;

    /* The events of the boot (event_history.c) get this time. */
    SHARED.rtc_unix_s = rtc_time_now_s();
}

/* ------------------------------------------------------------------------ *
 * Status, read, set
 * ------------------------------------------------------------------------ */

uint32_t rtc_time_status(void)
{
    const uint32_t bdcr = RCC->BDCR;
    uint32_t status = 0u;

    if ((bdcr & RCC_BDCR_RTCSEL) == (RCC_RTCCLKSOURCE_LSE & RCC_BDCR_RTCSEL))
    {
        status |= RTC_STATUS_LSE;
    }
    if (m_lse_start_failed || ((bdcr & RCC_BDCR_LSECSSD) != 0u))
    {
        status |= RTC_STATUS_LSE_FAILURE;
    }
    /* Running: set up in this run, RTC clock on, LSE ready and not failed */
    if (m_rtc_ready && ((bdcr & RCC_BDCR_RTCEN) != 0u) && ((bdcr & RCC_BDCR_LSERDY) != 0u) &&
        ((status & RTC_STATUS_LSE_FAILURE) == 0u))
    {
        status |= RTC_STATUS_RUNNING;
        /* Valid: the calendar is initialized and the mark of a set is there */
        if (((RTC->ISR & RTC_ISR_INITS) != 0u) &&
            (HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR0) == RTC_TIME_VALID_MARK))
        {
            status |= RTC_STATUS_VALID;
        }
    }
    return status;
}

/* Read the calendar. The caller holds the lock. */
static void rtc_read(uint32_t *unix_s, uint16_t *ms)
{
    RTC_TimeTypeDef t = {0};
    RTC_DateTypeDef d = {0};

    /* GetDate after GetTime: the HAL reads TR first, and DR unlocks the shadow registers */
    (void)HAL_RTC_GetTime(&hrtc, &t, RTC_FORMAT_BIN);
    (void)HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN);

    const uint32_t days = days_from_civil(2000u + d.Year, d.Month, d.Date);
    *unix_s = days * RTC_TIME_SECONDS_DAY + t.Hours * 3600u + t.Minutes * 60u + t.Seconds;
    /* SubSeconds counts down from SecondFraction (PREDIV_S) */
    *ms = (uint16_t)(((t.SecondFraction - t.SubSeconds) * 1000u) / (t.SecondFraction + 1u));
}

bool rtc_time_get(uint32_t *unix_s, uint16_t *ms)
{
    uint32_t s = 0u;
    uint16_t m = 0u;
    bool valid = false;

    const uint32_t status = rtc_time_status();
    if (((status & RTC_STATUS_RUNNING) != 0u) && rtc_lock(portMAX_DELAY))
    {
        rtc_read(&s, &m);
        rtc_unlock();
        valid = ((status & RTC_STATUS_VALID) != 0u);
    }
    if (unix_s != NULL)
    {
        *unix_s = s;
    }
    if (ms != NULL)
    {
        *ms = m;
    }
    return valid;
}

bool rtc_time_set(uint32_t unix_s)
{
    if (((rtc_time_status() & RTC_STATUS_RUNNING) == 0u) ||
        (unix_s < RTC_TIME_UNIX_MIN) || (unix_s > RTC_TIME_UNIX_MAX))
    {
        return false;
    }

    const uint32_t days = unix_s / RTC_TIME_SECONDS_DAY;
    const uint32_t sod = unix_s % RTC_TIME_SECONDS_DAY;
    uint32_t y, m, d;
    civil_from_days(days, &y, &m, &d);

    RTC_TimeTypeDef t = {0};
    RTC_DateTypeDef date = {0};
    t.Hours = (uint8_t)(sod / 3600u);
    t.Minutes = (uint8_t)((sod / 60u) % 60u);
    t.Seconds = (uint8_t)(sod % 60u);
    t.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
    t.StoreOperation = RTC_STOREOPERATION_RESET;
    /* 1970-01-01 was a Thursday; the RTC counts Monday = 1 ... Sunday = 7 */
    date.WeekDay = (uint8_t)(((days + 3u) % 7u) + 1u);
    date.Month = (uint8_t)m;
    date.Date = (uint8_t)d;
    date.Year = (uint8_t)(y - 2000u);

    bool ok = false;
    if (rtc_lock(portMAX_DELAY))
    {
        ok = (HAL_RTC_SetTime(&hrtc, &t, RTC_FORMAT_BIN) == HAL_OK) &&
             (HAL_RTC_SetDate(&hrtc, &date, RTC_FORMAT_BIN) == HAL_OK);
        if (ok)
        {
            HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR0, RTC_TIME_VALID_MARK);
        }
        rtc_unlock();
    }
    return ok;
}


uint32_t rtc_time_now_s(void)
{
    uint32_t s = 0u;
    return rtc_time_get(&s, NULL) ? s : 0u;
}

void rtc_time_split(uint32_t unix_s, rtc_time_parts_t *p)
{
    uint32_t y, mo, d;
    civil_from_days(unix_s / RTC_TIME_SECONDS_DAY, &y, &mo, &d);
    const uint32_t sod = unix_s % RTC_TIME_SECONDS_DAY;
    p->year   = (uint16_t)y;
    p->month  = (uint8_t)mo;
    p->day    = (uint8_t)d;
    p->hour   = (uint8_t)(sod / 3600u);
    p->minute = (uint8_t)((sod / 60u) % 60u);
    p->second = (uint8_t)(sod % 60u);
}

int rtc_time_format_iso(char *out, size_t max, uint32_t unix_s)
{
    rtc_time_parts_t p;

    if (unix_s == 0u)
    {
        return snprintf(out, max, "time not known");
    }
    rtc_time_split(unix_s, &p);
    return snprintf(out, max, "%04u-%02u-%02uT%02u:%02u:%02uZ", (unsigned)p.year, (unsigned)p.month,
                    (unsigned)p.day, (unsigned)p.hour, (unsigned)p.minute, (unsigned)p.second);
}

int rtc_time_stamp(char *out, size_t max)
{
    uint32_t s;
    uint16_t ms;

    if (rtc_time_get(&s, &ms))
    {
        rtc_time_parts_t p;
        rtc_time_split(s, &p);
        return snprintf(out, max, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ ", (unsigned)p.year, (unsigned)p.month,
                        (unsigned)p.day, (unsigned)p.hour, (unsigned)p.minute, (unsigned)p.second, (unsigned)ms);
    }
    /* Not set (TS7): the uptime, which can never be read as a date */
    const uint32_t up = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    return snprintf(out, max, "+%lu.%03lus ", (unsigned long)(up / 1000u), (unsigned long)(up % 1000u));
}

/* ADC time anchor (decision TS2 a): at the first update in a new RTC second,
 * the sample number at the start of that second. live_count is read just
 * after the RTC: the difference is a few microseconds. The ms value has a
 * step of 3.9 ms (PREDIV_S 255).
 * Integers only: this runs in the timer task, and one FPU instruction would
 * make the task save the FPU registers at each switch (34 more stack words,
 * finding F2). The rate is the count of readings since the anchor of the last
 * second; its error (the update times differ by up to about 10 ms, 1 %) gives
 * less than 0.1 ms, because ms is small at the first update of a second. */
static void update_adc_anchor(bool valid, uint32_t s, uint16_t ms)
{
    if (!valid || (ADC_STORE.ctrl.state == adc_store_state_STOPPED))
    {
        m_anchor_time = 0u;
        REGS.byName.ADC_ANCHOR_TIME   = 0u;
        REGS.byName.ADC_ANCHOR_SAMPLE = 0u;
        return;
    }
    if (s == m_anchor_time)
    {
        return;     /* the anchor of this second is already set */
    }
    const uint32_t count = ADC_STORE.ctrl.live_count;
    const uint32_t delta = count - m_anchor_count;      /* readings in the last second */
    const bool last_second = (m_anchor_time != 0u) && (s == (m_anchor_time + 1u));
    m_anchor_time  = s;
    m_anchor_count = count;
    /* No rate yet (the first second, or a second was skipped), or no new
     * reading (the ADC does not convert, for example without the ANA board):
     * no anchor (R2), never a false one */
    if (!last_second || (delta == 0u))
    {
        REGS.byName.ADC_ANCHOR_TIME   = 0u;
        REGS.byName.ADC_ANCHOR_SAMPLE = 0u;
        return;
    }
    const uint32_t since = ((uint32_t)ms * delta + 500u) / 1000u;
    /* Sample first: a reader that sees the new time also sees its sample
     * (both in one register read; see the datasheet for a read at the change). */
    REGS.byName.ADC_ANCHOR_SAMPLE = count - since;
    REGS.byName.ADC_ANCHOR_TIME   = s;
}

void rtc_time_update_registers(void)
{
    const uint32_t status = rtc_time_status();
    const bool valid = ((status & RTC_STATUS_VALID) != 0u);
    uint32_t s = 0u;
    uint16_t m = 0u;
    bool fresh = false;

    /* Timer task: do not wait. A busy RTC gives the update to the next tick. */
    if (valid && rtc_lock(0))
    {
        rtc_read(&s, &m);
        rtc_unlock();
        m_last_reg_time = s;
        fresh = true;
    }
    else if (valid)
    {
        s = m_last_reg_time;
    }
    REGS.byName.RTC_TIME = s;
    REGS.byName.RTC_STATUS = status;
    /* The time for the fatal path of both cores (crash records): 0 = not valid */
    SHARED.rtc_unix_s = s;
    /* The anchor needs the ms of this read: skip it when the RTC was busy */
    if (fresh || !valid)
    {
        update_adc_anchor(valid, s, m);
    }
}

/* ------------------------------------------------------------------------ *
 * Console: RTC:GET, RTC:SET <unix s>
 * ------------------------------------------------------------------------ */

static int rtc_format(char *out, size_t max)
{
    uint32_t s;
    uint16_t ms;
    const bool valid = rtc_time_get(&s, &ms);
    const uint32_t status = rtc_time_status();
    uint32_t y, mo, d;
    civil_from_days(s / RTC_TIME_SECONDS_DAY, &y, &mo, &d);
    const uint32_t sod = s % RTC_TIME_SECONDS_DAY;

    return snprintf(out, max,
                    "%04lu-%02lu-%02luT%02lu:%02lu:%02lu.%03uZ unix=%lu %s\r\n"
                    "status=0x%lX:%s%s%s%s%s\r\n",
                    (unsigned long)y, (unsigned long)mo, (unsigned long)d,
                    (unsigned long)(sod / 3600u), (unsigned long)((sod / 60u) % 60u),
                    (unsigned long)(sod % 60u), (unsigned)ms, (unsigned long)s,
                    valid ? "(valid)" : "(NOT SET)", (unsigned long)status,
                    ((status & RTC_STATUS_RUNNING) != 0u) ? " running" : " stopped",
                    ((status & RTC_STATUS_LSE) != 0u) ? " LSE" : " no-LSE",
                    ((status & RTC_STATUS_VALID) != 0u) ? " valid" : " not-set",
                    ((status & RTC_STATUS_LSE_FAILURE) != 0u) ? " LSE-FAILURE" : "",
                    m_backup_reset ? " (backup domain reset at boot: other LSE set-up)" : "");
}

static BaseType_t prvRtcGetCommand(char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString)
{
    (void)pcCommandString;
    (void)rtc_format(pcWriteBuffer, xWriteBufferLen);
    return pdFALSE;
}

static BaseType_t prvRtcSetCommand(char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(pcCommandString, 1, &len);
    char *end = NULL;
    const unsigned long value = (arg != NULL) ? strtoul(arg, &end, 10) : 0ul;

    /* A set needs the control interface, as a register write does */
    if (!dsCheckTaskWritePermission())
    {
        strcpy(pcWriteBuffer, CONTROL_INTERFACE_ERROR.string);
    }
    else if ((arg == NULL) || (end != (arg + len)) || !rtc_time_set((uint32_t)value))
    {
        snprintf(pcWriteBuffer, xWriteBufferLen, "%s (UNIX seconds %lu..%lu, RTC running)\r\n",
                 "ERROR", (unsigned long)RTC_TIME_UNIX_MIN, (unsigned long)RTC_TIME_UNIX_MAX);
    }
    else
    {
        (void)rtc_format(pcWriteBuffer, xWriteBufferLen);
    }
    return pdFALSE;
}

static const CLI_Command_Definition_t RtcGetCommand =
{
    "RTC:GET",
    "\r\nRTC:GET :\r\n RTC time (UTC, ISO and UNIX seconds) and RTC_STATUS.\r\n",
    prvRtcGetCommand,
    0
};

static const CLI_Command_Definition_t RtcSetCommand =
{
    "RTC:SET",
    "\r\nRTC:SET <unix s> :\r\n Set the RTC time (UTC, UNIX seconds). The interface in control only.\r\n",
    prvRtcSetCommand,
    1
};

void rtc_time_register_cli(void)
{
    /* The lock is created here, not in rtc_time_init(): a FreeRTOS call masks
     * the interrupts until the scheduler starts (F3), and rtc_time_init() runs
     * before other boot code that needs the HAL tick. Until the scheduler
     * starts, rtc_lock() needs no mutex. */
    m_mutex = xSemaphoreCreateMutex();
    if (m_mutex == NULL)
    {
        CREATE_FAILED();
    }

    FreeRTOS_CLIRegisterCommand(&RtcGetCommand);
    FreeRTOS_CLIRegisterCommand(&RtcSetCommand);
}
