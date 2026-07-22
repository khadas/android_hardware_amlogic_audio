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

#include <mutex>
#include <vector>

#include "core-impl/AmlModule.h"
#include <hardware/audio.h>
#include "core-impl/Stream.h"
#include <media/AudioParameter.h>
#include <vector>

#include <aidl/android/hardware/audio/effect/IEffect.h>
#include <aidl/android/hardware/audio/effect/IFactory.h>
#include <aidl/android/media/audio/common/AudioChannelLayout.h>
#include <android/binder_auto_utils.h>
#include <fmq/AidlMessageQueue.h>
#include <system/audio_aidl_utils.h>
#include <system/audio_effects/aidl_effects_utils.h>
#include <system/audio_effects/effect_uuid.h>

#include "amleffect/AmlEffectHalAidl.h"
#include "amleffect/AmlEffectCallback.h"

//using ::aidl::android::hardware::audio::effect;

namespace aidl::android::hardware::audio::core {

class AmlStream : public StreamCommonImpl {
public:
    AmlStream(StreamContext* context, const Metadata& metadata,audio_stream_out_t* HWStreamOut,audio_stream_in_t* HWStreamIn,AmlModule* amlModule);
#if PLATFORM_SDK_VERSION == 35
    ::android::status_t init() override;
#else
    ::android::status_t init(DriverCallbackInterface*) override;
#endif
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
    // Overridden methods of 'StreamCommonImpl', called on a Binder thread.
    ndk::ScopedAStatus setConnectedDevices(const ConnectedDevices& devices) override;

    ndk::ScopedAStatus updateHwAvSyncId(int32_t in_hwAvSyncId) override;
    ndk::ScopedAStatus getVendorParameters(const std::vector<std::string>& in_ids,
                                           std::vector<VendorParameter>* _aidl_return) override;
    ndk::ScopedAStatus setVendorParameters(const std::vector<VendorParameter>& in_parameters,
                                           bool in_async) override;

    //Effect APIs
    static AmlEffectCallbacks LegacyEffectCallbacks;

    using AmlEffectKey = ::ndk::SpAIBinder;
    ndk::ScopedAStatus addEffect(
      const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& in_effect)
      override;

    ndk::ScopedAStatus removeEffect(
      const std::shared_ptr<::aidl::android::hardware::audio::effect::IEffect>& in_effect)
      override;

    ::android::sp<effect::AmlEffectHalAidl> getEffectClient_l(int type);

    ::android::status_t postProcess(void *buffer, size_t bytes);
    ::android::status_t vxExtProcess(void *buffer, size_t bytes);
    ::android::status_t command(int type,
                              uint32_t cmdCode,
                              uint32_t cmdSize,
                              void* pCmdData,
                              uint32_t* replySize,
                              void* pReplyData);
    static void nativeCProcess(void* userData, void* buffer, size_t bytes);
    static void nativeVxExtProcess(void* userData, void* buffer, size_t bytes);
    static int  nativeCommand(void* userData, int type,
                              uint32_t cmdCode,
                              uint32_t cmdSize,
                              void* pCmdData,
                              uint32_t* replySize,
                              void* pReplyData);
    //End of Effect APIs

protected:
    const bool mIsAsynchronous;
    const size_t mBufferSizeFrames;
    const size_t mFrameSizeBytes;
    const int mSampleRate;
    const bool mIsInput;
    const int mIoHandle;
    AmlModule* mAmlModule;
    audio_stream_out_t* mHWStreamOut;
    audio_stream_in_t* mHWStreamIn;
    bool mIsPrimaryOutput = false;

    std::vector<::android::sp<effect::AmlEffectHalAidl>> mSortedEffects;
    std::map<AmlEffectKey, ::android::sp<effect::AmlEffectHalAidl>> mEffectClientsMap;
    ::android::sp<effect::AmlEffectHalAidl> mVirtualxEffect;
    bool mVxIsRunning;
    int mVxInputChannels;
    std::mutex mEffectMutex;
};

class AmlStreamIn final : public StreamIn, public AmlStream, public StreamInHwGainHelper {
  public:
    friend class ndk::SharedRefBase;
    AmlStreamIn(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SinkMetadata& sinkMetadata,
            const std::vector<::aidl::android::media::audio::common::MicrophoneInfo>& microphones,audio_stream_in_t* HWStreamIn,AmlModule* amlModule);

  private:
    void onClose(StreamDescriptor::State) override { defaultOnClose(); }
    ndk::ScopedAStatus getHwGain(std::vector<float>* _aidl_return) override;
    ndk::ScopedAStatus setHwGain(const std::vector<float>& in_channelGains) override;
    ndk::ScopedAStatus getActiveMicrophones(
            std::vector<::aidl::android::media::audio::common::MicrophoneDynamicInfo>* _aidl_return)
            override;
    binder_status_t dump(int fd, const char** args, uint32_t numArgs) override;
};

class AmlStreamOut final : public StreamOut,
                               public AmlStream,
                               public StreamOutHwVolumeHelper {
  public:
    friend class ndk::SharedRefBase;
    AmlStreamOut(StreamContext&& context,
                     const ::aidl::android::hardware::audio::common::SourceMetadata& sourceMetadata,
                     const std::optional<::aidl::android::media::audio::common::AudioOffloadInfo>&
                             offloadInfo,audio_stream_out_t* HWStreamOut, AmlModule* amlModule);

  private:
    void onClose(StreamDescriptor::State) override { defaultOnClose(); }
    ndk::ScopedAStatus getHwVolume(std::vector<float>* _aidl_return) override;
    ndk::ScopedAStatus setHwVolume(const std::vector<float>& in_channelVolumes) override;
    ndk::ScopedAStatus getPlaybackRateParameters(
            ::aidl::android::media::audio::common::AudioPlaybackRate* _aidl_return) override;
    ndk::ScopedAStatus setPlaybackRateParameters(
            const ::aidl::android::media::audio::common::AudioPlaybackRate& in_playbackRate)
            override;
    void updateHwSourceMetadata(const ::aidl::android::hardware::audio::common::SourceMetadata& metadata);
    ndk::ScopedAStatus updateMetadata(
            const ::aidl::android::hardware::audio::common::SourceMetadata& in_sourceMetadata) override;
    ndk::ScopedAStatus getAudioDescriptionMixLevel(float* _aidl_return) override;
    ndk::ScopedAStatus setAudioDescriptionMixLevel(float in_leveldB) override;
    ndk::ScopedAStatus getDualMonoMode(
            ::aidl::android::media::audio::common::AudioDualMonoMode* _aidl_return) override;
    ndk::ScopedAStatus setDualMonoMode(
            ::aidl::android::media::audio::common::AudioDualMonoMode in_mode) override;
    void setEventAndLatencyModeCallback();
    static int outEventCallback(stream_event_callback_type_t event, void* param, void* cookie);
    static void latencyModeCallback(audio_latency_mode_t* modes, size_t num_modes, void* cookie);
    binder_status_t dump(int fd, const char** args, uint32_t numArgs) override;
};

}  // namespace aidl::android::hardware::audio::core
