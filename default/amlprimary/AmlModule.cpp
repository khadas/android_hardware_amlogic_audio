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

#include <vector>

#define LOG_TAG "AHAL_AmlModule"
#include <Utils.h>
#include <android-base/logging.h>

#include "core-impl/AmlModule.h"
#include "core-impl/AmlStream.h"
#include "core-impl/Telephony.h"

#include <amlprimary/AmlAidlConversion.h>
#include <media/AidlConversionCppNdk.h>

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


namespace aidl::android::hardware::audio::core {

//Telephony use google default Telephony
ndk::ScopedAStatus AmlModule::getTelephony(std::shared_ptr<ITelephony>* _aidl_return) {
    if (!mTelephony) {
        mTelephony = ndk::SharedRefBase::make<Telephony>();
    }
    *_aidl_return = mTelephony.getInstance();
    LOG(DEBUG) << __func__
               << ": returning instance of ITelephony: " << _aidl_return->get()->asBinder().get();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlModule::createInputStream(StreamContext&& context,
                                                    const SinkMetadata& sinkMetadata,
                                                    const std::vector<MicrophoneInfo>& microphones,
                                                    std::shared_ptr<StreamIn>* result) {
    return createStreamInstance<AmlStreamIn>(result, std::move(context), sinkMetadata,
                                                 microphones,mHWDevice);
}

ndk::ScopedAStatus AmlModule::createOutputStream(
        StreamContext&& context, const SourceMetadata& sourceMetadata,
        const std::optional<AudioOffloadInfo>& offloadInfo, std::shared_ptr<StreamOut>* result) {
    return createStreamInstance<AmlStreamOut>(result, std::move(context), sourceMetadata,
                                                  offloadInfo,mHWDevice);
}

int32_t AmlModule::getNominalLatencyMs(const AudioPortConfig& portConfig) {
    // 85 ms is chosen considering 4096 frames @ 48 kHz. This is the value which allows
    // the virtual Android device implementation to pass CTS. Hardware implementations
    // should have significantly lower latency.
    LOG(DEBUG) << __func__ << "AudioPortConfig:" << portConfig.toString();
    int32_t kLatencyMs = 40;//Temporary use 40ms
    if (portConfig.flags.has_value() && hasMmapFlag(portConfig.flags.value())) {
        LOG(DEBUG) << __func__ << "mmap Temporary use 10ms for vts pass: buffersize must be no less than request";
        kLatencyMs = 10;
    }

    bool isOffload = (portConfig.flags.has_value()) && (portConfig.flags->getTag() == AudioIoFlags::Tag::output) && (isBitPositionFlagSet(portConfig.flags->get<AudioIoFlags::Tag::output>(),AudioOutputFlags::COMPRESS_OFFLOAD));
    if (isOffload) {
        audio_format_t format = AmlAidlConversion::get_audio_format_t(portConfig.format.value());
        if (format == AUDIO_FORMAT_DOLBY_TRUEHD) {
            kLatencyMs = 341; //buffer size 16384
        }
        if (format == AUDIO_FORMAT_E_AC3) {
            kLatencyMs = 85; //buffer size 4096
        }
        if (format == AUDIO_FORMAT_DTS_HD || format == AUDIO_FORMAT_DTS) {
            kLatencyMs = 682; //buffer size 32768
        }
        LOG(DEBUG) << __func__ << "isOffload   format: " << format << "kLatencyMs: " << kLatencyMs;
    }

    return kLatencyMs;
}

void AmlModule::loadAmlAudiohal (){
    audio_hw_device_t* halDevice;
    ::android::status_t  halStatus = loadAudioInterface(AUDIO_HARDWARE_MODULE_ID_PRIMARY, &halDevice);
    if (halStatus == 0) {
        LOG(DEBUG) << __func__ << "loadAudioInterface audio.primary.amlogic.so success";
        mHWDevice = halDevice;
    }else{
        LOG(ERROR) << __func__ << "loadAudioInterface audio.primary.amlogic.so fail halStatus:" <<  std::to_string(halStatus);
    }
}

int AmlModule::loadAudioInterface(const char* if_name, audio_hw_device_t** dev) {
    const hw_module_t* mod;
    int rc;

    rc = hw_get_module_by_class(AUDIO_HARDWARE_MODULE_ID, if_name, &mod);
    if (rc) {
        ALOGE("%s couldn't load audio hw module %s.%s (%s)", __func__, AUDIO_HARDWARE_MODULE_ID,
            if_name, strerror(-rc));
        goto out;
    }
    rc = audio_hw_device_open(mod, dev);
    if (rc) {
        ALOGE("%s couldn't open audio hw device in %s.%s (%s)", __func__, AUDIO_HARDWARE_MODULE_ID,
            if_name, strerror(-rc));
        goto out;
    }
    if ((*dev)->common.version < AUDIO_DEVICE_API_VERSION_MIN) {
        ALOGE("%s wrong audio hw device version %04x", __func__, (*dev)->common.version);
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
    LOG(DEBUG) << __func__ << "param: " << param.toString();
    return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
}

ndk::ScopedAStatus AmlModule::updateScreenRotation(ScreenRotation in_rotation) {
    Module::updateScreenRotation(in_rotation);
    AudioParameter param;
    param.addInt(String8(AudioParameter::keyScreenRotation), int(in_rotation) * 90);
    LOG(DEBUG) << __func__ << "param: " << param.toString();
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

ndk::ScopedAStatus AmlModule::setAudioPatch(const AudioPatch& in_requested, AudioPatch* _aidl_return) {
    auto result = Module::setAudioPatch(in_requested,_aidl_return);
    auto& configs = getConfig().portConfigs;
    std::vector<int32_t> missingIds;
    if (result.isOk()) {
        auto sources = selectByIds<AudioPortConfig>(configs, in_requested.sourcePortConfigIds, &missingIds);
        if (!missingIds.empty()) {
            LOG(ERROR) << __func__ << ": following source port config ids not found: "
                   << ::android::internal::ToString(missingIds);
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        std::unique_ptr<audio_port_config[]> halSources;
        if (::android::status_t status = AmlAidlConversion::audioPortConfigsToHal(sources,&halSources,true); status != ::android::OK) {
             LOG(ERROR) << __func__ << ": sources  audioPortConfigsToHal fail"
                   << ::android::internal::ToString(missingIds);
            Module::resetAudioPatch(_aidl_return->id);
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }

        auto sinks = selectByIds<AudioPortConfig>(configs, in_requested.sinkPortConfigIds, &missingIds);
        if (!missingIds.empty()) {
        LOG(ERROR) << __func__ << ": following sink port config ids not found: "
                   << ::android::internal::ToString(missingIds);
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        std::unique_ptr<audio_port_config[]> halSinks;
        if (::android::status_t status = AmlAidlConversion::audioPortConfigsToHal(sinks,&halSinks,false); status != ::android::OK) {
             LOG(ERROR) << __func__ << ": following source port config ids not found: "
                   << ::android::internal::ToString(missingIds);
            Module::resetAudioPatch(_aidl_return->id);
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        audio_patch_handle_t halPatch = _aidl_return->id;
        LOG(DEBUG) << __func__ << ":  mHWDevice->create_audio_patch" << " halPatch start" << halPatch;
        // ALOGD("%s source id:%d , role:%d type:%d, config_mask:%#x sample_rate:%d channel_mask:%#x format:%#x ", __func__,halSources[0].id,halSources[0].role,halSources[0].type,halSources[0].config_mask,halSources[0].sample_rate,halSources[0].channel_mask,halSources[0].format);
        // ALOGD("%s sink  id:%d , role:%d type:%d, config_mask:%#x sample_rate:%d channel_mask:%#x format:%#x ", __func__,halSinks[0].id,halSinks[0].role,halSinks[0].type,halSinks[0].config_mask,halSinks[0].sample_rate,halSinks[0].channel_mask,halSinks[0].format);
        // for (auto source : sources) {
        //     LOG(DEBUG) << __func__ << " source:" << source->toString() ;
        // }
        // for (auto sink : sinks) {
        //     LOG(DEBUG) << __func__ << " sink:" << sink->toString() ;
        // }

        ::android::status_t halstatus = mHWDevice->create_audio_patch(mHWDevice, sources.size(), &halSources[0], sinks.size(), &halSinks[0], &halPatch);
        if (halstatus != 0) {
            Module::resetAudioPatch(_aidl_return->id);
        }
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","create_audio_patch",halstatus);
    }
    return result;
}

ndk::ScopedAStatus AmlModule::resetAudioPatch(int32_t in_patchId) {
    auto result = Module::resetAudioPatch(in_patchId);
    if (result.isOk()) {
        ::android::status_t halstatus = mHWDevice->release_audio_patch(mHWDevice, static_cast<audio_patch_handle_t>(in_patchId));
        if (halstatus == -ENOSYS) {
            // halstatus == -ENOSYS hal already release
             LOG(DEBUG) << __func__ << ":hal already  release_audio_patch return ok";
            return ndk::ScopedAStatus::ok();
        }
        return AmlAidlConversion::analyzeScopedAStatus("mHWDevice","release_audio_patch",halstatus);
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
    auto result = Module::setAudioPortConfig(in_requested,out_suggested,_aidl_return);

    // ALOGW("%s:  in_requested: %s out_suggested:%s",
    //         __func__, in_requested.toString().c_str(),out_suggested->toString().c_str());
    if (result.isOk()) {
        struct audio_port_config halPortConfig;
        ::android::status_t status = AmlAidlConversion::get_audio_port_config(*out_suggested,&halPortConfig);
        if (status == ::android::OK) {
            // ::android::status_t halstatus = mHWDevice->set_audio_port_config(mHWDevice, &halPortConfig);
            // if(halstatus != 0 && halstatus != -ENOSYS){
            //     // LOG(DEBUG) << __func__ <<  ": mHWDevice set_audio_port_config:" << halstatus;
            // }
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
                   << "or mHWDevice->set_mic_mute == nullptr :" << (mHWDevice->set_device_connected_state_v7 == nullptr);
    }
    audio_port_v7 halPort;
    ::android::status_t status =  AmlAidlConversion::get_audio_port_v7(audioPort,halPort);
    if (status == ::android::OK) {
       ::android::status_t halstatus = mHWDevice->set_device_connected_state_v7(mHWDevice, &halPort, connected);
        LOG(DEBUG) << __func__ << ":set_device_connected_state_v7   halstatus:" << halstatus << ",audioPort:" <<audioPort.toString();
    } else {
        LOG(ERROR) << __func__ << ":AmlAidlConversion::get_audio_port_v7 fail status:" << status << ",audioPort:" <<audioPort.toString();
    }
}

std::vector<MicrophoneInfo> AmlModule::getMicrophoneInfos() {
    std::vector<MicrophoneInfo> result;
    size_t actual_mics = AUDIO_MICROPHONE_MAX_COUNT;
    audio_microphone_characteristic_t mic_array[AUDIO_MICROPHONE_MAX_COUNT];
    if (mHWDevice == nullptr || mHWDevice->get_microphones == nullptr) {
        LOG(ERROR) << __func__ << ": mHWDevice == nullptr :" << (mHWDevice == nullptr)
                   << "or mHWDevice->get_microphones == nullptr :" << (mHWDevice->get_microphones == nullptr);
    }
    ::android::status_t halstatus = mHWDevice->get_microphones(mHWDevice, &mic_array[0], &actual_mics);
    if (halstatus == ::android::OK) {
        result.reserve(actual_mics);
        for (size_t i = 0; i < actual_mics; ++i) {
            MicrophoneDynamicInfo aidlDynamic;
            MicrophoneInfo microphoneinfo ;
            ::android::status_t status = legacy2aidl_audio_microphone_characteristic_t_MicrophoneInfos(mic_array[i],&microphoneinfo,&aidlDynamic);
            if (status == ::android::OK) {
                result.push_back(microphoneinfo);
            } else {
                LOG(ERROR) << __func__ << ": legacy2aidl_audio_microphone_characteristic_t_MicrophoneInfos fail status:" << status;
            }
        }
    } else {
        LOG(ERROR) << __func__ << ": mHWDevice->get_microphones fail halstatus:" << halstatus;
    }
    //Return all mic information
    return result;
}



ndk::ScopedAStatus AmlModule::populateConnectedDevicePort(AudioPort* audioPort, int32_t nextPortId) {
    LOG(DEBUG) << ": populateConnectedDevicePort audioPort: " << audioPort->toString();
    const AudioDeviceType deviceType = audioPort->ext.get<AudioPortExt::Tag::device>().device.type.type;
    if (audioPort->ext.getTag() != AudioPortExt::device) {
        LOG(ERROR) << ": not a device port or out_device: " << audioPort->toString();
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
                   << "or mHWDevice->set_mic_mute == nullptr :" << (mHWDevice->set_device_connected_state_v7 == nullptr);
    }
    audio_port_v7 halPort;
    ::android::status_t status =  AmlAidlConversion::get_audio_port_v7(*audioPort,halPort);
    if (status == ::android::OK) {
       ::android::status_t halstatus = mHWDevice->set_device_connected_state_v7(mHWDevice, &halPort, true);
        LOG(DEBUG) << __func__ << ":set_device_connected_state_v7   halstatus:" << halstatus << ",audioPort:" <<audioPort->toString();
        if (halstatus != ::android::OK) {
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }
    } else {
        LOG(ERROR) << __func__ << ":AmlAidlConversion::get_audio_port_v7 fail status:" << status << "return EX_ILLEGAL_ARGUMENT,audioPort:" <<audioPort->toString();
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    /*Construct a virtual config to retrieve the audio profile information supported by the device*/
    int32_t ioHandle = 1999;
    auto& connectedDevicePort = audioPort->ext.get<AudioPortExt::Tag::device>();
    LOG(DEBUG) << ": connectedDevicePort.device:" << connectedDevicePort.device.toString();
    audio_devices_t halDevice;
    char halDeviceAddress[AUDIO_DEVICE_MAX_ADDRESS_LEN];
    aidl2legacy_AudioDevice_audio_device(connectedDevicePort.device, &halDevice,halDeviceAddress);
    //flag
    audio_output_flags_t halflags = AUDIO_OUTPUT_FLAG_DIRECT;
    //halConfig
    audio_config_t halConfig;
    halConfig.sample_rate = 0;
    halConfig.channel_mask = AUDIO_CHANNEL_NONE;
    halConfig.format = AUDIO_FORMAT_DEFAULT;
    halConfig.offload_info = AUDIO_INFO_INITIALIZER;
    halConfig.frame_count = 2048;

    LOG(DEBUG) << __func__ << ": sample_rate " <<halConfig.sample_rate << "channel_mask:" <<  halConfig.channel_mask << "ioHandle" << ioHandle << " format" << halConfig.format  << "halflags" << halflags << "halDevice:" << halDevice ;
    //Open a virtual stream
    audio_stream_out_t* halStream;
    ::android::status_t halstatus = mHWDevice->open_output_stream(mHWDevice, ioHandle, halDevice, halflags, &halConfig,  &halStream, halDeviceAddress);
    if (halstatus != 0 && halstatus != -ENOSYS) {
        LOG(DEBUG) << __func__ <<  ": mHWDevice open_output_stream fail  status_t:" << halstatus << " do nothing and return ok";
        return ndk::ScopedAStatus::ok();
    }

    //get support format info from hal
    String8 formatsStr;
    char* halkeyValuesformat = halStream->common.get_parameters(&halStream->common, AudioParameter::keyStreamSupportedFormats);
    if (halkeyValuesformat != NULL) {
        formatsStr = halkeyValuesformat;
        free(halkeyValuesformat);

        AudioParameter formatParameters(formatsStr);
        formatParameters.get(String8(AudioParameter::keyStreamSupportedFormats),formatsStr);

        std::vector<audio_format_t> formats =  ::android::formatsFromString(formatsStr.c_str());

        LOG(DEBUG) << ": formatsStr:" << formatsStr;
        for (audio_format_t format : formats) {
            LOG(DEBUG) << ": format:" << format << "size:" << formats.size();

            AudioParameter formatParameter;
            formatParameter.addInt(String8(AudioParameter::keyFormat), format);

            //get support samplingRates info from hal
            String8 samplingRatesStr;
            String8 requestsamp(AudioParameter::keyStreamSupportedSamplingRates);
            requestsamp.append(";");
            requestsamp.append(formatParameter.toString());
            LOG(DEBUG) << ": requestsamp:" << requestsamp;

            char* halkeyValuessamp = halStream->common.get_parameters(&halStream->common,requestsamp.c_str());
            if (halkeyValuessamp != NULL) {
                samplingRatesStr = halkeyValuessamp;
                free(halkeyValuessamp);
                AudioParameter sampParameters(samplingRatesStr);
                sampParameters.get(String8(AudioParameter::keyStreamSupportedSamplingRates),samplingRatesStr);
            }
            LOG(DEBUG) << ": samplingRatesStr:" << samplingRatesStr;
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

            char* halkeyValueschan = halStream->common.get_parameters(&halStream->common,requestchan.c_str());

            if (halkeyValueschan != NULL) {
                channelMasksStr = halkeyValueschan;
                free(halkeyValueschan);
                AudioParameter sampParameters(channelMasksStr);
                sampParameters.get(String8(AudioParameter::keyStreamSupportedChannels),channelMasksStr);
            }
            LOG(DEBUG) << ": channelMasksStr:" << channelMasksStr;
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
                AudioChannelLayout channel = VALUE_OR_FATAL(legacy2aidl_audio_channel_mask_t_AudioChannelLayout(*it, false));
                channels.push_back(channel);
            }

            AudioProfile audioProfile = {.format = audioFormatDescription,
                                         .channelMasks = channels,
                                         .sampleRates = sampleRates};
            LOG(DEBUG) << __func__ << ": audioProfile :" << audioProfile.toString() ;
            audioPort->profiles.push_back(std::move(audioProfile));

        }
    }
    //Close the virtual stream
    mHWDevice->close_output_stream(mHWDevice,halStream);
    LOG(DEBUG) << __func__ << ": audioPort :" << audioPort->toString() << "nextPortId:" << nextPortId;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlModule::createMmapBuffer(
        const ::aidl::android::hardware::audio::core::StreamContext& context,
        ::aidl::android::hardware::audio::core::StreamDescriptor* desc) {
    LOG(DEBUG) << __func__ << ": implemented createMmapBuffer but do nothing return ok,Function in AmlStream createMmapBuffer";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlModule::getVendorParameters(const std::vector<std::string>& in_ids,
                                               std::vector<VendorParameter>* _aidl_return) {
    if (Module::getVendorParameters(in_ids,_aidl_return).isOk()) {
        return ndk::ScopedAStatus::ok();
    }
    AudioParameter halKeys;
    for (const auto& id : in_ids) {
         halKeys.addKey(String8(id.c_str()));
    }
    LOG(DEBUG) << __func__ << "halKeys: " << halKeys.keysToString();
    String8 paramsAndValues;
    char* halValues = mHWDevice->get_parameters(mHWDevice, halKeys.keysToString().c_str());
    if (halValues != NULL) {
        paramsAndValues.setTo(halValues);
        free(halValues);
        AudioParameter VendorPara(paramsAndValues);
        LOG(DEBUG) << __func__ << "VendorPara: " << VendorPara.toString();
        for (int i = 0; i <  static_cast<int>(VendorPara.size()); i++) {
            String8 key,value;
            VendorPara.getAt(i,key,value);
            VendorParameter vendorparameter{.id = std::string(key.c_str())};
            VendorParameter vendorparametervalue{.id = std::string(value.c_str())};
            vendorparameter.ext.setParcelable(vendorparametervalue);
            _aidl_return->push_back(vendorparameter);
        }
        LOG(DEBUG) << __func__ << "_aidl_return" << ::android::internal::ToString(*_aidl_return);
        return ndk::ScopedAStatus::ok();
    } else {
        paramsAndValues.clear();
        LOG(ERROR) << __func__ << ":halValues is NULL return EX_ILLEGAL_ARGUMENT";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}

ndk::ScopedAStatus AmlModule::setVendorParameters(const std::vector<VendorParameter>& in_parameters,
                                               bool in_async) {
    LOG(DEBUG) << __func__ << ": parameter count " << in_parameters.size() << ", async: " << in_async;
    if (Module::setVendorParameters(in_parameters,in_async).isOk()) {
        return ndk::ScopedAStatus::ok();
    }
    AudioParameter param;
    for (const auto& p : in_parameters) {
        std::optional<VendorParameter> VendorParamvalue;
        if (p.ext.getParcelable(&VendorParamvalue) != ::android::OK || !VendorParamvalue.has_value()) {
            LOG(ERROR) << __func__ << ":getParcelable ERROR : " << (p.ext.getParcelable(&VendorParamvalue) != ::android::OK) << " ,VendorParamvalue no value " << (!VendorParamvalue.has_value());
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        param.add(String8(p.id.c_str()),String8(VendorParamvalue->id.c_str()));
    }
    LOG(DEBUG) << __func__ << "param: " << param.toString();
    mHWDevice->set_parameters(mHWDevice, param.toString().c_str());
    return ndk::ScopedAStatus::ok();
}

binder_status_t AmlModule::dump(int fd, const char** args, uint32_t numArgs) {
    LOG(DEBUG) << __func__ <<" dump fd :" << fd;
    for (uint32_t i = 0; i < numArgs; i++) {
        LOG(DEBUG) << __func__ << "args[" << i << "]:"  << args[i];
    }
    mHWDevice->dump(mHWDevice, fd);
    return STATUS_OK;
}

}  // namespace aidl::android::hardware::audio::core
