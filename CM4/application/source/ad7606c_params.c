/*
 * ad7606c_params.c
 *
 * The AD7606_* datastream parameters <-> ad7606c_settings_t. See ad7606c_params.h.
 */

#include "ad7606c_params.h"
#include "ana18b.h"

#include "FreeRTOS.h"
#include "task.h"

#include "shared_data.h"

static void settings_to_params(const ad7606c_settings_t *s, ds_parameters_t *pars)
{
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        pars->byName.AD7606_RANGE[ch]       = s->range[ch];
        pars->byName.AD7606_GAIN_TRIM[ch]   = s->gain[ch];
        pars->byName.AD7606_OFFSET_TRIM[ch] = s->offset[ch];
        pars->byName.AD7606_PHASE_TRIM[ch]  = s->phase[ch];
        pars->byName.AD7606_DIAG_MUX[ch]    = s->diag_mux[ch];
    }
    pars->byName.AD7606_BANDWIDTH           = s->bandwidth;
    pars->byName.AD7606_OSR                 = s->osr;
    pars->byName.AD7606_OS_PAD              = s->os_pad;
    pars->byName.AD7606_DIAG_ENABLE         = s->digital_diag_enable;
    pars->byName.AD7606_OPEN_DETECT_ENABLE  = s->open_detect_enable;
    pars->byName.AD7606_OPEN_DETECT_QUEUE   = s->open_detect_queue;
    pars->byName.AD7606_OV_UV_ENABLE        = s->ov_uv_diag_enable;
}

void ad7606c_params_set_defaults(ds_parameters_t *pars)
{
    static const ad7606c_settings_t defaults = AD7606C_SETTINGS_DEFAULT;

    settings_to_params(&defaults, pars);
}

void ad7606c_params_to_settings(const ds_parameters_t *pars, ad7606c_settings_t *s)
{
    for (uint32_t ch = 0; ch < AD7606C_CHANNELS; ch++)
    {
        s->range[ch]    = pars->byName.AD7606_RANGE[ch];
        s->gain[ch]     = pars->byName.AD7606_GAIN_TRIM[ch];
        s->offset[ch]   = pars->byName.AD7606_OFFSET_TRIM[ch];
        s->phase[ch]    = pars->byName.AD7606_PHASE_TRIM[ch];
        s->diag_mux[ch] = pars->byName.AD7606_DIAG_MUX[ch];
    }
    s->bandwidth           = pars->byName.AD7606_BANDWIDTH;
    s->osr                 = pars->byName.AD7606_OSR;
    s->os_pad              = pars->byName.AD7606_OS_PAD;
    s->digital_diag_enable = pars->byName.AD7606_DIAG_ENABLE;
    s->open_detect_enable  = pars->byName.AD7606_OPEN_DETECT_ENABLE;
    s->open_detect_queue   = pars->byName.AD7606_OPEN_DETECT_QUEUE;
    s->ov_uv_diag_enable   = pars->byName.AD7606_OV_UV_ENABLE;
}

bool ad7606c_params_valid(void)
{
    ad7606c_settings_t settings;

    ad7606c_params_to_settings(&PARS, &settings);
    return ad7606c_validate(&settings) == 0u;
}

bool ad7606c_request_configure(uint32_t *request)
{
    ad7606c_settings_t settings;

    if (SHARED.adc_config_request != SHARED.adc_config_handled)
    {
        return false;
    }

    ad7606c_params_to_settings(&PARS, &settings);
    if (ad7606c_validate(&settings) != 0u)
    {
        return false;
    }

    // Input switches first (spec adc_input_range, IR3): a channel that goes to
    // a single-ended code gets ADCx- on AGND before the chip changes. A
    // channel that goes to a differential code stays on AGND until CM7 has
    // applied the code; ana18b_service() then switches it. If the expander
    // does not apply it (I2C fault), the request is refused.
    ana18b_request_ranges(settings.range);
    if (!ana18b_apply_switches(ANA_SWITCH_TIMEOUT_MS))
    {
        return false;
    }

    SHARED.adc_settings = settings;
    // The settings must be visible to CM7 before the request is.
    __asm volatile ("dmb 0xF" ::: "memory");
    const uint32_t next = SHARED.adc_config_request + 1u;
    SHARED.adc_config_request = next;

    if (request != NULL)
    {
        *request = next;
    }
    return true;
}

uint32_t ad7606c_wait_configured(uint32_t request, uint32_t timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();

    while (SHARED.adc_config_handled != request)
    {
        if ((xTaskGetTickCount() - start) >= pdMS_TO_TICKS(timeout_ms))
        {
            return (uint32_t)ad7606c_status_BUSY;
        }
        ana18b_delay(5u);
    }

    // adc_config_handled is written after the pass's status; pair with that.
    __asm volatile ("dmb 0xF" ::: "memory");
    return SHARED.adc_config_status;
}
