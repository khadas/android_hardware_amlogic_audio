/*
 * Copyright (C) 2026 Amlogic Corporation.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/**
 * surround_layout.c
 *
 * 18 preset layout definitions and layout validation helpers.
 */

#include "surround_layout.h"

int sdec_layout_validate(const SDEC_LayoutDesc *layout)
{
    return layout && layout->count >= 1 && layout->count <= SDEC_MAX_CHANNELS;
}

int sdec_layout_has_role(const SDEC_LayoutDesc *layout, SDEC_ChannelRole role)
{
    int i;

    if (!layout || role == SDEC_ROLE_NONE)
        return 0;

    for (i = 0; i < layout->count; i++) {
        if (layout->roles[i] == role)
            return 1;
    }
    return 0;
}

static SDEC_Error layout_fill_bed_51(SDEC_LayoutDesc *desc, SDEC_Layout id)
{
    desc->layout_id = id;
    desc->count = 6;
    desc->roles[0] = SDEC_ROLE_FL;
    desc->roles[1] = SDEC_ROLE_FR;
    desc->roles[2] = SDEC_ROLE_FC;
    desc->roles[3] = SDEC_ROLE_LFE;
    desc->roles[4] = SDEC_ROLE_SL;
    desc->roles[5] = SDEC_ROLE_SR;
    return SDEC_OK;
}

static SDEC_Error layout_fill_bed_71(SDEC_LayoutDesc *desc, SDEC_Layout id)
{
    SDEC_Error err = layout_fill_bed_51(desc, id);
    if (err != SDEC_OK)
        return err;
    desc->count = 8;
    desc->roles[6] = SDEC_ROLE_RL;
    desc->roles[7] = SDEC_ROLE_RR;
    return SDEC_OK;
}

SDEC_Error surround_decoder_layout_from_preset(SDEC_Layout layout,
                                                 SDEC_LayoutDesc *desc_out)
{
    if (!desc_out)
        return SDEC_ERR_NULL;

    desc_out->layout_id = layout;

    switch (layout) {
    case SDEC_LAYOUT_MONO:
        desc_out->count = 1;
        desc_out->roles[0] = SDEC_ROLE_MONO;
        break;

    case SDEC_LAYOUT_STEREO:
        desc_out->count = 2;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        break;

    case SDEC_LAYOUT_21:
        desc_out->count = 3;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_LFE;
        break;

    case SDEC_LAYOUT_30:
        desc_out->count = 3;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_FC;
        break;

    case SDEC_LAYOUT_31:
        desc_out->count = 4;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_FC;
        desc_out->roles[3] = SDEC_ROLE_LFE;
        break;

    case SDEC_LAYOUT_40:
        desc_out->count = 4;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_SL;
        desc_out->roles[3] = SDEC_ROLE_SR;
        break;

    case SDEC_LAYOUT_41:
        desc_out->count = 5;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_SL;
        desc_out->roles[3] = SDEC_ROLE_SR;
        desc_out->roles[4] = SDEC_ROLE_LFE;
        break;

    case SDEC_LAYOUT_50:
        desc_out->count = 5;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_FC;
        desc_out->roles[3] = SDEC_ROLE_SL;
        desc_out->roles[4] = SDEC_ROLE_SR;
        break;

    case SDEC_LAYOUT_51:
        return layout_fill_bed_51(desc_out, layout);

    case SDEC_LAYOUT_60:
        desc_out->count = 6;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_FC;
        desc_out->roles[3] = SDEC_ROLE_SL;
        desc_out->roles[4] = SDEC_ROLE_SR;
        desc_out->roles[5] = SDEC_ROLE_BC;
        break;

    case SDEC_LAYOUT_61:
        desc_out->count = 7;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_FC;
        desc_out->roles[3] = SDEC_ROLE_LFE;
        desc_out->roles[4] = SDEC_ROLE_SL;
        desc_out->roles[5] = SDEC_ROLE_SR;
        desc_out->roles[6] = SDEC_ROLE_BC;
        break;

    case SDEC_LAYOUT_70:
        desc_out->count = 7;
        desc_out->roles[0] = SDEC_ROLE_FL;
        desc_out->roles[1] = SDEC_ROLE_FR;
        desc_out->roles[2] = SDEC_ROLE_FC;
        desc_out->roles[3] = SDEC_ROLE_SL;
        desc_out->roles[4] = SDEC_ROLE_SR;
        desc_out->roles[5] = SDEC_ROLE_RL;
        desc_out->roles[6] = SDEC_ROLE_RR;
        break;

    case SDEC_LAYOUT_71:
        return layout_fill_bed_71(desc_out, layout);

    case SDEC_LAYOUT_512:
        layout_fill_bed_51(desc_out, layout);
        desc_out->count = 8;
        desc_out->roles[6] = SDEC_ROLE_TFL;
        desc_out->roles[7] = SDEC_ROLE_TFR;
        break;

    case SDEC_LAYOUT_514:
        layout_fill_bed_51(desc_out, layout);
        desc_out->count = 10;
        desc_out->roles[6] = SDEC_ROLE_TFL;
        desc_out->roles[7] = SDEC_ROLE_TFR;
        desc_out->roles[8] = SDEC_ROLE_TRL;
        desc_out->roles[9] = SDEC_ROLE_TRR;
        break;

    case SDEC_LAYOUT_712:
        layout_fill_bed_71(desc_out, layout);
        desc_out->count = 10;
        desc_out->roles[8] = SDEC_ROLE_TFL;
        desc_out->roles[9] = SDEC_ROLE_TFR;
        break;

    case SDEC_LAYOUT_714:
        layout_fill_bed_71(desc_out, layout);
        desc_out->count = 12;
        desc_out->roles[8]  = SDEC_ROLE_TFL;
        desc_out->roles[9]  = SDEC_ROLE_TFR;
        desc_out->roles[10] = SDEC_ROLE_TRL;
        desc_out->roles[11] = SDEC_ROLE_TRR;
        break;

    default:
        return SDEC_ERR_PARAM;
    }

    return SDEC_OK;
}

int surround_decoder_layout_channel_count(SDEC_Layout layout)
{
    SDEC_LayoutDesc desc;
    if (surround_decoder_layout_from_preset(layout, &desc) != SDEC_OK)
        return 0;
    return desc.count;
}

SDEC_Error surround_decoder_config_from_presets(SDEC_Layout in_layout,
                                                  SDEC_Layout out_layout,
                                                  int block_size,
                                                  SDEC_Config *cfg_out)
{
    SDEC_Error err;

    if (!cfg_out)
        return SDEC_ERR_NULL;
    if (block_size <= 0)
        return SDEC_ERR_PARAM;

    err = surround_decoder_layout_from_preset(in_layout, &cfg_out->in_layout);
    if (err != SDEC_OK)
        return err;
    err = surround_decoder_layout_from_preset(out_layout, &cfg_out->out_layout);
    if (err != SDEC_OK)
        return err;

    cfg_out->block_size = block_size;
    cfg_out->lfe_downmix_gain = 0.f;
    cfg_out->custom_matrix = NULL;
    return SDEC_OK;
}
