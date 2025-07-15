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

#define LOG_TAG "AmlLegacyEffect"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <log/log.h>
#include "AmlLegacyEffect.h"
#include <utils/Errors.h>

using ::android::status_t;

#ifdef __LP64__
static const char *LIB_PATH_PREFIX = "/vendor/lib64/soundfx";
#else
static const char *LIB_PATH_PREFIX = "/vendor/lib/soundfx";
#endif

const char *AmlLegacyEffect::amlEffectLibNames[AML_EFFECT_NUM_MAX + 1] = {
    "libbalance.so",           // AML_EFFECT_BALANCE (0)
    "libhpeqwrapper.so",       // AML_EFFECT_HPEQ (1)
    "libtreblebasswrapper.so", // AML_EFFECT_TREBLE_BASE (2)
    "libvirtualsurround.so",   // AML_EFFECT_VIRTUAL_SURROUND (3)
    "libdpe.so",               // AML_EFFECT_DPE (4)
    "libms12v2dapwrapper.so",  // AML_EFFECT_DAP (5)
    "libvirtualx.so",          // AML_EFFECT_VIRTUALX (6)
    "libdbx.so",               // AML_EFFECT_DBX (7)
};

const char *AmlLegacyEffect::amlEffectUUids[AML_EFFECT_NUM_MAX + 1] = {
    "6f33b3a0-578e-11e5-892f-0002a5d5c51b",
    "049754aa-c4cf-439f-897e-37dd0c381120",
    "76733af0-2889-11e2-81c1-0800200c9a66",
    "c8459cd3-4400-4859-b76b-e12cc2aa67ce",
    "3f16eef0-7459-11ec-9272-020017000b7b",
    "86cafba6-3ff3-485d-b8df-0de96b34b272",
    "61821587-ce3c-4aac-9122-86d874ea1fb1",
    "07210842-7432-4624-8b97-35ac8782efa3",
};

effect_config_t gDefaultConfig = {
    .inputCfg =
            {
                .buffer = {
                    .frameCount = 960,
                },
                .samplingRate = 48000,
                .channels = AUDIO_CHANNEL_IN_STEREO,
                .bufferProvider = {
                    .getBuffer = nullptr,
                    .releaseBuffer = nullptr,
                    .cookie = nullptr
                },
                .format = AUDIO_FORMAT_PCM_FLOAT,
                .accessMode = EFFECT_BUFFER_ACCESS_READ,
                .mask = EFFECT_CONFIG_ALL,
            },
    .outputCfg =
            {
                .buffer = {
                    .frameCount = 960,
                },
                .samplingRate = 48000,
                .channels = AUDIO_CHANNEL_OUT_STEREO,
                .bufferProvider = {
                    .getBuffer = nullptr,
                    .releaseBuffer = nullptr,
                    .cookie = nullptr
                },
                .format = AUDIO_FORMAT_PCM_FLOAT,
                .accessMode = EFFECT_BUFFER_ACCESS_WRITE,
                .mask = EFFECT_CONFIG_ALL,
            },
};

int AmlLegacyEffect::stringToUuid(const char *str, effect_uuid_t *uuid)
{
    int tmp[10];

    if (sscanf(str, "%08x-%04x-%04x-%04x-%02x%02x%02x%02x%02x%02x",
            tmp, tmp+1, tmp+2, tmp+3, tmp+4, tmp+5, tmp+6, tmp+7, tmp+8, tmp+9) < 10) {
        return -EINVAL;
    }
    uuid->timeLow = (uint32_t)tmp[0];
    uuid->timeMid = (uint16_t)tmp[1];
    uuid->timeHiAndVersion = (uint16_t)tmp[2];
    uuid->clockSeq = (uint16_t)tmp[3];
    uuid->node[0] = (uint8_t)tmp[4];
    uuid->node[1] = (uint8_t)tmp[5];
    uuid->node[2] = (uint8_t)tmp[6];
    uuid->node[3] = (uint8_t)tmp[7];
    uuid->node[4] = (uint8_t)tmp[8];
    uuid->node[5] = (uint8_t)tmp[9];
    return 0;
}

AmlLegacyEffect::AmlLegacyEffect()
    : mLibHandle(nullptr)
    , mLibInterface(nullptr)
    , mHandle(nullptr)
    , mInitialized(false)
    , mState(INVALID)
    , mSessionId(-1)
    , mIoId(-1)
    , mDeviceId(-1) {

    memcpy(&mConfig, &gDefaultConfig, sizeof(effect_config_t));
    pthread_mutex_init(&mLock, nullptr);
}

AmlLegacyEffect::~AmlLegacyEffect() {
    pthread_mutex_lock(&mLock);
    if (mInitialized) {
        releaseEffect();
        unloadLibrary();
    }
    pthread_mutex_unlock(&mLock);
    pthread_mutex_destroy(&mLock);
}

int32_t AmlLegacyEffect::init(aml_effect_type_e type) {
    if (type < AML_EFFECT_NUM_MIN || type > AML_EFFECT_NUM_MAX) {
        ALOGE("%s: Invalid type:%d", __func__, type);
        return -EINVAL;
    }

    char pathName[256] = {0};
    snprintf(pathName, 256, "%s/%s", LIB_PATH_PREFIX, amlEffectLibNames[type]);

    pthread_mutex_lock(&mLock);
    int32_t status = loadLibrary(pathName);
    if (status != 0) {
        ALOGE("%s: failed to load library %s", __func__, pathName);
        pthread_mutex_unlock(&mLock);
        return status;
    } else {
        ALOGI("%s: successfully loaded library %s", __func__, pathName);
    }

    mInitialized = true;
    mLibName = pathName;
    mState = LOADED_OK;
    pthread_mutex_unlock(&mLock);
    return 0;
}

int32_t AmlLegacyEffect::getDescriptor(effect_descriptor_t *desc) {
    if (!checkLibrary()) {
        return -EINVAL;
    }

    pthread_mutex_lock(&mLock);
    int32_t status = (*mHandle)->get_descriptor(mHandle, desc);
    pthread_mutex_unlock(&mLock);
    return status;
}

int32_t AmlLegacyEffect::createEffect(const effect_uuid_t *uuid,
                                     int32_t sessionId,
                                     int32_t ioId,
                                     int32_t deviceId) {

    int32_t ret;
    effect_handle_t itfe;

    if (!checkLibrary()) {
        return -EINVAL;
    }

    ALOGI("EffectCreate() UUID: %08X-%04X-%04X-%04X-%02X%02X%02X%02X%02X%02X\n",
          uuid->timeLow, uuid->timeMid, uuid->timeHiAndVersion,
          uuid->clockSeq, uuid->node[0], uuid->node[1], uuid->node[2],
          uuid->node[3], uuid->node[4], uuid->node[5]);

    pthread_mutex_lock(&mLock);

    ALOGI("EffectCreate() create_effect");
    ret = mLibInterface->create_effect(uuid, sessionId, ioId, &itfe);
    if (ret != 0) {
        ALOGW("EffectCreate() could not create fx, ret:%d", ret);
        goto exit;
    }
    mHandle = itfe;
    mSessionId = sessionId;
    mIoId = ioId;
    mDeviceId = deviceId;
    mState = CREATED;

exit:
    pthread_mutex_unlock(&mLock);
    return ret;
}

int32_t AmlLegacyEffect::enable(bool enable) {
    if (!mHandle) {
        ALOGE("%s() Error! mHandle is NULL, return!", __func__);
        return -EINVAL;
    }

    pthread_mutex_lock(&mLock);

    status_t cmdStatus;
    status_t status;
    uint32_t size = sizeof(status_t);
    if (enable && (mState == CREATED)) {
        status = (*mHandle)->command(mHandle,
                                    EFFECT_CMD_INIT,
                                    0,
                                    NULL,
                                    &size,
                                    &cmdStatus);
        if (status == 0) {
            status = cmdStatus;
        }

        status = (*mHandle)->command(mHandle,
                                    EFFECT_CMD_SET_CONFIG,
                                    sizeof(mConfig),
                                    &mConfig,
                                    &size,
                                    &cmdStatus);
        if (status == 0) {
            status = cmdStatus;
        }
        mState = CONFIGURED;
    }

    status = (*mHandle)->command(mHandle,
                                enable ? EFFECT_CMD_ENABLE : EFFECT_CMD_DISABLE,
                                0,
                                NULL,
                                &size,
                                &cmdStatus);
    if (status == 0) {
        status = cmdStatus;
    }

    if (enable) {
        mState = ENABLED;
    } else {
        mState = DISABLED;
    }

    ALOGD("%s() status:%d cmdStatus:%d", __func__, status, cmdStatus);
    pthread_mutex_unlock(&mLock);
    return status;
}

int32_t AmlLegacyEffect::releaseEffect() {
    if (!mHandle) {
        return -EINVAL;
    }

    int32_t status = mLibInterface->release_effect(mHandle);
    if (status == 0) {
        mHandle = nullptr;
        mState = 0;
        mSessionId = -1;
        mIoId = -1;
        mDeviceId = -1;
    }
    mState = RELEASED;
    return status;
}

int32_t AmlLegacyEffect::command(uint32_t cmdCode,
                                uint32_t cmdSize,
                                void *pCmdData,
                                uint32_t *replySize,
                                void *pReplyData) {
    if (!mHandle) {
        ALOGE("%s() Error! mHandle is NULL, return!", __func__);
        return -EINVAL;
    }

    int ret = 0;
    pthread_mutex_lock(&mLock);
    ret = (*mHandle)->command(mHandle, cmdCode,
                            cmdSize, pCmdData,
                            replySize, pReplyData);
    pthread_mutex_unlock(&mLock);
    return ret;
}

int32_t AmlLegacyEffect::process(audio_buffer_t *inBuffer, audio_buffer_t *outBuffer) {
    if (!mHandle) {
        //ALOGV("%s() not init", __func__);
        return -EINVAL;
    }

    pthread_mutex_lock(&mLock);
    int ret = (*mHandle)->process(mHandle, inBuffer, outBuffer);
    pthread_mutex_unlock(&mLock);
    return ret;
}

int32_t AmlLegacyEffect::loadLibrary(const char *name) {
    audio_effect_library_t *desc;
    void *hdl = dlopen(name, RTLD_NOW);
    if (hdl == NULL) {
        const char* error = dlerror();
        ALOGW("loadLibrary() failed to open %s, error:%s", name, error);
        goto error;
    }

    desc = (audio_effect_library_t *)dlsym(hdl, AUDIO_EFFECT_LIBRARY_INFO_SYM_AS_STR);
    if (desc == NULL) {
        ALOGW("loadLibrary() could not find symbol %s", AUDIO_EFFECT_LIBRARY_INFO_SYM_AS_STR);
        goto error;
    }

    if (AUDIO_EFFECT_LIBRARY_TAG != desc->tag) {
        ALOGW("getLibrary() bad tag %08x in lib info struct", desc->tag);
        goto error;
    }

    if (EFFECT_API_VERSION_MAJOR(desc->version) !=
            EFFECT_API_VERSION_MAJOR(EFFECT_LIBRARY_API_VERSION)) {
        ALOGW("loadLibrary() bad lib version %08x", desc->version);
        goto error;
    }

    mLibInterface = desc;
    mLibHandle = hdl;
    return 0;

error:
    if (hdl != NULL) {
        dlclose(hdl);
    }
    return -EINVAL;
}

void AmlLegacyEffect::unloadLibrary() {
    if (mLibHandle) {
        dlclose(mLibHandle);
        mLibHandle = nullptr;
        mLibInterface = nullptr;
    }
}

bool AmlLegacyEffect::checkLibrary() const {
    if (!mInitialized || !mLibHandle || !mLibInterface) {
        ALOGE("%s: Effect library not initialized", __func__);
        return false;
    }
    return true;
}
