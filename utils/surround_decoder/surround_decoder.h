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
 * @file surround_decoder.h
 *
 * Layout-only multi-channel surround decoder (v3.0).
 * All routing is defined by SDEC_LayoutDesc / SDEC_Layout preset — no channel-count inference.
 *
 * Threading model:
 * - One SDEC_Context is not thread-safe; caller must serialize create/destroy/reconfigure/process.
 * - All process entry points are real-time safe: no heap alloc, no I/O, no logging.
 */

#ifndef SURROUND_DECODER_H
#define SURROUND_DECODER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SDEC_MAX_CHANNELS        12
#define SDEC_VERSION_MAJOR       3
#define SDEC_VERSION_MINOR       1
#define SDEC_LFE_DOWNMIX_DEFAULT 0.707106781f

/** Normalized PCM full-scale constants used by s16/s32 process paths. */
#define SDEC_PCM_S16_SCALE       32768.0f
#define SDEC_PCM_S32_SCALE       2147483648.0f

typedef enum {
    SDEC_CH_L   = 0,
    SDEC_CH_R   = 1,
    SDEC_CH_C   = 2,
    SDEC_CH_LFE = 3,
    SDEC_CH_LS  = 4,
    SDEC_CH_RS  = 5,
    SDEC_CH_LRS = 6,
    SDEC_CH_RRS = 7,
    SDEC_CH_LTF = 8,
    SDEC_CH_RTF = 9,
    SDEC_CH_LTR = 10,
    SDEC_CH_RTR = 11
} SDEC_ChannelIndex;

typedef enum {
    SDEC_ROLE_NONE = 0,
    SDEC_ROLE_MONO,
    SDEC_ROLE_FL,
    SDEC_ROLE_FR,
    SDEC_ROLE_FC,
    SDEC_ROLE_LFE,
    SDEC_ROLE_SL,
    SDEC_ROLE_SR,
    SDEC_ROLE_RL,
    SDEC_ROLE_RR,
    SDEC_ROLE_BC,
    SDEC_ROLE_TFL,
    SDEC_ROLE_TFR,
    SDEC_ROLE_TRL,
    SDEC_ROLE_TRR,
    SDEC_ROLE_TSL,
    SDEC_ROLE_TSR
} SDEC_ChannelRole;

typedef enum {
    SDEC_LAYOUT_CUSTOM  = 0,
    SDEC_LAYOUT_MONO    = 1,
    SDEC_LAYOUT_STEREO  = 2,
    SDEC_LAYOUT_21      = 210,
    SDEC_LAYOUT_30      = 3,
    SDEC_LAYOUT_31      = 310,
    SDEC_LAYOUT_40      = 4,
    SDEC_LAYOUT_41      = 410,
    SDEC_LAYOUT_50      = 5,
    SDEC_LAYOUT_51      = 6,
    SDEC_LAYOUT_60      = 600,
    SDEC_LAYOUT_61      = 607,
    SDEC_LAYOUT_70      = 700,
    SDEC_LAYOUT_71      = 8,
    SDEC_LAYOUT_512     = 802,
    SDEC_LAYOUT_514     = 1014,
    SDEC_LAYOUT_712     = 1002,
    SDEC_LAYOUT_714     = 1204
} SDEC_Layout;

typedef enum {
    SDEC_FORMAT_PCM_S16 = 0,
    SDEC_FORMAT_PCM_S32,
    SDEC_FORMAT_PCM_F32
} SDEC_SampleFormat;

typedef enum {
    SDEC_OK            =  0,
    SDEC_ERR_NULL      = -1,
    SDEC_ERR_PARAM     = -2,
    SDEC_ERR_ALLOC     = -3,
    SDEC_ERR_NOT_INIT  = -4
} SDEC_Error;

typedef struct {
    float gain_linear;
    float mute;
    float delay_samples;
} SDEC_ChannelParams;

typedef struct {
    SDEC_Layout         layout_id;
    int                 count;
    SDEC_ChannelRole    roles[SDEC_MAX_CHANNELS];
} SDEC_LayoutDesc;

typedef struct {
    SDEC_LayoutDesc     in_layout;
    SDEC_LayoutDesc     out_layout;
    int                 block_size;
    /** <=0 uses SDEC_LFE_DOWNMIX_DEFAULT when output has no LFE channel */
    float               lfe_downmix_gain;
    /** Non-NULL: use caller-supplied matrix instead of auto-generation. */
    const float (*custom_matrix)[SDEC_MAX_CHANNELS];
} SDEC_Config;

typedef struct SDEC_Context SDEC_Context;

int surround_decoder_layout_channel_count(SDEC_Layout layout);

SDEC_Error surround_decoder_layout_from_preset(SDEC_Layout layout,
                                                 SDEC_LayoutDesc *desc_out);

SDEC_Error surround_decoder_config_from_presets(SDEC_Layout in_layout,
                                                  SDEC_Layout out_layout,
                                                  int block_size,
                                                  SDEC_Config *cfg_out);

SDEC_Error surround_decoder_build_matrix(const SDEC_LayoutDesc *in_layout,
                                           const SDEC_LayoutDesc *out_layout,
                                           float matrix_out[SDEC_MAX_CHANNELS]
                                                           [SDEC_MAX_CHANNELS]);

SDEC_Error surround_decoder_build_matrix_ex(
    const SDEC_LayoutDesc *in_layout,
    const SDEC_LayoutDesc *out_layout,
    float lfe_downmix_gain,
    float matrix_out[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS]);

SDEC_Error surround_decoder_create(const SDEC_Config *cfg,
                                   SDEC_Context **out_ctx);

void surround_decoder_destroy(SDEC_Context *ctx);

SDEC_Error surround_decoder_reconfigure(
    SDEC_Context *ctx,
    const SDEC_LayoutDesc *in_layout,
    const SDEC_LayoutDesc *out_layout,
    const float (*matrix)[SDEC_MAX_CHANNELS]);

SDEC_Error surround_decoder_set_preset(SDEC_Context *ctx,
                                       SDEC_Layout in_layout,
                                       SDEC_Layout out_layout);

SDEC_Error surround_decoder_set_lfe_downmix_gain(SDEC_Context *ctx,
                                                 float gain_linear);

/**
 * Replace routing matrix with caller-supplied [out][in] coefficients.
 * Layouts are unchanged; auto-matrix rules are bypassed until reset.
 */
SDEC_Error surround_decoder_set_matrix(
    SDEC_Context *ctx,
    const float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS]);

/** Regenerate matrix from current layouts and lfe_downmix_gain. */
SDEC_Error surround_decoder_reset_matrix(SDEC_Context *ctx);

/** @return 1 if a caller-supplied matrix is active, else 0. */
int surround_decoder_is_custom_matrix(const SDEC_Context *ctx);

SDEC_Error surround_decoder_set_channel_params(SDEC_Context *ctx,
                                               int ch,
                                               const SDEC_ChannelParams *params);

/* --- float PCM (interleaved / planar) --- */

SDEC_Error surround_decoder_process(SDEC_Context *ctx,
                                    const float *input,
                                    float *output,
                                    int frames);

SDEC_Error surround_decoder_process_planar(SDEC_Context *ctx,
                                           const float **in_planes,
                                           float **out_planes,
                                           int frames);

/* --- int16 PCM --- */

SDEC_Error surround_decoder_process_s16(SDEC_Context *ctx,
                                        const int16_t *input,
                                        int16_t *output,
                                        int frames);

SDEC_Error surround_decoder_process_planar_s16(SDEC_Context *ctx,
                                               const int16_t **in_planes,
                                               int16_t **out_planes,
                                               int frames);

/* --- int32 PCM --- */

SDEC_Error surround_decoder_process_s32(SDEC_Context *ctx,
                                        const int32_t *input,
                                        int32_t *output,
                                        int frames);

SDEC_Error surround_decoder_process_planar_s32(SDEC_Context *ctx,
                                               const int32_t **in_planes,
                                               int32_t **out_planes,
                                               int frames);

const float (*surround_decoder_get_matrix(SDEC_Context *ctx,
                                          int *rows_out,
                                          int *cols_out))[SDEC_MAX_CHANNELS];

const SDEC_LayoutDesc *surround_decoder_get_in_layout(SDEC_Context *ctx);
const SDEC_LayoutDesc *surround_decoder_get_out_layout(SDEC_Context *ctx);

const char *surround_decoder_strerror(SDEC_Error err);

#ifdef __cplusplus
}
#endif

#endif /* SURROUND_DECODER_H */
