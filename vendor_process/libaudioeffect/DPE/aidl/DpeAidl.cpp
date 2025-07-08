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
#define LOG_TAG "AHAL_DpeSw_Effect"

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

#include "AmlEffectParam.h"
#include "AudioUuidConvert.h"
#include "DpeAidl.h"
#include "aidl/android/hardware/audio/core/VendorParameter.h"
#include "amleffect/AmlEffectUtils.h"

using aidl::android::hardware::audio::core::IModule;
using aidl::android::hardware::audio::core::VendorParameter;
using aidl::android::hardware::audio::effect::Descriptor;
using aidl::android::hardware::audio::effect::DpeSw;
using aidl::android::hardware::audio::effect::getEffectImplUuid;
using aidl::android::hardware::audio::effect::getEffectTypeUuid;
using aidl::android::hardware::audio::effect::IEffect;
using aidl::android::hardware::audio::effect::State;
using aidl::android::media::audio::common::AudioUuid;
using ::android::status_t;

constexpr char kEffectTypeUuidDpe[] = "f70bcbf4-7457-11ec-b4f0-020017000b7b";
constexpr char kEffectImplUuidDpe[] = "3f16eef0-7459-11ec-9272-020017000b7b";

extern "C" binder_exception_t createEffect(const AudioUuid *in_impl_uuid, std::shared_ptr<IEffect> *instanceSpp) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuid(kEffectImplUuidDpe)) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    if (instanceSpp) {
        *instanceSpp = ndk::SharedRefBase::make<DpeSw>();
        LOG(DEBUG) << __func__ << " instance " << instanceSpp->get() << " created";
        return EX_NONE;
    } else {
        LOG(ERROR) << __func__ << " invalid input parameter!";
        return EX_ILLEGAL_ARGUMENT;
    }
}

extern "C" binder_exception_t queryEffect(const AudioUuid *in_impl_uuid, Descriptor *_aidl_return) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuid(kEffectImplUuidDpe)) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    *_aidl_return = DpeSw::kDescriptor;
    return EX_NONE;
}

namespace aidl::android::hardware::audio::effect {
const std::string DpeSw::kEffectName = "DPE";
const Descriptor DpeSw::kDescriptor = {.common = {.id = {.type = getEffectTypeUuid(kEffectTypeUuidDpe),
                                                         .uuid = getEffectImplUuid(kEffectImplUuidDpe),
                                                         .proxy = std::nullopt},

                                                  .flags = {.type = Flags::Type::POST_PROC,
                                                            .insert = Flags::Insert::ANY,
                                                            .volume = Flags::Volume::CTRL,
                                                            .bypass = true,
                                                            .offloadIndication = true,},

                                                  //.flags =    {.type = Flags::Type::INSERT, .insert =
                                                  // Flags::Insert::FIRST},
                                                  .name = kEffectName,
                                                  .implementor = "The Android Open Source Project"}};

ndk::ScopedAStatus DpeSw::getDescriptor(Descriptor *_aidl_return) {
    LOG(DEBUG) << __func__ << kDescriptor.toString();
    *_aidl_return = kDescriptor;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DpeSw::setParameterSpecific(const Parameter::Specific &specific) {
    ALOGD("+%s() Tag:%d", __func__, (int)specific.getTag());
    Parameter aidlParam;
    aidlParam.set<Parameter::specific>(specific);
    int32_t ret = mEffectPram->setParametersToLegacyEffect(aidlParam);
    ALOGD("-%s() ret:%d", __func__, ret);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DpeSw::getParameterSpecific(const Parameter::Id &id, Parameter::Specific *specific) {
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

std::shared_ptr<EffectContext> DpeSw::createContext(const Parameter::Common &common) {
    if (mContext) {
        LOG(DEBUG) << __func__ << " context already exist";
    } else {
        mContext = std::make_shared<DpeContext>(1 /* statusFmqDepth */, common);
    }

    int ret = 0;
    mLcEffectIns = std::make_shared<AmlLegacyEffect>();
    ret = mLcEffectIns->init(AmlLegacyEffect::AML_EFFECT_DPE);
    if (ret == 0) {
        effect_uuid_t lcUuid;
        AmlLegacyEffect::stringToUuid(kEffectImplUuidDpe, &lcUuid);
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
    LOG(DEBUG) << __func__ << " create Legacy DPE Effect status: " << ret;
    return mContext;
}

RetCode DpeSw::releaseContext() {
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
IEffect::Status DpeSw::effectProcessImpl(float *in, float *out, int samples) {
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
