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
#include "core-impl/StreamStub.h"

#include <media/AidlConversionCppNdk.h>
#include <error/expected_utils.h>

#include <amlprimary/AmlAidlConversion.h>
#include <hardware/audio.h>
#include <audio_utils/clock.h>

using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioDevice;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioDeviceType;
using aidl::android::media::audio::common::AudioOffloadInfo;
using aidl::android::media::audio::common::MicrophoneInfo;
using aidl::android::media::audio::common::MicrophoneDynamicInfo;
using android::base::GetBoolProperty;

using ::android::String8;
using ::android::AudioParameter;

namespace aidl::android::hardware::audio::core {

AmlStream::AmlStream(StreamContext* context, const Metadata& metadata,audio_stream_out_t* HWStreamOut,audio_stream_in_t* HWStreamIn)
    : StreamCommonImpl(context, metadata),
      mIsAsynchronous(!!getContext().getAsyncCallback()),
      mBufferSizeFrames(getContext().getBufferSizeInFrames()),
      mFrameSizeBytes(getContext().getFrameSize()),
      mSampleRate(getContext().getSampleRate()),
      mIsInput(isInput(metadata)),
      mHWStreamOut(HWStreamOut),
      mHWStreamIn(HWStreamIn){
      context->startStreamDataProcessor();
}

ndk::ScopedAStatus AmlStream::initInstance(
        const std::shared_ptr<StreamCommonInterface>& delegate) {
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle() << ":mIsInput:" << mIsInput;
    return StreamCommonImpl::initInstance(delegate);
}

::android::status_t AmlStream::init() {
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle() << ":mIsInput:" << mIsInput;
    return ::android::OK ;
}

::android::status_t AmlStream::start() {

    mStartTimeNs = ::android::uptimeNanos();
    mFramesSinceStart = 0;
    mSkipNextTransfer = false;
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle()  << ":mIsInput:" << mIsInput;
    if (!mIsInput) {
        ::android::status_t halstatus = mHWStreamOut->resume(mHWStreamOut);
        LOG(DEBUG) << __func__ <<  ": mHWStreamOut->resume:" << halstatus;
    }
    return ::android::OK;
}

::android::status_t AmlStream::drain(StreamDescriptor::DrainMode) {
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle() << ":mIsInput:" << mIsInput;
    return ::android::OK;
}

::android::status_t AmlStream::transfer(void* buffer, size_t frameCount,
                                            size_t* actualFrameCount, int32_t* latencyMs) {
    // This is a workaround for the emulator implementation which has a host-side buffer
    // and is not being able to achieve real-time behavior similar to ADSPs (b/302587331).

    if (!mSkipNextTransfer) {
        if (!mIsInput) {
            //LOG(DEBUG) << __func__ << " iohand:" << getContext().getMixPortHandle() << "out: frameCount: " << frameCount << "mFrameSizeBytes :" << mFrameSizeBytes;
            ssize_t writeResult = mHWStreamOut->write(mHWStreamOut, buffer, frameCount * mFrameSizeBytes);
            //LOG(DEBUG) << __func__  << " iohand:" << getContext().getMixPortHandle() << ":mHWStreamOut->write writeResult:" << writeResult;
            if (writeResult < 0) {
                return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->write",writeResult);
            }
            *actualFrameCount = writeResult/mFrameSizeBytes;
        } else {
            //LOG(DEBUG) << __func__ << " iohand:" << getContext().getMixPortHandle() << "in: frameCount: " << frameCount << "mFrameSizeBytes :" << mFrameSizeBytes;
            ssize_t readResult = mHWStreamIn->read(mHWStreamIn, buffer, frameCount * mFrameSizeBytes);
            //LOG(DEBUG) << __func__  << " iohand:" << getContext().getMixPortHandle() << ":mHWStreamIn->read readResult:" << readResult;
            if (readResult < 0) {
                return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->write",readResult);
            }
            *actualFrameCount = readResult/mFrameSizeBytes;
        }
    } else {
        LOG(DEBUG) << __func__ << ": skipping transfer (" << frameCount << " frames)";
        *actualFrameCount = frameCount;
        if (mIsInput) memset(buffer, 0, frameCount * mFrameSizeBytes);
        mSkipNextTransfer = false;
    }
    return ::android::OK;
}

::android::status_t AmlStream::pause() {
    audio_output_flags_t halflags =  AmlAidlConversion::get_audio_output_flags_t(getContext().getFlags());
    bool isprimary = halflags == AUDIO_OUTPUT_FLAG_PRIMARY;
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle()  << ":mIsInput:" << mIsInput << "isprimary:" << isprimary;
    if (!mIsInput&&!isprimary) {
        ::android::status_t halstatus = mHWStreamOut->pause(mHWStreamOut);
        LOG(DEBUG) << __func__ <<  ":mHWStreamOut->pause:" << halstatus;
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->pause",halstatus,{ENOSYS});
    }
    return ::android::OK;
}

::android::status_t AmlStream::flush() {
    audio_output_flags_t halflags =  AmlAidlConversion::get_audio_output_flags_t(getContext().getFlags());
    bool isprimary = halflags == AUDIO_OUTPUT_FLAG_PRIMARY;
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle()  << ":mIsInput:" << mIsInput << "isprimary:" << isprimary;
    if (!mIsInput&&!isprimary) {
         ::android::status_t halstatus = mHWStreamOut->flush(mHWStreamOut);
         LOG(DEBUG) << __func__ <<  ":mHWStreamOut->flush:" << halstatus;
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->flush",halstatus,{ENOSYS});
    }
    return ::android::OK;
}

::android::status_t AmlStream::standby() {
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle() << ":mIsInput:" << mIsInput;
    if (!mIsInput) {
        ::android::status_t halstatus = mHWStreamOut->common.standby(&mHWStreamOut->common);
        LOG(DEBUG) << __func__ <<  ":mHWStreamOut->common.standby:" << halstatus;
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->common.standby",halstatus);
    }
    else {
        ::android::status_t halstatus = mHWStreamIn->common.standby(&mHWStreamIn->common);
        LOG(DEBUG) << __func__ <<  ":mHWStreamIn->common.standby:" << halstatus;
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamIn->common.standby",halstatus);
    }
    return ::android::OK;
}

void AmlStream::shutdown() {
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle() << ":mIsInput:" << mIsInput;
}

ndk::ScopedAStatus AmlStream::updateHwAvSyncId(int32_t in_hwAvSyncId) {
    LOG(DEBUG) << __func__ << ": id " << in_hwAvSyncId;
    AudioParameter param;
    param.addInt(String8(AudioParameter::keyStreamHwAvSync),in_hwAvSyncId);
    if (!mIsInput) {
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWStreamOut->common.set_parameters(&mHWStreamOut->common, param.toString().c_str()));
    } else {
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWStreamIn->common.set_parameters(&mHWStreamIn->common, param.toString().c_str()));
    }
}

::android::status_t AmlStream::refinePosition(StreamDescriptor::Position* Position) {
    // Since not all data is actually sent to the HAL, use the position maintained by Stream class
    // which accounts for all frames passed from / to the client.
    // StreamAlsa::refinePosition(Position);
    //LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle() << ":mIsInput:" << mIsInput;
    if (mIsInput) {
        int64_t halFrames, halTime;
        ::android::status_t halstatus = mHWStreamIn->get_capture_position(mHWStreamIn, &halFrames, &halTime);
        if (halstatus == ::android::OK) {
            Position->frames =  (long long)halFrames;
            Position->timeNs =  (long long)halTime;
        }
        //LOG(DEBUG) << __func__ << " iohand:" << getContext().getMixPortHandle() << " halstatus:" << halstatus << "2:Position->frames " << Position->frames << "Position->timeNs:" << Position->timeNs;
        return AmlAidlConversion::analyzeStatus("mHWStreamIn","mHWStreamIn->get_capture_position",halstatus,{ENOSYS});
    }else{
        audio_output_flags_t halflags =  AmlAidlConversion::get_audio_output_flags_t(getContext().getFlags());
        bool isprimary = halflags ==AUDIO_OUTPUT_FLAG_PRIMARY;
        //LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle() << "1:Position->frames " << Position->frames << "Position->timeNs:" << Position->timeNs << "isprimary" << isprimary;
        uint64_t frames = 0;
        timespec halTimeStamp = {0, 0};
        static const std::vector<int> ignoredErrors{EINVAL, EAGAIN, ENODATA, ENOSYS};
        ::android::status_t halstatus = mHWStreamOut->get_presentation_position(mHWStreamOut, &frames, &halTimeStamp);
        if (halstatus == ::android::OK) {
            Position->frames = (long long)frames;
            Position->timeNs =  (long long)(halTimeStamp.tv_sec * 1000000000LL) + (long long)halTimeStamp.tv_nsec;
        }
        //LOG(DEBUG) << __func__ << " iohand:" << getContext().getMixPortHandle() << " halstatus:" << halstatus << "2:Position->frames " << Position->frames << "Position->timeNs:" << Position->timeNs;
        return AmlAidlConversion::analyzeStatus("mHWStreamOut","mHWStreamOut->get_presentation_position",halstatus,ignoredErrors);
    }
    return ::android::OK;
}

ndk::ScopedAStatus AmlStream::setConnectedDevices(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices) {
    audio_output_flags_t halflags =  AmlAidlConversion::get_audio_output_flags_t(getContext().getFlags());
    bool isprimary = halflags == AUDIO_OUTPUT_FLAG_PRIMARY;
    LOG(DEBUG) << __func__ <<" iohand:" << getContext().getMixPortHandle()  << ":mIsInput:" << mIsInput << "isprimary:" << isprimary;
    mWorker->setIsConnected(!devices.empty());
    if (!mIsInput && isprimary) {
        mWorker->setIsConnected(true);
    }
    mConnectedDevices = devices;
    return ndk::ScopedAStatus::ok();
}

AmlStreamIn::AmlStreamIn(StreamContext&& context, const SinkMetadata& sinkMetadata,
                                 const std::vector<MicrophoneInfo>& microphones,audio_hw_device_t* HWDevice)
    : StreamIn(std::move(context), microphones),
      StreamSwitcher(&mContextInstance, sinkMetadata),
      StreamInHwGainHelper(&mContextInstance),
      mHWDevice(HWDevice) {}

bool AmlStreamIn::useStubStream(const AudioDevice& device) {
    static const bool kSimulateInput =
            GetBoolProperty("ro.boot.audio.tinyalsa.simulate_input", false);
    return kSimulateInput || device.type.type == AudioDeviceType::IN_TELEPHONY_RX ||
           device.type.type == AudioDeviceType::IN_FM_TUNER ||
           device.type.connection == AudioDeviceDescription::CONNECTION_BUS /*deprecated */ ||
           (device.type.type == AudioDeviceType::IN_BUS && device.type.connection.empty());
}

StreamSwitcher::DeviceSwitchBehavior AmlStreamIn::switchCurrentStream(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices) {
    LOG(DEBUG) << __func__;
    if (devices.size() > 1) {
        LOG(ERROR) << __func__ << ": primary stream can only be connected to one device, got: "
                   << devices.size();
        return DeviceSwitchBehavior::UNSUPPORTED_DEVICES;
    }
    if (devices.empty() || useStubStream(devices[0]) == isStubStream()) {
        return DeviceSwitchBehavior::USE_CURRENT_STREAM;
    }
    return DeviceSwitchBehavior::CREATE_NEW_STREAM;
}

std::unique_ptr<StreamCommonInterfaceEx> AmlStreamIn::createNewStream(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices,
        StreamContext* context, const Metadata& metadata) {
    if (devices.empty()) {
        LOG(FATAL) << __func__ << ": called with empty devices";  // see 'switchCurrentStream'
    }
    if (useStubStream(devices[0])) {
        return std::unique_ptr<StreamCommonInterfaceEx>(
                new InnerStreamWrapper<StreamStub>(context, metadata));
    }
    //structure hal config
    int32_t ioHandle = mContextInstance.getMixPortHandle();
    audio_devices_t halDevice;
    char halDeviceAddress[AUDIO_DEVICE_MAX_ADDRESS_LEN];
    aidl2legacy_AudioDevice_audio_device(devices[0], &halDevice,halDeviceAddress);
    audio_input_flags_t halflags =  AmlAidlConversion::get_audio_input_flags_t(mContextInstance.getFlags());
    audio_config_t halConfig;
    halConfig.sample_rate = mContextInstance.getSampleRate();
    halConfig.channel_mask = AmlAidlConversion::get_audio_channel_mask_t(mContextInstance.getChannelLayout(),true);
    halConfig.format = AmlAidlConversion::get_audio_format_t(mContextInstance.getFormat());
    halConfig.frame_count = mContextInstance.getBufferSizeInFrames();

    ::aidl::android::hardware::audio::common::SinkMetadata SinkMetadata = std::get<::aidl::android::hardware::audio::common::SinkMetadata>(metadata);
    audio_source_t halSource = AmlAidlConversion::get_audio_source_t(SinkMetadata.tracks[0].source);

    LOG(DEBUG) << __func__ << ": sample_rate " <<halConfig.sample_rate << "channel_mask:" << halConfig.channel_mask << "ioHandle" << ioHandle << " format" << halConfig.format << "halflags" << halflags << "halDevice:" << halDevice ;

     audio_stream_in_t* halStream;
    ::android::status_t halstatus = mHWDevice->open_input_stream(mHWDevice, ioHandle, halDevice, &halConfig,  &halStream, halflags,halDeviceAddress,halSource);
    if (halstatus != 0 && halstatus != -ENOSYS) {
        LOG(DEBUG) << __func__ <<  ": mHWDevice open_input_stream return status_t:" << halstatus;
    }
    mHWStreamIn = halStream;
    LOG(DEBUG) << __func__ <<  ": mHWDevice open_input_stream succeed";

    return std::unique_ptr<StreamCommonInterfaceEx>(
            new InnerStreamWrapper<AmlStream>(context, metadata,nullptr,halStream));
}

ndk::ScopedAStatus AmlStreamIn::getHwGain(std::vector<float>* _aidl_return) {
    if (isStubStream()) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return getHwGainImpl(_aidl_return);
}

ndk::ScopedAStatus AmlStreamIn::setHwGain(const std::vector<float>& in_channelGains) {
    if (isStubStream()) {
        LOG(DEBUG) << __func__ << ": gains " << ::android::internal::ToString(in_channelGains);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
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
            size_t actual_mics = AUDIO_MICROPHONE_MAX_COUNT;
            audio_microphone_characteristic_t mic_array[AUDIO_MICROPHONE_MAX_COUNT];
            ::android::status_t halstatus = mHWStreamIn->get_active_microphones(mHWStreamIn, &mic_array[0], &actual_mics);
            if (halstatus == 0) {
                result.reserve(actual_mics);
                for (size_t i = 0; i < actual_mics; ++i) {
                    MicrophoneDynamicInfo aidlDynamic;
                    MicrophoneInfo microphoneinfo ;
                    ::android::status_t status = legacy2aidl_audio_microphone_characteristic_t_MicrophoneInfos(mic_array[i],&microphoneinfo,&aidlDynamic);
                    if (status == ::android::OK) {
                        result.push_back(aidlDynamic);
                    }else{
                        LOG(ERROR) << __func__ << ": legacy2aidl_audio_microphone_characteristic_t_MicrophoneInfos fail status:" << status;
                    }
                }
            }else{
                LOG(ERROR) << __func__ << ": mHWStreamIn->get_active_microphones != NULL or get_active_microphones fail  halstatus:" << halstatus;
            }
        }
    }
    *_aidl_return = std::move(result);
    LOG(DEBUG) << __func__ << ": returning " << ::android::internal::ToString(*_aidl_return);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlStreamIn::setConnectedDevices(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices) {

    auto result = StreamSwitcher::setConnectedDevices(devices);
    if (result.isOk()) {
        if (mHWStreamIn == nullptr) {
            LOG(ERROR) << __func__ << ": mHWStreamIn == nullptr  StreamSwitcher::close() return EX_ILLEGAL_STATE" ;
            StreamSwitcher::close();
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }
    } else {
        if (mHWStreamIn != nullptr) {
            LOG(ERROR) << __func__ << ": StreamSwitcher::setConnectedDevices fail  close_input_stream";
            mHWDevice->close_input_stream(mHWDevice, mHWStreamIn);
        }
    }
    return result;
}

void AmlStreamIn::onClose(StreamDescriptor::State state){
    LOG(DEBUG) << __func__ <<" iohand:" << mContextInstance.getMixPortHandle();
    if (mHWDevice == nullptr || mHWStreamIn == nullptr) {
        LOG(DEBUG) << __func__ << ": unexpected: " << (mHWDevice == nullptr) << "mHWStreamIn :" << (mHWStreamIn == nullptr);
    }else{
        mHWDevice->close_input_stream(mHWDevice, mHWStreamIn);
    }
    defaultOnClose();
}

AmlStreamOut::AmlStreamOut(StreamContext&& context, const SourceMetadata& sourceMetadata,
                                   const std::optional<AudioOffloadInfo>& offloadInfo,audio_hw_device_t* HWDevice)
    : StreamOut(std::move(context), offloadInfo),
      StreamSwitcher(&mContextInstance, sourceMetadata),
      StreamOutHwVolumeHelper(&mContextInstance),
      mHWDevice(HWDevice) {}

bool AmlStreamOut::useStubStream(const AudioDevice& device) {
    static const bool kSimulateOutput =
            GetBoolProperty("ro.boot.audio.tinyalsa.ignore_output", false);
    return kSimulateOutput || device.type.type == AudioDeviceType::OUT_TELEPHONY_TX ||
           device.type.connection == AudioDeviceDescription::CONNECTION_BUS /*deprecated*/ ||
           (device.type.type == AudioDeviceType::OUT_BUS && device.type.connection.empty());
}

StreamSwitcher::DeviceSwitchBehavior AmlStreamOut::switchCurrentStream(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices) {
    LOG(DEBUG) << __func__;
    if (devices.size() > 1) {
        LOG(ERROR) << __func__ << ": primary stream can only be connected to one device, got: "
                   << devices.size();
        return DeviceSwitchBehavior::UNSUPPORTED_DEVICES;
    }
    if (devices.empty() || useStubStream(devices[0]) == isStubStream()) {
        return DeviceSwitchBehavior::USE_CURRENT_STREAM;
    }
    return DeviceSwitchBehavior::CREATE_NEW_STREAM;
}

std::unique_ptr<StreamCommonInterfaceEx> AmlStreamOut::createNewStream(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices,
        StreamContext* context, const Metadata& metadata) {
    if (devices.empty()) {
        LOG(FATAL) << __func__ << ": called with empty devices";  // see 'switchCurrentStream'
    }
    if (useStubStream(devices[0])) {
        return std::unique_ptr<StreamCommonInterfaceEx>(
                new InnerStreamWrapper<StreamStub>(context, metadata));
    }

    /*structure hal config*/
    int32_t ioHandle = mContextInstance.getMixPortHandle();

    audio_devices_t halDevice;
    char halDeviceAddress[AUDIO_DEVICE_MAX_ADDRESS_LEN];
    aidl2legacy_AudioDevice_audio_device(devices[0], &halDevice,halDeviceAddress);

    audio_output_flags_t halflags =  AmlAidlConversion::get_audio_output_flags_t(mContextInstance.getFlags());

    audio_config_t halConfig;
    halConfig.sample_rate = mContextInstance.getSampleRate();
    halConfig.channel_mask = AmlAidlConversion::get_audio_channel_mask_t(mContextInstance.getChannelLayout(),false);
    halConfig.format = AmlAidlConversion::get_audio_format_t(mContextInstance.getFormat());
    audio_offload_info_t offload_info = AUDIO_INFO_INITIALIZER ;
    if (mOffloadInfo.has_value()) {
        LOG(DEBUG) << __func__ << " mOffloadInfo.has_value ";
        offload_info =  AmlAidlConversion::get_audio_offload_info_t(mOffloadInfo.value());
    }
    halConfig.offload_info = offload_info;
    halConfig.frame_count = mContextInstance.getBufferSizeInFrames();

    LOG(DEBUG) << __func__ << ": sample_rate " <<halConfig.sample_rate << "channel_mask:" <<  halConfig.channel_mask << "ioHandle" << ioHandle << " format" << halConfig.format  << "halflags" << halflags << "halDevice:" << halDevice ;

    audio_stream_out_t* halStream;
    ::android::status_t halstatus = mHWDevice->open_output_stream(mHWDevice, ioHandle, halDevice, halflags, &halConfig,  &halStream, halDeviceAddress);
    if (halstatus != 0 && halstatus != -ENOSYS) {
        LOG(DEBUG) << __func__ <<  ": mHWDevice open_output_stream return status_t:" << halstatus;
    }
    mHWStreamOut = halStream;
    LOG(DEBUG) << __func__ <<  ": mHWDevice open_output_stream succeed";
    return std::unique_ptr<StreamCommonInterfaceEx>(
            new InnerStreamWrapper<AmlStream>(context, metadata,mHWStreamOut,nullptr));
}

ndk::ScopedAStatus AmlStreamOut::getHwVolume(std::vector<float>* _aidl_return) {
    if (isStubStream()) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return getHwVolumeImpl(_aidl_return);
}

ndk::ScopedAStatus AmlStreamOut::setHwVolume(const std::vector<float>& in_channelVolumes) {
    if (isStubStream()) {
        LOG(DEBUG) << __func__ << ": volumes " << ::android::internal::ToString(in_channelVolumes);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    RETURN_STATUS_IF_ERROR(setHwVolumeImpl(in_channelVolumes));
    auto currentVolumes = mHwVolumes;
    float left = 0, right = 0;
    if (in_channelVolumes.size() == 1) {
        left = right = in_channelVolumes[0];
    } else {
        left =  in_channelVolumes[0];
        right = in_channelVolumes[1];
    }
    LOG(DEBUG) << __func__ <<" iohand:" << mContextInstance.getMixPortHandle() << "left" << left << "right" << right;
    ::android::status_t halstatus = mHWStreamOut->set_volume(mHWStreamOut, left, right);
    if (halstatus != 0) {
        mHwVolumes = currentVolumes;
        return AmlAidlConversion::analyzeScopedAStatus("mHWStreamIn","mHWStreamIn->set_gain",halstatus, {ENOSYS});
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlStreamOut::updateMetadataCommon(const Metadata& metadata) {
    if (mHWStreamOut == nullptr) {
        LOG(ERROR) << __func__ << ": stream was closed";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    }

    ::aidl::android::hardware::audio::common::SourceMetadata SourceMetadata = std::get<::aidl::android::hardware::audio::common::SourceMetadata>(metadata);
     LOG(DEBUG) << __func__ <<" iohand:" << mContextInstance.getMixPortHandle() << "SourceMetadata" << SourceMetadata.toString();
    std::vector<playback_track_metadata_v7> halTracks;
    ::android::status_t status = AmlAidlConversion::sourceMetadataToHalV7(SourceMetadata,&halTracks);
    if (status == ::android::OK) {
        const source_metadata_v7_t halMetadata = {
           .track_count = halTracks.size(),
           .tracks = halTracks.data(),
        };
        if (halMetadata.track_count > 0) {
            LOG(DEBUG) << __func__ <<" iohand:" << mContextInstance.getMixPortHandle() <<  "track_count:"
                    << halMetadata.track_count <<"usage:" <<  halMetadata.tracks->base.usage << " content_type:" <<  halMetadata.tracks->base.content_type;
        }
        mHWStreamOut->update_source_metadata_v7(mHWStreamOut, &halMetadata);
    }
    return StreamSwitcher::updateMetadataCommon(metadata);
}

ndk::ScopedAStatus AmlStreamOut::setConnectedDevices(
        const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices) {
    if (!devices.empty()) {
        auto streamDataProcessor = mContextInstance.getStreamDataProcessor().lock();
        if (streamDataProcessor != nullptr) {
            streamDataProcessor->setAudioDevice(devices[0]);
        }
    }
    auto result = StreamSwitcher::setConnectedDevices(devices);
    if (result.isOk()) {
        if (mHWStreamOut == nullptr) {
            LOG(ERROR) << __func__ << ": mHWStreamOut == nullptr  StreamSwitcher::close() return EX_ILLEGAL_STATE" ;
            StreamSwitcher::close();
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }
    } else {
        if (mHWStreamOut != nullptr) {
            LOG(ERROR) << __func__ << ": StreamSwitcher::setConnectedDevices fail  close_output_stream" ;
            mHWDevice->close_output_stream(mHWDevice, mHWStreamOut);
        }
    }
    return result;
}

void AmlStreamOut::onClose(StreamDescriptor::State state){
     LOG(DEBUG) << __func__ <<" iohand:" << mContextInstance.getMixPortHandle();
    if (mHWDevice == nullptr || mHWStreamOut == nullptr) {
        LOG(DEBUG) << __func__ << ": unexpected: " << (mHWDevice == nullptr) << "mHWStreamIn :" << (mHWStreamOut == nullptr);
    } else {
        mHWDevice->close_output_stream(mHWDevice, mHWStreamOut);
    }
    defaultOnClose();
}

}  // namespace aidl::android::hardware::audio::core
