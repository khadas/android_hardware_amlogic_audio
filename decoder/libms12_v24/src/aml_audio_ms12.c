/*
 * hardware/amlogictv/t962x3/audio/TvAudio/aml_audio_ms12.c
 *
 * Copyright (C) 2017 Amlogic, Inc. All rights reserved.
 *
 * This source code is subject to the terms and conditions defined in the
 * file 'LICENSE' which is part of this source code package.
 *
 */


#define LOG_TAG "audio_hw_decoder_ms12v2"
// #define LOG_NDEBUG 0

// for android O build, use cutils/log.h
//#include <cutils/log.h>
// for android P build, use log/log.h
#include <log/log.h>
#include <dolby_ms12.h>
#include <dolby_ms12_config_params.h>
#include <dolby_ms12_status.h>

#include "aml_audio_ms12.h"


#define DOLBY_SAMPLE_SIZE 4//2ch x 2bytes(16bits) = 4 bytes
#define MS12_ARG_TYPE_MASTER   0
#define MS12_ARG_TYPE_RUNTIME  1
#define MS12_ARG_TYPE_CODEC    2
#define MS12_ARG_TYPE_ENC      3

int get_dolby_ms12_init(struct dolby_ms12_desc *ms12_desc, char *dolby_ms12_path)
{
    int ret = 0;

    ALOGD("+%s()\n", __FUNCTION__);
    ret = get_libdolbyms12_handle(dolby_ms12_path);
    if (ret) {
        ALOGE("%s, fail to get ms12 handle\n", __FUNCTION__);
        return ret;
    }

    /*increase ms12 mixer size from 256 to 1536, except the mat output case*/
    if (ms12_desc->enable_mixer_max_size) {
        dolby_ms12_enable_mixer_max_size(1);
    } else {
        dolby_ms12_enable_mixer_max_size(0);
    }
    ALOGI("%s : enable_mixer_max_size %d", __func__, ms12_desc->enable_mixer_max_size);

    if (ms12_desc->dolby_ms12_init_argv) {
        ms12_desc->dolby_ms12_ptr = dolby_ms12_init(ms12_desc->dolby_ms12_init_argc, ms12_desc->dolby_ms12_init_argv);
        ms12_desc->dolby_ms12_out_max_size = get_dolby_ms12_output_max_size();
        ALOGV("%s() dolby ms12 init return %p dolby_ms12_out_max_size %d\n",
              __FUNCTION__, ms12_desc->dolby_ms12_ptr, ms12_desc->dolby_ms12_out_max_size);

        if (ms12_desc->dolby_ms12_ptr == NULL) {
            ALOGD("%s() dolby ms12 init fail!\n", __FUNCTION__);
            ms12_desc->dolby_ms12_enable = false;
        }
        else {
            ms12_desc->dolby_ms12_enable = true;
            ALOGD("%s() dolby ms12 output config %#x\n", __FUNCTION__, ms12_desc->output_config);
            if (ms12_desc->output_config & MS12_OUTPUT_MASK_DD)
                set_offload_playback_dolby_ms12_output_format(AUDIO_FORMAT_AC3);
            else if (ms12_desc->output_config & MS12_OUTPUT_MASK_DDP)
                set_offload_playback_dolby_ms12_output_format(AUDIO_FORMAT_E_AC3);
            else if (ms12_desc->output_config & MS12_OUTPUT_MASK_MAT)
                set_offload_playback_dolby_ms12_output_format(AUDIO_FORMAT_MAT);
            else
                set_offload_playback_dolby_ms12_output_format(AUDIO_FORMAT_PCM);
            ALOGD("%s() init DolbyMS12 success\n", __FUNCTION__);
        }
        ms12_desc->curDBGain = 0;
    }
    ALOGD("-%s() dolby_ms12_enable %d\n", __FUNCTION__, ms12_desc->dolby_ms12_enable);
    return 0;
}

int aml_ms12_config(struct dolby_ms12_desc *ms12_desc
                    , audio_format_t config_format
                    , audio_channel_mask_t config_channel_mask
                    , int config_sample_rate
                    , int output_config
                    , char *dolby_ms12_path)
{
    ALOGI("+%s() %d\n", __FUNCTION__, __LINE__);
    ms12_desc->input_config_format = config_format;
    ms12_desc->config_channel_mask = config_channel_mask;
    ms12_desc->config_sample_rate = config_sample_rate;
    ms12_desc->output_config = output_config;
    ALOGI("%s() config input format %#x channel mask %#x samplerate %d output config %#x\n",
          __FUNCTION__, config_format, config_channel_mask, config_sample_rate, output_config);
    dolby_ms12_config_params_reset_config_params(MS12_ARG_TYPE_MASTER);
    if (get_audio_system_format() == AUDIO_FORMAT_PCM_16_BIT) {
        dolby_ms12_config_params_set_system_flag(true);
    }

    if (get_audio_app_format() == AUDIO_FORMAT_PCM_16_BIT) {
        dolby_ms12_config_params_set_app_flag(true);
    }


    if ((get_audio_associate_format() == AUDIO_FORMAT_AC3) || (get_audio_associate_format() == AUDIO_FORMAT_E_AC3) ||
        (get_audio_associate_format() == AUDIO_FORMAT_MAT)||
        (get_audio_associate_format() == AUDIO_FORMAT_AAC)||
        (get_audio_associate_format() == AUDIO_FORMAT_AAC_LATM)||
        (get_audio_associate_format() == AUDIO_FORMAT_HE_AAC_V1) ||
        (get_audio_associate_format() == AUDIO_FORMAT_HE_AAC_V2)) {
        dolby_ms12_config_params_set_associate_flag(true);
    }
    dolby_ms12_config_params_set_audio_stream_out_params(
        2 //AUDIO_OUTPUT_FLAG_PRIMARY
        , ms12_desc->input_config_format
        , ms12_desc->config_channel_mask
        , ms12_desc->config_sample_rate
        , ms12_desc->output_config);
    ms12_desc->dolby_ms12_init_argv = dolby_ms12_config_params_get_config_params(&ms12_desc->dolby_ms12_init_argc, MS12_ARG_TYPE_MASTER);
    ms12_desc->output_samplerate = dolby_ms12_config_params_get_dolby_config_output_samplerate();
    ms12_desc->output_channelmask = dolby_ms12_config_params_get_dolby_config_output_channelmask();
    ALOGD("%s() dolby_ms12_init_argv %p argc %d dolby ms12 output config %#x samplerate %d channelmask %#x\n",
          __func__, ms12_desc->dolby_ms12_init_argv, ms12_desc->dolby_ms12_init_argc, ms12_desc->output_config,
          ms12_desc->output_samplerate, ms12_desc->output_channelmask);

    get_dolby_ms12_init(ms12_desc, dolby_ms12_path);
    ALOGI("-%s() %d\n", __FUNCTION__, __LINE__);
    return 0;
}

int aml_ms12_lib_preload(char *dolby_ms12_path) {
    int ret = 0;
    void * dolby_ms12_ptr = NULL;
    ALOGD("+%s()\n", __FUNCTION__);
    ret = get_libdolbyms12_handle(dolby_ms12_path);
    if (ret == 0) {
        dolby_ms12_ptr = dolby_ms12_init(1, NULL);
        if (dolby_ms12_ptr) {
            dolby_ms12_release(dolby_ms12_ptr);
        }
    }
    ALOGD("-%s()\n", __FUNCTION__);
    return 0;
}

int aml_ms12_lib_release() {
    release_libdolbyms12_handle();
    //dolby_ms12_self_cleanup();
    ALOGD("-%s()\n", __FUNCTION__);
    return 0;
}


int aml_ms12_cleanup(struct dolby_ms12_desc *ms12_desc)
{
    /*release dec/enc graph*/
    dolby_ms12_encoder_close(ms12_desc->dolby_ms12_ptr);

    /*release continuous graph*/
    dolby_ms12_status_self_cleanup();
    //dolby_ms12_config_params_self_cleanup();
    dolby_ms12_release(ms12_desc->dolby_ms12_ptr);
    //dolby_ms12_self_cleanup();
    ms12_desc->dolby_ms12_ptr = NULL;
    ALOGI("%s", __func__);
    return 0;
}

int aml_ms12_update_runtime_params(struct dolby_ms12_desc *ms12_desc, char *cmd)
{
    ALOGV("+%s()\n", __FUNCTION__);
    int ret = -1;

    if (!ms12_desc || !cmd) {
        ALOGE("%s[%d] parameter error", __func__, __LINE__);
        return ret;
    }

    pthread_mutex_lock(&ms12_desc->runtime_lock);

    if (!ms12_desc->dolby_ms12_runtime_argv) {
        ms12_desc->dolby_ms12_runtime_argv = dolby_ms12_config_params_get_config_params(&ms12_desc->dolby_ms12_runtime_argc, MS12_ARG_TYPE_RUNTIME);
    }

    if (ms12_desc->dolby_ms12_runtime_argv) {
        if (ms12_desc->dolby_ms12_init_flags) {
            dolby_ms12_config_params_reset_config_params(MS12_ARG_TYPE_RUNTIME);
            if (get_audio_system_format() == AUDIO_FORMAT_PCM_16_BIT) {
                dolby_ms12_config_params_set_system_flag(true);
            }

            if (get_audio_app_format() == AUDIO_FORMAT_PCM_16_BIT) {
                dolby_ms12_config_params_set_app_flag(true);
            }

            if ((get_audio_associate_format() == AUDIO_FORMAT_AC3) || (get_audio_associate_format() == AUDIO_FORMAT_E_AC3) ||
                (get_audio_associate_format() == AUDIO_FORMAT_MAT)) {
                dolby_ms12_config_params_set_associate_flag(true);
            }
            ms12_desc->dolby_ms12_runtime_argv = dolby_ms12_config_params_update_runtime_config_params(&ms12_desc->dolby_ms12_runtime_argc, cmd);
            if (ms12_desc->dolby_ms12_ptr) {
                ret = dolby_ms12_update_runtime_params(ms12_desc->dolby_ms12_ptr, ms12_desc->dolby_ms12_runtime_argc, ms12_desc->dolby_ms12_runtime_argv);
            }
        } else {
            ret = 1;
            ms12_desc->dolby_ms12_runtime_argv = dolby_ms12_config_params_update_runtime_config_params(&ms12_desc->dolby_ms12_runtime_argc, cmd);
        }
    }
    pthread_mutex_unlock(&ms12_desc->runtime_lock);
    ALOGV("-%s() ret %d\n", __FUNCTION__, ret);
    return ret;
}

int aml_ms12_update_runtime_params_direct(struct dolby_ms12_desc *ms12_desc, int argc, char **argv)
{
    ALOGI("+%s()\n", __FUNCTION__);
    int ret = -1;
    if (ms12_desc->dolby_ms12_ptr) {
        pthread_mutex_lock(&ms12_desc->runtime_lock);
        ret = dolby_ms12_update_runtime_params(ms12_desc->dolby_ms12_ptr, argc, argv);
        pthread_mutex_unlock(&ms12_desc->runtime_lock);
    }
    ALOGI("-%s() ret %d\n", __FUNCTION__, ret);
    return ret;
}


int aml_ms12_init_all_params(struct dolby_ms12_desc *ms12_desc) {
    int ret = 0;
    ret = dolby_ms12_init_all_params(ms12_desc->dolby_ms12_ptr, ms12_desc->dolby_ms12_init_argc, ms12_desc->dolby_ms12_init_argv);
    return  ret;
}

int aml_ms12_main_decoder_open(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *handle, AML_MS12_CodecInfo_t * codec_info) {
    ALOGI("+%s() %d format=0x%x\n", __FUNCTION__, __LINE__, codec_info->u32AudioFormat);

    int decid;
    struct dolby_ms12_dec_desc * dec_handle = NULL;
    dec_handle = handle;

    dolby_ms12_deocder_open(ms12_desc->dolby_ms12_ptr, &decid, codec_info);
    dec_handle->dec_id = decid;
    memcpy(&dec_handle->codec_info, codec_info, sizeof(AML_MS12_CodecInfo_t));
    ALOGI("-%s() %d decid %d\n", __FUNCTION__, __LINE__, decid);
    return 0;
}


int aml_ms12_main_decoder_close(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle) {
    ALOGI("%s() %d, dec_handle %p, dec_handle->dec_id %d\n", __FUNCTION__, __LINE__, dec_handle, dec_handle->dec_id);

    dolby_ms12_deocder_close(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id);
    dec_handle->dec_id = 0;
    return 0;
}

int aml_ms12_main_decoder_process(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle) {
    ALOGV("%s() %d, dec_handle %p, dec_handle->dec_id 0x%x\n", __FUNCTION__, __LINE__, dec_handle, dec_handle->dec_id);

    dolby_ms12_decoder_process(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id);
    return 0;
}

int aml_ms12_main_decoder_write(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle, void *buffer, int size, void *pcm_info) {
    ALOGV("%s() %d, dec_handle %p, dec_handle->dec_id 0x%x\n", __FUNCTION__, __LINE__, dec_handle, dec_handle->dec_id);

    return dolby_ms12_decoder_main_write(ms12_desc->dolby_ms12_ptr
                                         , dec_handle->dec_id
                                         , buffer
                                         , size
                                         , pcm_info);
}

int aml_ms12_associate_decoder_write(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle, void *buffer, int size, void *pcm_info) {
    ALOGV("%s() %d, dec_handle %p, dec_handle->dec_id 0x%x\n", __FUNCTION__, __LINE__, dec_handle, dec_handle->dec_id);

    return dolby_ms12_decoder_associate_write(ms12_desc->dolby_ms12_ptr
                                         , dec_handle->dec_id
                                         , buffer
                                         , size
                                         , pcm_info);
}

int aml_ms12_main_encoder_reconfig(struct dolby_ms12_desc *ms12_desc, int output_config) {
    ms12_desc->output_config = output_config;

    dolby_ms12_encoder_close(ms12_desc->dolby_ms12_ptr);

    if ((output_config & (MS12_OUTPUT_MASK_MAT|MS12_OUTPUT_MASK_DDP|MS12_OUTPUT_MASK_DD)) == 0) {
        ALOGI("%s : output_config 0x%x not request open encoder", __func__, output_config);
        return 0;
    }

    dolby_ms12_config_params_reset_config_params(MS12_ARG_TYPE_ENC);
    dolby_ms12_config_params_set_audio_stream_out_params(
        2 //AUDIO_OUTPUT_FLAG_PRIMARY
        , ms12_desc->input_config_format
        , ms12_desc->config_channel_mask
        , ms12_desc->config_sample_rate
        , ms12_desc->output_config);
    ms12_desc->dolby_ms12_enc_argv = dolby_ms12_config_params_get_config_params(&ms12_desc->dolby_ms12_enc_argc, MS12_ARG_TYPE_ENC);
    ms12_desc->output_samplerate = dolby_ms12_config_params_get_dolby_config_output_samplerate();
    ms12_desc->output_channelmask = dolby_ms12_config_params_get_dolby_config_output_channelmask();
    ALOGD("%s() dolby_ms12_enc_argv %p argc %d dolby ms12 output config %#x samplerate %d channelmask %#x\n",
          __func__, ms12_desc->dolby_ms12_enc_argv, ms12_desc->dolby_ms12_enc_argc, ms12_desc->output_config,
          ms12_desc->output_samplerate, ms12_desc->output_channelmask);

    dolby_ms12_encoder_open(ms12_desc->dolby_ms12_ptr, ms12_desc->dolby_ms12_enc_argc, ms12_desc->dolby_ms12_enc_argv);
    return 0;
}

int aml_ms12_decoder_pause(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle) {
    return dolby_ms12_deocder_pause(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id);
}

int aml_ms12_decoder_resume(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle) {
    return dolby_ms12_deocder_resume(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id);
}

int aml_ms12_decoder_flush(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle) {
    return dolby_ms12_deocder_flush(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id);
}

int aml_ms12_decoder_setparameter(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle, int parameter_type, void *parameter, int size) {
    return dolby_ms12_decoder_setparameter(ms12_desc->dolby_ms12_ptr,  dec_handle->dec_id, parameter_type, parameter, size);
}

int aml_ms12_decoder_getparameter(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle, int parameter_type, void *parameter, int size) {
    return dolby_ms12_decoder_getparameter(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id, parameter_type, parameter, size);
}

int aml_ms12_decoder_register_callback(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle, int callback_type, void *callback, void *priv_data) {
    int ret = dolby_ms12_decoder_register_callback(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id, callback_type, callback, priv_data);

    if (callback_type == MS12_CODEC_CALLBACK_TEMPO && ret == 0 && dec_handle && callback) {
        dec_handle->is_tempo_cbk_register = true;
    }
    return ret;
}

int aml_ms12_decoder_unregister_callback(struct dolby_ms12_desc *ms12_desc, struct dolby_ms12_dec_desc *dec_handle, int callback_type) {
    return dolby_ms12_decoder_unregister_callback(ms12_desc->dolby_ms12_ptr, dec_handle->dec_id, callback_type);
}

#if 0
int aml_ms12_update_runtime_params_lite(struct dolby_ms12_desc *ms12_desc)
{
    ALOGI("+%s()\n", __FUNCTION__);
    int ret = -1;
    if (ms12_desc->dolby_ms12_init_argv) {
        dolby_ms12_config_params_reset_config_params();
        ms12_desc->dolby_ms12_init_argv = dolby_ms12_config_params_get_runtime_config_params_lite(&ms12_desc->dolby_ms12_init_argc);
        if (ms12_desc->dolby_ms12_ptr) {
            // we still need to use this interface, it calls ms12 with lock, then gain can set correctly each time
            ret = dolby_ms12_update_runtime_params(ms12_desc->dolby_ms12_ptr, ms12_desc->dolby_ms12_init_argc, ms12_desc->dolby_ms12_init_argv);
            // for thing like gain control, if continuously setting volume in short time, we need no lock setting, or sound will break;
            //ret = dolby_ms12_update_runtime_params_nolock(ms12_desc->dolby_ms12_ptr, ms12_desc->dolby_ms12_init_argc, ms12_desc->dolby_ms12_init_argv);
        }
    }
    ALOGI("-%s() ret %d\n", __FUNCTION__, ret);
    return ret;
}
#endif
