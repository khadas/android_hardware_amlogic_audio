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
#define LOG_TAG "[AUDIO_AI][CORE] AmlAiEnhancement"

#include <log/log.h>
#include "ai_audio_enhancement.hpp"
#include "ai_audio_module.hpp"
#include <audio_utils/primitives.h>

extern "C" {
    #include "aml_audio_enhancement.h"
}

int32_t AmlAiEnhancement::openModule(AmlAiConfig config, int32_t input_channel, void *tag) {
    UNUSED(config);
    UNUSED(input_channel);
    UNUSED(tag);
    audio_config_base_t audioConfig;
    audioConfig.channel_mask = config.channel_mask;
    audioConfig.sample_rate = config.samplerate;
    audioConfig.format = AUDIO_FORMAT_PCM_32_BIT;
    mCurConfig = config;
    ALOGD("input_format:%d enhance_need_format:%d input_channel:%d", config.format, audioConfig.format, input_channel);
    // pAudioEnhanceModule = aml_open_audio_loudness_module(&audioConfig, input_channel);
    pAudioEnhanceModule = aml_open_audio_enhancement_module(&audioConfig, input_channel);
    ALOGD("%s, pAudioEnhanceModule:%p", __func__, pAudioEnhanceModule);
    return 0;
}

int32_t AmlAiEnhancement::closeModule() {
    ALOGD("%s", __func__);
    if (pAudioEnhanceModule) {
        aml_close_audio_enhancement_module(pAudioEnhanceModule);
    }
    pAudioEnhanceModule = NULL;
    return 0;
}
int32_t AmlAiEnhancement::setEnable(bool enable) {
    UNUSED(enable);
    ALOGD("%s enable:%d", __func__, enable);
    if (pAudioEnhanceModule) {
        aml_set_audio_enhancement_enable(pAudioEnhanceModule, enable);
        mEnable = enable;
    }
    return 0;
}
int32_t AmlAiEnhancement::setParam(AmlAiCmds key, AmlAiValues value) {
    UNUSED(key);
    UNUSED(value);
    int32_t ret = 0;
    if (!pAudioEnhanceModule) {
        return -1;
    }
    if (key == ENHANCEMENT_ENABLE) {
        mEnable = value.value;
        aml_set_audio_enhancement_enable(pAudioEnhanceModule, value.value);
    } else if (key == ENHANCEMENT_GAIN) {
        mGain = value.value;
        aml_set_audio_enhancement_gain(pAudioEnhanceModule, value.value);
    }
    return ret;
}

AmlAiValues AmlAiEnhancement::getParam(AmlAiCmds key) {
    UNUSED(key);
    ALOGD("%s key:%d", __func__, key);
    AmlAiValues ret;
    ret.value = 0;
    if (!pAudioEnhanceModule) {
        return ret;
    }
    if (key == ENHANCEMENT_ENABLE) {
        ret.value = aml_get_audio_enhancement_enable(pAudioEnhanceModule);
    } else if (key == ENHANCEMENT_GAIN) {
        ret.value = aml_get_audio_enhancement_gain(pAudioEnhanceModule);
    }
    return ret;
}

int32_t AmlAiEnhancement::processData(AmlAiAudioProcessInfo *info) {
    if (!pAudioEnhanceModule) {
        return -1;
    }
    // ALOGD("%s frames:%d format:%d", __func__, info->frames, info->config.format);
    audio_buffer_t inBuf;
    audio_buffer_t outBuf;
    inBuf.u8 = info->pInBuffer;
    inBuf.frameCount = info->frames;
    outBuf.u8 = info->pOutBuffer;
    outBuf.frameCount = info->frames;

    if (info->config.format == AUDIO_FORMAT_PCM_FLOAT) {
        memcpy_to_i32_from_float(inBuf.s32, inBuf.f32, info->frames * info->config.channels);
    }
    aml_audio_enhancement_module_process(pAudioEnhanceModule, &inBuf, &outBuf);
    if (info->config.format == AUDIO_FORMAT_PCM_FLOAT) {
        memcpy_to_float_from_i32(outBuf.f32, outBuf.s32, info->frames * info->config.channels);
    }
    return 0;
}

int32_t AmlAiEnhancement::updateConfig(AmlAiConfig config) {
    if (!pAudioEnhanceModule) {
        return 0;
    }
    ALOGV("%s samplerate:%d channels:%d format:%d channel_mask:%d", __func__, config.samplerate, config.channels, config.format, config.channel_mask);
    if (config.channels != mCurConfig.channels || config.channel_mask != mCurConfig.channel_mask) {
        audio_config_base_t audioConfig;
        audioConfig.channel_mask = config.channel_mask;
        audioConfig.sample_rate = config.samplerate;
        audioConfig.format = AUDIO_FORMAT_PCM_32_BIT;
        mCurConfig = config;
        aml_close_audio_enhancement_module(pAudioEnhanceModule);
        pAudioEnhanceModule = aml_open_audio_enhancement_module(&audioConfig, config.channels);
        if (pAudioEnhanceModule) {
            aml_set_audio_enhancement_enable(pAudioEnhanceModule, mEnable);
            aml_set_audio_enhancement_gain(pAudioEnhanceModule, mGain);
            aml_update_audio_channel_mask(pAudioEnhanceModule, config.channel_mask);
            ALOGV("%s success, mEnable:%d sample_rate:%d channels:%d format:%d channel_mask:%d", __func__, mEnable, config.samplerate, config.channels, config.format, config.channel_mask);
        } else {
            ALOGE("%s failed", __func__);
        }
    }
    return 0;
}

AmlAiEnhancement::AmlAiEnhancement() {
    mCurConfig.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    mCurConfig.channels = 2;
    mCurConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    mCurConfig.samplerate = 48000;
}
AmlAiEnhancement::~AmlAiEnhancement() {
}
