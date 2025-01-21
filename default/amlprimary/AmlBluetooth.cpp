/*
 * Copyright (C) 2022 The Android Open Source Project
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

#define LOG_TAG "AHAL_AmlBluetooth"
#include <android-base/logging.h>

#include "core-impl/AmlBluetooth.h"
#include <media/AidlConversionCppNdk.h>
#include <amlprimary/AmlAidlConversion.h>

using aidl::android::media::audio::common::Boolean;
using aidl::android::media::audio::common::Float;
using aidl::android::media::audio::common::Int;
using ::android::String8;
using ::android::AudioParameter;

namespace aidl::android::hardware::audio::core {

AmlBluetooth::AmlBluetooth(audio_hw_device_t* HWDevice) {
    mScoConfig.isEnabled = Boolean{false};
    mScoConfig.isNrecEnabled = Boolean{false};
    mScoConfig.mode = ScoConfig::Mode::SCO;
    mHfpConfig.isEnabled = Boolean{false};
    mHfpConfig.sampleRate = Int{8000};
    mHfpConfig.volume = Float{HfpConfig::VOLUME_MAX};
    mHWDevice = HWDevice;
}

ndk::ScopedAStatus AmlBluetooth::setScoConfig(const ScoConfig& in_config, ScoConfig* _aidl_return) {
    if (in_config.isEnabled.has_value()) {
        mScoConfig.isEnabled = in_config.isEnabled;
        AudioParameter param;
        param.add(String8(AudioParameter::keyBtSco), String8(in_config.isEnabled.value().value ? AudioParameter::valueOn : AudioParameter::valueOff));
        LOG(DEBUG) << __func__ << "param: " << param.toString();
        AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
    }
    if (in_config.isNrecEnabled.has_value()) {
        mScoConfig.isNrecEnabled = in_config.isNrecEnabled;
        AudioParameter param;
        param.add(String8(AudioParameter::keyBtNrec), String8(in_config.isNrecEnabled.value().value ? AudioParameter::valueOn : AudioParameter::valueOff));
        LOG(DEBUG) << __func__ << "param: " << param.toString();
        AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
    }
    if (in_config.mode != ScoConfig::Mode::UNSPECIFIED) {
        mScoConfig.mode = in_config.mode;
        AudioParameter param;
        if (in_config.mode == ScoConfig::Mode::SCO_WB) {
            param.add(String8(AudioParameter::keyBtScoWb), String8(AudioParameter::valueOn));
        } else if (in_config.mode == ScoConfig::Mode::SCO) {
            param.add(String8(AudioParameter::keyBtScoWb), String8(AudioParameter::valueOff));
        }
        LOG(DEBUG) << __func__ << "param: " << param.toString();
        AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
    }
    if (in_config.debugName.has_value()) {
        mScoConfig.debugName = in_config.debugName;
        AudioParameter param;
        param.add(String8(AudioParameter::keyBtScoHeadsetName), String8(in_config.debugName.value().c_str()));
        LOG(DEBUG) << __func__ << "param: " << param.toString();
        AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
    }
    *_aidl_return = mScoConfig;
    LOG(DEBUG) << __func__ << ": received " << in_config.toString() << ", returning "
               << _aidl_return->toString();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus AmlBluetooth::setHfpConfig(const HfpConfig& in_config, HfpConfig* _aidl_return) {
    if (in_config.sampleRate.has_value() && in_config.sampleRate.value().value <= 0) {
        LOG(ERROR) << __func__ << ": invalid sample rate: " << in_config.sampleRate.value().value;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    if (in_config.volume.has_value() && (in_config.volume.value().value < HfpConfig::VOLUME_MIN ||
                                         in_config.volume.value().value > HfpConfig::VOLUME_MAX)) {
        LOG(ERROR) << __func__ << ": invalid volume: " << in_config.volume.value().value;
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    if (in_config.isEnabled.has_value()) {
        mHfpConfig.isEnabled = in_config.isEnabled;
        AudioParameter param;
        param.add(String8(AudioParameter::keyBtHfpEnable), String8(in_config.isEnabled.value().value ? AudioParameter::valueTrue : AudioParameter::valueFalse));
        LOG(DEBUG) << __func__ << "param: " << param.toString();
        AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
    }
    if (in_config.sampleRate.has_value()) {
        mHfpConfig.sampleRate = in_config.sampleRate;
        AudioParameter param;
        param.addInt(String8(AudioParameter::keyBtHfpSamplingRate),in_config.sampleRate.value().value);
        LOG(DEBUG) << __func__ << "param: " << param.toString();
        AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
    }
    if (in_config.volume.has_value()) {
        mHfpConfig.volume = in_config.volume;
        AudioParameter param;
        param.addInt(String8(AudioParameter::keyBtHfpVolume), static_cast<int>(in_config.volume.value().value));
        LOG(DEBUG) << __func__ << "param: " << param.toString();
        AmlAidlConversion::analyzeScopedAStatus("mHWDevice","set_parameters",mHWDevice->set_parameters(mHWDevice, param.toString().c_str()));
    }
    *_aidl_return = mHfpConfig;
    LOG(DEBUG) << __func__ << ": received " << in_config.toString() << ", returning "
               << _aidl_return->toString();
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::audio::core
