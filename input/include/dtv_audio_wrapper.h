/*
 * Copyright (C) 2023 The Android Open Source Project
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


#ifndef _DTV_AUDIO_WRAPPER_H_
#define _DTV_AUDIO_WRAPPER_H_
int dtv_audio_wrapper_init(void *phandle);
int dtv_audio_wrapper_destroy(void *phandle);

typedef struct dtv_audio_operations {
    bool initied;
    void *phandle;
    int (*enable_dtv_patch_for_tuner_framework)(void *config, void *stream);
    int (*disable_dtv_patch_for_tuner_framework)(void *stream);
    void (*dtv_audio_sync_prepare) (void *aml_dec, void *audioBuffer);
    void (*dtv_audio_sync_ms12_raw_check_in) (void *stream, void *abuffer);
    void (*dtv_audio_sync_nonms12_pts_update)(void *stream, void *dec_pcm_data, int frame_size);
    unsigned int (*dtv_audio_sync_non_ms12_process)(void *stream, void *abuffer);
    int (*aml_dtvsync_ms12_process_resample)(void *stream, void *p_policy);
    void (*aml_dtvsync_ms12_get_policy)(void *stream);
    int (*get_dtv_sound_channel_mode)(void *stream);

    int (*set_dtv_parameters)(void *dev,void *parms);
    int (*get_dtv_parameters)(void *dev, const char *keys);
    int (*dtv_patch_get_latency)(void *aml_dev);
    int (*dtv_patch_get_es_pts_dts_flag)(void *aml_dev);
    int (*dtv_patch_get_cmd_close_status)(void *aml_dev);
    int (*dtv_patch_get_decoder_fmt)(void *aml_dev);
    int (*dtv_patch_get_audio_cache)(void *aml_dev);
    int (*dtv_patch_get_ac4_acivie_res_id)(void *aml_dev);
    int (*dtv_patch_get_stream_channels)(void *aml_dev, int *dtv_NchOriginal, int *dtv_lfepresent);
    int (*dtv_patch_set_source_gain_by_address)(float gain, const char *address);

    int (*create_dtv_cmd_process_thread)(void *context);
    int (*release_dtv_cmd_process_thread)(void *context);

    int (*release_dtv_patch)(void *audio_patch);
    int (*create_dtv_patch)(void **audio_patch, int input,
                     int output);
} dtv_audio_operations_t;


#endif
