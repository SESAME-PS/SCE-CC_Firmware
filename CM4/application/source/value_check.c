/*
 * value_check.c
 *
 * Write-time checks for parameter and register values (see value_check.h).
 *
 * Three kinds of rule:
 *  - every float must be finite. A NaN never trips an interlock (comparisons
 *    with NaN are false), and a NaN gain or setpoint drives CM7's duty to its
 *    limit, because fminf/fmaxf drop the NaN;
 *  - values used as array indices or loop counts must stay in range;
 *  - the setpoint must stay in the range that the operator selected
 *    (V_PS_SETPOINT_MIN to V_PS_SETPOINT_MAX, spec ps_task, PT15).
 * The limits themselves have no maximum here: the operator selects them for
 * the supply and the load.
 *
 * Timebase and AD7606C settings are not checked: CM7 validates them where they
 * are applied (timebase_derive(), ad7606c_validate()).
 */

#include "value_check.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "application_config.h"
#include "adc_store.h"
#include "ana_board.h"
#include "dsParameters.h"
#include "dsRegisters.h"

/* Word index of a field, and the number of words it spans (arrays). */
#define PAR_WORD(field)   ((uint16_t)(offsetof(ds_parameter_names_t, field) / sizeof(uint32_t)))
#define REG_WORD(field)   ((uint16_t)(offsetof(ds_register_names_t, field) / sizeof(uint32_t)))
#define PAR_WORDS(field)  ((uint16_t)(sizeof(((ds_parameter_names_t *)0)->field) / sizeof(uint32_t)))
#define REG_WORDS(field)  ((uint16_t)(sizeof(((ds_register_names_t *)0)->field) / sizeof(uint32_t)))

/* A run of consecutive float words. */
typedef struct
{
    uint16_t first;
    uint16_t count;
} float_span_t;

/*
 * Every float field of the generated headers (ds_sce2_cc_parameters.h,
 * ds_sce2_cc_registers.h) that can be written. Spans are built from field
 * names, so a field that moves keeps its check, but A NEW FLOAT FIELD MUST BE
 * ADDED HERE or it goes unchecked. Read-only registers are left out: the
 * library refuses writes to them before asking.
 */
static const float_span_t m_par_floats[] = {
    // I_PS_MAX .. RESISTANCE_LOW_INTERLOCK_VAL: 16 consecutive floats
    { PAR_WORD(I_PS_MAX),          (uint16_t)(PAR_WORD(RESISTANCE_LOW_INTERLOCK_VAL) - PAR_WORD(I_PS_MAX) + 1u) },
    { PAR_WORD(ADC_OFFSET),        PAR_WORDS(ADC_OFFSET) },
    { PAR_WORD(ADC_GAIN),          PAR_WORDS(ADC_GAIN) },
    { PAR_WORD(FILTER_COEFFS),     PAR_WORDS(FILTER_COEFFS) },
    { PAR_WORD(ADC_CAL_REFERENCE), PAR_WORDS(ADC_CAL_REFERENCE) },
    // DC_LINK_LOW_WARNING_VAL .. V_PS_SIGNAL_TOLERANCE: 12 consecutive floats
    { PAR_WORD(DC_LINK_LOW_WARNING_VAL), (uint16_t)(PAR_WORD(V_PS_SIGNAL_TOLERANCE) - PAR_WORD(DC_LINK_LOW_WARNING_VAL) + 1u) },
};

static const float_span_t m_reg_floats[] = {
    { REG_WORD(V_PS_SETPOINT),           REG_WORDS(V_PS_SETPOINT) },
    { REG_WORD(DAC_SETPOINT),            REG_WORDS(DAC_SETPOINT) },
    // WAVEFORM_AMPLITUDE .. WAVEFORM_PHASE
    { REG_WORD(WAVEFORM_AMPLITUDE),      (uint16_t)(REG_WORD(WAVEFORM_PHASE) - REG_WORD(WAVEFORM_AMPLITUDE) + 1u) },
    { REG_WORD(OSCILLOSCOPE_TRIG_LEVEL), REG_WORDS(OSCILLOSCOPE_TRIG_LEVEL) },
};

/* True if `address` falls in one of `spans`. */
static bool in_spans(const float_span_t *spans, size_t n, uint16_t address)
{
    for (size_t i = 0; i < n; i++)
    {
        if ((address >= spans[i].first) && (address < (uint16_t)(spans[i].first + spans[i].count)))
        {
            return true;
        }
    }
    return false;
}

/* The raw 32 bits as a float, without breaking strict aliasing. */
static float as_float(uint32_t value)
{
    float f;
    memcpy(&f, &value, sizeof(f));
    return f;
}

bool value_check_setpoint(float volts)
{
    // An infinite limit is not possible: a parameter write must be finite.
    return (volts >= PARS.byName.V_PS_SETPOINT_MIN) && (volts <= PARS.byName.V_PS_SETPOINT_MAX);
}

bool value_check_parameter(uint16_t address, uint32_t value)
{
    // Too short gives false interlocks, too long hides a missing board. The
    // comparison is false for a value that is not a number.
    if (address == PAR_WORD(ANA_FAULT_TIME))
    {
        return (as_float(value) >= ANA_FAULT_TIME_MIN_S) && (as_float(value) <= ANA_FAULT_TIME_MAX_S);
    }

    // Floats: finite only.
    if (in_spans(m_par_floats, sizeof(m_par_floats) / sizeof(m_par_floats[0]), address))
    {
        return isfinite(as_float(value));
    }

    // ADC channels that index the ADC store rows, logger_buff, ADC_OFFSET and ADC_GAIN
    // (ADC.c read_ADC, logger.c). The DAC*_FB channels are unused.
    if ((address == PAR_WORD(I_PS_ADC_CH)) ||
        (address == PAR_WORD(V_PS_ADC_CH)) ||
        (address == PAR_WORD(I_GUN_ADC_CH)))
    {
        return value < ADC_CHANNELS;
    }

    // read_ADC() divides by it and walks that many rows of the live ring
    // (the reader window, ADC_STORE_READER_ROWS).
    if (address == PAR_WORD(ADC_AVERAGE_SAMPLES))
    {
        return (value >= 1u) && (value <= ADC_STORE_READER_ROWS);
    }

    return true;
}

bool value_check_register(uint16_t address, uint32_t value)
{
    // The live setpoint: in its range. False for a value that is not a number.
    if (address == REG_WORD(V_PS_SETPOINT))
    {
        return value_check_setpoint(as_float(value));
    }

    // Floats: finite only. No integer register needs a range check here.
    if (in_spans(m_reg_floats, sizeof(m_reg_floats) / sizeof(m_reg_floats[0]), address))
    {
        return isfinite(as_float(value));
    }

    return true;
}
