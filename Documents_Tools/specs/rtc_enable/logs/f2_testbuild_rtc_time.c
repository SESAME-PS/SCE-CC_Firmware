/*
 * rtc_time.c
 *
 * Real-time clock of the CM4 (spec rtc_enable). See rtc_time.h.
 *
 * The LSE start is here, not in SystemClock_Config(): there a failed crystal
 * calls Error_Handler() and the board resets in a loop (open item OI1).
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

/* Mark in RTC_BKP0R: the time was set. A backup-domain reset clears it. */
#define RTC_TIME_VALID_MARK     0x52544331u     /* "RTC1" */
#define RTC_TIME_SECONDS_DAY    86400u

static SemaphoreHandle_t m_mutex;
static uint32_t m_lse_start_tick;
static bool m_lse_start_failed;     /* the LSE did not start at boot */
static bool m_rtc_ready;            /* MX_RTC_Init() done */
static uint32_t m_last_reg_time;    /* RTC_TIME of the last register update */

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

    /* With VBAT, the LSE can still run from the last power-on: keep it. The
     * drive is set only while the LSE is off. */
    if (0) /*F2TEST: LSE off for PC14:SAMPLE*/
    {
        SET_BIT(RCC->BDCR, RCC_BDCR_LSEBYP); /*F2TEST bypass*/
        SET_BIT(RCC->BDCR, RCC_BDCR_LSEON);
    }
}

void rtc_time_init(void)
{
    m_mutex = xSemaphoreCreateMutex();
    if (m_mutex == NULL)
    {
        CREATE_FAILED();
    }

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
    /*F2TEST*/ //HAL_RCCEx_EnableLSECSS();
    m_rtc_ready = true;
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

void rtc_time_update_registers(void)
{
    const uint32_t status = rtc_time_status();
    uint32_t s = 0u;
    uint16_t m = 0u;

    /* Timer task: do not wait. A busy RTC gives the update to the next tick. */
    if (((status & RTC_STATUS_VALID) != 0u) && rtc_lock(0))
    {
        rtc_read(&s, &m);
        rtc_unlock();
        m_last_reg_time = s;
    }
    else if ((status & RTC_STATUS_VALID) != 0u)
    {
        s = m_last_reg_time;
    }
    REGS.byName.RTC_TIME = s;
    REGS.byName.RTC_STATUS = status;
}


/*F2TEST begin: never committed. LSE:MEAS measures the LSE with TIM16
 * (TI1 = LSE, input capture of every 8th edge, counter at 1 MHz). */
static BaseType_t prvLseMeas(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0;
    const char *a = FreeRTOS_CLIGetParameter(cmd, 1, &len);
    const bool lsi = (a != NULL) && (strncmp(a, "LSI", 3) == 0);
    if (lsi) { __HAL_RCC_LSI_ENABLE(); while ((RCC->CSR & RCC_CSR_LSIRDY) == 0u) {} }
    __HAL_RCC_TIM16_CLK_ENABLE();
    TIM16->CR1 = 0; TIM16->CCER = 0;
    TIM16->PSC = (uint32_t)(HAL_RCC_GetPCLK2Freq() * 2u / 1000000u) - 1u;
    TIM16->ARR = 0xFFFF;
    TIM16->TISEL = lsi ? 1u : 2u;                   /* TI1 = LSI or LSE */
    TIM16->CCMR1 = TIM_CCMR1_CC1S_0 | (3u << TIM_CCMR1_IC1PSC_Pos); /* IC1 on TI1, every 8th edge */
    TIM16->CCER = TIM_CCER_CC1E;
    TIM16->EGR = TIM_EGR_UG;
    TIM16->SR = 0;
    TIM16->CR1 = TIM_CR1_CEN;
    uint32_t n = 0, sum = 0, mn = 0xFFFF, mx = 0, last = 0, tmo = 0;
    const uint32_t t0 = HAL_GetTick();
    while ((n < 401u) && ((HAL_GetTick() - t0) < 2000u))
    {
        if (TIM16->SR & TIM_SR_CC1IF)
        {
            const uint32_t c = TIM16->CCR1;
            if (n > 0u) { const uint32_t d = (c - last) & 0xFFFFu; sum += d; if (d < mn) mn = d; if (d > mx) mx = d; }
            last = c; n++;
        }
        tmo++;
    }
    TIM16->CR1 = 0;
    const uint32_t k = (n > 1u) ? (n - 1u) : 0u;
    snprintf(out, max, "LSE:MEAS captures %lu, mean 8-edge period %lu.%02lu us, min %lu, max %lu -> f = %lu Hz\r\n",
             (unsigned long)k, (unsigned long)(k ? sum / k : 0), (unsigned long)(k ? (sum * 100u / k) % 100u : 0),
             (unsigned long)mn, (unsigned long)mx, (unsigned long)(sum ? (uint64_t)k * 8000000ull / sum : 0));
    return pdFALSE;
}
static const CLI_Command_Definition_t LseMeasCommand = { "LSE:MEAS", "\r\nLSE:MEAS [LSI] : F2 test\r\n", prvLseMeas, -1 };

static BaseType_t prvLseEdges(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0;
    const char *a = FreeRTOS_CLIGetParameter(cmd, 1, &len);
    const uint32_t flt = (a != NULL) ? (uint32_t)strtoul(a, NULL, 0) & 0xFu : 0u;
    uint16_t c[64];
    __HAL_RCC_TIM16_CLK_ENABLE();
    TIM16->CR1 = 0; TIM16->CCER = 0;
    TIM16->PSC = (uint32_t)(HAL_RCC_GetPCLK2Freq() * 2u / 1000000u) - 1u;
    TIM16->ARR = 0xFFFF; TIM16->TISEL = 2u;
    TIM16->CCMR1 = TIM_CCMR1_CC1S_0 | (flt << TIM_CCMR1_IC1F_Pos); /* IC1 on TI1, every edge, filter */
    TIM16->CCER = TIM_CCER_CC1E | TIM_CCER_CC1P | TIM_CCER_CC1NP; /* both edges */
    TIM16->EGR = TIM_EGR_UG; TIM16->SR = 0; TIM16->CR1 = TIM_CR1_CEN;
    uint32_t n = 0, guard = 0;
    taskENTER_CRITICAL();
    while ((n < 64u) && (guard++ < 20000000u)) { if (TIM16->SR & TIM_SR_CC1IF) { c[n++] = (uint16_t)TIM16->CCR1; } }
    const uint32_t ovr = (TIM16->SR & TIM_SR_CC1OF) ? 1u : 0u;
    taskEXIT_CRITICAL();
    TIM16->CR1 = 0;
    int k = snprintf(out, max, "edges %lu ovr %lu us:", (unsigned long)n, (unsigned long)ovr);
    for (uint32_t i = 1; (i < n) && (k < (int)max - 8); i++) { k += snprintf(out + k, max - (size_t)k, " %u", (unsigned)((uint16_t)(c[i] - c[i-1]))); }
    snprintf(out + k, max - (size_t)k, "\r\n");
    return pdFALSE;
}
static const CLI_Command_Definition_t LseEdgesCommand = { "LSE:EDGES", "\r\nLSE:EDGES [IC1F] : F2 test\r\n", prvLseEdges, -1 };

/* PC14:SAMPLE: LSE off, PC14 as GPIO input (Schmitt trigger), edges timed with DWT */
static BaseType_t prvPc14Sample(char *out, size_t max, const char *cmd)
{
    (void)cmd;
    uint32_t t[129];
    GPIO_InitTypeDef g = {0};
    g.Pin = GPIO_PIN_14; g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOC, &g);
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; DWT->CYCCNT = 0; DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    uint32_t n = 0, guard = 0, last = GPIOC->IDR & GPIO_PIN_14;
    taskENTER_CRITICAL();
    while ((n < 129u) && (guard++ < 50000000u)) { const uint32_t v = GPIOC->IDR & GPIO_PIN_14; if (v != last) { t[n++] = DWT->CYCCNT; last = v; } }
    taskEXIT_CRITICAL();
    const uint32_t hz = SystemCoreClock;
    int k = snprintf(out, max, "PC14 edges %lu, MODER=0x%08lX PUPDR=0x%08lX core %lu Hz, half periods ns:", (unsigned long)n,
                     (unsigned long)GPIOC->MODER, (unsigned long)GPIOC->PUPDR, (unsigned long)hz);
    uint64_t sum = 0;
    for (uint32_t i = 1; i < n; i++) { const uint32_t d = t[i] - t[i-1]; sum += d;
        if ((i <= 24u) && (k < (int)max - 12)) { k += snprintf(out + k, max - (size_t)k, " %lu", (unsigned long)((uint64_t)d * 1000000000ull / hz)); } }
    if (n > 1u) { snprintf(out + k, max - (size_t)k, "\r\nmean full period %lu ns -> %lu mHz\r\n",
        (unsigned long)(sum * 2ull * 1000000000ull / hz / (n - 1u)), (unsigned long)((uint64_t)hz * 1000ull * (n - 1u) / (2ull * sum))); }
    return pdFALSE;
}
static const CLI_Command_Definition_t Pc14SampleCommand = { "PC14:SAMPLE", "\r\nPC14:SAMPLE : F2 test\r\n", prvPc14Sample, 0 };

/* VBAT:MEAS: ADC3 channel 17 (VBAT/4) and channel 19 (VREFINT), 16 bit, single conversions */
static uint32_t adc3_read(uint32_t ch)
{
    ADC3->PCSEL = (1u << ch);
    ADC3->SQR1 = (ch << ADC_SQR1_SQ1_Pos);              /* L = 0: one conversion */
    ADC3->ISR = ADC_ISR_EOC;
    ADC3->CR |= ADC_CR_ADSTART;
    uint32_t g = 0; while (((ADC3->ISR & ADC_ISR_EOC) == 0u) && (g++ < 200000u)) {}
    return ADC3->DR;
}
static BaseType_t prvVbatMeas(char *out, size_t max, const char *cmd)
{
    (void)cmd;
    __HAL_RCC_ADC3_CLK_ENABLE();
    const uint32_t d3 = RCC->D3CCIPR;
    MODIFY_REG(RCC->D3CCIPR, RCC_D3CCIPR_ADCSEL, RCC_D3CCIPR_ADCSEL_1);   /* per_ck */
    ADC3_COMMON->CCR = (0x8u << ADC_CCR_PRESC_Pos) | ADC_CCR_VBATEN | ADC_CCR_VREFEN; /* async /32 */
    ADC3->CR &= ~ADC_CR_DEEPPWD;
    ADC3->CR |= ADC_CR_ADVREGEN;
    vTaskDelay(pdMS_TO_TICKS(2));
    ADC3->SMPR2 = (7u << ADC_SMPR2_SMP17_Pos) | (7u << ADC_SMPR2_SMP19_Pos); /* 810.5 cycles */
    ADC3->ISR = ADC_ISR_ADRDY;
    ADC3->CR |= ADC_CR_ADEN;
    const uint32_t cr1 = ADC3->CR, isr1 = ADC3->ISR;
    uint32_t g = 0; while (((ADC3->ISR & ADC_ISR_ADRDY) == 0u) && (g++ < 200000u)) {}
    const uint32_t cr2 = ADC3->CR, isr2 = ADC3->ISR, ccr = ADC3_COMMON->CCR, ahb4 = RCC->AHB4ENR | RCC_C2->AHB4ENR, d3n = RCC->D3CCIPR;
    vTaskDelay(pdMS_TO_TICKS(5));
    if ((isr2 & ADC_ISR_ADRDY) == 0u) {
        ADC3->CR |= ADC_CR_ADDIS; ADC3_COMMON->CCR = 0; RCC->D3CCIPR = d3;
        snprintf(out, max, "VBAT:MEAS no ADRDY: CR 0x%08lX ISR 0x%08lX -> CR 0x%08lX ISR 0x%08lX CCR 0x%08lX AHB4ENR 0x%08lX D3CCIPR 0x%08lX\r\n",
            (unsigned long)cr1, (unsigned long)isr1, (unsigned long)cr2, (unsigned long)isr2, (unsigned long)ccr, (unsigned long)ahb4, (unsigned long)d3n);
        return pdFALSE; }
    uint32_t vb = 0, vr = 0;
    for (int i = 0; i < 16; i++) { vb += adc3_read(17); vr += adc3_read(19); }
    vb /= 16u; vr /= 16u;
    ADC3->CR |= ADC_CR_ADDIS; ADC3_COMMON->CCR = 0; RCC->D3CCIPR = d3;
    const uint32_t cal = *(volatile uint16_t *)0x1FF1E860u;     /* VREFINT_CAL, 3.3 V, 16 bit */
    const uint32_t vdda_mv = (vr != 0u) ? (3300u * cal / vr) : 0u;
    const uint32_t vbat_mv = (uint32_t)((uint64_t)vb * 4u * vdda_mv / 65535u);
    snprintf(out, max, "VBAT:MEAS raw vbat/4 %lu, vrefint %lu (cal %lu), CKPERSEL %lu -> VDDA %lu mV, VBAT %lu mV\r\n",
             (unsigned long)vb, (unsigned long)vr, (unsigned long)cal, (unsigned long)((RCC->D1CCIPR >> 28) & 3u),
             (unsigned long)vdda_mv, (unsigned long)vbat_mv);
    return pdFALSE;
}
static const CLI_Command_Definition_t VbatMeasCommand = { "VBAT:MEAS", "\r\nVBAT:MEAS : F2 test\r\n", prvVbatMeas, 0 };
void rtc_time_f2test_cli(void) { FreeRTOS_CLIRegisterCommand(&LseMeasCommand); FreeRTOS_CLIRegisterCommand(&LseEdgesCommand); FreeRTOS_CLIRegisterCommand(&Pc14SampleCommand); FreeRTOS_CLIRegisterCommand(&VbatMeasCommand); }
/*F2TEST end*/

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
                    "status=0x%lX:%s%s%s%s\r\n",
                    (unsigned long)y, (unsigned long)mo, (unsigned long)d,
                    (unsigned long)(sod / 3600u), (unsigned long)((sod / 60u) % 60u),
                    (unsigned long)(sod % 60u), (unsigned)ms, (unsigned long)s,
                    valid ? "(valid)" : "(NOT SET)", (unsigned long)status,
                    ((status & RTC_STATUS_RUNNING) != 0u) ? " running" : " stopped",
                    ((status & RTC_STATUS_LSE) != 0u) ? " LSE" : " no-LSE",
                    ((status & RTC_STATUS_VALID) != 0u) ? " valid" : " not-set",
                    ((status & RTC_STATUS_LSE_FAILURE) != 0u) ? " LSE-FAILURE" : "");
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
    rtc_time_f2test_cli();
    FreeRTOS_CLIRegisterCommand(&RtcGetCommand);
    FreeRTOS_CLIRegisterCommand(&RtcSetCommand);
}
