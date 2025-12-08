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

#define LOG_TAG "[AUDIO_AI][CORE] AmlAloopRecord"

#include <log/log.h>
#include "ai_audio_module.hpp"
#include "ai_audio_aloop_record.hpp"

extern "C" {
    #include "aml_audio_aloop_record.h"
}

int32_t AmlAloopRecord::openModule(AmlAiConfig config, int32_t input_channel, void *tag) {
    UNUSED(config);
    UNUSED(input_channel);
    UNUSED(tag);
    audio_config_base_t audioConfig;
    audioConfig.channel_mask = config.channel_mask;
    audioConfig.sample_rate = config.samplerate;
    audioConfig.format = config.format;
    pAudioAloopRecord = aml_audio_aloop_open(&audioConfig, input_channel);
    ALOGD("%s, pAudioAloopRecord:%p", __func__, pAudioAloopRecord);
    return 0;
}

int32_t AmlAloopRecord::closeModule() {
    ALOGD("%s", __func__);
    if (pAudioAloopRecord) {
        aml_audio_aloop_close(pAudioAloopRecord);
    }
    pAudioAloopRecord = NULL;
    return 0;
}
int32_t AmlAloopRecord::setEnable(bool enable) {
    UNUSED(enable);
    ALOGD("%s enable:%d", __func__, enable);
    if (pAudioAloopRecord) {
        mEnable = enable;
    }
    return 0;
}
int32_t AmlAloopRecord::setParam(AmlAiCmds key, AmlAiValues value) {
    int32_t ret = 0;
    if (!pAudioAloopRecord) {
        return -1;
    }
    if (key == ALOOP_RECORD_DELAY) {
        aml_audio_aloop_set_delay(pAudioAloopRecord, value.value);
        mDelayMs = value.value;
    }
    ALOGD("%s key:%d value:%d", __func__, key, value.value);
    return ret;
}
AmlAiValues AmlAloopRecord::getParam(AmlAiCmds key) {
    UNUSED(key);
    ALOGD("%s key:%d", __func__, key);
    AmlAiValues ret;
    ret.value = 0;
    if (!pAudioAloopRecord) {
        return ret;
    }
    if (key == ALOOP_RECORD_DELAY) {
        ret.value = aml_audio_aloop_get_delay(pAudioAloopRecord);
    }
    return ret;
}
int32_t AmlAloopRecord::processData(AmlAiAudioProcessInfo *info) {
    if (!pAudioAloopRecord) {
        return -1;
    }
    // ALOGD("%s frames:%d", __func__, info->frames);
    audio_buffer_t inBuf;
    audio_buffer_t outBuf;
    inBuf.u8 = info->pInBuffer;
    inBuf.frameCount = info->frames;
    outBuf.u8 = info->pOutBuffer;
    outBuf.frameCount = info->frames;
    int32_t bytes = info->frames * info->config.channels * sizeof(float);
    aml_audio_aloop_write(pAudioAloopRecord, info->pInBuffer, bytes);
    aml_audio_data_delay(pAudioAloopRecord, info->pInBuffer, bytes);
    return 0;
}
int32_t AmlAloopRecord::updateConfig(AmlAiConfig config) {
    if (pAudioAloopRecord) {
        return 0;
    }
    ALOGV("%s samplerate:%d channels:%d format:%d channel_mask:%d", __func__, config.samplerate, config.channels, config.format, config.channel_mask);
    if (config.channels != mCurConfig.channels || config.channel_mask != mCurConfig.channel_mask) {
        audio_config_base_t audioConfig;
        audioConfig.channel_mask = config.channel_mask;
        audioConfig.sample_rate = config.samplerate;
        audioConfig.format = config.format;
        mCurConfig = config;
        aml_audio_aloop_close(pAudioAloopRecord);
        pAudioAloopRecord = aml_audio_aloop_open(&audioConfig, config.channels);
        if (pAudioAloopRecord) {
            aml_audio_aloop_set_delay(pAudioAloopRecord, mDelayMs);
            ALOGV("%s success, mEnable:%d sample_rate:%d channels:%d format:%d channel_mask:%d", __func__, mEnable, config.samplerate, config.channels, config.format, config.channel_mask);
        } else {
            ALOGE("%s failed", __func__);
        }
    }
    return 0;
}
AmlAloopRecord::AmlAloopRecord() {
    mCurConfig.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    mCurConfig.channels = 2;
    mCurConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    mCurConfig.samplerate = 48000;
}

AmlAloopRecord::~AmlAloopRecord() {
    if (pAudioAloopRecord) {
        aml_audio_aloop_close(pAudioAloopRecord);
    }
}