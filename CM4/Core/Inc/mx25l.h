/*
 * mx25l.h
 *
 * Macronix MX25L12833F, the Portenta H7's 16 MB QSPI NOR flash: indirect mode,
 * 1-1-1 SPI. Every wait is bounded, so a dead chip returns an error.
 * Not thread-safe: the flash store is the only user (spec R10).
 */

#ifndef MX25L_H_
#define MX25L_H_

#include <stdint.h>

#define MX25L_SIZE          0x01000000u     /* 16 MB */
#define MX25L_SECTOR_SIZE   0x1000u         /* 4 KB, the erase unit */
#define MX25L_PAGE_SIZE     0x100u          /* 256 B, the program unit */

typedef enum
{
    MX25L_OK = 0,
    MX25L_ERR_HAL,          /* the QUADSPI peripheral refused or timed out */
    MX25L_ERR_TIMEOUT,      /* the chip stayed busy past its datasheet maximum */
    MX25L_ERR_ID,           /* no chip, or not a part this driver knows */
    MX25L_ERR_PROTECT,      /* write enable or unprotect did not take */
    MX25L_ERR_PROGRAM,      /* the chip reported P_FAIL */
    MX25L_ERR_ERASE,        /* the chip reported E_FAIL */
    MX25L_ERR_ARG,          /* address/length outside the chip or misaligned */
    MX25L_ERR_OFFLINE       /* mx25l_init() has not succeeded */
} mx25l_result_t;

/* QUADSPI and chip bring-up: reset (from SPI or QPI mode), ID check, QE set,
 * block protection cleared. Call once, before the scheduler. */
mx25l_result_t mx25l_init(void);

mx25l_result_t mx25l_read(uint32_t addr, void *dst, uint32_t len);

/* Programs any length; splits at page boundaries. The range must be erased. */
mx25l_result_t mx25l_program(uint32_t addr, const void *src, uint32_t len);

/* Erases the 4 KB sector at `addr` (sector aligned). */
mx25l_result_t mx25l_erase_sector(uint32_t addr);

/* JEDEC ID from the last init, 0xMMTTDD (manufacturer, type, density). */
uint32_t mx25l_jedec_id(void);

/* Result of the last mx25l_init(). */
mx25l_result_t mx25l_status(void);

#ifdef MX25L_SELFTEST
/* Erases, programs and reads back the sector at `addr`, then checks that a
 * bad address is refused. Destroys that sector's contents. The result is also
 * kept in mx25l_selftest_result for the console. */
mx25l_result_t mx25l_selftest(uint32_t addr);
extern volatile mx25l_result_t mx25l_selftest_result;
#endif

#endif /* MX25L_H_ */
