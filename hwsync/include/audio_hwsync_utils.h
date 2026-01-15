/*
 * Copyright (C) 2021 Amlogic Corporation.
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


#ifndef _AUDIO_HWSYNC_UTILS_H_
#define _AUDIO_HWSYNC_UTILS_H_
#include "audio_hwsync_wrap.h"
/* property */
#define PROPERTY_LOCAL_PASSTHROUGH_LATENCY          "vendor.media.dtv.passthrough.latencyms"
#define HWSYNC_INIT_PTS     (-10000)
#define HWSYNC_INVALID_PTS   (-20000)

#define AUDIO_PTS_DISCONTINUE_THRESHOLD (90000 * 5)

int output_stream_hwsync_prepare(struct aml_stream_out *out, int hw_sync_id);
int audio_hwsync_non_ms12_process(struct audio_stream_out *stream, const void* buffer);
int audio_hwsync_audio_process(audio_hwsync_t *p_hwsync, uint64_t apts, int *p_adjust_ms, struct aml_stream_out *src_stream);
void audio_hwsync_ms12_get_policy(struct audio_stream_out *stream);
int audio_hwsync_process_resample(struct audio_stream_out *stream);
int output_stream_hwsync_cleanup(struct aml_stream_out *out);
void *aml_mediasync_prepare(int  hw_sync_id, bool *binder_return);
void aml_mediasync_cleanup(void *mediasync);
#endif