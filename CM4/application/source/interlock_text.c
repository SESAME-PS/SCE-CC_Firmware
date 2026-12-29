/*
 * interlock_text.c
 *
 * The interlocks and the warnings as text (spec interlock_print).
 * See interlock_text.h.
 */

#include "interlock_text.h"

#include <stdint.h>

#include "apptypes.h"
#include "dsParameters.h"
#include "dsRegisters.h"
#include "rtc_time.h"
#include "printf.h"

typedef struct
{
    uint32_t    bit;    /* one bit of apptypes.h */
    const char *name;
} bit_name_t;

/* The one table of names in the firmware. The names are the same as in the
 * DSHub profile (Documents_Tools/dshub/sce2_profile.rs). Add each new bit of
 * apptypes.h here, then run Documents_Tools/test_scripts/check_bit_names.py. */
static const bit_name_t m_interlock_names[] = {
    { EXTERNAL_INTERLOCK_BIT,         "External" },
    { I_PS_INTERLOCK_BIT,             "I_PS over-current" },
    { V_PS_INTERLOCK_BIT,             "V_PS over-voltage" },
    { PS_PS_FAULT_INTERLOCK_BIT,      "PS fault" },
    { SOFT_INTERLOCK_BIT,             "Soft interlock" },
    { ANA_BOARD_INTERLOCK_BIT,        "ANA board" },
    { ADC_STOPPED_INTERLOCK_BIT,      "ADC readings stopped" },
    { ADC_SETUP_INTERLOCK_BIT,        "ADC setup" },
    { MEAS_INVALID_INTERLOCK_BIT,     "Measurement invalid" },
    { DC_LINK_LOW_INTERLOCK_BIT,      "DC link low" },
    { DC_LINK_HIGH_INTERLOCK_BIT,     "DC link high" },
    { ANA_TEMP_INTERLOCK_BIT,         "ANA board temperature" },
    { CM7_STOPPED_INTERLOCK_BIT,      "CM7 stopped" },
    { CM4_STOPPED_INTERLOCK_BIT,      "CM4 stopped" },
    { DEFAULT_PARAMS_INTERLOCK_BIT,   "Default parameters" },
    { SIGNAL_INTERLOCK_BIT,           "V_PS signal" },
};

static const bit_name_t m_warning_names[] = {
    { PARAMS_RESTORED_WARNING_BIT,    "Params restored" },
    { PARAMS_DEFAULTS_WARNING_BIT,    "Params defaults" },
    { PARAMS_STORE_FAULT_WARNING_BIT, "Params store fault" },
    { ANA_I2C_WARNING_BIT,            "ANA board I2C" },
    { FW_UPDATE_WARNING_BIT,          "Firmware install" },
    { CRASH_RECORD_WARNING_BIT,       "Crash at last run" },
    { MALLOC_FAILED_WARNING_BIT,      "Malloc failed" },
    { ANA_TEMP_WARNING_BIT,           "ANA temp sensor" },
    { TIMING_REFUSED_WARNING_BIT,     "Timing refused" },
    { INTERLOCK_OFF_WARNING_BIT,      "Interlock disabled" },
    { DC_LINK_LOW_WARNING_BIT,        "DC link low" },
    { DC_LINK_HIGH_WARNING_BIT,       "DC link high" },
    { ANA_TEMP_HIGH_WARNING_BIT,      "ANA temp high" },
    { CONTROL_LOST_WARNING_BIT,       "Control client lost" },
    { SETPOINT_LIMITED_WARNING_BIT,   "Setpoint limited" },
    { PS_LIMITED_WARNING_BIT,         "Regulation limited" },
};

#define N_INTERLOCK_NAMES   (sizeof(m_interlock_names) / sizeof(m_interlock_names[0]))
#define N_WARNING_NAMES     (sizeof(m_warning_names) / sizeof(m_warning_names[0]))

/* The write position. All functions below write directly into the buffer of the
 * caller, so they need little stack. */
typedef struct
{
    char  *out;
    size_t max;
    size_t len;
} text_t;

#define TEXT_FREE(t)    (&(t)->out[(t)->len]), ((t)->max - (t)->len)

/* Add the length that snprintf() returned. A longer text was cut: stay on its
 * end character. */
static void text_advance(text_t *t, int n)
{
    if (n > 0)
    {
        const size_t left = t->max - t->len;
        t->len += ((size_t)n < left) ? (size_t)n : (left - 1u);
    }
}

static const char *find_name(const bit_name_t *names, size_t count, uint32_t bit)
{
    for (size_t i = 0; i < count; i++)
    {
        if (names[i].bit == bit)
        {
            return names[i].name;
        }
    }
    return NULL;
}

const char *interlock_name(uint32_t bit)
{
    return find_name(m_interlock_names, N_INTERLOCK_NAMES, bit);
}

const char *warning_name(uint32_t bit)
{
    return find_name(m_warning_names, N_WARNING_NAMES, bit);
}

static const char *bit_name(const bit_name_t *names, size_t count, uint32_t bit)
{
    const char *name = find_name(names, count, bit);

    return (name != NULL) ? name : "(unknown)";
}

/* One line for each set bit. A bit with no name is shown too (IP5). */
static void write_bits(text_t *t, uint32_t value, const bit_name_t *names, size_t count)
{
    for (uint32_t i = 0; i < 32u; i++)
    {
        const uint32_t bit = 1uL << i;
        if ((value & bit) != 0u)
        {
            text_advance(t, snprintf(TEXT_FREE(t), "  bit %2lu  %s\r\n", (unsigned long)i, bit_name(names, count, bit)));
        }
    }
}

/* "First:" or "Second:": the names of the interlock and its UTC time. */
static void write_order(text_t *t, const char *label, uint32_t interlock, uint32_t unix_s)
{
    text_advance(t, snprintf(TEXT_FREE(t), "%s", label));
    if (interlock == NO_INTERLOCKS)
    {
        text_advance(t, snprintf(TEXT_FREE(t), "none\r\n"));
        return;
    }
    // Normally one bit: setInterlock() gets one interlock at a time.
    for (uint32_t i = 0; i < 32u; i++)
    {
        const uint32_t bit = 1uL << i;
        if ((interlock & bit) != 0u)
        {
            text_advance(t, snprintf(TEXT_FREE(t), "%s, ", bit_name(m_interlock_names, N_INTERLOCK_NAMES, bit)));
        }
    }
    text_advance(t, rtc_time_format_iso(TEXT_FREE(t), unix_s));
    text_advance(t, snprintf(TEXT_FREE(t), "\r\n"));
}

/* The interlocks that INTERLOCKS_MASK disables. setInterlock() does not record
 * them, so they are never in INTERLOCKS. */
static void write_disabled(text_t *t, uint32_t mask)
{
    const char *separator = "";

    text_advance(t, snprintf(TEXT_FREE(t), "Disabled:   "));
    for (size_t i = 0; i < N_INTERLOCK_NAMES; i++)
    {
        if ((mask & m_interlock_names[i].bit) == 0u)
        {
            text_advance(t, snprintf(TEXT_FREE(t), "%s%s", separator, m_interlock_names[i].name));
            separator = ", ";
        }
    }
    text_advance(t, snprintf(TEXT_FREE(t), "%s\r\n", (separator[0] == '\0') ? "none" : ""));
}

size_t interlock_text_write(char *out, size_t max)
{
    if ((out == NULL) || (max == 0u))
    {
        return 0;
    }

    text_t t = { out, max, 0 };
    // One read of each value, so the hex value and its names always agree.
    const uint32_t interlocks = REGS.byName.INTERLOCKS;
    const uint32_t warnings   = REGS.byName.WARNINGS;

    out[0] = '\0';
    text_advance(&t, snprintf(TEXT_FREE(&t), "Interlocks: 0x%08lX\r\n", (unsigned long)interlocks));
    write_bits(&t, interlocks, m_interlock_names, N_INTERLOCK_NAMES);
    write_order(&t, "First:      ", REGS.byName.FIRST_INTERLOCK, REGS.byName.FIRST_INTERLOCK_TIME);
    write_order(&t, "Second:     ", REGS.byName.SECOND_INTERLOCK, REGS.byName.SECOND_INTERLOCK_TIME);
    write_disabled(&t, PARS.byName.INTERLOCKS_MASK);
    text_advance(&t, snprintf(TEXT_FREE(&t), "Warnings:   0x%08lX\r\n", (unsigned long)warnings));
    write_bits(&t, warnings, m_warning_names, N_WARNING_NAMES);

    return t.len;
}
