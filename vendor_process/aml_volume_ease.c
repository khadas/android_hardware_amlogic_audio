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


#define LOG_TAG "audio_hw_hal_volume_ease"

#include <system/audio.h>
#include <errno.h>

#include "aml_volume_utils.h"
#include "audio_post_process.h"
#include "audio_hw.h"
#include "aml_android_utils.h"
#include "aml_volume_ease.h"

int volume_ease_process(struct aml_native_postprocess *native_postprocess, int devType, void *buffer,
    int bytes, float volume, const struct audio_data_info *dataInfo)
{

    if (!native_postprocess || !native_postprocess->adev || !buffer || !dataInfo || bytes == 0) {
        ALOGE("%s: invalid input parameters", __func__);
        return -EINVAL;
    }

    struct aml_audio_device *adev = (struct aml_audio_device *)native_postprocess->adev;
    if (devType < 0 || devType >= OUTPORT_MAX) {
        ALOGE("%s: invalid devType %d (max: %d)", __func__, devType, OUTPORT_MAX-1);
        return -EINVAL;
    }

    audio_format_t format = dataInfo->audio_format;
    const int sample_size = audio_bytes_per_sample(format);
    if (sample_size <= 0) {
        ALOGE("%s: unsupported audio format %d", __func__, format);
        return -EINVAL;
    }

    int channels = dataInfo->channels == 0 ? audio_channel_count_from_out_mask(dataInfo->channel_mask) : dataInfo->channels;
    if (channels <= 0) {
        ALOGE("%s: invalid channel count %d", __func__, channels);
        return -EINVAL;
    }

    struct volume_ease *volume_ease = &adev->volume_ease[devType];
    aml_audio_ease_t *audio_ease = volume_ease->ease;
    ease_setting_t ease_setting;
    aml_data_format_t data_format;
    float current_volume = 1.0f;
    float target_volume = 1.0f;
    bool skip_easing = false;

    //init check
    if (audio_ease == NULL) {
        if (aml_audio_ease_init(&volume_ease->ease) != 0) {
            ALOGE("%s: aml_audio_ease_init failed", __func__);
            apply_volume(volume, buffer, sample_size, bytes);
            return bytes;
        }

        audio_ease = volume_ease->ease;
        volume_ease->ease->current_volume = volume;//Note must init current volume when 1st init
        volume_ease->easing_init = true;
        ALOGD("%s: init ease for devType %d, init volume %f", __func__, devType, volume);
    }

    //init ease fail, directly apply volume and return
    if (!volume_ease->easing_init || !audio_ease) {
        ALOGD("%s: easing not init, apply volume directly %f", __func__, volume);
        apply_volume(volume, buffer, sample_size, bytes);
        return bytes;
    }

    //config easing if volume changed
    target_volume = volume_ease->ease->target_volume;
    current_volume = volume_ease->ease->current_volume;

    if (!is_float_equal(volume, target_volume) /*|| !volume_ease->ease->do_easing*/) {
        volume_ease->config_easing = true;
    }

    if (volume_ease->config_easing) {
        ALOGD("%s: devType %d, vol_start %f, vol_end %f", __func__, devType, current_volume, volume);
        ease_setting_t ease_setting;
        memset(&ease_setting, 0, sizeof(ease_setting));
        ease_setting.ease_type = EaseLinear;
        ease_setting.ease_frames = 384;
        ease_setting.start_volume = volume_ease->ease->current_volume;
        ease_setting.target_volume = volume;
        ease_setting.duration = 100;

        data_format.format = dataInfo->audio_format;
        data_format.sr = dataInfo->sample_rate == 0 ? 48000 : dataInfo->sample_rate;
        data_format.ch = channels;
        data_format.endian = 0;

        /* start audio volume easing */
        audio_ease->do_easing = true;
        int ret = aml_audio_ease_config_frame(volume_ease->ease, &ease_setting, &data_format);
        if (ret != 0) {
            ALOGE("%s: aml_audio_ease_config_frame failed (devType %d)", __func__, devType);
        }
        //reset config flag until volume changed
        volume_ease->config_easing = false;
    }

    if (is_float_equal(volume_ease->ease->start_volume, volume_ease->ease->target_volume) || aml_audio_ease_done(volume_ease->ease)) {
        if (is_float_equal(volume_ease->ease->target_volume, 1.0f)) {
            skip_easing = true;
            //ALOGD("%s port %d volume is 1.0f, skip easing !", __func__, input_port->port_id);
        } else if (is_float_equal(volume_ease->ease->target_volume, 0.0f)) {
            skip_easing = true;
            memset(buffer, 0, bytes);
        }
    }

    if (skip_easing) {
        volume_ease->ease->ease_frames_elapsed = volume_ease->ease->ease_frames;
        volume_ease->ease->do_easing = false;
    }

    if (volume_ease->ease->do_easing) {
        int ret = aml_audio_ease_process(volume_ease->ease, buffer,bytes, false);
        if (ret != 0) {
            ALOGE("%s: aml_audio_ease_process failed (devType %d)", __func__, devType);
            apply_volume(volume, buffer, sample_size, bytes);
        }
    } else {
        apply_volume(volume, buffer, sample_size, bytes);
    }

    return bytes;
}

