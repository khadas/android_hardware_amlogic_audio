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

#include "system/audio-hal-enums.h"
#define LOG_TAG "[AUDIO_AI][CORE] AmlAiAq"

#include <log/log.h>
#include "ai_audio_module.hpp"
#include "ai_audio_aiaq.hpp"

extern "C" {
    #include "aml_audio_aiaq.h"
}

int32_t AmlAiAq::openModule(AmlAiConfig config, int32_t input_channel, void *tag) {
    UNUSED(config);
    UNUSED(input_channel);
    audio_config_base_t audioConfig;
    audioConfig.channel_mask = config.channel_mask;
    audioConfig.sample_rate = config.samplerate;
    audioConfig.format = config.format;
    pAudioMixer = (struct aml_mixer_handle*)tag;
    pAudioAiAq = aml_aiaq_open_module(&audioConfig, input_channel, (struct aml_mixer_handle * )tag);
    ALOGD("%s, pAudioAiAq:%p", __func__, pAudioAiAq);
    return 0;
}

int32_t AmlAiAq::closeModule() {
    ALOGD("%s", __func__);
    if (pAudioAiAq) {
        aml_aiaq_close_module(pAudioAiAq);
    }
    pAudioAiAq = NULL;
    return 0;
}

int32_t AmlAiAq::setEnable(bool enable) {
    UNUSED(enable);
    ALOGD("%s enable:%d", __func__, enable);
    if (pAudioAiAq) {
        aml_aiaq_module_command(pAudioAiAq, enable? AIAQ_CMD_ENABLE : AIAQ_CMD_DISABLE);
        mEnable = enable;
    }
    return 0;
}

int32_t AmlAiAq::setParam(AmlAiCmds key, AmlAiValues value) {
    int32_t ret = 0;
    if (!pAudioAiAq) {
        return -1;
    }
    if (key == AIAQ_ENABLE) {
        setEnable(value.value);
        mEnable = value.value;
    }
    ALOGD("%s key:%d value:%d", __func__, key, value.value);
    return ret;
}
AmlAiValues AmlAiAq::getParam(AmlAiCmds key) {
    UNUSED(key);
    AmlAiValues ret = {.value = 0};
    if (!pAudioAiAq) {
        return ret;
    }
    if (key == AIAQ_RESULT) {
        ret.value = aml_aiaq_get_process_result(pAudioAiAq);
    }
    ALOGD("%s key:%d ret:%d", __func__, key, ret.value);
    return ret;
}
int32_t AmlAiAq::processData(AmlAiAudioProcessInfo *info) {
    if (!pAudioAiAq) {
        return -1;
    }
    audio_buffer_t inBuf;
    audio_buffer_t outBuf;
    inBuf.u8 = info->pInBuffer;
    inBuf.frameCount = info->frames;
    outBuf.u8 = info->pOutBuffer;
    outBuf.frameCount = info->frames;
    int32_t bytes = info->frames * info->config.channels * sizeof(float);
    aml_aiaq_process(pAudioAiAq, &inBuf, &outBuf, info->config.format);
    return 0;
}

int32_t AmlAiAq::updateConfig(AmlAiConfig config) {
    if (!pAudioAiAq) {
        return 0;
    }
    ALOGV("%s samplerate:%d channels:%d format:%d channel_mask:%d", __func__, config.samplerate, config.channels, config.format, config.channel_mask);
    if (config.channels != mCurConfig.channels || config.channel_mask != mCurConfig.channel_mask) {
        audio_config_base_t audioConfig;
        audioConfig.channel_mask = config.channel_mask;
        audioConfig.sample_rate = config.samplerate;
        audioConfig.format = config.format;
        mCurConfig = config;
        aml_aiaq_close_module(pAudioAiAq);
        pAudioAiAq = aml_aiaq_open_module(&audioConfig, config.channels, (struct aml_mixer_handle*)pAudioMixer);
        if (pAudioAiAq) {
            aml_aiaq_module_command(pAudioAiAq, mEnable? AIAQ_CMD_ENABLE : AIAQ_CMD_DISABLE);
            ALOGV("%s success, mEnable:%d sample_rate:%d channels:%d format:%d channel_mask:%d", __func__, mEnable, config.samplerate, config.channels, config.format, config.channel_mask);
        } else {
            ALOGE("%s failed", __func__);
        }
    }
    return 0;
}
AmlAiAq::AmlAiAq() {
    mCurConfig.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    mCurConfig.channels = 2;
    mCurConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    mCurConfig.samplerate = 48000;
}
AmlAiAq::~AmlAiAq() {
    if (pAudioAiAq) {
        aml_aiaq_close_module(pAudioAiAq);
    }
}