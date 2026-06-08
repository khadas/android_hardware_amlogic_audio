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
#include <aml_audio_ms12.h>

#define MS12_MAX_EXPAND_NUM 5

typedef enum {
    MS12_EXPAND_PARAMS_TYPE_LIMIT_ENABLE = 0,
    MS12_EXPAND_PARAMS_TYPE_ENCODER_CONTROL_ENABLE,
    MS12_EXPAND_PARAMS_TYPE_ENCODER_VOLUME,
    MS12_EXPAND_PARAMS_TYPE_MAX,
} MS12_EXPAND_PARAMS_TYPE;

typedef struct ms12_expand_mixer_info_s {
    ms12_buffer_t *mix_buffer;
    int acmod[2];
    int mix_frame;
    int type;
} ms12_expand_mixer_info_t;

typedef struct ms12_expand_base_operations_s {
    void *(*open) (void *priv_data);
    void (*close) (void *handle, void *priv_data);
    int (*mix_prepare) (void *handle, void *priv_data, int process_frame);
    int (*start_stereo_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*stereo_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*end_stereo_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*start_dap_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*dap_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*end_dap_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*start_mch_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*mch_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*end_mch_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*start_enc_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*enc_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*end_enc_mix_process) (void *handle, void *priv_data, ms12_expand_mixer_info_t *mixer_info);
    int (*mix_done) (void *handle, void *priv_data);
} ms12_expand_base_operations_t;

typedef struct ms12_expand_base_third_handle_s {
    void *handle;
    void *priv_data;
    ms12_expand_base_operations_t *operation;
    int enable;
    int index;
    void *limiter;
    bool limiter_enable;
    bool volume_control_enable;
    float last_volume_for_hdmi;
    float target_volume_for_hdmi;
} ms12_expand_base_third_handle_t;

typedef struct ms12_expand_handle_s {
    ms12_expand_base_third_handle_t third_handle_list[MS12_MAX_EXPAND_NUM];
    pthread_mutex_t expand_mutex;
} ms12_expand_handle_t;

ms12_expand_handle_t *ms12_expand_init();

void ms12_expand_release(ms12_expand_handle_t *ms12_expand_handle);

int ms12_expand_set(ms12_expand_handle_t *ms12_expand_handle, int type, void *params);

int ms12_expand_mixer_callback(void *priv_data, Aml_MS12_MixerInfo_t *pstMixerInfo);

void *ms12_expand_third_party_mixer_open(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_base_operations_t *operations, void *priv_data);
void ms12_expand_third_party_mixer_close(ms12_expand_handle_t *ms12_expand_handle, void *third_handle);


