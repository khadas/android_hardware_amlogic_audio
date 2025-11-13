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

#include <string>
#include <media/AudioContainers.h>
#include "aml_audio_device_manager.h"
#include <mutex>
#include <shared_mutex>
extern "C" {

#include "audio_hw.h"

#include "audio_hw_utils.h"
}
#include <unordered_set>
#include <memory>
#include <atomic>
using namespace std;
using android::DeviceTypeSet;
using android::deviceTypesToBitMask;
using android::deviceTypesToString;


// Copy-On-Write handle wrapper. The external API keeps `void*` handles,
// internally we allocate a `DeviceHandle` and return it as `void*`.
struct DeviceHandle {
    std::shared_ptr<DeviceTypeSet> set;
    std::mutex mtx; // protects write / copy-on-write
    DeviceHandle() : set(std::make_shared<DeviceTypeSet>()) {}
};

static std::shared_mutex g_live_handles_mtx;

int32_t aml_audio_device_create(void** ppHandle) {
    R_CHECK_POINTER_LEGAL(-1, ppHandle,);
    if (*ppHandle != NULL) {
        AM_LOGE("the device has been created.");
        return -1;
    }
    *ppHandle = new DeviceHandle();
    return 0;
}

int32_t aml_audio_device_destroy(void** ppHandle) {
    R_CHECK_POINTER_LEGAL(-1, ppHandle,);
    R_CHECK_POINTER_LEGAL(-1, *ppHandle, "the device has been destroyed.");
    DeviceHandle* h = static_cast<DeviceHandle*>(*ppHandle);
    std::unique_lock<std::shared_mutex> lk(g_live_handles_mtx);
    *ppHandle = NULL;
    delete h;
    return 0;
}

int32_t aml_audio_device_add(void* pHandle, audio_devices_t device) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(-1, pHandle,);
    DeviceHandle* h = static_cast<DeviceHandle*>(pHandle);
    std::lock_guard<std::mutex> lk(h->mtx);
    h->set->insert(device);
    return 0;
}

int32_t aml_audio_device_remove(void* pHandle, audio_devices_t device) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(-1, pHandle,);

    DeviceHandle* h = static_cast<DeviceHandle*>(pHandle);
    std::lock_guard<std::mutex> lk(h->mtx);
    h->set->erase(device);
    return 0;
}

bool aml_audio_device_contains(void* pHandle, audio_devices_t device) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(false, pHandle,);
    DeviceHandle* h = static_cast<DeviceHandle*>(pHandle);
    std::lock_guard<std::mutex> lk(h->mtx);
    return h->set->find(device) != h->set->end();
}


bool aml_audio_device_contains_all(void* pHandle, void* pTargetHandle) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(false, pHandle,);
    R_CHECK_POINTER_LEGAL(false, pTargetHandle,);

    DeviceHandle* h1 = static_cast<DeviceHandle*>(pHandle);
    DeviceHandle* h2 = static_cast<DeviceHandle*>(pTargetHandle);
    if (h1 == h2) {
        std::lock_guard<std::mutex> lk(h1->mtx);
        if (h2->set->empty()) {
            AM_LOGW("target devices size is 0, return false");
            return false;
        }
        for (const audio_devices_t& elem : *h2->set) {
            if (h1->set->count(elem) == 0) {
                return false;
            }
        }
        return true;
    }
    std::scoped_lock lk(h1->mtx, h2->mtx);
    if (h2->set->empty()) {
        AM_LOGW("target devices size is 0, return false");
        return false;
    }
    for (const audio_devices_t& elem : *h2->set) {
        if (h1->set->count(elem) == 0) {
            return false;
        }
    }
    return true;
}

bool aml_audio_device_equal(void* pHandle1, void* pHandle2) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(false, pHandle1,);
    R_CHECK_POINTER_LEGAL(false, pHandle2,);

    DeviceHandle* h1 = static_cast<DeviceHandle*>(pHandle1);
    DeviceHandle* h2 = static_cast<DeviceHandle*>(pHandle2);
    if (h1 == h2) {
        std::lock_guard<std::mutex> lk(h1->mtx);
        return (*h1->set == *h2->set);
    }
    std::scoped_lock lk(h1->mtx, h2->mtx);
    return (*h1->set == *h2->set);
}

int32_t aml_audio_device_assign(void* pHandle1Dst, void* pHandleSrc) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(-1, pHandle1Dst,);
    R_CHECK_POINTER_LEGAL(-1, pHandleSrc,);

    DeviceHandle* dst = static_cast<DeviceHandle*>(pHandle1Dst);
    DeviceHandle* src = static_cast<DeviceHandle*>(pHandleSrc);
    // copy semantics: read src under lock, then assign copy to dst under dst lock
    std::shared_ptr<DeviceTypeSet> tmp;
    {
        std::lock_guard<std::mutex> lksrc(src->mtx);
        tmp = std::make_shared<DeviceTypeSet>(*src->set);
    }
    {
        std::lock_guard<std::mutex> lkd(dst->mtx);
        dst->set = std::move(tmp);
    }
    return 0;
}

audio_devices_t aml_audio_device_to_mask(void* pHandle) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(AUDIO_DEVICE_NONE, pHandle,);
    DeviceHandle* h = static_cast<DeviceHandle*>(pHandle);
    std::lock_guard<std::mutex> lk(h->mtx);
    return deviceTypesToBitMask(*h->set);
}

audio_devices_t aml_audio_device_get_one_ext_device(void* pHandle) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(AUDIO_DEVICE_OUT_SPEAKER, pHandle,);

    DeviceHandle* h = static_cast<DeviceHandle*>(pHandle);
    std::lock_guard<std::mutex> lk(h->mtx);
    if (h->set->empty()) {
        return AUDIO_DEVICE_OUT_SPEAKER;
    } else if (h->set->size() == 1) {
        if (*h->set->begin() == AUDIO_DEVICE_OUT_FM) {
            return AUDIO_DEVICE_OUT_SPEAKER;
        } else {
            return *h->set->begin();
        }
    } else if (h->set->size() == 2) {
        if (h->set->count(AUDIO_DEVICE_OUT_SPDIF)) {
            for (const audio_devices_t& d : *h->set) {
                if (d != AUDIO_DEVICE_OUT_SPDIF) return d;
            }
        } else if (h->set->count(AUDIO_DEVICE_OUT_HDMI)) {
            for (const audio_devices_t& d : *h->set) {
                if (d != AUDIO_DEVICE_OUT_HDMI) return d;
            }
        } else {
            AM_LOGW("two devices now, return default speaker.");
            return AUDIO_DEVICE_OUT_SPEAKER;
        }
    } else {
        AM_LOGW("devices nums:%zu invalid, return default speaker.", h->set->size());
    }
    return AUDIO_DEVICE_OUT_SPEAKER;
}

#if 0
// High frequency function call:
// Always call : operator new(unsigned int) -> je_malloc,
// Replace by C style function, to save tiny/poor cpu loading.
audio_devices_t aml_audio_device_get_one_bt_device(void* pHandle) {
    const std::vector<audio_devices_t> btDevices = {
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
        AUDIO_DEVICE_OUT_BLUETOOTH_SCO,
        AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET,
        AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT,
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
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL(0, pHandle,);
    DeviceHandle* h = static_cast<DeviceHandle*>(pHandle);
    std::lock_guard<std::mutex> lk(h->mtx);
    return static_cast<int32_t>(h->set->size());
}

const char* aml_audio_device_to_string(void* pHandle, char* strBuf) {
    std::shared_lock<std::shared_mutex> global_lk(g_live_handles_mtx);
    R_CHECK_POINTER_LEGAL("strBuf is NULL", strBuf,);
    R_CHECK_POINTER_LEGAL("Invalid device handle", pHandle,);

    DeviceHandle* h = static_cast<DeviceHandle*>(pHandle);
    std::lock_guard<std::mutex> lk(h->mtx);
    string tempStr = "";
    for (audio_devices_t device : *h->set) {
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
    DeviceHandle* pPreHandle = static_cast<DeviceHandle*>(adev->cur_out_devices);
    DeviceHandle* pCurHandle = static_cast<DeviceHandle*>(output_device);
    if (pPreHandle == nullptr || pCurHandle == nullptr) return;
    if (pPreHandle == pCurHandle) return; // no change

    DeviceTypeSet tempPrevDevices;
    {
        std::lock_guard<std::mutex> lk(pPreHandle->mtx);
        tempPrevDevices = *pPreHandle->set;
    }

    DeviceTypeSet tempCurDevices;
    {
        std::lock_guard<std::mutex> lk(pCurHandle->mtx);
        tempCurDevices = *pCurHandle->set;
    }

    for (const audio_devices_t& device : tempPrevDevices) {
        if (tempCurDevices.find(device) == tempCurDevices.end()) {
            aml_audio_outport_enable(adev, device, false);
        }
    }
    for (const audio_devices_t& device : tempCurDevices) {
        if (tempPrevDevices.find(device) == tempPrevDevices.end()) {
            aml_audio_outport_enable(adev, device, true);
        }
    }

}


