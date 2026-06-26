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
 * aml_audio_sdec_wrapper.c
 *
 * Android AudioTrack mask -> SDEC layout wrapper for Amlogic audio HAL.
 */

#include "aml_audio_sdec_wrapper.h"

#include "surround_layout.h"

static SDEC_ChannelRole aml_role_from_android_bit(uint32_t full_mask,
                                                  uint32_t bit)
{
    const int has_side = (full_mask &
        (AUDIO_CHANNEL_OUT_SIDE_LEFT |
         AUDIO_CHANNEL_OUT_SIDE_RIGHT)) != 0;
    const int has_back = (full_mask &
        (AUDIO_CHANNEL_OUT_BACK_LEFT |
         AUDIO_CHANNEL_OUT_BACK_RIGHT)) != 0;

    switch (bit) {
    case AUDIO_CHANNEL_OUT_FRONT_LEFT:
        return SDEC_ROLE_FL;
    case AUDIO_CHANNEL_OUT_FRONT_RIGHT:
        return SDEC_ROLE_FR;
    case AUDIO_CHANNEL_OUT_FRONT_CENTER:
        return SDEC_ROLE_FC;
    case AUDIO_CHANNEL_OUT_LOW_FREQUENCY:
        return SDEC_ROLE_LFE;
    case AUDIO_CHANNEL_OUT_BACK_LEFT:
        if (has_side && has_back)
            return SDEC_ROLE_RL;
        return SDEC_ROLE_SL;
    case AUDIO_CHANNEL_OUT_BACK_RIGHT:
        if (has_side && has_back)
            return SDEC_ROLE_RR;
        return SDEC_ROLE_SR;
    case AUDIO_CHANNEL_OUT_SIDE_LEFT:
        return SDEC_ROLE_SL;
    case AUDIO_CHANNEL_OUT_SIDE_RIGHT:
        return SDEC_ROLE_SR;
    case AUDIO_CHANNEL_OUT_BACK_CENTER:
        return SDEC_ROLE_BC;
    case AUDIO_CHANNEL_OUT_TOP_FRONT_LEFT:
        return SDEC_ROLE_TFL;
    case AUDIO_CHANNEL_OUT_TOP_FRONT_RIGHT:
        return SDEC_ROLE_TFR;
    case AUDIO_CHANNEL_OUT_TOP_BACK_LEFT:
        return SDEC_ROLE_TRL;
    case AUDIO_CHANNEL_OUT_TOP_BACK_RIGHT:
        return SDEC_ROLE_TRR;
    case AUDIO_CHANNEL_OUT_TOP_SIDE_LEFT:
        return SDEC_ROLE_TSL;
    case AUDIO_CHANNEL_OUT_TOP_SIDE_RIGHT:
        return SDEC_ROLE_TSR;
    default:
        return SDEC_ROLE_NONE;
    }
}

int aml_audio_sdec_in_mask_is_supported(uint32_t android_in_mask)
{
    switch (android_in_mask) {
    case AUDIO_CHANNEL_OUT_MONO:
    case AUDIO_CHANNEL_OUT_STEREO:
    case AUDIO_CHANNEL_OUT_2POINT1:
    case AUDIO_CHANNEL_OUT_TRI:
    case AUDIO_CHANNEL_OUT_3POINT1:
    case AUDIO_CHANNEL_OUT_QUAD:
    case AUDIO_CHANNEL_OUT_SURROUND:
    case AUDIO_CHANNEL_OUT_PENTA:
    case AUDIO_CHANNEL_OUT_5POINT1_BACK:
    case AUDIO_CHANNEL_OUT_5POINT1_SIDE:
    case AUDIO_CHANNEL_OUT_6POINT1:
    case AUDIO_CHANNEL_OUT_7POINT1:
    case AUDIO_CHANNEL_OUT_5POINT1POINT2:
    case AUDIO_CHANNEL_OUT_5POINT1POINT4:
    case AUDIO_CHANNEL_OUT_7POINT1POINT2:
    case AUDIO_CHANNEL_OUT_7POINT1POINT4:
        return 1;
    default:
        return 0;
    }
}

static int aml_out_mask_is_supported(uint32_t android_out_mask)
{
    return aml_audio_sdec_in_mask_is_supported(android_out_mask);
}

static void aml_fill_stereo_layout(SDEC_LayoutDesc *desc_out)
{
    desc_out->layout_id = SDEC_LAYOUT_STEREO;
    desc_out->count = 2;
    desc_out->roles[0] = SDEC_ROLE_FL;
    desc_out->roles[1] = SDEC_ROLE_FR;
}

SDEC_Error aml_audio_sdec_layout_from_mask(uint32_t android_mask,
                                             SDEC_LayoutDesc *desc_out)
{
    uint32_t bit;
    int idx = 0;

    if (!desc_out)
        return SDEC_ERR_NULL;
    if (android_mask == 0)
        return SDEC_ERR_PARAM;

    desc_out->layout_id = SDEC_LAYOUT_CUSTOM;
    desc_out->count = 0;

    for (bit = 1u; bit != 0u && idx < SDEC_MAX_CHANNELS; bit <<= 1) {
        SDEC_ChannelRole role;

        if ((android_mask & bit) == 0)
            continue;

        role = aml_role_from_android_bit(android_mask, bit);
        if (role == SDEC_ROLE_NONE)
            continue;

        desc_out->roles[idx++] = role;
    }

    if (idx == 0)
        return SDEC_ERR_PARAM;

    desc_out->count = idx;

    if (android_mask == AUDIO_CHANNEL_OUT_MONO && idx == 1)
        desc_out->roles[0] = SDEC_ROLE_MONO;

    return SDEC_OK;
}

SDEC_Error aml_audio_sdec_build_route(uint32_t android_in_mask,
                                      uint32_t android_out_mask,
                                      aml_audio_sdec_route_t *route_out)
{
    SDEC_Error err;

    if (!route_out)
        return SDEC_ERR_NULL;

    route_out->android_in_mask = android_in_mask;
    route_out->android_out_mask = android_out_mask;
    route_out->in_supported = aml_audio_sdec_in_mask_is_supported(android_in_mask);
    route_out->force_stereo_out = 0;

    err = aml_audio_sdec_layout_from_mask(android_in_mask, &route_out->in_layout);
    if (err != SDEC_OK)
        return err;

    if (!route_out->in_supported) {
        route_out->force_stereo_out = 1;
        aml_fill_stereo_layout(&route_out->out_layout);
        return SDEC_OK;
    }

    if (!aml_out_mask_is_supported(android_out_mask)) {
        route_out->force_stereo_out = 1;
        aml_fill_stereo_layout(&route_out->out_layout);
        return SDEC_OK;
    }

    err = aml_audio_sdec_layout_from_mask(android_out_mask, &route_out->out_layout);
    if (err != SDEC_OK) {
        route_out->force_stereo_out = 1;
        aml_fill_stereo_layout(&route_out->out_layout);
    }

    return SDEC_OK;
}

SDEC_Error aml_audio_sdec_apply_route(SDEC_Context *ctx,
                                      const aml_audio_sdec_route_t *route)
{
    if (!ctx || !route)
        return SDEC_ERR_NULL;

    return surround_decoder_reconfigure(ctx, &route->in_layout,
                                        &route->out_layout, NULL);
}

SDEC_Error aml_audio_sdec_create(uint32_t         android_in_mask,
                                 uint32_t         android_out_mask,
                                 int              block_size,
                                 float            lfe_downmix_gain,
                                 SDEC_Context   **out_ctx)
{
    SDEC_Config cfg;
    aml_audio_sdec_route_t route;
    SDEC_Error err;

    if (!out_ctx)
        return SDEC_ERR_NULL;

    err = aml_audio_sdec_build_route(android_in_mask, android_out_mask, &route);
    if (err != SDEC_OK)
        return err;

    cfg.in_layout = route.in_layout;
    cfg.out_layout = route.out_layout;
    cfg.block_size = block_size;
    cfg.lfe_downmix_gain = lfe_downmix_gain;
    cfg.custom_matrix = NULL;

    return surround_decoder_create(&cfg, out_ctx);
}

SDEC_Error aml_audio_sdec_create_with_matrix(
    uint32_t         android_in_mask,
    uint32_t         android_out_mask,
    int              block_size,
    float            lfe_downmix_gain,
    const float      matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS],
    SDEC_Context   **out_ctx)
{
    SDEC_Config cfg;
    aml_audio_sdec_route_t route;
    SDEC_Error err;

    if (!out_ctx)
        return SDEC_ERR_NULL;

    err = aml_audio_sdec_build_route(android_in_mask, android_out_mask, &route);
    if (err != SDEC_OK)
        return err;

    cfg.in_layout = route.in_layout;
    cfg.out_layout = route.out_layout;
    cfg.block_size = block_size;
    cfg.lfe_downmix_gain = lfe_downmix_gain;
    cfg.custom_matrix = matrix;

    return surround_decoder_create(&cfg, out_ctx);
}

SDEC_Error aml_audio_sdec_build_auto_matrix(
    uint32_t  android_in_mask,
    uint32_t  android_out_mask,
    float     lfe_downmix_gain,
    float     matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS])
{
    aml_audio_sdec_route_t route;
    SDEC_Error err;

    if (!matrix)
        return SDEC_ERR_NULL;

    err = aml_audio_sdec_build_route(android_in_mask, android_out_mask, &route);
    if (err != SDEC_OK)
        return err;

    return surround_decoder_build_matrix_ex(&route.in_layout, &route.out_layout,
                                            lfe_downmix_gain, matrix);
}

SDEC_Error aml_audio_sdec_set_matrix(
    SDEC_Context *ctx,
    const float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS])
{
    return surround_decoder_set_matrix(ctx, matrix);
}

SDEC_Error aml_audio_sdec_reset_matrix(SDEC_Context *ctx)
{
    return surround_decoder_reset_matrix(ctx);
}

int aml_audio_sdec_is_custom_matrix(const SDEC_Context *ctx)
{
    return surround_decoder_is_custom_matrix(ctx);
}

const float (*aml_audio_sdec_get_matrix(SDEC_Context *ctx,
                                        int *rows_out,
                                        int *cols_out))[SDEC_MAX_CHANNELS]
{
    return surround_decoder_get_matrix(ctx, rows_out, cols_out);
}

void aml_audio_sdec_destroy(SDEC_Context *ctx)
{
    surround_decoder_destroy(ctx);
}

SDEC_Error aml_audio_sdec_reconfigure(uint32_t       android_in_mask,
                                      uint32_t       android_out_mask,
                                      SDEC_Context  *ctx)
{
    aml_audio_sdec_route_t route;
    SDEC_Error err;

    if (!ctx)
        return SDEC_ERR_NULL;

    err = aml_audio_sdec_build_route(android_in_mask, android_out_mask, &route);
    if (err != SDEC_OK)
        return err;

    return aml_audio_sdec_apply_route(ctx, &route);
}

SDEC_Error aml_audio_sdec_process(SDEC_Context *ctx,
                                  const float *input,
                                  float *output,
                                  int frames)
{
    return surround_decoder_process(ctx, input, output, frames);
}

SDEC_Error aml_audio_sdec_process_s16(SDEC_Context *ctx,
                                      const int16_t *input,
                                      int16_t *output,
                                      int frames)
{
    return surround_decoder_process_s16(ctx, input, output, frames);
}

SDEC_Error aml_audio_sdec_process_s32(SDEC_Context *ctx,
                                      const int32_t *input,
                                      int32_t *output,
                                      int frames)
{
    return surround_decoder_process_s32(ctx, input, output, frames);
}

SDEC_Error aml_audio_sdec_process_planar(SDEC_Context *ctx,
                                         const float **in_planes,
                                         float **out_planes,
                                         int frames)
{
    return surround_decoder_process_planar(ctx, in_planes, out_planes, frames);
}

SDEC_Error aml_audio_sdec_process_planar_s16(SDEC_Context *ctx,
                                             const int16_t **in_planes,
                                             int16_t **out_planes,
                                             int frames)
{
    return surround_decoder_process_planar_s16(ctx, in_planes, out_planes, frames);
}

SDEC_Error aml_audio_sdec_process_planar_s32(SDEC_Context *ctx,
                                             const int32_t **in_planes,
                                             int32_t **out_planes,
                                             int frames)
{
    return surround_decoder_process_planar_s32(ctx, in_planes, out_planes, frames);
}

int aml_audio_sdec_in_channels(const SDEC_Context *ctx)
{
    if (!ctx)
        return 0;
    return surround_decoder_get_in_layout(ctx)->count;
}

int aml_audio_sdec_out_channels(const SDEC_Context *ctx)
{
    if (!ctx)
        return 0;
    return surround_decoder_get_out_layout(ctx)->count;
}
