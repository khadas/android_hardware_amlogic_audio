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
#define LOG_TAG "audio_hw_ms12_expand"

#include <audio_hw_ms12_expand.h>
#include <cutils/log.h>
#include <pthread.h>
#include "aml_audio_limiter.h"
#include "audio_data_process.h"
#include "audio_hw_ms12_v2.h"
#include "aml_dump_debug.h"

#include "aml_audio_device_manager.h"
#include "aml_android_utils.h"
#include "aml_volume_utils.h"

static int find_available_third_handle(ms12_expand_handle_t *ms12_expand_handle);
static int get_third_handle(ms12_expand_handle_t *ms12_expand_handle, void *third_handle);
int expand_mixer_prepare(ms12_expand_handle_t *ms12_expand_handle, int mix_frame);
int expand_stereo_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info);
int expand_dap_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info);
int expand_mch_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info);
int expand_enc_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info);
int expand_mixer_done(ms12_expand_handle_t *ms12_expand_handle);

static int find_available_third_handle(ms12_expand_handle_t *ms12_expand_handle) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;
    int index = -1;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable == 0) {
            index = i;
            ALOGI("%s id %d", __func__, index);
            break;
        }
    }

    if (index == -1) {
        ALOGE("%s third handle full.", __func__);
    }
    return index;
}

static int get_third_handle(ms12_expand_handle_t *ms12_expand_handle, void *third_handle) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;
    int index = -1;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable == 1 && tmp_third_handle->handle &&
            tmp_third_handle->handle == third_handle) {
            index = i;
            break;
        }
    }
    return index;

}

static int ms12_expand_limit_process(ms12_expand_base_third_handle_t *third_handle, ms12_expand_mixer_info_t *mixer_info)
{
    int ret = 0;
    bool limiter_enable = third_handle->limiter_enable;
    audio_format_t data_format = AUDIO_FORMAT_PCM_FLOAT;  // currently is fixed on float data;
    bool dump_enable = get_debug_value(AML_DUMP_AUDIOHAL_FAST_MIXER);

    ms12_buffer_t *tmp_mix_buffer = mixer_info->mix_buffer;
    void **ppdata = tmp_mix_buffer->data;
    int frames = mixer_info->mix_frame;
    audio_channel_mask_t channelMask = ms12_acmod_convert_to_channel_mask(mixer_info->acmod[0], mixer_info->acmod[1]);
    int ch_num = audio_channel_count_from_out_mask(channelMask);
    aml_planar_buf_st planar_buf;

    if (limiter_enable) {
        if (third_handle->limiter == NULL) {
            void *limiter = aml_audio_limiter_new(data_format);
            int release_time_ms = AML_NORMAL_MIXER_RELEASE_TIME_MS;
            int process_frames = AML_NORMAL_MIXER_PROC_FRAMES;

            if (limiter == NULL) {
                ALOGE("%s aml_audio_limiter_new fail !", __func__);
                return -1;
            }
            third_handle->limiter = limiter;

            ret = aml_audio_limiter_set(limiter, 1.0f, 1, release_time_ms, process_frames);
            if (ret != 0) {
                ALOGE("%s : aml_audio_limiter_set fail", __func__);
                aml_audio_limiter_free(limiter);
                third_handle->limiter = NULL;
                return -1;
            } else {
                aml_audio_limiter_enable(limiter, true);
            }
        }

        aml_planar_fill_buf(&planar_buf, ppdata, frames, ch_num, data_format);
        aml_audio_limiter_planar_process(third_handle->limiter, &planar_buf, &planar_buf, data_format);
    }

    if (dump_enable && ch_num > 0 && mixer_info->type == MIXER_BUFFER_ENC) {
        const char *filepath = "/data/vendor/audiohal/sys_exp_enc_af_limiter.pcm";
        aml_dump_audio_bitstreams(filepath, ppdata[0], frames*4);
    }

    return 0;
}

int expand_mixer_prepare(ms12_expand_handle_t *ms12_expand_handle, int mix_frame) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->mix_prepare) {
            tmp_third_handle->operation->mix_prepare(tmp_third_handle->handle, tmp_third_handle->priv_data, mix_frame);
        }
    }

    return 0;
}

int expand_stereo_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->start_stereo_mix_process) {
            tmp_third_handle->operation->start_stereo_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->stereo_mix_process) {
            tmp_third_handle->operation->stereo_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->end_stereo_mix_process) {
            tmp_third_handle->operation->end_stereo_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    return 0;
}

int expand_dap_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->start_dap_mix_process) {
            tmp_third_handle->operation->start_dap_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->dap_mix_process) {
            tmp_third_handle->operation->dap_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->end_dap_mix_process) {
            tmp_third_handle->operation->end_dap_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    return 0;
}

int expand_mch_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->start_mch_mix_process) {
            tmp_third_handle->operation->start_mch_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->mch_mix_process) {
            tmp_third_handle->operation->mch_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->end_mch_mix_process) {
            tmp_third_handle->operation->end_mch_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    return 0;
}

int expand_enc_mixer_process(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_mixer_info_t *mixer_info) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->start_enc_mix_process) {
            tmp_third_handle->operation->start_enc_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->enc_mix_process) {
            tmp_third_handle->operation->enc_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->end_enc_mix_process) {
            tmp_third_handle->operation->end_enc_mix_process(tmp_third_handle->handle, tmp_third_handle->priv_data, mixer_info);
        }
    }

    return 0;
}

int expand_mixer_done(ms12_expand_handle_t *ms12_expand_handle) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle
            && tmp_third_handle->operation && tmp_third_handle->operation->mix_done) {
            tmp_third_handle->operation->mix_done(tmp_third_handle->handle, tmp_third_handle->priv_data);
        }
    }

    return 0;
}

ms12_expand_handle_t *ms12_expand_init() {
    ms12_expand_handle_t *expand_handle = NULL;
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    expand_handle = (ms12_expand_handle_t *)malloc(sizeof(ms12_expand_handle_t));
    if (expand_handle == NULL) {
        ALOGE("%s fail.", __func__);
        goto INIT_FAIL;
    }

    if (pthread_mutex_init(&expand_handle->expand_mutex, NULL)) {
        ALOGE("%s pthread_mutex_init(expand_mutex) failed", __func__);
        goto INIT_FAIL;
    }

    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &expand_handle->third_handle_list[i];
        tmp_third_handle->enable = 0;
        tmp_third_handle->handle = NULL;
        tmp_third_handle->priv_data = NULL;
        tmp_third_handle->operation = NULL;
        tmp_third_handle->index = i;
        tmp_third_handle->limiter = NULL;
        tmp_third_handle->limiter_enable = true;  // limiter has delay buffer, not support dynamically enable/disable
        tmp_third_handle->volume_control_enable = false;
        tmp_third_handle->last_volume_for_hdmi = 1.0f;
        tmp_third_handle->target_volume_for_hdmi = 1.0f;
    }
    return expand_handle;

INIT_FAIL:
    if (expand_handle != NULL) {
        free(expand_handle);
    }
    return NULL;
}

void ms12_expand_release(ms12_expand_handle_t *ms12_expand_handle) {
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;
    int i = 0;

    if (ms12_expand_handle == NULL) {
        return;
    }

    pthread_mutex_lock(&ms12_expand_handle->expand_mutex);
    // close all third party
    for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
        tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
        if (tmp_third_handle->enable && tmp_third_handle->handle && tmp_third_handle->operation) {
            tmp_third_handle->operation->close(tmp_third_handle->handle, tmp_third_handle->priv_data);
            tmp_third_handle->handle = NULL;
            tmp_third_handle->priv_data = NULL;
            tmp_third_handle->enable = 0;
        }
        if (tmp_third_handle->limiter) {
            aml_audio_limiter_free(tmp_third_handle->limiter);
            tmp_third_handle->limiter = NULL;
        }
        tmp_third_handle->limiter_enable = false;
    }
    pthread_mutex_unlock(&ms12_expand_handle->expand_mutex);

    pthread_mutex_destroy(&ms12_expand_handle->expand_mutex);

    if (ms12_expand_handle != NULL) {
        free(ms12_expand_handle);
    }
    return;
}

void ms12_expand_volume_process(ms12_expand_base_third_handle_t *third_handle, ms12_expand_mixer_info_t *mixer_info)
{
    ms12_buffer_t *tmp_mix_buffer = mixer_info->mix_buffer;
    bool dump_enable = get_debug_value(AML_DUMP_AUDIOHAL_FAST_MIXER);

    void **ppdata = tmp_mix_buffer->data;
    int frames = mixer_info->mix_frame;
    audio_channel_mask_t channelMask = ms12_acmod_convert_to_channel_mask(mixer_info->acmod[0], mixer_info->acmod[1]);
    int ch_num = audio_channel_count_from_out_mask(channelMask);
    if (dump_enable && third_handle) {
        ALOGI("%s line %d volume_control_enable %d\n", __func__, __LINE__, third_handle->volume_control_enable);
    }

    if (third_handle && third_handle->volume_control_enable && (mixer_info->type == MIXER_BUFFER_ENC)) {
        if (dump_enable) {
            ALOGI("%s line %d last_volume_for_hdmi %f target_volume_for_hdmi %f\n", __func__, __LINE__, third_handle->last_volume_for_hdmi, third_handle->target_volume_for_hdmi);
        }
        for (int ch = 0; ch < ch_num; ++ch)
        {
            apply_volume_fade_float(third_handle->last_volume_for_hdmi, third_handle->target_volume_for_hdmi, (float *)ppdata[ch], frames, true);
        }
        third_handle->last_volume_for_hdmi = third_handle->target_volume_for_hdmi;
    }

    return ;
}

int ms12_expand_mixer_callback(void *priv_data, Aml_MS12_MixerInfo_t *pstMixerInfo) {
    ms12_expand_handle_t *expand_handle = (ms12_expand_handle_t *)priv_data;
    ms12_expand_mixer_info_t mixer_info;
    ms12_expand_base_third_handle_t *third_handle = NULL;

    if (expand_handle == NULL) {
        return 0;
    }
    pthread_mutex_lock(&expand_handle->expand_mutex);
    expand_mixer_prepare(expand_handle, pstMixerInfo->process_frame);
    if (pstMixerInfo->buffer[MIXER_BUFFER_STEREO]) {
        mixer_info.mix_buffer = pstMixerInfo->buffer[MIXER_BUFFER_STEREO];
        mixer_info.acmod[0] = pstMixerInfo->buffer_acmod[MIXER_BUFFER_STEREO];
        mixer_info.acmod[1] = pstMixerInfo->buffer_lfe[MIXER_BUFFER_STEREO];
        mixer_info.mix_frame = pstMixerInfo->process_frame;
        mixer_info.type = MIXER_BUFFER_STEREO;
        expand_stereo_mixer_process(expand_handle, &mixer_info);
        third_handle = &expand_handle->third_handle_list[MIXER_BUFFER_STEREO];
        ms12_expand_limit_process(third_handle, &mixer_info);
    }

    if (pstMixerInfo->buffer[MIXER_BUFFER_DAP]) {
        mixer_info.mix_buffer = pstMixerInfo->buffer[MIXER_BUFFER_DAP];
        mixer_info.acmod[0] = pstMixerInfo->buffer_acmod[MIXER_BUFFER_DAP];
        mixer_info.acmod[1] = pstMixerInfo->buffer_lfe[MIXER_BUFFER_DAP];
        mixer_info.mix_frame = pstMixerInfo->process_frame;
        mixer_info.type = MIXER_BUFFER_DAP;
        expand_dap_mixer_process(expand_handle, &mixer_info);
        third_handle = &expand_handle->third_handle_list[MIXER_BUFFER_DAP];
        ms12_expand_limit_process(third_handle, &mixer_info);

        // sometimes dts request lpcm71(while ms12v28 max support lpcm51), should override acmod and lfe
        pstMixerInfo->buffer_acmod[MIXER_BUFFER_DAP] = mixer_info.acmod[0];
        pstMixerInfo->buffer_lfe[MIXER_BUFFER_DAP] = mixer_info.acmod[1];

    }

    if (pstMixerInfo->buffer[MIXER_BUFFER_MCH]) {
        mixer_info.mix_buffer = pstMixerInfo->buffer[MIXER_BUFFER_MCH];
        mixer_info.acmod[0] = pstMixerInfo->buffer_acmod[MIXER_BUFFER_MCH];
        mixer_info.acmod[1] = pstMixerInfo->buffer_lfe[MIXER_BUFFER_MCH];
        mixer_info.mix_frame = pstMixerInfo->process_frame;
        mixer_info.type = MIXER_BUFFER_MCH;
        expand_mch_mixer_process(expand_handle, &mixer_info);
        third_handle = &expand_handle->third_handle_list[MIXER_BUFFER_MCH];
        ms12_expand_limit_process(third_handle, &mixer_info);

        // sometimes dts request lpcm71(while ms12v28 max support lpcm51), should override acmod and lfe
        pstMixerInfo->buffer_acmod[MIXER_BUFFER_MCH] = mixer_info.acmod[0];
        pstMixerInfo->buffer_lfe[MIXER_BUFFER_MCH] = mixer_info.acmod[1];
    }

    if (pstMixerInfo->buffer[MIXER_BUFFER_ENC]) {
        mixer_info.mix_buffer = pstMixerInfo->buffer[MIXER_BUFFER_ENC];
        mixer_info.acmod[0] = pstMixerInfo->buffer_acmod[MIXER_BUFFER_ENC];
        mixer_info.acmod[1] = pstMixerInfo->buffer_lfe[MIXER_BUFFER_ENC];
        mixer_info.mix_frame = pstMixerInfo->process_frame;
        mixer_info.type = MIXER_BUFFER_ENC;
        expand_enc_mixer_process(expand_handle, &mixer_info);
        third_handle = &expand_handle->third_handle_list[MIXER_BUFFER_ENC];
        ms12_expand_volume_process(third_handle, &mixer_info);
        ms12_expand_limit_process(third_handle, &mixer_info);
    }
    expand_mixer_done(expand_handle);
    pthread_mutex_unlock(&expand_handle->expand_mutex);

    return 0;
}

int ms12_expand_set(ms12_expand_handle_t *ms12_expand_handle, int type, void *params) {
    int i = 0;
    ms12_expand_base_third_handle_t *tmp_third_handle = NULL;

    switch (type) {
        case MS12_EXPAND_PARAMS_TYPE_LIMIT_ENABLE: // control all the tmp_third_handle
            if (params) {
                for (i = 0; i < MS12_MAX_EXPAND_NUM; i++) {
                    tmp_third_handle = &ms12_expand_handle->third_handle_list[i];
                    tmp_third_handle->limiter_enable = *(int *)params;
                }
            }
            break;
        case MS12_EXPAND_PARAMS_TYPE_ENCODER_CONTROL_ENABLE:
            if (params) {
                tmp_third_handle = &ms12_expand_handle->third_handle_list[MIXER_BUFFER_ENC];
                tmp_third_handle->volume_control_enable = *(int *)params;
            }
            break;
        case MS12_EXPAND_PARAMS_TYPE_ENCODER_VOLUME:
            if (params) {
                tmp_third_handle = &ms12_expand_handle->third_handle_list[MIXER_BUFFER_ENC];
                tmp_third_handle->target_volume_for_hdmi = *(float *)params;
            }
            break;
        default:
            break;

    }
    return 0;
}

void *ms12_expand_third_party_mixer_open(ms12_expand_handle_t *ms12_expand_handle, ms12_expand_base_operations_t *operations, void *priv_data) {
    ms12_expand_base_third_handle_t *third_handle = NULL;
    int index = -1;

    if (ms12_expand_handle == NULL) {
        ALOGE("%s fail, ms12_expand_handle NULL.", __func__);
        return NULL;
    }

    //check operation
    if (operations->open == NULL || operations->close == NULL) {
        return NULL;
    }

    pthread_mutex_lock(&ms12_expand_handle->expand_mutex);
    index = find_available_third_handle(ms12_expand_handle);
    if (index >= 0 && index < MS12_MAX_EXPAND_NUM) {
        third_handle = &ms12_expand_handle->third_handle_list[index];
        third_handle->handle = operations->open(priv_data);
        if (third_handle->handle) {
            third_handle->enable = 1;
            third_handle->priv_data = priv_data;
            third_handle->operation = operations;
        } else {
            third_handle->enable = 0;
            third_handle->priv_data = NULL;
            third_handle->operation = NULL;
            ALOGE("%s third handle open fail.", __func__);
        }
    }
    pthread_mutex_unlock(&ms12_expand_handle->expand_mutex);

    if (third_handle == NULL) {
        return NULL;
    }
    ALOGI("%s, handle %p, index %d", __func__, third_handle->handle, third_handle->index);
    return third_handle->handle;
}

void ms12_expand_third_party_mixer_close(ms12_expand_handle_t *ms12_expand_handle, void *third_handle) {
    ms12_expand_base_third_handle_t *expand_third_handle = NULL;
    int index = -1;

    if (ms12_expand_handle == NULL) {
        ALOGE("%s fail, ms12_expand_handle NULL.", __func__);
        return;
    }

    if (third_handle == NULL) {
        ALOGE("%s fail, third_handle NULL.", __func__);
        return;
    }
    ALOGI("%s, handle %p", __func__, third_handle);

    pthread_mutex_lock(&ms12_expand_handle->expand_mutex);
    index = get_third_handle(ms12_expand_handle, third_handle);
    if (index >= 0 && index < MS12_MAX_EXPAND_NUM) {
        expand_third_handle = &ms12_expand_handle->third_handle_list[index];
        expand_third_handle->operation->close(expand_third_handle->handle, expand_third_handle->priv_data);
        expand_third_handle->enable = 0;
        expand_third_handle->handle = NULL;
        expand_third_handle->priv_data = NULL;
        expand_third_handle->operation = NULL;
    } else {
        ALOGE("%s fail, third_handle not find.", __func__);
    }
    pthread_mutex_unlock(&ms12_expand_handle->expand_mutex);
    return;
}

