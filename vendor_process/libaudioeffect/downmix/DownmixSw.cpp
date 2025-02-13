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

#include <algorithm>
#include <cstddef>

#define LOG_TAG "AHAL_DownmixSw_Test"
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

#include "DownmixSw.h"

using aidl::android::hardware::audio::effect::Descriptor;
using aidl::android::hardware::audio::effect::DownmixSw;
using aidl::android::hardware::audio::effect::getEffectImplUuidDownmixSw;
using aidl::android::hardware::audio::effect::getEffectTypeUuidDownmix;
using aidl::android::hardware::audio::effect::IEffect;
using aidl::android::hardware::audio::effect::State;
using aidl::android::media::audio::common::AudioUuid;
using ::android::status_t;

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
//{0x7cb34dc0, 0x242e, 0x11e6, 0xbb63, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}, // type
//{0x6f33b3a0, 0x578e, 0x11e5, 0x892f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}, // uuid
constexpr char kEffectTypeUuidBalance[] = "66b34dc0-242e-11e6-bb63-0002a5d5c51b";
constexpr char kEffectImplUuidBalance[] = "8833b3a0-578e-11e5-892f-0002a5d5c51b";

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
        *instanceSpp = ndk::SharedRefBase::make<DownmixSw>();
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
    *_aidl_return = DownmixSw::kDescriptor;
    return EX_NONE;
}

namespace aidl::android::hardware::audio::effect {

const std::string DownmixSw::kEffectName = "DownmixSwTest";
const Descriptor DownmixSw::kDescriptor = {
    .common = {.id = {.type = getEffectTypeUuidBalance(),
                        .uuid = getEffectImplUuidBalance(),
                        .proxy = std::nullopt},

                .flags = {.type = Flags::Type::POST_PROC,
                            .insert = Flags::Insert::ANY,
                            .volume = Flags::Volume::CTRL,
                            .bypass = true},

                //.flags =    {.type = Flags::Type::INSERT, .insert = Flags::Insert::FIRST},
                .name = kEffectName,
                .implementor = "Test Demo"}
};

ndk::ScopedAStatus DownmixSw::getDescriptor(Descriptor* _aidl_return) {
    LOG(DEBUG) << __func__ << kDescriptor.toString();
    *_aidl_return = kDescriptor;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DownmixSw::setParameterSpecific(const Parameter::Specific& specific) {
    RETURN_IF(Parameter::Specific::downmix != specific.getTag(), EX_ILLEGAL_ARGUMENT,
              "EffectNotSupported");
    RETURN_IF(!mContext, EX_NULL_POINTER, "nullContext");

    auto& dmParam = specific.get<Parameter::Specific::downmix>();
    auto tag = dmParam.getTag();

    switch (tag) {
        case Downmix::type: {
            RETURN_IF(mContext->setDmType(dmParam.get<Downmix::type>()) != RetCode::SUCCESS,
                      EX_ILLEGAL_ARGUMENT, "setTypeFailed");
            return ndk::ScopedAStatus::ok();
        }
        case Downmix::vendor: {
            //const std::vector<uint8_t>& rawData = specific.get<Parameter::Specific::vendorEffect>().extension;
            //method 2: using EffectParamWriter
            // 构造完整 Parameter 对象
            effect_param_t legacyParam;
            Parameter aidlParam;
            aidlParam.set<Parameter::specific>(specific);
            // 使用 EffectParamWriter 转换为 effect_param_t
            ::android::effect::utils::EffectParamWriter writer(legacyParam);
            auto statusOrWriter = ::aidl::android::aidl2legacy_Parameter_EffectParameterWriter(aidlParam, writer);
            if (!statusOrWriter.ok()) {
                return ndk::ScopedAStatus::ok();
            }
            // 你可以在此解析 param 结构，或者传给 legacy HAL
            LOG(ERROR) << __func__ << "Writer: " << writer.toString();
            //ALOGD("Downmix vendor param: id=%d size=%zu", *(int*)retLegacyParam->data, paramSize);
            return ndk::ScopedAStatus::ok();
        }

        default: {
            LOG(ERROR) << __func__ << " unsupported tag: " << toString(tag);
            return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT,
                                                                    "DownmixTagNotSupported");
        }
    }
}

ndk::ScopedAStatus DownmixSw::getParameterSpecific(const Parameter::Id& id,
                                                   Parameter::Specific* specific) {
    auto tag = id.getTag();
    RETURN_IF(Parameter::Id::downmixTag != tag, EX_ILLEGAL_ARGUMENT, "wrongIdTag");
    auto dmId = id.get<Parameter::Id::downmixTag>();
    auto dmIdTag = dmId.getTag();
    switch (dmIdTag) {
        case Downmix::Id::commonTag:
            return getParameterDownmix(dmId.get<Downmix::Id::commonTag>(), specific);
        default:
            LOG(ERROR) << __func__ << " unsupported tag: " << toString(tag);
            return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT,
                                                                    "DownmixTagNotSupported");
    }
}

ndk::ScopedAStatus DownmixSw::getParameterDownmix(const Downmix::Tag& tag,
                                                  Parameter::Specific* specific) {
    RETURN_IF(!mContext, EX_NULL_POINTER, "nullContext");
    Downmix dmParam;
    switch (tag) {
        case Downmix::type: {
            dmParam.set<Downmix::type>(mContext->getDmType());
            break;
        }
        default: {
            LOG(ERROR) << __func__ << " unsupported tag: " << toString(tag);
            return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT,
                                                                    "DownmixTagNotSupported");
        }
    }

    specific->set<Parameter::Specific::downmix>(dmParam);
    return ndk::ScopedAStatus::ok();
}

std::shared_ptr<EffectContext> DownmixSw::createContext(const Parameter::Common& common) {
    if (mContext) {
        LOG(DEBUG) << __func__ << " context already exist";
    } else {
        mContext = std::make_shared<DownmixSwContext>(1 /* statusFmqDepth */, common);
    }

    return mContext;
}

RetCode DownmixSw::releaseContext() {
    if (mContext) {
        mContext.reset();
    }
    return RetCode::SUCCESS;
}

// Processing method running in EffectWorker thread.
IEffect::Status DownmixSw::effectProcessImpl(float* in, float* out, int samples) {
    // TODO: get data buffer and process.
    //LOG(DEBUG) << __func__ << " in " << in << " out " << out << " samples " << samples;
    for (int i = 0; i < samples; i++) {
        *out++ = *in++;
    }
    return {STATUS_OK, samples, samples};
}

}  // namespace aidl::android::hardware::audio::effect
