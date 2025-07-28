/*
 * Copyright (C) 2024 The Android Open Source Project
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

#include <aidl/android/hardware/soundtrigger3/BnSoundTriggerHw.h>
extern "C" {
#include <hardware/audio.h>
#include <hardware/hardware.h>
#include <hardware/sound_trigger.h>
#include <system/sound_trigger.h>
}
#include <stdatomic.h>
#include <utils/KeyedVector.h>
#include <utils/Mutex.h>
#include <utils/threads.h>

namespace aidl::android::hardware::soundtrigger3 {

class SoundTriggerHwAidl : public ::aidl::android::hardware::soundtrigger3::BnSoundTriggerHw {
  public:
    SoundTriggerHwAidl();
  private:
    void loadSoundTriggerHW();
    sound_trigger_hw_device_t* mHwDevice;
    ::ndk::ScopedAStatus getProperties(::aidl::android::media::soundtrigger::Properties* _aidl_return) override;
    ::ndk::ScopedAStatus registerGlobalCallback(const std::shared_ptr<::aidl::android::hardware::soundtrigger3::ISoundTriggerHwGlobalCallback>& in_callback) override;
    ::ndk::ScopedAStatus loadSoundModel(const ::aidl::android::media::soundtrigger::SoundModel& in_soundModel, const std::shared_ptr<::aidl::android::hardware::soundtrigger3::ISoundTriggerHwCallback>& in_callback, int32_t* _aidl_return) override;
    ::ndk::ScopedAStatus loadPhraseSoundModel(const ::aidl::android::media::soundtrigger::PhraseSoundModel& in_soundModel, const std::shared_ptr<::aidl::android::hardware::soundtrigger3::ISoundTriggerHwCallback>& in_callback, int32_t* _aidl_return) override;
    ::ndk::ScopedAStatus unloadSoundModel(int32_t in_modelHandle) override;
    ::ndk::ScopedAStatus startRecognition(int32_t in_modelHandle, int32_t in_deviceHandle, int32_t in_ioHandle, const ::aidl::android::media::soundtrigger::RecognitionConfig& in_config) override;
    ::ndk::ScopedAStatus stopRecognition(int32_t in_modelHandle) override;
    ::ndk::ScopedAStatus forceRecognitionEvent(int32_t in_modelHandle) override;
    ::ndk::ScopedAStatus queryParameter(int32_t in_modelHandle, ::aidl::android::media::soundtrigger::ModelParameter in_modelParam, std::optional<::aidl::android::media::soundtrigger::ModelParameterRange>* _aidl_return) override;
    ::ndk::ScopedAStatus getParameter(int32_t in_modelHandle, ::aidl::android::media::soundtrigger::ModelParameter in_modelParam, int32_t* _aidl_return) override;
    ::ndk::ScopedAStatus setParameter(int32_t in_modelHandle, ::aidl::android::media::soundtrigger::ModelParameter in_modelParam, int32_t in_value) override;
    void convertPropertiesFromHal(::aidl::android::media::soundtrigger::Properties*, const struct sound_trigger_properties* halProperties);
    void convertPhraseRecognitionExtraToHal(struct sound_trigger_phrase_recognition_extra* halExtra, const ::aidl::android::media::soundtrigger::PhraseRecognitionExtra* extra);
    struct sound_trigger_recognition_config* convertRecognitionConfigToHal(const ::aidl::android::media::soundtrigger::RecognitionConfig* config);
    struct sound_trigger_sound_model* convertSoundModelToHal(const ::aidl::android::media::soundtrigger::PhraseSoundModel* soundModel);
    void convertTriggerPhraseToHal(struct sound_trigger_phrase* halTriggerPhrase, const ::aidl::android::media::soundtrigger::Phrase* triggerPhrase);
    void convertSoundModelEventFromHal(::aidl::android::media::soundtrigger::PhraseRecognitionEvent* event, const struct sound_trigger_model_event* halEvent);
};

}  // namespace vendor::audio::parserservice
