/*
* Copyright 2023 Amlogic Inc. All rights reserved.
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

#ifndef _AML_AUDIO_LOUDNESS_H_
#define _AML_AUDIO_LOUDNESS_H_

#include "iva.h"
#include "iva_audio_dlc.h"
#include "aml_ringbuffer.h"
#include <system/audio.h>
#include <hardware/audio_effect.h>

typedef struct audio_dlc_libraries_context_s {
    //dlopen libaaisdk.so
    void *dl_handle;

    aai_iva_dlc_handle_t iva_handle;

    /* DLC API function pointers (match prototypes declared above) */
    aai_iva_dlc_handle_t (*iva_init)(aai_iva_dlc_param_t *pt_dlc_param);
    IVA_STATUS_E (*iva_param_get)(aai_iva_dlc_handle_t iva_dlc_handle,
                                  aai_iva_dlc_param_t *pt_dlc_param);
    IVA_STATUS_E (*iva_param_set)(aai_iva_dlc_handle_t iva_dlc_handle,
                                  aai_iva_dlc_param_t *pt_dlc_param);
    IVA_STATUS_E (*iva_process)(aai_iva_dlc_handle_t iva_dlc_handle,
                                aai_iva_dlc_input_t *pt_dlc_input,
                                aai_iva_dlc_output_t *pt_dlc_output);
    IVA_STATUS_E (*iva_deinit)(aai_iva_dlc_handle_t iva_dlc_handle);
} audio_dlc_libraries_context_t;

typedef struct aml_audio_loudness_module_s {
    audio_dlc_libraries_context_t iva_lib_context;
    aai_iva_dlc_param_t stDlcParam;

    audio_config_base_t audio_config;
    audio_channel_mask_t channel_mask;
    int channel_width;
    int process_channel_width;

    bool enable;
    float gain;

    ring_buffer_t input_rbuffer;
    ring_buffer_t output_rbuffer;
    /*process one block 512 frames, framessize (sizeof(int32_t) * ch )*/
    int process_buffer_size;
    void* process_in_buffer;
    void* process_out_buffer;
    void* process_pick_buffer;

    /* unify the volume gain */
    int music_gain;
    //volume to DB
    float volume_gain;
    float compensation_gain;
} aml_audio_loudness_module_t;

void* aml_open_audio_loudness_module(audio_config_base_t *audio_config, int32_t channel_width);
int aml_close_audio_loudness_module(void* handle);
int aml_audio_loudness_module_process(void *handle, audio_buffer_t *inBuf, audio_buffer_t *outBuf);
int aml_set_audio_loudness_enable(void *handle, bool enable);
int aml_get_audio_loudness_enable(void *handle);
int aml_set_audio_loudness_gain(void *handle, int mode);
int aml_get_audio_loudness_gain(void *handle);
int aml_update_audio_loudness_volume(void *handle, int32_t music_gain);

#endif /* _AML_AUDIO_ENHANCEMENT_H_ */
