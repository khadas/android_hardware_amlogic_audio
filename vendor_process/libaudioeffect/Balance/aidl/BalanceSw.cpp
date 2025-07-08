/*
 * Copyright (C) 2018 Amlogic Corporation.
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
 *
 *  DESCRIPTION:
 *      This file implements a special EQ  from Amlogic.
 *
 */

#include <algorithm>
#include <cstddef>

#define LOG_TAG "Balance_Effect_AIDL"

#include <android-base/logging.h>
#include <fmq/AidlMessageQueue.h>
#include <system/audio_effects/effect_uuid.h>
#include <android-base/no_destructor.h>

#include <system/audio_effect.h>
#include <system/audio_effects/audio_effects_utils.h>
#include <utils/Errors.h>
#include <aidl/android/hardware/audio/effect/VendorExtension.h>

#include <error/expected_utils.h>
#include <media/AidlConversionUtil.h>
using ::android::ConversionResult;
#include <media/AidlConversionEffect.h>

#include <utils/Log.h>

#include "BalanceSw.h"
#include "amleffect/AmlEffectUtils.h"
#include "AmlEffectParam.h"

using aidl::android::hardware::audio::effect::Descriptor;
using aidl::android::hardware::audio::effect::BalanceSw;
using aidl::android::hardware::audio::effect::IEffect;
using aidl::android::hardware::audio::effect::State;
using aidl::android::media::audio::common::AudioUuid;
using ::android::status_t;
using ::android::effect::utils::EffectParamReader;

inline AudioUuid stringToUuid(const char* str) {
    AudioUuid uuid{};
    uint32_t tmp[10];
    if (!str || sscanf(str, "%08x-%04x-%04x-%04x-%02x%02x%02x%02x%02x%02x", tmp,
                       tmp + 1, tmp + 2, tmp + 3, tmp + 4, tmp + 5, tmp + 6,
                       tmp + 7, tmp + 8, tmp + 9) < 10) {
      return uuid;
    }

    uuid.timeLow = (uint32_t)tmp[0];
    uuid.timeMid = (uint16_t)tmp[1];
    uuid.timeHiAndVersion = (uint16_t)tmp[2];
    uuid.clockSeq = (uint16_t)tmp[3];
    uuid.node.insert(uuid.node.end(), {(uint8_t)tmp[4], (uint8_t)tmp[5], (uint8_t)tmp[6],
                                       (uint8_t)tmp[7], (uint8_t)tmp[8], (uint8_t)tmp[9]});
    return uuid;
}

//Balance aidl UUID
constexpr char kEffectTypeUuidBalance[] = "7cb34dc0-242e-11e6-bb63-0002a5d5c51b";
constexpr char kEffectImplUuidBalance[] = "6f33b3a0-578e-11e5-892f-0002a5d5c51b";
inline const AudioUuid& getEffectImplUuidBalance() {
    static const ::android::base::NoDestructor<AudioUuid> uuid(stringToUuid(kEffectImplUuidBalance));
    return *uuid;
}

inline const AudioUuid& getEffectTypeUuidBalance() {
    static const ::android::base::NoDestructor<AudioUuid> uuid(stringToUuid(kEffectTypeUuidBalance));
    return *uuid;
}

extern "C" binder_exception_t createEffect(const AudioUuid* in_impl_uuid,
                                           std::shared_ptr<IEffect>* instanceSpp) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuidBalance()) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    if (instanceSpp) {
        *instanceSpp = ndk::SharedRefBase::make<BalanceSw>();
        LOG(DEBUG) << __func__ << " instance " << instanceSpp->get() << " created";
        return EX_NONE;
    } else {
        LOG(ERROR) << __func__ << " invalid input parameter!";
        return EX_ILLEGAL_ARGUMENT;
    }
}

extern "C" binder_exception_t queryEffect(const AudioUuid* in_impl_uuid, Descriptor* _aidl_return) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuidBalance()) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    *_aidl_return = BalanceSw::kDescriptor;
    return EX_NONE;
}

namespace aidl::android::hardware::audio::effect {

const std::string BalanceSw::kEffectName = "Balance";
const Descriptor BalanceSw::kDescriptor = {
    .common = {.id = {.type = getEffectTypeUuidBalance(),
                        .uuid = getEffectImplUuidBalance(),
                        .proxy = std::nullopt},

                .flags = {.type = Flags::Type::POST_PROC,
                            .insert = Flags::Insert::ANY,
                            .volume = Flags::Volume::CTRL,
                            .bypass = true,
                            .offloadIndication = true,
                        },
                .name = kEffectName,
                .implementor = "Amlogic"}
};

ndk::ScopedAStatus BalanceSw::getDescriptor(Descriptor* _aidl_return) {
    LOG(DEBUG) << __func__ << kDescriptor.toString();
    *_aidl_return = kDescriptor;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus BalanceSw::setParameterSpecific(const Parameter::Specific& specific) {
    ALOGD("+%s() Tag:%d", __func__, (int)specific.getTag());
    Parameter aidlParam;
    aidlParam.set<Parameter::specific>(specific);
    int32_t ret = mEffectPram->setParametersToLegacyEffect(aidlParam);
    ALOGD("-%s() ret:%d", __func__, ret);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus BalanceSw::getParameterSpecific(const Parameter::Id& id, Parameter::Specific* specific) {
    ALOGD("+%s()", __func__);
    auto tag = id.getTag();
    if (tag != Parameter::Id::vendorEffectTag) {
        ALOGD("%s() Parameter::Id not contain vendorEffectTag");
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "BalanceUnsupport");
    }

    int32_t ret = 0;
    Parameter inAidlParam = mEffectPram->createParameterFromId(id);
    Parameter outAidlParam;
    ret = mEffectPram->getParametersFromLegacyEffect(inAidlParam, outAidlParam);
    if (ret != 0) {
        ALOGD("%s() Unsupport Parameter: %s", __func__, inAidlParam.toString().c_str());
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "BalanceUnsupport");
    }

    *specific = outAidlParam.get<Parameter::Tag::specific>();

    ALOGD("-%s()", __func__);
    return ndk::ScopedAStatus::ok();
}

std::shared_ptr<EffectContext> BalanceSw::createContext(const Parameter::Common& common) {
    if (mContext) {
        LOG(DEBUG) << __func__ << " context already exist";
    } else {
        mContext = std::make_shared<BalanceSwContext>(1 /* statusFmqDepth */, common);
    }

    int ret = 0;
    mLcEffectIns = std::make_shared<AmlLegacyEffect>();
    ret = mLcEffectIns->init(AmlLegacyEffect::AML_EFFECT_BALANCE);
    if (ret == 0) {
        effect_uuid_t lcUuid;
        AmlLegacyEffect::stringToUuid(kEffectImplUuidBalance, &lcUuid);
        ret = mLcEffectIns->createEffect(&lcUuid, 0, 0, 0);
        if (ret == 0) {
            mLcEffectIns->enable(true);
        } else {
            LOG(ERROR) << __func__ << ", Create Legacy Balance fail!";
        }
    } else {
        LOG(DEBUG) << __func__ << ", Load Legacy Balace fail!";
    }

    mEffectPram = std::make_shared<AmlEffectParamConverter>(mLcEffectIns);

    LOG(DEBUG) << __func__ << ": Balance, ret: " << ret;
    return mContext;
}

RetCode BalanceSw::releaseContext() {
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
IEffect::Status BalanceSw::effectProcessImpl(float* in, float* out, int samples) {
    //LOG(DEBUG) << __func__ << " in " << in << " out " << out << " samples " << samples;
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

}  // namespace aidl::android::hardware::audio::effect
