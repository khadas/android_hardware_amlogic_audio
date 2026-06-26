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
 * surround_process.c
 *
 * Hot-path PCM routing: interleaved and planar, s16 / s32 / float.
 * Fast path: no heap alloc, sparse precomputed mix terms only.
 */

#include <string.h>

#include "surround_decoder.h"
#include "surround_decoder_internal.h"

static int sdec_validate_process_args(SDEC_Context *ctx, int frames)
{
    if (!ctx)
        return SDEC_ERR_NULL;
    if (frames <= 0 || frames > ctx->max_process_frames)
        return SDEC_ERR_PARAM;
    return SDEC_OK;
}

static float sdec_clip_float(float sample)
{
    if (sample > 1.f)
        return 1.f;
    if (sample < -1.f)
        return -1.f;
    return sample;
}

static int16_t sdec_float_to_s16(float sample)
{
    float clipped = sdec_clip_float(sample);
    float scaled = clipped * 32767.f;

    if (scaled >= 32767.f)
        return 32767;
    if (scaled <= -32768.f)
        return -32768;
    return (int16_t)(scaled >= 0.f ? (scaled + 0.5f) : (scaled - 0.5f));
}

static int32_t sdec_float_to_s32(float sample)
{
    double clipped;
    double scaled;

    if (sample > 1.f)
        sample = 1.f;
    else if (sample < -1.f)
        sample = -1.f;

    clipped = (double)sample;
    scaled = clipped * 2147483647.0;
    if (scaled >= 2147483647.0)
        return 2147483647;
    if (scaled <= -2147483648.0)
        return (int32_t)-2147483648LL;
    return (int32_t)(scaled >= 0.0 ? (scaled + 0.5) : (scaled - 0.5));
}

static float sdec_mix_frame(const SDEC_Context *ctx,
                            const float *in_frame,
                            int out_index)
{
    const sdec_mix_term_t *terms = ctx->mix_terms[out_index];
    const int term_count = ctx->mix_term_counts[out_index];
    float acc = 0.f;
    int term_index;

    for (term_index = 0; term_index < term_count; term_index++)
        acc += terms[term_index].coeff * in_frame[terms[term_index].in_index];

    return acc;
}

SDEC_Error surround_decoder_process(SDEC_Context *ctx,
                                    const float *input,
                                    float *output,
                                    int frames)
{
    int frame_index;
    int out_index;
    SDEC_Error err;

    if (!input || !output)
        return SDEC_ERR_NULL;
    err = sdec_validate_process_args(ctx, frames);
    if (err != SDEC_OK)
        return err;

    {
        const int ic = ctx->in_channels;
        const int oc = ctx->out_channels;

        for (frame_index = 0; frame_index < frames; frame_index++) {
            const float *in_frame = input + (size_t)frame_index * (size_t)ic;
            float *out_frame = output + (size_t)frame_index * (size_t)oc;

            for (out_index = 0; out_index < oc; out_index++)
                out_frame[out_index] = sdec_mix_frame(ctx, in_frame, out_index);
        }
    }

    return SDEC_OK;
}

SDEC_Error surround_decoder_process_s16(SDEC_Context *ctx,
                                        const int16_t *input,
                                        int16_t *output,
                                        int frames)
{
    const float in_scale = 1.f / SDEC_PCM_S16_SCALE;
    int frame_index;
    int out_index;
    SDEC_Error err;

    if (!input || !output)
        return SDEC_ERR_NULL;
    err = sdec_validate_process_args(ctx, frames);
    if (err != SDEC_OK)
        return err;

    {
        const int ic = ctx->in_channels;
        const int oc = ctx->out_channels;

        for (frame_index = 0; frame_index < frames; frame_index++) {
            const int16_t *in_frame = input + (size_t)frame_index * (size_t)ic;
            int16_t *out_frame = output + (size_t)frame_index * (size_t)oc;
            float norm_frame[SDEC_MAX_CHANNELS];
            int in_index;

            for (in_index = 0; in_index < ic; in_index++)
                norm_frame[in_index] = (float)in_frame[in_index] * in_scale;

            for (out_index = 0; out_index < oc; out_index++)
                out_frame[out_index] =
                    sdec_float_to_s16(sdec_mix_frame(ctx, norm_frame, out_index));
        }
    }

    return SDEC_OK;
}

SDEC_Error surround_decoder_process_s32(SDEC_Context *ctx,
                                        const int32_t *input,
                                        int32_t *output,
                                        int frames)
{
    const float in_scale = 1.f / SDEC_PCM_S32_SCALE;
    int frame_index;
    int out_index;
    SDEC_Error err;

    if (!input || !output)
        return SDEC_ERR_NULL;
    err = sdec_validate_process_args(ctx, frames);
    if (err != SDEC_OK)
        return err;

    {
        const int ic = ctx->in_channels;
        const int oc = ctx->out_channels;

        for (frame_index = 0; frame_index < frames; frame_index++) {
            const int32_t *in_frame = input + (size_t)frame_index * (size_t)ic;
            int32_t *out_frame = output + (size_t)frame_index * (size_t)oc;
            float norm_frame[SDEC_MAX_CHANNELS];
            int in_index;

            for (in_index = 0; in_index < ic; in_index++)
                norm_frame[in_index] = (float)in_frame[in_index] * in_scale;

            for (out_index = 0; out_index < oc; out_index++)
                out_frame[out_index] =
                    sdec_float_to_s32(sdec_mix_frame(ctx, norm_frame, out_index));
        }
    }

    return SDEC_OK;
}

SDEC_Error surround_decoder_process_planar(SDEC_Context *ctx,
                                           const float **in_planes,
                                           float **out_planes,
                                           int frames)
{
    int out_index;
    SDEC_Error err;

    if (!in_planes || !out_planes)
        return SDEC_ERR_NULL;
    err = sdec_validate_process_args(ctx, frames);
    if (err != SDEC_OK)
        return err;

    {
        const int oc = ctx->out_channels;

        for (out_index = 0; out_index < oc; out_index++) {
            const sdec_mix_term_t *terms = ctx->mix_terms[out_index];
            const int term_count = ctx->mix_term_counts[out_index];
            float *out_plane = out_planes[out_index];
            int term_index;

            if (!out_plane)
                return SDEC_ERR_NULL;

            memset(out_plane, 0, (size_t)frames * sizeof(float));

            for (term_index = 0; term_index < term_count; term_index++) {
                const float coeff = terms[term_index].coeff;
                const float *in_plane = in_planes[terms[term_index].in_index];
                int frame_index;

                if (!in_plane)
                    return SDEC_ERR_NULL;

                for (frame_index = 0; frame_index < frames; frame_index++)
                    out_plane[frame_index] += coeff * in_plane[frame_index];
            }
        }
    }

    return SDEC_OK;
}

SDEC_Error surround_decoder_process_planar_s16(SDEC_Context *ctx,
                                                const int16_t **in_planes,
                                                int16_t **out_planes,
                                                int frames)
{
    const float in_scale = 1.f / SDEC_PCM_S16_SCALE;
    int out_index;
    SDEC_Error err;

    if (!in_planes || !out_planes)
        return SDEC_ERR_NULL;
    err = sdec_validate_process_args(ctx, frames);
    if (err != SDEC_OK)
        return err;

    {
        const int ic = ctx->in_channels;
        const int oc = ctx->out_channels;

        for (out_index = 0; out_index < oc; out_index++) {
            int16_t *out_plane = out_planes[out_index];
            int frame_index;

            if (!out_plane)
                return SDEC_ERR_NULL;

            for (frame_index = 0; frame_index < frames; frame_index++) {
                float norm_frame[SDEC_MAX_CHANNELS];
                int in_index;

                for (in_index = 0; in_index < ic; in_index++) {
                    const int16_t *in_plane = in_planes[in_index];
                    if (!in_plane)
                        return SDEC_ERR_NULL;
                    norm_frame[in_index] =
                        (float)in_plane[frame_index] * in_scale;
                }

                out_plane[frame_index] =
                    sdec_float_to_s16(sdec_mix_frame(ctx, norm_frame, out_index));
            }
        }
    }

    return SDEC_OK;
}

SDEC_Error surround_decoder_process_planar_s32(SDEC_Context *ctx,
                                                const int32_t **in_planes,
                                                int32_t **out_planes,
                                                int frames)
{
    const float in_scale = 1.f / SDEC_PCM_S32_SCALE;
    int out_index;
    SDEC_Error err;

    if (!in_planes || !out_planes)
        return SDEC_ERR_NULL;
    err = sdec_validate_process_args(ctx, frames);
    if (err != SDEC_OK)
        return err;

    {
        const int ic = ctx->in_channels;
        const int oc = ctx->out_channels;

        for (out_index = 0; out_index < oc; out_index++) {
            int32_t *out_plane = out_planes[out_index];
            int frame_index;

            if (!out_plane)
                return SDEC_ERR_NULL;

            for (frame_index = 0; frame_index < frames; frame_index++) {
                float norm_frame[SDEC_MAX_CHANNELS];
                int in_index;

                for (in_index = 0; in_index < ic; in_index++) {
                    const int32_t *in_plane = in_planes[in_index];
                    if (!in_plane)
                        return SDEC_ERR_NULL;
                    norm_frame[in_index] =
                        (float)in_plane[frame_index] * in_scale;
                }

                out_plane[frame_index] =
                    sdec_float_to_s32(sdec_mix_frame(ctx, norm_frame, out_index));
            }
        }
    }

    return SDEC_OK;
}
