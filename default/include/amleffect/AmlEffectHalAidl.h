/*
 * Copyright (C) 2023 The Android Open Source Project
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

#pragma once

#include <memory>

#include <aidl/android/hardware/audio/effect/IEffect.h>
#include <aidl/android/hardware/audio/effect/IFactory.h>
#include <fmq/AidlMessageQueue.h>
#include <system/audio_effect.h>
#include <system/audio_effects/aidl_effects_utils.h>
#include <aidl/android/hardware/audio/effect/BpEffect.h>
#include <fmq/AidlMessageQueue.h>
#include <fmq/EventFlag.h>
#include <system/audio_effect.h>
#include <system/audio_effects/audio_effects_utils.h>
#include <media/audiohal/EffectBufferHalInterface.h>

#include "amleffect/AmlEffectConversionHelperAidl.h"

namespace aidl::android::hardware::audio::effect {

class AmlEffectHalAidl : public  ::android::RefBase {
public:
    enum aml_effect_type_e {
        AML_EFFECT_UNKNOWN = -1,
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

    // Can not be constructed directly by clients.
    AmlEffectHalAidl(const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& effect,
                    int32_t sessionId,
                    int32_t ioId,
                    const ::aidl::android::hardware::audio::effect::Descriptor& desc,
                    bool isProxyEffect);

    // The destructor automatically releases the effect.
    virtual ~AmlEffectHalAidl();

    using AmlEffectConversion = ::android::effect::AmlEffectConversionHelperAidl;

    using StatusMQ = ::android::AidlMessageQueue<
            ::aidl::android::hardware::audio::effect::IEffect::Status,
            ::aidl::android::hardware::common::fmq::SynchronizedReadWrite>;
    using DataMQ = ::android::AidlMessageQueue<
            float, ::aidl::android::hardware::common::fmq::SynchronizedReadWrite>;

    ::android::status_t initAndSyncFwConfigs();

    // Effect process function.
    ::android::status_t process();

    //process for external buffer
    ::android::status_t processForData(void *data, size_t bytes, int channels);

    // Send a command and receive a response to/from effect engine.
    ::android::status_t command(uint32_t cmdCode, uint32_t cmdSize, void* pCmdData, uint32_t* replySize, void* pReplyData);

    // Returns the effect descriptor.
    ::android::status_t getDescriptor(effect_descriptor_t *pDescriptor);

    // Free resources on the remote side.
    ::android::status_t close();

    ::android::status_t dump(int fd);

    const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect> getIEffect() const {
        return mEffect;
    }

    // for TIME_CHECK
    const std::string getClassName() const { return "AmlEffectHalAidl"; }

    const std::string getEffectName() const { return mEffectName;};

    // Set the input buffer.
    ::android::status_t setInBuffer(const ::android::sp<::android::EffectBufferHalInterface>& buffer);

    // Set the output buffer.
    ::android::status_t setOutBuffer(const ::android::sp<::android::EffectBufferHalInterface>& buffer);

    ::android::status_t allocateBuffer(size_t size, ::android::sp<::android::EffectBufferHalInterface>* buffer);
    ::android::status_t mirrorBuffer(void* external,
                                    size_t size,
                                    ::android::sp<::android::EffectBufferHalInterface>* buffer);
    int getType() { return mEffectType;}
    int getInsertSeq() { return mInsertSeq; };

private:
    const std::shared_ptr<::aidl::android::hardware::audio::effect::IFactory> mFactory;
    const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect> mEffect;
    const int32_t mSessionId;
    const int32_t mIoId;
    const bool mIsProxyEffect;
    // Audio effect HAL v2+ changes flag to kEventFlagDataMqNotEmpty to avoid conflict from using
    // kEventFlagNotEmpty
    const uint32_t mEventFlagDataMqNotEmpty;
    bool mIsHapticGenerator = false;
    std::string mEffectName;
    int mEffectType;
    int mInsertSeq;
    int mInputChannel;
    int mOutputChannel;

    ::android::sp<::android::EffectBufferHalInterface> mInBuffer, mOutBuffer;

    // data and status FMQ, Currently we not directly get it by low level API
    std::shared_ptr<StatusMQ> mStatusQ = nullptr;
    std::shared_ptr<DataMQ> mInputQ = nullptr, mOutputQ = nullptr;
    //we use mConversion to get mStatusQ or DataMQ
    std::unique_ptr<AmlEffectConversion> mConversion;

    ::android::status_t createAidlConversion(
                            std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect> effect,
                            int32_t sessionId,
                            int32_t ioId,
                            const ::aidl::android::hardware::audio::effect::Descriptor& desc);

    size_t writeToHalInputFmqAndSignal(const std::shared_ptr<::android::hardware::EventFlag>& efGroup) const;
    ::android::status_t  waitHalStatusFmq(size_t samplesWritten) const;
    ::android::status_t readFromHalOutputFmq(size_t samplesWritten) const;
    int nameToType(const std::string &name);
};

} // namespace effect

