/*
 * mx25l.c
 *
 * Macronix MX25L12833F over QUADSPI, plain 1-1-1 SPI (records are small, so
 * the simplest bus mode wins). Numbers: datasheet PM2517 rev 1.0.
 */

#include "mx25l.h"

#include <stdbool.h>
#include <string.h>

#include "stm32h7xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "application_config.h"     // MX25L_FORCE_OFFLINE (test builds)

/* Commands */
#define CMD_READ        0x03u   /* read, no dummy cycles, up to 50 MHz */
#define CMD_PP          0x02u   /* page program */
#define CMD_SE          0x20u   /* 4 KB sector erase */
#define CMD_WREN        0x06u
#define CMD_RDSR        0x05u
#define CMD_WRSR        0x01u   /* one data byte = status register only */
#define CMD_RDSCUR      0x2Bu   /* security register: P_FAIL, E_FAIL, WPSEL */
#define CMD_GBULK       0x98u   /* gang block unlock (individual protection mode) */
#define CMD_RDID        0x9Fu
#define CMD_RSTEN       0x66u
#define CMD_RST         0x99u

/* Status register */
#define SR_WIP          0x01u
#define SR_WEL          0x02u
#define SR_BP_MASK      0x3Cu   /* BP0-BP3 */
#define SR_QE           0x40u
#define SR_SRWD         0x80u

/* Security register */
#define SCUR_P_FAIL     0x20u
#define SCUR_E_FAIL     0x40u
#define SCUR_WPSEL      0x80u

/* Timeouts: datasheet maximum with margin */
#define T_PP_MS         5u      /* tPP max 1.2 ms */
#define T_SE_MS         500u    /* tSE max 120 ms */
#define T_W_MS          200u    /* tW max 40 ms */
#define T_RESET_MS      150u    /* tREADY2 max 100 ms (reset during chip erase) */
#define T_HAL_MS        100u    /* one QUADSPI command or data phase */

#define SCLK_MAX_HZ     30000000u   /* well under fR = 50 MHz for CMD_READ */
#define KERNEL_WORST_HZ 480000000u  /* used when the QSPI clock source is not HCLK3 */

/* Parts this driver accepts (RDID: manufacturer, type, density) */
static const uint32_t KNOWN_IDS[] = { 0xC22018u /* MX25L12833F */ };

static QSPI_HandleTypeDef m_qspi;
static uint32_t           m_id;
static mx25l_result_t     m_status = MX25L_ERR_OFFLINE;

/* ------------------------------------------------------------------------ */

static void sleep_1ms(void)
{
    // Before the scheduler there is no task to yield to.
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
    {
        vTaskDelay(1);
    }
    else
    {
        HAL_Delay(1);
    }
}

/* A command with only the instruction phase set; callers add the rest. */
static QSPI_CommandTypeDef command(uint8_t instruction, uint32_t lines)
{
    QSPI_CommandTypeDef c = { 0 };
    c.Instruction       = instruction;
    c.InstructionMode   = lines;
    c.AddressMode       = QSPI_ADDRESS_NONE;
    c.AddressSize       = QSPI_ADDRESS_24_BITS;
    c.AlternateByteMode = QSPI_ALTERNATE_BYTES_NONE;
    c.DataMode          = QSPI_DATA_NONE;
    c.DdrMode           = QSPI_DDR_MODE_DISABLE;
    c.DdrHoldHalfCycle  = QSPI_DDR_HHC_ANALOG_DELAY;
    c.SIOOMode          = QSPI_SIOO_INST_EVERY_CMD;
    return c;
}

static mx25l_result_t send(uint8_t instruction, uint32_t lines)
{
    QSPI_CommandTypeDef c = command(instruction, lines);
    return (HAL_QSPI_Command(&m_qspi, &c, T_HAL_MS) == HAL_OK) ? MX25L_OK : MX25L_ERR_HAL;
}

/* Instruction, optional 24-bit address, then `len` bytes in or out. */
static mx25l_result_t transfer(uint8_t instruction, bool addressed, uint32_t addr,
                               uint8_t *data, uint32_t len, bool write)
{
    QSPI_CommandTypeDef c = command(instruction, QSPI_INSTRUCTION_1_LINE);
    if (addressed)
    {
        c.AddressMode = QSPI_ADDRESS_1_LINE;
        c.Address     = addr;
    }
    c.DataMode = QSPI_DATA_1_LINE;
    c.NbData   = len;

    if (HAL_QSPI_Command(&m_qspi, &c, T_HAL_MS) != HAL_OK)
    {
        return MX25L_ERR_HAL;
    }
    const HAL_StatusTypeDef s = write ? HAL_QSPI_Transmit(&m_qspi, data, T_HAL_MS)
                                      : HAL_QSPI_Receive(&m_qspi, data, T_HAL_MS);
    return (s == HAL_OK) ? MX25L_OK : MX25L_ERR_HAL;
}

static mx25l_result_t read_reg(uint8_t instruction, uint8_t *value)
{
    return transfer(instruction, false, 0u, value, 1u, false);
}

/* Poll WIP until clear: busy for the first 2 ms (a page program takes ~0.3 ms),
 * then sleep 1 ms between polls. */
static mx25l_result_t wait_ready(uint32_t timeout_ms)
{
    const uint32_t start = HAL_GetTick();
    for (;;)
    {
        uint8_t sr;
        if (read_reg(CMD_RDSR, &sr) != MX25L_OK)
        {
            return MX25L_ERR_HAL;
        }
        if ((sr & SR_WIP) == 0u)
        {
            return MX25L_OK;
        }
        const uint32_t elapsed = HAL_GetTick() - start;
        if (elapsed > timeout_ms)
        {
            return MX25L_ERR_TIMEOUT;
        }
        if (elapsed >= 2u)
        {
            sleep_1ms();
        }
    }
}

/* WREN, then check the latch took (it does not on a protected chip). */
static mx25l_result_t write_enable(void)
{
    uint8_t sr;
    if ((send(CMD_WREN, QSPI_INSTRUCTION_1_LINE) != MX25L_OK) || (read_reg(CMD_RDSR, &sr) != MX25L_OK))
    {
        return MX25L_ERR_HAL;
    }
    return (sr & SR_WEL) ? MX25L_OK : MX25L_ERR_PROTECT;
}

/* After a program or erase: wait, then read the chip's pass/fail flag. */
static mx25l_result_t finish(uint32_t timeout_ms, uint8_t fail_flag, mx25l_result_t fail_code)
{
    uint8_t scur;
    mx25l_result_t r = wait_ready(timeout_ms);
    if (r != MX25L_OK)
    {
        return r;
    }
    if (read_reg(CMD_RDSCUR, &scur) != MX25L_OK)
    {
        return MX25L_ERR_HAL;
    }
    return (scur & fail_flag) ? fail_code : MX25L_OK;
}

static bool in_range(uint32_t addr, uint32_t len)
{
    return (addr < MX25L_SIZE) && (len <= MX25L_SIZE - addr);
}

/* ------------------------------------------------------------------------ */

static uint32_t prescaler(void)
{
    // HCLK3 is the reset default; for any other source assume the H7 maximum.
    const uint32_t kernel = (__HAL_RCC_GET_QSPI_SOURCE() == RCC_QSPICLKSOURCE_D1HCLK)
                          ? HAL_RCC_GetHCLKFreq() : KERNEL_WORST_HZ;
    // SCLK = kernel / (prescaler + 1), never above the maximum.
    const uint32_t divider = (kernel + SCLK_MAX_HZ - 1u) / SCLK_MAX_HZ;
    return (divider > 256u) ? 255u : divider - 1u;
}

/* Reset the chip from QPI or SPI mode (a warm MCU reset leaves it as it was,
 * possibly mid-erase). Each sequence is ignored in the other mode; no polling
 * in between, since polling in the wrong mode would fail. */
static mx25l_result_t reset_chip(void)
{
    const uint32_t modes[] = { QSPI_INSTRUCTION_4_LINES, QSPI_INSTRUCTION_1_LINE };
    for (uint32_t i = 0u; i < 2u; i++)
    {
        if ((send(CMD_RSTEN, modes[i]) != MX25L_OK) || (send(CMD_RST, modes[i]) != MX25L_OK))
        {
            return MX25L_ERR_HAL;
        }
    }
    sleep_1ms();                    // tREADY1 is 35 us; an interrupted erase is covered by WIP
    return wait_ready(T_RESET_MS);
}

/* Leave the chip writable with QE = 1. With QE = 0 the 8-pad package uses IO2
 * as WP# and IO3 as RESET#, which 1-line mode leaves undriven. QE and BP are
 * non-volatile, so this writes only once per chip. */
static mx25l_result_t setup_chip(void)
{
    uint8_t sr, scur;
    mx25l_result_t r;

    if ((read_reg(CMD_RDSR, &sr) != MX25L_OK) || (read_reg(CMD_RDSCUR, &scur) != MX25L_OK))
    {
        return MX25L_ERR_HAL;
    }

    // Individual sector protection (WPSEL is OTP): every block starts locked.
    if (scur & SCUR_WPSEL)
    {
        if (((r = write_enable()) != MX25L_OK) || ((r = send(CMD_GBULK, QSPI_INSTRUCTION_1_LINE)) != MX25L_OK) ||
            ((r = wait_ready(T_W_MS)) != MX25L_OK))
        {
            return r;
        }
    }

    // Status register: QE set, no block protection, no write-protect lock.
    if ((sr & (SR_QE | SR_BP_MASK | SR_SRWD)) != SR_QE)
    {
        uint8_t value = SR_QE;
        if (((r = write_enable()) != MX25L_OK) || ((r = transfer(CMD_WRSR, false, 0u, &value, 1u, true)) != MX25L_OK) ||
            ((r = wait_ready(T_W_MS)) != MX25L_OK))
        {
            return r;
        }
        if (read_reg(CMD_RDSR, &sr) != MX25L_OK)
        {
            return MX25L_ERR_HAL;
        }
        if ((sr & (SR_QE | SR_BP_MASK | SR_SRWD)) != SR_QE)
        {
            return MX25L_ERR_PROTECT;
        }
    }
    return MX25L_OK;
}

mx25l_result_t mx25l_init(void)
{
    uint8_t id[3];

#ifdef MX25L_FORCE_OFFLINE
    // T7 test build: behave as if the chip does not answer.
    return (m_status = MX25L_ERR_OFFLINE);
#endif

    // Reset the peripheral: it may still be memory-mapped from before a warm reset.
    __HAL_RCC_QSPI_CLK_ENABLE();
    __HAL_RCC_QSPI_FORCE_RESET();
    __HAL_RCC_QSPI_RELEASE_RESET();

    m_qspi.Instance                = QUADSPI;
    m_qspi.Init.ClockPrescaler     = prescaler();
    m_qspi.Init.FifoThreshold      = 4u;
    m_qspi.Init.SampleShifting     = QSPI_SAMPLE_SHIFTING_NONE;
    m_qspi.Init.FlashSize          = 23u;                       // 2^(23+1) = 16 MB
    m_qspi.Init.ChipSelectHighTime = QSPI_CS_HIGH_TIME_2_CYCLE; // >= 30 ns between commands
    m_qspi.Init.ClockMode          = QSPI_CLOCK_MODE_0;
    m_qspi.Init.FlashID            = QSPI_FLASH_ID_1;
    m_qspi.Init.DualFlash          = QSPI_DUALFLASH_DISABLE;

    m_status = MX25L_ERR_HAL;
    if (HAL_QSPI_Init(&m_qspi) != HAL_OK)
    {
        return m_status;
    }
    if ((m_status = reset_chip()) != MX25L_OK)
    {
        return m_status;
    }

    if (transfer(CMD_RDID, false, 0u, id, sizeof(id), false) != MX25L_OK)
    {
        return (m_status = MX25L_ERR_HAL);
    }
    m_id = ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2];

    // Only parts whose commands and timings match this driver.
    m_status = MX25L_ERR_ID;
    for (uint32_t i = 0u; i < sizeof(KNOWN_IDS) / sizeof(KNOWN_IDS[0]); i++)
    {
        if (m_id == KNOWN_IDS[i])
        {
            m_status = MX25L_OK;
        }
    }
    if (m_status != MX25L_OK)
    {
        return m_status;
    }

    return (m_status = setup_chip());
}

mx25l_result_t mx25l_read(uint32_t addr, void *dst, uint32_t len)
{
    if (m_status != MX25L_OK)
    {
        return MX25L_ERR_OFFLINE;
    }
    if (!in_range(addr, len))
    {
        return MX25L_ERR_ARG;
    }
    return (len == 0u) ? MX25L_OK : transfer(CMD_READ, true, addr, (uint8_t *)dst, len, false);
}

mx25l_result_t mx25l_program(uint32_t addr, const void *src, uint32_t len)
{
    const uint8_t *data = (const uint8_t *)src;

    if (m_status != MX25L_OK)
    {
        return MX25L_ERR_OFFLINE;
    }
    if (!in_range(addr, len))
    {
        return MX25L_ERR_ARG;
    }

    // One page program per page touched: a program wraps at the page end.
    while (len > 0u)
    {
        uint32_t chunk = MX25L_PAGE_SIZE - (addr % MX25L_PAGE_SIZE);
        if (chunk > len)
        {
            chunk = len;
        }

        mx25l_result_t r = write_enable();
        if (r == MX25L_OK)
        {
            r = transfer(CMD_PP, true, addr, (uint8_t *)data, chunk, true);
        }
        if (r == MX25L_OK)
        {
            r = finish(T_PP_MS, SCUR_P_FAIL, MX25L_ERR_PROGRAM);
        }
        if (r != MX25L_OK)
        {
            return r;
        }

        addr += chunk;
        data += chunk;
        len  -= chunk;
    }
    return MX25L_OK;
}

mx25l_result_t mx25l_erase_sector(uint32_t addr)
{
    if (m_status != MX25L_OK)
    {
        return MX25L_ERR_OFFLINE;
    }
    if (!in_range(addr, MX25L_SECTOR_SIZE) || (addr % MX25L_SECTOR_SIZE) != 0u)
    {
        return MX25L_ERR_ARG;
    }

    QSPI_CommandTypeDef c = command(CMD_SE, QSPI_INSTRUCTION_1_LINE);
    c.AddressMode = QSPI_ADDRESS_1_LINE;
    c.Address     = addr;

    mx25l_result_t r = write_enable();
    if (r != MX25L_OK)
    {
        return r;
    }
    if (HAL_QSPI_Command(&m_qspi, &c, T_HAL_MS) != HAL_OK)
    {
        return MX25L_ERR_HAL;
    }
    return finish(T_SE_MS, SCUR_E_FAIL, MX25L_ERR_ERASE);
}

uint32_t mx25l_jedec_id(void)
{
    return m_id;
}

mx25l_result_t mx25l_status(void)
{
    return m_status;
}

/* ------------------------------------------------------------------------ */

/* Called by HAL_QSPI_Init(): Portenta H7 QUADSPI bank 1 pins. Pull-ups on CS,
 * IO2 and IO3 keep the chip deselected and WP#/RESET# inactive until set up. */
void HAL_QSPI_MspInit(QSPI_HandleTypeDef *hqspi)
{
    GPIO_InitTypeDef g = { 0 };

    if (hqspi->Instance != QUADSPI)
    {
        return;
    }

    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();

    g.Mode  = GPIO_MODE_AF_PP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;

    g.Pull      = GPIO_NOPULL;                      // CLK PF10, IO0 PD11, IO1 PD12
    g.Alternate = GPIO_AF9_QUADSPI;
    g.Pin       = GPIO_PIN_10;
    HAL_GPIO_Init(GPIOF, &g);
    g.Pin       = GPIO_PIN_11 | GPIO_PIN_12;
    HAL_GPIO_Init(GPIOD, &g);

    g.Pull      = GPIO_PULLUP;                      // IO2 PF7, IO3 PD13, NCS PG6
    g.Pin       = GPIO_PIN_7;
    HAL_GPIO_Init(GPIOF, &g);
    g.Pin       = GPIO_PIN_13;
    HAL_GPIO_Init(GPIOD, &g);
    g.Alternate = GPIO_AF10_QUADSPI;
    g.Pin       = GPIO_PIN_6;
    HAL_GPIO_Init(GPIOG, &g);
}

/* ------------------------------------------------------------------------ */

#ifdef MX25L_SELFTEST
volatile mx25l_result_t mx25l_selftest_result = MX25L_ERR_OFFLINE;

static mx25l_result_t selftest(uint32_t addr)
{
    static uint8_t buf[MX25L_PAGE_SIZE];
    static uint8_t pattern[600];
    mx25l_result_t r;

    // Erase, then every byte of the sector must read 0xFF.
    if ((r = mx25l_erase_sector(addr)) != MX25L_OK)
    {
        return r;
    }
    for (uint32_t off = 0u; off < MX25L_SECTOR_SIZE; off += sizeof(buf))
    {
        if ((r = mx25l_read(addr + off, buf, sizeof(buf))) != MX25L_OK)
        {
            return r;
        }
        for (uint32_t i = 0u; i < sizeof(buf); i++)
        {
            if (buf[i] != 0xFFu)
            {
                return MX25L_ERR_ERASE;
            }
        }
    }

    // 600 bytes from offset 100: crosses two page boundaries.
    for (uint32_t i = 0u; i < sizeof(pattern); i++)
    {
        pattern[i] = (uint8_t)(i * 7u + 3u);
    }
    if ((r = mx25l_program(addr + 100u, pattern, sizeof(pattern))) != MX25L_OK)
    {
        return r;
    }
    for (uint32_t off = 0u; off < sizeof(pattern); off += sizeof(buf))
    {
        const uint32_t n = (sizeof(pattern) - off < sizeof(buf)) ? sizeof(pattern) - off : sizeof(buf);
        if ((r = mx25l_read(addr + 100u + off, buf, n)) != MX25L_OK)
        {
            return r;
        }
        if (memcmp(buf, &pattern[off], n) != 0)
        {
            return MX25L_ERR_PROGRAM;
        }
    }

    // Bad addresses are refused, not sent to the chip.
    if ((mx25l_erase_sector(MX25L_SIZE) != MX25L_ERR_ARG) || (mx25l_erase_sector(addr + 1u) != MX25L_ERR_ARG) ||
        (mx25l_read(MX25L_SIZE - 1u, buf, 2u) != MX25L_ERR_ARG))
    {
        return MX25L_ERR_ARG;
    }

    // Leave the sector erased.
    return mx25l_erase_sector(addr);
}

mx25l_result_t mx25l_selftest(uint32_t addr)
{
    return (mx25l_selftest_result = selftest(addr));
}
#endif
