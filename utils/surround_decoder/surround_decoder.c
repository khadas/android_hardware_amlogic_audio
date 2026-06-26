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
 * surround_decoder.c
 *
 * Context lifecycle, reconfigure, matrix control, and query API.
 */

#include <stdlib.h>
#include <string.h>

#include "surround_decoder.h"
#include "surround_decoder_internal.h"
#include "surround_matrix_builder.h"

static void sdec_rebuild_mix_terms(SDEC_Context *ctx)
{
    const int oc = ctx->out_channels;
    const int ic = ctx->in_channels;
    int o, i, t;

    for (o = 0; o < oc; o++) {
        t = 0;
        for (i = 0; i < ic; i++) {
            const float coeff = ctx->gain_matrix[o][i];

            if (coeff > -SDEC_COEFF_ZERO_EPS && coeff < SDEC_COEFF_ZERO_EPS)
                continue;

            ctx->mix_terms[o][t].in_index = (uint8_t)i;
            ctx->mix_terms[o][t].coeff = coeff;
            t++;
        }
        ctx->mix_term_counts[o] = t;
    }

    for (o = oc; o < SDEC_MAX_CHANNELS; o++)
        ctx->mix_term_counts[o] = 0;
}

void sdec_rebuild_gain_matrix(SDEC_Context *ctx)
{
    const int oc = ctx->out_channels;
    const int ic = ctx->in_channels;
    int o, i;

    for (o = 0; o < oc; o++) {
        const float g = ctx->ch_params[o].gain_linear * ctx->ch_params[o].mute;

        for (i = 0; i < ic; i++)
            ctx->gain_matrix[o][i] = ctx->base_matrix[o][i] * g;
    }

    sdec_rebuild_mix_terms(ctx);
}

SDEC_Error sdec_build_auto_matrix(SDEC_Context *ctx)
{
    SDEC_Error err;

    if (!ctx)
        return SDEC_ERR_NULL;

    err = surround_decoder_build_matrix_ex(&ctx->in_layout, &ctx->out_layout,
                                           ctx->lfe_downmix_gain,
                                           ctx->base_matrix);
    if (err != SDEC_OK)
        return err;

    ctx->use_custom_matrix = 0;
    return SDEC_OK;
}

static SDEC_Error sdec_copy_matrix(SDEC_Context *ctx,
                                   const float (*matrix)[SDEC_MAX_CHANNELS])
{
    if (!ctx || !matrix)
        return SDEC_ERR_NULL;

    memcpy(ctx->base_matrix, matrix, sizeof(SDEC_MatrixBuf));
    ctx->use_custom_matrix = 1;
    sdec_rebuild_gain_matrix(ctx);
    return SDEC_OK;
}

SDEC_Error sdec_apply_layouts(SDEC_Context *ctx,
                              const SDEC_LayoutDesc *in_layout,
                              const SDEC_LayoutDesc *out_layout,
                              const float (*matrix)[SDEC_MAX_CHANNELS])
{
    SDEC_Error err;

    if (!ctx || !in_layout || !out_layout)
        return SDEC_ERR_NULL;
    if (!sdec_layout_validate(in_layout) || !sdec_layout_validate(out_layout))
        return SDEC_ERR_PARAM;

    ctx->in_layout = *in_layout;
    ctx->out_layout = *out_layout;
    ctx->in_channels = in_layout->count;
    ctx->out_channels = out_layout->count;

    if (matrix)
        return sdec_copy_matrix(ctx, matrix);

    err = sdec_build_auto_matrix(ctx);
    if (err != SDEC_OK)
        return err;

    sdec_rebuild_gain_matrix(ctx);
    return SDEC_OK;
}

static SDEC_Error init_context(SDEC_Context *ctx,
                               const SDEC_LayoutDesc *in_layout,
                               const SDEC_LayoutDesc *out_layout,
                               int block_size,
                               float lfe_downmix_gain,
                               const float (*matrix)[SDEC_MAX_CHANNELS])
{
    SDEC_Error err;
    int i;

    if (block_size <= 0)
        return SDEC_ERR_PARAM;

    ctx->lfe_downmix_gain = sdec_effective_lfe_gain(lfe_downmix_gain);
    ctx->block_size = block_size;
    ctx->max_process_frames = block_size;
    ctx->use_custom_matrix = 0;

    for (i = 0; i < SDEC_MAX_CHANNELS; i++) {
        ctx->ch_params[i].gain_linear = 1.f;
        ctx->ch_params[i].mute = 1.f;
        ctx->ch_params[i].delay_samples = 0.f;
    }

    err = sdec_apply_layouts(ctx, in_layout, out_layout, matrix);
    if (err != SDEC_OK)
        return err;

    return SDEC_OK;
}

SDEC_Error surround_decoder_create(const SDEC_Config *cfg,
                                   SDEC_Context **out_ctx)
{
    SDEC_Context *ctx = NULL;
    SDEC_Error err;

    if (!cfg || !out_ctx)
        return SDEC_ERR_NULL;
    if (!sdec_layout_validate(&cfg->in_layout) ||
        !sdec_layout_validate(&cfg->out_layout))
        return SDEC_ERR_PARAM;
    if (cfg->block_size <= 0)
        return SDEC_ERR_PARAM;

    ctx = (SDEC_Context *)calloc(1, sizeof(SDEC_Context));
    if (!ctx)
        return SDEC_ERR_ALLOC;

    err = init_context(ctx, &cfg->in_layout, &cfg->out_layout,
                       cfg->block_size, cfg->lfe_downmix_gain,
                       cfg->custom_matrix);
    if (err != SDEC_OK)
        goto err;

    *out_ctx = ctx;
    return SDEC_OK;

err:
    free(ctx);
    return err;
}

void surround_decoder_destroy(SDEC_Context *ctx)
{
    free(ctx);
}

SDEC_Error surround_decoder_reconfigure(
    SDEC_Context *ctx,
    const SDEC_LayoutDesc *in_layout,
    const SDEC_LayoutDesc *out_layout,
    const float (*matrix)[SDEC_MAX_CHANNELS])
{
    if (!ctx)
        return SDEC_ERR_NULL;

    return sdec_apply_layouts(ctx, in_layout, out_layout, matrix);
}

SDEC_Error surround_decoder_set_preset(SDEC_Context *ctx,
                                       SDEC_Layout in_layout,
                                       SDEC_Layout out_layout)
{
    SDEC_LayoutDesc in_desc;
    SDEC_LayoutDesc out_desc;
    SDEC_Error err;

    if (!ctx)
        return SDEC_ERR_NULL;

    err = surround_decoder_layout_from_preset(in_layout, &in_desc);
    if (err != SDEC_OK)
        return err;
    err = surround_decoder_layout_from_preset(out_layout, &out_desc);
    if (err != SDEC_OK)
        return err;

    return sdec_apply_layouts(ctx, &in_desc, &out_desc, NULL);
}

SDEC_Error surround_decoder_set_lfe_downmix_gain(SDEC_Context *ctx,
                                                 float gain_linear)
{
    SDEC_Error err;

    if (!ctx)
        return SDEC_ERR_NULL;
    if (ctx->use_custom_matrix)
        return SDEC_ERR_PARAM;

    ctx->lfe_downmix_gain = sdec_effective_lfe_gain(gain_linear);
    err = sdec_build_auto_matrix(ctx);
    if (err != SDEC_OK)
        return err;

    sdec_rebuild_gain_matrix(ctx);
    return SDEC_OK;
}

SDEC_Error surround_decoder_set_matrix(
    SDEC_Context *ctx,
    const float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS])
{
    return sdec_copy_matrix(ctx, matrix);
}

SDEC_Error surround_decoder_reset_matrix(SDEC_Context *ctx)
{
    SDEC_Error err;

    if (!ctx)
        return SDEC_ERR_NULL;

    err = sdec_build_auto_matrix(ctx);
    if (err != SDEC_OK)
        return err;

    sdec_rebuild_gain_matrix(ctx);
    return SDEC_OK;
}

int surround_decoder_is_custom_matrix(const SDEC_Context *ctx)
{
    return ctx ? ctx->use_custom_matrix : 0;
}

SDEC_Error surround_decoder_set_channel_params(SDEC_Context *ctx,
                                               int ch,
                                               const SDEC_ChannelParams *params)
{
    if (!ctx || !params)
        return SDEC_ERR_NULL;
    if (ch < 0 || ch >= ctx->out_channels || ch >= SDEC_MAX_CHANNELS)
        return SDEC_ERR_PARAM;

    ctx->ch_params[ch] = *params;
    sdec_rebuild_gain_matrix(ctx);
    return SDEC_OK;
}

const float (*surround_decoder_get_matrix(SDEC_Context *ctx,
                                          int *rows_out,
                                          int *cols_out))[SDEC_MAX_CHANNELS]
{
    if (!ctx)
        return NULL;
    if (rows_out)
        *rows_out = ctx->out_channels;
    if (cols_out)
        *cols_out = ctx->in_channels;
    return (const float (*)[SDEC_MAX_CHANNELS])ctx->base_matrix;
}

const SDEC_LayoutDesc *surround_decoder_get_in_layout(SDEC_Context *ctx)
{
    return ctx ? &ctx->in_layout : NULL;
}

const SDEC_LayoutDesc *surround_decoder_get_out_layout(SDEC_Context *ctx)
{
    return ctx ? &ctx->out_layout : NULL;
}

const char *surround_decoder_strerror(SDEC_Error err)
{
    switch (err) {
    case SDEC_OK:           return "Success";
    case SDEC_ERR_NULL:     return "Null pointer";
    case SDEC_ERR_PARAM:    return "Invalid parameter";
    case SDEC_ERR_ALLOC:    return "Memory allocation failure";
    case SDEC_ERR_NOT_INIT: return "Not initialised";
    default:                return "Unknown error";
    }
}
