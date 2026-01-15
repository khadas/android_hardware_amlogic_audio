/*
 * Copyright (C) 2010 Amlogic Corporation.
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

#ifndef _AUDIO_HWSYNC_WRAP_H_
#define _AUDIO_HWSYNC_WRAP_H_

#include <stdbool.h>
#include "../audio_mediasync_wrap.h"
#include "audio_hwsync.h"

int aml_hwsync_wrap_get_vpts(audio_hwsync_t *p_hwsync, uint32_t *pts);
int aml_hwsync_wrap_get_firstvpts(audio_hwsync_t *p_hwsync, uint32_t *pts);
void aml_hwsync_wrap_set_pause(audio_hwsync_t *p_hwsync);
void aml_hwsync_wrap_set_resume(audio_hwsync_t *p_hwsync);
void aml_hwsync_wrap_set_stop(audio_hwsync_t *p_hwsync);
int aml_hwsync_wrap_set_start_pts(audio_hwsync_t *p_hwsync, uint32_t pts);
int aml_hwsync_wrap_set_start_pts64(audio_hwsync_t *p_hwsync,uint64_t pts);
int aml_hwsync_wrap_get_pts(audio_hwsync_t *p_hwsync, uint64_t *pts);
int aml_hwsync_wrap_reset_pcrscr(audio_hwsync_t *p_hwsync, uint64_t pts);
int aml_hwsync_wrap_force_reset_pcrscr(audio_hwsync_t *p_hwsync, uint64_t pts);
int aml_hwsync_wrap_reset_pcrscr_speed(audio_hwsync_t *p_hwsync, uint64_t pts, float speed, bool forceUpdate);
bool aml_hwsync_wrap_get_id(void *mediasync, int32_t* id);
bool aml_hwsync_wrap_set_id(void *mediasync, uint32_t id);
bool aml_hwsync_wrap_set_static_id(audio_hwsync_t *p_hwsync, uint32_t id);

void aml_hwsync_wrap_set_playback_rate(audio_hwsync_t *p_hwsync, float rate);
void aml_hwsync_wrap_get_playback_rate(audio_hwsync_t *p_hwsync, float *rate);


void aml_hwsync_wrap_wait_video_start(audio_hwsync_t *p_hwsync, uint32_t wait_count);
void aml_hwsync_wrap_wait_video_drop(audio_hwsync_t *p_hwsync, uint64_t cur_pts, uint32_t wait_count);
void aml_hwsync_wait_video_start(audio_hwsync_t *p_hwsync);
void aml_hwsync_wait_video_drop(audio_hwsync_t *p_hwsync, uint64_t cur_pts);

bool aml_audio_hwsync_update_threshold(audio_hwsync_t *p_hwsync);

void* aml_hwsync_wrap_mediasync_create(void);
bool aml_hwsync_wrap_mediasync_destroy(void *mediasync);

void aml_hwsync_wrap_is_amaster(audio_hwsync_t *p_hwsync, bool *b_amaster);
void aml_hwsync_wrap_set_amaster(audio_hwsync_t *p_hwsync, bool b_amster);
bool aml_hwsync_wrap_setparameter(audio_hwsync_t *p_dtvsync, mediasync_parameter type, void* arg);
bool aml_hwsync_wrap_setPause(audio_hwsync_t *p_hwsync, bool pause);
bool aml_hwsync_wrap_reset(audio_hwsync_t *p_hwsync);
bool aml_hwsync_wrap_queue_audio_frame(audio_hwsync_t *p_hwsync, struct mediasync_audio_queue_info* info);
bool check_support_mediasync(void);



#endif
