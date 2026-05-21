/*
 * Copyright (C) 2022 The Android Open Source Project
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

#include <cstddef>
#include <cstdint>
#include <cstring>
#define LOG_TAG "AmlEffectHalAidl"
//#define LOG_NDEBUG 0
//#define AML_DEBUG 0

#include <memory>

#include <audio_utils/primitives.h>
#include <error/expected_utils.h>
#include <system/audio.h>
#include <system/audio_effects/effect_uuid.h>
#include <utils/Log.h>
#include <aidl/android/hardware/audio/effect/IEffect.h>
#include <utils/Errors.h>

#include "amleffect/AmlEffectHalAidl.h"
#include "amleffect/AmlAidlEffectConversion.h"
#include "amleffect/AmlAidlEffectBuffer.h"
#include "amleffect/AmlEffectUtils.h"

#define MAX_WAIT_TIMES 200
#define MAX_WAIT_PERIOD_NS 3000000 // 3ms

using ::aidl::android::hardware::audio::effect::CommandId;
using ::aidl::android::hardware::audio::effect::Descriptor;
using ::aidl::android::hardware::audio::effect::IEffect;
using ::aidl::android::hardware::audio::effect::IFactory;
using ::aidl::android::hardware::audio::effect::kEventFlagDataMqNotEmpty;
using ::aidl::android::hardware::audio::effect::kEventFlagDataMqUpdate;
using ::aidl::android::hardware::audio::effect::kEventFlagNotEmpty;
using ::aidl::android::hardware::audio::effect::kReopenSupportedVersion;
using ::aidl::android::hardware::audio::effect::State;
using ::android::status_t;
using ::android::sp;
using ::android::EffectBufferHalInterface;
using ::ndk::ScopedAStatus;

namespace aidl::android::hardware::audio::effect {

struct AmlEffectSeqDes {
    public:
        int type;
        int seq;
        const char *name;
};

static struct AmlEffectSeqDes gAmlEffectSeqList[] = {
    {
        .type = AmlEffectHalAidl::AML_EFFECT_VIRTUALX,
        .seq = 0, /* insert on the head of Effect chain */
        .name = "Virtualx",
    },
    {
        .type = AmlEffectHalAidl::AML_EFFECT_HPEQ,
        .seq = 3,
        .name = "Hpeq",
    },
    {
        .type = AmlEffectHalAidl::AML_EFFECT_BALANCE,
        .seq = 6,
        .name = "Balance",
    },
    {
        .type = AmlEffectHalAidl::AML_EFFECT_TREBLE_BASS,
        .seq = 4,
        .name = "TrebleBass",
    },
    {
        .type = AmlEffectHalAidl::AML_EFFECT_DPE,
        .seq = 2,
        .name = "DPE",
    },
    {
        .type = AmlEffectHalAidl::AML_EFFECT_DAP,
        .seq = 1,
        .name = "MS12V2 DAP",
    },
    {
        .type = AmlEffectHalAidl::AML_EFFECT_VIRTUAL_SURROUND,
        .seq = 5,
        .name = "Virtualsurround",
    },
    {
        .type = AmlEffectHalAidl::AML_EFFECT_DBX,
        .seq = 7,
        .name = "DBX",
    },
};


AmlEffectHalAidl::AmlEffectHalAidl(const std::shared_ptr<IEffect>& effect,
                                int32_t sessionId,
                                int32_t ioId,
                                const Descriptor& desc,
                                bool isProxyEffect)
        : mEffect(effect),
        mSessionId(sessionId),
        mIoId(ioId),
        mIsProxyEffect(isProxyEffect),
        mEventFlagDataMqNotEmpty(kEventFlagDataMqNotEmpty),
        mInsertSeq(INT_MAX)
{
    assert(mEffect != nullptr);
    createAidlConversion(effect, sessionId, ioId, desc);
    mEffectType = nameToType(mEffectName);
    mInputChannel = 2;
    mOutputChannel = 2;
    ALOGD("%s() mEffectName:%s type:%d", __func__, mEffectName.c_str(), mEffectType);
}

AmlEffectHalAidl::~AmlEffectHalAidl() {
    ALOGD("%s()", __func__);
}

::android::status_t AmlEffectHalAidl::initAndSyncFwConfigs()
{
    status_t cmdStatus = 0;
    status_t status = 0;
    uint32_t size =0;

    effect_config_t  mUsingConfig;
    effect_config_t  mConfig;
    size = sizeof(effect_config_t);
    status = this->command(EFFECT_CMD_GET_CONFIG,
                                    0,
                                    nullptr,
                                    &size,
                                    &mUsingConfig);
    if (status == 0) {
        mConfig = mUsingConfig;
    } else {
        mConfig = EffectConfigDefault;
        ALOGW("%s() GET_CONFIG fail! using default config!", __func__);
    }

    int max_input_channels = 2;
    if (mEffectType == AmlEffectHalAidl::AML_EFFECT_VIRTUALX) {
        max_input_channels = 8;
    }

    //allocate and assign input / output buffer
    const int PROCESSING_FRAME_COUNT = std::max(mConfig.inputCfg.buffer.frameCount, mConfig.outputCfg.buffer.frameCount);
    const int numSamples = PROCESSING_FRAME_COUNT * max_input_channels /* channels */;
    ::android::sp<EffectBufferHalInterface> halInBuffer, halOutBuffer;
    status = this->allocateBuffer(numSamples * sizeof(float), &halInBuffer);
    if (status != 0) {
        ALOGD("%s() allocateBuffer() numSamples:%d Fail, return!", __func__, numSamples);
        return ::android::NO_MEMORY;
    }
    halOutBuffer = halInBuffer;
    halInBuffer->setFrameCount(PROCESSING_FRAME_COUNT);
    halOutBuffer->setFrameCount(PROCESSING_FRAME_COUNT);
    this->setInBuffer(halInBuffer);
    this->setOutBuffer(halOutBuffer);

    size = sizeof(status_t);
    status = this->command(EFFECT_CMD_INIT,
                                        0,
                                        NULL,
                                        &size,
                                        &cmdStatus);
    if (status == 0) {
        status = cmdStatus;
    }

    size = sizeof(int);
    status = this->command(EFFECT_CMD_SET_CONFIG,
                                            sizeof(mConfig),
                                            &mConfig,
                                            &size,
                                            &cmdStatus);
    if (status == ::android::NO_ERROR) {
        status = cmdStatus;
    }

    dumpEffectConfig(&mConfig, "AmlEffectHalAidl::mConfig");
    return status;
}

status_t AmlEffectHalAidl::createAidlConversion(std::shared_ptr<IEffect> effect,
                                                int32_t sessionId,
                                                int32_t ioId,
                                                const Descriptor& desc)
{
    const auto& typeUuid = desc.common.id.type;
    // For unknown UUID, use vendor extension implementation
    mConversion = std::make_unique<::android::effect::AmlAidlConversionVendorExtension>(effect, sessionId, ioId, desc, mIsProxyEffect);
    mEffectName = mConversion->getDescriptor().common.name;
    ALOGI("%s: for %s", __func__, typeUuid.toString().c_str());
    return 0;
}


::android::status_t AmlEffectHalAidl::processForData(void *data, size_t bytes, int channels)
{
    bool isChannelChanged = false;
    if (mInputChannel != channels) {
        mInputChannel = channels;
        isChannelChanged = true;
    }
    const size_t channelConvertRatio = mInputChannel / mOutputChannel;
    const size_t maxSendSamples = mInBuffer->audioBuffer()->frameCount;
    const size_t maxSendBytes = maxSendSamples * 2 * sizeof(int32_t);
    size_t leftBytes = bytes;
    size_t consumedBytes = 0;
    size_t consumedFrames = 0;
    size_t outBytes = 0;
    uint8_t *sourceData = static_cast<uint8_t*>(data);
    uint8_t *destData = static_cast<uint8_t*>(data);
    if (isChannelChanged) ALOGI("+%s() inBytes:%zu channelConvertRatio:%zu",__func__, bytes, channelConvertRatio);
    do {
        consumedBytes = std::min(maxSendBytes, leftBytes);
        consumedFrames = consumedBytes / (2 * sizeof(int32_t));
        mInBuffer->setExternalData(sourceData);
        mInBuffer->setFrameCount(consumedFrames);
        mInBuffer->update(consumedBytes);

        process();

        size_t producedBytes = consumedBytes / channelConvertRatio;
        memcpy(destData, mInBuffer->audioBuffer()->raw, producedBytes);

        leftBytes -= consumedBytes;
        sourceData += consumedBytes;
        destData += producedBytes;
        outBytes += producedBytes;
    } while ( leftBytes > 0 );
    if (isChannelChanged) ALOGI("-%s() leftBytes:%zu channelConvertRatio:%zu",__func__, bytes, channelConvertRatio);
    return 0;
}

// write to input FMQ here, wait for statusMQ STATUS_OK, and read from output FMQ
status_t AmlEffectHalAidl::process() {
    State state = State::INIT;
    status_t ret = 0;

    if (!mEffect->getState(&state).isOk() || (state != State::PROCESSING && state != State::DRAINING)) {
        ALOGI("%s skipping process because it's %s", mEffectName.c_str(),
              mConversion->isBypassing() ? "bypassing" : aidl::android::hardware::audio::effect::toString(state).c_str());
        return -ENODATA;
    }

    const std::shared_ptr<::android::hardware::EventFlag> efGroup = mConversion->getEventFlagGroup();
    if (!efGroup) {
        ALOGE("%s invalid efGroup", mEffectName.c_str());
        return ::android::INVALID_OPERATION;
    }

    // reopen if halVersion >= kReopenSupportedVersion and receive kEventFlagDataMqUpdate
    //RETURN_STATUS_IF_ERROR(maybeReopen(efGroup));
    const size_t samplesWritten = writeToHalInputFmqAndSignal(efGroup);
    if (0 == samplesWritten) {
        return ::android::INVALID_OPERATION;
    }

    ret = waitHalStatusFmq(samplesWritten);
    if (ret != 0) {
        ALOGE("%s() waitHalStatusFmq() fail!, ret:%d", __func__, ret);
        return ret;
    }

    ret = readFromHalOutputFmq(samplesWritten);
    if (ret != 0) {
        ALOGE("%s() readFromHalOutputFmq() fail! ret:%d", __func__, ret);
        return ret;
    }

    return ::android::OK;
}

size_t AmlEffectHalAidl::writeToHalInputFmqAndSignal(const std::shared_ptr<::android::hardware::EventFlag>& efGroup) const {
    const auto inputQ = mConversion->getInputMQ();
    if (!inputQ || !inputQ->isValid()) {
        ALOGE("%s invalid input FMQ", mEffectName.c_str());
        return 0;
    }

    const size_t fmqSpaceSamples = inputQ->availableToWrite();
    const size_t samplesInBuffer = mInBuffer->audioBuffer()->frameCount * 2;
    const size_t samplesToWrite = std::min(fmqSpaceSamples, samplesInBuffer);
    if (samplesToWrite == 0) {
        ALOGV("%s -- not able to write, samplesInBuffer %zu, fmqSpaceSamples %zu mInBuffer.FrameCount %zu channels %zu", mEffectName.c_str(),
            samplesInBuffer, fmqSpaceSamples, mInBuffer->audioBuffer()->frameCount, mConversion->getInputChannelCount());
        return 0;
    }

    const float* const inputRawBuffer = static_cast<const float*>(mInBuffer->audioBuffer()->f32);
    if (!inputQ->write(inputRawBuffer, samplesToWrite)) {
        ALOGE("%s failed to write %zu samples to inputQ [avail %zu]", mEffectName.c_str(),
            samplesToWrite, inputQ->availableToWrite());
        return 0;
    }

    efGroup->wake(mEventFlagDataMqNotEmpty);
    return samplesToWrite;
}


status_t AmlEffectHalAidl::waitHalStatusFmq(size_t samplesWritten) const {
    const auto statusQ = mConversion->getStatusMQ();
    if (const bool statusValid = statusQ && statusQ->isValid(); !statusValid) {
        ALOGE("%s statusFMQ %s", mEffectName.c_str(), statusValid ? "valid" : "invalid");
        return ::android::INVALID_OPERATION;
    }

    IEffect::Status retStatus{};
    int32_t currWaitTimes = 0;
    bool readRet = false;
    for (currWaitTimes = 0; currWaitTimes < MAX_WAIT_TIMES; currWaitTimes++) {
        readRet = statusQ->readBlocking(&retStatus, 1, MAX_WAIT_PERIOD_NS);
        if (!readRet) {
            State state = State::INIT;
            status_t ret = 0;
            ScopedAStatus status = mEffect->getState(&state);
            if (!status.isOk() || (state != State::PROCESSING && state != State::DRAINING)) {
                ALOGE("%s waitHalStatusFmq() statusQ read times:%d, invalid state:%d", mEffectName.c_str(), currWaitTimes,
                      state);
                break;
            }
        } else {
            // ALOGI("%s waitHalStatusFmq() success, read times:%d", mEffectName.c_str(), i);
            break;
        }
    }
    if (!readRet) {
        if (currWaitTimes == MAX_WAIT_TIMES) {
            ALOGE("%s waitHalStatusFmq() statusQ read times:%d exceeded", mEffectName.c_str(), currWaitTimes);
        }
        return ::android::INVALID_OPERATION;
    }
    if (retStatus.status != 0 || (size_t)retStatus.fmqConsumed != samplesWritten ||
        retStatus.fmqProduced == 0) {
        ALOGE("%s read status failed: %s, FMQ consumed %d (of %zu) produced %d",
              mEffectName.c_str(), retStatus.toString().c_str(), retStatus.fmqConsumed,
              samplesWritten, retStatus.fmqProduced);
        return -1;
    }

    return 0;
}

status_t AmlEffectHalAidl::readFromHalOutputFmq(size_t samplesWritten) const {
    const auto outputQ = mConversion->getOutputMQ();
    if (const bool outputValid = outputQ && outputQ->isValid(); !outputValid) {
        ALOGE("%s outputFMQ %s", mEffectName.c_str(), outputValid ? "valid" : "invalid");
        return -1;
    }

    const size_t fmqProducedSamples = outputQ->availableToRead();
    const size_t bufferSpaceSamples = mOutBuffer->audioBuffer()->frameCount * mOutputChannel;
    const size_t samplesToRead = std::min(fmqProducedSamples, bufferSpaceSamples);
    if (samplesToRead == 0) {
        ALOGE("%s unable to read, bufferSpace %zu, fmqProduced %zu samplesWritten %zu",
              mEffectName.c_str(), bufferSpaceSamples, fmqProducedSamples, samplesWritten);
        return -1;
    }

    float* const outputRawBuffer =  static_cast<float*>(mOutBuffer->audioBuffer()->f32);
    float* fmqOutputBuffer = outputRawBuffer;
    std::vector<float> tempBuffer;
    // keep original data in the output buffer for accumulate mode or HapticGenerator effect
    if (mConversion->mOutputAccessMode == EFFECT_BUFFER_ACCESS_ACCUMULATE || mIsHapticGenerator) {
        tempBuffer.resize(samplesToRead, 0);
        fmqOutputBuffer = tempBuffer.data();
    }
    // always read floating point data for AIDL
    if (!outputQ->read(fmqOutputBuffer, samplesToRead)) {
        ALOGE("%s failed to read %zu from outputQ to audioBuffer %p", mEffectName.c_str(),
              samplesToRead, fmqOutputBuffer);
        return -1;
    }

    return 0;
}

status_t AmlEffectHalAidl::command(uint32_t cmdCode, uint32_t cmdSize, void* pCmdData,
    uint32_t* replySize, void* pReplyData) {
    if (!mConversion) {
        ALOGE("%s can not handle command %d when conversion not exist", __func__, cmdCode);
        return ::android::INVALID_OPERATION;
    }

    return mConversion->handleCommand(cmdCode, cmdSize, pCmdData, replySize, pReplyData);
}

status_t AmlEffectHalAidl::allocateBuffer(size_t size, ::android::sp<EffectBufferHalInterface>* buffer) {
    return AmlAidlEffectBuffer::allocate(size, buffer);
}

status_t AmlEffectHalAidl::mirrorBuffer(void* external, size_t size, sp<EffectBufferHalInterface>* buffer) {
    return AmlAidlEffectBuffer::mirror(external, size, buffer);
}


status_t AmlEffectHalAidl::setInBuffer(const ::android::sp<::android::EffectBufferHalInterface>& buffer)
{
    mInBuffer = buffer;
    return ::android::OK;
}

status_t AmlEffectHalAidl::setOutBuffer(const ::android::sp<::android::EffectBufferHalInterface>& buffer)
{
    mOutBuffer = buffer;
    return ::android::OK;
}

int AmlEffectHalAidl::nameToType(const std::string &name) {
    bool matched = false;
    for (int i = 0; i <= AmlEffectHalAidl::AML_EFFECT_NUM_MAX; i++) {
        if (name.find(gAmlEffectSeqList[i].name) != std::string::npos) {
            matched = true;
            mInsertSeq = gAmlEffectSeqList[i].seq;
            return gAmlEffectSeqList[i].type;
        }
    }

    if (!matched) {
        ALOGW("%s() Not find matched amlogic effect for name:%s", __func__, name.c_str());
    }
    return AmlEffectHalAidl::AML_EFFECT_UNKNOWN;
}

} // namespace effect

