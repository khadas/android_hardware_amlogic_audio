#define LOG_TAG "AmlAidlEffectFactory"
//#define LOG_NDEBUG 0

#include <memory>
#include <audio_utils/primitives.h>
#include <error/expected_utils.h>
#include <system/audio.h>
#include <system/audio_effects/effect_uuid.h>
#include <utils/Log.h>
#include <aidl/android/hardware/audio/effect/IEffect.h>
#include <utils/Errors.h>
//#include <aidl/android/media/audio/common/Status.h>
#include <media/AidlConversionUtil.h>
#include <media/AidlConversionEffect.h>

#include "amleffect/AmlAidlEffectFactory.h"

using ::android::sp;
using ::android::status_t;
using aidl::android::aidl_utils::statusTFromBinderStatus;

namespace aidl::android::hardware::audio::effect {

::android::status_t AmlAidlEffectFactory::createEffectHalClient(
                    const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& effect,
                    int32_t sessionId,
                    int32_t ioId,
                    bool isProxyEffect,
                    sp<AmlEffectHalAidl> *client)
{
    status_t ret  = 0;
    ::aidl::android::hardware::audio::effect::Descriptor aidlDesc;
    ret = statusTFromBinderStatus(effect->getDescriptor(&aidlDesc));
    if (ret != ::android::OK) {
        ALOGW("%s() Warning! IEffect::getDescriptor() fail, return!");
        return -1;
    }

    effect_descriptor_t uDescriptor = VALUE_OR_RETURN_STATUS(::aidl::android::aidl2legacy_Descriptor_effect_descriptor(aidlDesc));
    sp<AmlEffectHalAidl> temp = new AmlEffectHalAidl(effect, sessionId, ioId, aidlDesc, false);
    *client = temp;
    ALOGD("%s() OK, effect=%s", __func__, uDescriptor.name);
    return 0;
}

::android::status_t AmlAidlEffectFactory::releaseEffectHalClient(const sp<AmlEffectHalAidl> &client) {
    return 0;
}

::android::status_t AmlAidlEffectFactory::getEffectName(
                const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& effect,
                const char* name)
{
    if (effect == nullptr) {
        ALOGE("%s: Effect pointer is null", __func__);
        return ::android::BAD_VALUE;
    }

    if (name == nullptr) {
        ALOGE("%s: Name pointer is null", __func__);
        return ::android::BAD_VALUE;
    }

    ::aidl::android::hardware::audio::effect::Descriptor aidlDesc;
    ::android::status_t ret = aidl_utils::statusTFromBinderStatus(
        effect->getDescriptor(&aidlDesc));
    if (ret != ::android::OK) {
        ALOGE("%s: Failed to get descriptor, ret=%d effect=%p",
              __func__, ret, effect.get());
        return ret;
    }

    auto statusOrDesc = ::aidl::android::aidl2legacy_Descriptor_effect_descriptor(aidlDesc);
    if (!statusOrDesc.ok()) {
        ALOGE("%s: Failed to convert descriptor", __func__);
        return ::android::BAD_VALUE;
    }

    const effect_descriptor_t& desc = statusOrDesc.value();
    if (strlcpy(const_cast<char*>(name), desc.name, EFFECT_STRING_LEN_MAX) >= EFFECT_STRING_LEN_MAX) {
        ALOGW("%s: Effect name truncated", __func__);
    }

    return ::android::OK;
}

::android::status_t AmlAidlEffectFactory::adjustEffectInsertSeq(
    std::map<AmlEffectKey, ::android::sp<effect::AmlEffectHalAidl>>& map,
    std::vector<::android::sp<effect::AmlEffectHalAidl>>& outSorted) {
    outSorted.clear();
    if (map.empty()) {
        ALOGD("%s() map is empty, return!", __func__);
        return ::android::OK;
    }

    std::vector<std::tuple<AmlEffectKey, ::android::sp<effect::AmlEffectHalAidl>, int>> sortVec;
    sortVec.reserve(map.size());

    for (const auto& kv : map) {
        // for aml effect, no need add to aidl effect process
        if (kv.second->getType() >= AmlEffectHalAidl::AML_EFFECT_NUM_MIN &&
            kv.second->getType() <= AmlEffectHalAidl::AML_EFFECT_NUM_MAX) {
            continue;
        }
        int seq = kv.second->getInsertSeq();
        sortVec.emplace_back(kv.first, kv.second, seq);
    }

    std::sort(sortVec.begin(), sortVec.end(),
        [](const auto& a, const auto& b) {
            return std::get<2>(a) < std::get<2>(b);
        });

    outSorted.reserve(sortVec.size());
    for (const auto& tup : sortVec) {
        outSorted.emplace_back(std::get<1>(tup));
    }

    return ::android::OK;
}

void AmlAidlEffectFactory::dumpEffects(std::vector<::android::sp<effect::AmlEffectHalAidl>>& effects) {
    std::string nameList;
    for (const auto& effect : effects) {
        std::string name = effect->getEffectName();
        nameList += name + ", ";
    }
    if (!nameList.empty()) {
        nameList.pop_back();
        nameList.pop_back();
    }
    ALOGD("dumpEffect: %s", nameList.c_str());
}

} // namespace effect