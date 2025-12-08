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
#define LOG_TAG "[AUDIO_AI][CORE] AmlAiLoudness"

#include <log/log.h>
#include "ai_audio_loudness.hpp"
#include "ai_audio_module.hpp"

extern "C" {
    #include "aml_audio_loudness.h"
}

int32_t AmlAiLoudness::openModule(AmlAiConfig config, int32_t input_channel, void *tag) {
    UNUSED(config);
    UNUSED(input_channel);
    UNUSED(tag);
    audio_config_base_t audioConfig;
    audioConfig.channel_mask = config.channel_mask;
    audioConfig.sample_rate = config.samplerate;
    audioConfig.format = config.format;
    pAudioDlcModule = aml_open_audio_loudness_module(&audioConfig, input_channel);
    mCurConfig = config;
    ALOGD("%s, pAudioDlcModule:%p", __func__, pAudioDlcModule);
    return 0;
}

int32_t AmlAiLoudness::closeModule() {
    ALOGD("%s", __func__);
    if (pAudioDlcModule) {
        aml_close_audio_loudness_module(pAudioDlcModule);
    }
    pAudioDlcModule = NULL;
    return 0;
}
int32_t AmlAiLoudness::setEnable(bool enable) {
    UNUSED(enable);
    ALOGD("%s enable:%d", __func__, enable);
    mEnable = enable;
    if (pAudioDlcModule) {
        aml_set_audio_loudness_enable(pAudioDlcModule, enable);
    }
    return 0;
}
int32_t AmlAiLoudness::setParam(AmlAiCmds key, AmlAiValues value) {
    int32_t ret = 0;
    if (!pAudioDlcModule) {
        return -1;
    }
    ALOGD("%s key:%d value:%d", __func__, key, value.value);
    if (key == AmlAiCmds::LOUDNESS_GAIN) {
        mGain = value.value;
        ret = aml_set_audio_loudness_gain(pAudioDlcModule, value.value);
    } else if (key == AmlAiCmds::LOUDNESS_MUSIC_VOLUME) {
        mMusicGain = value.value;
        ret = aml_update_audio_loudness_volume(pAudioDlcModule, value.value);
    } else if (key == AmlAiCmds::LOUDNESS_ENABLE) {
        mEnable = (bool)value.value;
        ret = aml_set_audio_loudness_enable(pAudioDlcModule, value.value);
    }
    return ret;
}
AmlAiValues AmlAiLoudness::getParam(AmlAiCmds key) {
    UNUSED(key);
    ALOGD("%s key:%d", __func__, key);
    AmlAiValues ret = {.value = 0};
    if (!pAudioDlcModule) {
        return ret;
    }
    if (key == LOUDNESS_GAIN) {
        // ret = aml_get_audio_loudness_gain(pAudioDlcModule);
    } else if (key == LOUDNESS_ENABLE) {
        ret.value = aml_get_audio_loudness_enable(pAudioDlcModule);
    }
    return ret;
}
int32_t AmlAiLoudness::processData(AmlAiAudioProcessInfo *info) {
    if (!pAudioDlcModule) {
        return -1;
    }
    // ALOGD("%s frames:%d", __func__, info->frames);
    audio_buffer_t inBuf;
    audio_buffer_t outBuf;
    inBuf.u8 = info->pInBuffer;
    inBuf.frameCount = info->frames;
    outBuf.u8 = info->pOutBuffer;
    outBuf.frameCount = info->frames;
    aml_audio_loudness_module_process(pAudioDlcModule, &inBuf, &outBuf);
    return 0;
}
int32_t AmlAiLoudness::updateConfig(AmlAiConfig config) {
    if (!pAudioDlcModule) {
        return 0;
    }
    if (config.channels != mCurConfig.channels || config.channel_mask != mCurConfig.channel_mask) {
        aml_close_audio_loudness_module(pAudioDlcModule);
        audio_config_base_t audioConfig;
        audioConfig.channel_mask = config.channel_mask;
        audioConfig.sample_rate = config.samplerate;
        audioConfig.format = config.format;
        mCurConfig = config;
        pAudioDlcModule = aml_open_audio_loudness_module(&audioConfig, config.channels);
        if (pAudioDlcModule) {
            aml_set_audio_loudness_enable(pAudioDlcModule, mEnable);
            aml_set_audio_loudness_gain(pAudioDlcModule, mGain);
            aml_update_audio_loudness_volume(pAudioDlcModule, mMusicGain);
            ALOGV("%s success, mEnable:%d sample_rate:%d channels:%d format:%d", __func__, mEnable, config.samplerate, config.channels, config.format);
        } else {
            ALOGE("%s fail", __func__);
        }
    }
    return 0;
}

AmlAiLoudness::AmlAiLoudness() {
    mCurConfig.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    mCurConfig.channels = 2;
    mCurConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    mCurConfig.samplerate = 48000;
}

AmlAiLoudness::~AmlAiLoudness() {
    if (pAudioDlcModule) {
        aml_close_audio_loudness_module(pAudioDlcModule);
    }
}
