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

#define LOG_TAG "audio_hw_input_dtv"

#include <stdio.h>
#include <errno.h>
#include <cutils/log.h>
#include <sys/utsname.h>

#include "dtv_private_object.h"
#include "device_patch_mgr.h"

#ifdef ENABLE_DVB_PATCH
#include "dtv_patch.h"
#endif

#ifdef ENABLE_DVB_PATCH
aml_dtv_audio_context_t *get_dtv_audio_context(struct aml_audio_device *adev __unused)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    return dtv_obj->aml_dtv_audio_context;
}
struct dtv_audio_operations *get_dtv_audio_op()
{

    struct dtv_audio_operations *dtv_audio_ops = get_dtv_object()->dtv_audio_op;
    if (!dtv_audio_ops) {
        dtv_audio_ops = aml_audio_calloc(1, sizeof(struct dtv_audio_operations));
        if (!dtv_audio_ops) {
             AM_LOGE("dtv_audio_ops malloc failed ");
             return NULL;
        }
        dtv_audio_wrapper_init(dtv_audio_ops);
    }
    get_dtv_object()->dtv_audio_op = dtv_audio_ops;
    return dtv_audio_ops;
}

#endif

void enable_dtv_multi_demux(struct aml_audio_device *adev __unused, int enable)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    dtv_obj->is_multi_demux = enable;
}

bool is_dtv_multi_demux(struct aml_audio_device *adev __unused)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    return dtv_obj->is_multi_demux;
}
void enable_singledmx_nontunnel(struct aml_audio_device *adev __unused, int enable)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    dtv_obj->singledmx_nontunnel = enable;
}

bool is_dtv_singledmx_nontunnel(struct aml_audio_device *adev __unused)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    return dtv_obj->singledmx_nontunnel;
}

void enable_dtv_dev2mix_patch(struct aml_audio_device *adev __unused, int enable)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    dtv_obj->dev2mix_patch = enable;
}

bool is_dtv_dev2mix_patch(struct aml_audio_device *adev __unused)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    return dtv_obj->dev2mix_patch;
}

void acquire_dtv_mutex_lock(struct aml_audio_device *adev __unused)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    pthread_mutex_lock(&dtv_obj->dtv_lock);
}

void release_dtv_mutex_lock(struct aml_audio_device *adev __unused)
{
   struct dtv_private_object *dtv_obj = get_dtv_object();
   pthread_mutex_unlock(&dtv_obj->dtv_lock);
}


static bool is_multi_demux()
{
   /*
    * the api indicate use which way to read data
    * true : use new multi demux api
    * false : use old uio abuf api
    */
    if (access("/sys/class/stb/demux0_source",F_OK) == 0) {
         ALOGI("use AmHwDemux mode\n");
         return false;
    }

    if (access("/sys/module/dvb_demux/",F_OK) == 0 ||
        access("/sys/module/amlogic_dvb_demux/",F_OK) == 0) {
        ALOGI("use AmHwMultiDemux mode\n");
        return true;
    }

    ALOGI("use AmHwMultiDemux mode\n");
    return true;
}

/*****************************************************************************
*   Function Name: support_mediasync
*   Description: T5D, U215 and TXHD2 support mediasync in kernel versions higher than 5.4.
*   Return value:  true or false .
******************************************************************************/

static bool support_mediasync() {
    struct utsname kernel_msg;
    int major, minor;
    uname(&kernel_msg);
    if (uname(&kernel_msg) != 0) {
        return false;
    } else {
        char *copy = strdup(kernel_msg.release);
        ALOGI("copy  %s", kernel_msg.release);
        if (!copy) return false;

        char *dot = strchr(copy, '.');
        if (!dot) {
            free(copy);
            return false;
        }
        *dot = '\0';
        major = atoi(copy);
        ALOGI("major %d copy %s", major, copy);

        char *dash = strchr(dot + 1, '-');
        char *next_dot = strchr(dot + 1, '.');
        char *end = dash ? dash : (next_dot ? next_dot : (dot + 1) + strlen(dot + 1));
        char save = *end;
        *end = '\0';
        minor = atoi(dot + 1);
        ALOGI("minor %d %s", minor, dot + 1);
        *end = save;
        free(copy);

        if ((major > 5) || (major == 5 && minor >= 4)) {
            ALOGI("true major %d minor %d", major, minor);
            return true;
        } else {
            ALOGI("false major %d minor %d", major, minor);
            return false;

        }

    }
}

int init_dtv_object(struct aml_audio_device *adev __unused)
{
    int ret = 0;
    struct dtv_private_object *dtv_obj = get_dtv_object();
    if (!dtv_obj) {
        ALOGE("%s() Error, dtv_obj = NULL, return!", __func__);
        return -EINVAL;
    }

    enable_dtv_multi_demux(adev, is_multi_demux());
    enable_singledmx_nontunnel(adev, support_mediasync());

#if ENABLE_DVB_PATCH
    dtv_obj->aml_dtv_audio_context = aml_audio_calloc(1, sizeof(aml_dtv_audio_context_t));
    if (dtv_obj->aml_dtv_audio_context == NULL) {
        ALOGE("malloc aml_dtv_audio_instances failed");
        ret = -ENOMEM;
        return ret;
    } else {
        aml_dtv_audio_context_t *dtv_audio_context = (aml_dtv_audio_context_t *)dtv_obj->aml_dtv_audio_context;
        create_dtv_cmd_process_thread_wrapper(dtv_audio_context);
        for (int index = 0; index < DVB_DEMUX_SUPPORT_MAX_NUM; index ++) {
            aml_dtvsync_t *dtvsync = &dtv_audio_context->instances[index].dtvsync;
            pthread_mutex_init(&dtvsync->ms_lock, NULL);
            dtv_audio_context->instances[index].dtv_audio_state = AUDIO_DTV_PATCH_DECODER_STATE_IDLE;
            dtv_audio_context->instances[index].dtv_scene = DTV_AUDIO_PATCH;
            dtv_audio_context->instances[index].dtv_audio_info.playback_mode = NORMAL_MODE;
            dtv_audio_context->instances[index].dtv_audio_info.volume = 1.0f;
            dtv_audio_context->instances[index].dtv_audio_info.source_gain = 0.0f;
            dtv_audio_context->instances[index].dtv_audio_info.tv_mute = 0;
            dtv_audio_context->instances[index].cbs_stream_out = NULL;
            dtv_audio_context->ext_product_dtv_ad_param.ext_product_ad_volume = 0;
            dtv_audio_context->ext_product_dtv_ad_param.ext_product_ad_mixing_level = -32;
            dtv_audio_context->ext_product_dtv_ad_param.speaker_ad_on = 0;
            dtv_audio_context->ext_product_dtv_ad_param.headphone_ad_on = 0;
            dtv_audio_context->ext_product_dtv_ad_param.fade_and_pan_on = 0;
            dtv_audio_context->ext_product_dtv_ad_param.function_enable = false;
        }
        struct aml_dtv_vol *dtv_audio_vol = dtv_audio_context->vol_context;
        dtv_audio_vol[0].address_id = SOURCE_DTV;
        dtv_audio_vol[1].address_id = SOURCE_IPTV;
        dtv_audio_vol[2].address_id = SOURCE_ADTV;
        dtv_audio_vol[3].address_id = SOURCE_DTVKIT;
        dtv_audio_vol[4].address_id = SOURCE_DTVKIT_PIP;
    }

    pthread_mutex_init(&dtv_obj->dtv_lock, NULL);
#endif
    return ret;
}

int destroy_dtv_object(struct aml_audio_device *adev __unused)
{
    struct dtv_private_object *dtv_obj = get_dtv_object();
    if (!dtv_obj) {
        ALOGW("%s() Warning, dtv_obj = NULL!", __func__);
        return -EINVAL;
    }

    //free aml_dtv_audio_instances
    if (dtv_obj->aml_dtv_audio_context) {
#if ENABLE_DVB_PATCH
        aml_dtv_audio_context_t *dtv_audio_context = (aml_dtv_audio_context_t *)dtv_obj->aml_dtv_audio_context;
        struct dtv_audio_operations *dtv_audio_op = get_dtv_audio_op();
        for (int index = 0; index < DVB_DEMUX_SUPPORT_MAX_NUM; index ++) {
            aml_dtvsync_t *dtvsync = &dtv_audio_context->instances[index].dtvsync;
            pthread_mutex_destroy(&dtvsync->ms_lock);
        }
        release_dtv_cmd_process_thread_wrapper(dtv_audio_context);
        aml_audio_free(dtv_obj->aml_dtv_audio_context);
        pthread_mutex_destroy(&dtv_obj->dtv_lock);
        dtv_obj->aml_dtv_audio_context = NULL;
        if (dtv_audio_op) {
           dtv_audio_wrapper_destroy(dtv_audio_op);
           aml_audio_free(dtv_audio_op);
        }
#endif
    }
    //free dtv_obj
    aml_audio_free(dtv_obj);
    return 0;
}

#if ENABLE_DVB_PATCH
int enable_dtv_patch_for_tuner_framework_wrapper(void *config, void *stream)
{
    return get_dtv_audio_op()->enable_dtv_patch_for_tuner_framework(config, stream);
}
int disable_dtv_patch_for_tuner_framework_wrapper(void *stream)
{
    return get_dtv_audio_op()->disable_dtv_patch_for_tuner_framework(stream);
}
void dtv_audio_sync_prepare_wrapper(void *dec, void *audioBuffer)
{
    get_dtv_audio_op()->dtv_audio_sync_prepare(dec, audioBuffer);
}
void dtv_audio_sync_ms12_raw_check_in_wrapper (void *stream, void *abuffer)
{
    get_dtv_audio_op()->dtv_audio_sync_ms12_raw_check_in(stream, abuffer);
}
void dtv_audio_sync_nonms12_pts_update_wrapper(void *stream, void *dec_pcm_data, int frame_size)
{
    get_dtv_audio_op()->dtv_audio_sync_nonms12_pts_update(stream, dec_pcm_data, frame_size);
}
unsigned int dtv_audio_sync_non_ms12_process_wrapper(void *stream, void *abuffer)
{
    return get_dtv_audio_op()->dtv_audio_sync_non_ms12_process(stream, abuffer);

}
int aml_dtvsync_ms12_process_resample_wrapper(void *stream, void *p_policy)
{
    return get_dtv_audio_op()->aml_dtvsync_ms12_process_resample(stream, p_policy);
}
void aml_dtvsync_ms12_get_policy_wrapper(void *stream)
{
   get_dtv_audio_op()->aml_dtvsync_ms12_get_policy(stream);
}
int get_dtv_sound_channel_mode_wrapper(void *stream)
{
    return get_dtv_audio_op()->get_dtv_sound_channel_mode(stream);
}
int set_dtv_parameters_wrapper(void *dev,void *parms)
{
    return get_dtv_audio_op()->set_dtv_parameters(dev,parms);
}
int get_dtv_parameters_wrapper(void *dev, const char *keys) {
    return get_dtv_audio_op()->get_dtv_parameters(dev, keys);
}
int dtv_patch_get_latency_wrapper(void *dev) {
    return get_dtv_audio_op()->dtv_patch_get_latency(dev);
}
int dtv_patch_get_es_pts_dts_flag_wrapper(void *dev)
{
   return get_dtv_audio_op()->dtv_patch_get_es_pts_dts_flag(dev);
}
int dtv_patch_get_cmd_close_status_wrapper(void *dev)
{
    return get_dtv_audio_op()->dtv_patch_get_cmd_close_status(dev);
}
int dtv_patch_get_decoder_fmt_wrapper(void *dev)
{
    return get_dtv_audio_op()->dtv_patch_get_decoder_fmt(dev);
}
int dtv_patch_get_audio_cache_wrapper(void *dev)
{
    return get_dtv_audio_op()->dtv_patch_get_audio_cache(dev);
}
int dtv_patch_get_ac4_acivie_res_id_wrapper(void *dev)
{
    return get_dtv_audio_op()->dtv_patch_get_ac4_acivie_res_id(dev);
}
int dtv_patch_get_stream_channels_wrapper(void *dev, int *dtv_NchOriginal, int *dtv_lfepresent)
{
    return get_dtv_audio_op()->dtv_patch_get_stream_channels(dev, dtv_NchOriginal, dtv_lfepresent);
}

int create_dtv_cmd_process_thread_wrapper(void *context)
{
    return get_dtv_audio_op()->create_dtv_cmd_process_thread(context);
}
int release_dtv_cmd_process_thread_wrapper(void *context)
{
    return get_dtv_audio_op()->release_dtv_cmd_process_thread(context);
}

int release_dtv_patch_wrapper(void *audio_patch)
{
    return get_dtv_audio_op()->release_dtv_patch(audio_patch);
}
int create_dtv_patch_wrapper(void **audio_patch, int input, int output)
{
    struct aml_audio_device *aml_dev = aml_adev_get_handle();
    enable_dtv_dev2mix_patch(aml_dev, aml_dev->dev2mix_patch);
    return get_dtv_audio_op()->create_dtv_patch(audio_patch, input, output);
}
int dtv_patch_set_source_gain_by_address_wrapper(float gain, const char *address)
{
    return get_dtv_audio_op()->dtv_patch_set_source_gain_by_address(gain, address);
}

#endif
