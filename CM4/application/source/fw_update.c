/*
 * fw_update.c
 *
 * Firmware update, protocol core and task. Spec:
 * Documents_Tools/specs/Done/firmware_update/firmware_update.md (section 6.3)
 *
 * Download: the client sends the 64-byte header (fw_image.h), then the
 * payload. The core checks the header, collects 4 KB blocks, and gives each
 * block to the flash store task, which stages it in the QSPI slot NEW and
 * reads it back. After the last byte the CRC of the payload must be the CRC
 * of the header; then the update record says STAGED.
 *
 * The flash store task does all QSPI work (U7). This task never writes the
 * internal flash during a download.
 */

#include "fw_update.h"
#include "rtc_time.h"
#include "fw_version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stm32h7xx_hal.h"
#include "application_config.h"
#include "apptypes.h"
#include "dsRegisters.h"
#include "datastream.h"
#include "flash_store.h"
#include "mx25l.h"
#include "FreeRTOS_CLI.h"
#include "ds_app_config.h"
#include "crash_record.h"
#include "machine.h"

/* Longest wait for a client before the task loop runs again [ms]. */
#define FW_UPDATE_POLL_MS   500u

TaskHandle_t xCreatedFwUpdateTask;

#ifdef FW_UPDATE_TEST_RESET
/* T8 test build only: reset the MCU at one step of the apply sequence, as a
 * power cut would. FWT:CUTAT n arms step n (0 = off). */
static volatile uint32_t m_cut_step;
/* FWT:HOLDAT n s: the next apply waits s seconds at step n (the real power
 * cut test of T8: the operator cuts the power in that window). */
static volatile uint32_t m_hold_step, m_hold_seconds;
#define CUT_POINT(n)    do { if (m_cut_step == (n)) { NVIC_SystemReset(); } \
                             if (m_hold_step == (n)) { m_hold_step = 0u; vTaskDelay(pdMS_TO_TICKS(1000u * m_hold_seconds)); } } while (0)
/* T9 test build only: FWT:FAULT n makes the next apply fail once.
 * 1: one byte of the first block changes on its way into the bank (A4 finds it).
 * 2: one byte of the first slot read changes (the A1 CRC check finds it). */
static volatile uint32_t m_fault;
#define FAULT(n)        ((m_fault == (n)) ? (m_fault = 0u, true) : false)
#else
#define CUT_POINT(n)    do { } while (0)
#define FAULT(n)        (false)
#endif

static volatile bool m_download_active;     /* a download is past its header */
static volatile bool m_install_active;      /* an apply or rollback is accepted or runs */

/* ------------------------------------------------------------------------ *
 * Boot state and the update record
 * ------------------------------------------------------------------------ */

static fw_record_t m_record;            /* copy of the newest record in the QSPI */
static bool        m_record_ok;         /* m_record was read (or is a valid empty record) */
static uint32_t    m_boot_warnings;

uint32_t fw_update_active_bank(void)
{
    // SWAP_BANK = 1: physical bank 1 is at 0x08100000 and runs the code.
    return ((FLASH->OPTCR & FLASH_OPTCR_SWAP_BANK) != 0u) ? 1u : 2u;
}

static void boot_after_swap(void);

void fw_update_boot(void)
{
    memset(&m_record, 0, sizeof(m_record));
    m_boot_warnings = 0u;

    switch (flash_store_fw_record_read(&m_record))
    {
        case fw_store_OK:
            m_record_ok = true;
            break;
        case fw_store_EMPTY:
            // Never written: a valid IDLE record.
            m_record_ok = true;
            break;
        default:
            // QSPI fault: no download until the record can be written.
            m_record_ok = false;
            m_record.last_error = fw_error_RECORD;
            break;
    }

    // Run-time states are never stored; a stored one means a fault.
    if ((m_record.state == fw_state_DOWNLOADING) || (m_record.state == fw_state_INSTALLING))
    {
        m_record.state = fw_state_IDLE;
    }

    // A7: a swap was started before this boot. It is done if this bank is
    // the bank that the swap selected.
    if (m_record_ok && (m_record.state == fw_state_SWAPPING))
    {
        boot_after_swap();
    }
}

uint32_t fw_update_boot_warnings(void)  { return m_boot_warnings; }
uint32_t fw_update_boot_state(void)     { return m_record.state; }
uint32_t fw_update_staged_version(void) { return (m_record.state == fw_state_STAGED) ? m_record.staged_version : 0u; }
uint32_t fw_update_last_result(void)    { return m_record.last_result; }
uint32_t fw_update_last_error(void)     { return m_record.last_error; }

uint32_t fw_update_other_version(void)
{
    // bank_version[] is indexed by the physical bank: 0 = bank 1, 1 = bank 2.
    const uint32_t other = (fw_update_active_bank() == 1u) ? 1u : 0u;
    return m_record.bank_version[other];
}

/* Write m_record with a new state. True on success. */
static bool record_write(fw_state_t state)
{
    m_record.state = state;
    return flash_store_fw_record_write(&m_record) == fw_store_OK;
}

/* ------------------------------------------------------------------------ *
 * Checks
 * ------------------------------------------------------------------------ */

/* CRC-32 (IEEE 802.3, reflected), the same as ab_record.c and make_image.py.
 * Start with 0xFFFFFFFF; invert the end result. */
static uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--)
    {
        crc ^= *p++;
        for (uint32_t b = 0u; b < 8u; b++)
        {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

/* Check a header as make_image.py --check does. */
static fw_error_t check_header(const fw_image_header_t *h)
{
    // Header checks first: nothing after them can be trusted if they fail.
    if (h->magic != FW_IMAGE_MAGIC)
    {
        return fw_error_BAD_MAGIC;
    }
    if (~crc32_update(0xFFFFFFFFu, (const uint8_t *)h, FW_IMAGE_HEADER_SIZE - 4u) != h->header_crc32)
    {
        return fw_error_BAD_HEADER_CRC;
    }
    if ((h->header_version != FW_IMAGE_HEADER_VERSION) || (h->header_size != FW_IMAGE_HEADER_SIZE))
    {
        return fw_error_BAD_HEADER_VERSION;
    }
    if (h->board_id != FW_IMAGE_BOARD_ID)
    {
        return fw_error_BAD_BOARD;
    }
    if (h->load_address != FW_IMAGE_LOAD_ADDRESS)
    {
        return fw_error_BAD_ADDRESS;
    }
    if ((h->length == 0u) || (h->length > FW_IMAGE_MAX_LENGTH))
    {
        return fw_error_BAD_LENGTH;
    }
    return fw_error_NONE;
}

/* The payload must start with a CM4 vector table for the load address. */
static bool vectors_ok(const uint8_t *p, uint32_t length)
{
    uint32_t sp, reset;

    memcpy(&sp, p, 4u);
    memcpy(&reset, p + 4u, 4u);
    reset &= ~1u;
    return (sp > FW_IMAGE_RAM_START) && (sp <= FW_IMAGE_RAM_END) &&
           (reset >= FW_IMAGE_LOAD_ADDRESS) && (reset < FW_IMAGE_LOAD_ADDRESS + length);
}

/* ------------------------------------------------------------------------ *
 * Download session
 * ------------------------------------------------------------------------ */

typedef enum
{
    SESSION_HEADER,     /* collect the 64-byte header */
    SESSION_DATA,       /* collect and stage the payload */
    SESSION_FINISHED    /* the image is staged, or an error was replied */
} session_phase_t;

static struct
{
    session_phase_t   phase;
    fw_update_send_t  send;
    void             *ctx;
    fw_image_header_t header;
    uint32_t          header_fill;  /* header bytes received */
    uint32_t          received;     /* payload bytes received */
    uint32_t          staged;       /* payload bytes staged in the QSPI */
    uint32_t          block_fill;   /* bytes in m_block */
    uint32_t          crc;          /* running CRC of the payload */
    TickType_t        last_rx;      /* tick of the last received byte */
} m_s;

static uint8_t m_block[MX25L_SECTOR_SIZE] __attribute__((aligned(4)));

static void reply(fw_reply_kind_t kind, fw_error_t code, uint32_t value)
{
    const fw_reply_t r = { (uint16_t)kind, (uint16_t)code, value };
    (void)m_s.send(&r, m_s.ctx);
}

/* End the session with an error: reply, show it, and go back to the record state. */
static void fail(fw_error_t error)
{
    reply(m_s.phase == SESSION_HEADER ? fw_reply_HEADER : fw_reply_DONE, error, m_s.staged);
    REGS.byName.FW_UPDATE_ERROR = error;
    REGS.byName.FW_UPDATE_STATE = m_record.state;
    m_s.phase = SESSION_FINISHED;
    m_download_active = false;
}

/* The header is complete: check it and prepare the slot. */
static bool header_done(void)
{
    const fw_error_t error = check_header(&m_s.header);

    if (error != fw_error_NONE)
    {
        fail(error);
        return false;
    }
    if (!m_record_ok)
    {
        fail(fw_error_RECORD);
        return false;
    }
    // No download while an apply or rollback is accepted or runs.
    taskENTER_CRITICAL();
    const bool busy = m_install_active;
    m_download_active = !busy;
    taskEXIT_CRITICAL();
    if (busy)
    {
        fail(fw_error_BUSY);
        return false;
    }
    // The slot gets new data: a staged image is no longer valid.
    if ((m_record.state != fw_state_IDLE) && !record_write(fw_state_IDLE))
    {
        fail(fw_error_RECORD);
        return false;
    }
    m_s.phase = SESSION_DATA;
    m_s.crc   = 0xFFFFFFFFu;
    REGS.byName.FW_UPDATE_STATE    = fw_state_DOWNLOADING;
    REGS.byName.FW_UPDATE_PROGRESS = 0u;
    REGS.byName.FW_UPDATE_ERROR    = fw_error_NONE;
    REGS.byName.FW_STAGED_VERSION  = 0u;
    reply(fw_reply_HEADER, fw_error_NONE, m_s.header.length);
    return true;
}

/* Stage the collected block. At the end of the payload, check the CRC and
 * mark the image as staged. */
static bool block_done(void)
{
    // The first block must hold the vector table of the image.
    if ((m_s.staged == 0u) && ((m_s.block_fill < 8u) || !vectors_ok(m_block, m_s.header.length)))
    {
        fail(fw_error_BAD_VECTORS);
        return false;
    }
    if (flash_store_fw_stage(m_s.staged, m_block, m_s.block_fill) != fw_store_OK)
    {
        fail(fw_error_QSPI);
        return false;
    }
    m_s.staged    += m_s.block_fill;
    m_s.block_fill = 0u;
    REGS.byName.FW_UPDATE_PROGRESS = m_s.staged;

    // More to come: report the progress.
    if (m_s.staged < m_s.header.length)
    {
        reply(fw_reply_PROGRESS, fw_error_NONE, m_s.staged);
        return true;
    }

    // Last block. Each block was read back by the store task, so the CRC of
    // the received data is the CRC of the staged data.
    const uint32_t crc = ~m_s.crc;
    if (crc != m_s.header.payload_crc32)
    {
        fail(fw_error_BAD_CRC);
        return false;
    }
    m_record.staged_version = m_s.header.fw_version;
    m_record.staged_length  = m_s.header.length;
    m_record.staged_crc32   = crc;
    m_record.last_error     = fw_error_NONE;
    if (!record_write(fw_state_STAGED))
    {
        m_record.state = fw_state_IDLE;
        fail(fw_error_RECORD);
        return false;
    }
    REGS.byName.FW_UPDATE_STATE   = fw_state_STAGED;
    REGS.byName.FW_STAGED_VERSION = m_record.staged_version;
    reply(fw_reply_DONE, fw_error_NONE, crc);
    m_s.phase = SESSION_FINISHED;
    m_download_active = false;
    return false;
}

void fw_update_session_begin(fw_update_send_t send, void *ctx)
{
    memset(&m_s, 0, sizeof(m_s));
    m_s.phase   = SESSION_HEADER;
    m_s.send    = send;
    m_s.ctx     = ctx;
    m_s.last_rx = xTaskGetTickCount();
}

bool fw_update_session_data(const uint8_t *data, uint32_t len)
{
    m_s.last_rx = xTaskGetTickCount();

    while ((len > 0u) && (m_s.phase != SESSION_FINISHED))
    {
        // Header bytes first.
        if (m_s.phase == SESSION_HEADER)
        {
            const uint32_t n = ((FW_IMAGE_HEADER_SIZE - m_s.header_fill) < len) ? (FW_IMAGE_HEADER_SIZE - m_s.header_fill) : len;
            memcpy((uint8_t *)&m_s.header + m_s.header_fill, data, n);
            m_s.header_fill += n;
            data += n;
            len  -= n;
            if ((m_s.header_fill == FW_IMAGE_HEADER_SIZE) && !header_done())
            {
                return false;
            }
            continue;
        }

        // Payload bytes: never more than the header length. Refuse the image
        // before its last block is staged if the client sends more.
        const uint32_t left = m_s.header.length - m_s.received;
        if (len > left)
        {
            fail(fw_error_TOO_MUCH_DATA);
            return false;
        }
        const uint32_t room = MX25L_SECTOR_SIZE - m_s.block_fill;
        const uint32_t n    = (len < room) ? len : room;
        memcpy(&m_block[m_s.block_fill], data, n);
        m_s.crc         = crc32_update(m_s.crc, data, n);
        m_s.block_fill += n;
        m_s.received   += n;
        data += n;
        len  -= n;

        // A full block, or the last bytes of the payload: stage them.
        if (((m_s.block_fill == MX25L_SECTOR_SIZE) || (m_s.received == m_s.header.length)) && !block_done())
        {
            return false;
        }
    }
    return m_s.phase != SESSION_FINISHED;
}

bool fw_update_session_tick(void)
{
    if ((xTaskGetTickCount() - m_s.last_rx) < pdMS_TO_TICKS(FW_UPDATE_TIMEOUT_MS))
    {
        return true;
    }
    fail(fw_error_TIMEOUT);
    return false;
}

void fw_update_session_end(fw_error_t reason)
{
    // A session that ended before its end: show why. No reply: the client is gone.
    if (m_s.phase != SESSION_FINISHED)
    {
        if (m_s.phase == SESSION_DATA)
        {
            REGS.byName.FW_UPDATE_ERROR = reason;
        }
        REGS.byName.FW_UPDATE_STATE = m_record.state;
        m_s.phase = SESSION_FINISHED;
    }
    m_download_active = false;
}

/* ------------------------------------------------------------------------ *
 * Install: copy the staged image into the inactive flash bank (steps A2-A4)
 *
 * The inactive bank is always at 0x08000000, with or without SWAP_BANK, and
 * the FLASH_BANK_1 registers of the HAL always control it (RM0399, flash
 * register swapping). The code runs from the other bank, so an erase or a
 * program here never stalls CM4 or CM7 (R1, R11).
 * ------------------------------------------------------------------------ */

#define FW_BANK_INACTIVE        0x08000000u     /* the inactive bank in the current map */
#define FW_BANK_SECTORS         7u              /* sectors 0-6: FW_IMAGE_MAX_LENGTH */
#define FW_FLASH_WORD           32u             /* bytes in one flash word (256 bits) */

_Static_assert(FW_BANK_SECTORS * FLASH_SECTOR_SIZE == FW_IMAGE_MAX_LENGTH, "the image area is sectors 0-6");
_Static_assert((MX25L_SECTOR_SIZE % FW_FLASH_WORD) == 0u, "a block is a whole number of flash words");

/* Erase sectors 0-6 of the inactive bank, one sector at a time. */
static fw_error_t inactive_erase(void)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t sector_error = 0u;
    HAL_StatusTypeDef status = HAL_OK;

    erase.TypeErase    = FLASH_TYPEERASE_SECTORS;
    erase.Banks        = FLASH_BANK_1;              // the bank at 0x08000000 (see above)
    erase.NbSectors    = 1u;
    erase.VoltageRange = FLASH_VOLTAGE_RANGE_3;     // 2.7-3.6 V, 32-bit parallelism

    // One sector for each call, then a yield: the HAL waits in a loop while a
    // sector erases (about 1 s), and other tasks of this priority must run.
    for (uint32_t sector = 0u; (sector < FW_BANK_SECTORS) && (status == HAL_OK); sector++)
    {
        erase.Sector = sector;
        HAL_FLASH_Unlock();
        status = HAL_FLASHEx_Erase(&erase, &sector_error);
        HAL_FLASH_Lock();
        vTaskDelay(1);
    }
    return (status == HAL_OK) ? fw_error_NONE : fw_error_FLASH;
}

/* Program `len` bytes of m_block at `offset` in the inactive bank. The end of
 * the last flash word is filled with 0xFF. */
static fw_error_t inactive_program(uint32_t offset, uint32_t len)
{
    HAL_StatusTypeDef status = HAL_OK;
    const uint32_t padded = (len + FW_FLASH_WORD - 1u) & ~(FW_FLASH_WORD - 1u);

    memset(&m_block[len], 0xFF, padded - len);
    HAL_FLASH_Unlock();
    for (uint32_t done = 0u; (done < padded) && (status == HAL_OK); done += FW_FLASH_WORD)
    {
        status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_FLASHWORD, FW_BANK_INACTIVE + offset + done,
                                   (uint32_t)&m_block[done]);
    }
    HAL_FLASH_Lock();
    return (status == HAL_OK) ? fw_error_NONE : fw_error_FLASH;
}

/* CRC-32 of `len` bytes of a flash bank (memory mapped). */
static uint32_t bank_crc(uint32_t address, uint32_t len)
{
    return ~crc32_update(0xFFFFFFFFu, (const uint8_t *)address, len);
}

/* Steps A1-A4: check the staged image, erase the inactive bank, copy the
 * image into it, and check the copy. Nothing is swapped. FW_UPDATE_PROGRESS
 * shows the bytes copied. */
static fw_error_t install_copy(void)
{
    const uint32_t length = m_record.staged_length;
    uint32_t crc = 0xFFFFFFFFu;
    fw_error_t error;

    if ((m_record.state != fw_state_STAGED) || (length == 0u) || (length > FW_IMAGE_MAX_LENGTH))
    {
        return fw_error_NOT_STAGED;
    }

    // A1: read the slot once and check its CRC again, before anything is erased.
    for (uint32_t off = 0u; off < length; off += MX25L_SECTOR_SIZE)
    {
        const uint32_t n = ((length - off) < MX25L_SECTOR_SIZE) ? (length - off) : MX25L_SECTOR_SIZE;
        if (flash_store_fw_read(off, m_block, n) != fw_store_OK)
        {
            return fw_error_QSPI;
        }
        if ((off == 0u) && FAULT(2u))
        {
            m_block[0] ^= 0x01u;
        }
        crc = crc32_update(crc, m_block, n);
    }
    if (~crc != m_record.staged_crc32)
    {
        return fw_error_BAD_CRC;
    }
    CUT_POINT(1u);

    // A2: erase. A3: program, one 4 KB block at a time from the slot.
    REGS.byName.FW_UPDATE_PROGRESS = 0u;
    error = inactive_erase();
    CUT_POINT(2u);
    for (uint32_t off = 0u; (off < length) && (error == fw_error_NONE); off += MX25L_SECTOR_SIZE)
    {
        if (off == (length / 2u) - ((length / 2u) % MX25L_SECTOR_SIZE))
        {
            CUT_POINT(3u);
        }
        const uint32_t n = ((length - off) < MX25L_SECTOR_SIZE) ? (length - off) : MX25L_SECTOR_SIZE;
        error = (flash_store_fw_read(off, m_block, n) == fw_store_OK) ? fw_error_NONE : fw_error_QSPI;
        if ((off == 0u) && FAULT(1u))
        {
            m_block[100] ^= 0x01u;
        }
        error = (error == fw_error_NONE) ? inactive_program(off, n) : error;
        REGS.byName.FW_UPDATE_PROGRESS = off + n;
        taskYIELD();
    }
    if (error != fw_error_NONE)
    {
        return error;
    }

    // A4: the copy must have the CRC of the image and a valid vector table.
    if ((bank_crc(FW_BANK_INACTIVE, length) != m_record.staged_crc32) ||
        !vectors_ok((const uint8_t *)FW_BANK_INACTIVE, length))
    {
        return fw_error_VERIFY;
    }
    CUT_POINT(4u);
    return fw_error_NONE;
}

/* ------------------------------------------------------------------------ *
 * Apply and rollback (steps A0, A5, A6) and the boot check (A7)
 * ------------------------------------------------------------------------ */

/* Index of a physical bank in the bank arrays of the record: 0 = bank 1. */
static uint32_t active_index(void)   { return fw_update_active_bank() - 1u; }
static uint32_t inactive_index(void) { return 1u - active_index(); }

static bool machine_allows(void)
{
    return machine_allows_config();   // OFF or INTERLOCK (machine.c)
}

/* Show the record in the registers. */
static void show_record(void)
{
    REGS.byName.FW_UPDATE_STATE   = m_record.state;
    REGS.byName.FW_STAGED_VERSION = fw_update_staged_version();
    REGS.byName.FW_OTHER_VERSION  = fw_update_other_version();
    REGS.byName.FW_LAST_RESULT    = m_record.last_result;
}

/* Keep the facts of the running image in the record: after the swap it is
 * the image in the inactive bank, the rollback image. */
static void note_active_bank(void)
{
    const uint32_t a = active_index();
    m_record.bank_version[a] = DS_FIRMWARE_VERSION;
    m_record.bank_length[a]  = FW_IMAGE_MAX_LENGTH;
    m_record.bank_crc32[a]   = bank_crc(FW_IMAGE_LOAD_ADDRESS, FW_IMAGE_MAX_LENGTH);
}

/* Toggle SWAP_BANK and reset (step A6). Returns only if the option bytes
 * could not be programmed. A reset or a power cut during the option-byte
 * change keeps the old value (RM0399). */
static void swap_banks(void)
{
    FLASH_OBProgramInitTypeDef ob;

    memset(&ob, 0, sizeof(ob));
    HAL_FLASH_Unlock();
    HAL_FLASH_OB_Unlock();
    HAL_FLASHEx_OBGetConfig(&ob);
    const bool swapped = (ob.USERConfig & OB_SWAP_BANK_ENABLE) != 0u;
    ob.OptionType = OPTIONBYTE_USER;
    ob.USERType   = OB_USER_SWAP_BANK;
    ob.USERConfig = swapped ? OB_SWAP_BANK_DISABLE : OB_SWAP_BANK_ENABLE;
    if (HAL_FLASHEx_OBProgram(&ob) == HAL_OK)
    {
        CUT_POINT(6u);
        if (HAL_FLASH_OB_Launch() == HAL_OK)
        {
            HAL_NVIC_SystemReset();
        }
    }
    HAL_FLASH_OB_Lock();
    HAL_FLASH_Lock();
}

/* A5 and A6: record the swap, check the machine state again, swap. If the
 * state does not permit it now, `if_refused` becomes the record state. */
static fw_error_t start_swap(uint32_t kind, fw_state_t if_refused)
{
    m_record.swap_kind    = kind;
    m_record.swap_target  = inactive_index();
    m_record.return_state = if_refused;
    if (!record_write(fw_state_SWAPPING))
    {
        return fw_error_RECORD;
    }
    REGS.byName.FW_UPDATE_STATE = fw_state_SWAPPING;
    CUT_POINT(5u);

    // The operator can change the state while the copy runs: check it again.
    if (!machine_allows())
    {
        (void)record_write(if_refused);
        return fw_error_STATE;
    }
    swap_banks();

    // Only here if the option bytes could not be programmed.
    (void)record_write(if_refused);
    return fw_error_FLASH;
}

/* End an apply or rollback that did not reset the board. */
static void finish(fw_error_t error, bool fault)
{
    REGS.byName.FW_UPDATE_ERROR = error;
    if (fault)
    {
        // An install fault: latched, only the operator Reset clears it.
        m_record.last_result = fw_state_FAILED;
        m_record.last_error  = error;
        (void)record_write((fw_state_t)m_record.state);
        taskENTER_CRITICAL();
        REGS.byName.WARNINGS |= FW_UPDATE_WARNING_BIT;
        taskEXIT_CRITICAL();
    }
    show_record();
    m_install_active = false;
}

/* Command 20: install the staged image. */
static void do_apply(void)
{
    const uint32_t i = inactive_index();
    fw_error_t error = fw_error_NONE;

    REGS.byName.FW_UPDATE_STATE = fw_state_INSTALLING;
    REGS.byName.FW_UPDATE_ERROR = fw_error_NONE;

    if (m_record.state == fw_state_STAGED)
    {
        // From the erase on, the inactive bank is no longer a rollback image.
        m_record.bank_version[i] = 0u;
        m_record.bank_length[i]  = 0u;
        m_record.bank_crc32[i]   = 0u;
        error = record_write(fw_state_STAGED) ? install_copy() : fw_error_RECORD;
        if (error == fw_error_NONE)
        {
            m_record.bank_version[i] = m_record.staged_version;
            m_record.bank_length[i]  = FW_IMAGE_MAX_LENGTH;
            m_record.bank_crc32[i]   = bank_crc(FW_BANK_INACTIVE, FW_IMAGE_MAX_LENGTH);
        }
    }
    else if (m_record.state == fw_state_INSTALL_READY)
    {
        // The copy was done before (the swap waited): check it again.
        if ((m_record.bank_crc32[i] == 0u) ||
            (bank_crc(FW_BANK_INACTIVE, FW_IMAGE_MAX_LENGTH) != m_record.bank_crc32[i]))
        {
            error = fw_error_VERIFY;
        }
    }
    else
    {
        finish(fw_error_NOT_STAGED, false);
        return;
    }

    // A bad staged image cannot be applied again: it needs a new download.
    // A failed copy can: the staged image stays.
    if (error != fw_error_NONE)
    {
        if ((error == fw_error_BAD_CRC) || (error == fw_error_QSPI))
        {
            m_record.state = fw_state_FAILED;
        }
        finish(error, true);
        return;
    }

    note_active_bank();
    error = start_swap(0u, fw_state_INSTALL_READY);
    finish(error, error != fw_error_STATE);
}

/* Command 21: swap back to the image in the inactive bank. */
static void do_rollback(void)
{
    const uint32_t i = inactive_index();

    if ((m_record.bank_crc32[i] == 0u) ||
        (bank_crc(FW_BANK_INACTIVE, FW_IMAGE_MAX_LENGTH) != m_record.bank_crc32[i]))
    {
        finish(fw_error_NO_ROLLBACK, false);
        return;
    }
    note_active_bank();
    const fw_error_t error = start_swap(1u, (fw_state_t)m_record.state);
    finish(error, error == fw_error_FLASH);
}

/* A7, at boot: a swap was started. This bank is the target: the swap is
 * done. Else the reset came before the swap took effect. */
static void boot_after_swap(void)
{
    if (active_index() == m_record.swap_target)
    {
        m_record.last_result = (m_record.swap_kind == 1u) ? fw_state_ROLLED_BACK : fw_state_INSTALLED;
        m_record.last_error  = fw_error_NONE;
        m_record.state       = m_record.last_result;
    }
    else
    {
        m_record.state = m_record.return_state;
    }
    // Before the scheduler the store writes directly. A failed write leaves
    // SWAPPING in the QSPI; the next boot does the same check again.
    (void)flash_store_fw_record_write(&m_record);
}

static bool claim(void)
{
    bool ok;
    taskENTER_CRITICAL();
    ok = !m_install_active && !m_download_active;
    m_install_active = m_install_active || ok;
    taskEXIT_CRITICAL();
    return ok;
}

bool fw_update_request_apply(void)
{
    fw_error_t error = fw_error_NONE;

    if (!machine_allows())
    {
        error = fw_error_STATE;
    }
    else if ((m_record.state != fw_state_STAGED) && (m_record.state != fw_state_INSTALL_READY))
    {
        error = fw_error_NOT_STAGED;
    }
    else if (!claim())
    {
        error = fw_error_BUSY;
    }
    if (error != fw_error_NONE)
    {
        REGS.byName.FW_UPDATE_ERROR = error;
        return false;
    }
    (void)xTaskNotify(xCreatedFwUpdateTask, fw_update_message_APPLY, eSetValueWithOverwrite);
    return true;
}

bool fw_update_request_rollback(void)
{
    fw_error_t error = fw_error_NONE;

    // The CRC of the inactive bank takes about 0.2 s: the task checks it.
    if (!machine_allows())
    {
        error = fw_error_STATE;
    }
    else if (m_record.bank_crc32[inactive_index()] == 0u)
    {
        error = fw_error_NO_ROLLBACK;
    }
    else if (!claim())
    {
        error = fw_error_BUSY;
    }
    if (error != fw_error_NONE)
    {
        REGS.byName.FW_UPDATE_ERROR = error;
        return false;
    }
    (void)xTaskNotify(xCreatedFwUpdateTask, fw_update_message_ROLLBACK, eSetValueWithOverwrite);
    return true;
}

/* ------------------------------------------------------------------------ *
 * CLI
 * ------------------------------------------------------------------------ */

/* FW:STATUS: the FW_* registers in one line. Read only. */
static BaseType_t prvFwStatusCommand(char *out, size_t max, const char *cmd)
{
    (void)cmd;
    char when[24];
    (void)rtc_time_format_iso(when, sizeof(when), REGS.byName.FW_UPDATE_TIME);
    snprintf(out, max, "state %lu, progress %lu, error %lu, active bank %lu, staged 0x%04lX, other 0x%04lX, last result %lu, "
             "last step %s, running version " FW_VERSION_TEXT "\r\n",
             (unsigned long)REGS.byName.FW_UPDATE_STATE, (unsigned long)REGS.byName.FW_UPDATE_PROGRESS,
             (unsigned long)REGS.byName.FW_UPDATE_ERROR, (unsigned long)REGS.byName.FW_ACTIVE_BANK,
             (unsigned long)REGS.byName.FW_STAGED_VERSION, (unsigned long)REGS.byName.FW_OTHER_VERSION,
             (unsigned long)REGS.byName.FW_LAST_RESULT, when);
    return pdFALSE;
}

#ifdef FW_UPDATE_TEST_RESET
/* FWT:CUTAT n: the next apply or rollback resets the MCU at step n (1 after
 * A1, 2 after the erase, 3 in the middle of the copy, 4 after A4, 5 after the
 * record SWAPPING, 6 after the option-byte program, before the launch). */
static BaseType_t prvCutAtCommand(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(cmd, 1, &len);
    if (arg != NULL)
    {
        m_cut_step = (uint32_t)strtoul(arg, NULL, 10);
    }
    snprintf(out, max, "cut armed at step %lu\r\n", (unsigned long)m_cut_step);
    return pdFALSE;
}

static BaseType_t prvFaultCommand(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0;
    const char *arg = FreeRTOS_CLIGetParameter(cmd, 1, &len);
    if (arg != NULL)
    {
        m_fault = (uint32_t)strtoul(arg, NULL, 10);
    }
    snprintf(out, max, "fault armed %lu\r\n", (unsigned long)m_fault);
    return pdFALSE;
}

static BaseType_t prvHoldAtCommand(char *out, size_t max, const char *cmd)
{
    BaseType_t len = 0;
    const char *step = FreeRTOS_CLIGetParameter(cmd, 1, &len);
    const char *secs = FreeRTOS_CLIGetParameter(cmd, 2, &len);
    if (step != NULL)
    {
        m_hold_step    = (uint32_t)strtoul(step, NULL, 10);
        m_hold_seconds = (secs != NULL) ? (uint32_t)strtoul(secs, NULL, 10) : 30u;
    }
    snprintf(out, max, "hold armed at step %lu for %lu s\r\n", (unsigned long)m_hold_step, (unsigned long)m_hold_seconds);
    return pdFALSE;
}

static const CLI_Command_Definition_t HoldAtCommand =
{
    "FWT:HOLDAT",
    "\r\nFWT:HOLDAT [n [s]] :\r\n Test build: the next apply waits s seconds at step n (0 = off).\r\n",
    prvHoldAtCommand,
    -1
};

static const CLI_Command_Definition_t FaultCommand =
{
    "FWT:FAULT",
    "\r\nFWT:FAULT [n] :\r\n Test build: the next apply fails once (1 copy, 2 slot CRC; 0 = off).\r\n",
    prvFaultCommand,
    -1
};

static const CLI_Command_Definition_t CutAtCommand =
{
    "FWT:CUTAT",
    "\r\nFWT:CUTAT [n] :\r\n Test build: reset at step n of the next apply (0 = off).\r\n",
    prvCutAtCommand,
    -1
};
#endif /* FW_UPDATE_TEST_RESET */

#ifdef FW_FLASH_TEST
/* firmware_update T7 test build only. The commands run in the CLI task; do
 * not start a download at the same time (they share m_block).
 *   FWT:CRC   CRC-32 of sectors 0-6 of the active and the inactive bank
 *   FWT:COPY  install_copy(): the staged image into the inactive bank; time and result */
static BaseType_t prvT7Crc(char *out, size_t max, const char *cmd)
{
    (void)cmd;
    snprintf(out, max, "active bank %lu: CRC 0x%08lX; inactive: CRC 0x%08lX (0x%08lX bytes each); staged %lu bytes, inactive CRC over them 0x%08lX\r\n",
             (unsigned long)fw_update_active_bank(), (unsigned long)bank_crc(FW_IMAGE_LOAD_ADDRESS, FW_IMAGE_MAX_LENGTH),
             (unsigned long)bank_crc(FW_BANK_INACTIVE, FW_IMAGE_MAX_LENGTH), (unsigned long)FW_IMAGE_MAX_LENGTH,
             (unsigned long)m_record.staged_length, (unsigned long)bank_crc(FW_BANK_INACTIVE, m_record.staged_length));
    return pdFALSE;
}

static BaseType_t prvT7Copy(char *out, size_t max, const char *cmd)
{
    (void)cmd;
    const TickType_t t0 = xTaskGetTickCount();
    const fw_error_t error = install_copy();
    snprintf(out, max, "copy result %lu, %lu bytes, %lu ms\r\n", (unsigned long)error,
             (unsigned long)REGS.byName.FW_UPDATE_PROGRESS,
             (unsigned long)(xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
    return pdFALSE;
}

static const CLI_Command_Definition_t T7Commands[] =
{
    { "FWT:CRC",  "\r\nFWT:CRC :\r\n Test build: CRC of both flash banks.\r\n", prvT7Crc, 0 },
    { "FWT:COPY", "\r\nFWT:COPY :\r\n Test build: copy the staged image into the inactive bank.\r\n", prvT7Copy, 0 },
};
#endif /* FW_FLASH_TEST */

static const CLI_Command_Definition_t FwStatusCommand =
{
    "FW:STATUS",
    "\r\nFW:STATUS :\r\n Firmware update state, progress, error, active bank and versions.\r\n",
    prvFwStatusCommand,
    0
};

/* ------------------------------------------------------------------------ *
 * Task
 * ------------------------------------------------------------------------ */

static void prvFwUpdateTask(void *pvParameters)
{
    (void)pvParameters;

    /* this is to get around compiler complaining about improper type of variable
     * complain from xTaskNotifyWait */
    union {
        uint32_t                xReceived_message;
        fw_update_message_t     Received_message;
    } message;

    show_record();
    fw_update_tcp_open();
    for (;;)
    {
        // Serve a download session, or wait at most FW_UPDATE_POLL_MS for a client.
        fw_update_tcp_serve(pdMS_TO_TICKS(FW_UPDATE_POLL_MS));

        // Apply or rollback: the request functions checked and claimed it.
        if (xTaskNotifyWait(0u, 0xFFFFFFFFu, &message.xReceived_message, 0u) == pdTRUE)
        {
            switch (message.Received_message)
            {
                case fw_update_message_APPLY:
                    do_apply();
                    break;
                case fw_update_message_ROLLBACK:
                    do_rollback();
                    break;
                default:
                    m_install_active = false;
                    break;
            }
        }
    }
}

void task_app_fw_update_create(void)
{
    FreeRTOS_CLIRegisterCommand(&FwStatusCommand);
#ifdef FW_UPDATE_TEST_RESET
    FreeRTOS_CLIRegisterCommand(&CutAtCommand);
    FreeRTOS_CLIRegisterCommand(&FaultCommand);
    FreeRTOS_CLIRegisterCommand(&HoldAtCommand);
#endif
#ifdef FW_FLASH_TEST
    for (uint32_t i = 0u; i < (sizeof(T7Commands) / sizeof(T7Commands[0])); i++)
    {
        FreeRTOS_CLIRegisterCommand(&T7Commands[i]);
    }
#endif
    if (xTaskCreate(prvFwUpdateTask, FW_UPDATE_TASK_NAME, FW_UPDATE_TASK_STACK_SIZE, NULL,
                    FW_UPDATE_TASK_PRIORITY, &xCreatedFwUpdateTask) != pdPASS)
    {
        CREATE_FAILED();   /* fatal, with a crash record (spec failure_hooks, FH6) */
    }
}
