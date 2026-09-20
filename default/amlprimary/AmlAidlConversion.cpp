#define LOG_TAG "AmlAidlConversion"
#include <media/AidlConversionCppNdk.h>
#include <media/AidlConversionNdk.h>
#include "AmlAidlConversion.h"
#include <error/expected_utils.h>

using aidl::android::media::audio::common::AudioChannelLayout;
using aidl::android::media::audio::common::AudioFormatDescription;
using aidl::android::media::audio::common::AudioOffloadInfo;
using aidl::android::media::audio::common::AudioIoFlags;
using aidl::android::media::audio::common::AudioPortConfig;
using aidl::android::media::audio::common::AudioPortExt;
using aidl::android::media::audio::common::AudioDeviceType;
using aidl::android::media::audio::common::AudioMode;
using aidl::android::media::audio::common::AudioPortConfig;

namespace aidl::android::hardware::audio::core {

audio_channel_mask_t AmlAidlConversion::get_audio_channel_mask_t(::aidl::android::media::audio::common::AudioChannelLayout AudioChannelLayout,bool isinput){
    const auto result =  aidl2legacy_AudioChannelLayout_audio_channel_mask_t(AudioChannelLayout, isinput);
    return result.value_or(AUDIO_CHANNEL_INVALID);
}

audio_format_t AmlAidlConversion::get_audio_format_t(::aidl::android::media::audio::common::AudioFormatDescription AudioFormatDescription){
    const auto result =  aidl2legacy_AudioFormatDescription_audio_format_t(AudioFormatDescription);
    return result.value_or(AUDIO_FORMAT_INVALID);
}

 audio_offload_info_t AmlAidlConversion::get_audio_offload_info_t(::aidl::android::media::audio::common::AudioOffloadInfo AudioOffloadInfo){
    const auto result =  aidl2legacy_AudioOffloadInfo_audio_offload_info_t(AudioOffloadInfo);
    return result.value_or(AUDIO_INFO_INITIALIZER);
}

 audio_output_flags_t AmlAidlConversion::get_audio_output_flags_t(::aidl::android::media::audio::common::AudioIoFlags AudioIoFlags){
    audio_io_flags legacy;
    legacy.input = AUDIO_INPUT_FLAG_NONE;
    legacy.output = AUDIO_OUTPUT_FLAG_NONE;
    const auto result =   aidl2legacy_AudioIoFlags_audio_io_flags(AudioIoFlags,false);
    legacy = result.value_or(legacy);
    return legacy.output;
}

audio_input_flags_t AmlAidlConversion::get_audio_input_flags_t(::aidl::android::media::audio::common::AudioIoFlags AudioIoFlags){
    audio_io_flags legacy;
    legacy.input = AUDIO_INPUT_FLAG_NONE;
    legacy.output = AUDIO_OUTPUT_FLAG_NONE;
    const auto result =   aidl2legacy_AudioIoFlags_audio_io_flags(AudioIoFlags,true);
    legacy = result.value_or(legacy);
    return legacy.input;
}

audio_source_t AmlAidlConversion::get_audio_source_t( aidl::android::media::audio::common::AudioSource AudioSource){
    const auto result = aidl2legacy_AudioSource_audio_source_t(AudioSource);
    return result.value_or(AUDIO_SOURCE_INVALID);
}

audio_mode_t AmlAidlConversion::get_audio_mode_t(AudioMode in_mode){
    const auto result = aidl2legacy_AudioMode_audio_mode_t(in_mode);
    return result.value_or(AUDIO_MODE_INVALID);
}

::android::status_t AmlAidlConversion::audioPortConfigsToHal(std::vector<aidl::android::media::audio::common::AudioPortConfig*> configs,std::unique_ptr<audio_port_config[]>* halConfigs,bool isSource) {
    ::android::status_t  result = ::android::OK;;
    bool isinput =false;
    const bool IsDevice = std::any_of(configs.begin(), configs.end(),
             [](const auto& config) { return config->ext.getTag() == AudioPortExt::device; });
    if (IsDevice) {
        if (isSource) {
            isinput =true;
        } else {
            isinput = false;
        }
    } else {
        if (isSource) {
            isinput =false;
        } else {
            isinput = true;
        }
    }
    int32_t portId;
    halConfigs->reset(new audio_port_config[configs.size()]);
    for (size_t i = 0; i < configs.size(); ++i) {
        if (::android::status_t status = aidl2legacy_AudioPortConfig_audio_port_config(*configs[i],isinput, &(*halConfigs)[i],&portId);
              status != ::android::NO_ERROR) {
              result = status;
        }
    }
    return result;
}

::android::status_t AmlAidlConversion::get_audio_port_config(const ::aidl::android::media::audio::common::AudioPortConfig& aidlconfig, audio_port_config* legacy){
    bool isinput = false;
    if (aidlconfig.flags.has_value()) {
        if (aidlconfig.flags->getTag() == AudioIoFlags::Tag::input) {
            isinput = true;
        }
    } else if (aidlconfig.ext.getTag() == AudioPortExt::Tag::device) {
        const auto devType = aidlconfig.ext.get<AudioPortExt::Tag::device>().device.type.type;
        if (devType >= AudioDeviceType::IN_DEFAULT && devType < AudioDeviceType::OUT_DEFAULT) {
            isinput = true;
        }
    }
    int32_t portId = 0;
    return aidl2legacy_AudioPortConfig_audio_port_config(aidlconfig, isinput, legacy, &portId);
}

::android::status_t AmlAidlConversion::get_audio_port_v7(const ::aidl::android::media::audio::common::AudioPort& aidlport, audio_port_v7 &legacy){
    bool isinput = false;
    if (aidlport.flags.getTag() != AudioIoFlags::Tag::output) {
        isinput = true;
    }
    const auto result = aidl2legacy_AudioPort_audio_port_v7(aidlport, isinput);
    if (!result.ok()) {
        return ::android::NO_INIT;
    }
    legacy = result.value();
    return ::android::OK;
}

::android::status_t AmlAidlConversion::sourceMetadataToHalV7(const ::aidl::android::hardware::audio::common::SourceMetadata& SourceMetadata, std::vector<playback_track_metadata_v7_t>* halTracks){
    for (const auto& PlaybackTrackMetadata : SourceMetadata.tracks) {
        playback_track_metadata_v7_t halTrackMetadata;
        const auto result = aidl2legacy_PlaybackTrackMetadata_playback_track_metadata_v7(PlaybackTrackMetadata);
        if (!result.ok()) {
            return ::android::NO_INIT;
        }
        halTrackMetadata = result.value();
        if (halTracks != nullptr) {
            halTracks->push_back(std::move(halTrackMetadata));
        }
    }
    return ::android::OK;
}

::android::status_t AmlAidlConversion::analyzeStatus(const char* className, const char* funcName, ::android::status_t  status,
                                     const std::vector<int>& ignoreErrors ) {
    if (status != 0 && !(std::find(ignoreErrors.begin(), ignoreErrors.end(), -status) != ignoreErrors.end())) {
        ALOGW("Error from HAL %s in function %s: %s", className, funcName, strerror(-status));
    }
    switch (status) {
        case 0:
        case -EINVAL:
        case -ENODATA:
        case -ENODEV:
        case -ENOSYS:
            return status;
        default:
            return -ENODATA;
    }
}

ndk::ScopedAStatus AmlAidlConversion::analyzeScopedAStatus(const char* className, const char* funcName, ::android::status_t  status,
                                     const std::vector<int>& ignoreErrors ) {
      if (status != 0 && !(std::find(ignoreErrors.begin(), ignoreErrors.end(), -status) != ignoreErrors.end())) {
          ALOGW("Error from HAL %s in function %s: %s", className, funcName, strerror(-status));
      }
      switch (status) {
        case 0:
            return ndk::ScopedAStatus::ok();
        case -EINVAL:
            return  ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        case -ENODATA:
            return  ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        case -ENODEV:
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        case -ENOSYS:
            return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
        default:
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
   }
}

ndk::ScopedAStatus AmlAidlConversion::getHalStatusToResult(::android::status_t status) {
    switch (status) {
        case ::android::OK:
            return ndk::ScopedAStatus::ok();
        case ::android::BAD_VALUE:  // Nothing was returned, probably because the HAL does
                           // not handle it
            return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
        case ::android::INVALID_OPERATION:  // Conversion from string to the requested type
                                   // failed
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        default:  // Should not happen
            ALOGW("Unexpected status returned by getParam: %u", status);
            return  ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
}

 AudioFormatDescription AmlAidlConversion::get_AudioFormatDescription(audio_format_t legacy){
    const auto convAudioFormat =  legacy2aidl_audio_format_t_AudioFormatDescription(legacy);
    if (convAudioFormat.ok()) {
        return convAudioFormat.value();
    } else {
        ALOGE("audioFormatlegacy2aidl conversion failed audio_format_t: %d", legacy);
        AudioFormatDescription result = AudioFormatDescription{};
        result.type =android::media::audio::common::AudioFormatType::SYS_RESERVED_INVALID;
        return result;
    }
}

}  // namespace aidl::android::hardware::audio::core
