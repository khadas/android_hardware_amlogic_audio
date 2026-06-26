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
 * aml_audio_sdec_wrapper_example.c
 *
 * Reference-only HAL integration sample for aml_audio_sdec_wrapper.
 * Not built by Makefile; copy patterns into your audio HAL module.
 *
 * Scenario: AudioTrack 5.1_BACK input -> STB 5.1_BACK speaker bed (passthrough),
 *           then hot-switch to Stereo TV output on unsupported sink mask.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "aml_audio_sdec_wrapper.h"

#define EXAMPLE_BLOCK_FRAMES  256

/* -------------------------------------------------------------------------- */
/* Example 1: 5.1_BACK -> 5.1_BACK passthrough (int16 interleaved)            */
/* -------------------------------------------------------------------------- */

static int example_51_back_passthrough_s16(void)
{
    SDEC_Context *ctx = NULL;
    aml_audio_sdec_route_t route;
    SDEC_Error err;
    int in_ch;
    int out_ch;
    int16_t *in_buf;
    int16_t *out_buf;
    const int frames = EXAMPLE_BLOCK_FRAMES;

    /* AudioTrack channel mask from Android (e.g. AudioPolicy / AudioTrack) */
    const uint32_t android_in_mask  = AUDIO_CHANNEL_OUT_5POINT1_BACK;
    const uint32_t android_out_mask = AUDIO_CHANNEL_OUT_5POINT1_BACK;

    /* Optional: inspect route before create */
    err = aml_audio_sdec_build_route(android_in_mask, android_out_mask, &route);
    if (err != SDEC_OK)
        return -1;

    if (!route.in_supported)
        return -1;  /* product policy: wrapper still builds layout; HAL may log */

    err = aml_audio_sdec_create(android_in_mask, android_out_mask,
                                EXAMPLE_BLOCK_FRAMES,
                                0.f /* default LFE downmix when needed */,
                                &ctx);
    if (err != SDEC_OK || !ctx)
        return -1;

    in_ch  = aml_audio_sdec_in_channels(ctx);   /* 6 */
    out_ch = aml_audio_sdec_out_channels(ctx);  /* 6 */

    in_buf  = (int16_t *)calloc((size_t)frames * (size_t)in_ch, sizeof(int16_t));
    out_buf = (int16_t *)calloc((size_t)frames * (size_t)out_ch, sizeof(int16_t));
    if (!in_buf || !out_buf) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    /*
     * Fill in_buf from AudioFlinger / ALSA capture.
     * Channel order = Android bit order (LSB first):
     *   ch0 FL, ch1 FR, ch2 FC, ch3 LFE, ch4 BL->SL, ch5 BR->SR
     * No index remap required.
     */
    /* ... HAL copies PCM into in_buf ... */

    err = aml_audio_sdec_process_s16(ctx, in_buf, out_buf, frames);
    if (err != SDEC_OK) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    /* Write out_buf to STB 5.1 sink (6ch interleaved) */
    /* ... HAL writes out_buf ... */

    aml_audio_sdec_destroy(ctx);
    free(in_buf);
    free(out_buf);
    return 0;
}

/* -------------------------------------------------------------------------- */
/* Example 2: 5.1_BACK -> Stereo downmix (float interleaved)                  */
/* -------------------------------------------------------------------------- */

static int example_51_back_to_stereo_f32(void)
{
    SDEC_Context *ctx = NULL;
    SDEC_Error err;
    float *in_buf;
    float *out_buf;
    const int frames = EXAMPLE_BLOCK_FRAMES;
    const uint32_t android_in_mask  = AUDIO_CHANNEL_OUT_5POINT1_BACK;
    const uint32_t android_out_mask = AUDIO_CHANNEL_OUT_STEREO;

    err = aml_audio_sdec_create(android_in_mask, android_out_mask,
                                EXAMPLE_BLOCK_FRAMES, 0.f, &ctx);
    if (err != SDEC_OK)
        return -1;

    in_buf  = (float *)calloc((size_t)frames * 6u, sizeof(float));
    out_buf = (float *)calloc((size_t)frames * 2u, sizeof(float));
    if (!in_buf || !out_buf) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    err = aml_audio_sdec_process(ctx, in_buf, out_buf, frames);

    aml_audio_sdec_destroy(ctx);
    free(in_buf);
    free(out_buf);
    return (err == SDEC_OK) ? 0 : -1;
}

/* -------------------------------------------------------------------------- */
/* Example 3: Runtime reconfigure (5.1.2 top-side in -> Stereo out)           */
/* -------------------------------------------------------------------------- */

static int example_hotswap_512_to_stereo(void)
{
    SDEC_Context *ctx = NULL;
    SDEC_Error err;
    float *in_buf;
    float *out_buf;
    const int frames = EXAMPLE_BLOCK_FRAMES;

    err = aml_audio_sdec_create(AUDIO_CHANNEL_OUT_5POINT1_BACK,
                                AUDIO_CHANNEL_OUT_5POINT1_BACK,
                                EXAMPLE_BLOCK_FRAMES, 0.f, &ctx);
    if (err != SDEC_OK)
        return -1;

    /* App switches to Android 5.1.2 (0xC003F), TV output still Stereo */
    err = aml_audio_sdec_reconfigure(AUDIO_CHANNEL_OUT_5POINT1POINT2,
                                     AUDIO_CHANNEL_OUT_STEREO,
                                     ctx);
    if (err != SDEC_OK) {
        aml_audio_sdec_destroy(ctx);
        return -1;
    }

    /* in: 8ch (bed + TSL/TSR), out: 2ch */
    in_buf  = (float *)calloc((size_t)frames *
                              (size_t)aml_audio_sdec_in_channels(ctx), sizeof(float));
    out_buf = (float *)calloc((size_t)frames *
                              (size_t)aml_audio_sdec_out_channels(ctx), sizeof(float));
    if (!in_buf || !out_buf) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    err = aml_audio_sdec_process(ctx, in_buf, out_buf, frames);

    aml_audio_sdec_destroy(ctx);
    free(in_buf);
    free(out_buf);
    return (err == SDEC_OK) ? 0 : -1;
}

/* -------------------------------------------------------------------------- */
/* Example 4: Unsupported input mask -> forced stereo out (product rule)      */
/* -------------------------------------------------------------------------- */

static int example_unsupported_in_force_stereo(void)
{
    aml_audio_sdec_route_t route;
    SDEC_Context *ctx = NULL;
    SDEC_Error err;
    float *in_buf;
    float *out_buf;
    const int frames = EXAMPLE_BLOCK_FRAMES;

    /*
     * Exotic mask not in whitelist (e.g. 2.0.2).
     * Wrapper keeps parsed in_layout but forces out_layout to FL+FR.
     */
    const uint32_t android_in_mask  = AUDIO_CHANNEL_OUT_2POINT0POINT2;
    const uint32_t android_out_mask = AUDIO_CHANNEL_OUT_7POINT1;

    err = aml_audio_sdec_build_route(android_in_mask, android_out_mask, &route);
    if (err != SDEC_OK)
        return -1;

    if (route.force_stereo_out) {
        /* HAL log: downmixing to 2.0 regardless of requested 7.1 sink */
    }

    err = aml_audio_sdec_create(android_in_mask, android_out_mask,
                                EXAMPLE_BLOCK_FRAMES, 0.f, &ctx);
    if (err != SDEC_OK)
        return -1;

    in_buf  = (float *)calloc((size_t)frames *
                              (size_t)aml_audio_sdec_in_channels(ctx), sizeof(float));
    out_buf = (float *)calloc((size_t)frames * 2u, sizeof(float));
    if (!in_buf || !out_buf) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    err = aml_audio_sdec_process(ctx, in_buf, out_buf, frames);

    aml_audio_sdec_destroy(ctx);
    free(in_buf);
    free(out_buf);
    return (err == SDEC_OK) ? 0 : -1;
}

/* -------------------------------------------------------------------------- */
/* Example 5: Planar float (optional, e.g. internal DSP buffers)              */
/* -------------------------------------------------------------------------- */

static int example_planar_f32(void)
{
    SDEC_Context *ctx = NULL;
    SDEC_Error err;
    const int frames = EXAMPLE_BLOCK_FRAMES;
    const int in_ch = 6;
    const int out_ch = 2;
    float *in_planes[SDEC_MAX_CHANNELS];
    float *out_planes[SDEC_MAX_CHANNELS];
    float in_storage[6][EXAMPLE_BLOCK_FRAMES];
    float out_storage[2][EXAMPLE_BLOCK_FRAMES];
    int c;

    err = aml_audio_sdec_create(AUDIO_CHANNEL_OUT_5POINT1_BACK,
                                AUDIO_CHANNEL_OUT_STEREO,
                                EXAMPLE_BLOCK_FRAMES, 0.f, &ctx);
    if (err != SDEC_OK)
        return -1;

    for (c = 0; c < in_ch; c++)
        in_planes[c] = in_storage[c];
    for (c = 0; c < out_ch; c++)
        out_planes[c] = out_storage[c];

    err = aml_audio_sdec_process_planar(ctx,
                                        (const float **)in_planes,
                                        out_planes,
                                        frames);

    aml_audio_sdec_destroy(ctx);
    return (err == SDEC_OK) ? 0 : -1;
}

/* -------------------------------------------------------------------------- */
/* Example 6: External custom matrix (product tuning / A/B vs auto rules)       */
/* -------------------------------------------------------------------------- */

static int example_role_index(const SDEC_LayoutDesc *layout, SDEC_ChannelRole role)
{
    int i;

    for (i = 0; i < layout->count; i++) {
        if (layout->roles[i] == role)
            return i;
    }
    return -1;
}

static int example_custom_matrix_fc_to_left_only(void)
{
    SDEC_Context *ctx = NULL;
    aml_audio_sdec_route_t route;
    SDEC_Error err;
    float auto_matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS];
    float custom_matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS];
    float *in_buf;
    float *out_buf;
    const int frames = EXAMPLE_BLOCK_FRAMES;
    const uint32_t android_in_mask  = AUDIO_CHANNEL_OUT_5POINT1_BACK;
    const uint32_t android_out_mask = AUDIO_CHANNEL_OUT_STEREO;
    int fc_idx;

    /*
     * Typical HAL flow:
     * 1) build auto matrix as baseline (optional, for debug / tuning tools)
     * 2) load or compute custom_matrix from product config
     * 3) create + set_matrix, or create_with_matrix
     * 4) process; reset_matrix to restore ITU auto downmix when done
     */

    err = aml_audio_sdec_build_route(android_in_mask, android_out_mask, &route);
    if (err != SDEC_OK)
        return -1;

    err = aml_audio_sdec_build_auto_matrix(android_in_mask, android_out_mask,
                                           0.f, auto_matrix);
    if (err != SDEC_OK)
        return -1;
    (void)auto_matrix; /* HAL may log/compare against tuning file */

    err = aml_audio_sdec_create(android_in_mask, android_out_mask,
                                EXAMPLE_BLOCK_FRAMES, 0.f, &ctx);
    if (err != SDEC_OK)
        return -1;

    fc_idx = example_role_index(&route.in_layout, SDEC_ROLE_FC);
    if (fc_idx < 0) {
        aml_audio_sdec_destroy(ctx);
        return -1;
    }

    memset(custom_matrix, 0, sizeof(custom_matrix));
    custom_matrix[0][fc_idx] = 1.f; /* L <- FC only */
    custom_matrix[1][fc_idx] = 0.f; /* block FC -> R */

    err = aml_audio_sdec_set_matrix(ctx, custom_matrix);
    if (err != SDEC_OK || !aml_audio_sdec_is_custom_matrix(ctx)) {
        aml_audio_sdec_destroy(ctx);
        return -1;
    }

    in_buf  = (float *)calloc((size_t)frames * 6u, sizeof(float));
    out_buf = (float *)calloc((size_t)frames * 2u, sizeof(float));
    if (!in_buf || !out_buf) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    /* Simulate centre-only content on FC index */
    memset(in_buf, 0, (size_t)frames * 6u * sizeof(float));
    /* in_buf[frame * 6 + fc_idx] = ... */

    err = aml_audio_sdec_process(ctx, in_buf, out_buf, frames);
    if (err != SDEC_OK) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    /* Restore rule-engine matrix (e.g. user disables "dialogue boost" mode) */
    err = aml_audio_sdec_reset_matrix(ctx);
    if (err != SDEC_OK || aml_audio_sdec_is_custom_matrix(ctx)) {
        aml_audio_sdec_destroy(ctx);
        free(in_buf);
        free(out_buf);
        return -1;
    }

    aml_audio_sdec_destroy(ctx);
    free(in_buf);
    free(out_buf);
    return 0;
}

/*
 * Alternative: supply matrix at create time (static tuning table in flash).
 */
static int example_create_with_matrix_table(void)
{
    SDEC_Context *ctx = NULL;
    SDEC_Error err;
    static const float k_tuning_matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS] = {
        /* row 0 (L): example stub — fill from product XML/JSON in real HAL */
    };

    err = aml_audio_sdec_create_with_matrix(
              AUDIO_CHANNEL_OUT_5POINT1_BACK,
              AUDIO_CHANNEL_OUT_STEREO,
              EXAMPLE_BLOCK_FRAMES,
              0.f,
              k_tuning_matrix,
              &ctx);
    if (err != SDEC_OK)
        return -1;

    aml_audio_sdec_destroy(ctx);
    return 0;
}

/*
 * Reference entry (not linked in Makefile).
 * In HAL, call create/process/destroy from your stream start/write/stop path.
 */
#if 0
int main(void)
{
    example_51_back_passthrough_s16();
    example_51_back_to_stereo_f32();
    example_hotswap_512_to_stereo();
    example_unsupported_in_force_stereo();
    example_planar_f32();
    example_custom_matrix_fc_to_left_only();
    example_create_with_matrix_table();
    return 0;
}
#endif
