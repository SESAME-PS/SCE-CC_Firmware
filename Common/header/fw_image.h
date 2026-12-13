/*
 * fw_image.h
 *
 * Format of a firmware update image (.fwu): a 64-byte header, then the
 * payload. The payload is the full combined binary (CM4 + CM7), as the
 * probe writes it at FW_IMAGE_LOAD_ADDRESS.
 *
 * Documents_Tools/fw_update/make_image.py reads the FW_IMAGE_* values from
 * this file. Change them here only.
 *
 * Spec: Documents_Tools/specs/Done/firmware_update/firmware_update.md (section 6.2)
 */

#ifndef FW_IMAGE_H_
#define FW_IMAGE_H_

#include <stdint.h>

#define FW_IMAGE_MAGIC              0x57464353u     /* "SCFW", little endian */
#define FW_IMAGE_HEADER_VERSION     1u
#define FW_IMAGE_HEADER_SIZE        64u
#define FW_IMAGE_BOARD_ID           0x5CE2CC01u     /* SCE2-CC controller */
#define FW_IMAGE_LOAD_ADDRESS       0x08100000u     /* the active bank, with or without SWAP_BANK */
#define FW_IMAGE_MAX_LENGTH         0x000E0000u     /* sectors 0-6 of one bank (896 KB) */
#define FW_IMAGE_RAM_START          0x30000000u     /* CM4 RAM (D2 SRAM1-3): the initial stack pointer */
#define FW_IMAGE_RAM_END            0x30048000u     /*   must be in (START, END] */

typedef struct __attribute__((packed))
{
    uint32_t magic;             /* FW_IMAGE_MAGIC */
    uint16_t header_version;    /* FW_IMAGE_HEADER_VERSION */
    uint16_t header_size;       /* FW_IMAGE_HEADER_SIZE */
    uint32_t board_id;          /* FW_IMAGE_BOARD_ID */
    uint32_t fw_version;        /* DS_FIRMWARE_VERSION of the image */
    uint32_t load_address;      /* FW_IMAGE_LOAD_ADDRESS */
    uint32_t length;            /* payload length in bytes */
    uint32_t payload_crc32;     /* CRC-32 (IEEE 802.3) of the payload */
    uint32_t build_time;        /* Unix time of the build */
    uint8_t  git_hash[8];       /* short git hash, ASCII, 0 if unknown */
    uint8_t  reserved[20];      /* 0 */
    uint32_t header_crc32;      /* CRC-32 of bytes 0-59 */
} fw_image_header_t;

_Static_assert(sizeof(fw_image_header_t) == FW_IMAGE_HEADER_SIZE, "fw_image_header_t must be 64 bytes");

/* ------------------------------------------------------------------------ *
 * QSPI map of the update (chip offsets). Clear of the Arduino MBR at 0 and
 * of the parameter store (FLASH_STORE_QSPI_BASE, 0x00E00000).
 * ------------------------------------------------------------------------ */
#define FW_QSPI_SLOT_NEW            0x00100000u     /* staged payload (no header) */
#define FW_QSPI_SLOT_SIZE           0x00100000u     /* 1 MB */
#define FW_QSPI_RECORD_A            0x00300000u     /* update record, copy A (one 4 KB sector) */
#define FW_QSPI_RECORD_B            0x00301000u     /* update record, copy B */
#define FW_RECORD_LAYOUT            2u              /* layout of fw_record_t; change it with the struct */

_Static_assert(FW_IMAGE_MAX_LENGTH <= FW_QSPI_SLOT_SIZE, "the image does not fit the QSPI slot");

/* State of the update, in the record. */
typedef enum
{
    fw_state_IDLE = 0,          /* nothing staged */
    fw_state_STAGED,            /* the NEW slot holds a checked image */
    fw_state_SWAPPING,          /* the inactive bank holds the image; the swap was started */
    fw_state_INSTALL_READY,     /* copy done and checked, swap not done (state or reset) */
    fw_state_INSTALLED,         /* the new image runs */
    fw_state_FAILED,            /* the install failed; the old image runs */
    fw_state_DOWNLOADING,       /* run time only (FW_UPDATE_STATE): a download runs */
    fw_state_INSTALLING,        /* run time only (FW_UPDATE_STATE): the copy runs */
    fw_state_ROLLED_BACK,       /* the rollback swap was done; the other image runs */
    fw_state_dummy = 0x7FFFFFFF /* 32-bit enum */
} fw_state_t;

/* Error codes: FW_UPDATE_ERROR, the record and the download replies. */
typedef enum
{
    fw_error_NONE = 0,
    fw_error_BAD_MAGIC,         /* header: wrong magic */
    fw_error_BAD_HEADER_CRC,    /* header: wrong CRC */
    fw_error_BAD_HEADER_VERSION,/* header: unknown version or size */
    fw_error_BAD_BOARD,         /* header: image for another board */
    fw_error_BAD_ADDRESS,       /* header: wrong load address */
    fw_error_BAD_LENGTH,        /* header: length 0 or above FW_IMAGE_MAX_LENGTH */
    fw_error_BAD_VECTORS,       /* payload: no CM4 vector table at the start */
    fw_error_BAD_CRC,           /* payload: CRC differs from the header */
    fw_error_TOO_MUCH_DATA,     /* more bytes than the header length */
    fw_error_TIMEOUT,           /* no data for FW_UPDATE_TIMEOUT_MS */
    fw_error_CONNECTION_LOST,   /* the client closed before the end */
    fw_error_REPLACED,          /* a new session from the same host replaced it */
    fw_error_QSPI,              /* stage or read in the QSPI failed */
    fw_error_RECORD,            /* the update record could not be written */
    fw_error_BUSY,              /* an install runs */
    fw_error_NOT_STAGED,        /* install: no checked image in the slot */
    fw_error_FLASH,             /* install: erase or program of the inactive bank failed */
    fw_error_VERIFY,            /* install: the copy in the inactive bank differs */
    fw_error_STATE,             /* apply or rollback: the machine is not OFF or INTERLOCK */
    fw_error_NO_ROLLBACK,       /* rollback: the inactive bank has no known good image */
    fw_error_dummy = 0x7FFFFFFF
} fw_error_t;

/* Download protocol (TCP, FW_UPDATE_PORT). The host sends the 64-byte header,
 * then the payload as a byte stream. The board replies with 8-byte records. */
typedef enum
{
    fw_reply_HEADER   = 1,      /* header checked: code 0 = accepted, value = length */
    fw_reply_PROGRESS = 2,      /* code 0, value = bytes staged */
    fw_reply_DONE     = 3       /* code 0 = staged, value = CRC; else the error, value = bytes staged */
} fw_reply_kind_t;

typedef struct __attribute__((packed))
{
    uint16_t kind;              /* fw_reply_kind_t */
    uint16_t code;              /* fw_error_t, 0 = OK */
    uint32_t value;
} fw_reply_t;

_Static_assert(sizeof(fw_reply_t) == 8, "fw_reply_t must be 8 bytes");

/* Update record: an A/B pair in the QSPI (ab_record.c). The bank arrays are
 * indexed by the physical bank: 0 = bank 1, 1 = bank 2. */
typedef struct
{
    uint32_t state;             /* fw_state_t */
    uint32_t staged_version;    /* image in the NEW slot */
    uint32_t staged_length;
    uint32_t staged_crc32;
    uint32_t bank_version[2];   /* image in each physical bank, 0 = unknown */
    uint32_t bank_length[2];
    uint32_t bank_crc32[2];
    uint32_t last_result;       /* fw_state_t of the last install or rollback */
    uint32_t last_error;        /* error code of the last failure, 0 = none */
    uint32_t swap_kind;         /* state SWAPPING: 0 = install, 1 = rollback */
    uint32_t swap_target;       /* state SWAPPING: index of the bank that must run after the swap */
    uint32_t return_state;      /* state SWAPPING: the state if the swap did not happen */
} fw_record_t;

/* bank_length[] and bank_crc[] always cover sectors 0-6 of the bank
 * (FW_IMAGE_MAX_LENGTH): the image and the erased rest. Thus the CRC of a
 * bank can be checked again without the length of the image in it. */

#endif /* FW_IMAGE_H_ */
