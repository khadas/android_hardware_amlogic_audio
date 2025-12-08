/*
* Copyright 2023 Amlogic Inc. All rights reserved.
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

/*
* Copyright 2023 Amlogic Inc. All rights reserved.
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


#define LOG_TAG "[AUDIO_AI][CORE] AmlAiVocalIsolate"

#include <log/log.h>
#include "ai_audio_module.hpp"
#include "ai_audio_vocal_isolate.hpp"

extern "C" {
    #include "aml_audio_vocal_isolate.h"
}

int32_t AmlAiVocalIsolate::openModule(AmlAiConfig config, int32_t input_channel, void *tag) {
    UNUSED(config);
    UNUSED(input_channel);
    UNUSED(tag);
    audio_config_base_t audioConfig;
    audioConfig.channel_mask = config.channel_mask;
    audioConfig.sample_rate = config.samplerate;
    audioConfig.format = config.format;
    pAudioVocalIsolate = aml_open_audio_vocal_isolate_module(&audioConfig, input_channel);
    ALOGD("%s, pAudioVocalIsolate:%p", __func__, pAudioVocalIsolate);
    return 0;
}

int32_t AmlAiVocalIsolate::closeModule() {
    ALOGD("%s", __func__);
    if (pAudioVocalIsolate) {
        aml_close_audio_vocal_isolate_module(pAudioVocalIsolate);
    }
    pAudioVocalIsolate = NULL;
    return 0;
}

int32_t AmlAiVocalIsolate::setEnable(bool enable) {
    UNUSED(enable);
    ALOGD("%s enable:%d", __func__, enable);
    if (pAudioVocalIsolate) {
        aml_set_audio_vocal_isolate_enable(pAudioVocalIsolate, enable);
        mEnable = enable;
    }
    return 0;
}

int32_t AmlAiVocalIsolate::setParam(AmlAiCmds key, AmlAiValues value) {
    int32_t ret = 0;
    if (!pAudioVocalIsolate) {
        return -1;
    }
    if (key == VOCAL_ISOLATE_ENABLE) {
        mEnable = value.value;
        aml_set_audio_vocal_isolate_enable(pAudioVocalIsolate, value.value);
    } else if (key == VOCAL_ISOLATE_GAIN) {
        mGain = value.fvalue;
        aml_set_audio_vocal_gain(pAudioVocalIsolate, value.fvalue);
        ALOGD("%s key:%d value:%f", __func__, key, value.fvalue);
    }

    return ret;
}
AmlAiValues AmlAiVocalIsolate::getParam(AmlAiCmds key) {
    UNUSED(key);
    ALOGD("%s key:%d", __func__, key);
    AmlAiValues ret = {.value = 0};
    if (!pAudioVocalIsolate) {
        return ret;
    }
    if (key == VOCAL_ISOLATE_ENABLE) {
        ret.value = aml_get_audio_vocal_isolate_enable(pAudioVocalIsolate);
    } else if (key == VOCAL_ISOLATE_GAIN) {
        ret.fvalue = aml_get_audio_vocal_gain(pAudioVocalIsolate);
    }
    return ret;
}
int32_t AmlAiVocalIsolate::processData(AmlAiAudioProcessInfo *info) {
    if (!pAudioVocalIsolate) {
        return -1;
    }
    // ALOGD("%s frames:%d", __func__, info->frames);
    audio_buffer_t inBuf;
    audio_buffer_t outBuf;
    inBuf.u8 = info->pInBuffer;
    inBuf.frameCount = info->frames;
    outBuf.u8 = info->pOutBuffer;
    outBuf.frameCount = info->frames;
    // aml_audio_loudness_module_process(pAudioVocalIsolate, &inBuf, &outBuf);
    aml_audio_vocal_isolate_module_process(pAudioVocalIsolate, &inBuf, &outBuf);
    return 0;
}
int32_t AmlAiVocalIsolate::updateConfig(AmlAiConfig config) {
    if (!pAudioVocalIsolate) {
        return 0;
    }
    ALOGV("%s samplerate:%d channels:%d format:%d channel_mask:%d", __func__, config.samplerate, config.channels, config.format, config.channel_mask);
    if (config.channels != mCurConfig.channels || config.channel_mask != mCurConfig.channel_mask) {
        audio_config_base_t audioConfig;
        audioConfig.channel_mask = config.channel_mask;
        audioConfig.sample_rate = config.samplerate;
        audioConfig.format = config.format;
        mCurConfig = config;
        aml_close_audio_vocal_isolate_module(pAudioVocalIsolate);
        pAudioVocalIsolate = aml_open_audio_vocal_isolate_module(&audioConfig, config.channels);
        if (pAudioVocalIsolate) {
            ALOGV("%s success, mEnable:%d sample_rate:%d channels:%d format:%d channel_mask:%d", __func__, mEnable, config.samplerate, config.channels, config.format, config.channel_mask);
            aml_set_audio_vocal_isolate_enable(pAudioVocalIsolate, mEnable);
            aml_set_audio_vocal_gain(pAudioVocalIsolate, mGain);
        } else {
            ALOGE("%s failed", __func__);
        }
    }
    return 0;
}
AmlAiVocalIsolate::AmlAiVocalIsolate() {
    mCurConfig.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    mCurConfig.channels = 2;
    mCurConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    mCurConfig.samplerate = 48000;
}
AmlAiVocalIsolate::~AmlAiVocalIsolate() {
}