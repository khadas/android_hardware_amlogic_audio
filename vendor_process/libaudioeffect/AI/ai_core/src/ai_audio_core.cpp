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
#include "log/log_main.h"
#include "system/audio-hal-enums.h"
#define LOG_TAG "[AUDIO_AI][CORE] AmlAiManager"
#include <audio_utils/format.h>
#include <log/log.h>
#include <stdint.h>
#include <string.h>
#include <system/audio.h>

#include <mutex>

#include "ai_audio_aiaq.hpp"
#include "ai_audio_aloop_record.hpp"
#include "ai_audio_enhancement.hpp"
#include "ai_audio_loudness.hpp"
#include "ai_audio_module.hpp"
#include "ai_audio_vocal_isolate.hpp"
#include "aml_audio_ai_core.h"

extern "C" {
#include "aml_dump_debug.h"
}

#define UNUSED(x) (void)(x)
#define AML_AI_MAX_PROCESS_SAMPLES (1024)

#define AUDIO_AI_IN_DUMP_PATH "/data/vendor/audiohal/ai_in.pcm"
#define AUDIO_AI_OUT_DUMP_PATH "/data/vendor/audiohal/ai_out.pcm"

std::string ai_module_name_list[] = {
    std::string("LOUDNESS"),  std::string("AIDE"), std::string("VOCAL_ISOLATE"),
    std::string("ALOOP"), std::string("AIAQ"),     std::string("ALL"),
};

std::string ai_cmd_str_list[] = {"LOUDNESS_ENABLE",
                                 "LOUDNESS_GAIN",
                                 "LOUDNESS_MUSIC_VOLUME",
                                 "ENHANCEMENT_ENABLE",
                                 "ENHANCEMENT_GAIN",
                                 "VOCAL_ISOLATE_ENABLE",
                                 "VOCAL_ISOLATE_VOLUME_GAIN",
                                 "VOCAL_ISOLATE_GAIN",
                                 "ALOOP_RECORD_ENABLE",
                                 "ALOOP_RECORD_DELAY",
                                 "AIAQ_ENABLE",
                                 "AIAQ_RESULT",
                                 "AI_CMD_MAX"};

typedef struct {
    AmlAiAudioTypes type;
    std::shared_ptr<AmlAiModule> pModuleHandler;
    bool isEnable;
    bool isCreate;
} AmlAiHandle;

class AmlAiManager {
   public:
    AmlAiConfig mSrcConfig;
    AmlAiConfig mPickConfig;
    AmlAiConfig mConvertConfig;
    uint8_t* mPickBuffer = nullptr;
    uint8_t* mConvertBuffer = nullptr;
    uint32_t mPickBufferMaxSize = 0;
    uint32_t mConvertBufferMaxSize = 0;
    AmlAiHandle mAiModules[AML_AI_TYPE_ALL];
    AmlAiManager(const AmlAiManager&) = delete;
    AmlAiManager& operator=(const AmlAiManager&) = delete;
    static AmlAiManager* getInstance();
    int32_t setConfig(AmlAiConfig config);
    int32_t openModule(AmlAiConfig config, int32_t input_channel, AmlAiAudioTypes type, void* tag);
    int32_t closeModule(AmlAiAudioTypes type);
    int32_t queryModule(AmlAiAudioTypes type);
    int32_t setEnable(AmlAiAudioTypes type, bool enable);
    bool getEnable(AmlAiAudioTypes type);
    int32_t setParam(AmlAiAudioTypes type, AmlAiCmds key, AmlAiValues value);
    AmlAiValues getParam(AmlAiAudioTypes type, AmlAiCmds key);
    int32_t audioProcess(AmlAiAudioProcessInfo* info);

   private:
    AmlAiManager();
    ~AmlAiManager();
    int32_t updateConfig(AmlAiConfig config);
    int32_t convertFormat(int32_t frames, int32_t channels, audio_format_t srcformat, uint8_t* srcData,
                          audio_format_t dstFormat, uint8_t* dstData);
    int32_t pickChannels(int32_t frames, audio_format_t format, int32_t srcChannels, uint8_t* srcData,
                         int32_t dstChannels, uint8_t* dstData);
    int32_t mergeChannels(int32_t frames, audio_format_t format, int32_t srcChannels, uint8_t* srcData,
                          int32_t dstChannels, uint8_t* dstData);
    bool mIsConfig = false;
    bool mHasActiveEffect = false;
    std::mutex mMutex;
};

AmlAiManager* AmlAiManager::getInstance() {
    static AmlAiManager instance;
    return &instance;
}

int32_t AmlAiManager::setConfig(AmlAiConfig config) {
    std::unique_lock<std::mutex> __lock(mMutex);
    if (config.channels != mSrcConfig.channels || config.format != mSrcConfig.format ||
        config.samplerate != mSrcConfig.samplerate) {
        ALOGD("%s ch:%d format:%d samplerate:%d", __func__, config.channels, config.format, config.samplerate);
        updateConfig(config);
    } else {
        ALOGD("config(%d %d %d) not change", mSrcConfig.channels, mSrcConfig.format, mSrcConfig.samplerate);
    }
    mIsConfig = true;
    return 0;
}

int32_t AmlAiManager::updateConfig(AmlAiConfig config) {
    ALOGD("updateConfig(%d %d %d ch_mask:%x) -> (%d %d %d ch_mask:%x)", mSrcConfig.channels, mSrcConfig.format, mSrcConfig.samplerate, mSrcConfig.channel_mask,
          config.channels, config.format, config.samplerate, config.channel_mask);
    mSrcConfig = config;
    if (config.channel_mask == AUDIO_CHANNEL_OUT_5POINT1) {
        mPickConfig.channels = 6;
        mPickConfig.format = config.format;
        mPickConfig.samplerate = 48000;
        mPickConfig.channel_mask = AUDIO_CHANNEL_OUT_5POINT1;
        mConvertConfig.channels = 6;
        mConvertConfig.format = AUDIO_FORMAT_PCM_FLOAT;
        mConvertConfig.samplerate = 48000;
        mConvertConfig.channel_mask = AUDIO_CHANNEL_OUT_5POINT1;
    } else if (config.channel_mask == AUDIO_CHANNEL_OUT_7POINT1) {
        mPickConfig.channels = 8;
        mPickConfig.format = config.format;
        mPickConfig.samplerate = 48000;
        mPickConfig.channel_mask = AUDIO_CHANNEL_OUT_7POINT1;
        mConvertConfig.channels = 8;
        mConvertConfig.format = AUDIO_FORMAT_PCM_FLOAT;
        mConvertConfig.samplerate = 48000;
        mConvertConfig.channel_mask = AUDIO_CHANNEL_OUT_7POINT1;
    } else {
        mPickConfig.channels = 2;
        mPickConfig.format = config.format;
        mPickConfig.samplerate = 48000;
        mPickConfig.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
        mConvertConfig.channels = 2;
        mConvertConfig.format = AUDIO_FORMAT_PCM_FLOAT;
        mConvertConfig.samplerate = 48000;
        mConvertConfig.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    }

    if (mConvertBuffer != nullptr) {
        free(mConvertBuffer);
        mConvertBuffer = nullptr;
        mConvertBufferMaxSize = 0;
    }
    if (mPickBuffer != nullptr) {
        free(mPickBuffer);
        mPickBuffer = nullptr;
        mPickBufferMaxSize = 0;
    }
    uint32_t pickNeedSize =
        audio_bytes_per_frame(mPickConfig.channels, mPickConfig.format) * AML_AI_MAX_PROCESS_SAMPLES;
    uint32_t convertNeedSize =
        audio_bytes_per_frame(mConvertConfig.channels, mConvertConfig.format) * AML_AI_MAX_PROCESS_SAMPLES;
    if (convertNeedSize > mConvertBufferMaxSize) {
        uint8_t* tmp_buffer = (uint8_t*)realloc(mConvertBuffer, convertNeedSize << 1);
        if (tmp_buffer == NULL) {
            ALOGE("realloc convert buffer failed");
        } else {
            mConvertBuffer = tmp_buffer;
            mConvertBufferMaxSize = convertNeedSize << 1;
            ALOGD("alloc convert buffer:%p size:%d", mConvertBuffer, mConvertBufferMaxSize);
        }
    }
    if (pickNeedSize > mPickBufferMaxSize) {
        uint8_t* tmp_buffer = (uint8_t*)realloc(mPickBuffer, pickNeedSize << 1);
        if (tmp_buffer == NULL) {
            ALOGE("realloc pick buffer failed");
        } else {
            mPickBuffer = tmp_buffer;
            mPickBufferMaxSize = pickNeedSize << 1;
            ALOGD("alloc pick buffer:%p size:%d", mPickBuffer, mPickBufferMaxSize);
        }
    }
    return 0;
}

AmlAiManager::AmlAiManager() {
    mSrcConfig.channels = 2;
    mSrcConfig.samplerate = 48000;
    mSrcConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    mPickConfig.channels = 2;
    mPickConfig.samplerate = 48000;
    mPickConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    mConvertConfig.channels = 2;
    mConvertConfig.samplerate = 48000;
    mConvertConfig.format = AUDIO_FORMAT_PCM_FLOAT;
    for (int32_t i = 0; i < AML_AI_TYPE_ALL; i++) {
        mAiModules[i].type = (AmlAiAudioTypes)i;
        mAiModules[i].isCreate = false;
        mAiModules[i].isEnable = false;
        mAiModules[i].pModuleHandler = nullptr;
    }
}

AmlAiManager::~AmlAiManager() {
    if (mConvertBuffer != nullptr) {
        free(mConvertBuffer);
        mConvertBuffer = nullptr;
        mConvertBufferMaxSize = 0;
    }
    if (mPickBuffer != nullptr) {
        free(mPickBuffer);
        mPickBuffer = nullptr;
        mPickBufferMaxSize = 0;
    }
    mIsConfig = false;
}

int32_t AmlAiManager::openModule(AmlAiConfig config, int32_t input_channel, AmlAiAudioTypes type, void* tag) {
    if (type <= AML_AI_TYPE_UNKNOWN || type >= AML_AI_TYPE_ALL) {
        ALOGD("%s AI type:%d is invalid", __func__, type);
        return -1;
    }
    std::unique_lock<std::mutex> __lock(mMutex);
    UNUSED(config);
    UNUSED(input_channel);
    int32_t ret = 0;

    if (mAiModules[type].isCreate == false) {
        mAiModules[type].isEnable = false;
        mAiModules[type].pModuleHandler = nullptr;
        if (type == AML_AI_TYPE_LOUDNESS) {
            mAiModules[type].pModuleHandler = std::make_shared<AmlAiLoudness>();
        } else if (type == AML_AI_TYPE_ENHANCEMENT) {
            mAiModules[type].pModuleHandler = std::make_shared<AmlAiEnhancement>();
        } else if (type == AML_AI_TYPE_VOCAL_ISOLATE) {
            mAiModules[type].pModuleHandler = std::make_shared<AmlAiVocalIsolate>();
        } else if (type == AML_AI_TYPE_ALOOP) {
            mAiModules[type].pModuleHandler = std::make_shared<AmlAloopRecord>();
        } else if (type == AML_AI_TYPE_AIAQ) {
            mAiModules[type].pModuleHandler = std::make_shared<AmlAiAq>();
        }

        if (mAiModules[type].pModuleHandler == NULL) {
            ALOGD("%s ai_module:%s open failed", __func__, ai_module_name_list[type].c_str());
            return -1;
        }

        if (input_channel != mPickConfig.channels) {
            ALOGD("input_channel:%d pick_channel:%d", input_channel, mPickConfig.channels);
        }
        ret = mAiModules[type].pModuleHandler->openModule(mConvertConfig, mConvertConfig.channels, tag);
        if (ret == 0) {
            mAiModules[type].isCreate = true;
            mAiModules[type].isEnable = false;
        } else {
            ret = -1;
        }
        ALOGD("%s ai_module:%s ret:%d", __func__, ai_module_name_list[type].c_str(), ret);
    } else {
        ALOGD("%s ai_module:%s already created", __func__, ai_module_name_list[type].c_str());
    }
    return 0;
}

int32_t AmlAiManager::closeModule(AmlAiAudioTypes type) {
    std::unique_lock<std::mutex> __lock(mMutex);
    ALOGD("%s ai_module:%s", __func__, ai_module_name_list[type].c_str());
    if (type == AML_AI_TYPE_ALL) {
        for (int i = 0; i < AML_AI_TYPE_ALL; i++) {
            if (mAiModules[i].isCreate == true) {
                mAiModules[i].pModuleHandler->closeModule();
                mAiModules[i].isCreate = false;
                mAiModules[i].isEnable = false;
                mAiModules[i].pModuleHandler = nullptr;
            }
        }
    } else {
        if (mAiModules[type].isCreate == true) {
            mAiModules[type].isEnable = false;
            mAiModules[type].isCreate = false;
            mAiModules[type].pModuleHandler->closeModule();
            mAiModules[type].pModuleHandler = nullptr;
        }
    }
    return 0;
}

int32_t AmlAiManager::queryModule(AmlAiAudioTypes type) {
    std::unique_lock<std::mutex> __lock(mMutex);
    return mAiModules[type].isCreate ? true : false;
}

int32_t AmlAiManager::setEnable(AmlAiAudioTypes type, bool enable) {
    bool isHasActiveEffect = false;
    std::unique_lock<std::mutex> __lock(mMutex);
    if (mAiModules[type].isCreate == true) {
        mAiModules[type].isEnable = enable;
        mAiModules[type].pModuleHandler->setEnable(enable);
    }
    for (int i = 0; i < AML_AI_TYPE_ALL; i++) {
        if (mAiModules[i].isCreate && mAiModules[i].isEnable) {
            isHasActiveEffect = true;
            break;
        }
    }
    mHasActiveEffect = isHasActiveEffect;
    ALOGD("%s ai_module:%s enable:%d hasActive:%d", __func__, ai_module_name_list[type].c_str(), enable,
          mHasActiveEffect);
    return 0;
}

bool AmlAiManager::getEnable(AmlAiAudioTypes type) {
    bool enable = false;
    std::unique_lock<std::mutex> __lock(mMutex);
    if (mAiModules[type].isCreate == true && mAiModules[type].isEnable == true) {
        enable = true;
    }
    ALOGD("%s ai_module:%s enable:%d", __func__, ai_module_name_list[type].c_str(), enable);
    return enable;
}

int32_t AmlAiManager::setParam(AmlAiAudioTypes type, AmlAiCmds key, AmlAiValues value) {
    std::unique_lock<std::mutex> __lock(mMutex);
    int ret = 0;
    if (mAiModules[type].isCreate == true) {
        ret = mAiModules[type].pModuleHandler->setParam(key, value);
        ALOGD("%s ai_module:%s, key:%s value:[%d %f] ret:%d", __func__, ai_module_name_list[type].c_str(),
              ai_cmd_str_list[key].c_str(), value.value, value.fvalue, ret);
    }
    return ret;
}

AmlAiValues AmlAiManager::getParam(AmlAiAudioTypes type, AmlAiCmds key) {
    std::unique_lock<std::mutex> __lock(mMutex);
    AmlAiValues ret{};
    if (mAiModules[type].isCreate == true) {
        ret = mAiModules[type].pModuleHandler->getParam(key);
        ALOGD("%s ai_module:%s key:%s ret:[%d %f]", __func__, ai_module_name_list[type].c_str(),
              ai_cmd_str_list[key].c_str(), ret.value, ret.fvalue);
    }
    return ret;
}

int32_t AmlAiManager::audioProcess(AmlAiAudioProcessInfo* info) {
    std::unique_lock<std::mutex> __lock(mMutex);
    bool isNeedUpdate = false;
    // ALOGD("%s info(ch:%d format:%d samplerate:%d channel_mask:%x) frames:%d", __func__, info->config.channels, info->config.format,
    //       info->config.samplerate, info->config.channel_mask, info->frames);
    if (mHasActiveEffect == false) {
        // ALOGD("%s no active AI effect", __func__);
        return 0;
    }

    if (info->config.channels != mSrcConfig.channels || info->config.format != mSrcConfig.format ||
        info->config.samplerate != mSrcConfig.samplerate || info->config.channel_mask != mSrcConfig.channel_mask) {
        updateConfig(info->config);
        for (int32_t i = 0; i < AML_AI_TYPE_ALL; i++) {
            if (mAiModules[i].pModuleHandler != nullptr) {
                ALOGD("call updateConfig for %s +++", ai_module_name_list[i].c_str());
                mAiModules[i].pModuleHandler->updateConfig(mConvertConfig);
                ALOGD("call updateConfig for %s ---", ai_module_name_list[i].c_str());
            }
        }
    }

    uint32_t src_sample_width = audio_bytes_per_sample(mSrcConfig.format);
    uint32_t src_frame_size = src_sample_width * mSrcConfig.channels;
    uint32_t src_input_bytes = src_frame_size * info->frames;
    int32_t ret = 0;

    if (get_debug_value(AML_DUMP_AUDIOHAL_EFFECT) || get_debug_value(AML_DUMP_AUDIOHAL_AIAUDIO)) {
        aml_dump_audio_bitstreams(AUDIO_AI_IN_DUMP_PATH, info->pInBuffer, src_input_bytes);
    }

    do {
        uint32_t pickNeedSize = audio_bytes_per_frame(mPickConfig.channels, mPickConfig.format) * info->frames;
        uint32_t convertNeedSize = audio_bytes_per_frame(mConvertConfig.channels, mConvertConfig.format) * info->frames;
        if (convertNeedSize > mConvertBufferMaxSize) {
            uint8_t* tmp_buffer = (uint8_t*)realloc(mConvertBuffer, convertNeedSize << 1);
            if (tmp_buffer == NULL) {
                ALOGE("realloc convert buffer failed");
                ret = -1;
                break;
            } else {
                mConvertBuffer = tmp_buffer;
                mConvertBufferMaxSize = convertNeedSize << 1;
            }
        }

        if (pickNeedSize > mPickBufferMaxSize) {
            uint8_t* tmp_buffer = (uint8_t*)realloc(mPickBuffer, pickNeedSize << 1);
            if (tmp_buffer == NULL) {
                ALOGE("realloc pick buffer failed");
                ret = -1;
                break;
            } else {
                mPickBuffer = tmp_buffer;
                mPickBufferMaxSize = pickNeedSize << 1;
            }
        }

        pickChannels(info->frames, mPickConfig.format, mSrcConfig.channels, info->pInBuffer, mPickConfig.channels,
                     mPickBuffer);

        convertFormat(info->frames, mConvertConfig.channels, mPickConfig.format, mPickBuffer, mConvertConfig.format,
                      mConvertBuffer);

        AmlAiAudioProcessInfo processInfo;
        processInfo.frames = info->frames;
        processInfo.config = mConvertConfig;
        processInfo.pInBuffer = mConvertBuffer;
        processInfo.pOutBuffer = mConvertBuffer;
        for (int32_t i = 0; i < AML_AI_TYPE_ALL; i++) {
            if (mAiModules[i].isCreate && mAiModules[i].isEnable) {
                mAiModules[i].pModuleHandler->processData(&processInfo);
            }
        }

        convertFormat(info->frames, mConvertConfig.channels, mConvertConfig.format, mConvertBuffer, mPickConfig.format,
                      mPickBuffer);

        mergeChannels(info->frames, mPickConfig.format, mPickConfig.channels, mPickBuffer, mSrcConfig.channels,
                      info->pInBuffer);
    } while (0);

    if (get_debug_value(AML_DUMP_AUDIOHAL_EFFECT) || get_debug_value(AML_DUMP_AUDIOHAL_AIAUDIO)) {
        aml_dump_audio_bitstreams(AUDIO_AI_OUT_DUMP_PATH, info->pInBuffer, src_input_bytes);
    }

    return 0;
}

int32_t AmlAiManager::convertFormat(int32_t frames, int32_t channels, audio_format_t srcformat, uint8_t* srcData,
                                    audio_format_t dstFormat, uint8_t* dstData) {
    memcpy_by_audio_format(dstData, dstFormat, srcData, srcformat, frames * channels);
    return 0;
}
int32_t AmlAiManager::pickChannels(int32_t frames, audio_format_t format, int32_t srcChannels, uint8_t* srcData,
                                   int32_t dstChannels, uint8_t* dstData) {
    uint8_t* temp_ptr = dstData;
    uint8_t* in_ptr = srcData;
    uint32_t sample_width = audio_bytes_per_sample(format);
    for (int sample = 0; sample < frames; sample++) {
        memcpy(temp_ptr, in_ptr, dstChannels * sample_width);
        temp_ptr += dstChannels * sample_width;
        in_ptr += srcChannels * sample_width;
    }
    return 0;
}

int32_t AmlAiManager::mergeChannels(int32_t frames, audio_format_t format, int32_t srcChannels, uint8_t* srcData,
                                    int32_t dstChannels, uint8_t* dstData) {
    uint8_t* temp_ptr = dstData;
    uint8_t* in_ptr = srcData;
    uint32_t sample_width = audio_bytes_per_sample(format);
    for (int sample = 0; sample < frames; sample++) {
        memcpy(temp_ptr, in_ptr, srcChannels * sample_width);
        temp_ptr += dstChannels * sample_width;
        in_ptr += srcChannels * sample_width;
    }
    return 0;
}

extern "C" {

void aml_ai_destroy(void* instance) { AmlAiManager* manager = (AmlAiManager*)instance; }

int32_t aml_ai_set_config(AmlAiConfig config) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    if (manager != NULL) {
        manager->setConfig(config);
    }
    return 0;
}

int32_t aml_ai_audio_open_module(AmlAiConfig config, int32_t input_channel, AmlAiAudioTypes type, void* tag) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->openModule(config, input_channel, type, tag);
}

bool aml_ai_audio_query_module(AmlAiAudioTypes type) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->queryModule(type);
}

int32_t aml_ai_audio_close_module(AmlAiAudioTypes type) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->closeModule(type);
}

int32_t aml_ai_audio_set_enable(AmlAiAudioTypes type, bool enable) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->setEnable(type, enable);
}

bool aml_ai_audio_get_enable(AmlAiAudioTypes type) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->getEnable(type);
}

int32_t aml_ai_audio_set_param(AmlAiAudioTypes type, AmlAiCmds key, AmlAiValues value) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->setParam(type, key, value);
}

AmlAiValues aml_ai_audio_get_param(AmlAiAudioTypes type, AmlAiCmds key) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->getParam(type, key);
}

int32_t aml_ai_audio_process_l(AmlAiAudioProcessInfo* info) {
    AmlAiManager* manager = (AmlAiManager*)AmlAiManager::getInstance();
    return manager->audioProcess(info);
}

int32_t aml_ai_audio_process(int32_t frames, int32_t channels, audio_format_t format, audio_channel_mask_t channel_mask,
                             uint8_t* data) {
    AmlAiAudioProcessInfo ai_info;
    ai_info.frames = frames;
    ai_info.config.channels = channels;
    ai_info.config.samplerate = 48000;
    ai_info.config.format = format;
    ai_info.config.channel_mask = channel_mask;
    ai_info.pInBuffer = (uint8_t*)data;
    ai_info.pOutBuffer = (uint8_t*)data;
    return aml_ai_audio_process_l(&ai_info);
}
}
