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

#define LOG_TAG "AHAL_AmlModule"
// You can enable VERBOSE logging as follows:
// adb shell setprop log.tag.AHAL_AmlModule V
#define LOG_NDEBUG 0
#include <vector>
#include <Utils.h>
#include <android-base/logging.h>
#include <utils/Log.h>
#include "core-impl/AmlModule.h"
#include "core-impl/AmlStream.h"
#include "core-impl/AmlTelephony.h"
#include "core-impl/AmlBluetooth.h"

#include <amlprimary/AmlAidlConversion.h>
#include <media/AidlConversionCppNdk.h>
#include <android/binder_auto_utils.h>
#include <android/binder_ibinder.h>
#include <android/binder_manager.h>

#include <aml_android_utils.h>
extern "C" {
#include <alsa_device_parser.h>
}
#include <chrono>
#include <unistd.h>
#include "SystemControlClient.h"

using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioOffloadInfo;
using aidl::android::media::audio::common::AudioPort;
using aidl::android::media::audio::common::AudioPortConfig;
using aidl::android::media::audio::common::MicrophoneInfo;
using aidl::android::media::audio::common::AudioMode;
using ::android::String8;
using ::android::AudioParameter;
using aidl::android::hardware::audio::common::hasMmapFlag;
using aidl::android::media::audio::common::AudioPortExt;
using aidl::android::media::audio::common::AudioFormatDescription;
using aidl::android::media::audio::common::AudioChannelLayout;
using aidl::android::media::audio::common::AudioProfile;
using aidl::android::media::audio::common::MicrophoneDynamicInfo;
using aidl::android::media::audio::common::AudioDeviceType;
using aidl::android::media::audio::common::AudioIoFlags;
using aidl::android::media::audio::common::AudioOutputFlags;
using aidl::android::hardware::audio::common::isBitPositionFlagSet;
using aidl::android::media::audio::common::Int;
using aidl::android::hardware::audio::common::getFrameSizeInBytes;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioFormatType;
using aidl::android::media::audio::common::PcmType;
using aidl::android::hardware::audio::core::IConfig;
using aidl::android::hardware::audio::core::SurroundSoundConfig;

namespace aidl::android::hardware::audio::core {

namespace {

inline bool hasDynamicChannelMasks(const std::vector<AudioChannelLayout>& channelMasks) {
    return channelMasks.empty() ||
           std::all_of(channelMasks.begin(), channelMasks.end(),
                       [](const auto& channelMask) { return channelMask == AudioChannelLayout{}; });
}

inline bool hasDynamicFormat(const AudioFormatDescription& format) {
    return format == AudioFormatDescription{};
}

inline bool hasDynamicSampleRates(const std::vector<int32_t>& sampleRates) {
    return sampleRates.empty() ||
           std::all_of(sampleRates.begin(), sampleRates.end(),
                       [](const auto& sampleRate) { return sampleRate == 0; });
}

inline bool isDynamicProfile(const AudioProfile& profile) {
    return hasDynamicFormat(profile.format) || hasDynamicChannelMasks(profile.channelMasks) ||
           hasDynamicSampleRates(profile.sampleRates);
}

bool hasDynamicProfilesOnly(const std::vector<AudioProfile>& profiles) {
    if (profiles.empty()) return true;
    return std::all_of(profiles.begin(), profiles.end(), isDynamicProfile);
}

bool findAudioProfile(const AudioPort& port, const AudioFormatDescription& format,
                      AudioProfile* profile) {
    if (auto profilesIt =
                find_if(port.profiles.begin(), port.profiles.end(),
                        [&format](const auto& profile) { return profile.format == format; });
        profilesIt != port.profiles.end()) {
        *profile = *profilesIt;
        return true;
    }
    return false;
}

bool isHdmiOutDevicePort(const AudioPort& audioPort) {
    // "hdmi"  "hdmi-arc" "hdmi-earc"
    return audioPort.ext.getTag() == AudioPortExt::Tag::device &&
           audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::OUT_DEVICE &&
           (audioPort.ext.get<AudioPortExt::Tag::device>().device.type.connection == AudioDeviceDescription::CONNECTION_HDMI ||
            audioPort.ext.get<AudioPortExt::Tag::device>().device.type.connection == AudioDeviceDescription::CONNECTION_HDMI_ARC ||
            audioPort.ext.get<AudioPortExt::Tag::device>().device.type.connection == AudioDeviceDescription::CONNECTION_HDMI_EARC);
}

inline bool isIECProfile(const AudioProfile& profile) {
    return AmlAidlConversion::get_audio_format_t(profile.format) == AUDIO_FORMAT_IEC61937;
}

bool hasIECProfiles(const std::vector<AudioProfile>& profiles) {
    if (profiles.empty()) return false;
    return std::any_of(profiles.begin(), profiles.end(), isIECProfile);
}

bool isInDevicePort(const AudioPort& audioPort) {
    return audioPort.ext.getTag() == AudioPortExt::Tag::device &&
        (audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_DEFAULT ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_ACCESSORY ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_AFE_PROXY ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_DEVICE ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_ECHO_REFERENCE ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_FM_TUNER  ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_HEADSET ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_MICROPHONE ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_MICROPHONE_BACK ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_SUBMIX ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_TV_TUNER  ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_DOCK ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_LOOPBACK ||
         audioPort.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_TELEPHONY_RX);
}

bool isUsbOutDevicePort(const AudioPort& audioPort) {
    return audioPort.ext.getTag() == AudioPortExt::Tag::device &&
           !isInDevicePort(audioPort) &&
           audioPort.ext.get<AudioPortExt::Tag::device>().device.type.connection == AudioDeviceDescription::CONNECTION_USB;
}

bool isTifInDevicePort(const  AudioDeviceDescription& description) {
    return description.type == AudioDeviceType::IN_TV_TUNER ||
           (description.type == AudioDeviceType::IN_DEVICE &&
            (description.connection == AudioDeviceDescription::CONNECTION_HDMI ||
              description.connection == AudioDeviceDescription::CONNECTION_HDMI_ARC ||
              description.connection == AudioDeviceDescription::CONNECTION_HDMI_EARC ||
              description.connection == AudioDeviceDescription::CONNECTION_ANALOG ||
              description.connection == AudioDeviceDescription::CONNECTION_SPDIF));
}

}  // namespace

// static
std::shared_ptr<Module> AmlModule::createInstance(Type type, std::unique_ptr<Configuration>&& config) {
    switch (type) {
        case Type::DEFAULT:
            //return ndk::SharedRefBase::make<ModulePrimary>(std::move(config));
            return ndk::SharedRefBase::make<AmlModule>(std::move(config));
        default:
            return Module::createInstance(type,std::move(config));
    }
}

void AmlModule::loadConfigService() {
    const std::string configFqn = std::string().append(IConfig::descriptor).append("/default");
    ndk::SpAIBinder mBinder = ndk::SpAIBinder(AServiceManager_waitForService(configFqn.c_str()));
    if (mBinder == nullptr) {
        LOG(ERROR) << "Failed to get service " << configFqn;
    } else {
        mConfig = IConfig::fromBinder(mBinder);
        auto tempConfig = std::make_unique<SurroundSoundConfig>();
        mConfig->getSurroundSoundConfig(tempConfig.get());
        mSurroundSoundConfig = std::move(tempConfig);
        LOG(DEBUG) << "Succeeded to get service " << configFqn << " mSurroundSoundConfig:" << mSurroundSoundConfig->toString();
    }
}

void AmlModule::loadModuleConfigInfo() {
        auto& ports = getConfig().ports;
        auto findAudioPortidByflags = [&ports](AudioIoFlags audioioflags,bool isDynamic){
            auto newportIt = std::find_if(ports.begin(), ports.end(),
                                [&audioioflags,isDynamic](auto& port) { return port.flags == audioioflags && hasDynamicProfilesOnly(port.profiles) == isDynamic; });
            return  newportIt == ports.end() ? -1 : newportIt->id;
        };
        AudioIoFlags tunnel_direct_flag =  AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask({AudioOutputFlags::DIRECT,AudioOutputFlags::HW_AV_SYNC}));
        AudioIoFlags direct_flag =  AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask(AudioOutputFlags::DIRECT));
        mHdmiTunnelDirectOutputPortid = findAudioPortidByflags(tunnel_direct_flag,true);
        mHdmiDirectOutputPortid = findAudioPortidByflags(direct_flag,true);
        auto BuiltInMicDeviceAudioPortIt = std::find_if(ports.begin(), ports.end(),
                                [](AudioPort& port) { return port.ext.getTag() == AudioPortExt::Tag::device &&
                                                                     port.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_MICROPHONE; });
        if (BuiltInMicDeviceAudioPortIt != ports.end()) {
            std::vector<AudioRoute*> routesToMixPorts = getAudioRoutesForAudioPortImpl(BuiltInMicDeviceAudioPortIt->id);
            std::set<int32_t> routableMixPortIds = getRoutableAudioPortIds(BuiltInMicDeviceAudioPortIt->id, &routesToMixPorts);
            if (routableMixPortIds.size() == 1) mBuiltInMicMixPortid = *routableMixPortIds.begin();
        }

        auto BtScoMicDeviceAudioPortIt = std::find_if(ports.begin(), ports.end(),
                                [](AudioPort& port) { return port.ext.getTag() == AudioPortExt::Tag::device &&
                                                             port.ext.get<AudioPortExt::Tag::device>().device.type.type == AudioDeviceType::IN_HEADSET &&
                                                             port.ext.get<AudioPortExt::Tag::device>().device.type.connection == AudioDeviceDescription::CONNECTION_BT_SCO; });
        if (BtScoMicDeviceAudioPortIt != ports.end()) {
            std::vector<AudioRoute*> routesToMixPorts = getAudioRoutesForAudioPortImpl(BtScoMicDeviceAudioPortIt->id);
            std::set<int32_t> routableMixPortIds = getRoutableAudioPortIds(BtScoMicDeviceAudioPortIt->id, &routesToMixPorts);
            if (routableMixPortIds.size() == 1) mBtScoMicMixPortid = *routableMixPortIds.begin();
        }

        LOG(DEBUG) << "mHdmiTunnelDirectOutputPortid:" << mHdmiTunnelDirectOutputPortid  << "mHdmiDirectOutputPortid:" << mHdmiDirectOutputPortid
                   << "mBuiltInMicMixPortid:"<< mBuiltInMicMixPortid << "mBtScoMicMixPortid:" << mBtScoMicMixPortid;
}

ndk::ScopedAStatus AmlModule::getTelephony(std::shared_ptr<ITelephony>* _aidl_return) {
    if (!mTelephony) {
        mTelephony = ndk::SharedRefBase::make<AmlTelephony>(mHWDevice);
    }
    *_aidl_return = mTelephony.getInstance();
    LOG(DEBUG) << __func__
               << ": returning instance of ITelephony: " << _aidl_return->get()->asBinder().get();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlModule::getBluetooth(std::shared_ptr<IBluetooth>* _aidl_return) {
    if (!mBluetooth) {
        mBluetooth = ndk::SharedRefBase::make<AmlBluetooth>(mHWDevice);
    }
    *_aidl_return = mBluetooth.getInstance();
    LOG(DEBUG) << __func__
               << ": returning instance of IBluetooth: " << _aidl_return->get()->asBinder().get();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlModule::openOutputStream(const OpenOutputStreamArguments& in_args,
                                            OpenOutputStreamReturn* _aidl_return) {
    if (in_args.bufferSizeFrames <= 0) {
        LOG(ERROR) << __func__ << ": non-positive buffer size " << in_args.bufferSizeFrames;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    AudioPort* port = nullptr;
    RETURN_STATUS_IF_ERROR(findPortIdForNewStream(in_args.portConfigId, &port));
    if (port->flags.getTag() != AudioIoFlags::Tag::output) {
         LOG(ERROR) << __func__ <<  ": port config id " << in_args.portConfigId
                  << " does not correspond to an output mix port";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    auto& configs = getConfig().portConfigs;
    auto portConfigIt = findById<AudioPortConfig>(configs, in_args.portConfigId);

    /*structure hal config*/
    int32_t ioHandle = portConfigIt->ext.get<AudioPortExt::mix>().handle;

    audio_devices_t halDevice = AUDIO_DEVICE_NONE;
    char halDeviceAddress[AUDIO_DEVICE_MAX_ADDRESS_LEN] = "";
    std::vector<::aidl::android::media::audio::common::AudioDevice> devices = Module::findConnectedDevices(in_args.portConfigId);
    if (!devices.empty()) {
        aidl2legacy_AudioDevice_audio_device(devices[0], &halDevice,halDeviceAddress);
    }
    audio_output_flags_t halflags =  AmlAidlConversion::get_audio_output_flags_t(portConfigIt->flags.value());
    audio_config_t halConfig;
    halConfig.sample_rate = portConfigIt->sampleRate.value().value;
    halConfig.channel_mask = AmlAidlConversion::get_audio_channel_mask_t(portConfigIt->channelMask.value(),false);
    halConfig.format = AmlAidlConversion::get_audio_format_t(portConfigIt->format.value());

    const std::optional<AudioOffloadInfo>& mOffloadInfo = in_args.offloadInfo;
    audio_offload_info_t offload_info = AUDIO_INFO_INITIALIZER ;
    if (mOffloadInfo.has_value()) {
        offload_info =  AmlAidlConversion::get_audio_offload_info_t(mOffloadInfo.value());
    }
    halConfig.offload_info = offload_info;
    halConfig.frame_count = in_args.bufferSizeFrames;

    if (halConfig.offload_info.usage == AUDIO_USAGE_UNKNOWN) {
        std::vector<playback_track_metadata_v7> halTracks;
        ::android::status_t status = AmlAidlConversion::sourceMetadataToHalV7(in_args.sourceMetadata, &halTracks);
        if (status == ::android::OK) {
            const source_metadata_v7_t halMetadata = {
               .track_count = halTracks.size(),
               .tracks = halTracks.data(),
            };
            if (halMetadata.track_count > 0) {
                LOG(DEBUG) << __func__ <<" ioHandle:" << ioHandle <<  " track_count:"
                           << halMetadata.track_count <<" usage:" <<  halMetadata.tracks->base.usage << " content_type:" <<  halMetadata.tracks->base.content_type;
            }
            if (halMetadata.tracks != nullptr && halMetadata.tracks->base.usage == AUDIO_USAGE_GAME) {
                halConfig.offload_info.usage = AUDIO_USAGE_GAME;
                LOG(DEBUG) << __func__ << " ioHandle:" << ioHandle << " offload_info.usage change from UNKNOWN to GAME";
            }
        }
    }

    audio_stream_out_t* HWStreamOut;
    ::android::status_t halstatus = mHWDevice->open_output_stream(mHWDevice, ioHandle, halDevice, halflags, &halConfig,  &HWStreamOut, halDeviceAddress);
    if (halstatus != 0 && halstatus != -ENOSYS) {
        LOG(ERROR) << __func__ <<  ": mHWDevice open_output_stream return status_t:" << halstatus;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    //Add lock operation mAmlOutStreams
    std::lock_guard guard(mOpenOutputMutex);
    if (mAmlOutStreams.count(ioHandle) != 0) {
        HWStreamOut = nullptr;
        LOG(ERROR) << __func__ << ":ioHandle: " << ioHandle << " has a stream opened on it";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    mAmlOutStreams.insert(std::pair{ioHandle, HWStreamOut});

    OpenOutputStreamArguments aml_in_args = in_args;
    size_t out_buffer_size = HWStreamOut->common.get_buffer_size(&HWStreamOut->common);
    const size_t frameSize = getFrameSizeInBytes(portConfigIt->format.value(), portConfigIt->channelMask.value());
    size_t AmlbufferSizeFrames = out_buffer_size/frameSize ;

    const int32_t nominalLatencyMs = getNominalLatencyMs(*portConfigIt);
    int32_t minimumStreamBufferSizeFrames = 0;
    if (!calculateBufferSizeFrames(
                portConfigIt->format.value(), nominalLatencyMs,
                portConfigIt->sampleRate.value().value, &minimumStreamBufferSizeFrames).isOk()) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    }
    if (minimumStreamBufferSizeFrames == aml_in_args.bufferSizeFrames) {
        aml_in_args.bufferSizeFrames = AmlbufferSizeFrames;
    }
    LOG(DEBUG) << __func__ << ":mHWDevice open_output_stream succeed ioHandle:" << ioHandle << ", out_buffer_size:" << out_buffer_size
                           << ",AmlbufferSizeFrames:" << AmlbufferSizeFrames << ",in_args.bufferSizeFrames:" << in_args.bufferSizeFrames
                           << ",minimumStreamBufferSizeFrames:" << minimumStreamBufferSizeFrames << ",aml_in_args.bufferSizeFrames:" << aml_in_args.bufferSizeFrames;
    auto result = Module::openOutputStream(aml_in_args,_aidl_return);
    erase_if(mAmlOutStreams, [ioHandle](const auto& pair) { return pair.first == ioHandle; });
    if (!result.isOk()) {
        LOG(ERROR) << __func__ << "Module::openOutputStream fail,closeOutputStream ioHandle: " << ioHandle;
        closeOutputStream(HWStreamOut,ioHandle);
    }
    return result;
}

ndk::ScopedAStatus AmlModule::openInputStream(const OpenInputStreamArguments& in_args,
                                           OpenInputStreamReturn* _aidl_return) {
    if (in_args.bufferSizeFrames <= 0) {
        LOG(ERROR) << __func__ << ": non-positive buffer size " << in_args.bufferSizeFrames;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    AudioPort* port = nullptr;
    RETURN_STATUS_IF_ERROR(findPortIdForNewStream(in_args.portConfigId, &port));
    if (port->flags.getTag() != AudioIoFlags::Tag::input) {
        LOG(ERROR) << __func__ << ": port config id " << in_args.portConfigId
                    << " does not correspond to an input mix port";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    auto& configs = getConfig().portConfigs;
    auto portConfigIt = findById<AudioPortConfig>(configs, in_args.portConfigId);
    //structure hal config
    int32_t ioHandle = portConfigIt->ext.get<AudioPortExt::mix>().handle;
    char halDeviceAddress[AUDIO_DEVICE_MAX_ADDRESS_LEN] = "";
    audio_devices_t halDevice = AUDIO_DEVICE_NONE;
    std::vector<::aidl::android::media::audio::common::AudioDevice> devices = Module::findConnectedDevices(in_args.portConfigId);
    if (!devices.empty()) {
        aidl2legacy_AudioDevice_audio_device(devices[0], &halDevice,halDeviceAddress);
    }
    audio_input_flags_t halflags =  AmlAidlConversion::get_audio_input_flags_t(portConfigIt->flags.value());
    audio_config_t halConfig;
    halConfig.sample_rate = portConfigIt->sampleRate.value().value;
    halConfig.channel_mask = AmlAidlConversion::get_audio_channel_mask_t(portConfigIt->channelMask.value(),true);
    halConfig.format = AmlAidlConversion::get_audio_format_t(portConfigIt->format.value());
    halConfig.frame_count = in_args.bufferSizeFrames;
    audio_source_t halSource = in_args.sinkMetadata.tracks.empty() ? AUDIO_SOURCE_DEFAULT :
                               AmlAidlConversion::get_audio_source_t(in_args.sinkMetadata.tracks[0].source);

    audio_stream_in_t* HWStreamIn;
    ::android::status_t halstatus = mHWDevice->open_input_stream(mHWDevice, ioHandle, halDevice, &halConfig,  &HWStreamIn, halflags,halDeviceAddress,halSource);
    if (halstatus != 0 && halstatus != -ENOSYS) {
        LOG(ERROR) << __func__ <<  ": mHWDevice open_input_stream return status_t:" << halstatus;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    //Add lock operation mAmlInStreams
    std::lock_guard guard(mOpenInputMutex);
    if (mAmlInStreams.count(ioHandle) != 0) {
        HWStreamIn = nullptr;
        LOG(ERROR) << __func__ << ":ioHandle: " << ioHandle << " has a stream opened on it";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    mAmlInStreams.insert(std::pair{ioHandle, HWStreamIn});

    OpenInputStreamArguments aml_in_args = in_args;
    size_t in_buffer_size = HWStreamIn->common.get_buffer_size(&HWStreamIn->common);
    const size_t frameSize = getFrameSizeInBytes(portConfigIt->format.value(), portConfigIt->channelMask.value());
    size_t AmlbufferSizeFrames = in_buffer_size/frameSize;

    const int32_t nominalLatencyMs = getNominalLatencyMs(*portConfigIt);
    int32_t minimumStreamBufferSizeFrames = 0;
    if (!calculateBufferSizeFrames(
            portConfigIt->format.value(), nominalLatencyMs,
            portConfigIt->sampleRate.value().value, &minimumStreamBufferSizeFrames).isOk()) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    }
    if (((int64_t)AmlbufferSizeFrames >= aml_in_args.bufferSizeFrames) && (minimumStreamBufferSizeFrames == aml_in_args.bufferSizeFrames)) {
        aml_in_args.bufferSizeFrames = AmlbufferSizeFrames;
    }
    LOG(DEBUG) << __func__ << ":mHWDevice open_input_stream succeed ioHandle:" << ioHandle << ", in_buffer_size:" << in_buffer_size
                           << ",AmlbufferSizeFrames:" << AmlbufferSizeFrames << ",in_args.bufferSizeFrames:" << in_args.bufferSizeFrames
                           << ",minimumStreamBufferSizeFrames:" << minimumStreamBufferSizeFrames << ",aml_in_args.bufferSizeFrames:" << aml_in_args.bufferSizeFrames;

    auto result = Module::openInputStream(aml_in_args,_aidl_return);
    erase_if(mAmlInStreams, [ioHandle](const auto& pair) { return pair.first == ioHandle; });
    if (!result.isOk()) {
        LOG(ERROR) << __func__ << "Module::openInputStream fail,closeOutputStream ioHandle: " << ioHandle;
        closeInputStream(HWStreamIn,ioHandle);
    }
    return result;
}

ndk::ScopedAStatus AmlModule::createInputStream(StreamContext&& context,
                                                    const SinkMetadata& sinkMetadata,
                                                    const std::vector<MicrophoneInfo>& microphones,
                                                    std::shared_ptr<StreamIn>* result) {
    int ioHandle = context.getMixPortHandle();
    if (auto it = mAmlInStreams.find(ioHandle); it != mAmlInStreams.end()) {
        audio_stream_in_t* HWStreamIn = it->second;
        return createStreamInstance<AmlStreamIn>(result, std::move(context), sinkMetadata, microphones,HWStreamIn,this);
    } else {
        LOG(ERROR) << __func__ << ":ioHandle: " << ioHandle << "mAmlInStreams not find return EX_ILLEGAL_ARGUMENT";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}

ndk::ScopedAStatus AmlModule::createOutputStream(
        StreamContext&& context, const SourceMetadata& sourceMetadata,
        const std::optional<AudioOffloadInfo>& offloadInfo, std::shared_ptr<StreamOut>* result) {
    int ioHandle = context.getMixPortHandle();
    if (auto it = mAmlOutStreams.find(ioHandle); it != mAmlOutStreams.end()) {
        audio_stream_out_t* HWStreamOut = it->second;
        return createStreamInstance<AmlStreamOut>(result, std::move(context), sourceMetadata,offloadInfo,HWStreamOut,this);
    } else {
        LOG(ERROR) << __func__ << ":ioHandle: " << ioHandle << "mAmlOutStreams not find return EX_ILLEGAL_ARGUMENT";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}

void AmlModule::closeOutputStream(audio_stream_out_t* stream,int ioHandle){
    LOG(DEBUG) << __func__ << ":  ioHandle:"<< ioHandle ;
    mHWDevice->close_output_stream(mHWDevice, stream);
}

void AmlModule::closeInputStream(audio_stream_in_t* stream,int ioHandle){
    LOG(DEBUG) << __func__ << ":  ioHandle:"<< ioHandle ;
    mHWDevice->close_input_stream(mHWDevice, stream);
}

int32_t AmlModule::getNominalLatencyMs(const AudioPortConfig& portConfig) {
    // 85 ms is chosen considering 4096 frames @ 48 kHz. This is the value which allows
    // the virtual Android device implementation to pass CTS. Hardware implementations
    // should have significantly lower latency.
    LOG(VERBOSE) << __func__ << "AudioPortConfig:" << portConfig.toString();
    int32_t kLatencyMs = 40;//Temporary use 40ms
    if (portConfig.flags.has_value() && hasMmapFlag(portConfig.flags.value())) {
        LOG(VERBOSE) << __func__ << "mmap Temporary use 10ms for vts pass: buffersize must be no less than request";
        kLatencyMs = 10;
    }
    if (portConfig.flags.has_value() && (portConfig.flags.value().getTag() == ::aidl::android::media::audio::common::AudioIoFlags::input)) {
        LOG(VERBOSE) << __func__ << "input use 20ms ";
        kLatencyMs = 20;
    }
    return kLatencyMs;
}

ndk::ScopedAStatus AmlModule::calculateBufferSizeFrames(
        const ::aidl::android::media::audio::common::AudioFormatDescription &format,
        int32_t latencyMs, int32_t sampleRateHz, int32_t *bufferSizeFrames) {
    if (latencyMs == 20) { //for input ,latencyMs is 20
        //use getInputBufferSizeFrames cover calculateBufferSizeFrames for input
        audio_config_t halConfig;
        halConfig.sample_rate = sampleRateHz;
        halConfig.channel_mask = AUDIO_CHANNEL_IN_MONO;
        halConfig.format = halConfig.format = AmlAidlConversion::get_audio_format_t(format);
        *bufferSizeFrames = getInputBufferSizeFrames(halConfig);
        LOG(DEBUG) << __func__ << ": minimumStreamBufferSizeFrames use getInputBufferSizeFrames for input : " << *bufferSizeFrames;
    } else {
        *bufferSizeFrames = 128;//Temporarily use the fake bufferSizeFrames:128 and reset the real bufferSizeFrames in the openoutputstream
    }
    return ndk::ScopedAStatus::ok();
}

size_t AmlModule::getInputBufferSizeFrames(audio_config_t halConfig){
    int channel_count = audio_channel_count_from_in_mask(halConfig.channel_mask);
    uint32_t req_format = audio_bytes_per_sample(halConfig.format);
    size_t size = mHWDevice->get_input_buffer_size(mHWDevice, &halConfig);
    if (channel_count == 0 || req_format ==0) {
        LOG(ERROR) << __func__ << "channel_count == 0: " << (channel_count == 0) << " or req_format ==0 :" << (req_format ==0);
        return 0;
    }
    return size/channel_count/req_format;
}

void AmlModule::loadAmlAudiohal() {
    audio_hw_device_t* halDevice = nullptr;
    ::android::status_t halStatus = loadAudioInterface(AUDIO_HARDWARE_MODULE_ID_PRIMARY, &halDevice);
    if (halStatus == 0 && halDevice != nullptr) {
        LOG(DEBUG) << __func__ << ": loadAudioInterface audio.primary.amlogic.so success";
        mHWDevice = halDevice;
    } else {
        LOG_ALWAYS_FATAL("%s: CRITICAL FATAL - loadAudioInterface audio.primary.amlogic.so failed, halStatus: %d",
                         __func__, halStatus);
    }
}

bool AmlModule::waitForAlsaDevice() {
    if (alsa_device_get_card_index() >= 0) {
        LOG(DEBUG) << "ALSA card already ready, skip polling";
        return true;
    }

    LOG(DEBUG) << "ALSA card not ready, polling /proc/asound/cards for up to 5s...";

    auto start = std::chrono::steady_clock::now();
    const int totalTimeoutMs = 5000;
    const int checkIntervalMs = 200;

    while (true) {
        if (alsa_device_get_card_index() >= 0) {
            LOG(DEBUG) << "ALSA card found after polling";
            return true;
        }

        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
        if (elapsed >= totalTimeoutMs) {
            LOG(ERROR) << "Timeout waiting for ALSA card after 5s";
            return false;
        }

        usleep(checkIntervalMs * 1000);
    }
}

int AmlModule::loadAudioInterface(const char* if_name, audio_hw_device_t** dev) {
    const hw_module_t* mod;
    int rc;

    rc = hw_get_module_by_class(AUDIO_HARDWARE_MODULE_ID, if_name, &mod);
    if (rc) {
        LOG_ALWAYS_FATAL("%s: CRITICAL FATAL - couldn't load audio hw module %s.%s, rc: %d (%s)",
                         __func__, AUDIO_HARDWARE_MODULE_ID, if_name, rc, strerror(-rc));
        goto out;
    }
    rc = audio_hw_device_open(mod, dev);
    if (rc) {
        LOG_ALWAYS_FATAL("%s: CRITICAL FATAL - couldn't open audio hw device in %s.%s, rc: %d (%s)",
                         __func__, AUDIO_HARDWARE_MODULE_ID, if_name, rc, strerror(-rc));
        goto out;
    }
    if ((*dev)->common.version < AUDIO_DEVICE_API_VERSION_MIN) {
        LOG_ALWAYS_FATAL("%s: CRITICAL FATAL - wrong audio hw device version 0x%04x (expected min: 0x%04x)",
                         __func__, (*dev)->common.version, AUDIO_DEVICE_API_VERSION_MIN);
        rc = -EINVAL;
        audio_hw_device_close(*dev);
        goto out;
    }
    return ::android::OK;

  out:
    *dev = NULL;
    return rc;
}

ndk::ScopedAStatus AmlModule::setMasterVolume(float in_volume) {
    Module::setMasterVolume(in_volume);

    if (mHWDevice == nullptr || mHWDevice->set_master_volume == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << "or mHWDevice->set_master_volume == nullptr :" << (mHWDevice->set_master_volume == nullptr);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_master_volume", mHWDevice->set_master_volume(mHWDevice, in_volume),
                           {ENOSYS} /*ignore*/);
}

ndk::ScopedAStatus AmlModule::getMasterVolume(float* _aidl_return) {
    Module::getMasterVolume(_aidl_return);

    if (mHWDevice == nullptr || mHWDevice->get_master_volume == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << "or mHWDevice->get_master_volume == nullptr :" << (mHWDevice->get_master_volume == nullptr);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","get_master_volume", mHWDevice->get_master_volume(mHWDevice, _aidl_return),
                                 {ENOSYS} /*ignore*/);
}

ndk::ScopedAStatus AmlModule::setMasterMute(bool in_mute) {
    Module::setMasterMute(in_mute);
    if (mHWDevice == nullptr || mHWDevice->set_master_mute == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << "or mHWDevice->set_master_mute == nullptr :" << (mHWDevice->set_master_mute == nullptr);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_master_mute", mHWDevice->set_master_mute(mHWDevice, in_mute),
                                 {ENOSYS} /*ignore*/);
}

ndk::ScopedAStatus AmlModule::getMasterMute(bool* _aidl_return) {
    Module::getMasterMute(_aidl_return);
    if (mHWDevice == nullptr || mHWDevice->get_master_mute == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << "or mHWDevice->get_master_mute == nullptr :" << (mHWDevice->get_master_mute == nullptr);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","get_master_mute", mHWDevice->get_master_mute(mHWDevice, _aidl_return),
                                 {ENOSYS} /*ignore*/);
}

ndk::ScopedAStatus AmlModule::setMicMute(bool in_mute) {
    Module::setMicMute(in_mute);
    if (mHWDevice == nullptr || mHWDevice->set_mic_mute == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << "or mHWDevice->set_mic_mute == nullptr :" << (mHWDevice->set_mic_mute == nullptr);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_mic_mute", mHWDevice->set_mic_mute(mHWDevice, in_mute),
                                 {ENOSYS} /*ignore*/);
}

ndk::ScopedAStatus AmlModule::getMicMute(bool* _aidl_return) {
    Module::getMicMute(_aidl_return);
    if (mHWDevice == nullptr || mHWDevice->get_mic_mute == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << "or mHWDevice->get_mic_mute == nullptr :" << (mHWDevice->get_mic_mute == nullptr);
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","get_mic_mute", mHWDevice->get_mic_mute(mHWDevice, _aidl_return),
                                 {ENOSYS} /*ignore*/);
}

ndk::ScopedAStatus AmlModule::updateScreenState(bool in_isTurnedOn) {
    Module::updateScreenState(in_isTurnedOn);
    AudioParameter param;
    param.add(String8(AudioParameter::keyScreenState), String8(in_isTurnedOn ? AudioParameter::valueOn : AudioParameter::valueOff));
    LOG(VERBOSE) << __func__ << "param: " << param.toString();
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
}

ndk::ScopedAStatus AmlModule::updateScreenRotation(ScreenRotation in_rotation) {
    Module::updateScreenRotation(in_rotation);
    AudioParameter param;
    param.addInt(String8(AudioParameter::keyScreenRotation), int(in_rotation) * 90);
    LOG(VERBOSE) << __func__ << "param: " << param.toString();
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
}

ndk::ScopedAStatus AmlModule::generateHwAvSyncId(int32_t* _aidl_return) {
    LOG(DEBUG) << __func__ << ": generateHwAvSyncId";
    String8 paramsAndValues;
    char* halkeyValues = mHWDevice->get_parameters(mHWDevice, AudioParameter::keyHwAvSync);
    if (halkeyValues != NULL) {
        String8 halname(AudioParameter::keyHwAvSync);
        paramsAndValues = halkeyValues;
        free(halkeyValues);
        AudioParameter param(paramsAndValues);
        return AmlAidlConversion::getHalStatusToResult(param.getInt(halname,* _aidl_return));
    } else {
        paramsAndValues.clear();
    }
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

// must sync AML_AUDIO_TIMESTRETCH_SPEED_MIN and AML_AUDIO_TIMESTRETCH_SPEED_MAX from aml_audio_speed_manager.h
const AmlModule::SupportedPlaybackRateFactors AmlModule::kSupportedPlaybackRateFactors = {
        .minSpeed = 0.01f,
        .maxSpeed = 4.0f,
        .minPitch = 1.0f,
        .maxPitch = 1.0f,
};

ndk::ScopedAStatus AmlModule::getSupportedPlaybackRateFactors(
        SupportedPlaybackRateFactors* _aidl_return) {
    *_aidl_return = kSupportedPlaybackRateFactors;
    LOG(DEBUG) << __func__ << ": _aidl_return: Speed:" << _aidl_return->minSpeed << " - " << _aidl_return->maxSpeed
                           << ", Pitch:" << _aidl_return->minPitch << " - " << _aidl_return->maxPitch;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlModule::setAudioPatch(const AudioPatch& in_requested, AudioPatch* _aidl_return) {
    bool isUpdatePatch = false;
    auto& patches = getConfig().patches;
    auto existing = patches.end();
    std::set<int32_t> oldsourcePortConfigIds;
    std::set<int32_t> oldsinkPortConfigIds;

    if (in_requested.id != 0) {
        existing = findById<AudioPatch>(patches, in_requested.id);
        if (existing != patches.end()) {
            isUpdatePatch = true;
            oldsourcePortConfigIds = std::set<int32_t>(existing->sourcePortConfigIds.begin(), existing->sourcePortConfigIds.end());
            oldsinkPortConfigIds = std::set<int32_t>(existing->sinkPortConfigIds.begin(), existing->sinkPortConfigIds.end());
        }
    }

    auto result = Module::setAudioPatch(in_requested,_aidl_return);
    auto& configs = getConfig().portConfigs;
    std::vector<int32_t> missingIds;
    if (result.isOk()) {
        auto sources = selectByIds<AudioPortConfig>(configs, in_requested.sourcePortConfigIds, &missingIds);
        std::unique_ptr<audio_port_config[]> halSources;
        if (::android::status_t status = AmlAidlConversion::audioPortConfigsToHal(sources,&halSources,true); status != ::android::OK) {
            LOG(ERROR) << __func__ << ": sources  audioPortConfigsToHal fail"
                   << ::android::internal::ToString(missingIds);
            Module::resetAudioPatch(_aidl_return->id);
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        auto sinks = selectByIds<AudioPortConfig>(configs, in_requested.sinkPortConfigIds, &missingIds);
        std::unique_ptr<audio_port_config[]> halSinks;
        if (::android::status_t status = AmlAidlConversion::audioPortConfigsToHal(sinks,&halSinks,false); status != ::android::OK) {
            LOG(ERROR) << __func__ << ": sinks audioPortConfigsToHal fail: "
                   << ::android::internal::ToString(missingIds);
            Module::resetAudioPatch(_aidl_return->id);
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        if (isUpdatePatch && !sources.empty() && sources[0]->ext.getTag() == AudioPortExt::device) {
            std::set<int32_t> newsourcePortConfigIds(_aidl_return->sourcePortConfigIds.begin(), _aidl_return->sourcePortConfigIds.end());
            std::set<int32_t> newsinkPortConfigIds(_aidl_return->sinkPortConfigIds.begin(), _aidl_return->sinkPortConfigIds.end());
            if (oldsourcePortConfigIds == newsourcePortConfigIds && oldsinkPortConfigIds == newsinkPortConfigIds) {
                LOG(DEBUG) << __func__ << ":is same audiopatch return,existing patch :" << existing->toString() << ",_aidl_return:"<< _aidl_return->toString();
                return result;
            }
            LOG(DEBUG) << __func__ << ":is update audiopatch mHWDevice release_audio_patch first, patch id:" << in_requested.id;
            if (mHalBypassPatchIds.find(in_requested.id) != mHalBypassPatchIds.end()) {
                mHalBypassPatchIds.erase(in_requested.id);
                ::android::status_t halstatus = mHWDevice->release_audio_patch(mHWDevice, static_cast<audio_patch_handle_t>(AML_HAL_INVALID_PATCH_HANDLE));
            } else {
                ::android::status_t halstatus = mHWDevice->release_audio_patch(mHWDevice, static_cast<audio_patch_handle_t>(in_requested.id));
            }
        }
        audio_patch_handle_t halPatchHandle = _aidl_return->id;
        ::android::status_t halstatus = 0;
        if (mIsConnectingOutputDevice) {
            halPatchHandle = AML_HAL_INVALID_PATCH_HANDLE;
        } else {
            LOG(DEBUG) << __func__ << ":mHWDevice->create_audio_patch," << "patch id:" << halPatchHandle;
            halstatus = mHWDevice->create_audio_patch(mHWDevice, sources.size(), &halSources[0], sinks.size(), &halSinks[0], &halPatchHandle);
            if (halstatus != 0) {
                LOG(ERROR) << __func__ << ": mHWDevice->create_audio_patchl fail halstatus: Module::resetAudioPatch _aidl_return->id" << _aidl_return->id;
                Module::resetAudioPatch(_aidl_return->id);
            }
        }
        if (halPatchHandle == AML_HAL_INVALID_PATCH_HANDLE) {
            LOG(DEBUG) << __func__ << ":  mHWDevice->create_audio_patch" << "patch id:" << halPatchHandle << "_aidl_return->id:" << _aidl_return->id;
            mHalBypassPatchIds.insert(_aidl_return->id);
        }

        if (!sources.empty() && !sinks.empty() && sources[0]->ext.getTag() == AudioPortExt::device && sinks[0]->ext.getTag() == AudioPortExt::device && sources[0]->gain.has_value()) {
            halstatus = mHWDevice->set_audio_port_config(mHWDevice, &halSources[0]);
            if (halstatus != 0 ) {
                LOG(DEBUG) << __func__ <<  ": mHWDevice set_audio_port_config fail:" << halstatus;
            }
        }

        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","create_audio_patch", halstatus);
    }
    return result;
}

ndk::ScopedAStatus AmlModule::resetAudioPatch(int32_t in_patchId) {
    LOG(DEBUG) << __func__ << ":in_patchId:" << in_patchId;
    auto result = Module::resetAudioPatch(in_patchId);
    if (result.isOk()) {
        if (mHalBypassPatchIds.find(in_patchId) != mHalBypassPatchIds.end()) {
            mHalBypassPatchIds.erase(in_patchId);
            in_patchId = AML_HAL_INVALID_PATCH_HANDLE;
            return ndk::ScopedAStatus::ok();
        }
        ::android::status_t halstatus = mHWDevice->release_audio_patch(mHWDevice, static_cast<audio_patch_handle_t>(in_patchId));
        if (halstatus == -ENOSYS) {
             LOG(DEBUG) << __func__ << ":hal already  release_audio_patch return ok";
            return ndk::ScopedAStatus::ok();
        }
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","release_audio_patch", halstatus);
    }
    return result;
}

ndk::ScopedAStatus AmlModule::updateAudioMode(AudioMode in_mode) {
    auto result = Module::updateAudioMode(in_mode);
    if (result.isOk()) {
        audio_mode_t halmode = AmlAidlConversion::get_audio_mode_t(in_mode);
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_mode", mHWDevice->set_mode(mHWDevice,halmode));
    }
    return result;
}


ndk::ScopedAStatus AmlModule::setAudioPortConfig(const AudioPortConfig& in_requested,
                                              AudioPortConfig* out_suggested, bool* _aidl_return) {
    AudioPortConfig aml_suggested = in_requested;
    LOG(DEBUG) << __func__ << " in_requested:" << in_requested.toString();

    auto fillConfig = [this,&aml_suggested](const AudioPort& port, AudioPortConfig* config) {
        if (port.ext.getTag() == AudioPortExt::device) {
            for (const auto& profile : port.profiles) {
                if (aml_suggested.format == profile.format) {
                    config->format = profile.format;
                    if (!profile.channelMasks.empty()) {
                        config->channelMask = *profile.channelMasks.begin();
                    }
                    if (!profile.sampleRates.empty()) {
                        config->sampleRate = Int{.value = *profile.sampleRates.begin()};
                    }
                    config->flags = port.flags;
                    config->ext = port.ext;
                    LOG(DEBUG) << __func__ << "use profile" << " profile:" << profile.toString();
                    return true;
                }
            }
        }
        return generateDefaultPortConfig(port, config);
    };

    const bool isInput = in_requested.flags.has_value() &&
                         in_requested.flags->getTag() == AudioIoFlags::Tag::input;
    if (in_requested.format.has_value() && in_requested.channelMask.has_value()
        && in_requested.sampleRate.has_value() && in_requested.ext.getTag() == AudioPortExt::Tag::mix && isInput) {
        if (in_requested.portId == 0) {
            LOG(ERROR) << __func__ << ": requested port config does not specify portId";
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        auto& ports = getConfig().ports;
        auto portIt = findById<AudioPort>(ports, in_requested.portId);
        if (portIt == ports.end()) {
            LOG(ERROR) << __func__ << ": requested port config points to non-existent portId " << in_requested.portId;
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        if (mBuiltInMicMixPortid != -1 && mBuiltInMicMixPortid == portIt->id) {
            String8 builtinmic_alsa_dev_id_Config("builtinmic_alsa_dev_id_Config");
            char* halkeyValues = mHWDevice->get_parameters(mHWDevice, builtinmic_alsa_dev_id_Config.c_str());
            if (halkeyValues != NULL) {
                String8 keyvalues(halkeyValues);
                free(halkeyValues);
                AudioParameter Parakeyvalues(keyvalues);
                int reconfig;
                Parakeyvalues.getInt(builtinmic_alsa_dev_id_Config,reconfig);
                LOG(DEBUG) << __func__ << ":reconfig:" << reconfig;
                if (reconfig == 1 && (AmlAidlConversion::get_audio_format_t(in_requested.format.value()) != AUDIO_FORMAT_PCM_16_BIT ||
                                      AmlAidlConversion::get_audio_channel_mask_t(in_requested.channelMask.value(), true) != AUDIO_CHANNEL_IN_STEREO ||
                                      in_requested.sampleRate.value().value != 48000)) {
                    aml_suggested.format = AudioFormatDescription{.type = AudioFormatType::PCM, .pcm = PcmType::INT_16_BIT};
                    aml_suggested.channelMask = AudioChannelLayout::make<AudioChannelLayout::layoutMask>(AudioChannelLayout::LAYOUT_STEREO);
                    aml_suggested.sampleRate = Int{.value = 48000};
                    auto result = Module::setAudioPortConfigImpl(aml_suggested, fillConfig, out_suggested, _aidl_return);
                    LOG(DEBUG) << __func__ << ": built-in mic is not support request profile,use out_suggested config:" << out_suggested->toString();
                    return result;
                }
            }
        }

        if (mBtScoMicMixPortid != -1 && mBtScoMicMixPortid == portIt->id) {
            char* halkeyValues = mHWDevice->get_parameters(mHWDevice, AudioParameter::keyBtScoWb);
            if (halkeyValues != NULL) {
                String8 keyvalues(halkeyValues);
                free(halkeyValues);
                AudioParameter Parakeyvalues(keyvalues);
                String8 bt_wbs_value;
                Parakeyvalues.get(String8(AudioParameter::keyBtScoWb),bt_wbs_value);
                LOG(DEBUG) << __func__ << ":bt_wbs=" << bt_wbs_value;
                if (bt_wbs_value == "on" && in_requested.sampleRate.value().value != 16000) {
                    aml_suggested.sampleRate = Int{.value = 16000};
                    auto result = Module::setAudioPortConfigImpl(aml_suggested, fillConfig, out_suggested, _aidl_return);
                    LOG(DEBUG) << __func__ << ":bt_wbs=on use out_suggested config:" << out_suggested->toString();
                    return result;
                }
                if (bt_wbs_value =="off" && in_requested.sampleRate.value().value != 8000) {
                    aml_suggested.sampleRate = Int{.value = 8000};
                    auto result = Module::setAudioPortConfigImpl(aml_suggested, fillConfig, out_suggested, _aidl_return);
                    LOG(DEBUG) << __func__ << ":bt_wbs=off use out_suggested config:" << out_suggested->toString();
                    return result;
                }
            }
        }
    }

    if (!in_requested.format.has_value() && !in_requested.channelMask.has_value()
        && !in_requested.sampleRate.has_value() && in_requested.ext.getTag() == AudioPortExt::Tag::mix
        && in_requested.flags.has_value() && in_requested.id == 0) {
        if (in_requested.portId == 0) {
            LOG(ERROR) << __func__ << ": requested port config does not specify portId";
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        if (mRetryportIds.find(in_requested.portId) != mRetryportIds.end()) {
            mRetryportIds.erase(in_requested.portId);
            AudioIoFlags tunnel_direct_flag =  AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask({AudioOutputFlags::DIRECT,AudioOutputFlags::HW_AV_SYNC}));
            AudioIoFlags direct_flag =  AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask(AudioOutputFlags::DIRECT));
            if (in_requested.flags == tunnel_direct_flag && mHdmiTunnelDirectOutputPortid != -1) {
                aml_suggested.portId = mHdmiTunnelDirectOutputPortid;
            }
            if (in_requested.flags == direct_flag && mHdmiDirectOutputPortid != -1) {
                aml_suggested.portId = mHdmiDirectOutputPortid;
            }
            auto& ports = getConfig().ports;
            auto portIt = findById<AudioPort>(ports, aml_suggested.portId);
            if (portIt == ports.end()) {
                LOG(ERROR) << __func__ << ": requested port config points to non-existent portId " << in_requested.portId;
                return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
            }
            for (const auto& profile : portIt->profiles) {
                if (isDynamicProfile(profile)) continue;
                aml_suggested.format = profile.format;
                if (!profile.channelMasks.empty()) {
                    aml_suggested.channelMask = *profile.channelMasks.begin();
                }
                if (!profile.sampleRates.empty()) {
                    aml_suggested.sampleRate = Int{.value = *profile.sampleRates.begin()};
                }
                break;
            }
            LOG(DEBUG) << __func__ << " use aml_suggested:" << aml_suggested.toString();
        } else {
            mRetryportIds.insert(in_requested.portId);
            aml_suggested.format = AudioFormatDescription{};
            aml_suggested.channelMask = AudioChannelLayout{};
            aml_suggested.sampleRate = Int{.value = 0};
            *out_suggested = aml_suggested;
            *_aidl_return = false;
            LOG(DEBUG) << __func__ << "Waiting for fw to retry,out_suggested:" << out_suggested->toString();
            return ndk::ScopedAStatus::ok();
        }
    }

    if (in_requested.ext.getTag() == AudioPortExt::Tag::device && in_requested.id != 0) {
        auto& configs = getConfig().portConfigs;
        auto existing = configs.end();

        if (existing = findById<AudioPortConfig>(configs, in_requested.id);
            existing == configs.end()) {
            LOG(ERROR) << __func__ << ": existing port config id "<< in_requested.id << " not found";
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        const int portId = existing != configs.end() ? existing->portId : in_requested.portId;
        if (portId == 0) {
            LOG(ERROR) << __func__ << ": requested port config does not specify portId";
          return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        auto& ports = getConfig().ports;
        auto portIt = findById<AudioPort>(ports, portId);
        if (portIt == ports.end()) {
            LOG(ERROR) << __func__ << ": requested port config points to non-existent portId " << portId;
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        AudioProfile portProfile;
        if (in_requested.format.has_value() && existing->format != in_requested.format && findAudioProfile(*portIt, in_requested.format.value(), &portProfile)) {
            if (mRetryportIds.find(in_requested.portId) == mRetryportIds.end()) {
                mRetryportIds.insert(in_requested.portId);
                *out_suggested = *existing;
                out_suggested->format = portProfile.format;
                if (!portProfile.channelMasks.empty()) {
                    out_suggested->channelMask = *portProfile.channelMasks.begin();
                }
                if (!portProfile.sampleRates.empty()) {
                    out_suggested->sampleRate = Int{.value = *portProfile.sampleRates.begin()};
                }
                LOG(DEBUG) << __func__ << " return out_suggested :" << out_suggested->toString();
                return ndk::ScopedAStatus::ok();
            } else {
                mRetryportIds.erase(in_requested.portId);
            }
        }
    }

    auto result = Module::setAudioPortConfigImpl(aml_suggested, fillConfig, out_suggested, _aidl_return);

    if (result.isOk() && in_requested.gain.has_value() &&  in_requested.ext.getTag() == AudioPortExt::Tag::device) {
        struct audio_port_config halPortConfig = {};
        ::android::status_t status = AmlAidlConversion::get_audio_port_config(*out_suggested, &halPortConfig);
        if (status == ::android::OK) {
            ::android::status_t halstatus = mHWDevice->set_audio_port_config(mHWDevice, &halPortConfig);
            if (halstatus != 0 ) {
                LOG(DEBUG) << __func__ <<  ": mHWDevice set_audio_port_config fail:" << halstatus;
            }
        } else {
            LOG(ERROR) << __func__ <<  ": AmlAidlConversion::get_audio_port_config fail:" << status;
        }
    }

    return result;
}

void AmlModule::onExternalDeviceConnectionChanged(
        const ::aidl::android::media::audio::common::AudioPort& audioPort ,
        bool connected ) {
    if (connected) {
        return ;
    }

    if (mHWDevice == nullptr || mHWDevice->set_device_connected_state_v7 == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << " or mHWDevice->set_device_connected_state_v7 == nullptr :" << (mHWDevice->set_device_connected_state_v7 == nullptr);
        return;
    }
    audio_port_v7 halPort;
    ::android::status_t status =  AmlAidlConversion::get_audio_port_v7(audioPort,halPort);
    if (status == ::android::OK) {
       ::android::status_t halstatus = mHWDevice->set_device_connected_state_v7(mHWDevice, &halPort, connected);
        LOG(DEBUG) << __func__ << ":set_device_connected_state_v7 halstatus:" << halstatus
                   << ", audioPort id:" << audioPort.id << ", name:" << audioPort.name;
    } else {
        LOG(ERROR) << __func__ << ":AmlAidlConversion::get_audio_port_v7 fail status:" << status
                   << ", audioPort id:" << audioPort.id << ", name:" << audioPort.name;
    }
}

std::vector<MicrophoneInfo> AmlModule::getMicrophoneInfos() {
    std::vector<MicrophoneInfo> result;
    Configuration& config = getConfig();
    for (const AudioPort& port : config.ports) {
        if (port.ext.getTag() == AudioPortExt::Tag::device) {
            const auto& device = port.ext.get<AudioPortExt::Tag::device>().device;
            const AudioDeviceType deviceType = device.type.type;
            if (deviceType == AudioDeviceType::IN_MICROPHONE) {
                result.push_back(MicrophoneInfo{
                        .id = "Builtin_Mic_Left",
                        .device = device,
                        .location = ::aidl::android::media::audio::common::MicrophoneInfo::Location::MAINBODY,
                        .group = 0,
                        .indexInTheGroup = 0,
                        .sensitivity = MicrophoneInfo::Sensitivity{
                            .leveldBFS = -37.0f,
                            .maxSpldB = 132.5f,
                            .minSpldB = 28.5f,
                        },
                        .directionality = ::aidl::android::media::audio::common::MicrophoneInfo::Directionality::OMNI,
                });
                result.push_back(MicrophoneInfo{
                        .id = "Builtin_Mic_Right",
                        .device = device,
                        .location = ::aidl::android::media::audio::common::MicrophoneInfo::Location::MAINBODY,
                        .group = 0,
                        .indexInTheGroup = 1,
                        .sensitivity = MicrophoneInfo::Sensitivity{
                            .leveldBFS = -37.0f,
                            .maxSpldB = 132.5f,
                            .minSpldB = 28.5f,
                        },
                        .directionality = ::aidl::android::media::audio::common::MicrophoneInfo::Directionality::OMNI,
                });
            }
        }
    }
    return result;
}

ndk::ScopedAStatus AmlModule::connectExternalDevice(const AudioPort& in_templateIdAndAdditionalData,
                                                AudioPort* _aidl_return) {
    auto result = Module::connectExternalDevice(in_templateIdAndAdditionalData,_aidl_return);
    if (!result.isOk()) {
        return result;
    }
    if (isHdmiOutDevicePort(*_aidl_return) && hasIECProfiles(_aidl_return->profiles)) {
        auto& ports = getConfig().ports;
        const int32_t templateId = in_templateIdAndAdditionalData.id;
        std::vector<AudioRoute*> routesToMixPorts = getAudioRoutesForAudioPortImpl(templateId);
        std::set<int32_t> routableMixPortIds = getRoutableAudioPortIds(templateId, &routesToMixPorts);
        const AudioIoFlags iec_direct_flag = AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask({AudioOutputFlags::DIRECT, AudioOutputFlags::IEC958_NONAUDIO}));
        const AudioIoFlags tunnel_direct_flag = AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask({AudioOutputFlags::DIRECT, AudioOutputFlags::HW_AV_SYNC}));
        const AudioIoFlags direct_flag = AudioIoFlags::make<AudioIoFlags::Tag::output>(common::makeBitPositionFlagMask(AudioOutputFlags::DIRECT));
        for (auto& port : ports) {
            if (routableMixPortIds.count(port.id) == 0 || !hasIECProfiles(port.profiles)) continue;
            if (port.flags == iec_direct_flag) {
                erase_if(port.profiles,[](const auto& profile) { return !isIECProfile(profile); });
                LOG(DEBUG) << __func__ << "iec_direct_flag port id: " << port.id << ", name: " << port.name;
            }
            if (port.flags == tunnel_direct_flag || port.flags == direct_flag) {
                erase_if(port.profiles,[](const auto& profile) { return isIECProfile(profile); });
                LOG(DEBUG) << __func__ << "tunnel_direct_flag or direct_flag port id: " << port.id << ", name: " << port.name;
            }
        }
    }
    if (isHdmiOutDevicePort(*_aidl_return)) {
        auto isSurroundProfile = [this](const AudioProfile& profile) {
            for (const auto& surroundformatfamily : mSurroundSoundConfig->formatFamilies) {
                if (profile.format == surroundformatfamily.primaryFormat) {
                    return true;
                }
            }
            return false;
        };
        erase_if(_aidl_return->profiles,[&isSurroundProfile](const auto& profile) { return isSurroundProfile(profile);});
    }
    LOG(DEBUG) << __func__ << " _aidl_return id: " << _aidl_return->id
               << ", name: " << _aidl_return->name
               << ", descriptors count: " << _aidl_return->extraAudioDescriptors.size();
    return result;
}

ndk::ScopedAStatus AmlModule::populateConnectedDevicePort(AudioPort* audioPort, int32_t nextPortId) {
    LOG(DEBUG) << __func__ << ": nextPortId:" << nextPortId
               << ", audioPort id:" << audioPort->id
               << ", name:" << audioPort->name
               << ", descriptors count:" << audioPort->extraAudioDescriptors.size();
    if (audioPort->ext.getTag() != AudioPortExt::device) {
        LOG(ERROR) << ": not a device port or out_device, id: " << audioPort->id << ", name: " << audioPort->name;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    const auto& devicePort = audioPort->ext.get<AudioPortExt::device>();
    if (devicePort.device.type.connection.empty()) {
        LOG(ERROR) << ": do nothing and return ok";
        return ndk::ScopedAStatus::ok();
    }

    //First, connect the device
    if (mHWDevice == nullptr || mHWDevice->set_device_connected_state_v7 == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << " or mHWDevice->set_device_connected_state_v7 == nullptr :" << (mHWDevice->set_device_connected_state_v7 == nullptr);
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
    }
    audio_port_v7 halPort;
    ::android::status_t status =  AmlAidlConversion::get_audio_port_v7(*audioPort,halPort);
    if (status == ::android::OK) {
       ::android::status_t halstatus = mHWDevice->set_device_connected_state_v7(mHWDevice, &halPort, true);
        if (halstatus != ::android::OK) {
            LOG(ERROR) << __func__ << ":set_device_connected_state_v7 fail halstatus:" << halstatus;
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }
    } else {
        LOG(ERROR) << __func__ << ":AmlAidlConversion::get_audio_port_v7 fail status:" << status << " return EX_ILLEGAL_ARGUMENT, audioPort id: " << audioPort->id << ", audioPort name: " << audioPort->name;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    if (audioPort->ext.getTag() == AudioPortExt::Tag::device &&
        isTifInDevicePort(audioPort->ext.get<AudioPortExt::Tag::device>().device.type)) {
        audioPort->profiles.push_back(
            AudioProfile{.format = AudioFormatDescription{.type = AudioFormatType::PCM,
                                                            .pcm = PcmType::INT_32_BIT},
                        .channelMasks = {AudioChannelLayout::make<AudioChannelLayout::layoutMask>(
                                                    AudioChannelLayout::LAYOUT_STEREO)},
                        .sampleRates = {48000}});

        LOG(DEBUG) << __func__ << ": isTifInDevicePort audioPort id: " << audioPort->id << " nextPortId: " << nextPortId << ", audioPort name: " << audioPort->name;
        return ndk::ScopedAStatus::ok();
    }


    if (!hasDynamicProfilesOnly(audioPort->profiles) && !isHdmiOutDevicePort(*audioPort) && !isUsbOutDevicePort(*audioPort)) {
        LOG(DEBUG) << __func__ << ": not hasDynamicProfilesOnly, do nothing and return ok";
        return ndk::ScopedAStatus::ok();
    }

    bool isInDevice = isInDevicePort(*audioPort);
    audio_stream_out_t* halStreamOut;
    audio_stream_in_t* halStreamIn;
    audio_stream_t* halStreamcomm;
    auto& connectedDevicePort = audioPort->ext.get<AudioPortExt::Tag::device>();
    audio_devices_t halDevice;
    char halDeviceAddress[AUDIO_DEVICE_MAX_ADDRESS_LEN];
    aidl2legacy_AudioDevice_audio_device(connectedDevicePort.device, &halDevice,halDeviceAddress);

    int32_t ioHandle = 0;
    audio_config_t halConfig;
    halConfig.sample_rate = 0;
    halConfig.channel_mask = AUDIO_CHANNEL_NONE;
    halConfig.format = AUDIO_FORMAT_DEFAULT;
    halConfig.offload_info = AUDIO_INFO_INITIALIZER;

    if (isInDevice) {
        audio_input_flags_t halflags = AUDIO_INPUT_FLAG_NONE;
        audio_source_t halSource = AUDIO_SOURCE_MIC;
        ::android::status_t halstatus = mHWDevice->open_input_stream(mHWDevice, ioHandle, halDevice, &halConfig,  &halStreamIn, halflags,halDeviceAddress,halSource);
        if (halstatus != 0 && halstatus != -ENOSYS) {
            LOG(ERROR) << __func__ <<  ": mHWDevice open_input_stream fail return status_t:" << halstatus;
            return ndk::ScopedAStatus::ok();
        }
        halStreamcomm = &halStreamIn->common;
    } else {
        halConfig.frame_count = 2048;
        audio_output_flags_t halflags = AUDIO_OUTPUT_FLAG_DIRECT;
        ::android::status_t halstatus = mHWDevice->open_output_stream(mHWDevice, ioHandle, halDevice, halflags, &halConfig,  &halStreamOut, halDeviceAddress);
        if (halstatus != 0 && halstatus != -ENOSYS) {
            LOG(DEBUG) << __func__ <<  ": mHWDevice open_output_stream fail status_t:" << halstatus << " do nothing and return ok";
            return ndk::ScopedAStatus::ok();
        }
        halStreamcomm = &halStreamOut->common;
    }

    //get support format info from hal
    String8 formatsStr;
    char* halkeyValuesformat = halStreamcomm->get_parameters(halStreamcomm, AudioParameter::keyStreamSupportedFormats);
    if (halkeyValuesformat != NULL) {
        formatsStr = halkeyValuesformat;
        free(halkeyValuesformat);

        AudioParameter formatParameters(formatsStr);
        formatParameters.get(String8(AudioParameter::keyStreamSupportedFormats),formatsStr);
        std::vector<audio_format_t> formats = ::android::formatsFromString(formatsStr.c_str());
        for (audio_format_t format : formats) {
            AudioParameter formatParameter;
            formatParameter.addInt(String8(AudioParameter::keyFormat), format);

            //get support samplingRates info from hal
            String8 samplingRatesStr;
            String8 requestsamp(AudioParameter::keyStreamSupportedSamplingRates);
            requestsamp.append(";");
            requestsamp.append(formatParameter.toString());

            char* halkeyValuessamp = halStreamcomm->get_parameters(halStreamcomm,requestsamp.c_str());
            if (halkeyValuessamp != NULL) {
                samplingRatesStr = halkeyValuessamp;
                free(halkeyValuessamp);
                AudioParameter sampParameters(samplingRatesStr);
                sampParameters.get(String8(AudioParameter::keyStreamSupportedSamplingRates),samplingRatesStr);
            }
            std::set<uint32_t> sampleRatesFromStream =  ::android::samplingRatesFromString(samplingRatesStr.c_str());
            if (sampleRatesFromStream.empty()) {
                ALOGW("Skip adding format=%#x as the returned sampling rates are empty", format);
                continue;
            }

            //get support channelMasks info from hal
            String8 channelMasksStr;
            String8 requestchan(AudioParameter::keyStreamSupportedChannels);
            requestchan.append(";");
            requestchan.append(formatParameter.toString());

            char* halkeyValueschan = halStreamcomm->get_parameters(halStreamcomm,requestchan.c_str());

            if (halkeyValueschan != NULL) {
                channelMasksStr = halkeyValueschan;
                free(halkeyValueschan);
                AudioParameter sampParameters(channelMasksStr);
                sampParameters.get(String8(AudioParameter::keyStreamSupportedChannels),channelMasksStr);
            }
            std::set<audio_channel_mask_t> channelMasksFromStream =  ::android::channelMasksFromString(channelMasksStr.c_str());
            if (channelMasksFromStream.empty()) {
                ALOGW("Skip adding format=%#x as the returned channel masks are empty", format);
                continue;
            }

            //transfer aidl
            AudioFormatDescription audioFormatDescription = AmlAidlConversion::get_AudioFormatDescription(format);
            std::vector<int> sampleRates;
            for (auto it = sampleRatesFromStream.begin(); it != sampleRatesFromStream.end(); ++it) {
                int val = static_cast<int32_t>(*it);
                sampleRates.push_back(val);
            }

            std::vector<AudioChannelLayout> channels ;
            for (auto it = channelMasksFromStream.begin(); it != channelMasksFromStream.end(); ++it) {
                AudioChannelLayout channel;
                if (isInDevice) {
                    channel = VALUE_OR_FATAL(legacy2aidl_audio_channel_mask_t_AudioChannelLayout(*it, true));
                } else {
                    channel = VALUE_OR_FATAL(legacy2aidl_audio_channel_mask_t_AudioChannelLayout(*it, false));
                }
                channels.push_back(channel);
            }

            AudioProfile audioProfile = {.format = audioFormatDescription,
                                         .channelMasks = channels,
                                         .sampleRates = sampleRates};
            LOG(DEBUG) << __func__ << ": format: 0x" << std::hex << format
                       << ", channels count: " << channels.size()
                       << ", sample rates count: " << sampleRates.size();
            audioPort->profiles.push_back(std::move(audioProfile));

        }
    }

    //Close the virtual stream
    if (isInDevice) {
        mHWDevice->close_input_stream(mHWDevice, halStreamIn);
    } else {
        mHWDevice->close_output_stream(mHWDevice,halStreamOut);
    }
    LOG(VERBOSE) << __func__ << ": audioPort id: " << audioPort->id << ", name: " << audioPort->name << " nextPortId: " << nextPortId;
    return ndk::ScopedAStatus::ok();
}

#if PLATFORM_SDK_VERSION == 35
ndk::ScopedAStatus AmlModule::createMmapBuffer(
        const ::aidl::android::hardware::audio::core::StreamContext& context,
        ::aidl::android::hardware::audio::core::StreamDescriptor* desc) {
    if (context.getFlags().getTag() == ::aidl::android::media::audio::common::AudioIoFlags::input) {
        LOG(DEBUG) << __func__ << " Stream is input return ok";
        return ndk::ScopedAStatus::ok();
    }
    if (auto it = mAmlOutStreams.find(context.getMixPortHandle()); it != mAmlOutStreams.end()) {
        audio_stream_out_t* HWStreamOut = it->second;
        LOG(DEBUG) << __func__ << " iohand:" << context.getMixPortHandle();
        struct audio_mmap_buffer_info halInfo;
        ::android::status_t halstatus = HWStreamOut->create_mmap_buffer(HWStreamOut, context.getBufferSizeInFrames(), &halInfo);
        if (halstatus == ::android::OK) {
            LOG(DEBUG) << __func__ << " iohand:" << context.getMixPortHandle() << "frame size:" << context.getFrameSize()
                       << "fd:"<< halInfo.shared_memory_fd << "buffer_size_frames:" << halInfo.buffer_size_frames << "burst_size_frames:" <<  halInfo.burst_size_frames << "BufferSizeInFrames:" << context.getBufferSizeInFrames();
            bool applicationShareable = halInfo.flags & AUDIO_MMAP_APPLICATION_SHAREABLE || halInfo.buffer_size_frames < 0;
            halInfo.buffer_size_frames = abs(halInfo.buffer_size_frames);
            int flags  = halInfo.flags | (applicationShareable ?  AUDIO_MMAP_APPLICATION_SHAREABLE : NONE);
            MmapBufferDescriptor mmap = {.sharedMemory.fd = ndk::ScopedFileDescriptor(std::move(halInfo.shared_memory_fd)),
                                     .sharedMemory.size = static_cast<int64_t>(context.getFrameSize()) * halInfo.buffer_size_frames,
                                     .burstSizeFrames = halInfo.burst_size_frames,
                                     .flags = flags};
            desc->audio.set<StreamDescriptor::AudioBuffer::Tag::mmap>(std::move(mmap));
            desc->frameSizeBytes = context.getFrameSize();
            desc->bufferSizeFrames = halInfo.buffer_size_frames;
            LOG(DEBUG) << __func__ << ": StreamDescriptor:" <<  desc->toString();
            return ndk::ScopedAStatus::ok();
        } else {
            LOG(ERROR) << __func__ << ": halstatus:" << halstatus;
            return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->createMmapBuffer",halstatus, {ENOSYS});
        }
        return ndk::ScopedAStatus::ok();
    } else {
        LOG(ERROR) << __func__ << ":ioHandle: " << context.getMixPortHandle() << "mAmlOutStreams not find return EX_ILLEGAL_ARGUMENT";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}
#else
ndk::ScopedAStatus AmlModule::createMmapBuffer(
        const AudioPortConfig& portConfig, int32_t bufferSizeFrames, int32_t frameSizeBytes,
        MmapBufferDescriptor* mmap) {
    if (portConfig.flags.has_value() &&
        portConfig.flags.value().getTag() == ::aidl::android::media::audio::common::AudioIoFlags::input) {
        LOG(DEBUG) << __func__ << " Stream is input return ok";
        return ndk::ScopedAStatus::ok();
    }
    const int32_t mixPortHandle = portConfig.ext.get<AudioPortExt::mix>().handle;
    if (auto it = mAmlOutStreams.find(mixPortHandle); it != mAmlOutStreams.end()) {
        audio_stream_out_t* HWStreamOut = it->second;
        struct audio_mmap_buffer_info halInfo;
        ::android::status_t halstatus = HWStreamOut->create_mmap_buffer(HWStreamOut, bufferSizeFrames, &halInfo);
        if (halstatus == ::android::OK) {
            LOG(VERBOSE) << __func__ << " iohand:" << mixPortHandle << "frame size:" << frameSizeBytes
                       << "fd:"<< halInfo.shared_memory_fd << "buffer_size_frames:" << halInfo.buffer_size_frames << "burst_size_frames:" <<  halInfo.burst_size_frames << "BufferSizeInFrames:" << bufferSizeFrames;
            bool applicationShareable = halInfo.flags & AUDIO_MMAP_APPLICATION_SHAREABLE || halInfo.buffer_size_frames < 0;
            halInfo.buffer_size_frames = abs(halInfo.buffer_size_frames);
            int flags  = halInfo.flags | (applicationShareable ?  AUDIO_MMAP_APPLICATION_SHAREABLE : NONE);
            *mmap = {.sharedMemory.fd = ndk::ScopedFileDescriptor(std::move(halInfo.shared_memory_fd)),
                                     .sharedMemory.size = frameSizeBytes * halInfo.buffer_size_frames,
                                     .burstSizeFrames = halInfo.burst_size_frames,
                                     .flags = flags};
            LOG(DEBUG) << __func__ << ": MmapBufferDescriptor:" <<  mmap->toString();
            return ndk::ScopedAStatus::ok();
        } else {
            LOG(ERROR) << __func__ << ": halstatus:" << halstatus;
            return AmlAidlConversion::analyzeScopedAStatus("mHWStreamOut","mHWStreamOut->createMmapBuffer",halstatus, {ENOSYS});
        }
        return ndk::ScopedAStatus::ok();
    } else {
        LOG(ERROR) << __func__ << ":ioHandle: " << mixPortHandle << "mAmlOutStreams not find return EX_ILLEGAL_ARGUMENT";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}
#endif

ndk::ScopedAStatus AmlModule::getVendorParameters(const std::vector<std::string>& in_ids,
                                               std::vector<VendorParameter>* _aidl_return) {
    if (Module::getVendorParameters(in_ids,_aidl_return).isOk()) {
        return ndk::ScopedAStatus::ok();
    }
    AudioParameter halKeys;
    for (const auto& id : in_ids) {
         halKeys.addKey(String8(id.c_str()));
        if (id == AUDIO_PARAMETER_DEVICE_SUP_ENCAPSULATION_METADATA_TYPES) {
           mIsConnectingOutputDevice = false;
        }
    }
    ALOGV("%s() halKeys:%s", __func__, halKeys.keysToString().c_str());
    String8 paramsAndValues;
    char* halValues = mHWDevice->get_parameters(mHWDevice, halKeys.keysToString().c_str());
    if (halValues != NULL) {
        paramsAndValues.setTo(halValues);
        free(halValues);
        AudioParameter VendorPara(paramsAndValues);
        if (VendorPara.size() == 0) {
            ALOGV("%s() halKeys:%s is not supported", __func__,halKeys.keysToString().c_str());
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        for (int i = 0; i <  static_cast<int>(VendorPara.size()); i++) {
            String8 key,value;
            VendorPara.getAt(i,key,value);
            VendorParameter vendorparameter{.id = std::string(key.c_str())};
            VendorParameter vendorparametervalue{.id = std::string(value.c_str())};
            vendorparameter.ext.setParcelable(vendorparametervalue);
            _aidl_return->push_back(vendorparameter);
        }
        ALOGV("%s() _aidl_return:%s", __func__, ::android::internal::ToString(*_aidl_return).c_str());
        return ndk::ScopedAStatus::ok();
    } else {
        paramsAndValues.clear();
        LOG(ERROR) << __func__ << ":halValues is NULL return EX_ILLEGAL_ARGUMENT";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}

ndk::ScopedAStatus AmlModule::setVendorParameters(const std::vector<VendorParameter>& in_parameters,
                                               bool in_async) {
    if (Module::setVendorParameters(in_parameters,in_async).isOk()) {
        return ndk::ScopedAStatus::ok();
    }
    ALOGV("%s() in_parameters:%s", __func__,::android::internal::ToString(in_parameters).c_str());
    AudioParameter param;
    for (const auto& p : in_parameters) {
        std::optional<VendorParameter> VendorParamvalue;
        if (p.ext.getParcelable(&VendorParamvalue) != ::android::OK || !VendorParamvalue.has_value()) {
            LOG(ERROR) << __func__ << ":getParcelable ERROR : " << (p.ext.getParcelable(&VendorParamvalue) != ::android::OK) << " ,VendorParamvalue no value " << (!VendorParamvalue.has_value());
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        if (p.id == HAL_PARAM_CONNECTING_OUTPUT_DEVICE) {
            mIsConnectingOutputDevice = (VendorParamvalue->id == "1");
            return ndk::ScopedAStatus::ok();
        }
        param.add(String8(p.id.c_str()),String8(VendorParamvalue->id.c_str()));
    }
    ALOGV("%s() set_parameters:%s", __func__,param.toString().c_str());
    if (mHWDevice != nullptr && mHWDevice->set_parameters != nullptr) {
        mHWDevice->set_parameters(mHWDevice, param.toString().c_str());
    }
    return ndk::ScopedAStatus::ok();
}

binder_status_t AmlModule::dump(int fd, const char** args, uint32_t numArgs) {
    if (mHWDevice != nullptr && mHWDevice->dump != nullptr) {
        mHWDevice->dump(mHWDevice, fd);
    }
    return STATUS_OK;
}

}  // namespace aidl::android::hardware::audio::core
