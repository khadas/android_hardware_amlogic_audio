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
#define LOG_TAG "AHAL_AmlStream"
#include <android-base/logging.h>
#include <android-base/properties.h>
#include <audio_utils/clock.h>
#include <error/Result.h>
#include <error/expected_utils.h>

#include "core-impl/AmlStream.h"
#include <media/AidlConversionCppNdk.h>
#include <amlprimary/AmlAidlConversion.h>
#include <hardware/audio.h>
#include <audio_utils/Metadata.h>

#include <media/audiohal/EffectBufferHalInterface.h>
#include <media/AidlConversionEffect.h>
#include <utils/CallStack.h>
#include <android-base/logging.h>
#include "amleffect/AmlAidlEffectFactory.h"
#include "amleffect/AmlAidlEffectBuffer.h"
#include "amleffect/AmlEffectUtils.h"
#include "amleffect/AmlEffectCallback.h"

using aidl::android::hardware::audio::common::getChannelCount;
using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioDevice;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioDeviceType;
using aidl::android::media::audio::common::AudioOffloadInfo;
using aidl::android::media::audio::common::MicrophoneInfo;
using aidl::android::media::audio::common::MicrophoneDynamicInfo;
using aidl::android::hardware::audio::common::hasMmapFlag;
using aidl::android::media::audio::common::AudioIoFlags;
using aidl::android::media::audio::common::AudioOutputFlags;
using aidl::android::media::audio::common::AudioPlaybackRate;
using aidl::android::media::audio::common::AudioDualMonoMode;
using aidl::android::media::audio::common::AudioLatencyMode;
using android::base::GetBoolProperty;

using ::android::String8;
using ::android::AudioParameter;
using ::android::status_t;

using namespace aidl::android::hardware::audio::effect;

#include <execinfo.h>
#include <unistd.h>

void printBacktrace() {
    void* buffer[100];
    int nptrs = backtrace(buffer, sizeof(buffer) / sizeof(void*));
    backtrace_symbols_fd(buffer, nptrs, STDERR_FILENO);
}

namespace aidl::android::hardware::audio::core {

AmlEffectCallbacks AmlStream::LegacyEffectCallbacks = {
    .process = &AmlStream::nativeCProcess,
    .command = &AmlStream::nativeCommand,
    .vxExtProcess = &AmlStream::nativeVxExtProcess,
};

enum aml_sub_effect_cmd_of_stream_t {
    SUB_CMD_OF_STREAM_VX_RUNNING = 0x1,
    SUB_CMD_OF_STREAM_VX_CHANNELS = 0x1 << 1,
};

enum aml_aidl_cmd_to_object_t {
    CMD_TO_AIDL_EFFECT = 6,
    CMD_TO_AIDL_STREAM = 7,
};


AmlStream::AmlStream(StreamContext* context, const Metadata& metadata,audio_stream_out_t* HWStreamOut,audio_stream_in_t* HWStreamIn,AmlModule* amlModule)
    : StreamCommonImpl(context, metadata),
      mIsAsynchronous(!!getContext().getAsyncCallback()),
      mBufferSizeFrames(getContext().getBufferSizeInFrames()),
      mFrameSizeBytes(getContext().getFrameSize()),
      mSampleRate(getContext().getSampleRate()),
      mIsInput(isInput(metadata)),
      mIoHandle(getContext().getMixPortHandle()),
      mAmlModule(amlModule),
      mHWStreamOut(HWStreamOut),
      mHWStreamIn(HWStreamIn){
      context->startStreamDataProcessor();
}

#if PLATFORM_SDK_VERSION == 35
::android::status_t AmlStream::init() {
#else
::android::status_t AmlStream::init(DriverCallbackInterface*) {
#endif
    AudioIoFlags primary_outputflags =  AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask(AudioOutputFlags::PRIMARY));
    AudioIoFlags deepbuffer_outputflags =  AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask(AudioOutputFlags::DEEP_BUFFER));
    mIsPrimaryOutput = (primary_outputflags == getContext().getFlags() || deepbuffer_outputflags ==  getContext().getFlags());

    //register post-processing  callback
    if (mHWStreamOut && (primary_outputflags == getContext().getFlags()) && !mAmlModule->isPrimaryStreamOutExist()) {
        mAmlModule->setPrimaryStreamOutExists(true);
    }
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << ",mIsInput:" << mIsInput;
    return ::android::OK;
}

::android::status_t AmlStream::start() {
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle  << ",mIsInput:" << mIsInput;
    if (!mIsInput) {
        if (mIsPrimaryOutput) {
            LOG(VERBOSE) << __func__ <<" iohand:" << mIoHandle << " is PrimaryOutput return ok";
            return ::android::OK;
        }
        if (hasMmapFlag(getContext().getFlags())) {
            return ::android::OK;
        }
        ::android::status_t halstatus = mHWStreamOut->resume(mHWStreamOut);
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->resume",halstatus);
    }
    return ::android::OK;
}

::android::status_t AmlStream::drain(StreamDescriptor::DrainMode) {
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << ",mIsInput:" << mIsInput;
    if (hasMmapFlag(getContext().getFlags())) {
        ::android::status_t halstatus = mHWStreamOut->stop(mHWStreamOut);
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->stop",halstatus);
    }
    if (!mIsInput && !mIsPrimaryOutput) {
        usleep(30 * 1000);
        LOG(DEBUG) << __func__ <<  ":drain call mHWStreamOut->flush";
        ::android::status_t halstatus = mHWStreamOut->flush(mHWStreamOut);
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->flush",halstatus,{ENOSYS});
    }
    return ::android::OK;
}

::android::status_t AmlStream::transfer(void* buffer, size_t frameCount,
                                            size_t* actualFrameCount, int32_t* latencyMs) {
    if (mIsInput) {
        ssize_t readResult = mHWStreamIn->read(mHWStreamIn, buffer, frameCount * mFrameSizeBytes);
        if (readResult < 0) {
            return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->write",readResult);
        }
        *actualFrameCount = readResult/mFrameSizeBytes;
    } else {
        if (hasMmapFlag(getContext().getFlags())) {
            ::android::status_t halstatus = mHWStreamOut->start(mHWStreamOut);
            return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->start",halstatus);
        }
        ssize_t writeResult = mHWStreamOut->write(mHWStreamOut, buffer, frameCount * mFrameSizeBytes);
        //AIDL effect test
        //post_process(buffer, frameCount * mFrameSizeBytes);

        if (writeResult < 0) {
            return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->write",writeResult);
        }
        *actualFrameCount = writeResult/mFrameSizeBytes;
        *latencyMs = mHWStreamOut->get_latency(mHWStreamOut);
    }
    return ::android::OK;
}

::android::status_t AmlStream::pause() {
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle  << ":mIsInput:" << mIsInput;
    if (!mIsInput&&!mIsPrimaryOutput) {
        ::android::status_t halstatus = mHWStreamOut->pause(mHWStreamOut);
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->pause",halstatus,{ENOSYS});
    }
    return ::android::OK;
}

::android::status_t AmlStream::flush() {
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << ":mIsInput:" << mIsInput;
    if (!mIsInput&&!mIsPrimaryOutput) {
        ::android::status_t halstatus = mHWStreamOut->flush(mHWStreamOut);
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->flush",halstatus,{ENOSYS});
    }
    return ::android::OK;
}

::android::status_t AmlStream::standby() {
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << ":mIsInput:" << mIsInput;
    if (mIsInput) {
        ::android::status_t halstatus = mHWStreamIn->common.standby(&mHWStreamIn->common);
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamIn->common.standby",halstatus);
    }
    else {
        ::android::status_t halstatus = mHWStreamOut->common.standby(&mHWStreamOut->common);
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->common.standby",halstatus);
    }
    return ::android::OK;
}

void AmlStream::shutdown() {
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << ":mIsInput:" << mIsInput;
    if (mIsInput) {
      mAmlModule->closeInputStream(mHWStreamIn,mIoHandle);
      mHWStreamIn = nullptr;
    }else{
      mAmlModule->closeOutputStream(mHWStreamOut,mIoHandle);
      mHWStreamOut = nullptr;
    }
    mAmlModule = nullptr;
}

ndk::ScopedAStatus AmlStream::updateHwAvSyncId(int32_t in_hwAvSyncId) {
    LOG(DEBUG) << __func__ << ": id " << in_hwAvSyncId;
    AudioParameter param;
    param.addInt(String8(AudioParameter::keyStreamHwAvSync),in_hwAvSyncId);
    if (mIsInput) {
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWStreamIn->common.set_parameters(&mHWStreamIn->common, param.toString().c_str()));
    } else {
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWStreamOut->common.set_parameters(&mHWStreamOut->common, param.toString().c_str()));
    }
}

::android::status_t AmlStream::refinePosition(StreamDescriptor::Position* Position) {
    if (mIsInput) {
        int64_t halFrames, halTime;
        ::android::status_t halstatus = mHWStreamIn->get_capture_position(mHWStreamIn, &halFrames, &halTime);
        if (halstatus == ::android::OK) {
            Position->frames =  (long long)halFrames;
            Position->timeNs =  (long long)halTime;
        }
        //LOG(DEBUG) << __func__ << ": mIsInput: " << mIsInput << " Position->frames:" << Position->frames << " Position->timeNs:" << Position->timeNs;
        return AmlAidlConversion::analyzeStatus("mHWStreamIn","mHWStreamIn->get_capture_position",halstatus,{ENOSYS});
    } else {
        if (hasMmapFlag(getContext().getFlags())) {
            return ::android::INVALID_OPERATION;
        }
        uint64_t frames = 0;
        timespec halTimeStamp = {0, 0};
        ::android::status_t halstatus = mHWStreamOut->get_presentation_position(mHWStreamOut, &frames, &halTimeStamp);
        if (halstatus == ::android::OK) {
            Position->frames = (long long)frames;
            Position->timeNs = (long long)(halTimeStamp.tv_sec * 1000000000LL) + (long long)halTimeStamp.tv_nsec;
        }
        //LOG(DEBUG) << __func__ << ": mIsInput: " << mIsInput << " Position->frames:" << Position->frames << " Position->timeNs:" << Position->timeNs;
        return AmlAidlConversion::analyzeStatus("mHWStreamOut", "mHWStreamOut->get_presentation_position", halstatus, {EINVAL,ENODATA,EPERM});
    }
    return ::android::OK;
}

::android::status_t AmlStream::getMmapPositionAndLatency(StreamDescriptor::Position* position,int32_t* latency) {
    if (!mIsInput) {
        if (mHWStreamOut->get_mmap_position != NULL) {
            struct audio_mmap_position halPosition;
            ::android::status_t halstatus = mHWStreamOut->get_mmap_position(mHWStreamOut, &halPosition);
            if (halstatus == ::android::OK) {
                position->frames = (long long)halPosition.position_frames;
                position->timeNs =  (long long)halPosition.time_nanoseconds;
                //LOG(DEBUG) << __func__ << " iohand:" << getContext().getMixPortHandle() << " halstatus:" << halstatus << ":Position->frames " << position->frames << "position->timeNs:" << position->timeNs;
            }
            return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->get_mmap_position",halstatus, {ENOSYS});
        }
    }
    return ::android::OK;
}

ndk::ScopedAStatus AmlStream::setConnectedDevices(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices) {
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << ",mIsInput:" << mIsInput << ",mIsPrimaryOutput:" << mIsPrimaryOutput << ",!devices.empty():" << !devices.empty();
    if (!devices.empty()) {
        auto streamDataProcessor = getContext().getStreamDataProcessor().lock();
        if (streamDataProcessor != nullptr) {
            streamDataProcessor->setAudioDevice(devices[0]);
        }

        if (mIsInput && !devices.empty() && mHWStreamIn->common.get_device != nullptr && mHWStreamIn->common.get_device(&mHWStreamIn->common) == AUDIO_DEVICE_BIT_IN) {
            LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << ":mIsInput:" << mIsInput << "set device:" <<  ::android::internal::ToString(devices);
            char halDeviceAddress[AUDIO_DEVICE_MAX_ADDRESS_LEN] = "";
            audio_devices_t halDevice = AUDIO_DEVICE_NONE;
            aidl2legacy_AudioDevice_audio_device(devices[0], &halDevice,halDeviceAddress);
            AudioParameter param;
            std::string strValue = std::to_string(halDevice);
            String8 string8Value(strValue.c_str());
            param.add(String8(AudioParameter::keyRouting), string8Value);
            LOG(DEBUG) << __func__ << ": key:" << AudioParameter::keyRouting << "value:" << string8Value << " halDevice:" << halDevice;
            AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWStreamIn->common.set_parameters(&mHWStreamIn->common, param.toString().c_str()));
        }
    }
    // if (auto status = StreamCommonImpl::setConnectedDevices(devices); !status.isOk()) {
    //     LOG(ERROR) << __func__ <<" iohand:" << mIoHandle << " StreamCommonImpl::setConnectedDevices error";
    //     return status;
    // }
    //IsConnected always keep true for amlogic hal can get out_write buffer
    mWorker->setIsConnected(true);
    mConnectedDevices = devices;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlStream::getVendorParameters(
        const std::vector<std::string>& in_ids, std::vector<VendorParameter>* _aidl_return) {
    AudioParameter halKeys;
    bool isQueryEffect = false;
    int effectType = AmlEffectHalAidl::AML_EFFECT_UNKNOWN;
    for (const auto& id : in_ids) {
        if (id.find("aml_effect")!= std::string::npos) {
            if (id.find("Hpeq")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_HPEQ;
            } else if (id.find("Balance")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_BALANCE;
            } else if (id.find("TrebleBass")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_TREBLE_BASS;
            } else if (id.find("VirtualSurround")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_VIRTUAL_SURROUND;
            } else if (id.find("DPE")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_DPE;
            } else if (id.find("DAP")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_DAP;
            } else if (id.find("VirtualX")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_VIRTUALX;
            } else if (id.find("DBX")!= std::string::npos) {
                effectType = AmlEffectHalAidl::AML_EFFECT_DBX;
            }
            if (effectType != AmlEffectHalAidl::AML_EFFECT_UNKNOWN) {
                isQueryEffect = true;
                ALOGD("id:%s, effectType:%d",id.c_str(),effectType);
                break;
            }
        }
        halKeys.addKey(String8(id.c_str()));
    }
    String8 paramsAndValues;
    char* halValues;
    std::string strEffectValues("ret=");
    if (isQueryEffect) {
        bool isEffectAdd = false;
        std::unique_lock<std::mutex> __lock(mEffectMutex);
        for (auto effect: mEffectClientsMap) {
            if (effect.second->getType() == effectType) {
                strEffectValues += "1";
                isEffectAdd = true;
                break;
            }
        }
        __lock.unlock();
        if (isEffectAdd == false) {
            strEffectValues += "0";
        }
        halValues = strdup(strEffectValues.c_str());
        ALOGD("getVendorParameters ret:%s", strEffectValues.c_str());
    } else{
        if (mIsInput) {
            halValues = mHWStreamIn->common.get_parameters(&mHWStreamIn->common,halKeys.keysToString().c_str());
        } else {
            halValues = mHWStreamOut->common.get_parameters(&mHWStreamOut->common, halKeys.keysToString().c_str());
        }
    }

    if (halValues != NULL) {
        paramsAndValues.setTo(halValues);
        free(halValues);
        AudioParameter VendorPara(paramsAndValues);
        for (int i = 0; i <  static_cast<int>(VendorPara.size()); i++) {
            String8 key,value;
            VendorPara.getAt(i,key,value);
            VendorParameter vendorparameter{.id = std::string(key.c_str())};
            VendorParameter vendorparametervalue{.id = std::string(value.c_str())};
            vendorparameter.ext.setParcelable(vendorparametervalue);
            _aidl_return->push_back(vendorparameter);
        }
        LOG(DEBUG) << __func__ << ":_aidl_return:" << ::android::internal::ToString(*_aidl_return);
        return ndk::ScopedAStatus::ok();
    } else {
        paramsAndValues.clear();
        LOG(ERROR) << __func__ << ":halValues is NULL return EX_ILLEGAL_ARGUMENT";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}

ndk::ScopedAStatus AmlStream::setVendorParameters(
        const std::vector<VendorParameter>& in_parameters, bool in_async) {
    AudioParameter param;
    for (const auto& p : in_parameters) {
        std::optional<VendorParameter> VendorParamvalue;
        if (p.ext.getParcelable(&VendorParamvalue) != ::android::OK || !VendorParamvalue.has_value()) {
            LOG(WARNING) << __func__ << ":p.id:" << p.id  << "getParcelable error:" << (p.ext.getParcelable(&VendorParamvalue) != ::android::OK) << " ,VendorParamvalue no value: " << (!VendorParamvalue.has_value());
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        param.add(String8(p.id.c_str()),String8(VendorParamvalue->id.c_str()));
    }
    LOG(DEBUG) << __func__ << "param: " << param.toString();
    if (mIsInput) {
        mHWStreamIn->common.set_parameters(&mHWStreamIn->common, param.toString().c_str());
    } else {
        mHWStreamOut->common.set_parameters(&mHWStreamOut->common, param.toString().c_str());
    }
    return ndk::ScopedAStatus::ok();
}


::android::status_t AmlStream::postProcess(void *buffer, size_t bytes)
{
    if (!buffer || (bytes == 0)) {
        ALOGW("%s() Invalid buffer:%p bytes:%zu", __func__, buffer, bytes);
        return 0;
    }

    std::lock_guard<std::mutex> lock(mEffectMutex);

    if (mSortedEffects.size() == 0) {
        return 0;
    }

    for (const auto& amlEffect : mSortedEffects) {
        if (amlEffect->getType() == AmlEffectHalAidl::AML_EFFECT_VIRTUALX && (mVxInputChannels == 6 || mVxInputChannels == 8)) {
            //bypass virtualx multi-channel processing
            continue;
        }
        amlEffect->processForData(buffer, bytes, 2);
        //ALOGD("%s() owner:%p bytes:%d type:%d mVxInputChannels:%d", __func__, this, bytes, amlEffect->getType(), mVxInputChannels);
    }
    return 0;
}

::android::status_t AmlStream::vxExtProcess(void *buffer, size_t bytes) {
    if (!buffer || (bytes == 0)) {
        ALOGW("%s() Invalid buffer:%p bytes:%zu", __func__, buffer, bytes);
        return 0;
    }

    std::lock_guard<std::mutex> lock(mEffectMutex);
    if (mEffectClientsMap.size() == 0 || !mVirtualxEffect) {
        ALOGW("%s() Warning, Virtualx is NULL!", __func__);
        return 0;
    }
    //ALOGW("%s() owner:%p bytes:%d channels:%d", __func__, this, bytes, mVxInputChannels);
    mVirtualxEffect->processForData(buffer, bytes, mVxInputChannels);
    return 0;
}

::android::status_t AmlStream::command(int type,
                              uint32_t cmdCode,
                              uint32_t cmdSize,
                              void* pCmdData,
                              uint32_t* replySize,
                              void* pReplyData) {

    std::lock_guard<std::mutex> lock(mEffectMutex);
    int ret = 0;

    switch (type) {
        case CMD_TO_AIDL_EFFECT: {
            auto effectClient = getEffectClient_l(type);
            if (!effectClient) {
                ALOGW("%s: Can't find EffectClient for type: %d", __func__, type);
                return -EINVAL;
            }
            ret = effectClient->command(cmdCode, cmdSize, pCmdData, replySize, pReplyData);
            ALOGD("%s: VX_J_2 CMD_TO_AIDL_EFFECT, ret: %d", __func__, ret);
            break;
        }
        case CMD_TO_AIDL_STREAM: {
            constexpr size_t kMinCmdSize = sizeof(effect_param_t) + 2 * sizeof(int32_t);
            if (cmdSize < kMinCmdSize) {
                ALOGE("%s: Invalid cmdSize: %u", __func__, cmdSize);
                return -EINVAL;
            }
            auto* pLcParam = static_cast<effect_param_t*>(pCmdData);
            int32_t param = *reinterpret_cast<int32_t*>(pLcParam->data);
            int32_t paramValue = *reinterpret_cast<int32_t*>(static_cast<char*>(pLcParam->data) + pLcParam->psize);
            switch (param) {
                case SUB_CMD_OF_STREAM_VX_RUNNING:
                    mVxIsRunning = true;
                    break;
                case SUB_CMD_OF_STREAM_VX_CHANNELS:
                    mVxInputChannels = paramValue;
                    break;
                default:
                    ALOGW("%s: Unknown Param: %d, ParamValue: %d", __func__, param, paramValue);
                    break;
            }
            ALOGD("%s: VX_J_3 CMD_TO_AIDL_STREAM, Param: %d, ParamValue: %d, mVxInputChannels: %d", __func__, param, paramValue, mVxInputChannels);
            break;
        }
        default:
            ALOGW("%s: Unsupported Object type: %d", __func__, type);
            break;
    }
    return ret;
}

//static
void AmlStream::nativeCProcess(void* userData, void* buffer, size_t bytes) {
    if (userData == nullptr) {
        ALOGE("%s: Error userData is null!", __func__);
        return;
    }

    AmlStream* stream = static_cast<AmlStream*>(userData);
    stream->postProcess(buffer, bytes);
}

//static
void AmlStream::nativeVxExtProcess(void* userData, void* buffer, size_t bytes) {
    if (userData == nullptr) {
        ALOGE("%s: Error userData is null!", __func__);
        return;
    }

    AmlStream* stream = static_cast<AmlStream*>(userData);
    stream->vxExtProcess(buffer, bytes);
}

//static
int AmlStream::nativeCommand(void* userData, int type, uint32_t cmdCode, uint32_t cmdSize, void* pCmdData, uint32_t* replySize, void* pReplyData) {
    if (userData == nullptr) {
        ALOGE("%s: Error userData is null!", __func__);
        return -EINVAL;
    }
    AmlStream* stream = static_cast<AmlStream*>(userData);
    return stream->command(type, cmdCode,  cmdSize, pCmdData,  replySize, pReplyData);
}

::android::sp<effect::AmlEffectHalAidl> AmlStream::getEffectClient_l(int type) {
    if (mEffectClientsMap.size() == 0) {
        return NULL;
    }

    for (auto it = mEffectClientsMap.begin(); it != mEffectClientsMap.end(); ++it) {
        const ::android::sp<effect::AmlEffectHalAidl> temp = it->second;
        if (temp->getType() == type) {
            return temp;
        }
    }

    return NULL;
}

ndk::ScopedAStatus AmlStream::addEffect(const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& effect)
{
    ALOGD("%s: +++", __func__);
    std::lock_guard<std::mutex> lock(mEffectMutex);

    if (effect == nullptr) {
        LOG(ERROR) << __func__ << ": Warning! effect is null, remaining effects:" << mEffectClientsMap.size();
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    if (!mHWStreamOut) {
        LOG(ERROR) << __func__ << ": Warning! mHWStreamOut is NULL, return!";
        return ndk::ScopedAStatus::ok();
    }

    if (!mHWStreamOut->set_callback) {
        LOG(WARNING) << __func__ << ": Warning! stream.set_callback is NULL, return!";
        return ndk::ScopedAStatus::ok();
    }

    AmlEffectKey key = effect->asBinder();
    if (mEffectClientsMap.count(key) > 0) {
        LOG(ERROR) << __func__ << ": Warning! Effect already added, remaining effects:" << mEffectClientsMap.size();
        return ndk::ScopedAStatus::ok();
    }

    ::android::status_t ret = 0;
    ::android::sp<effect::AmlEffectHalAidl> amlEffectClient;
    ret = AmlAidlEffectFactory::getInstance().createEffectHalClient(effect,
                                                            0,
                                                            0,
                                                            false,
                                                            &amlEffectClient);
    if (ret != 0) {
        LOG(ERROR) << __func__ << ": create AmlEffectHalAidl Fail, return!";
        return ndk::ScopedAStatus::ok();
    }

    LOG(DEBUG) << __func__ << ": effect: " << amlEffectClient->getEffectName() << ", type: " << amlEffectClient->getType();

    if ( amlEffectClient->getType() < AmlEffectHalAidl::AML_EFFECT_NUM_MIN ||
         amlEffectClient->getType() > AmlEffectHalAidl::AML_EFFECT_NUM_MAX) {
        ret = amlEffectClient->initAndSyncFwConfigs();
        if (ret != 0) {
            LOG(ERROR) << __func__ << ": AmlEffectHalAidl::init() Fail, return!";
            return ndk::ScopedAStatus::ok();
        }
    }

    if ((mEffectClientsMap.size() == 0) && (mHWStreamOut != nullptr)) {
        ALOGD("+%s() register post-processing", __func__);
        mVxInputChannels = 2;
        mHWStreamOut->set_callback(mHWStreamOut, (stream_callback_t)(&LegacyEffectCallbacks), this);
        ALOGD("-%s() register post-processing: %p", __func__, reinterpret_cast<void*>(&AmlStream::nativeCProcess));
    }

    mEffectClientsMap.insert({key, amlEffectClient});
    AmlAidlEffectFactory::getInstance().adjustEffectInsertSeq(mEffectClientsMap, mSortedEffects);
    AmlAidlEffectFactory::getInstance().dumpEffects(mSortedEffects);

    if (amlEffectClient->getType() == AmlEffectHalAidl::AML_EFFECT_VIRTUALX) {
        mVirtualxEffect = amlEffectClient;
    }

    ALOGD("%s ---: effect: %s, addr: %p, key: %p, remaining effects: %zu ",
        __func__,  amlEffectClient->getEffectName().c_str(), effect.get(),  key.get(), mEffectClientsMap.size());
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlStream::removeEffect(const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& effect)
{
    std::lock_guard<std::mutex> lock(mEffectMutex);
    if (effect == nullptr) {
        LOG(ERROR) << __func__ << ": Warning! effect is null, remaining effects:" << mEffectClientsMap.size();
        //return ndk::ScopedAStatus::ok();
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    char effectName[EFFECT_STRING_LEN_MAX] = "Unknown";
    AmlAidlEffectFactory::getInstance().getEffectName(effect, effectName);
    AmlEffectKey key = effect->asBinder();
    if (mEffectClientsMap.count(key) == 0) {
        ALOGW("%s: Warning! Can't find effect: %s, addr: %p, key: %p", __func__, effectName, effect.get(), key.get());
        return ndk::ScopedAStatus::ok();
    }

    ::android::sp<effect::AmlEffectHalAidl> amlEffectClient = mEffectClientsMap.at(key);
    if (amlEffectClient->getType() == AmlEffectHalAidl::AML_EFFECT_VIRTUALX) {
        mVirtualxEffect = nullptr;
    }

    mEffectClientsMap.erase(key);

    AmlAidlEffectFactory::getInstance().adjustEffectInsertSeq(mEffectClientsMap, mSortedEffects);
    AmlAidlEffectFactory::getInstance().dumpEffects(mSortedEffects);

    if ((mEffectClientsMap.size() == 0) && (mHWStreamOut != nullptr)) {
        mHWStreamOut->set_callback(mHWStreamOut, (stream_callback_t)(&LegacyEffectCallbacks), nullptr);
        ALOGD("%s() clear post-processing", __func__);
    }

    ALOGD("%s: Removed effect: %s, addr: %p, key: %p, remaining effects: %zu ",
            __func__, effectName, effect.get(),  key.get(), mEffectClientsMap.size());
    return ndk::ScopedAStatus::ok();
}

AmlStreamIn::AmlStreamIn(StreamContext&& context, const SinkMetadata& sinkMetadata,
                                 const std::vector<MicrophoneInfo>& microphones,audio_stream_in_t* HWStreamIn,AmlModule* amlModule)
    : StreamIn(std::move(context), microphones),
      AmlStream(&mContextInstance, sinkMetadata,nullptr,HWStreamIn,amlModule),
      StreamInHwGainHelper(&mContextInstance){}

ndk::ScopedAStatus AmlStreamIn::getHwGain(std::vector<float>* _aidl_return) {
    return getHwGainImpl(_aidl_return);
}

ndk::ScopedAStatus AmlStreamIn::setHwGain(const std::vector<float>& in_channelGains) {
    auto currentGains = mHwGains;
    RETURN_STATUS_IF_ERROR(setHwGainImpl(in_channelGains));
    if (in_channelGains.size() < 1) {
        LOG(FATAL) << __func__ << ": unexpected gain vector size: " << in_channelGains.size();
    }
    ::android::status_t halstatus = mHWStreamIn->set_gain(mHWStreamIn, in_channelGains[0]);
    if (halstatus != 0)  {
        mHwGains = currentGains;
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamIn","mHWStreamIn->set_gain",halstatus);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlStreamIn::getActiveMicrophones(
        std::vector<MicrophoneDynamicInfo>* _aidl_return) {
    std::vector<MicrophoneDynamicInfo> result;
    for (auto it = getConnectedDevices().begin(); it != getConnectedDevices().end(); ++it) {
        if (auto micIt = mMicrophones.find(*it); micIt != mMicrophones.end()) {
            size_t channelCount = getChannelCount(getContext().getChannelLayout());
            MicrophoneDynamicInfo dynMic1;
            dynMic1.id = "Builtin_Mic_Left";
            if (channelCount == 1) {
                dynMic1.channelMapping = {
                    ::aidl::android::media::audio::common::MicrophoneDynamicInfo::ChannelMapping::DIRECT
                };
            } else {
                dynMic1.channelMapping = {
                    ::aidl::android::media::audio::common::MicrophoneDynamicInfo::ChannelMapping::DIRECT,
                    ::aidl::android::media::audio::common::MicrophoneDynamicInfo::ChannelMapping::UNUSED
                };
            }
            result.push_back(std::move(dynMic1));
            if (channelCount >= 2) {
                MicrophoneDynamicInfo dynMic2;
                dynMic2.id = "Builtin_Mic_Right";
                dynMic2.channelMapping = {
                    ::aidl::android::media::audio::common::MicrophoneDynamicInfo::ChannelMapping::UNUSED,
                    ::aidl::android::media::audio::common::MicrophoneDynamicInfo::ChannelMapping::DIRECT
                };
                result.push_back(std::move(dynMic2));
            }
        }
    }
    *_aidl_return = std::move(result);
    LOG(DEBUG) << __func__ << ": return " << ::android::internal::ToString(*_aidl_return);
    return ndk::ScopedAStatus::ok();
}

binder_status_t AmlStreamIn::dump(int fd, const char** args, uint32_t numArgs) {
    mHWStreamIn->common.dump(&mHWStreamIn->common, fd);
    return STATUS_OK;
}

AmlStreamOut::AmlStreamOut(StreamContext&& context, const SourceMetadata& sourceMetadata,
                                   const std::optional<AudioOffloadInfo>& offloadInfo,audio_stream_out_t* HWStreamOut,AmlModule* amlModule)
    : StreamOut(std::move(context), offloadInfo),
      AmlStream(&mContextInstance, sourceMetadata,HWStreamOut,nullptr,amlModule),
      StreamOutHwVolumeHelper(&mContextInstance){
    updateHwSourceMetadata(sourceMetadata);
    setEventAndLatencyModeCallback();
}

void AmlStreamOut::setEventAndLatencyModeCallback() {
    if (mHWStreamOut->set_event_callback != nullptr) {
        int result = mHWStreamOut->set_event_callback(mHWStreamOut, AmlStreamOut::outEventCallback, this);
    }
    if (mHWStreamOut->set_latency_mode_callback != nullptr) {
        int result = mHWStreamOut->set_latency_mode_callback(mHWStreamOut, AmlStreamOut::latencyModeCallback, this);
    }
}

// static
int AmlStreamOut::outEventCallback(stream_event_callback_type_t event, void* param, void* cookie) {
    AmlStreamOut* stream = static_cast<AmlStreamOut*>(cookie);
    std::shared_ptr<IStreamOutEventCallback> mOutEventCallback = stream->getContext().getOutEventCallback();
    if (mOutEventCallback == nullptr) return 0;
    switch (event) {
        case STREAM_EVENT_CBK_TYPE_CODEC_FORMAT_CHANGED: {
            size_t size =  ::android::audio_utils::metadata::dataByteStringLen((const uint8_t*)param);
            std::vector<uint8_t> metadataBs((uint8_t*)param, (uint8_t*)param + size);
            mOutEventCallback->onCodecFormatChanged(metadataBs);
        } break;
        default:
            ALOGW("%s unknown event %d", __func__, event);
            break;
    }
    return 0;
}

// static
void AmlStreamOut::latencyModeCallback(audio_latency_mode_t* modes, size_t num_modes, void* cookie) {
    AmlStreamOut* stream = static_cast<AmlStreamOut*>(cookie);
    std::shared_ptr<IStreamOutEventCallback> mOutEventCallback = stream->getContext().getOutEventCallback();
    if (mOutEventCallback == nullptr) return;
    if (num_modes == 0 || num_modes > AUDIO_LATENCY_MODE_CNT) {
        ALOGW("%s invalid number of modes returned: %zu", __func__, num_modes);
        return;
    }
     std::vector<AudioLatencyMode> aidlModes;
    aidlModes.reserve(num_modes);
    for (size_t i = 0; i < num_modes; ++i) {
        if (auto conv = ::aidl::android::legacy2aidl_audio_latency_mode_t_AudioLatencyMode(modes[i]); conv.ok()) {
            aidlModes.push_back(conv.value());
        }
    }
    mOutEventCallback->onRecommendedLatencyModeChanged(aidlModes);
}


ndk::ScopedAStatus AmlStreamOut::getHwVolume(std::vector<float>* _aidl_return) {
    return getHwVolumeImpl(_aidl_return);
}

ndk::ScopedAStatus AmlStreamOut::setHwVolume(const std::vector<float>& in_channelVolumes) {
    RETURN_STATUS_IF_ERROR(setHwVolumeImpl(in_channelVolumes));
    auto currentVolumes = mHwVolumes;
    float left = 0, right = 0;
    if (in_channelVolumes.size() == 1) {
        left = right = in_channelVolumes[0];
    } else {
        left =  in_channelVolumes[0];
        right = in_channelVolumes[1];
    }
    LOG(DEBUG) << __func__ <<" iohand:" << mIoHandle << " left:" << left << " right:" << right;
    ::android::status_t halstatus = mHWStreamOut->set_volume(mHWStreamOut, left, right);
    if (halstatus != 0) {
        mHwVolumes = currentVolumes;
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamIn","mHWStreamIn->set_gain",halstatus, {ENOSYS});
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlStreamOut::updateMetadata(const SourceMetadata& in_sourceMetadata) {
    updateHwSourceMetadata(in_sourceMetadata);
    return updateMetadataCommon(in_sourceMetadata);
}

void AmlStreamOut::updateHwSourceMetadata(const SourceMetadata& in_sourceMetadata) {
    if (mHWStreamOut == nullptr) {
        LOG(ERROR) << __func__ << ": mHWStreamOut was closed";
    }
    LOG(VERBOSE) << __func__ <<" iohand:" <<mIoHandle << "in_sourceMetadata" << in_sourceMetadata.toString();
    std::vector<playback_track_metadata_v7> halTracks;
    ::android::status_t status = AmlAidlConversion::sourceMetadataToHalV7(in_sourceMetadata,&halTracks);
    if (status == ::android::OK) {
        const source_metadata_v7_t halMetadata = {
           .track_count = halTracks.size(),
           .tracks = halTracks.data(),
        };
        if (halMetadata.track_count > 0) {
            LOG(VERBOSE) << __func__ <<" iohand:" << mIoHandle <<  "track_count:"
                    << halMetadata.track_count <<"usage:" <<  halMetadata.tracks->base.usage << " content_type:" <<  halMetadata.tracks->base.content_type;
        }
        mHWStreamOut->update_source_metadata_v7(mHWStreamOut, &halMetadata);
    }
}

ndk::ScopedAStatus AmlStreamOut::getPlaybackRateParameters(AudioPlaybackRate* _aidl_return) {
    LOG(DEBUG) << __func__;
    if (mHWStreamOut->get_playback_rate_parameters == nullptr) {
        (void)_aidl_return;
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    audio_playback_rate_t rate = AUDIO_PLAYBACK_RATE_INITIALIZER;
    ::android::status_t halstatus = mHWStreamOut->get_playback_rate_parameters(mHWStreamOut, &rate);
    if (halstatus == ::android::OK) {
        const auto convAudioPlaybackRate = legacy2aidl_audio_playback_rate_t_AudioPlaybackRate(rate);
        if (convAudioPlaybackRate.ok()) {
            * _aidl_return = convAudioPlaybackRate.value();
            return ndk::ScopedAStatus::ok();
        } else {
            LOG(ERROR) << __func__ << ": convAudioPlaybackRate fail " ;
            (void)_aidl_return;
            return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
        }
    } else {
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->get_playback_rate_parameters",halstatus, {ENOSYS});
    }
}

ndk::ScopedAStatus AmlStreamOut::setPlaybackRateParameters(const AudioPlaybackRate& in_playbackRate) {
    LOG(DEBUG) << __func__ << ": " << in_playbackRate.toString();
    bool fallbackModeValid = (in_playbackRate.fallbackMode != AudioPlaybackRate::TimestretchFallbackMode::SYS_RESERVED_CUT_REPEAT) &&
                                 (in_playbackRate.fallbackMode != AudioPlaybackRate::TimestretchFallbackMode::SYS_RESERVED_DEFAULT);
    if (!fallbackModeValid) {
        LOG(ERROR) << __func__ << ": Invalid fallbackMode: " << in_playbackRate.toString();
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    auto convRate = aidl2legacy_AudioPlaybackRate_audio_playback_rate_t(in_playbackRate);
    if (!convRate.ok()) {
        LOG(ERROR) << __func__ << ": Invalid playbackRate: " << in_playbackRate.toString();
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    audio_playback_rate_t rate = convRate.value();
    if (mHWStreamOut->set_playback_rate_parameters != nullptr) {
        ::android::status_t halstatus = mHWStreamOut->set_playback_rate_parameters(mHWStreamOut, &rate);
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->set_playback_rate_parameters",halstatus, {ENOSYS});
    } else {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
}

ndk::ScopedAStatus AmlStreamOut::getAudioDescriptionMixLevel(float* _aidl_return) {
    if (mHWStreamOut->get_audio_description_mix_level  != nullptr) {
        ::android::status_t halstatus = mHWStreamOut->get_audio_description_mix_level (mHWStreamOut, _aidl_return);
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->get_audio_description_mix_level ",halstatus, {ENOSYS});
    } else {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
}

ndk::ScopedAStatus AmlStreamOut::setAudioDescriptionMixLevel(float in_leveldB) {
    LOG(DEBUG) << __func__ << ": description mix level " << in_leveldB;
    if (mHWStreamOut->set_audio_description_mix_level != nullptr) {
        ::android::status_t halstatus = mHWStreamOut->set_audio_description_mix_level(mHWStreamOut, in_leveldB);
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->set_audio_description_mix_level",halstatus, {ENOSYS});
    } else {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
}

ndk::ScopedAStatus AmlStreamOut::getDualMonoMode(AudioDualMonoMode* _aidl_return) {
    if (mHWStreamOut->get_dual_mono_mode != nullptr) {
        audio_dual_mono_mode_t legacymode = AUDIO_DUAL_MONO_MODE_OFF;
        ::android::status_t halstatus = mHWStreamOut->get_dual_mono_mode (mHWStreamOut, &legacymode);
        if (halstatus == ::android::OK) {
            if (auto conv = legacy2aidl_audio_dual_mono_mode_t_AudioDualMonoMode(legacymode); conv.ok()) {
                *_aidl_return = conv.value();
            }
        }
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->get_dual_mono_mode ",halstatus, {ENOSYS});
    } else {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
}

ndk::ScopedAStatus AmlStreamOut::setDualMonoMode(AudioDualMonoMode in_mode) {
    LOG(DEBUG) << __func__ << ": dual mono mode " << toString(in_mode);
    if (mHWStreamOut->set_dual_mono_mode != nullptr) {
        auto convMode = aidl2legacy_AudioDualMonoMode_audio_dual_mono_mode_t(in_mode);
        if (!convMode.ok()) {
            LOG(ERROR) << __func__ << ": Invalid dual mono mode: " << toString(in_mode);
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        audio_dual_mono_mode_t legacymode = convMode.value();
        ::android::status_t halstatus = mHWStreamOut->set_dual_mono_mode(mHWStreamOut, legacymode);
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->set_dual_mono_mode",halstatus, {ENOSYS});
    } else {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
}

binder_status_t AmlStreamOut::dump(int fd, const char** args, uint32_t numArgs) {
    mHWStreamOut->common.dump(&mHWStreamOut->common, fd);
    return STATUS_OK;
}

}  // namespace aidl::android::hardware::audio::core
