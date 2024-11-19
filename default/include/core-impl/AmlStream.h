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

#include <vector>

#include "StreamAlsa.h"
#include "StreamSwitcher.h"
#include <hardware/audio.h>
#include "core-impl/Stream.h"
#include <media/AudioParameter.h>

namespace aidl::android::hardware::audio::core {

class AmlStream : public StreamCommonImpl {
  public:
    AmlStream(StreamContext* context, const Metadata& metadata,audio_stream_out_t* HWStreamOut,audio_stream_in_t* HWStreamIn);
    ::android::status_t init() override;
    ::android::status_t drain(StreamDescriptor::DrainMode) override;
    ::android::status_t start() override;
    ::android::status_t transfer(void* buffer, size_t frameCount, size_t* actualFrameCount,
                                 int32_t* latencyMs) override;
    ::android::status_t refinePosition(StreamDescriptor::Position* position) override;
    ::android::status_t getMmapPositionAndLatency(StreamDescriptor::Position* position,int32_t* latency) override;
    ::android::status_t pause() override;
    ::android::status_t flush() override;
    ::android::status_t standby() override;
    void shutdown() override;
    ndk::ScopedAStatus updateHwAvSyncId(int32_t in_hwAvSyncId) override;
    ndk::ScopedAStatus setConnectedDevices(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices)
            override;
    ndk::ScopedAStatus initInstance(
        const std::shared_ptr<StreamCommonInterface>& delegate) override;
    ndk::ScopedAStatus getVendorParameters(const std::vector<std::string>& in_ids,
                                           std::vector<VendorParameter>* _aidl_return) override;
    ndk::ScopedAStatus setVendorParameters(const std::vector<VendorParameter>& in_parameters,
                                           bool in_async) override;

  protected:
    const bool mIsAsynchronous;
    const size_t mBufferSizeFrames;
    const size_t mFrameSizeBytes;
    const int mSampleRate;
    const bool mIsInput;
    bool mIsPrimaryOutput = false;
    std::atomic<StreamDescriptor::State> AmlState = StreamDescriptor::State::STANDBY;
    audio_stream_out_t* mHWStreamOut;
    audio_stream_in_t* mHWStreamIn;
};

class AmlStreamIn final : public StreamIn, public StreamSwitcher, public StreamInHwGainHelper {
  public:
    friend class ndk::SharedRefBase;
    AmlStreamIn(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SinkMetadata& sinkMetadata,
            const std::vector<::aidl::android::media::audio::common::MicrophoneInfo>& microphones,audio_hw_device_t* HWDevice);

  private:
    audio_hw_device_t* mHWDevice;
    audio_stream_in_t* mHWStreamIn;

    static bool useStubStream(const ::aidl::android::media::audio::common::AudioDevice& device);
    DeviceSwitchBehavior switchCurrentStream(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices)
            override;
    std::unique_ptr<StreamCommonInterfaceEx> createNewStream(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices,
            StreamContext* context, const Metadata& metadata) override;
    void onClose(StreamDescriptor::State) override ;
    ndk::ScopedAStatus getHwGain(std::vector<float>* _aidl_return) override;
    ndk::ScopedAStatus setHwGain(const std::vector<float>& in_channelGains) override;
    ndk::ScopedAStatus getActiveMicrophones(
            std::vector<::aidl::android::media::audio::common::MicrophoneDynamicInfo>* _aidl_return)
            override;
    ndk::ScopedAStatus setConnectedDevices(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices)
            override;
    binder_status_t amldump(int fd, const char** args, uint32_t numArgs) override;
};

class AmlStreamOut final : public StreamOut,
                               public StreamSwitcher,
                               public StreamOutHwVolumeHelper {
  public:
    friend class ndk::SharedRefBase;
    AmlStreamOut(StreamContext&& context,
                     const ::aidl::android::hardware::audio::common::SourceMetadata& sourceMetadata,
                     const std::optional<::aidl::android::media::audio::common::AudioOffloadInfo>&
                             offloadInfo,audio_hw_device_t* HWDevice);

    ndk::ScopedAStatus updateMetadataCommon(const Metadata& metadata) override;
    ndk::ScopedAStatus createMmapBuffer(::aidl::android::hardware::audio::core::StreamDescriptor* desc) override;

  private:
    audio_hw_device_t* mHWDevice;
    audio_stream_out_t* mHWStreamOut;
    static bool useStubStream(const ::aidl::android::media::audio::common::AudioDevice& device);

    DeviceSwitchBehavior switchCurrentStream(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices)
            override;
    std::unique_ptr<StreamCommonInterfaceEx> createNewStream(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices,
            StreamContext* context, const Metadata& metadata) override;
    void onClose(StreamDescriptor::State) override;

    ndk::ScopedAStatus getHwVolume(std::vector<float>* _aidl_return) override;
    ndk::ScopedAStatus setHwVolume(const std::vector<float>& in_channelVolumes) override;

    ndk::ScopedAStatus setConnectedDevices(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices)
            override;
    binder_status_t amldump(int fd, const char** args, uint32_t numArgs) override;
};

}  // namespace aidl::android::hardware::audio::core
