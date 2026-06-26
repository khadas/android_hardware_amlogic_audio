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

#ifndef AML_AUDIO_MS12_SDEC_H
#define AML_AUDIO_MS12_SDEC_H

#include <stddef.h>

#include "aml_audio_types_def.h"

struct aml_audio_device;
struct dolby_ms12_desc;

int aml_ms12_dap_sdec_init(struct aml_audio_device *adev);

void aml_ms12_dap_sdec_destroy(struct dolby_ms12_desc *ms12);

/*
 * Convert MS12 10ch DAP raw int32 PCM (fixed L..RTF layout) to acmod/lfe layout.
 * in_channels: interleaved input channel count (e.g. MS12 DAP raw 10ch).
 * data_info_out->channel_mask must be set from acmod/lfe before the call.
 * Returns 0 when output was written to *out_buf / *out_bytes.
 * Returns -1 to passthrough the original buffer unchanged.
 */
int aml_ms12_dap_raw_pcm_ch_remap(struct aml_audio_device *adev,
                                  void *in_buf,
                                  size_t in_bytes,
                                  int in_channels,
                                  audio_data_info_t *data_info_out,
                                  void **out_buf,
                                  size_t *out_bytes);

/*
 * Route DAP raw int32 PCM to adev->sbr_channel_masks via surround_decoder.
 * Returns 0 when output was written to *out_buf / *out_bytes.
 * Returns -1 to passthrough the original buffer unchanged.
 */
int aml_ms12_dap_sdec_process_s32(struct aml_audio_device *adev,
                              void *in_buf,
                              size_t in_bytes,
                              audio_data_info_t *data_info_in,
                              audio_data_info_t *data_info_out,
                              void **out_buf,
                              size_t *out_bytes);

#endif /* AML_AUDIO_MS12_SDEC_H */
