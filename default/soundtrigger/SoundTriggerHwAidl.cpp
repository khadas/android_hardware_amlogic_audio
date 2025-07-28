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

#define LOG_TAG "SoundTriggerHwAidl"
#include "soundtrigger/SoundTriggerHwAidl.h"
#include <android-base/logging.h>
#include <android/log.h>

namespace aidl::android::hardware::soundtrigger3 {
using ::aidl::android::hardware::soundtrigger3::ISoundTriggerHwGlobalCallback;
using ::aidl::android::hardware::soundtrigger3::ISoundTriggerHwCallback;
using ::aidl::android::media::soundtrigger::PhraseSoundModel;
using ::aidl::android::media::soundtrigger::RecognitionConfig;
using ::aidl::android::media::soundtrigger::ModelParameterRange;
using ::aidl::android::media::soundtrigger::ModelParameter;
using ::aidl::android::media::soundtrigger::PhraseRecognitionExtra;
using ::aidl::android::media::soundtrigger::PhraseRecognitionEvent;
using ::aidl::android::media::soundtrigger::ConfidenceLevel;
using ::aidl::android::media::soundtrigger::RecognitionEvent;
using ::aidl::android::media::soundtrigger::SoundModel;
using ::aidl::android::media::soundtrigger::Properties;
using ::aidl::android::media::audio::common::AudioChannelLayout;
using ::aidl::android::media::audio::common::PcmType;

SoundTriggerHwAidl::SoundTriggerHwAidl() {
    loadSoundTriggerHW();
}

void SoundTriggerHwAidl::loadSoundTriggerHW(){
    const hw_module_t* mod;
    int rc;
    LOG(DEBUG) << __func__ << " load amlogic SoundTriggerHW ";
    const char* mModuleName = "primary";
    rc = hw_get_module_by_class(SOUND_TRIGGER_HARDWARE_MODULE_ID, mModuleName, &mod);
    if (rc != 0) {
        LOG(ERROR) << __func__ << "couldn't load sound trigger module:"
                   << SOUND_TRIGGER_HARDWARE_MODULE_ID << "." << mModuleName << ", ERROR:" << strerror(-rc);
        return;
    }
    rc = sound_trigger_hw_device_open(mod, &mHwDevice);
    if (rc != 0) {
        LOG(ERROR) << __func__ << "couldn't open sound trigger hw device in"
                   << SOUND_TRIGGER_HARDWARE_MODULE_ID << "." << mModuleName << ", ERROR:" << strerror(-rc);
        mHwDevice = nullptr;
        return;
    }
    LOG(DEBUG) << __func__ << "load amlogic SoundTriggerHW succeed, mHwDevice:" << mHwDevice;
}

ndk::ScopedAStatus SoundTriggerHwAidl::getProperties(::aidl::android::media::soundtrigger::Properties* _aidl_return) {
    ALOGV("%s", __func__);
    struct sound_trigger_properties halProperties;

    mHwDevice->get_properties(mHwDevice, &halProperties);
    convertPropertiesFromHal(_aidl_return, &halProperties);

    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::registerGlobalCallback(const std::shared_ptr<ISoundTriggerHwGlobalCallback>& in_callback) {
    ALOGV("%s", __func__);
    return ndk::ScopedAStatus::ok();
}

std::shared_ptr<ISoundTriggerHwCallback> g_soundTriggerCallback;
struct sound_trigger_sound_model* g_halSoundModel;

void SoundTriggerHwAidl::convertSoundModelEventFromHal(
        PhraseRecognitionEvent* event,
        const struct sound_trigger_model_event* halEvent) {
}

void aidlsoundModelCallback_(struct sound_trigger_model_event* halEvent, void *cookie) {
    ALOGV("%s", __func__);
}

ndk::ScopedAStatus SoundTriggerHwAidl::loadSoundModel(const SoundModel& in_soundModel, const std::shared_ptr<ISoundTriggerHwCallback>& in_callback, int32_t* _aidl_return) {
    ALOGV("%s", __func__);
    return ndk::ScopedAStatus::ok();
}

::aidl::android::media::soundtrigger::SoundModel convertToSoundModel(const PhraseSoundModel& phraseModel) {
    ::aidl::android::media::soundtrigger::SoundModel soundModel;
    ALOGV("%s", __func__);

    soundModel.descriptor = phraseModel.common.descriptor;
    soundModel.type = phraseModel.common.type;
    soundModel.uuid = phraseModel.common.uuid;
    soundModel.vendorUuid = phraseModel.common.vendorUuid;
    soundModel.data = std::move(const_cast<::ndk::ScopedFileDescriptor&>(phraseModel.common.data));
    soundModel.dataSize = phraseModel.common.dataSize;

    return soundModel;
}

void SoundTriggerHwAidl::convertTriggerPhraseToHal(struct sound_trigger_phrase* halTriggerPhrase,
                                const ::aidl::android::media::soundtrigger::Phrase* triggerPhrase) {
    ALOGV("%s", __func__);
    halTriggerPhrase->id = triggerPhrase->id;
    halTriggerPhrase->recognition_mode = triggerPhrase->recognitionModes;
    unsigned int i;
    halTriggerPhrase->num_users =
            std::min((int)triggerPhrase->users.size(), SOUND_TRIGGER_MAX_USERS);
    for (i = 0; i < halTriggerPhrase->num_users; i++) {
        halTriggerPhrase->users[i] = triggerPhrase->users[i];
    }
    strlcpy(halTriggerPhrase->locale, triggerPhrase->locale.c_str(), SOUND_TRIGGER_MAX_LOCALE_LEN);
    strlcpy(halTriggerPhrase->text, triggerPhrase->text.c_str(), SOUND_TRIGGER_MAX_STRING_LEN);
}

struct sound_trigger_sound_model* SoundTriggerHwAidl::convertSoundModelToHal(
        const PhraseSoundModel* soundModel) {
    struct sound_trigger_sound_model* halModel = NULL;
    ALOGV("%s", __func__);

    if (soundModel->common.type == ::aidl::android::media::soundtrigger::SoundModelType::KEYPHRASE) {
        size_t allocSize =
                sizeof(struct sound_trigger_phrase_sound_model);
        struct sound_trigger_phrase_sound_model* halKeyPhraseModel =
                static_cast<struct sound_trigger_phrase_sound_model*>(malloc(allocSize));
        LOG_ALWAYS_FATAL_IF(halKeyPhraseModel == NULL,
                            "malloc failed for size %zu in convertSoundModelToHal PHRASE",
                            allocSize);

        const PhraseSoundModel* keyPhraseModel = soundModel;
        size_t i;

        for (i = 0; i < keyPhraseModel->phrases.size() && i < SOUND_TRIGGER_MAX_PHRASES; i++) {
            convertTriggerPhraseToHal(&halKeyPhraseModel->phrases[i], &keyPhraseModel->phrases[i]);
        }
        halKeyPhraseModel->num_phrases = (unsigned int)i;
        halModel = reinterpret_cast<struct sound_trigger_sound_model*>(halKeyPhraseModel);
        halModel->data_offset = sizeof(struct sound_trigger_phrase_sound_model);
    } else {
        size_t allocSize = sizeof(struct sound_trigger_sound_model);
        halModel = static_cast<struct sound_trigger_sound_model*>(malloc(allocSize));
        LOG_ALWAYS_FATAL_IF(halModel == NULL,
                            "malloc failed for size %zu in convertSoundModelToHal GENERIC",
                            allocSize);

        halModel->data_offset = sizeof(struct sound_trigger_sound_model);
    }
    halModel->type = (sound_trigger_sound_model_type_t)soundModel->common.type;
    halModel->data_size = soundModel->common.dataSize;

    return halModel;
}

ndk::ScopedAStatus SoundTriggerHwAidl::loadPhraseSoundModel(const PhraseSoundModel& in_soundModel, const std::shared_ptr<ISoundTriggerHwCallback>& in_callback, int32_t* _aidl_return) {
    struct sound_trigger_sound_model* halSoundModel;
    g_soundTriggerCallback = in_callback;
    ALOGV("%s", __func__);

    halSoundModel = convertSoundModelToHal(&in_soundModel);
    g_halSoundModel = halSoundModel;
    sound_model_handle_t halHandle = 1;
    mHwDevice->load_sound_model(mHwDevice, halSoundModel, aidlsoundModelCallback_, NULL,
                                      &halHandle);
    free(halSoundModel);

    *_aidl_return = halHandle;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::unloadSoundModel(int32_t in_modelHandle) {
    ALOGV("%s", __func__);
    mHwDevice->unload_sound_model(mHwDevice, in_modelHandle);
    return ndk::ScopedAStatus::ok();
}

static void convertRecognitionEventFromHal(RecognitionEvent *event, const struct sound_trigger_recognition_event *halEvent)
{
    ALOGV("%s", __func__);
    event->status = static_cast<::aidl::android::media::soundtrigger::RecognitionStatus>(halEvent->status);
    event->type = static_cast<::aidl::android::media::soundtrigger::SoundModelType>(halEvent->type);
    event->captureAvailable = halEvent->capture_available;
    event->captureDelayMs = halEvent->capture_delay_ms;
    event->capturePreambleMs = halEvent->capture_preamble_ms;
    event->triggerInData = halEvent->trigger_in_data;

    event->audioConfig = ::aidl::android::media::audio::common::AudioConfig{};
    event->audioConfig->base.sampleRate = halEvent->audio_config.sample_rate;

    AudioChannelLayout audio_config_channel_mask =
                          AudioChannelLayout::make<AudioChannelLayout::layoutMask>(
                                  2);
    event->audioConfig->base.channelMask = audio_config_channel_mask;
    event->audioConfig->base.format.type = ::aidl::android::media::audio::common::AudioFormatType::PCM;
    event->audioConfig->base.format.pcm = ::aidl::android::media::audio::common::PcmType::INT_16_BIT;
    event->data.push_back(40);
}

static void convertPhraseRecognitionExtraFromHal(
        PhraseRecognitionExtra* extra,
        const struct sound_trigger_phrase_recognition_extra* halExtra) {
    extra->id = halExtra->id;
    extra->recognitionModes = halExtra->recognition_modes;
    extra->confidenceLevel = halExtra->confidence_level;
    extra->levels.resize(halExtra->num_levels);
    for (unsigned int i = 0; i < halExtra->num_levels; i++) {
        extra->levels[i].userId = halExtra->levels[i].user_id;
        extra->levels[i].levelPercent = halExtra->levels[i].level;
    }
    ALOGV("convertPhraseRecognitionExtraFromHal");
}

static void convertPhaseRecognitionEventFromHal(
        PhraseRecognitionEvent *event,
        const struct sound_trigger_phrase_recognition_event* halEvent) {
    event->phraseExtras.resize(halEvent->num_phrases);
    for (unsigned int i = 0; i < halEvent->num_phrases; i++) {
        convertPhraseRecognitionExtraFromHal(&event->phraseExtras[i], &halEvent->phrase_extras[i]);
    }
    ALOGV("convertPhaseRecognitionEventFromHal");
    convertRecognitionEventFromHal(&event->common, &halEvent->common);
}

static void aidlRecognitionCallback_(struct sound_trigger_recognition_event *halEvent, void *cookie)
{
    PhraseRecognitionEvent event;
    int model;

    ALOGV("%s", __func__);
    model = halEvent->model;
    convertPhaseRecognitionEventFromHal(
                    &event, reinterpret_cast<sound_trigger_phrase_recognition_event*>(halEvent));
    g_soundTriggerCallback->phraseRecognitionCallback(model, event);
}

ndk::ScopedAStatus SoundTriggerHwAidl::startRecognition(int32_t in_modelHandle, int32_t in_deviceHandle, int32_t in_ioHandle, const RecognitionConfig& in_config) {
    int32_t ret;
    struct sound_trigger_recognition_config* halConfig;

    ALOGV("startRecognition");
    if (mHwDevice == NULL) {
        ret = -ENODEV;
    }
    halConfig =
            convertRecognitionConfigToHal((const RecognitionConfig*)& in_config);
    if (halConfig == NULL) {
        ret = -EINVAL;
    }
    ret = mHwDevice->start_recognition(mHwDevice, in_modelHandle, halConfig,
                                       aidlRecognitionCallback_, NULL);
    free(halConfig);

    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::stopRecognition(int32_t in_modelHandle) {
    ALOGV("%s", __func__);
    mHwDevice->stop_recognition(mHwDevice, in_modelHandle);

    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::forceRecognitionEvent(int32_t in_modelHandle) {
    ALOGV("%s", __func__);
    mHwDevice->stop_recognition(mHwDevice, in_modelHandle);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::queryParameter(int32_t in_modelHandle, ModelParameter in_modelParam, std::optional<ModelParameterRange>* _aidl_return) {
    ALOGV("%s", __func__);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::getParameter(int32_t in_modelHandle, ModelParameter in_modelParam, int32_t* _aidl_return) {
    ALOGV("%s", __func__);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::setParameter(int32_t in_modelHandle, ModelParameter in_modelParam, int32_t in_value) {
    ALOGV("%s", __func__);
    return ndk::ScopedAStatus::ok();
}

void SoundTriggerHwAidl::convertPropertiesFromHal(
        ::aidl::android::media::soundtrigger::Properties* Properties,
        const struct sound_trigger_properties* halProperties) {
    ALOGV("%s", __func__);
    Properties->implementor = halProperties->implementor;
    Properties->description = halProperties->description;
    Properties->version = halProperties->version;
    Properties->uuid = "73d8a066-29f9-3744-b206-a444ce4b45a6";
    Properties->supportedModelArch = "supportedModelArch";
    Properties->maxSoundModels = halProperties->max_sound_models;
    Properties->maxKeyPhrases = halProperties->max_key_phrases;
    Properties->maxUsers = halProperties->max_users;
    Properties->recognitionModes = halProperties->recognition_modes;
    Properties->captureTransition = halProperties->capture_transition;
    Properties->maxBufferMs = halProperties->max_buffer_ms;
    Properties->concurrentCapture = halProperties->concurrent_capture;
    Properties->triggerInEvent = halProperties->trigger_in_event;
    Properties->powerConsumptionMw = halProperties->power_consumption_mw;
    Properties->audioCapabilities = 10;
}

void SoundTriggerHwAidl::convertPhraseRecognitionExtraToHal(
        struct sound_trigger_phrase_recognition_extra* halExtra,
        const ::aidl::android::media::soundtrigger::PhraseRecognitionExtra* extra) {
    ALOGV("%s", __func__);
    halExtra->id = extra->id;
    halExtra->recognition_modes = extra->recognitionModes;
    halExtra->confidence_level = extra->confidenceLevel;

    unsigned int i;
    for (i = 0; i < extra->levels.size() && i < SOUND_TRIGGER_MAX_USERS; i++) {
        halExtra->levels[i].user_id = extra->levels[i].userId;
        halExtra->levels[i].level = extra->levels[i].levelPercent;
    }
    halExtra->num_levels = i;
}

struct sound_trigger_recognition_config* SoundTriggerHwAidl::convertRecognitionConfigToHal(
        const RecognitionConfig* config) {
    size_t allocSize = sizeof(struct sound_trigger_recognition_config) + config->data.size();
    struct sound_trigger_recognition_config* halConfig =
            static_cast<struct sound_trigger_recognition_config*>(malloc(allocSize));
    ALOGV("convertRecognitionConfigToHal");
    LOG_ALWAYS_FATAL_IF(halConfig == NULL,
                        "malloc failed for size %zu in convertRecognitionConfigToHal", allocSize);
    halConfig->capture_handle = 1;
    halConfig->capture_requested = config->captureRequested;
    unsigned int i;

    for (i = 0; i < config->phraseRecognitionExtras.size() && i < SOUND_TRIGGER_MAX_PHRASES; i++) {
        convertPhraseRecognitionExtraToHal(&halConfig->phrases[i], &config->phraseRecognitionExtras[i]);
    }
    halConfig->num_phrases = i;
    halConfig->data_offset = sizeof(struct sound_trigger_recognition_config);
    halConfig->data_size = config->data.size();
    uint8_t* dst = reinterpret_cast<uint8_t*>(halConfig) + halConfig->data_offset;
    const uint8_t* src = reinterpret_cast<const uint8_t*>(&config->data[0]);
    memcpy(dst, src, config->data.size());
    return halConfig;
}

}  // aidl::android::hardware::soundtrigger3
