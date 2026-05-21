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

#ifndef _AUDIO_HW_MS12_EXPAND_APP_H_
#define _AUDIO_HW_MS12_EXPAND_APP_H_

#include "aml_fast_mixer.h"

#define MS12_EXPAND_MIX_DISABLE_PROP    "persist.vendor.media.audio.ms12.expand_mix.disable"


/* add input port to ms12_expand_sys mixer */
int ms12_expand_sys_mix_inport_add(void *fast_mixer, aml_fast_mixer_inport_param_st *param);

/* remove an input port from ms12_expand_sys mixer */
int ms12_expand_sys_mix_inport_remove(void *fast_mixer, int port_id);

/* write data to ms12_expand_sys mixer input port */
int ms12_expand_sys_mix_inport_write(void *fast_mixer, int port_id, const void *buffer, int bytes);

/* get the available frames of ms12_expand_sys mixer input port */
int ms12_expand_sys_mix_inport_avail_frames(void *fast_mixer, int port_id);

/* get the position or timestamp of ms12_expand_sys mixer input port */
int ms12_expand_sys_mix_inport_get_position(void *fast_mixer, int port_id, uint64_t *frames, struct timespec *timestamp);

/* send a message to ms12_expand_sys mixer input port */
void ms12_expand_sys_mix_inport_send_msg(void *fast_mixer, int port_id, aml_fast_mixer_msg_t msg);

/* open ms12_expand_sys handle */
void *ms12_open_expand_sys_handle(void *ms12_expand_handle, void *fast_mixer);

/* close ms12_expand_sys handle */
void ms12_close_expand_sys_handle(void *ms12_expand_handle, void *expand_sys_handle);

/* create adev global ms12_expand_sys_mixer */
void adev_create_ms12_expand_sys_mixer(struct aml_audio_device *adev);

/* destroy adev global ms12_expand_sys_mixer */
void adev_destroy_ms12_expand_sys_mixer(struct aml_audio_device *adev);

/* set ms12_expand_sys_mixer enable flag */
void set_ms12_expand_sys_mixer_enable(bool enable);

/* get ms12_expand_sys_mixer enable flag */
bool get_ms12_expand_sys_mixer_enable(void);




/*********************  expand post handle  ***********************/

/* open ms12_expand_post handle */
void *ms12_open_expand_post_handle(void *ms12_expand_handle, void *fast_mixer);

/* close ms12_expand_post handle */
void ms12_close_expand_post_handle(void *ms12_expand_handle, void *expand_post_handle);

/* get ms12_expand_post enable flag */
bool get_ms12_expand_post_enable(void);

/* get ms12_expand_post read frames */
int get_ms12_expand_post_read_frames(void *handle);

/* set ms12_expand_post read frames */
void set_ms12_expand_post_read_frames(void *handle, int value);




/*********************  expand dts handle  ***********************/

/* open ms12_expand_post handle */
void *ms12_open_expand_dts_handle(void *ms12_expand_handle);

/* close ms12_expand_post handle */
void ms12_close_expand_dts_handle(void *ms12_expand_handle, void *expand_dts_handle);

/* add input port to ms12_expand_dts handle */
int ms12_expand_dts_mix_inport_add(void *handle, aml_fast_mixer_pcm_t pcm_type, aml_fast_mixer_inport_param_st *param);

/* remove an input port from ms12_expand_dts handle */
int ms12_expand_dts_mix_inport_remove(void *handle, aml_fast_mixer_pcm_t pcm_type);

/*Determine whether reinit mixer inport*/
bool ms12_expand_dts_mix_inport_compatible(void *handle, aml_fast_mixer_pcm_t pcm_type, int ch_num);

/* write data to ms12_expand_dts handle */
int ms12_expand_dts_mix_inport_write(void *handle, aml_fast_mixer_pcm_t pcm_type, const void *buffer, int bytes);

/* get the available frames of ms12_expand_dts handle */
int ms12_expand_dts_mix_inport_avail_frames(void *handle, aml_fast_mixer_pcm_t pcm_type);

/* get the position or timestamp of ms12_expand_dts handle */
int ms12_expand_dts_mix_inport_get_position(void *handle, aml_fast_mixer_pcm_t pcm_type, uint64_t *frames, struct timespec *timestamp);

/* send a message to ms12_expand_dts handle */
void ms12_expand_dts_mix_inport_send_msg(void *handle, aml_fast_mixer_msg_t msg);

#endif
