/*
 * Copyright (C) 2024 Amlogic Corporation.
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


#ifdef __cplusplus
extern "C" {
#endif
#include "audio_hw_resource_def.h"

struct aml_audio_device;
//enum OUT_PORT;

#define AML_MAX_AUDIO_DEVICE_STR_COUNT              256


int32_t aml_audio_device_create(void** ppHandle);
int32_t aml_audio_device_destroy(void** ppHandle);
int32_t aml_audio_device_add(void* pHandle, audio_devices_t device);
int32_t aml_audio_device_remove(void* pHandle, audio_devices_t device);

bool aml_audio_device_contains(void* pHandle, audio_devices_t device);
bool aml_audio_device_contains_all(void* pHandle, void* pTargetHandle);
static inline bool aml_audio_device_contains_out_arc(void* pHandle) {
    return aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_HDMI_ARC) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_HDMI_EARC);
}
static inline bool aml_audio_device_contains_out_sco(void* pHandle) {
    return aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLUETOOTH_SCO) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT);
}
static inline bool aml_audio_device_contains_out_a2dp(void* pHandle) {
    return aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLUETOOTH_A2DP) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER);
}
static inline bool aml_audio_device_contains_out_le_audio(void* pHandle) {
    return aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLE_HEADSET) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLE_SPEAKER) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_BLE_BROADCAST);
}
static inline bool aml_audio_device_contains_out_usb(void* pHandle) {
    return aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_USB_ACCESSORY) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_USB_DEVICE) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_USB_HEADSET);
}
static inline bool aml_audio_device_contains_out_headphone(void* pHandle) {
    return aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_WIRED_HEADSET) ||
            aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_WIRED_HEADPHONE);
}
/* Multi-ch speaker output should send stereo unprocessed data to these sinks */
static inline bool aml_audio_device_contains_out_stereo(void* pHandle) {
    return aml_audio_device_contains_out_sco(pHandle) || aml_audio_device_contains_out_a2dp(pHandle) ||
        aml_audio_device_contains_out_le_audio(pHandle) || aml_audio_device_contains_out_usb(pHandle) ||
        aml_audio_device_contains_out_headphone(pHandle);
}

bool aml_audio_device_equal(void* pHandle1, void* pHandle2);
int32_t aml_audio_device_assign(void* pHandle1Dst, void* pHandleSrc);

audio_devices_t aml_audio_device_to_mask(void* pHandle);

audio_devices_t aml_audio_device_get_one_ext_device(void* pHandle);
audio_devices_t aml_audio_device_get_one_bt_device(void* pHandle);
enum OUT_PORT aml_audio_device_get_single_device(void* pHandle);
int32_t aml_audio_device_get_size(void* pHandle);

// The strBuf size must be defined using AML_MAX_AUDIO_DEVICE_STR_COUNT
const char* aml_audio_device_to_string(void* pHandle, char* strBuf);

void aml_audio_output_routing(struct aml_audio_device* adev, void* output_device);


#ifdef __cplusplus
}
#endif
