/*
 * Copyright (C) 2019 Amlogic Corporation.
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
 *
 * DESCRIPTION:
 *     dtv audio wapper api
 *
 */
#define LOG_TAG "dtv_audio_wrapper"
#define LOG_NDEBUG 0

#include <dlfcn.h>
#include <cutils/log.h>
#include <cutils/properties.h>
#include "dtv_audio_wrapper.h"

#define MAD_LIB_PATH "/vendor/lib/libamdtvaudio.so"
#define MAD_LIB_64BIT_PATH "/vendor/lib64/libamdtvaudio.so"

int unload_dtv_audio_lib(struct dtv_audio_operations *dtv_audio_op)
{

    ALOGI("%s %d", __FUNCTION__,__LINE__);
    if (dtv_audio_op != NULL ) {
        dtv_audio_op->enable_dtv_patch_for_tuner_framework = NULL;
        dtv_audio_op->disable_dtv_patch_for_tuner_framework = NULL;
        dtv_audio_op->dtv_audio_sync_prepare = NULL;
        dtv_audio_op->dtv_audio_sync_ms12_raw_check_in = NULL;
        dtv_audio_op->dtv_audio_sync_nonms12_pts_update = NULL;
        dtv_audio_op->dtv_audio_sync_non_ms12_process = NULL;
        dtv_audio_op->aml_dtvsync_ms12_process_resample = NULL;
        dtv_audio_op->aml_dtvsync_ms12_get_policy = NULL;
        dtv_audio_op->get_dtv_sound_channel_mode = NULL;
        dtv_audio_op->set_dtv_parameters = NULL;
        dtv_audio_op->get_dtv_parameters = NULL;
        dtv_audio_op->dtv_patch_get_latency = NULL;
        dtv_audio_op->dtv_patch_get_es_pts_dts_flag = NULL;
        dtv_audio_op->dtv_patch_get_cmd_close_status = NULL;
        dtv_audio_op->dtv_patch_get_decoder_fmt = NULL;
        dtv_audio_op->dtv_patch_get_ac4_acivie_res_id = NULL;
        dtv_audio_op->dtv_patch_get_stream_channels = NULL;
        dtv_audio_op->dtv_patch_set_source_gain_by_address = NULL;
        dtv_audio_op->create_dtv_cmd_process_thread = NULL;
        dtv_audio_op->release_dtv_cmd_process_thread = NULL;
        dtv_audio_op->release_dtv_patch = NULL;
        dtv_audio_op->create_dtv_patch = NULL;
    }

    if (dtv_audio_op->phandle) {
        dlclose(dtv_audio_op->phandle);
        dtv_audio_op->phandle = NULL;
    }

    return 0;
}

int load_dtv_audio_lib(struct dtv_audio_operations *dtv_audio_op)
{
    dtv_audio_op->phandle = dlopen(MAD_LIB_PATH, RTLD_NOW);
    if (!dtv_audio_op->phandle)  {
         ALOGE("%s, failed to open (libamdtvaudio.so), %s\n", __FUNCTION__, dlerror());
         dtv_audio_op->phandle = dlopen(MAD_LIB_64BIT_PATH, RTLD_NOW);
    }

    if (!dtv_audio_op->phandle) {
        ALOGE("%s, failed to open (libamdtvaudio.so), %s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dtv_audio_op->phandle]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->enable_dtv_patch_for_tuner_framework = (int (*)(void *config, void *stream)) dlsym(dtv_audio_op->phandle, "enable_dtv_patch_for_tuner_framework");
    if (dtv_audio_op->enable_dtv_patch_for_tuner_framework == NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d> enable_dtv_patch_for_tuner_framework", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->disable_dtv_patch_for_tuner_framework = (int (*)(void *stream))
                          dlsym(dtv_audio_op->phandle, "disable_dtv_patch_for_tuner_framework");
    if (dtv_audio_op->disable_dtv_patch_for_tuner_framework   == NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1 ;
    } else {
        ALOGV("<%s::%d>--[disable_dtv_patch_for_tuner_framework:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->set_dtv_parameters = (int (*)(void *dev, void *parms)) dlsym(dtv_audio_op->phandle, "set_dtv_parameters");
    if (dtv_audio_op->set_dtv_parameters== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGI("dtv_audio_op %p dtv_audio_op->phandle %p dtv_audio_op->set_dtv_parameters %p", dtv_audio_op, dtv_audio_op->phandle, dtv_audio_op->set_dtv_parameters);
        ALOGV("<%s::%d>--[ set_dtv_parameters:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->aml_dtvsync_ms12_process_resample = (int (*)(void *stream, void *p_policy)) dlsym(dtv_audio_op->phandle, "aml_dtvsync_ms12_process_resample");
    if (dtv_audio_op->aml_dtvsync_ms12_process_resample== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ aml_dtvsync_ms12_process_resample:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->aml_dtvsync_ms12_get_policy = (void (*)(void *stream)) dlsym(dtv_audio_op->phandle, "aml_dtvsync_ms12_get_policy");
    if (dtv_audio_op->aml_dtvsync_ms12_get_policy== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ aml_dtvsync_ms12_get_policy:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_audio_sync_ms12_raw_check_in = (void (*)(void *stream, void *abuffer)) dlsym(dtv_audio_op->phandle, "dtv_audio_sync_ms12_raw_check_in");
    if (dtv_audio_op->dtv_audio_sync_ms12_raw_check_in== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_audio_sync_ms12_raw_check_in:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_audio_sync_non_ms12_process = (unsigned int (*)(void *stream, void *abuffer)) dlsym(dtv_audio_op->phandle, "dtv_audio_sync_non_ms12_process");
    if (dtv_audio_op->dtv_audio_sync_non_ms12_process== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_audio_sync_non_ms12_process:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_audio_sync_nonms12_pts_update = (void (*)(void *stream, void *dec_pcm_data, int frame_size)) dlsym(dtv_audio_op->phandle, "dtv_audio_sync_nonms12_pts_update");
    if (dtv_audio_op->dtv_audio_sync_nonms12_pts_update== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_audio_sync_nonms12_pts_update:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->get_dtv_sound_channel_mode = (int (*)(void *stream)) dlsym(dtv_audio_op->phandle, "get_dtv_sound_channel_mode");
    if (dtv_audio_op->get_dtv_sound_channel_mode== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ get_dtv_sound_channel_mode:]", __FUNCTION__, __LINE__);
    }


    dtv_audio_op->dtv_patch_get_latency = (int (*)(void *aml_dev)) dlsym(dtv_audio_op->phandle, "dtv_patch_get_latency");
    if (dtv_audio_op->dtv_patch_get_latency== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_get_latency:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_patch_get_es_pts_dts_flag = (int (*)(void *aml_dev)) dlsym(dtv_audio_op->phandle, "dtv_patch_get_es_pts_dts_flag");
    if (dtv_audio_op->dtv_patch_get_es_pts_dts_flag== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_get_es_pts_dts_flag:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_patch_get_cmd_close_status = (int (*)(void *aml_dev)) dlsym(dtv_audio_op->phandle, "dtv_patch_get_cmd_close_status");
    if (dtv_audio_op->dtv_patch_get_cmd_close_status== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_get_cmd_close_status:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_patch_get_decoder_fmt = (int (*)(void *aml_dev)) dlsym(dtv_audio_op->phandle, "dtv_patch_get_decoder_fmt");
    if (dtv_audio_op->dtv_patch_get_decoder_fmt== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_get_decoder_fmt:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_patch_get_audio_cache = (int (*)(void *aml_dev)) dlsym(dtv_audio_op->phandle, "dtv_patch_get_audio_cache");
    if (dtv_audio_op->dtv_patch_get_audio_cache== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_get_decoder_fmt:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_patch_get_ac4_acivie_res_id = (int (*)(void *aml_dev)) dlsym(dtv_audio_op->phandle, "dtv_patch_get_ac4_acivie_res_id");
    if (dtv_audio_op->dtv_patch_get_ac4_acivie_res_id== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_get_ac4_acivie_res_id:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->dtv_patch_get_stream_channels = (int (*)(void *aml_dev, int *dtv_NchOriginal, int *dtv_lfepresent)) dlsym(dtv_audio_op->phandle, "dtv_patch_get_stream_channels");
    if (dtv_audio_op->dtv_patch_get_stream_channels== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_get_stream_channels:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->create_dtv_cmd_process_thread = (int (*)(void *context)) dlsym(dtv_audio_op->phandle, "create_dtv_cmd_process_thread");
    if (dtv_audio_op->create_dtv_cmd_process_thread== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ create_dtv_cmd_process_thread:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->release_dtv_cmd_process_thread = (int (*)(void *context)) dlsym(dtv_audio_op->phandle, "release_dtv_cmd_process_thread");
    if (dtv_audio_op->release_dtv_cmd_process_thread== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ release_dtv_cmd_process_thread:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->create_dtv_patch = (int (*)(void **audio_patch, int input,
                     int output)) dlsym(dtv_audio_op->phandle, "create_dtv_patch");
    if (dtv_audio_op->create_dtv_patch== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ create_dtv_patch:]", __FUNCTION__, __LINE__);
    }

    dtv_audio_op->release_dtv_patch = (int (*)(void *audio_patch)) dlsym(dtv_audio_op->phandle, "release_dtv_patch");
    if (dtv_audio_op->release_dtv_patch== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ release_dtv_patch:]", __FUNCTION__, __LINE__);
    }

	dtv_audio_op->dtv_patch_set_source_gain_by_address = (int (*)(float gain, const char *address)) dlsym(dtv_audio_op->phandle, "dtv_patch_set_source_gain_by_address");
	if (dtv_audio_op->dtv_patch_set_source_gain_by_address== NULL) {
        ALOGE("%s,can't find decoder lib,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[ dtv_patch_set_source_gain_by_address:]", __FUNCTION__, __LINE__);
    }
    return 0;
}

int dtv_audio_wrapper_init(void *phandle) {
   struct dtv_audio_operations *dtv_audio_op = (struct dtv_audio_operations *)phandle;
   int ret = 0;
   if (!dtv_audio_op->initied) {
       ret = load_dtv_audio_lib(dtv_audio_op);
       if (ret == 0) {
           dtv_audio_op->initied = true;
       }
    }
    return ret;
}

int dtv_audio_wrapper_destroy(void *phandle) {
    struct dtv_audio_operations *dtv_audio_op = (struct dtv_audio_operations *)phandle;
    int ret = 0;
    if (dtv_audio_op->initied) {
        unload_dtv_audio_lib(dtv_audio_op);
    }
    return ret;
}


