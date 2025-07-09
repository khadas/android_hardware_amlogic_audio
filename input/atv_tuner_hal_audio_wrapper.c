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
 *     atv tuner hal audio wapper api
 *
 */
#define LOG_TAG "atv_tuner_hal_audio_wrapper"
#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <cutils/properties.h>
#include "audio_hw.h"
#include "tv_patch.h"
#include "device_patch_mgr.h"

#include "atv_tuner_hal_audio_wrapper.h"

static void *atv_patch_handle = NULL;

int atv_tuner_hal_audio_wrapper_init() {
    int ret = 0;
    struct aml_audio_device *adev  = (struct aml_audio_device *)aml_adev_get_handle();
    struct patch_manager *patch_mgr = NULL;
    if (adev) {
       patch_mgr = adev->patch_manager;
       if (!patch_mgr) {
           ret= -1;
           ALOGE("patch_mgr NULL");
           goto error;
       }
    } else {
       ALOGE("adev NULL");
       ret = -1;
       goto error;
    }
    do_patch_source_routing(patch_mgr, AUDIO_DEVICE_IN_TV_TUNER);
    ret = create_tv_patch((struct aml_audio_patch **)&atv_patch_handle, AUDIO_DEVICE_IN_TV_TUNER, 0);
    if (ret == 0) {
       set_dev_patch_running(adev, true);
       set_tv_dev_patch_src(adev,  SRC_ATV);
    }
error:
    return ret;
}

int atv_tuner_hal_audio_wrapper_destroy() {
    int ret = 0;
    ret = release_tv_patch(atv_patch_handle);
    return ret;
}

int atv_tuner_hal_audio_wrapper_setvolume(float gain)
{
    struct aml_audio_device *aml_dev  = (struct aml_audio_device *)aml_adev_get_handle();
    set_tv_source_gain(aml_dev, gain);
    return 0;

}

int out_set_atv_volume_for_tunerframework(struct audio_stream_out *stream, float left, float right __unused)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct audio_hw_device *dev = (struct audio_hw_device *)(aml_out)->dev;
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = 0;
    ret = atv_tuner_hal_audio_wrapper_setvolume(left);
    ALOGD("%s[%d] ret: %d", __func__, __LINE__, ret);
    return ret;
}

bool is_atv_tuner_framework_stream(struct audio_stream_out *stream)
{
    struct aml_stream_out *out = (struct aml_stream_out *)stream;
        if (out && (out->dev) &&
            (out->flags & AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD) &&
            (out->audioCfg.offload_info.content_id = 0x1fff)&&
            (out->audioCfg.offload_info.sync_id == 0xff)) {
            return true;
       }
       return false;
}

int enable_atv_patch_for_tuner_framework(struct audio_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = (struct aml_audio_device *)aml_out->dev;
    struct audio_hw_device *dev = (struct audio_hw_device *)adev;

    int ret = 0;
    ALOGI("%s %d", __FUNCTION__, __LINE__);
    /*1.only when config has valid content id and sync id*/
    if (is_atv_tuner_framework_stream(stream))
    {
        ret = atv_tuner_hal_audio_wrapper_init();
        aml_out->stream.set_volume = out_set_atv_volume_for_tunerframework;
        ALOGD("%s[%d] ret: %d", __func__, __LINE__, ret);
    }
    return ret;
}

int disable_atv_patch_for_tuner_framework(struct audio_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct audio_hw_device *dev = (struct audio_hw_device *)(aml_out)->dev;
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = 0;
    ret = atv_tuner_hal_audio_wrapper_destroy();
    return ret;
}


