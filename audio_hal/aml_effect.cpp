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
 */
#define LOG_TAG "AML_EFFECT_SESSION"
#include <log/log.h>
#include <string.h>

#include <map>
#include <memory>
#include <vector>

#include "AmlEffectDefines.h"
#include "AmlLegacyEffect.h"
#include "aml_base64.h"
#include "aml_effect.h"
#include <mutex>
#include <pthread.h>

#define AUDIO_HAL_EFFECT_CHAR_MAX_LEN (512)

class AmlEffectPthreadLock {
public:
    AmlEffectPthreadLock(pthread_mutex_t* lock) : mLock(lock) {
        if (mLock == nullptr) {
            ALOGE("Lock pointer is null!");
            return;
        }

        int ret = pthread_mutex_lock(mLock);
        if (ret != 0) {
            std::string err_msg = "pthread_mutex_lock failed, error: " + std::to_string(ret);
            switch (ret) {
                case EDEADLK:
                    err_msg += " (Deadlock detected)";
                    break;
                case EINVAL:
                    err_msg += " (Invalid mutex)";
                    break;
                case EPERM:
                    err_msg += " (No permission to lock)";
                    break;
                default:
                    break;
            }
            ALOGE("%s", err_msg.c_str());;
        }
    }

    ~AmlEffectPthreadLock() {
        if (mLock == nullptr) {
            return;
        }

        int ret = pthread_mutex_unlock(mLock);
        if (ret != 0) {
            std::string err_msg = "pthread_mutex_unlock failed, error: " + std::to_string(ret);
            switch (ret) {
                case EPERM:
                    err_msg += " (Not owner of the mutex)";
                    break;
                case EINVAL:
                    err_msg += " (Invalid mutex)";
                    break;
                default:
                    break;
            }
            ALOGE("%s", err_msg.c_str());
        }
    }

    AmlEffectPthreadLock(const AmlEffectPthreadLock&) = delete;
    AmlEffectPthreadLock& operator=(const AmlEffectPthreadLock&) = delete;

private:
    pthread_mutex_t* mLock = nullptr;
};

class AudioEffectSession{
public:
    std::map<AmlLegacyEffect::aml_effect_type_e, std::shared_ptr<AmlLegacyEffect>> mEffectMap;
    std::mutex mLock;
private:
    AudioEffectSession() = default;
    ~AudioEffectSession() = default;
    AudioEffectSession(const AudioEffectSession&) = delete;
    AudioEffectSession& operator=(const AudioEffectSession&) = delete;
friend AudioEffectSession* get_effect_session();
};

AudioEffectSession *get_effect_session() {
    static AudioEffectSession instance;
    return &instance;
}

extern "C" {

static int32_t split_first_equal(const std::string &input, std::string &out_key, std::string &out_value) {
    if (input.empty()) {
        return -1;
    }
    size_t equal_pos = input.find('=');
    if (equal_pos == std::string::npos) {
        return -1;
    }
    out_key = input.substr(0, equal_pos);
    out_value = input.substr(equal_pos + 1);
    return 0;
}

static int aml_audio_effects_handle_setup_params(struct aml_audio_device *adev, std::string key, std::string value) {
    int ret = -1;
    // ALOGD("%s +++", __FUNCTION__);
    AmlLegacyEffect::aml_effect_type_e type = AmlLegacyEffect::AML_EFFECT_BALANCE;
    do {
        if (key.find(effect_type_name[type] + "_setup") != std::string::npos) {
            ret = 0;
            break;
        }
        type = static_cast<AmlLegacyEffect::aml_effect_type_e>(static_cast<int>(type) + 1);
    } while (type < AmlLegacyEffect::AML_EFFECT_NUM_MAX + 1);
    if (ret >= 0) {
        ALOGV("setup effect: %s, value: %s", effect_type_name[type].c_str(), value.c_str());
        AudioEffectSession *effect_session = get_effect_session();
        if (value == AUDIO_PARAMETER_VALUE_ON && effect_session != nullptr) {
            // setup
            ALOGV("+++ setup effect: %s", effect_type_name[type].c_str());
            if (effect_session->mEffectMap.contains(type) == true) {
                ALOGD("effect: %s already setup", effect_type_name[type].c_str());
                return 0;
            }
            effect_session->mEffectMap[type] = std::make_shared<AmlLegacyEffect>();
            if (effect_session->mEffectMap[type]) {
                effect_session->mEffectMap[type]->init(type);
                effect_uuid_t lcUuid;
                AmlLegacyEffect::stringToUuid(AmlLegacyEffect::amlEffectUUids[type], &lcUuid);
                effect_session->mEffectMap[type]->createEffect(&lcUuid, 0, 0, 0);
                if (adev->fm_output_stream != nullptr && adev->fm_output_stream->common.add_audio_effect != nullptr) {
                    adev->fm_output_stream->common.add_audio_effect(
                        &adev->fm_output_stream->common, effect_session->mEffectMap[type]->getHandle());
                }
                effect_session->mEffectMap[type]->enable(true);
            }
            ALOGV("--- setup effect: %s", effect_type_name[type].c_str());
        } else if (value == AUDIO_PARAMETER_VALUE_OFF && effect_session != nullptr) {
            // teardown
            if (effect_session->mEffectMap.contains(type) == true) {
                effect_session->mEffectMap[type]->enable(false);
                if (adev->fm_output_stream != nullptr && adev->fm_output_stream->common.remove_audio_effect != nullptr) {
                    adev->fm_output_stream->common.remove_audio_effect(
                        &adev->fm_output_stream->common, effect_session->mEffectMap[type]->getHandle());
                }
                effect_session->mEffectMap.erase(type);
            }
            ALOGV("teardown effect: %s", effect_type_name[type].c_str());
        }
    } else {
        ALOGE("effect type:%s not found in effect_map", key.c_str());
    }
    ALOGV("handle setup params, ret: %d", ret);
    // ALOGD("%s ---", __FUNCTION__);
    return ret;
}

static int aml_audio_effects_handle_set_params(struct aml_audio_device *adev, std::string key, std::string value) {
    int ret = -1;
    // ALOGD("%s +++", __FUNCTION__);
    AmlLegacyEffect::aml_effect_type_e type = AmlLegacyEffect::AML_EFFECT_BALANCE;
    do {
        if (key.find(effect_type_name[type]) != std::string::npos) {
            ret = 0;
            break;
        }
        type = static_cast<AmlLegacyEffect::aml_effect_type_e>(static_cast<int>(type) + 1);
    } while (type < AmlLegacyEffect::AML_EFFECT_NUM_MAX + 1);
    if (ret >= 0) {
        ALOGV("set effect: %s, value: %s", effect_type_name[type].c_str(), value.c_str());
        char *output = NULL;
        effect_param_t *effectParam = NULL;
        int32_t output_length = 0;
        int32_t commandRet = 0;
        do {
            AudioEffectSession *effect_session = get_effect_session();
            if (effect_session == nullptr || effect_session->mEffectMap.contains(type) == false) {
                ALOGE("effect not setup, effect:%s", effect_type_name[type].c_str());
                ret = -1;
                break;
            }
            uint32_t replySize = sizeof(int32_t);
            int32_t replyData = 0;
            int32_t decodeRet = base64_decode(value.c_str(), value.length(), &output, &output_length);
            if (decodeRet != 0 || output == NULL || output_length == 0) {
                ALOGE("base64_decode fail!, ret:%d, output:%p, output_length:%d", decodeRet, output, output_length);
                ret = -1;
                break;
            }
            ALOGV("base64_decode id:%s, ret:%d, output:%p, output_length:%d", key.c_str(), decodeRet, output,
                  output_length);
            commandRet = effect_session->mEffectMap[type]->command(EFFECT_CMD_SET_PARAM, output_length, output,
                                                                   &replySize, &replyData);
            if (commandRet != 0) {
                ALOGE("command fail!, effect:%s, ret:%d", effect_type_name[type].c_str(), commandRet);
                ret = -1;
                break;
            }
        } while (0);
        if (output != NULL) {
            free(output);
            output = NULL;
        }
    } else {
        ALOGE("effect type:%s not found in effect_map", key.c_str());
    }
    ALOGV("handle set params, ret: %d", ret);
    // ALOGD("%s ---", __FUNCTION__);
    return ret;
}

int aml_audio_effects_manager_set_parameters(struct aml_audio_device *adev, const char *parms) {
    AudioEffectSession *effect_session = get_effect_session();
    int ret = -1;
    std::string key, value;
    int splitRet = split_first_equal(parms, key, value);
    if (splitRet < 0 || key.empty() || value.empty() || key.find("effect_") == std::string::npos) {
        // ALOGD("invalid parameters: %s", parms);
        return -1;
    }
    // ALOGD("%s +++", __FUNCTION__);
    AmlEffectPthreadLock __lock(&adev->native_postprocess.lock);
    ALOGD("%s get postprocess lock success", __FUNCTION__);
    if (key.find("setup") != std::string::npos) {
        ret = aml_audio_effects_handle_setup_params(adev, key, value);
    } else {
        ret = aml_audio_effects_handle_set_params(adev, key, value);
    }
    // ALOGD("%s ---", __FUNCTION__);
    return ret;
}

int aml_audio_effects_manager_get_parameters(struct aml_audio_device *adev, const char *parms, char *output_buf, uint32_t output_max_len) {
    AudioEffectSession *effect_session = get_effect_session();
    int32_t ret = -1;
    std::string key, value;
    // ALOGD("%s +++", __FUNCTION__);
    ALOGV("+%s() parms:%s", __func__, parms);
    int splitRet = split_first_equal(parms, key, value);
    if (splitRet < 0 || key.empty() || value.empty() || key.find("effect_") == std::string::npos) {
        ALOGE("invalid parameters: %s", parms);
        return -1;
    }
    AmlEffectPthreadLock __lock(&adev->native_postprocess.lock);
    AmlLegacyEffect::aml_effect_type_e type = AmlLegacyEffect::AML_EFFECT_BALANCE;
    do {
        if (key.find(effect_type_name[type]) != std::string::npos) {
            ret = 0;
            break;
        }
        type = static_cast<AmlLegacyEffect::aml_effect_type_e>(static_cast<int>(type) + 1);
    } while (type < AmlLegacyEffect::AML_EFFECT_NUM_MAX + 1);

    if (ret >= 0) {
        char *output = nullptr;
        int32_t output_len = 0;
        char *encode_output = NULL;
        int32_t encode_output_len = 0;
        int32_t decodeRet = 0;
        int32_t encodeRet = 0;
        uint32_t replySize = 1024;
        char replyData[1024];
        do {
            ret = base64_decode(value.c_str(), value.size(), &output, &output_len);
            if (encodeRet != 0) {
                ALOGE("%s() base64_decode fail!, ret:%d", __func__, encodeRet);
                break;
            }
            ret = effect_session->mEffectMap[type]->command(EFFECT_CMD_GET_PARAM, output_len, output, &replySize,
                                                            &replyData);
            if (ret != 0) {
                ALOGE("command fail!, effect:%s, ret:%d", effect_type_name[type].c_str(), ret);
                ret = -1;
                break;
            }
            decodeRet = base64_encode(replyData, replySize, &encode_output, &encode_output_len);
            ALOGV("encode_output:%s", encode_output);
            if (decodeRet != 0 || encode_output == NULL || encode_output_len == 0) {
                break;
            }
            if (encode_output_len <= output_max_len) {
                memcpy(output_buf, encode_output, encode_output_len);
                output_buf[encode_output_len] = '\0';
                ret = 0;
            } else {
                ret = -1;
            }
        } while (0);
        if (output != NULL) {
            free(output);
            output_len = 0;
        }
        if (encode_output != NULL) {
            free(encode_output);
            encode_output_len = 0;
        }
    } else {
        ALOGE("effect type:%s not found in effect_map", key.c_str());
    }
    ALOGV("-%s() parms:%s, ret:%d", __func__, parms, ret);
    // ALOGD("%s ---", __FUNCTION__);
    return ret;
}

int aml_audio_effects_manager_init() {
    AudioEffectSession *effect_session = get_effect_session();
    if (effect_session != nullptr && effect_session->mEffectMap.empty() == false) {
        effect_session->mEffectMap.clear();
    }
    return 0;
}

int aml_audio_effects_manager_deinit() {
    AudioEffectSession *effect_session = get_effect_session();
    if (effect_session != nullptr) {
        effect_session->mEffectMap.clear();
    }
    return 0;
}

int aml_audio_effects_manager_on_fm_stream_open (struct aml_audio_device *adev) {
    AmlEffectPthreadLock __lock(&adev->native_postprocess.lock);
    AudioEffectSession *effect_session = get_effect_session();
    if (adev->fm_output_stream == NULL) {
        ALOGE("fm_output_stream is NULL");
        return -1;
    }
    if (effect_session == nullptr || effect_session->mEffectMap.empty() == true) {
        ALOGE("effect_session is NULL or effect_map is empty");
        return -1;
    }
    for (auto effect: effect_session->mEffectMap) {
        adev->fm_output_stream->common.add_audio_effect(
                        &adev->fm_output_stream->common, effect.second->getHandle());
    }
    return 0;
}

int aml_audio_effects_manager_on_primary_stream_close (struct aml_audio_device *adev) {
    AmlEffectPthreadLock __lock(&adev->native_postprocess.lock);
    AudioEffectSession *effect_session = get_effect_session();
    if (adev->fm_output_stream == NULL) {
        ALOGE("fm_output_stream is NULL");
        return -1;
    }
    if (effect_session == nullptr || effect_session->mEffectMap.empty() == true) {
        ALOGE("effect_session is NULL or effect_map is empty");
        return -1;
    }
    for (auto effect: effect_session->mEffectMap) {
        adev->fm_output_stream->common.remove_audio_effect(
                        &adev->fm_output_stream->common, effect.second->getHandle());
    }
    return 0;
}

}
