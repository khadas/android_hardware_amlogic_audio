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
 * aml_audio_sdec_wrapper.h
 *
 * Amlogic HAL wrapper: Android audio_channel_mask_t -> SDEC layout/routing.
 * Standalone from unit tests; HAL links this with surround_decoder core only.
 */

#ifndef AML_AUDIO_SDEC_WRAPPER_H
#define AML_AUDIO_SDEC_WRAPPER_H

#include <stdint.h>
#include <system/audio.h>

#include "surround_decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t         android_in_mask;
    uint32_t         android_out_mask;
    SDEC_LayoutDesc  in_layout;
    SDEC_LayoutDesc  out_layout;
    int              in_supported;
    int              force_stereo_out;
} aml_audio_sdec_route_t;

int aml_audio_sdec_in_mask_is_supported(uint32_t android_in_mask);

SDEC_Error aml_audio_sdec_layout_from_mask(uint32_t android_mask,
                                             SDEC_LayoutDesc *desc_out);

SDEC_Error aml_audio_sdec_build_route(uint32_t android_in_mask,
                                      uint32_t android_out_mask,
                                      aml_audio_sdec_route_t *route_out);

SDEC_Error aml_audio_sdec_apply_route(SDEC_Context *ctx,
                                      const aml_audio_sdec_route_t *route);

SDEC_Error aml_audio_sdec_create(uint32_t         android_in_mask,
                                 uint32_t         android_out_mask,
                                 int              block_size,
                                 float            lfe_downmix_gain,
                                 SDEC_Context   **out_ctx);

/**
 * Create with caller-supplied [out][in] matrix (bypasses auto rules until reset).
 * Pass matrix=NULL to behave like aml_audio_sdec_create().
 */
SDEC_Error aml_audio_sdec_create_with_matrix(
    uint32_t         android_in_mask,
    uint32_t         android_out_mask,
    int              block_size,
    float            lfe_downmix_gain,
    const float      matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS],
    SDEC_Context   **out_ctx);

/** Build auto-routing matrix from Android masks (preview / tuning baseline). */
SDEC_Error aml_audio_sdec_build_auto_matrix(
    uint32_t  android_in_mask,
    uint32_t  android_out_mask,
    float     lfe_downmix_gain,
    float     matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS]);

/** Replace active matrix; layouts unchanged until reconfigure. */
SDEC_Error aml_audio_sdec_set_matrix(
    SDEC_Context *ctx,
    const float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS]);

/** Restore auto matrix from current layouts + lfe_downmix_gain. */
SDEC_Error aml_audio_sdec_reset_matrix(SDEC_Context *ctx);

/** @return 1 if caller matrix is active. */
int aml_audio_sdec_is_custom_matrix(const SDEC_Context *ctx);

/** Active gain_matrix [out][in]; NULL if ctx is NULL. */
const float (*aml_audio_sdec_get_matrix(SDEC_Context *ctx,
                                        int *rows_out,
                                        int *cols_out))[SDEC_MAX_CHANNELS];

void aml_audio_sdec_destroy(SDEC_Context *ctx);

SDEC_Error aml_audio_sdec_reconfigure(uint32_t       android_in_mask,
                                      uint32_t       android_out_mask,
                                      SDEC_Context  *ctx);

/* --- interleaved PCM --- */

SDEC_Error aml_audio_sdec_process(SDEC_Context *ctx,
                                  const float *input,
                                  float *output,
                                  int frames);

SDEC_Error aml_audio_sdec_process_s16(SDEC_Context *ctx,
                                      const int16_t *input,
                                      int16_t *output,
                                      int frames);

SDEC_Error aml_audio_sdec_process_s32(SDEC_Context *ctx,
                                      const int32_t *input,
                                      int32_t *output,
                                      int frames);

/* --- planar PCM --- */

SDEC_Error aml_audio_sdec_process_planar(SDEC_Context *ctx,
                                         const float **in_planes,
                                         float **out_planes,
                                         int frames);

SDEC_Error aml_audio_sdec_process_planar_s16(SDEC_Context *ctx,
                                             const int16_t **in_planes,
                                             int16_t **out_planes,
                                             int frames);

SDEC_Error aml_audio_sdec_process_planar_s32(SDEC_Context *ctx,
                                             const int32_t **in_planes,
                                             int32_t **out_planes,
                                             int frames);

int aml_audio_sdec_in_channels(const SDEC_Context *ctx);
int aml_audio_sdec_out_channels(const SDEC_Context *ctx);

#ifdef __cplusplus
}
#endif

#endif /* AML_AUDIO_SDEC_WRAPPER_H */
