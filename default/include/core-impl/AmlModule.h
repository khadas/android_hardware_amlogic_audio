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

#pragma once

#include "core-impl/Module.h"

extern "C" {
#include <hardware/audio.h>
#include <hardware/hardware.h>
}
#include <mutex>
#include <media/AudioParameter.h>
#include <media/TypeConverter.h>
#include <set>
#include <aidl/android/hardware/audio/core/IConfig.h>

namespace aidl::android::hardware::audio::core {
class AmlModule final : public Module  {
  public:
    AmlModule(std::unique_ptr<Configuration>&& config)
        : Module(Type::DEFAULT, std::move(config)), mIsPrimaryOutputExists(false) {
                waitForAlsaDevice();
                loadAmlAudiohal();
                loadConfigService();
                loadModuleConfigInfo();}
    void closeOutputStream(audio_stream_out_t* stream,int ioHandle);
    void closeInputStream(audio_stream_in_t* stream,int ioHandle);
    void setPrimaryStreamOutExists(bool exist) {
        mIsPrimaryOutputExists = exist;
    }
    bool isPrimaryStreamOutExist() {
        return mIsPrimaryOutputExists;
    }

    static std::shared_ptr<Module> createInstance(Type type,
                                                  std::unique_ptr<Configuration>&& config);
    static const SupportedPlaybackRateFactors kSupportedPlaybackRateFactors;
  protected:
    ndk::ScopedAStatus getTelephony(std::shared_ptr<ITelephony>* _aidl_return) override;
    ndk::ScopedAStatus getBluetooth(std::shared_ptr<IBluetooth>* _aidl_return) override;
    ndk::ScopedAStatus createInputStream(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SinkMetadata& sinkMetadata,
            const std::vector<::aidl::android::media::audio::common::MicrophoneInfo>& microphones,
            std::shared_ptr<StreamIn>* result) override;
    ndk::ScopedAStatus createOutputStream(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SourceMetadata& sourceMetadata,
            const std::optional<::aidl::android::media::audio::common::AudioOffloadInfo>&
                    offloadInfo,
            std::shared_ptr<StreamOut>* result) override;
    int32_t getNominalLatencyMs(
            const ::aidl::android::media::audio::common::AudioPortConfig& portConfig) override;
    ndk::ScopedAStatus calculateBufferSizeFrames(
            const ::aidl::android::media::audio::common::AudioFormatDescription &format,
            int32_t latencyMs, int32_t sampleRateHz, int32_t *bufferSizeFrames);
    ndk::ScopedAStatus openOutputStream(
            const ::aidl::android::hardware::audio::core::IModule::OpenOutputStreamArguments&
                    in_args,
            ::aidl::android::hardware::audio::core::IModule::OpenOutputStreamReturn* _aidl_return)
            override;
    ndk::ScopedAStatus openInputStream(
            const ::aidl::android::hardware::audio::core::IModule::OpenInputStreamArguments&
                    in_args,
            ::aidl::android::hardware::audio::core::IModule::OpenInputStreamReturn* _aidl_return)
            override;
    ndk::ScopedAStatus getSupportedPlaybackRateFactors(
            SupportedPlaybackRateFactors* _aidl_return) override;
    ndk::ScopedAStatus setMasterVolume(float in_volume) override;
    ndk::ScopedAStatus getMasterVolume(float* _aidl_return) override;
    ndk::ScopedAStatus setMasterMute(bool in_mute) override;
    ndk::ScopedAStatus getMasterMute(bool* _aidl_return) override;
    ndk::ScopedAStatus setMicMute(bool in_mute) override;
    ndk::ScopedAStatus getMicMute(bool* _aidl_return) override;
    ndk::ScopedAStatus updateScreenState(bool in_isTurnedOn) override;
    ndk::ScopedAStatus updateScreenRotation(
            ::aidl::android::hardware::audio::core::IModule::ScreenRotation in_rotation) override;
    ndk::ScopedAStatus generateHwAvSyncId(int32_t* _aidl_return) override;
    ndk::ScopedAStatus setAudioPatch(const AudioPatch& in_requested,
                                     AudioPatch* _aidl_return) override;
    ndk::ScopedAStatus resetAudioPatch(int32_t in_patchId) override;
    ndk::ScopedAStatus updateAudioMode(
            ::aidl::android::media::audio::common::AudioMode in_mode) override;
    ndk::ScopedAStatus setAudioPortConfig(
            const ::aidl::android::media::audio::common::AudioPortConfig& in_requested,
            ::aidl::android::media::audio::common::AudioPortConfig* out_suggested,
            bool* _aidl_return) override;
    ndk::ScopedAStatus connectExternalDevice(
            const ::aidl::android::media::audio::common::AudioPort& in_templateIdAndAdditionalData,
            ::aidl::android::media::audio::common::AudioPort* _aidl_return) override;
    void onExternalDeviceConnectionChanged(
            const ::aidl::android::media::audio::common::AudioPort& audioPort, bool connected) override;

    std::vector<::aidl::android::media::audio::common::MicrophoneInfo> getMicrophoneInfos();

    ndk::ScopedAStatus populateConnectedDevicePort(
            ::aidl::android::media::audio::common::AudioPort* audioPort, int32_t nextPortId);
#if PLATFORM_SDK_VERSION == 35
    ndk::ScopedAStatus createMmapBuffer(
            const ::aidl::android::hardware::audio::core::StreamContext& context,
            ::aidl::android::hardware::audio::core::StreamDescriptor* desc);
#else
    ndk::ScopedAStatus createMmapBuffer(
            const ::aidl::android::media::audio::common::AudioPortConfig& portConfig,
            int32_t bufferSizeFrames, int32_t frameSizeBytes, MmapBufferDescriptor* desc) override;
#endif
    ndk::ScopedAStatus getVendorParameters(const std::vector<std::string>& in_ids,
                                           std::vector<VendorParameter>* _aidl_return) override;
    ndk::ScopedAStatus setVendorParameters(const std::vector<VendorParameter>& in_parameters,
                                           bool in_async) override;

    binder_status_t dump(int fd, const char** args, uint32_t numArgs) override;

  private:
    std::mutex mOpenOutputMutex;
    std::mutex mOpenInputMutex;
    ChildInterface<ITelephony> mTelephony;
    ChildInterface<IBluetooth> mBluetooth;
    audio_hw_device_t* mHWDevice = nullptr;
    std::multimap<int, audio_stream_out_t*> mAmlOutStreams;
    std::multimap<int, audio_stream_in_t*> mAmlInStreams;
    std::set<int32_t> mRetryportIds;
    audio_patch_handle_t AML_HAL_INVALID_PATCH_HANDLE = -1;
    std::set<audio_patch_handle_t> mHalBypassPatchIds;
    bool mIsPrimaryOutputExists;
    std::shared_ptr<::aidl::android::hardware::audio::core::IConfig> mConfig;
    std::unique_ptr<::aidl::android::hardware::audio::core::SurroundSoundConfig> mSurroundSoundConfig;
    /* Workaroud:
     * 1. It will create AudioPatch multiple times to audio_hal in the checkOutputsForDevice
     * function when connecting an output device, creating AudioPatch will cause audio output device
     * routing to currently connected device. (eg: BT > HDMI ARC, when BT is playing and an ARC
     * device plugged in, the BT speaker will glitch.)
     * 2. So, It sets a parameter "1" to audio_hal before calling checkOutputsForDevice, sets a
     * parameter "0" to audio_hal after connecting failed.
     * 1). set <hal_param_connecting_output_device=1>
     * 2). do not routing in audio_hal
     * 3). set <hal_param_connecting_output_device=0> / get <supEncapsulationMetadataTypes>
     */
    bool mIsConnectingOutputDevice = false;

    void loadAmlAudiohal();
    int loadAudioInterface(const char* if_name, audio_hw_device_t** dev);
    void loadConfigService();
    size_t getInputBufferSizeFrames(audio_config_t config);

    void loadModuleConfigInfo();
    static bool waitForAlsaDevice();
    int mHdmiTunnelDirectOutputPortid = -1;
    int mHdmiDirectOutputPortid = -1;
    int mBuiltInMicMixPortid = -1;
    int mBtScoMicMixPortid = -1;
};


}  // namespace aidl::android::hardware::audio::core
