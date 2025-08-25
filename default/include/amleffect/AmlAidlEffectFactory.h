

#pragma once

#include <memory>

#include <aidl/android/hardware/audio/effect/IEffect.h>
#include <aidl/android/hardware/audio/effect/IFactory.h>
#include <fmq/AidlMessageQueue.h>
#include <system/audio_effect.h>
#include <system/audio_effects/aidl_effects_utils.h>
#include "EffectConversionHelperAidl.h"
#include <aidl/android/hardware/audio/effect/BpEffect.h>
#include <fmq/AidlMessageQueue.h>
#include <fmq/EventFlag.h>
#include <system/audio_effect.h>
#include <system/audio_effects/audio_effects_utils.h>
#include <media/audiohal/EffectBufferHalInterface.h>

#include "AmlEffectHalAidl.h"

using ::android::sp;

namespace aidl::android::hardware::audio::effect {

class AmlAidlEffectFactory {
public:
    static AmlAidlEffectFactory& getInstance() {
        static AmlAidlEffectFactory instance;
        return instance;
    }

    ::android::status_t createEffectHalClient(
            const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& effect,
            int32_t sessionId,
            int32_t ioId,
            bool isProxyEffect,
            sp<AmlEffectHalAidl> *client);

    ::android::status_t releaseEffectHalClient(const sp<AmlEffectHalAidl> &client);

    ::android::status_t getEffectName(
                        const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& effect,
                        const char* name);

    using AmlEffectKey = ::ndk::SpAIBinder;
    ::android::status_t adjustEffectInsertSeq(
            std::map<AmlEffectKey, ::android::sp<effect::AmlEffectHalAidl>>& map,
            std::vector<::android::sp<effect::AmlEffectHalAidl>>& effects);
    void dumpEffects(std::vector<::android::sp<effect::AmlEffectHalAidl>>& effects);

private:
    AmlAidlEffectFactory() = default;
    ~AmlAidlEffectFactory() = default;
    AmlAidlEffectFactory(const AmlAidlEffectFactory&) = delete;
    AmlAidlEffectFactory& operator=(const AmlAidlEffectFactory&) = delete;
    std::vector<sp<AmlEffectHalAidl>> mEffectClients;
};

} // namespace effect