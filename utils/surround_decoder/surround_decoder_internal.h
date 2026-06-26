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
 * surround_decoder_internal.h
 *
 * Shared context definition for surround_decoder.c and surround_process.c.
 * Not part of the public API.
 */

#ifndef SURROUND_DECODER_INTERNAL_H
#define SURROUND_DECODER_INTERNAL_H

#include <stdint.h>

#include "surround_decoder.h"
#include "surround_layout.h"

#define SDEC_COEFF_ZERO_EPS 1.0e-8f

typedef float SDEC_MatrixBuf[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS];

typedef struct sdec_mix_term_s {
    uint8_t in_index;
    float   coeff;
} sdec_mix_term_t;

struct SDEC_Context {
    SDEC_LayoutDesc     in_layout;
    SDEC_LayoutDesc     out_layout;
    int                 in_channels;
    int                 out_channels;
    int                 block_size;
    int                 max_process_frames;
    float               lfe_downmix_gain;
    int                 use_custom_matrix;

    SDEC_MatrixBuf      base_matrix;
    SDEC_MatrixBuf      gain_matrix;
    SDEC_ChannelParams  ch_params[SDEC_MAX_CHANNELS];

    int                 mix_term_counts[SDEC_MAX_CHANNELS];
    sdec_mix_term_t     mix_terms[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS];
} __attribute__((aligned(64)));

void sdec_rebuild_gain_matrix(SDEC_Context *ctx);

SDEC_Error sdec_apply_layouts(SDEC_Context *ctx,
                              const SDEC_LayoutDesc *in_layout,
                              const SDEC_LayoutDesc *out_layout,
                              const float (*matrix)[SDEC_MAX_CHANNELS]);

SDEC_Error sdec_build_auto_matrix(SDEC_Context *ctx);

#endif /* SURROUND_DECODER_INTERNAL_H */
