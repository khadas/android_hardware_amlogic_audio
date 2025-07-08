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
#define LOG_TAG "AHAL_Ms12V2DapSw_Effect"

#include <aidl/android/hardware/audio/effect/VendorExtension.h>
#include <android-base/logging.h>
#include <android-base/no_destructor.h>
#include <error/expected_utils.h>
#include <fmq/AidlMessageQueue.h>
#include <media/AidlConversionUtil.h>
#include <system/audio_effect.h>
#include <system/audio_effects/audio_effects_utils.h>
#include <system/audio_effects/effect_uuid.h>
#include <utils/Errors.h>

#include <algorithm>
#include <cstddef>
using ::android::ConversionResult;
#include <aidl/android/hardware/audio/core/IModule.h>
#include <media/AidlConversionEffect.h>
#include <utils/Log.h>

#include <vector>

#include "AudioUuidConvert.h"
#include "aidl/android/hardware/audio/core/VendorParameter.h"
#include "ms12v2_dap_wrapper_aidl.h"

using aidl::android::hardware::audio::core::IModule;
using aidl::android::hardware::audio::core::VendorParameter;
using aidl::android::hardware::audio::effect::Descriptor;
using aidl::android::hardware::audio::effect::getEffectImplUuid;
using aidl::android::hardware::audio::effect::getEffectTypeUuid;
using aidl::android::hardware::audio::effect::IEffect;
using aidl::android::hardware::audio::effect::Ms12V2DapSw;
using aidl::android::hardware::audio::effect::State;
using aidl::android::media::audio::common::AudioUuid;
using ::android::status_t;

// std::shared_ptr<IModule> module;
// AudioHalBinderServiceUtil binderUtil;

constexpr char kEffectTypeUuidDap[] = "34033483-c5e9-4ff6-8b6b-0002a5d5c51b";
constexpr char kEffectImplUuidDap[] = "86cafba6-3ff3-485d-b8df-0de96b34b272";

extern "C" binder_exception_t createEffect(const AudioUuid *in_impl_uuid, std::shared_ptr<IEffect> *instanceSpp) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuid(kEffectImplUuidDap)) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    if (instanceSpp) {
        *instanceSpp = ndk::SharedRefBase::make<Ms12V2DapSw>();
        LOG(DEBUG) << __func__ << " instance " << instanceSpp->get() << " created";
        return EX_NONE;
    } else {
        LOG(ERROR) << __func__ << " invalid input parameter!";
        return EX_ILLEGAL_ARGUMENT;
    }
}

extern "C" binder_exception_t queryEffect(const AudioUuid *in_impl_uuid, Descriptor *_aidl_return) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuid(kEffectImplUuidDap)) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    *_aidl_return = Ms12V2DapSw::kDescriptor;
    return EX_NONE;
}

namespace aidl::android::hardware::audio::effect {
const std::string Ms12V2DapSw::kEffectName = "MS12V2 DAP";
const Descriptor Ms12V2DapSw::kDescriptor = {.common = {.id = {.type = getEffectTypeUuid(kEffectTypeUuidDap),
                                                               .uuid = getEffectImplUuid(kEffectImplUuidDap),
                                                               .proxy = std::nullopt},

                                                        .flags = {.type = Flags::Type::POST_PROC,
                                                                  .insert = Flags::Insert::ANY,
                                                                  .volume = Flags::Volume::CTRL,
                                                                  .bypass = true,
                                                                  .offloadIndication = true,
                                                                },

                                                        //.flags =    {.type = Flags::Type::INSERT, .insert =
                                                        // Flags::Insert::FIRST},
                                                        .name = kEffectName,
                                                        .implementor = "MS12 Labs"}};

ndk::ScopedAStatus Ms12V2DapSw::getDescriptor(Descriptor *_aidl_return) {
    LOG(DEBUG) << __func__ << kDescriptor.toString();
    *_aidl_return = kDescriptor;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Ms12V2DapSw::setParameterSpecific(const Parameter::Specific &specific) {
    ALOGD("+%s() Tag:%d", __func__, (int)specific.getTag());
    Parameter aidlParam;
    aidlParam.set<Parameter::specific>(specific);
    int32_t ret = mEffectPram->setParametersToLegacyEffect(aidlParam);
    ALOGD("-%s() ret:%d", __func__, ret);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Ms12V2DapSw::getParameterSpecific(const Parameter::Id &id, Parameter::Specific *specific) {
    ALOGV("+%s()", __func__);
    auto tag = id.getTag();
    if (tag != Parameter::Id::vendorEffectTag) {
        ALOGD("%s() Parameter::Id not contain vendorEffectTag");
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "Unsupport");
    }

    int32_t ret = 0;
    Parameter inAidlParam = mEffectPram->createParameterFromId(id);
    Parameter outAidlParam;
    ret = mEffectPram->getParametersFromLegacyEffect(inAidlParam, outAidlParam);
    if (ret != 0) {
        ALOGD("%s() Unsupport Parameter: %s", __func__, inAidlParam.toString().c_str());
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "Unsupport");
    }

    *specific = outAidlParam.get<Parameter::Tag::specific>();

    ALOGV("-%s()", __func__);
    return ndk::ScopedAStatus::ok();
}

std::shared_ptr<EffectContext> Ms12V2DapSw::createContext(const Parameter::Common &common) {
    if (mContext) {
        LOG(DEBUG) << __func__ << " context already exist";
    } else {
        mContext = std::make_shared<Ms12V2DapContext>(1 /* statusFmqDepth */, common);
    }

    int ret = 0;
    mLcEffectIns = std::make_shared<AmlLegacyEffect>();
    ret = mLcEffectIns->init(AmlLegacyEffect::AML_EFFECT_DAP);
    if (ret == 0) {
        effect_uuid_t lcUuid;
        AmlLegacyEffect::stringToUuid(kEffectImplUuidDap, &lcUuid);
        ret = mLcEffectIns->createEffect(&lcUuid, 0, 0, 0);
        if (ret == 0) {
            mLcEffectIns->enable(true);
        } else {
            LOG(ERROR) << __func__ << ", Create Legacy Effect fail!";
        }
    } else {
        LOG(DEBUG) << __func__ << ", Load Legacy Effect fail!";
    }

    mEffectPram = std::make_shared<AmlEffectParamConverter>(mLcEffectIns);

    LOG(DEBUG) << __func__ << " create Legacy Dap Effect status: " << ret;

    return mContext;
}

RetCode Ms12V2DapSw::releaseContext() {
    if (mContext) {
        mContext.reset();
    }
    if (mLcEffectIns != nullptr) {
        mLcEffectIns->enable(false);
        mLcEffectIns->releaseEffect();
    }
    return RetCode::SUCCESS;
}

// Processing method running in EffectWorker thread.
IEffect::Status Ms12V2DapSw::effectProcessImpl(float *in, float *out, int samples) {
    size_t frameCount = samples / 2/* 2 channels*/;
    audio_buffer_t inBuffer;
    audio_buffer_t outBuffer;
    inBuffer.frameCount = frameCount;
    outBuffer.frameCount = frameCount;
    inBuffer.raw = (void*) in;
    outBuffer.raw = (void*) out;

    mLcEffectIns->process(&inBuffer, &outBuffer);

    return {STATUS_OK, samples, samples};
}

};  // namespace aidl::android::hardware::audio::effect
