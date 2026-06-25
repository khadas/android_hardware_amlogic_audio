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

#define LOG_TAG "audio_hw_input_tv"

#include <stdio.h>
#include <sys/types.h>
#include <cutils/log.h>

#include "component_noise_gate.h"
#include "device_patch_mgr.h"
#include "audio_hw.h"
#include "aml_malloc_debug.h"
#include "aml_ng.h"
#if ANDROID_PLATFORM_SDK_VERSION >= 25 //8.0
#include <system/audio-base.h>
#endif

#define MUTE_DATA_LOOP_TIME  145

bool is_ng_enable(struct aml_audio_device *adev)
{
    struct component_noise_gate *noise_gate = get_noise_gate_instance(adev);
    return (noise_gate->aml_ng_enable != 0 ? true : false);
}

void *get_ng_handle(struct aml_audio_device *adev)
{
    struct component_noise_gate *noise_gate = get_noise_gate_instance(adev);
    return noise_gate->aml_ng_handle;
}

int noise_gate_process(struct aml_audio_device *adev, void *buffer, int samples, int sample_size)
{
    int ret = 0;
    void *handle = get_ng_handle(adev);
    ret = noise_evaluation(handle, buffer, samples, sample_size);
    return ret;
}

void init_noise_gate_wrap(struct aml_audio_device *adev,
                            int aml_ng_enable,
                            float noise_level,
                            int attack_time,
                            int release_time)
{
    struct component_noise_gate *noise_gate = get_noise_gate_instance(adev);
    int sample_size = (get_primary_out_format(adev) == AUDIO_FORMAT_PCM_32_BIT) ? sizeof(int32_t) : sizeof(int16_t);
    int bytes = DEFAULT_CAPTURE_PERIOD_SIZE * sample_size;

    noise_gate->aml_ng_level = noise_level;
    noise_gate->aml_ng_enable = aml_ng_enable;
    noise_gate->aml_ng_attack_time = attack_time;
    noise_gate->aml_ng_release_time = release_time;
    if (noise_gate->aml_ng_enable) {
        noise_gate->aml_ng_handle = init_noise_gate(noise_gate->aml_ng_level,
                                                noise_gate->aml_ng_attack_time,
                                                noise_gate->aml_ng_release_time);

        void *buf = aml_audio_calloc(1, bytes);
        if (buf) {
            memset(buf, 0, bytes);

            for (int i = 0; i < MUTE_DATA_LOOP_TIME; i++)
                 noise_gate_process(adev, buf, DEFAULT_CAPTURE_PERIOD_SIZE, sample_size);
            aml_audio_free(buf);
        }
    }
    ALOGI("%s() audio noise gate level: %fdB, attack_time = %dms, release_time = %dms, aml_ng_enable = %d", __func__,
          noise_level, attack_time, release_time, aml_ng_enable);
}

void deinit_noise_gate_wrap(struct aml_audio_device *adev)
{
    struct component_noise_gate *noise_gate = get_noise_gate_instance(adev);
    if (noise_gate->aml_ng_handle)
    {
        release_noise_gate(noise_gate->aml_ng_handle);
        noise_gate->aml_ng_handle = NULL;
    }
}
