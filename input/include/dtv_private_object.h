/*
* Copyright (C) 2017 Amlogic Corporation.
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


#ifndef DTV_PRIVATE_OBJECT_H_
#define DTV_PRIVATE_OBJECT_H_

#include <sys/types.h>
#include <pthread.h>
#include <system/audio.h>
#include "dtv_audio_wrapper.h"
struct dtv_private_object {
    void *aml_dtv_audio_context;
    struct dtv_audio_operations *dtv_audio_op;
    pthread_mutex_t dtv_lock;
    /*
      AudioHalWrapper set volume , dtv_volume range [0, 1]
      set process: TsPlayer::SetAudioVolume(volume) -> dtv_volume
    */
    bool is_multi_demux;
    bool singledmx_nontunnel;
    bool dev2mix_patch;
};

struct aml_audio_device;

struct aml_dtv_audio_context *get_dtv_audio_context(struct aml_audio_device *adev);

void enable_dtv_multi_demux(struct aml_audio_device *adev, int enable);
bool is_dtv_multi_demux(struct aml_audio_device *adev);

void enable_singledmx_nontunnel(struct aml_audio_device *adev __unused, int enable);

bool is_dtv_singledmx_nontunnel(struct aml_audio_device *adev __unused);
bool is_dtv_dev2mix_patch(struct aml_audio_device *adev __unused);

//lock & unlock
void acquire_dtv_mutex_lock(struct aml_audio_device *adev);
void release_dtv_mutex_lock(struct aml_audio_device *adev);
//new & init & release instance
int init_dtv_object(struct aml_audio_device *adev);
int destroy_dtv_object(struct aml_audio_device *adev);

int enable_dtv_patch_for_tuner_framework_wrapper(void *config, void *stream);

int disable_dtv_patch_for_tuner_framework_wrapper(void *stream);

void dtv_audio_sync_prepare_wrapper(void *dec, void *audioBuffer);

void dtv_audio_sync_ms12_raw_check_in_wrapper (void *stream, void *abuffer);

void dtv_audio_sync_nonms12_pts_update_wrapper(void *stream, void *dec_pcm_data, int frame_size);

unsigned int dtv_audio_sync_non_ms12_process_wrapper(void *stream, void *abuffer);

int aml_dtvsync_ms12_process_resample_wrapper(void *stream, void *p_policy);

void aml_dtvsync_ms12_get_policy_wrapper(void *stream);

int get_dtv_sound_channel_mode_wrapper(void *stream);

int set_dtv_parameters_wrapper(void *dev,void *parms);

int get_dtv_parameters_wrapper(void *dev, const char *keys);
int dtv_patch_get_latency_wrapper(void *dev);
int dtv_patch_get_es_pts_dts_flag_wrapper(void *dev);

int dtv_patch_get_cmd_close_status_wrapper(void *dev);
int dtv_patch_get_decoder_fmt_wrapper(void *dev);

int dtv_patch_get_ac4_acivie_res_id_wrapper(void *dev);

int dtv_patch_get_stream_channels_wrapper(void *dev, int *dtv_NchOriginal, int *dtv_lfepresent);
int dtv_patch_set_source_gain_by_address_wrapper(float gain, const char *address);

int create_dtv_cmd_process_thread_wrapper(void *context);
int dtv_patch_get_audio_cache_wrapper(void *dev);

int release_dtv_cmd_process_thread_wrapper(void *context);
int release_dtv_patch_wrapper(void *audio_patch);
int create_dtv_patch_wrapper(void **audio_patch, int input, int output);

#endif
