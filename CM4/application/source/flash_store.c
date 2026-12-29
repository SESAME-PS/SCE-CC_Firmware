/*
 * flash_store.c
 *
 * Parameter sets in the QSPI flash. Spec: Documents_Tools/specs/Done/parameter_sets_qspi/parameter_sets_qspi.md
 *
 * Map (offsets from FLASH_STORE_QSPI_BASE; each entry is an A/B pair, ab_record.c):
 *   0x0000             system record: active set + board name
 *   0x2000 + k*0x2000  set k: a ds_parameters_t snapshot, with the set name in
 *                      the tag of the record (spec parameter_set_names)
 *
 * Boot loads the active set. At run time the store task saves the live
 * parameters into the selected set (PARAMS_SET), or loads the selected set,
 * which then becomes the active set. The store checks integrity only (CRC,
 * commit, layout); it does not judge parameter values.
 *
 * The store task also does the QSPI work of the firmware update (slot NEW and
 * the update record, fw_image.h), so that only this task drives the chip.
 * Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md
 */

#include "flash_store.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#include "main.h"
#include "application_config.h"
#include "dsRegisters.h"
#include "registers.h"
#include "datastream.h"
#include "adc_cal.h"
#include "mx25l.h"
#include "ab_record.h"
#include "fw_image.h"
#include "crash_log.h"
#include "crash_record.h"
#include "machine.h"

#ifdef FLASH_STORE_CUT_TEST
#include <stdio.h>
#include <stdlib.h>
#include "timers.h"
#include "FreeRTOS_CLI.h"
#endif

#ifdef FW_STAGE_TEST
#include <stdio.h>
#include <stdlib.h>
#include "FreeRTOS_CLI.h"
#endif

#define FS_KIND_SYSTEM      1u
#define FS_KIND_SET         2u
#define FS_KIND_FW          3u      /* firmware update record (fw_record_t) */
#define FS_SET_LAYOUT       ((PARAMETERS_LAYOUT_VERSION << 16) | (uint32_t)DS_PARAMETERS_T_SIZE)
#define FS_NAME_BYTES       16u
#define FS_PAIR_BYTES       (2u * MX25L_SECTOR_SIZE)

/* Payload of the system record. */
typedef struct
{
    uint32_t active_set;                /* set loaded at boot */
    char     board_name[FS_NAME_BYTES]; /* datastream board name; "" = keep the compiled default */
} fs_system_t;

_Static_assert(FLASH_STORE_NAME_BYTES == AB_TAG_BYTES, "the set name is the record tag");
_Static_assert(DS_PARAMETERS_T_SIZE <= 0xFFFFu, "the layout word holds the size in 16 bits");
_Static_assert(sizeof(fs_system_t) <= AB_MAX_PAYLOAD, "system record too big for a sector");
_Static_assert(DS_PARAMETERS_T_SIZE <= AB_MAX_PAYLOAD, "parameters too big for a sector");
_Static_assert(sizeof(fw_record_t) <= AB_MAX_PAYLOAD, "update record too big for a sector");
_Static_assert((FW_QSPI_SLOT_NEW + FW_QSPI_SLOT_SIZE <= FW_QSPI_RECORD_A) && (FW_QSPI_RECORD_B + MX25L_SECTOR_SIZE <= FLASH_STORE_QSPI_BASE), "update area overlaps");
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
static ds_parameters_t      m_defaults;             /* boot defaults: the values that a shorter (earlier) set does not hold */
static char                 m_set_name[FLASH_STORE_SET_COUNT][FLASH_STORE_NAME_BYTES];  /* names of the stored sets, "" = no name */
static uint32_t             m_candidate_time;       /* write time of the copy in m_candidate, 0 = not known */
static uint32_t             m_active_time;          /* PARAMS_SAVE_TIME: write time of the active set */
static uint32_t             m_fw_record_time;       /* FW_UPDATE_TIME: write time of the update record */

/* ------------------------------------------------------------------------ */

static ab_pair_t system_pair(void)
{
    const ab_pair_t p = { { FLASH_STORE_QSPI_BASE, FLASH_STORE_QSPI_BASE + MX25L_SECTOR_SIZE },
                          FS_KIND_SYSTEM, FLASH_STORE_SYSTEM_LAYOUT, 0u, false };
    return p;
}

static ab_pair_t set_pair(uint32_t k)
{
    const uint32_t a = FLASH_STORE_QSPI_BASE + FS_PAIR_BYTES * (1u + k);
    const ab_pair_t p = { { a, a + MX25L_SECTOR_SIZE }, FS_KIND_SET, FS_SET_LAYOUT, k, true };
    return p;
}

/* Name of set k from the newest valid copy into m_set_name. On a flash error
 * the known name stays. */
static void read_set_name(uint32_t k, const ab_pair_t *pair, const ab_scan_t *scan)
{
    char name[FLASH_STORE_NAME_BYTES] = "";

    if ((scan->newest != AB_NONE) && (ab_read_tag(pair, scan, scan->newest, name) != AB_OK))
    {
        return;
    }
    // Boot: no other task reads the names. A critical section before the
    // scheduler starts would leave the interrupts masked.
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
    {
        memcpy(m_set_name[k], name, sizeof(name));
        return;
    }
    // Atomic, because the consoles read the names.
    taskENTER_CRITICAL();
    memcpy(m_set_name[k], name, sizeof(name));
    taskEXIT_CRITICAL();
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
    // A set of earlier firmware can hold fewer parameters: the rest are defaults.
    memcpy(&m_candidate, &m_defaults, sizeof(m_candidate));
    if (ab_read(&pair, &scan, scan.newest, &m_candidate, sizeof(m_candidate)) != AB_OK)
    {
        return SET_FLASH_ERROR;
    }
    m_candidate_time = scan.write_time[scan.newest];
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
    memcpy(&m_defaults, pars, sizeof(m_defaults));

    if (mx25l_status() != MX25L_OK)
    {
        m_boot_status   = flash_store_status_OFFLINE;
        m_boot_warnings = PARAMS_DEFAULTS_WARNING_BIT | PARAMS_STORE_FAULT_WARNING_BIT;
        return;
    }

    // A read error anywhere raises the fault warning, but does not stop the
    // other reads: the active set may still load.
    uint32_t fault = read_system() ? 0u : PARAMS_STORE_FAULT_WARNING_BIT;

    // PARAMS_SETS_VALID and the names: every set scanned; one that fails to
    // read stays clear.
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
            read_set_name(k, &pair, &scan);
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
            m_active_time   = m_candidate_time;
            m_boot_status   = flash_store_status_LOADED;
            m_boot_warnings = fault;
            break;
        case SET_RESTORED:
            memcpy(pars, &m_candidate, sizeof(*pars));
            m_active_time   = m_candidate_time;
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

bool flash_store_boot_on_defaults(void)
{
    return (m_boot_warnings & PARAMS_DEFAULTS_WARNING_BIT) != 0u;
}

uint32_t flash_store_active_set(void)
{
    return m_active_set;
}

uint32_t flash_store_sets_valid(void)
{
    return m_sets_valid;
}

uint32_t flash_store_active_save_time(void)
{
    return m_active_time;
}

uint32_t flash_store_fw_record_time(void)
{
    return m_fw_record_time;
}

/* Write time of the newest valid copy of a pair, 0 = not known or no copy. */
static uint32_t pair_write_time(const ab_pair_t *pair)
{
    ab_scan_t scan;
    if ((ab_scan(pair, &scan) != AB_OK) || (scan.newest == AB_NONE))
    {
        return 0u;
    }
    return scan.write_time[scan.newest];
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
static volatile int32_t m_param_req = -1;           /* pending flash_store_message_SAVE/LOAD, -1 = none */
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

/* Publish a request's outcome, raise its warning, release the store. */
static void finish(flash_store_status_t status)
{
    if (status == flash_store_status_FAILED)
    {
        setAlarm(event_WARNING, PARAMS_STORE_FAULT_WARNING_BIT);
    }
    else if (status == flash_store_status_RESTORED)
    {
        setAlarm(event_WARNING, PARAMS_RESTORED_WARNING_BIT);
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
    m_param_req = (int32_t)flash_store_message_SAVE;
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
    if (!machine_allows_config() ||
        adc_cal_is_running() || !try_claim())
    {
        return refuse(flash_store_status_REFUSED);
    }

    m_req_set     = REGS.byName.PARAMS_SET;
    m_load_target = pars;

    REGS.byName.PARAMS_STORE_STATUS = flash_store_status_BUSY;
    m_param_req = (int32_t)flash_store_message_LOAD;
    (void)xTaskNotify(xCreatedFlashStoreTask, flash_store_message_LOAD, eSetValueWithOverwrite);
    return true;
}

/* Read the name of set k again from the flash. */
static void refresh_set_name(uint32_t k)
{
    const ab_pair_t pair = set_pair(k);
    ab_scan_t scan;

    if (ab_scan(&pair, &scan) == AB_OK)
    {
        read_set_name(k, &pair, &scan);
    }
}

/* Snapshot into set k with its present name, then the board name if it changed. */
static flash_store_status_t do_save(uint32_t k)
{
    const ab_pair_t pair = set_pair(k);

    // Again from the flash: the read at boot can have failed.
    refresh_set_name(k);
    const ab_result_t r = ab_write_tag(&pair, &m_candidate, sizeof(m_candidate), m_set_name[k]);

    if ((r != AB_OK) && (r != AB_UNCHANGED))
    {
        return flash_store_status_FAILED;
    }
    m_sets_valid |= (1u << k);
    REGS.byName.PARAMS_SETS_VALID = m_sets_valid;
    // A Save of the active set: its new write time. A Save with the same
    // values (AB_UNCHANGED) writes nothing, so the time stays.
    if ((k == m_active_set) && (r == AB_OK))
    {
        m_active_time = pair_write_time(&pair);
        REGS.byName.PARAMS_SAVE_TIME = m_active_time;
    }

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

/* Give set k a new name. Its parameters and its save time do not change. */
static flash_store_status_t do_rename(uint32_t k, const char *name)
{
    const ab_pair_t   pair = set_pair(k);
    const ab_result_t r    = ab_retag(&pair, &m_candidate, sizeof(m_candidate), name);

    // Read back in each case: after an error the old copy and its name are in use.
    refresh_set_name(k);
    // AB_ERR_ARG: the set is empty, so there is nothing to name.
    return (r == AB_OK)        ? flash_store_status_SAVED :
           (r == AB_UNCHANGED) ? flash_store_status_UNCHANGED :
           (r == AB_ERR_ARG)   ? flash_store_status_REFUSED : flash_store_status_FAILED;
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

    // Atomic (~1-2 us) so no task reads half of the old and half of the new
    // set, or new parameters with old registers.
    taskENTER_CRITICAL();
    memcpy(m_load_target, &m_candidate, sizeof(m_candidate));
    registers_parameters_loaded(m_load_target);
    taskEXIT_CRITICAL();
    const uint32_t loaded_time = m_candidate_time;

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
    // The loaded set is the active set now: its write time.
    m_active_time = loaded_time;
    REGS.byName.PARAMS_SAVE_TIME = m_active_time;

    return (result == SET_RESTORED) ? flash_store_status_RESTORED : flash_store_status_LOADED;
}


/* ------------------------------------------------------------------------ *
 * Firmware update requests. One at a time (m_fw_lock); the caller waits on
 * m_fw_done. The request has its own pending flag, because a parameter
 * request can overwrite the notification value before the task wakes.
 * ------------------------------------------------------------------------ */

typedef enum
{
    FW_OP_STAGE,
    FW_OP_READ,
    FW_OP_RECORD_WRITE,
    FW_OP_RECORD_READ,
    FW_OP_CRASH_READ,           /* crash log record at ring index `offset` (crash_log.h) */
    FW_OP_CRASH_CLEAR,          /* erase the crash log */
    FW_OP_HISTORY_READ,         /* event number `offset` of the history (event_history.h) */
    FW_OP_RENAME,               /* name `src` for set `offset`; the store status goes to `dst` */
#ifdef FW_STAGE_TEST
    FW_OP_READ_RAW,             /* test build: read any chip address (offset = address) */
#endif
} fw_op_t;

static struct
{
    fw_op_t             op;
    uint32_t            offset;     /* in the slot NEW */
    uint32_t            len;
    const void         *src;        /* stage, record write */
    void               *dst;        /* read, record read */
    fw_store_result_t   result;
    volatile bool       pending;
} m_fw_req;

static SemaphoreHandle_t m_fw_lock;             /* one caller at a time */
static SemaphoreHandle_t m_fw_done;             /* the store task gives it at the end */
static uint8_t           m_fw_chunk[MX25L_PAGE_SIZE];   /* read-back buffer */

static ab_pair_t fw_record_pair(void)
{
    const ab_pair_t p = { { FW_QSPI_RECORD_A, FW_QSPI_RECORD_B }, FS_KIND_FW, FW_RECORD_LAYOUT, 0u, false };
    return p;
}

/* True if offset/len is a valid range of the slot NEW for one request. */
static bool fw_range_ok(uint32_t offset, uint32_t len)
{
    return (len >= 1u) && (len <= MX25L_SECTOR_SIZE) &&
           (offset < FW_QSPI_SLOT_SIZE) && (len <= FW_QSPI_SLOT_SIZE - offset);
}

static fw_store_result_t fw_do_stage(uint32_t offset, const uint8_t *src, uint32_t len)
{
    const uint32_t addr = FW_QSPI_SLOT_NEW + offset;

    if (!fw_range_ok(offset, len) || ((offset % MX25L_SECTOR_SIZE) != 0u))
    {
        return fw_store_ARG;
    }
    if ((mx25l_erase_sector(addr) != MX25L_OK) || (mx25l_program(addr, src, len) != MX25L_OK))
    {
        return fw_store_FLASH_ERROR;
    }
    // Read back one page at a time and compare with the source.
    for (uint32_t done = 0u; done < len; done += MX25L_PAGE_SIZE)
    {
        const uint32_t n = ((len - done) < MX25L_PAGE_SIZE) ? (len - done) : MX25L_PAGE_SIZE;
        if (mx25l_read(addr + done, m_fw_chunk, n) != MX25L_OK)
        {
            return fw_store_FLASH_ERROR;
        }
        if (memcmp(m_fw_chunk, src + done, n) != 0)
        {
            return fw_store_VERIFY_ERROR;
        }
    }
    return fw_store_OK;
}

static fw_store_result_t fw_do_record_read(fw_record_t *rec)
{
    const ab_pair_t pair = fw_record_pair();
    ab_scan_t scan;

    if (ab_scan(&pair, &scan) != AB_OK)
    {
        return fw_store_FLASH_ERROR;
    }
    if (scan.newest == AB_NONE)
    {
        return fw_store_EMPTY;
    }
    m_fw_record_time = scan.write_time[scan.newest];
    // A shorter copy (older layout) leaves the rest of the record at 0.
    memset(rec, 0, sizeof(*rec));
    return (ab_read(&pair, &scan, scan.newest, rec, sizeof(*rec)) == AB_OK) ? fw_store_OK : fw_store_FLASH_ERROR;
}

#ifdef FLASH_STORE_CUT_TEST
/* T7 test build only: reset the MCU a set time after the next save, load or
 * rename starts, to cut it at that point. The chip reset in mx25l_init() then stops
 * an erase or program that is still running, as a power cut would. */
static TimerHandle_t     m_cut_timer;       /* one-shot; its callback resets the MCU */
static volatile uint32_t m_cut_ms;          /* armed delay in ms; 0 = not armed */
static volatile uint32_t m_cut_last_ms;     /* duration of the last save, load or rename, ms */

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
#endif

/* Run the pending request in the store task. */
static void fw_do_request(void)
{
    switch (m_fw_req.op)
    {
        case FW_OP_STAGE:
            m_fw_req.result = fw_do_stage(m_fw_req.offset, (const uint8_t *)m_fw_req.src, m_fw_req.len);
            break;
        case FW_OP_READ:
            m_fw_req.result = !fw_range_ok(m_fw_req.offset, m_fw_req.len) ? fw_store_ARG :
                              (mx25l_read(FW_QSPI_SLOT_NEW + m_fw_req.offset, m_fw_req.dst, m_fw_req.len) == MX25L_OK) ?
                              fw_store_OK : fw_store_FLASH_ERROR;
            break;
        case FW_OP_RECORD_WRITE:
        {
            const ab_pair_t   pair = fw_record_pair();
            const ab_result_t r    = ab_write(&pair, m_fw_req.src, sizeof(fw_record_t));
            m_fw_req.result = ((r == AB_OK) || (r == AB_UNCHANGED)) ? fw_store_OK :
                              (r == AB_ERR_VERIFY) ? fw_store_VERIFY_ERROR : fw_store_FLASH_ERROR;
            if (r == AB_OK)
            {
                m_fw_record_time = pair_write_time(&pair);
                REGS.byName.FW_UPDATE_TIME = m_fw_record_time;
            }
            break;
        }
        case FW_OP_RECORD_READ:
            m_fw_req.result = fw_do_record_read((fw_record_t *)m_fw_req.dst);
            break;
        case FW_OP_CRASH_READ:
            m_fw_req.result = crash_log_read_index(m_fw_req.offset, (crash_record_t *)m_fw_req.dst) ?
                              fw_store_OK : fw_store_EMPTY;
            break;
        case FW_OP_CRASH_CLEAR:
            m_fw_req.result = crash_log_erase() ? fw_store_OK : fw_store_FLASH_ERROR;
            break;
        case FW_OP_HISTORY_READ:
            m_fw_req.result = event_history_flash_read(m_fw_req.offset, (event_t *)m_fw_req.dst) ?
                              fw_store_OK : fw_store_EMPTY;
            break;
        case FW_OP_RENAME:
        {
            // The caller has the claim (m_busy), so m_candidate is free here.
#ifdef FLASH_STORE_CUT_TEST
            cut_start();
            const TickType_t cut_t0 = xTaskGetTickCount();
#endif
            const flash_store_status_t status = do_rename(m_fw_req.offset, (const char *)m_fw_req.src);
#ifdef FLASH_STORE_CUT_TEST
            m_cut_last_ms = (uint32_t)(xTaskGetTickCount() - cut_t0);
#endif
            *(flash_store_status_t *)m_fw_req.dst = status;
            finish(status);     // shows the status and releases the claim
            m_fw_req.result = fw_store_OK;
            break;
        }
#ifdef FW_STAGE_TEST
        case FW_OP_READ_RAW:
            m_fw_req.result = (mx25l_read(m_fw_req.offset, m_fw_req.dst, m_fw_req.len) == MX25L_OK) ?
                              fw_store_OK : fw_store_FLASH_ERROR;
            break;
#endif
        default:
            m_fw_req.result = fw_store_ARG;
            break;
    }
}

/* Give one request to the store task and wait for its result. */
static fw_store_result_t fw_request(fw_op_t op, uint32_t offset, const void *src, void *dst, uint32_t len)
{
    fw_store_result_t result;

    if (mx25l_status() != MX25L_OK)
    {
        return fw_store_OFFLINE;
    }
    (void)xSemaphoreTake(m_fw_lock, portMAX_DELAY);

    m_fw_req.op      = op;
    m_fw_req.offset  = offset;
    m_fw_req.len     = len;
    m_fw_req.src     = src;
    m_fw_req.dst     = dst;
    m_fw_req.pending = true;
    (void)xTaskNotify(xCreatedFlashStoreTask, flash_store_message_FW, eSetValueWithOverwrite);
    (void)xSemaphoreTake(m_fw_done, portMAX_DELAY);
    result = m_fw_req.result;

    (void)xSemaphoreGive(m_fw_lock);
    return result;
}

bool flash_store_name_ok(const char *name)
{
    uint32_t n = 0u;

    // Printable ASCII only, and space for the end byte.
    for (; name[n] != '\0'; n++)
    {
        if ((n >= FLASH_STORE_NAME_BYTES - 1u) || (name[n] < ' ') || (name[n] > '~'))
        {
            return false;
        }
    }
    return true;
}

flash_store_status_t flash_store_rename(uint32_t set, const char *name)
{
    flash_store_status_t status = flash_store_status_FAILED;

    if (mx25l_status() != MX25L_OK)
    {
        return flash_store_status_OFFLINE;
    }
    if (!flash_store_select(set) || !flash_store_name_ok(name))
    {
        return flash_store_status_REFUSED;
    }
    // A Save or a Load is in progress: it uses m_candidate.
    if (!try_claim())
    {
        return flash_store_status_BUSY;
    }
    REGS.byName.PARAMS_STORE_STATUS = flash_store_status_BUSY;
    // Waits for the store task, which releases the claim.
    (void)fw_request(FW_OP_RENAME, set, name, &status, 0u);
    return status;
}

void flash_store_set_name(uint32_t set, char name[FLASH_STORE_NAME_BYTES])
{
    taskENTER_CRITICAL();
    memcpy(name, m_set_name[set], FLASH_STORE_NAME_BYTES);
    taskEXIT_CRITICAL();
}

fw_store_result_t flash_store_fw_stage(uint32_t offset, const void *data, uint32_t len)
{
    return fw_request(FW_OP_STAGE, offset, data, NULL, len);
}

fw_store_result_t flash_store_fw_read(uint32_t offset, void *dst, uint32_t len)
{
    return fw_request(FW_OP_READ, offset, NULL, dst, len);
}

fw_store_result_t flash_store_fw_record_write(const fw_record_t *record)
{
    // Before the scheduler (boot), nothing else uses the chip: write directly.
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
    {
        if (mx25l_status() != MX25L_OK)
        {
            return fw_store_OFFLINE;
        }
        const ab_pair_t   pair = fw_record_pair();
        const ab_result_t r    = ab_write(&pair, record, sizeof(*record));
        if (r == AB_OK)
        {
            m_fw_record_time = pair_write_time(&pair);   // the registers take it at their init
        }
        return ((r == AB_OK) || (r == AB_UNCHANGED)) ? fw_store_OK :
               (r == AB_ERR_VERIFY) ? fw_store_VERIFY_ERROR : fw_store_FLASH_ERROR;
    }
    return fw_request(FW_OP_RECORD_WRITE, 0u, record, NULL, sizeof(*record));
}

fw_store_result_t flash_store_crash_read(uint32_t index, crash_record_t *record)
{
    return fw_request(FW_OP_CRASH_READ, index, NULL, record, sizeof(*record));
}

fw_store_result_t flash_store_crash_clear(void)
{
    return fw_request(FW_OP_CRASH_CLEAR, 0u, NULL, NULL, 0u);
}

fw_store_result_t flash_store_history_read(uint32_t seq, event_t *event)
{
    return fw_request(FW_OP_HISTORY_READ, seq, NULL, event, sizeof(*event));
}

fw_store_result_t flash_store_fw_record_read(fw_record_t *record)
{
    // Before the scheduler (boot), nothing else uses the chip: read directly.
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
    {
        return (mx25l_status() != MX25L_OK) ? fw_store_OFFLINE : fw_do_record_read(record);
    }
    return fw_request(FW_OP_RECORD_READ, 0u, NULL, record, sizeof(*record));
}

#ifdef FLASH_STORE_CUT_TEST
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


#ifdef FW_STAGE_TEST
/* firmware_update T5 test build only. CLI commands that use the firmware
 * requests above from the CLI task, as the update task will:
 *   FWT:SCAN [addr len] count the bytes that are not 0xFF, per 64 KB block
 *   FWT:HEX addr [len]  hex dump of at most 128 bytes
 *   FWT:STAGE len seed  stage `len` bytes of a pattern; time and result
 *   FWT:CHECK len seed  read back, compare with the pattern, CRC-32
 *   FWT:REC [state]     write a record with `state`, then read it back
 * The pattern is xorshift32 from `seed`, one 32-bit word at a time,
 * little endian; Documents_Tools/specs/Done/firmware_update/t5_stage.py makes the
 * same pattern and CRC on the host. */
static uint8_t  m_t5_block[MX25L_SECTOR_SIZE] __attribute__((aligned(4)));
static uint32_t m_t5_state;

static void t5_fill(uint8_t *dst, uint32_t len)
{
    for (uint32_t i = 0u; i < len; i += 4u)
    {
        m_t5_state ^= m_t5_state << 13;
        m_t5_state ^= m_t5_state >> 17;
        m_t5_state ^= m_t5_state << 5;
        memcpy(&dst[i], &m_t5_state, 4u);
    }
}

static uint32_t t5_crc(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--)
    {
        crc ^= *p++;
        for (int b = 0; b < 8; b++)
        {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

/* Parameter `n` as a number, or `def` if it is not given. */
static uint32_t t5_arg(const char *cmd, UBaseType_t n, uint32_t def)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(cmd, n, &len);
    return (arg != NULL) ? (uint32_t)strtoul(arg, NULL, 0) : def;
}

/* FWT:SCAN [addr len]: chip addresses (default: the slot NEW). For each
 * 64 KB block: the count of bytes that are not 0xFF. Several output lines:
 * the CLI calls the command again while it returns pdTRUE. */
static BaseType_t prvT5Scan(char *out, size_t max, const char *cmd)
{
    static uint32_t addr, end, total, crc;
    static bool     running;
    fw_store_result_t r = fw_store_OK;
    uint32_t used = 0u, first = 0xFFFFFFFFu;

    // First call: read the range from the command line.
    if (!running)
    {
        addr    = t5_arg(cmd, 1, FW_QSPI_SLOT_NEW) & ~(MX25L_SECTOR_SIZE - 1u);
        end     = addr + t5_arg(cmd, 2, FW_QSPI_SLOT_SIZE);
        end     = (end > MX25L_SIZE) ? MX25L_SIZE : end;
        total   = 0u;
        crc     = 0xFFFFFFFFu;
        running = true;
    }
    const uint32_t block = addr;
    // One 64 KB block (or less at the end) for each call.
    for (; (addr < end) && (addr < block + 0x10000u) && (r == fw_store_OK); addr += MX25L_SECTOR_SIZE)
    {
        const uint32_t n = ((end - addr) < MX25L_SECTOR_SIZE) ? (end - addr) : MX25L_SECTOR_SIZE;
        r = fw_request(FW_OP_READ_RAW, addr, NULL, m_t5_block, n);
        crc = t5_crc(crc, m_t5_block, n);
        for (uint32_t i = 0u; (r == fw_store_OK) && (i < n); i++)
        {
            if (m_t5_block[i] != 0xFFu)
            {
                used++;
                first = (first == 0xFFFFFFFFu) ? (addr + i) : first;
            }
        }
    }
    total += used;
    if ((addr >= end) || (r != fw_store_OK))
    {
        running = false;
        snprintf(out, max, "0x%08lX not-FF %lu first 0x%08lX\r\nscan result %d, end 0x%08lX, not-FF bytes %lu, CRC 0x%08lX\r\n",
                 (unsigned long)block, (unsigned long)used, (unsigned long)first,
                 (int)r, (unsigned long)addr, (unsigned long)total, (unsigned long)~crc);
        return pdFALSE;
    }
    snprintf(out, max, "0x%08lX not-FF %lu first 0x%08lX\r\n", (unsigned long)block, (unsigned long)used, (unsigned long)first);
    return pdTRUE;
}

/* FWT:HEX addr [len]: hex dump of at most 128 bytes at a chip address. */
static BaseType_t prvT5Hex(char *out, size_t max, const char *cmd)
{
    const uint32_t addr = t5_arg(cmd, 1, FW_QSPI_SLOT_NEW);
    uint32_t len = t5_arg(cmd, 2, 128u);
    len = (len > 128u) ? 128u : len;
    const fw_store_result_t r = fw_request(FW_OP_READ_RAW, addr, NULL, m_t5_block, len);
    int pos = snprintf(out, max, "0x%08lX (%d):", (unsigned long)addr, (int)r);
    for (uint32_t i = 0u; (r == fw_store_OK) && (i < len) && (pos > 0) && ((size_t)pos + 4u < max); i++)
    {
        pos += snprintf(out + pos, max - (size_t)pos, "%s%02X", ((i % 32u) == 0u) ? "\r\n" : "", m_t5_block[i]);
    }
    snprintf(out + pos, max - (size_t)pos, "\r\n");
    return pdFALSE;
}

static BaseType_t prvT5Stage(char *out, size_t max, const char *cmd)
{
    const uint32_t len = t5_arg(cmd, 1, FW_IMAGE_MAX_LENGTH);
    fw_store_result_t r = (len <= FW_QSPI_SLOT_SIZE) ? fw_store_OK : fw_store_ARG;
    uint32_t crc = 0xFFFFFFFFu, off = 0u;
    const TickType_t t0 = xTaskGetTickCount();

    m_t5_state = t5_arg(cmd, 2, 1u);
    // Stage one 4 KB block at a time, as the update task will.
    for (off = 0u; (off < len) && (r == fw_store_OK); off += MX25L_SECTOR_SIZE)
    {
        const uint32_t n = ((len - off) < MX25L_SECTOR_SIZE) ? (len - off) : MX25L_SECTOR_SIZE;
        t5_fill(m_t5_block, n);
        crc = t5_crc(crc, m_t5_block, n);
        r = flash_store_fw_stage(off, m_t5_block, n);
    }
    snprintf(out, max, "stage result %d at offset 0x%08lX, %lu bytes, CRC 0x%08lX, %lu ms\r\n",
             (int)r, (unsigned long)off, (unsigned long)len, (unsigned long)~crc,
             (unsigned long)(xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
    return pdFALSE;
}

static BaseType_t prvT5Check(char *out, size_t max, const char *cmd)
{
    static uint8_t expect[MX25L_PAGE_SIZE];
    const uint32_t len = t5_arg(cmd, 1, FW_IMAGE_MAX_LENGTH);
    fw_store_result_t r = (len <= FW_QSPI_SLOT_SIZE) ? fw_store_OK : fw_store_ARG;
    uint32_t crc = 0xFFFFFFFFu, bad = 0u;
    const TickType_t t0 = xTaskGetTickCount();

    m_t5_state = t5_arg(cmd, 2, 1u);
    // Read back one 4 KB block at a time; compare with the pattern page by page.
    for (uint32_t off = 0u; (off < len) && (r == fw_store_OK); off += MX25L_SECTOR_SIZE)
    {
        const uint32_t n = ((len - off) < MX25L_SECTOR_SIZE) ? (len - off) : MX25L_SECTOR_SIZE;
        r = flash_store_fw_read(off, m_t5_block, n);
        crc = t5_crc(crc, m_t5_block, n);
        for (uint32_t p = 0u; (r == fw_store_OK) && (p < n); p += MX25L_PAGE_SIZE)
        {
            const uint32_t m = ((n - p) < MX25L_PAGE_SIZE) ? (n - p) : MX25L_PAGE_SIZE;
            t5_fill(expect, m);
            bad += (memcmp(expect, &m_t5_block[p], m) != 0) ? 1u : 0u;
        }
    }
    snprintf(out, max, "check result %d, %lu bytes, bad pages %lu, CRC 0x%08lX, %lu ms\r\n",
             (int)r, (unsigned long)len, (unsigned long)bad, (unsigned long)~crc,
             (unsigned long)(xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
    return pdFALSE;
}

static BaseType_t prvT5Record(char *out, size_t max, const char *cmd)
{
    static fw_record_t rec;
    BaseType_t len = 0;
    fw_store_result_t w = fw_store_OK;

    // With a state: write a record first. Without: only read.
    if (FreeRTOS_CLIGetParameter(cmd, 1, &len) != NULL)
    {
        memset(&rec, 0, sizeof(rec));
        rec.state          = t5_arg(cmd, 1, 0u);
        rec.staged_version = 0x0010u;
        rec.staged_length  = FW_IMAGE_MAX_LENGTH;
        rec.staged_crc32   = 0x12345678u;
        w = flash_store_fw_record_write(&rec);
    }
    memset(&rec, 0, sizeof(rec));
    const fw_store_result_t r = flash_store_fw_record_read(&rec);
    snprintf(out, max, "record write %d, read %d: state %lu, version 0x%04lX, length %lu, CRC 0x%08lX\r\n",
             (int)w, (int)r, (unsigned long)rec.state, (unsigned long)rec.staged_version,
             (unsigned long)rec.staged_length, (unsigned long)rec.staged_crc32);
    return pdFALSE;
}

static const CLI_Command_Definition_t T5Commands[] =
{
    { "FWT:SCAN",  "\r\nFWT:SCAN [addr len] :\r\n Test build: not-FF bytes in each 64 KB block of a QSPI range.\r\n", prvT5Scan, -1 },
    { "FWT:HEX",   "\r\nFWT:HEX addr [len] :\r\n Test build: hex dump of at most 128 bytes of the QSPI.\r\n", prvT5Hex, -1 },
    { "FWT:STAGE", "\r\nFWT:STAGE [len] [seed] :\r\n Test build: stage a pattern in the update slot.\r\n", prvT5Stage, -1 },
    { "FWT:CHECK", "\r\nFWT:CHECK [len] [seed] :\r\n Test build: read back and check the pattern.\r\n", prvT5Check, -1 },
    { "FWT:REC",   "\r\nFWT:REC [state] :\r\n Test build: write and read the update record.\r\n", prvT5Record, -1 },
};

static void fw_stage_test_register(void)
{
    for (uint32_t i = 0u; i < (sizeof(T5Commands) / sizeof(T5Commands[0])); i++)
    {
        FreeRTOS_CLIRegisterCommand(&T5Commands[i]);
    }
}
#endif /* FW_STAGE_TEST */

static void prvFlashStoreTask(void *pvParameters)
{
    (void)pvParameters;

    /* this is to get around compiler complaining about improper type of variable
     * complain from xTaskNotifyWait */
    union {
        uint32_t                xReceived_message;
        flash_store_message_t   Received_message;
    } message;

    // Crash records of the last run (SRAM4) into the QSPI crash log. Here, in
    // this task, because only this task drives the QSPI (spec failure_hooks).
    crash_log_boot_copy();
    // The history of the interlocks and warnings: the events of the boot
    event_history_flash_start();

    for (;;)
    {
        // wait for a command message
        xTaskMessageWait(&(message.xReceived_message));

        // The message value tells only that a request came. A parameter
        // request and a firmware request can come together, and the second
        // notification overwrites the first value. Thus each request has its
        // own pending flag, and the task does all pending requests here.
        (void)message.Received_message;

        // Parameter request (SAVE or LOAD), at most one (m_busy).
        const int32_t param_req = m_param_req;
        if (param_req >= 0)
        {
            m_param_req = -1;

            // Set latched at request time; refuse it if somehow out of range.
            const uint32_t k = m_req_set;
            if (!flash_store_select(k))
            {
                finish(flash_store_status_REFUSED);
            }
            else
            {
#ifdef FLASH_STORE_CUT_TEST
                cut_start();
                const TickType_t cut_t0 = xTaskGetTickCount();
#endif
                if (param_req == (int32_t)flash_store_message_SAVE)
                {
                    finish(do_save(k));
                }
                else
                {
                    finish(do_load(k));
                }
#ifdef FLASH_STORE_CUT_TEST
                m_cut_last_ms = (uint32_t)(xTaskGetTickCount() - cut_t0);
#endif
            }
        }

        // Firmware update request, at most one (m_fw_lock).
        if (m_fw_req.pending)
        {
            fw_do_request();
            m_fw_req.pending = false;
            (void)xSemaphoreGive(m_fw_done);
        }

        // New events. After the requests, so that they do not wait for it.
        event_history_flash_save();
    }
}

void task_app_flash_store_create(void)
{
    m_fw_lock = xSemaphoreCreateMutex();
    m_fw_done = xSemaphoreCreateBinary();
    if ((m_fw_lock == NULL) || (m_fw_done == NULL))
    {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
#ifdef FLASH_STORE_CUT_TEST
    FreeRTOS_CLIRegisterCommand(&CutCommand);
#endif
#ifdef FW_STAGE_TEST
    fw_stage_test_register();
#endif
    if (xTaskCreate(prvFlashStoreTask, FLASH_STORE_TASK_NAME, FLASH_STORE_TASK_STACK_SIZE, NULL,
                    FLASH_STORE_TASK_PRIORITY, &xCreatedFlashStoreTask) != pdPASS)
    {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}
