/*
 * Copyright (C) 2017 Amlogic Corporation.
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

#define LOG_TAG "AHAL_AIDL_UTILS"
#include <aidl/android/hardware/audio/core/IModule.h>
#include <android-base/chrono_utils.h>
#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android/binder_auto_utils.h>
#include <android/binder_enums.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <media/AudioParameter.h>
#include <utils/Log.h>

#include <condition_variable>
#include <memory>
#include <mutex>

class AudioHalBinderServiceUtil {
   public:
    ndk::SpAIBinder connectToService(const std::string& serviceName) {
        mServiceName = serviceName;
        mBinder = ndk::SpAIBinder(AServiceManager_waitForService(serviceName.c_str()));
        ALOGI("%s", __FUNCTION__);
        if (mBinder == nullptr) {
            ALOGI("Failed to get service  serviceName %s", serviceName.c_str());
            LOG(ERROR) << "Failed to get service " << serviceName;
        } else {
            LOG(DEBUG) << "Succeeded to get service " << serviceName;
            ALOGI("serviceName %s", serviceName.c_str());
        }
        return mBinder;
    }

    ndk::SpAIBinder restartService(std::chrono::milliseconds timeoutMs = std::chrono::milliseconds(3000)) {
        if (!stopService(timeoutMs)) {
            return {};
        }
        return connectToService(mServiceName);
    }

   private:
    class AidlDeathRecipient {
       public:
        explicit AidlDeathRecipient(const ndk::SpAIBinder& binder)
            : binder(binder), recipient(AIBinder_DeathRecipient_new(&binderDiedCallbackAidl)) {}

        binder_status_t linkToDeath() { return AIBinder_linkToDeath(binder.get(), recipient.get(), this); }

        bool waitForFired(std::chrono::milliseconds timeoutMs) {
            std::unique_lock<std::mutex> lock(mutex);
            return condition.wait_for(lock, timeoutMs, [this]() { return fired; });
        }

       private:
        const ndk::SpAIBinder binder;
        const ndk::ScopedAIBinder_DeathRecipient recipient;
        std::mutex mutex;
        std::condition_variable condition;
        bool fired = false;

        void binderDied() {
            std::unique_lock<std::mutex> lock(mutex);
            fired = true;
            condition.notify_one();
        };

        static void binderDiedCallbackAidl(void* cookie) {
            AidlDeathRecipient* self = static_cast<AidlDeathRecipient*>(cookie);
            self->binderDied();
        }
    };

    bool stopService(std::chrono::milliseconds timeoutMs) {
        AidlDeathRecipient deathHandler(mBinder);
        if (STATUS_OK != deathHandler.linkToDeath()) {
            LOG(ERROR) << "linkToDeath failed";
            return false;
        }
        if (!android::base::SetProperty("sys.audio.restart.hal", "1")) {
            LOG(ERROR) << "SetProperty failed";
            return false;
        }
        if (!deathHandler.waitForFired(timeoutMs)) {
            LOG(ERROR) << "Timeout wait for death of " << mServiceName;
            return false;
        }
        return true;
    }

    std::string mServiceName;
    ndk::SpAIBinder mBinder;
};

namespace android {

using namespace std;
using namespace android;
using aidl::android::hardware::audio::core::IModule;
using aidl::android::hardware::audio::core::VendorParameter;

static std::shared_ptr<IModule> mModule;
static AudioHalBinderServiceUtil binderUtil;
static std::mutex mLock;
static bool isConnected = false;

static void ConnectToService() {
    std::unique_lock<std::mutex> ll(mLock);
    if (isConnected) {
        return;
    }
    mModule = IModule::fromBinder(binderUtil.connectToService("android.hardware.audio.core.IModule/default"));
    if (mModule == NULL) {
        ALOGE("connect audiohal service failed");
    }
    isConnected = true;
    ALOGI("ConnectToService success");
}

status_t setVendorParameters(const String8& keyValuePairs) {
    status_t err = NO_ERROR;
    std::vector<VendorParameter> set_params;
    String8 paramsAndValues;
    ConnectToService();
    std::unique_lock<std::mutex> ll(mLock);
    if (isConnected == false) {
        return UNEXPECTED_NULL;
    }
    ALOGV("keyValuePairs:%s", keyValuePairs.c_str());
    if (!keyValuePairs.empty()) {
        paramsAndValues.setTo(keyValuePairs);
        AudioParameter VendorPara(paramsAndValues);
        for (int i = 0; i < static_cast<int>(VendorPara.size()); i++) {
            String8 key, value;
            VendorPara.getAt(i, key, value);
            VendorParameter vendorparameter{.id = std::string(key.c_str())};
            VendorParameter vendorparametervalue{.id = std::string(value.c_str())};
            vendorparameter.ext.setParcelable(vendorparametervalue);
            set_params.push_back(vendorparameter);
        }
    } else {
        paramsAndValues.clear();
        return err;
    }
    mModule->setVendorParameters(set_params, true);
    ALOGV("setParameters:%s, err=%d", keyValuePairs.c_str(), err);
    return err;
}

String8 getVendorParameters(const String8& keys) {
    std::vector<VendorParameter> parameters;
    std::vector<std::string> in_ids;
    in_ids.push_back(static_cast<std::string>(keys));
    ConnectToService();
    std::unique_lock<std::mutex> ll(mLock);
    if (isConnected == false) {
        return String8("");
    }
    mModule->getVendorParameters(in_ids, &parameters);
    AudioParameter param;
    for (const auto& p : parameters) {
        std::optional<VendorParameter> VendorParamvalue;
        if (p.ext.getParcelable(&VendorParamvalue) != ::android::OK || !VendorParamvalue.has_value()) {
            return String8("");
        }
        param.add(String8(p.id.c_str()), String8(VendorParamvalue->id.c_str()));
    }
    return param.toString();
}
};  // namespace android