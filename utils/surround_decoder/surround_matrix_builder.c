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
 * surround_matrix_builder.c
 *
 * Rule-engine matrix generation: passthrough, PLII upmix, ITU/Atmos fold-down.
 */

#include "surround_matrix_builder.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define SDEC_MATRIX_NORM_THRESHOLD 1.0001f

static const float s_k_center       = 0.707106781f;
static const float s_k_surround     = 0.707106781f;
static const float s_k_height_front = 0.707106781f;
static const float s_k_height_side  = 0.500000000f;
static const float s_k_mono         = 0.707106781f;
static const float s_k_half         = 0.500000000f;

float sdec_effective_lfe_gain(float gain_linear)
{
    if (gain_linear <= 0.f)
        return SDEC_LFE_DOWNMIX_DEFAULT;
    return gain_linear;
}

void sdec_matrix_clear(float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS])
{
    memset(matrix, 0,
           (size_t)SDEC_MAX_CHANNELS * SDEC_MAX_CHANNELS * sizeof(float));
}

void sdec_matrix_normalize_rows(float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS],
                                int out_ch, int in_ch)
{
    int o, i;

    for (o = 0; o < out_ch; o++) {
        float sum_abs = 0.f;

        for (i = 0; i < in_ch; i++)
            sum_abs += fabsf(matrix[o][i]);

        if (sum_abs > SDEC_MATRIX_NORM_THRESHOLD) {
            float scale = 1.f / sum_abs;
            for (i = 0; i < in_ch; i++)
                matrix[o][i] *= scale;
        }
    }
}

static float upmix_coeff(SDEC_ChannelRole out_role, SDEC_ChannelRole in_role)
{
    switch (out_role) {
    case SDEC_ROLE_FC:
        if (in_role == SDEC_ROLE_FL || in_role == SDEC_ROLE_FR ||
            in_role == SDEC_ROLE_MONO)
            return s_k_center;
        return 0.f;

    case SDEC_ROLE_SL:
        if (in_role == SDEC_ROLE_FL)
            return s_k_center;
        if (in_role == SDEC_ROLE_FR)
            return -s_k_center;
        if (in_role == SDEC_ROLE_MONO)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_SR:
        if (in_role == SDEC_ROLE_FR)
            return s_k_center;
        if (in_role == SDEC_ROLE_FL)
            return -s_k_center;
        if (in_role == SDEC_ROLE_MONO)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_RL:
        if (in_role == SDEC_ROLE_FL)
            return s_k_height_side;
        if (in_role == SDEC_ROLE_FR)
            return -s_k_height_side;
        return 0.f;

    case SDEC_ROLE_RR:
        if (in_role == SDEC_ROLE_FR)
            return s_k_height_side;
        if (in_role == SDEC_ROLE_FL)
            return -s_k_height_side;
        return 0.f;

    case SDEC_ROLE_BC:
        if (in_role == SDEC_ROLE_FL || in_role == SDEC_ROLE_FR)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_TFL:
    case SDEC_ROLE_TFR:
    case SDEC_ROLE_TRL:
    case SDEC_ROLE_TRR:
    case SDEC_ROLE_TSL:
    case SDEC_ROLE_TSR:
        if (in_role == SDEC_ROLE_FL || in_role == SDEC_ROLE_FR)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_LFE:
        return 0.f;

    case SDEC_ROLE_FL:
        if (in_role == SDEC_ROLE_MONO)
            return 1.f;
        return 0.f;

    case SDEC_ROLE_FR:
        if (in_role == SDEC_ROLE_MONO)
            return 1.f;
        return 0.f;

    default:
        return 0.f;
    }
}

static float fold_coeff(SDEC_ChannelRole out_role, SDEC_ChannelRole in_role,
                        float lfe_gain)
{
    if (out_role == in_role)
        return 0.f;

    switch (in_role) {
    case SDEC_ROLE_FC:
        if (out_role == SDEC_ROLE_FL || out_role == SDEC_ROLE_FR)
            return s_k_center;
        return 0.f;

    case SDEC_ROLE_LFE:
        if (out_role == SDEC_ROLE_FL || out_role == SDEC_ROLE_FR)
            return lfe_gain * s_k_center;
        if (out_role == SDEC_ROLE_FC)
            return lfe_gain;
        return 0.f;

    case SDEC_ROLE_SL:
        if (out_role == SDEC_ROLE_FL)
            return s_k_surround;
        if (out_role == SDEC_ROLE_RL)
            return s_k_surround;
        return 0.f;

    case SDEC_ROLE_SR:
        if (out_role == SDEC_ROLE_FR)
            return s_k_surround;
        if (out_role == SDEC_ROLE_RR)
            return s_k_surround;
        return 0.f;

    case SDEC_ROLE_RL:
        if (out_role == SDEC_ROLE_SL)
            return s_k_surround;
        if (out_role == SDEC_ROLE_FL)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_RR:
        if (out_role == SDEC_ROLE_SR)
            return s_k_surround;
        if (out_role == SDEC_ROLE_FR)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_BC:
        if (out_role == SDEC_ROLE_SL || out_role == SDEC_ROLE_SR)
            return s_k_center;
        if (out_role == SDEC_ROLE_FC)
            return s_k_center;
        return 0.f;

    case SDEC_ROLE_TFL:
        if (out_role == SDEC_ROLE_FL)
            return s_k_height_front;
        if (out_role == SDEC_ROLE_SL)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_TFR:
        if (out_role == SDEC_ROLE_FR)
            return s_k_height_front;
        if (out_role == SDEC_ROLE_SR)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_TRL:
        if (out_role == SDEC_ROLE_RL)
            return s_k_height_front;
        if (out_role == SDEC_ROLE_SL)
            return s_k_height_side;
        if (out_role == SDEC_ROLE_FL)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_TRR:
        if (out_role == SDEC_ROLE_RR)
            return s_k_height_front;
        if (out_role == SDEC_ROLE_SR)
            return s_k_height_side;
        if (out_role == SDEC_ROLE_FR)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_TSL:
        if (out_role == SDEC_ROLE_FL)
            return s_k_height_front;
        if (out_role == SDEC_ROLE_SL)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_TSR:
        if (out_role == SDEC_ROLE_FR)
            return s_k_height_front;
        if (out_role == SDEC_ROLE_SR)
            return s_k_height_side;
        return 0.f;

    case SDEC_ROLE_MONO:
        if (out_role == SDEC_ROLE_FL || out_role == SDEC_ROLE_FR)
            return s_k_mono;
        if (out_role == SDEC_ROLE_FC)
            return 1.f;
        if (out_role == SDEC_ROLE_SL || out_role == SDEC_ROLE_SR)
            return s_k_height_side;
        return 0.f;

    default:
        return 0.f;
    }
}

static float downmix_to_mono(SDEC_ChannelRole in_role, float lfe_gain)
{
    switch (in_role) {
    case SDEC_ROLE_FL:
    case SDEC_ROLE_FR:
    case SDEC_ROLE_SL:
    case SDEC_ROLE_SR:
    case SDEC_ROLE_RL:
    case SDEC_ROLE_RR:
    case SDEC_ROLE_TFL:
    case SDEC_ROLE_TFR:
    case SDEC_ROLE_TRL:
    case SDEC_ROLE_TRR:
    case SDEC_ROLE_TSL:
    case SDEC_ROLE_TSR:
        return s_k_mono;
    case SDEC_ROLE_FC:
    case SDEC_ROLE_BC:
        return s_k_half;
    case SDEC_ROLE_MONO:
        return 1.f;
    case SDEC_ROLE_LFE:
        return lfe_gain * s_k_half;
    default:
        return 0.f;
    }
}

static float downmix_to_stereo(SDEC_ChannelRole out_role,
                               SDEC_ChannelRole in_role,
                               float lfe_gain)
{
    if (out_role == SDEC_ROLE_FL) {
        switch (in_role) {
        case SDEC_ROLE_FL:   return 1.f;
        case SDEC_ROLE_FC:   return s_k_center;
        case SDEC_ROLE_SL:
        case SDEC_ROLE_RL:   return s_k_surround;
        case SDEC_ROLE_BC:   return s_k_surround;
        case SDEC_ROLE_TFL:
        case SDEC_ROLE_TRL:
        case SDEC_ROLE_TSL:  return s_k_height_front;
        case SDEC_ROLE_MONO: return s_k_mono;
        case SDEC_ROLE_LFE:  return lfe_gain * s_k_center;
        default:             return 0.f;
        }
    }

    if (out_role == SDEC_ROLE_FR) {
        switch (in_role) {
        case SDEC_ROLE_FR:   return 1.f;
        case SDEC_ROLE_FC:   return s_k_center;
        case SDEC_ROLE_SR:
        case SDEC_ROLE_RR:   return s_k_surround;
        case SDEC_ROLE_BC:   return s_k_surround;
        case SDEC_ROLE_TFR:
        case SDEC_ROLE_TRR:
        case SDEC_ROLE_TSR:  return s_k_height_front;
        case SDEC_ROLE_MONO: return s_k_mono;
        case SDEC_ROLE_LFE:  return lfe_gain * s_k_center;
        default:             return 0.f;
        }
    }

    return 0.f;
}

SDEC_Error surround_decoder_build_matrix_ex(
    const SDEC_LayoutDesc *in_layout,
    const SDEC_LayoutDesc *out_layout,
    float                  lfe_downmix_gain,
    float                  matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS])
{
    int o, i;
    float lfe_gain;

    if (!in_layout || !out_layout || !matrix)
        return SDEC_ERR_NULL;
    if (!sdec_layout_validate(in_layout) || !sdec_layout_validate(out_layout))
        return SDEC_ERR_PARAM;

    lfe_gain = sdec_effective_lfe_gain(lfe_downmix_gain);
    sdec_matrix_clear(matrix);

    if (out_layout->count == 1 &&
        out_layout->roles[0] == SDEC_ROLE_MONO) {
        for (i = 0; i < in_layout->count; i++)
            matrix[0][i] = downmix_to_mono(in_layout->roles[i], lfe_gain);
        SDEC_MATRIX_NORMALIZE_ROWS(matrix, 1, in_layout->count);
        return SDEC_OK;
    }

    if (out_layout->count == 2 &&
        out_layout->roles[0] == SDEC_ROLE_FL &&
        out_layout->roles[1] == SDEC_ROLE_FR) {
        for (o = 0; o < 2; o++) {
            for (i = 0; i < in_layout->count; i++) {
                matrix[o][i] = downmix_to_stereo(out_layout->roles[o],
                                                 in_layout->roles[i],
                                                 lfe_gain);
            }
        }
        SDEC_MATRIX_NORMALIZE_ROWS(matrix, 2, in_layout->count);
        return SDEC_OK;
    }

    for (o = 0; o < out_layout->count; o++) {
        SDEC_ChannelRole out_role = out_layout->roles[o];
        int out_present = sdec_layout_has_role(in_layout, out_role);

        for (i = 0; i < in_layout->count; i++) {
            SDEC_ChannelRole in_role = in_layout->roles[i];
            float coeff = 0.f;

            if (in_role == out_role) {
                coeff = 1.f;
            } else if (!out_present) {
                coeff = upmix_coeff(out_role, in_role);
            }

            if (!sdec_layout_has_role(out_layout, in_role))
                coeff += fold_coeff(out_role, in_role, lfe_gain);

            matrix[o][i] = coeff;
        }
    }

    SDEC_MATRIX_NORMALIZE_ROWS(matrix, out_layout->count, in_layout->count);
    return SDEC_OK;
}

SDEC_Error surround_decoder_build_matrix(const SDEC_LayoutDesc *in_layout,
                                           const SDEC_LayoutDesc *out_layout,
                                           float matrix[SDEC_MAX_CHANNELS]
                                                        [SDEC_MAX_CHANNELS])
{
    return surround_decoder_build_matrix_ex(in_layout, out_layout, 0.f, matrix);
}
