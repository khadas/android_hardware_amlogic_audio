#include <hardware/audio.h>
#include <aidl/android/hardware/audio/common/SinkMetadata.h>
#include <aidl/android/hardware/audio/common/SourceMetadata.h>
namespace aidl::android::hardware::audio::core {

class AmlAidlConversion  {
  public:

    static audio_channel_mask_t   get_audio_channel_mask_t(::aidl::android::media::audio::common::AudioChannelLayout AudioChannelLayout,bool isinput);

    static audio_format_t  get_audio_format_t(::aidl::android::media::audio::common::AudioFormatDescription AudioFormatDescription);

    static audio_offload_info_t  get_audio_offload_info_t(::aidl::android::media::audio::common::AudioOffloadInfo AudioOffloadInfo);

    static audio_output_flags_t  get_audio_output_flags_t(::aidl::android::media::audio::common::AudioIoFlags AudioIoFlags);

    static audio_input_flags_t  get_audio_input_flags_t(::aidl::android::media::audio::common::AudioIoFlags AudioIoFlags);

    static audio_source_t  get_audio_source_t( aidl::android::media::audio::common::AudioSource AudioSource);

    static ::android::status_t  audioPortConfigsToHal(std::vector<aidl::android::media::audio::common::AudioPortConfig*> configs,std::unique_ptr<audio_port_config[]>* halConfigs,bool isSource) ;

    static audio_mode_t  get_audio_mode_t(::aidl::android::media::audio::common::AudioMode in_mode);

    static ::android::status_t  get_audio_port_config(const ::aidl::android::media::audio::common::AudioPortConfig& aidlconfig, audio_port_config* legacy);

    static ::android::status_t  get_audio_port_v7(const ::aidl::android::media::audio::common::AudioPort& aidlport, audio_port_v7 &legacy);

    static ::android::status_t  sourceMetadataToHalV7(const ::aidl::android::hardware::audio::common::SourceMetadata& SourceMetadata, std::vector<playback_track_metadata_v7_t>* halTracks);

    static ::android::status_t  analyzeStatus(const char* className, const char* funcName, ::android::status_t  status,const std::vector<int>& ignoreErrors = {});

    static ndk::ScopedAStatus  analyzeScopedAStatus(const char* className, const char* funcName, ::android::status_t  status,const std::vector<int>& ignoreErrors = {});

    static ndk::ScopedAStatus getHalStatusToResult(::android::status_t status);

    static ::aidl::android::media::audio::common::AudioFormatDescription get_AudioFormatDescription(audio_format_t legacy);
};

}  // namespace aidl::android::hardware::audio::core
