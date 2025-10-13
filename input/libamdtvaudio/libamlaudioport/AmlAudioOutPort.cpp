/*
 * Copyright (C) 2017 The Android Open Source Project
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

#define LOG_TAG "audio_hw_audioport_out"
//#define LOG_NDEBUG 0
#include <aidl/android/hardware/audio/core/IModule.h>
#include <android-base/chrono_utils.h>
#include <android/binder_enums.h>
#include "AudioHalBinderServiceUtil.h"
#include <AmlAudioOutPort.h>
#include <utils/Log.h>
#include "AudioHalBinderServiceUtil.h"
#define latency_key "hal_param_dtv_latencyms"

using namespace android;
using aidl::android::hardware::audio::core::IModule;
using aidl::android::hardware::audio::core::VendorParameter;
using ::android::AudioParameter;
using ::android::String8;
std::shared_ptr<IModule> module;
AudioHalBinderServiceUtil binderUtil;

void AmlAudioOutPort::ConnectToService() {
    module = IModule::fromBinder(binderUtil.connectToService("android.hardware.audio.core.IModule/default"));
    if (module == NULL) {
        ALOGI("connect audiohal service failed");
    }
    ALOGI("ConnectToService success");
}

#if 0
AmlAudioOutPort::AmlAudioOutPort(audio_stream_type_t streamType,
                    uint32_t sampleRate,
                    audio_format_t format,
                    audio_channel_mask_t channelMask,
                    audio_output_flags_t flags) {
    handle = -1;
    memset(&config,0,sizeof(struct audio_config));
    streamType = AUDIO_STREAM_MUSIC;
    config.sample_rate = sampleRate;
    config.format = format;
    config.channel_mask = channelMask;

    audio_output_flags_t customFlags = (config.format == AUDIO_FORMAT_IEC61937)
                    ? (audio_output_flags_t)(flags | AUDIO_OUTPUT_FLAG_IEC958_NONAUDIO)
                    : flags;

    status_t status = android::openOutputStream(
                handle,
                devices,
                customFlags,
                &config,
                &address,
                &outStream);
    ALOGI("AudioStreamOut::open(), HAL returned "
            " stream %p, sampleRate %d, Format %#x, "
            "channelMask %#x, status %d",
            outStream.get(),
            config.sample_rate,
            config.format,
            config.channel_mask,
            status);
    if (status == NO_ERROR) {
        ALOGI("get outStream success");
    }
    if (flags == (audio_output_flags_t)(AUDIO_OUTPUT_FLAG_HW_AV_SYNC|AUDIO_OUTPUT_FLAG_DIRECT)) {
        outStream->setParameters(String8("hw_av_sync=12345678"));
    }
}
#endif

AmlAudioOutPort::AmlAudioOutPort() {
    ALOGI("%s %p", __FUNCTION__, this);
    ConnectToService();
}
AmlAudioOutPort::~AmlAudioOutPort() {
    ALOGI("%s %p", __FUNCTION__, this);
}
#if 0
status_t AmlAudioOutPort::standby() {
    return outStream->standby();
}

status_t AmlAudioOutPort::start() {
    return outStream->start();
}
void    AmlAudioOutPort::stop() {
           outStream->stop();
}
void    AmlAudioOutPort::flush() {
        outStream->flush();
}
void    AmlAudioOutPort::pause() {
    outStream->pause();
}
status_t    AmlAudioOutPort::resume() {
    return outStream->resume();
}
status_t    AmlAudioOutPort::setVolume(float left, float right) {
    return outStream->setVolume(left,right);
}
status_t    AmlAudioOutPort::setVolume(float volume) {
    return setVolume(volume,volume);
}
status_t    AmlAudioOutPort::getPosition(uint32_t *position) {
    return outStream->getRenderPosition(position);
}
ssize_t     AmlAudioOutPort::write(const void* buffer, size_t size, bool blocking) {
    size_t written = 0;
    ALOGV("blocking:%d  ",blocking);
    return outStream->write(buffer,size,&written);
}
#endif
status_t AmlAudioOutPort::setParameters(const String8& keyValuePairs) {
    status_t err = NO_ERROR;
    std::vector<VendorParameter> set_params;
    String8 paramsAndValues;
    if (!keyValuePairs.empty()) {
        paramsAndValues.setTo(keyValuePairs);
        AudioParameter VendorPara(paramsAndValues);
        for (int i = 0; i <  static_cast<int>(VendorPara.size()); i++) {
            String8 key,value;
            VendorPara.getAt(i,key,value);
            VendorParameter vendorparameter{.id = std::string(key.c_str())};
            VendorParameter vendorparametervalue{.id = std::string(value.c_str())};
            vendorparameter.ext.setParcelable(vendorparametervalue);
            set_params.push_back(vendorparameter);
        }
    } else {
        paramsAndValues.clear();
        ALOGE("keyValuePairs is empty, return ");
        return err;
    }
    module->setVendorParameters(set_params,true);
    ALOGI("setParameters:%s, err=%d", keyValuePairs.c_str(), err);
    return err;

}

String8  AmlAudioOutPort::getParameters(const String8& keys) {

    std::vector<VendorParameter> parameters;
    std::vector<std::string> in_ids;
    in_ids.push_back(static_cast<std::string>(keys));
    module->getVendorParameters(in_ids, &parameters);
    AudioParameter param;
    for (const auto& p : parameters) {
        std::optional<VendorParameter> VendorParamvalue;
        if (p.ext.getParcelable(&VendorParamvalue) != ::android::OK || !VendorParamvalue.has_value()) {
           return String8("");
        }
        param.add(String8(p.id.c_str()),String8(VendorParamvalue->id.c_str()));
    }
    return param.toString();

}
#if 0
status_t AmlAudioOutPort::createAudioPatch() {
    status_t err = NO_ERROR;
    const struct audio_port_config sources = { .id = 1,
        .role = AUDIO_PORT_ROLE_SOURCE,
        .type = AUDIO_PORT_TYPE_DEVICE,
        .ext = {.device =
               {.type = AUDIO_DEVICE_IN_TV_TUNER}
        }
    };

    const struct audio_port_config sinks = { .id = 2,
        .role = AUDIO_PORT_ROLE_SINK,
        .type = AUDIO_PORT_TYPE_DEVICE,
        .ext = {.device =
               {.type = AUDIO_DEVICE_OUT_HDMI}
        }
    };

    err = mHWDevice->create_audio_patch(mHWDevice,
                            1,
                            &sources,
                            1,
                            &sinks,
                            &patch);
    return err;

}

status_t AmlAudioOutPort::releaseAudioPatch() {
    status_t err = NO_ERROR;
     if (patch != 0) {
        err = mHWDevice->release_audio_patch(mHWDevice, patch);
    }
     return err;
}
#endif
