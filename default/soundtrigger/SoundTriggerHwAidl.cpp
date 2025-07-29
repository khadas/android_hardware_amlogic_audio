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
using ::aidl::android::media::soundtrigger::SoundModel;
using ::aidl::android::media::soundtrigger::Properties;
using ::aidl::android::hardware::soundtrigger3::ISoundTriggerHwCallback;
using ::aidl::android::media::soundtrigger::PhraseSoundModel;
using ::aidl::android::media::soundtrigger::RecognitionConfig;
using ::aidl::android::media::soundtrigger::ModelParameterRange;
using ::aidl::android::media::soundtrigger::ModelParameter;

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
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::registerGlobalCallback(const std::shared_ptr<ISoundTriggerHwGlobalCallback>& in_callback) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::loadSoundModel(const SoundModel& in_soundModel, const std::shared_ptr<ISoundTriggerHwCallback>& in_callback, int32_t* _aidl_return) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::loadPhraseSoundModel(const PhraseSoundModel& in_soundModel, const std::shared_ptr<ISoundTriggerHwCallback>& in_callback, int32_t* _aidl_return) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::unloadSoundModel(int32_t in_modelHandle) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::startRecognition(int32_t in_modelHandle, int32_t in_deviceHandle, int32_t in_ioHandle, const RecognitionConfig& in_config) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::stopRecognition(int32_t in_modelHandle) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::forceRecognitionEvent(int32_t in_modelHandle) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::queryParameter(int32_t in_modelHandle, ModelParameter in_modelParam, std::optional<ModelParameterRange>* _aidl_return) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::getParameter(int32_t in_modelHandle, ModelParameter in_modelParam, int32_t* _aidl_return) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus SoundTriggerHwAidl::setParameter(int32_t in_modelHandle, ModelParameter in_modelParam, int32_t in_value) {
    LOG(DEBUG) << __func__ << ": amlogic soundtrigger";
    return ndk::ScopedAStatus::ok();
}

}  // aidl::android::hardware::soundtrigger3
