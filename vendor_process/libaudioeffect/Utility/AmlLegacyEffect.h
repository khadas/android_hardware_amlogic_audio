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

#ifndef AML_AML_LEGACYEFFECT_FACTORY_H_
#define AML_AML_LEGACYEFFECT_FACTORY_H_

#include <hardware/audio_effect.h>
#include <dirent.h>
#include <pthread.h>
#include <cutils/compiler.h>
#include <string>
#include <memory>
#include <system/audio.h>

class AmlLegacyEffect {
public:
    enum aml_effect_type_e {
        AML_EFFECT_BALANCE = 0,
        AML_EFFECT_HPEQ,
        AML_EFFECT_TREBLE_BASS,
        AML_EFFECT_VIRTUAL_SURROUND,
        AML_EFFECT_DPE,
        AML_EFFECT_DAP,
        AML_EFFECT_VIRTUALX,
        AML_EFFECT_DBX,
        AML_EFFECT_NUM_MIN = AML_EFFECT_BALANCE,
        AML_EFFECT_NUM_MAX = AML_EFFECT_DBX,
    };

    enum effect_stat_e {
        INVALID = -1,
        LOADED_OK =0,
        CREATED = 1,
        CONFIGURED,
        ENABLED,
        DISABLED,
        RELEASED,
    };

    static const char *amlEffectLibNames[AML_EFFECT_NUM_MAX + 1];
    static const char *amlEffectUUids[AML_EFFECT_NUM_MAX + 1];

    AmlLegacyEffect();

    ~AmlLegacyEffect();

    static int stringToUuid(const char *str, effect_uuid_t *uuid);

    AmlLegacyEffect(const AmlLegacyEffect&) = delete;
    AmlLegacyEffect& operator=(const AmlLegacyEffect&) = delete;

    int32_t init(aml_effect_type_e type);

    int32_t getDescriptor(effect_descriptor_t *desc);

    int32_t createEffect(const effect_uuid_t *uuid,
                        int32_t sessionId,
                        int32_t ioId,
                        int32_t deviceId);

    int32_t enable(bool enable);

    int32_t releaseEffect();

    int32_t command(uint32_t cmdCode,
                    uint32_t cmdSize,
                    void *pCmdData,
                    uint32_t *replySize,
                    void *pReplyData);

    int process(audio_buffer_t *inBuffer, audio_buffer_t *outBuffer);

    bool isInitialized() const { return mInitialized; }

    uint32_t getState() const { return mState; }

    int32_t getSessionId() const { return mSessionId; }

    int32_t getIoId() const { return mIoId; }

    effect_handle_t getHandle() const { return mHandle; }

private:
    int32_t loadLibrary(const char *name);
    void unloadLibrary();
    bool checkLibrary() const;

    void *mLibHandle;
    audio_effect_library_t *mLibInterface;
    effect_handle_t mHandle;
    std::string mLibName;
    bool mInitialized;
    int32_t mState;
    int32_t mSessionId;
    int32_t mIoId;
    int32_t mDeviceId;

    effect_config_t mConfig;
    mutable pthread_mutex_t mLock;
};

#endif // AML_AML_LEGACYEFFECT_FACTORY_H_