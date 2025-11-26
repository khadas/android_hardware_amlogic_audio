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
#define LOG_TAG "AHAL_DbxAidl_Effect"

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
#include "DbxAidl.h"
#include "aidl/android/hardware/audio/core/VendorParameter.h"

using aidl::android::hardware::audio::core::IModule;
using aidl::android::hardware::audio::core::VendorParameter;
using aidl::android::hardware::audio::effect::Descriptor;
using aidl::android::hardware::audio::effect::DbxAidl;
using aidl::android::hardware::audio::effect::getEffectImplUuid;
using aidl::android::hardware::audio::effect::getEffectTypeUuid;
using aidl::android::hardware::audio::effect::IEffect;
using aidl::android::hardware::audio::effect::State;
using aidl::android::media::audio::common::AudioUuid;
using ::android::status_t;

constexpr char kEffectTypeUuidDbx[] = "a41cedc0-578e-11e5-9cb0-0002a5d5c51b";
constexpr char kEffectImplUuidDbx[] = "07210842-7432-4624-8b97-35ac8782efa3";

extern "C" binder_exception_t createEffect(const AudioUuid *in_impl_uuid, std::shared_ptr<IEffect> *instanceSpp) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuid(kEffectImplUuidDbx)) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    if (instanceSpp) {
        *instanceSpp = ndk::SharedRefBase::make<DbxAidl>();
        LOG(DEBUG) << __func__ << " instance " << instanceSpp->get() << " created";
        return EX_NONE;
    } else {
        LOG(ERROR) << __func__ << " invalid input parameter!";
        return EX_ILLEGAL_ARGUMENT;
    }
}

extern "C" binder_exception_t queryEffect(const AudioUuid *in_impl_uuid, Descriptor *_aidl_return) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuid(kEffectImplUuidDbx)) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    *_aidl_return = DbxAidl::kDescriptor;
    return EX_NONE;
}

namespace aidl::android::hardware::audio::effect {
const std::string DbxAidl::kEffectName = "DBX";
const Descriptor DbxAidl::kDescriptor = {.common = {.id = {.type = getEffectTypeUuid(kEffectTypeUuidDbx),
                                                         .uuid = getEffectImplUuid(kEffectImplUuidDbx),
                                                         .proxy = std::nullopt},

                                                  .flags = {.type = Flags::Type::POST_PROC,
                                                            .insert = Flags::Insert::ANY,
                                                            .volume = Flags::Volume::CTRL,
                                                            .offloadIndication = true,
                                                            .bypass = true},

                                                  //.flags =    {.type = Flags::Type::INSERT, .insert =
                                                  // Flags::Insert::FIRST},
                                                  .name = kEffectName,
                                                  .implementor = "Amlogic"}};

ndk::ScopedAStatus DbxAidl::getDescriptor(Descriptor *_aidl_return) {
    LOG(DEBUG) << __func__ << kDescriptor.toString();
    *_aidl_return = kDescriptor;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DbxAidl::setParameterSpecific(const Parameter::Specific &specific) {
    ALOGD("+%s() Tag:%d", __func__, (int)specific.getTag());
    Parameter aidlParam;
    aidlParam.set<Parameter::specific>(specific);
    int32_t ret = mEffectPramToHal->setParametersToLegacyEffect(AML_EFFECT_DBX, aidlParam);
    ALOGD("-%s() ret:%d", __func__, ret);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DbxAidl::getParameterSpecific(const Parameter::Id &id, Parameter::Specific *specific) {
    ALOGD("+%s()", __func__);
    auto tag = id.getTag();
    if (tag != Parameter::Id::vendorEffectTag) {
        ALOGD("%s() Parameter::Id not contain vendorEffectTag");
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "Unsupport");
    }

    int32_t ret = 0;
    Parameter inAidlParam = mEffectPramToHal->createParameterFromId(id);
    Parameter outAidlParam;
    ret = mEffectPramToHal->getParametersFromLegacyEffect(AML_EFFECT_DBX, inAidlParam, outAidlParam);
    if (ret != 0) {
        ALOGD("%s() Unsupport Parameter: %s", __func__, inAidlParam.toString().c_str());
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "Unsupport");
    }

    *specific = outAidlParam.get<Parameter::Tag::specific>();

    ALOGD("-%s()", __func__);
    return ndk::ScopedAStatus::ok();
}

std::shared_ptr<EffectContext> DbxAidl::createContext(const Parameter::Common &common) {
    if (mContext) {
        LOG(DEBUG) << __func__ << " context already exist";
    } else {
        mContext = std::make_shared<DbxAidlContext>(1 /* statusFmqDepth */, common);
    }

    mEffectPramToHal = std::make_shared<AmlEffectParamToHal>();
    mEffectPramToHal->setParametersToDevice(AML_EFFECT_DBX, 1);
    LOG(DEBUG) << __func__ << ": DbxAidl context created";
    return mContext;
}

RetCode DbxAidl::releaseContext() {
    if (mContext) {
        mContext.reset();
    }
    mEffectPramToHal->setParametersToDevice(AML_EFFECT_DBX, 0);
    return RetCode::SUCCESS;
}

// Processing method running in EffectWorker thread.
IEffect::Status DbxAidl::effectProcessImpl(float *in, float *out, int samples) {
    return {STATUS_OK, samples, samples};
}

};  // namespace aidl::android::hardware::audio::effect
