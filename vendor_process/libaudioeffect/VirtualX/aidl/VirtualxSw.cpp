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
#define LOG_TAG "Virtualx_Effect_AIDL"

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

#include "VirtualxSw.h"

using aidl::android::hardware::audio::effect::Descriptor;
using aidl::android::hardware::audio::effect::VirtualxSw;
using aidl::android::hardware::audio::effect::IEffect;
using aidl::android::hardware::audio::effect::State;
using aidl::android::media::audio::common::AudioUuid;
using ::android::status_t;
using ::android::effect::utils::EffectParamReader;

#define  PARAM_CHANNEL_NUM   299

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

//Virtualx aidl UUID
constexpr char kEffectTypeUuidVirtualx[] = "5112a99e-b8b9-4c5e-91fd-a804d29c36b2";
constexpr char kEffectImplUuidVirtualx[] = "61821587-ce3c-4aac-9122-86d874ea1fb1";
inline const AudioUuid& getEffectImplUuidVirtualx() {
    static const ::android::base::NoDestructor<AudioUuid> uuid(stringToUuid(kEffectImplUuidVirtualx));
    return *uuid;
}

inline const AudioUuid& getEffectTypeUuidVirtualx() {
    static const ::android::base::NoDestructor<AudioUuid> uuid(stringToUuid(kEffectTypeUuidVirtualx));
    return *uuid;
}

extern "C" binder_exception_t createEffect(const AudioUuid* in_impl_uuid,
                                           std::shared_ptr<IEffect>* instanceSpp) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuidVirtualx()) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    if (instanceSpp) {
        *instanceSpp = ndk::SharedRefBase::make<VirtualxSw>();
        LOG(DEBUG) << __func__ << " instance " << instanceSpp->get() << " created";
        return EX_NONE;
    } else {
        LOG(ERROR) << __func__ << " invalid input parameter!";
        return EX_ILLEGAL_ARGUMENT;
    }
}

extern "C" binder_exception_t queryEffect(const AudioUuid* in_impl_uuid, Descriptor* _aidl_return) {
    if (!in_impl_uuid || *in_impl_uuid != getEffectImplUuidVirtualx()) {
        LOG(ERROR) << __func__ << "uuid not supported";
        return EX_ILLEGAL_ARGUMENT;
    }
    *_aidl_return = VirtualxSw::kDescriptor;
    return EX_NONE;
}

namespace aidl::android::hardware::audio::effect {

const std::string VirtualxSw::kEffectName = "Virtualx";
const Descriptor VirtualxSw::kDescriptor = {
    .common = {.id = {.type = getEffectTypeUuidVirtualx(),
                        .uuid = getEffectImplUuidVirtualx(),
                        .proxy = std::nullopt},

                .flags = {.type = Flags::Type::POST_PROC,
                            .insert = Flags::Insert::ANY,
                            .volume = Flags::Volume::CTRL,
                            .offloadIndication = true,
                            .bypass = true,
                        },
                .name = kEffectName,
                .implementor = "Amlogic"}
};

ndk::ScopedAStatus VirtualxSw::getDescriptor(Descriptor* _aidl_return) {
    LOG(DEBUG) << __func__ << kDescriptor.toString();
    *_aidl_return = kDescriptor;
    return ndk::ScopedAStatus::ok();
}

#if 0

ndk::ScopedAStatus VirtualxSw::setParameterSpecific(const Parameter::Specific& specific) {
    ALOGD("+%s() Tag:%d", __func__, (int)specific.getTag());
    Parameter aidlParam;
    aidlParam.set<Parameter::specific>(specific);
    int32_t ret = mEffectPram->setParametersToLegacyEffect(aidlParam);
    if (ret == 0) {
        uint32_t reqParamSize = sizeof(effect_param_t) + sizeof(int);//Request Param: p(int)
        std::vector<uint8_t> reqParamBuffer(reqParamSize, 0);
        effect_param_t* reqParamData = reinterpret_cast<effect_param_t*>(reqParamBuffer.data());
        reqParamData->psize = sizeof(int);
        reqParamData->vsize = sizeof(int);
        reqParamData->status = 0;
        int32_t *pParamCmd = (int32_t *)reqParamData->data;
        *pParamCmd = PARAM_CHANNEL_NUM;
        //int32_t *pParamValue = (int32_t *)((uint8_t*)reqParamData->data + reqParam->psize));
        int replyParamSize = sizeof(effect_param_t) + sizeof(int) + sizeof(int);
        std::vector<uint8_t> replyParamBuffer(replyParamSize, 0);
        effect_param_t* replyParamData = reinterpret_cast<effect_param_t*>(replyParamBuffer.data());
        replyParamData->psize = sizeof(int);
        replyParamData->vsize = sizeof(int);
        replyParamData->status = 0;
        uint32_t replySize = replyParamSize;
        int32_t ret = mLcEffectIns->command(EFFECT_CMD_GET_PARAM,
                                    reqParamSize,
                                    reqParamData,
                                    &replySize,
                                    replyParamData);
        if (ret == 0) {
            ret = replyParamData->status;
            if (ret == 0) {
                int *pReplyValue = (int*)((uint8_t*)replyParamData->data + replyParamData->psize);
                int newInputChannels = *pReplyValue;
                mInputDataChannels = newInputChannels;
                ALOGD("%s() VX_J_4 get PARAM_CHANNEL_NUM OK, mInputDataChannels:%d", __func__, mInputDataChannels);
            } else {
                ALOGW("%s() VX_J_4 get PARAM_CHANNEL_NUM Fail, reply->status:%d", __func__, ret);
            }
        } else {
            ALOGD("%s() VX_J_4 get PARAM_CHANNEL_NUM Fail!, mInputDataChannels:%d", __func__, mInputDataChannels);
        }
    }
    ALOGD("-%s() ret:%d", __func__, ret);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus VirtualxSw::getParameterSpecific(const Parameter::Id& id, Parameter::Specific* specific) {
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

std::shared_ptr<EffectContext> VirtualxSw::createContext(const Parameter::Common& common) {
    if (mContext) {
        LOG(DEBUG) << __func__ << " context already exist";
    } else {
        mContext = std::make_shared<VirtualxSwContext>(1 /* statusFmqDepth */, common);
    }

    int ret = 0;
    mLcEffectIns = std::make_shared<AmlLegacyEffect>();
    ret = mLcEffectIns->init(AmlLegacyEffect::AML_EFFECT_VIRTUALX);
    if (ret == 0) {
        effect_uuid_t lcUuid;
        AmlLegacyEffect::stringToUuid(kEffectImplUuidVirtualx, &lcUuid);
        ret = mLcEffectIns->createEffect(&lcUuid, 0, 0, 0);
        if (ret == 0) {
            mLcEffectIns->enable(true);
        } else {
            LOG(ERROR) << __func__ << ", Create Legacy Virtualx fail!";
        }
    } else {
        LOG(DEBUG) << __func__ << ", Load Legacy Balace fail!";
    }

    mEffectPram = std::make_shared<AmlEffectParamConverter>(mLcEffectIns);
    mInputDataChannels = 2;
    LOG(DEBUG) << __func__ << ": Virtualx, ret: " << ret;
    return mContext;
}

RetCode VirtualxSw::releaseContext() {
    if (mContext) {
        mContext.reset();
    }

    if (mLcEffectIns != nullptr) {
        mLcEffectIns->enable(false);
        mLcEffectIns->releaseEffect();
    }
    return RetCode::SUCCESS;
}

IEffect::Status VirtualxSw::effectProcessImpl(float* in, float* out, int samples) {
    //LOG(DEBUG) << __func__ << " in " << in << " out " << out << " samples " << samples;
    const int outputChannels = 2; /* fixed 2 channels*/
    size_t frameCount = samples / mInputDataChannels;
    audio_buffer_t inBuffer;
    audio_buffer_t outBuffer;
    inBuffer.frameCount = frameCount;
    outBuffer.frameCount = frameCount;
    inBuffer.raw = (void*) in;
    outBuffer.raw = (void*) out;

    mLcEffectIns->process(&inBuffer, &outBuffer);

    //int32_t producedSamples = mInputDataChannels == 2 ? samples : (samples / (mInputDataChannels / outputChannels));

    IEffect::Status retStatus = {STATUS_OK, samples, samples};
    //LOG(DEBUG) << __func__ << ": " << retStatus.toString();
    return retStatus;
}

#else

ndk::ScopedAStatus VirtualxSw::setParameterSpecific(const Parameter::Specific& specific) {
    ALOGD("+%s() Tag:%d", __func__, (int)specific.getTag());
    Parameter aidlParam;
    aidlParam.set<Parameter::specific>(specific);
    int32_t ret = mEffectPramToHal->setParametersToLegacyEffect(AML_EFFECT_VIRTUALX, aidlParam);
    ALOGD("-%s() ret:%d", __func__, ret);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus VirtualxSw::getParameterSpecific(const Parameter::Id& id, Parameter::Specific* specific) {
    ALOGV("+%s()", __func__);
    auto tag = id.getTag();
    if (tag != Parameter::Id::vendorEffectTag) {
        ALOGD("%s() Parameter::Id not contain vendorEffectTag");
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "Unsupport");
    }

    int32_t ret = 0;
    Parameter inAidlParam = mEffectPramToHal->createParameterFromId(id);
    Parameter outAidlParam;
    ret = mEffectPramToHal->getParametersFromLegacyEffect(AML_EFFECT_VIRTUALX, inAidlParam, outAidlParam);
    if (ret != 0) {
        ALOGD("%s() Unsupport Parameter: %s", __func__, inAidlParam.toString().c_str());
        return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, "Unsupport");
    }

    *specific = outAidlParam.get<Parameter::Tag::specific>();

    ALOGV("-%s()", __func__);
    return ndk::ScopedAStatus::ok();
}

std::shared_ptr<EffectContext> VirtualxSw::createContext(const Parameter::Common& common) {
    if (mContext) {
        LOG(DEBUG) << __func__ << " context already exist";
    } else {
        mContext = std::make_shared<VirtualxSwContext>(1 /* statusFmqDepth */, common);
    }
    mInputDataChannels = 2;
    mEffectPramToHal = std::make_shared<AmlEffectParamToHal>();
    mEffectPramToHal->setParametersToDevice(AML_EFFECT_VIRTUALX, 1); // set default value
    LOG(DEBUG) << __func__ << ": VirtualxSw context created";

    return mContext;
}

RetCode VirtualxSw::releaseContext() {
    if (mContext) {
        mContext.reset();
    }

    mEffectPramToHal->setParametersToDevice(AML_EFFECT_VIRTUALX, 0);
    return RetCode::SUCCESS;
}

IEffect::Status VirtualxSw::effectProcessImpl(float* in, float* out, int samples) {
    return {STATUS_OK, samples, samples};
}
#endif
}  // namespace aidl::android::hardware::audio::effect
