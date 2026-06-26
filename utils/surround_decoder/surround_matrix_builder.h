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
 * surround_matrix_builder.h
 *
 * Runtime matrix generation from layout roles (passthrough / upmix / fold-down).
 */

#ifndef SURROUND_MATRIX_BUILDER_H
#define SURROUND_MATRIX_BUILDER_H

#include "surround_decoder.h"
#include "surround_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Row normalization scales each output row so sum(|coeff|) ~= 1 (headroom for downmix).
 * Undef SDEC_ENABLE_MATRIX_NORM (default): no normalization, higher level, clip risk.
 * Define SDEC_ENABLE_MATRIX_NORM: restore ITU-style row normalization.
 */
#ifndef SDEC_ENABLE_MATRIX_NORM
#define SDEC_MATRIX_NORMALIZE_ROWS(matrix, out_ch, in_ch) ((void)0)
#else
#define SDEC_MATRIX_NORMALIZE_ROWS(matrix, out_ch, in_ch) \
    sdec_matrix_normalize_rows((matrix), (out_ch), (in_ch))
#endif

float sdec_effective_lfe_gain(float gain_linear);

void sdec_matrix_clear(float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS]);

void sdec_matrix_normalize_rows(float matrix[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS],
                                int out_ch, int in_ch);

#ifdef __cplusplus
}
#endif

#endif /* SURROUND_MATRIX_BUILDER_H */
