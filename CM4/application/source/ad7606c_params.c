/*
 * ad7606c_params.c
 *
 * The AD7606_* datastream parameters <-> ad7606c_settings_t. See ad7606c_params.h.
 */

#include "ad7606c_params.h"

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
