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

#define LOG_TAG  "audio_hw_dev_manager"
//#define LOG_NDEBUG 0

#include <system/audio.h>

#include <unordered_set>
#include <string>

#include "aml_audio_device_manager.h"
extern "C" {
#include "audio_hw.h"
#include "audio_hw_utils.h"
}
using namespace std;


int32_t aml_audio_device_create(void** ppHandle) {
    R_CHECK_POINTER_LEGAL(-1, ppHandle,);
    if (*ppHandle != NULL) {
        AM_LOGE("the device has been created.");
        return -1;
    }
    *ppHandle = new std::unordered_set<audio_devices_t>();
    return 0;
}

int32_t aml_audio_device_destroy(void** ppHandle) {
    R_CHECK_POINTER_LEGAL(-1, ppHandle,);
    R_CHECK_POINTER_LEGAL(-1, *ppHandle, "the device has been destroyed.");
    unordered_set<audio_devices_t>* pDevSet = static_cast<unordered_set<audio_devices_t>*>(*ppHandle);
    *ppHandle = NULL;
    delete pDevSet;
    return 0;
}

int32_t aml_audio_device_add(void* pHandle, audio_devices_t device) {
    R_CHECK_POINTER_LEGAL(-1, pHandle,);
    unordered_set<audio_devices_t>* pDevSet = static_cast<unordered_set<audio_devices_t>*>(pHandle);
    pDevSet->insert(device);
    return 0;
}

int32_t aml_audio_device_remove(void* pHandle, audio_devices_t device) {
    R_CHECK_POINTER_LEGAL(-1, pHandle,);
    unordered_set<audio_devices_t>* pDevSet = static_cast<unordered_set<audio_devices_t>*>(pHandle);
    pDevSet->erase(device);
    return 0;
}

bool aml_audio_device_contains(void* pHandle, audio_devices_t device) {
    R_CHECK_POINTER_LEGAL(false, pHandle,);
    unordered_set<audio_devices_t>* pDevSet = static_cast<unordered_set<audio_devices_t>*>(pHandle);
    return pDevSet->find(device) != pDevSet->end();
}

bool aml_audio_device_contains_all(void* pHandle, void* pTargetHandle) {
    R_CHECK_POINTER_LEGAL(false, pHandle,);
    R_CHECK_POINTER_LEGAL(false, pTargetHandle,);
    unordered_set<audio_devices_t>* pDevSet1 = static_cast<unordered_set<audio_devices_t>*>(pHandle);
    unordered_set<audio_devices_t>* pTargetDevSet = static_cast<unordered_set<audio_devices_t>*>(pTargetHandle);
    if (pTargetDevSet->size() == 0) {
        AM_LOGW("target devices size is 0, return false");
        return false;
    }
    for (const audio_devices_t& elem : *pTargetDevSet) {
        if (pDevSet1->count(elem) == 0) {
            return false;
        }
    }
    return true;
}

bool aml_audio_device_equal(void* pHandle1, void* pHandle2) {
    R_CHECK_POINTER_LEGAL(false, pHandle1,);
    R_CHECK_POINTER_LEGAL(false, pHandle2,);
    unordered_set<audio_devices_t>* pDevSet1 = static_cast<unordered_set<audio_devices_t>*>(pHandle1);
    unordered_set<audio_devices_t>* pDevSet2 = static_cast<unordered_set<audio_devices_t>*>(pHandle2);
    if (pDevSet1->size() != pDevSet2->size()) {
        return false;
    }
    for (const audio_devices_t& elem : *pDevSet1) {
        if (pDevSet2->find(elem) == pDevSet2->end()) {
            return false;
        }
    }
    return true;
}

int32_t aml_audio_device_assign(void* pHandle1Dst, void* pHandleSrc) {
    R_CHECK_POINTER_LEGAL(-1, pHandle1Dst,);
    R_CHECK_POINTER_LEGAL(-1, pHandleSrc,);
    unordered_set<audio_devices_t>* pDevSetDst = static_cast<unordered_set<audio_devices_t>*>(pHandle1Dst);
    unordered_set<audio_devices_t>* pDevSetSrc = static_cast<unordered_set<audio_devices_t>*>(pHandleSrc);
    pDevSetDst->clear();
    pDevSetDst->insert(pDevSetSrc->begin(), pDevSetSrc->end());
    return 0;
}

audio_devices_t aml_audio_device_to_mask(void* pHandle) {
    R_CHECK_POINTER_LEGAL(AUDIO_DEVICE_NONE, pHandle,);
    unordered_set<audio_devices_t>* pDevSet = static_cast<unordered_set<audio_devices_t>*>(pHandle);

    int32_t allDevice = 0;
    for (const audio_devices_t& device : *pDevSet) {
        allDevice |= device;
    }
    return (audio_devices_t)allDevice;
}

audio_devices_t aml_audio_device_get_one_ext_device(void* pHandle) {
    R_CHECK_POINTER_LEGAL(AUDIO_DEVICE_OUT_SPEAKER, pHandle,);
    unordered_set<audio_devices_t>* pDevSet = static_cast<unordered_set<audio_devices_t>*>(pHandle);
    if (pDevSet->size() == 0) {
        return AUDIO_DEVICE_OUT_SPEAKER;
    } else if (pDevSet->size() == 1) {
        if (*(pDevSet->begin()) == AUDIO_DEVICE_OUT_FM) {
            return AUDIO_DEVICE_OUT_SPEAKER;
        } else {
            return *(pDevSet->begin());
        }
    } else if (pDevSet->size() == 2) {
        unordered_set<audio_devices_t> temp(*pDevSet);
        if (aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_SPDIF)) {
            temp.erase(AUDIO_DEVICE_OUT_SPDIF);
            return *(temp.begin());
        } else if (aml_audio_device_contains(pHandle, AUDIO_DEVICE_OUT_HDMI)) {
            // Hdmitx does not coexist with other devices, if there is coexist hdmitx
            // in cur_devices, use the another device.
            temp.erase(AUDIO_DEVICE_OUT_HDMI);
            return *(temp.begin());
        } else {
            AM_LOGW("two devices now, return default speaker.");
            return AUDIO_DEVICE_OUT_SPEAKER;
        }
    } else {
        char strBuf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
        AM_LOGW("devices nums:%zu invalid, devices:%s, return default speaker.",
            pDevSet->size(), aml_audio_device_to_string(pHandle, strBuf));
    }
    return AUDIO_DEVICE_OUT_SPEAKER;
}

#if 0
// High frequency function call:
// Always call : operator new(unsigned int) -> je_malloc,
// Replace by C style function, to save tiny/poor cpu loading.
audio_devices_t aml_audio_device_get_one_bt_device(void* pHandle) {
    const vector<audio_devices_t> btDevices = {
        AUDIO_DEVICE_OUT_BLUETOOTH_A2DP,
        AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES,
        AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER,
        AUDIO_DEVICE_OUT_BLE_HEADSET,
        AUDIO_DEVICE_OUT_BLE_SPEAKER,
        AUDIO_DEVICE_OUT_BLE_BROADCAST,
        AUDIO_DEVICE_OUT_HEARING_AID,
    };
    for (audio_devices_t device : btDevices) {
        if (aml_audio_device_contains(pHandle, device)) {
            return device;
        }
    }
    return AUDIO_DEVICE_NONE;
}
#else
audio_devices_t aml_audio_device_get_one_bt_device(void* pHandle) {
    int i = 0;
    audio_devices_t device = AUDIO_DEVICE_NONE;
    const audio_devices_t btDevices[] = {
        AUDIO_DEVICE_OUT_BLUETOOTH_A2DP,
        AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES,
        AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER,
        AUDIO_DEVICE_OUT_BLE_HEADSET,
        AUDIO_DEVICE_OUT_BLE_SPEAKER,
        AUDIO_DEVICE_OUT_BLE_BROADCAST,
        AUDIO_DEVICE_OUT_HEARING_AID,
    };

    for (i = 0; i < sizeof(btDevices)/sizeof(btDevices[0]); i++) {
        device = btDevices[i];
        if (aml_audio_device_contains(pHandle, device)) {
            return device;
        }
    }
    return AUDIO_DEVICE_NONE;
}
#endif

enum OUT_PORT aml_audio_device_get_single_device(void* pHandle) {
    R_CHECK_POINTER_LEGAL(OUTPORT_SPEAKER, pHandle,);
    audio_devices_t extDevice = aml_audio_device_get_one_ext_device(pHandle);
    int32_t output_port;
    android_dev_convert_to_hal_dev(extDevice, &output_port);
    return (enum OUT_PORT)output_port;
}

int32_t aml_audio_device_get_size(void* pHandle) {
    R_CHECK_POINTER_LEGAL(0, pHandle,);
    return static_cast<unordered_set<audio_devices_t>*>(pHandle)->size();
}

const char* aml_audio_device_to_string(void* pHandle, char* strBuf) {
    R_CHECK_POINTER_LEGAL("strBuf is NULL", strBuf,);
    R_CHECK_POINTER_LEGAL("Invalid device handle", pHandle,);
    unordered_set<audio_devices_t>* pDevSet = static_cast<unordered_set<audio_devices_t>*>(pHandle);
    string tempStr = "";
    for (audio_devices_t device : *pDevSet) {
        tempStr += audioDevType2Str(device);
        tempStr += "|";
    }
    if (!tempStr.empty()) {
        tempStr.pop_back();
    } else {
        return "";
    }
    // The strBuf size must be defined using AML_MAX_AUDIO_DEVICE_STR_COUNT
    if (tempStr.size() + 1 > AML_MAX_AUDIO_DEVICE_STR_COUNT) {
        AM_LOGW("invalid device str size:%zu", tempStr.size());
    } else {
        memcpy(strBuf, tempStr.c_str(), tempStr.size() + 1);
    }
    return strBuf;
}


void aml_audio_output_routing(struct aml_audio_device* adev, void* output_device) {
    if (adev->is_arc_updating_sad) {
        AM_LOGI("updating arc SAD, no routing required.");
        return;
    }
    char str1Buf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
    char str2Buf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
    AM_LOGI("routing: %s -> %s", aml_audio_device_to_string(adev->cur_out_devices, str1Buf),
        aml_audio_device_to_string(output_device, str2Buf));
    unordered_set<audio_devices_t>* pPreDev = static_cast<unordered_set<audio_devices_t>*>(adev->cur_out_devices);
    unordered_set<audio_devices_t>* pCurDev = static_cast<unordered_set<audio_devices_t>*>(output_device);
    void* temp_devices = NULL;
    aml_audio_device_create(&temp_devices);
    unordered_set<audio_devices_t>* pTempDev = static_cast<unordered_set<audio_devices_t>*>(temp_devices);
    for (audio_devices_t device : *pPreDev) {
        aml_audio_device_add(temp_devices, device);
    }
    for (audio_devices_t device : *pTempDev) {
        if (pCurDev->find(device) == pCurDev->end()) {
            aml_audio_outport_enable(adev, device, false);
        }
    }
    aml_audio_device_destroy(&temp_devices);

    for (audio_devices_t device : *pCurDev) {
        if (pPreDev->find(device) == pPreDev->end()) {
            aml_audio_outport_enable(adev, device, true);
        }
    }
}


