/*
 * flash_store.c
 *
 * Parameter sets in the QSPI flash. Spec: Documents_Tools/specs/Done/parameter_sets_qspi/parameter_sets_qspi.md
 *
 * Map (offsets from FLASH_STORE_QSPI_BASE; each entry is an A/B pair, ab_record.c):
 *   0x0000             system record: active set + board name
 *   0x2000 + k*0x2000  set k: a ds_parameters_t snapshot
 *
 * Boot loads the active set. At run time the store task saves the live
 * parameters into the selected set (PARAMS_SET), or loads the selected set,
 * which then becomes the active set. The store checks integrity only (CRC,
 * commit, layout); it does not judge parameter values.
 */

#include "flash_store.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "application_config.h"
#include "dsRegisters.h"
#include "datastream.h"
#include "adc_cal.h"
#include "mx25l.h"
#include "ab_record.h"

#ifdef FLASH_STORE_CUT_TEST
#include <stdio.h>
#include <stdlib.h>
#include "timers.h"
#include "FreeRTOS_CLI.h"
#endif

#define FS_KIND_SYSTEM      1u
#define FS_KIND_SET         2u
#define FS_SET_LAYOUT       ((PARAMETERS_LAYOUT_VERSION << 16) | (uint32_t)DS_PARAMETERS_T_SIZE)
#define FS_NAME_BYTES       16u
#define FS_PAIR_BYTES       (2u * MX25L_SECTOR_SIZE)

/* Payload of the system record. */
typedef struct
{
    uint32_t active_set;                /* set loaded at boot */
    char     board_name[FS_NAME_BYTES]; /* datastream board name; "" = keep the compiled default */
} fs_system_t;

_Static_assert(sizeof(fs_system_t) <= AB_MAX_PAYLOAD, "system record too big for a sector");
_Static_assert(DS_PARAMETERS_T_SIZE <= AB_MAX_PAYLOAD, "parameters too big for a sector");
_Static_assert(FS_PAIR_BYTES * (1u + FLASH_STORE_SET_COUNT) <= FLASH_STORE_QSPI_SIZE, "sets do not fit the QSPI region");

/* Result of reading one set. */
typedef enum
{
    SET_LOADED,             /* newest copy read; the other copy is fine */
    SET_RESTORED,           /* newest valid copy read, but the other copy is damaged */
    SET_EMPTY,              /* nothing of ours (never saved, or another layout) */
    SET_DAMAGED,            /* only damaged copies */
    SET_FLASH_ERROR         /* the QSPI read failed */
} set_load_t;

TaskHandle_t xCreatedFlashStoreTask;

static flash_store_status_t m_boot_status   = flash_store_status_DEFAULTS;
static uint32_t             m_boot_warnings = PARAMS_DEFAULTS_WARNING_BIT;
static uint32_t             m_active_set;           /* PARAMS_SET_ACTIVE */
static uint32_t             m_sets_valid;           /* PARAMS_SETS_VALID: bit k = set k valid */
static char                 m_name[FS_NAME_BYTES];  /* board name in the system record */
static bool                 m_have_name;
static ds_parameters_t      m_candidate;            /* set read from flash, or a save snapshot */

/* ------------------------------------------------------------------------ */

static ab_pair_t system_pair(void)
{
    const ab_pair_t p = { { FLASH_STORE_QSPI_BASE, FLASH_STORE_QSPI_BASE + MX25L_SECTOR_SIZE },
                          FS_KIND_SYSTEM, FLASH_STORE_SYSTEM_LAYOUT, 0u };
    return p;
}

static ab_pair_t set_pair(uint32_t k)
{
    const uint32_t a = FLASH_STORE_QSPI_BASE + FS_PAIR_BYTES * (1u + k);
    const ab_pair_t p = { { a, a + MX25L_SECTOR_SIZE }, FS_KIND_SET, FS_SET_LAYOUT, k };
    return p;
}

/* Read set k's newest valid copy into m_candidate. */
static set_load_t load_set(uint32_t k)
{
    const ab_pair_t pair = set_pair(k);
    ab_scan_t scan;

    if (ab_scan(&pair, &scan) != AB_OK)
    {
        return SET_FLASH_ERROR;
    }

    const bool damaged = (scan.state[0] == AB_COPY_TORN) || (scan.state[1] == AB_COPY_TORN);

    // No valid copy: tell "never saved" from "damaged".
    if (scan.newest == AB_NONE)
    {
        return damaged ? SET_DAMAGED : SET_EMPTY;
    }
    if (ab_read(&pair, &scan, scan.newest, &m_candidate, sizeof(m_candidate)) != AB_OK)
    {
        return SET_FLASH_ERROR;
    }
    // A damaged other copy means the last save of this set did not complete.
    return damaged ? SET_RESTORED : SET_LOADED;
}

/* MEMORY_RESET held for FLASH_STORE_FACTORY_RESET_MS. Timed on the cycle
 * counter, which runs before the scheduler. */
static bool factory_reset_held(void)
{
    const uint32_t cycles = (SystemCoreClock / 1000u) * FLASH_STORE_FACTORY_RESET_MS;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    // Released before the time is up: not a reset.
    while (get_pin(MEMORY_RESET_GPIO_Port, MEMORY_RESET_Pin) == GPIO_PIN_RESET)
    {
        if (DWT->CYCCNT >= cycles)
        {
            return true;
        }
    }
    return false;
}

/* Active set and board name from the system record. False on a flash error;
 * no record leaves set 0 and no name. */
static bool read_system(void)
{
    const ab_pair_t pair = system_pair();
    ab_scan_t   scan;
    fs_system_t sys;

    if (ab_scan(&pair, &scan) != AB_OK)
    {
        return false;
    }
    if (scan.newest == AB_NONE)
    {
        return true;
    }
    if (ab_read(&pair, &scan, scan.newest, &sys, sizeof(sys)) != AB_OK)
    {
        return false;
    }

    // Out of range after FLASH_STORE_SET_COUNT was lowered: set 0.
    m_active_set = (sys.active_set < FLASH_STORE_SET_COUNT) ? sys.active_set : 0u;

    memcpy(m_name, sys.board_name, FS_NAME_BYTES);
    m_name[FS_NAME_BYTES - 1u] = '\0';
    m_have_name = (m_name[0] != '\0');
    return true;
}

/* ------------------------------------------------------------------------ */

void flash_store_boot_load(ds_parameters_t *pars)
{
    m_active_set = 0u;
    m_sets_valid = 0u;
    m_have_name  = false;

    if (mx25l_status() != MX25L_OK)
    {
        m_boot_status   = flash_store_status_OFFLINE;
        m_boot_warnings = PARAMS_DEFAULTS_WARNING_BIT | PARAMS_STORE_FAULT_WARNING_BIT;
        return;
    }

    // A read error anywhere raises the fault warning, but does not stop the
    // other reads: the active set may still load.
    uint32_t fault = read_system() ? 0u : PARAMS_STORE_FAULT_WARNING_BIT;

    // PARAMS_SETS_VALID: every set scanned; one that fails to read stays clear.
    for (uint32_t k = 0u; k < FLASH_STORE_SET_COUNT; k++)
    {
        const ab_pair_t pair = set_pair(k);
        ab_scan_t scan;
        if (ab_scan(&pair, &scan) != AB_OK)
        {
            fault = PARAMS_STORE_FAULT_WARNING_BIT;
        }
        else if (scan.newest != AB_NONE)
        {
            m_sets_valid |= (1u << k);
        }
    }

    // Factory reset: defaults this boot; nothing is erased.
    if (factory_reset_held())
    {
        m_boot_status   = flash_store_status_DEFAULTS;
        m_boot_warnings = PARAMS_DEFAULTS_WARNING_BIT | fault;
        return;
    }

    switch (load_set(m_active_set))
    {
        case SET_LOADED:
            memcpy(pars, &m_candidate, sizeof(*pars));
            m_boot_status   = flash_store_status_LOADED;
            m_boot_warnings = fault;
            break;
        case SET_RESTORED:
            memcpy(pars, &m_candidate, sizeof(*pars));
            m_boot_status   = flash_store_status_RESTORED;
            m_boot_warnings = PARAMS_RESTORED_WARNING_BIT | fault;
            break;
        case SET_EMPTY:
            m_boot_status   = flash_store_status_DEFAULTS;
            m_boot_warnings = PARAMS_DEFAULTS_WARNING_BIT | fault;
            break;
        case SET_DAMAGED:
            m_boot_status   = flash_store_status_DEFAULTS;
            m_boot_warnings = PARAMS_DEFAULTS_WARNING_BIT | PARAMS_RESTORED_WARNING_BIT | fault;
            break;
        case SET_FLASH_ERROR:
        default:
            m_boot_status   = flash_store_status_FAILED;
            m_boot_warnings = PARAMS_DEFAULTS_WARNING_BIT | PARAMS_STORE_FAULT_WARNING_BIT;
            break;
    }
}

flash_store_status_t flash_store_boot_status(void)
{
    return m_boot_status;
}

uint32_t flash_store_boot_warnings(void)
{
    return m_boot_warnings;
}

uint32_t flash_store_active_set(void)
{
    return m_active_set;
}

uint32_t flash_store_sets_valid(void)
{
    return m_sets_valid;
}

const char *flash_store_board_name(void)
{
    return m_have_name ? m_name : NULL;
}

/* ------------------------------------------------------------------------ *
 * Run time. Requests arrive from the datastream task; the store task does the
 * flash work, one request at a time.
 * ------------------------------------------------------------------------ */

static volatile bool    m_busy;                     /* a request owns m_candidate */
static uint32_t         m_req_set;                  /* PARAMS_SET when the request was accepted */
static ds_parameters_t *m_load_target;              /* where a load writes (PARS) */
static char             m_save_name[FS_NAME_BYTES]; /* board name snapshot for a save */

static bool try_claim(void)
{
    bool claimed;
    taskENTER_CRITICAL();
    claimed = !m_busy;
    m_busy  = true;
    taskEXIT_CRITICAL();
    return claimed;
}

static void raise_warning(uint32_t bit)
{
    taskENTER_CRITICAL();
    REGS.byName.WARNINGS |= bit;
    taskEXIT_CRITICAL();
}

/* Publish a request's outcome, raise its warning, release the store. */
static void finish(flash_store_status_t status)
{
    if (status == flash_store_status_FAILED)
    {
        raise_warning(PARAMS_STORE_FAULT_WARNING_BIT);
    }
    else if (status == flash_store_status_RESTORED)
    {
        raise_warning(PARAMS_RESTORED_WARNING_BIT);
    }
    REGS.byName.PARAMS_STORE_STATUS = status;
    m_busy = false;
}

/* Refuse a request. While another one runs, its status is left showing. */
static bool refuse(flash_store_status_t status)
{
    if (!m_busy)
    {
        REGS.byName.PARAMS_STORE_STATUS = status;
    }
    return false;
}

static bool write_system(uint32_t active_set, const char *name)
{
    const ab_pair_t pair = system_pair();
    fs_system_t sys;

    memset(&sys, 0, sizeof(sys));
    sys.active_set = active_set;
    strncpy(sys.board_name, name, FS_NAME_BYTES - 1u);

    const ab_result_t r = ab_write(&pair, &sys, sizeof(sys));
    return (r == AB_OK) || (r == AB_UNCHANGED);
}

static const char *stored_name(void)
{
    return m_have_name ? m_name : "";
}

bool flash_store_select(uint32_t set)
{
    return set < FLASH_STORE_SET_COUNT;
}

bool flash_store_request_save(const ds_parameters_t *pars)
{
    if (mx25l_status() != MX25L_OK)
    {
        return refuse(flash_store_status_OFFLINE);
    }
    if (!try_claim())
    {
        return refuse(flash_store_status_REFUSED);
    }

    // Snapshot now; the parameters may change while the task writes. The copy
    // (~1-2 us) is atomic so no task saves half of another task's update.
    m_req_set = REGS.byName.PARAMS_SET;
    taskENTER_CRITICAL();
    memcpy(&m_candidate, pars, sizeof(m_candidate));
    taskEXIT_CRITICAL();
    strncpy(m_save_name, dsGetBoardName(), FS_NAME_BYTES - 1u);
    m_save_name[FS_NAME_BYTES - 1u] = '\0';

    REGS.byName.PARAMS_STORE_STATUS = flash_store_status_BUSY;
    (void)xTaskNotify(xCreatedFlashStoreTask, flash_store_message_SAVE, eSetValueWithOverwrite);
    return true;
}

bool flash_store_request_load(ds_parameters_t *pars)
{
    if (mx25l_status() != MX25L_OK)
    {
        return refuse(flash_store_status_OFFLINE);
    }

    // Only with the supply off or interlocked, and not during a calibration
    // (it owns the ADC parameters).
    if (((REGS.byName.MACHINE_STATE != machine_state_OFF) &&
         (REGS.byName.MACHINE_STATE != machine_state_INTERLOCK)) ||
        adc_cal_is_running() || !try_claim())
    {
        return refuse(flash_store_status_REFUSED);
    }

    m_req_set     = REGS.byName.PARAMS_SET;
    m_load_target = pars;

    REGS.byName.PARAMS_STORE_STATUS = flash_store_status_BUSY;
    (void)xTaskNotify(xCreatedFlashStoreTask, flash_store_message_LOAD, eSetValueWithOverwrite);
    return true;
}

/* Snapshot into set k, then the board name if it changed. */
static flash_store_status_t do_save(uint32_t k)
{
    const ab_pair_t   pair = set_pair(k);
    const ab_result_t r    = ab_write(&pair, &m_candidate, sizeof(m_candidate));

    if ((r != AB_OK) && (r != AB_UNCHANGED))
    {
        return flash_store_status_FAILED;
    }
    m_sets_valid |= (1u << k);
    REGS.byName.PARAMS_SETS_VALID = m_sets_valid;

    const bool name_changed = (strcmp(m_save_name, stored_name()) != 0);
    if (name_changed)
    {
        if (!write_system(m_active_set, m_save_name))
        {
            return flash_store_status_FAILED;
        }
        memcpy(m_name, m_save_name, FS_NAME_BYTES);
        m_have_name = (m_name[0] != '\0');
    }

    return ((r == AB_UNCHANGED) && !name_changed) ? flash_store_status_UNCHANGED : flash_store_status_SAVED;
}

/* Set k into the parameters; it becomes the active set. */
static flash_store_status_t do_load(uint32_t k)
{
    const set_load_t result = load_set(k);

    // Nothing usable: the parameters are left as they are.
    if ((result == SET_EMPTY) || (result == SET_DAMAGED))
    {
        return flash_store_status_REFUSED;
    }
    if (result == SET_FLASH_ERROR)
    {
        return flash_store_status_FAILED;
    }

    // Atomic (~1-2 us) so no task reads half of the old and half of the new set.
    taskENTER_CRITICAL();
    memcpy(m_load_target, &m_candidate, sizeof(m_candidate));
    taskEXIT_CRITICAL();

    // Make it the boot set. If this write fails, the parameters are live but
    // the next boot still loads the previous active set.
    if (k != m_active_set)
    {
        if (!write_system(k, stored_name()))
        {
            return flash_store_status_FAILED;
        }
        m_active_set = k;
        REGS.byName.PARAMS_SET_ACTIVE = k;
    }

    return (result == SET_RESTORED) ? flash_store_status_RESTORED : flash_store_status_LOADED;
}

#ifdef FLASH_STORE_CUT_TEST
/* T7 test build only: reset the MCU a set time after the next save or load
 * starts, to cut it at that point. The chip reset in mx25l_init() then stops
 * an erase or program that is still running, as a power cut would. */
static TimerHandle_t     m_cut_timer;       /* one-shot; its callback resets the MCU */
static volatile uint32_t m_cut_ms;          /* armed delay in ms; 0 = not armed */
static volatile uint32_t m_cut_last_ms;     /* duration of the last save or load, ms */

static void cut_reset(TimerHandle_t timer)
{
    (void)timer;
    NVIC_SystemReset();
}

/* Start the armed cut, if there is one. The timer task has a higher priority
 * than this task, so the reset comes on time while the flash work runs. */
static void cut_start(void)
{
    const uint32_t ms = m_cut_ms;

    if (ms == 0u)
    {
        return;
    }
    m_cut_ms = 0u;
    if (m_cut_timer == NULL)
    {
        m_cut_timer = xTimerCreate("cut", pdMS_TO_TICKS(ms), pdFALSE, NULL, cut_reset);
    }
    if (m_cut_timer != NULL)
    {
        (void)xTimerChangePeriod(m_cut_timer, pdMS_TO_TICKS(ms), 0);   // also starts it
    }
}

/* CLI "CUT:ARM ms" arms a cut (0 disarms); "CUT:ARM" alone only reports. */
static BaseType_t prvCutCommand(char *pcWriteBuffer, size_t xWriteBufferLen, const char *pcCommandString)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(pcCommandString, 1, &len);

    if (arg != NULL)
    {
        m_cut_ms = (uint32_t)strtoul(arg, NULL, 10);
    }
    snprintf(pcWriteBuffer, xWriteBufferLen, "cut armed %lu ms, last save/load %lu ms\r\n",
             (unsigned long)m_cut_ms, (unsigned long)m_cut_last_ms);
    return pdFALSE;
}

static const CLI_Command_Definition_t CutCommand =
{
    "CUT:ARM",
    "\r\nCUT:ARM [ms] :\r\n Test build: reset the MCU ms after the next save or load starts.\r\n",
    prvCutCommand,
    -1
};
#endif

static void prvFlashStoreTask(void *pvParameters)
{
    (void)pvParameters;

    /* this is to get around compiler complaining about improper type of variable
     * complain from xTaskNotifyWait */
    union {
        uint32_t                xReceived_message;
        flash_store_message_t   Received_message;
    } message;

    for (;;)
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        // Set latched at request time; refuse it if somehow out of range.
        const uint32_t k = m_req_set;
        if (!flash_store_select(k))
        {
            finish(flash_store_status_REFUSED);
            continue;
        }

#ifdef FLASH_STORE_CUT_TEST
        cut_start();
        const TickType_t cut_t0 = xTaskGetTickCount();
#endif
        switch (message.Received_message)
        {
            case flash_store_message_SAVE:
                finish(do_save(k));
                break;
            case flash_store_message_LOAD:
                finish(do_load(k));
                break;
            default:
                m_busy = false;
                break;
        }
#ifdef FLASH_STORE_CUT_TEST
        m_cut_last_ms = (uint32_t)(xTaskGetTickCount() - cut_t0);
#endif
    }
}

void task_app_flash_store_create(void)
{
#ifdef FLASH_STORE_CUT_TEST
    FreeRTOS_CLIRegisterCommand(&CutCommand);
#endif
    if (xTaskCreate(prvFlashStoreTask, FLASH_STORE_TASK_NAME, FLASH_STORE_TASK_STACK_SIZE, NULL,
                    FLASH_STORE_TASK_PRIORITY, &xCreatedFlashStoreTask) != pdPASS)
    {
        while (1)
        {
            ;
        }
    }
}
