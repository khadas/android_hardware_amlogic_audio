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

#include "ParameterParser.h"

#define LOG_TAG "Aml_Audio_ParameterParser"
#include <android-base/logging.h>
#include <media/AudioParameter.h>
#include <utils/String8.h>
//#include <aidl/android/hardware/amlaudio/AmlParameter.h>
//#include <aidl/android/media/audio/common/Boolean.h>
namespace vendor::audio::parserservice {

using ::aidl::android::hardware::audio::core::VendorParameter;
using ParameterScope = ::aidl::android::media::audio::IHalAdapterVendorExtension::ParameterScope;
using ::android::AudioParameter;
//using ::aidl::android::media::audio::common::Boolean;
//using ::aidl::android::hardware::amlaudio::AmlParameter;
using ::android::String8;

::ndk::ScopedAStatus ParameterParser::parseVendorParameterIds(ParameterScope in_scope,
                                                              const std::string& in_rawKeys,
                                                              std::vector<std::string>* _aidl_return) {
    LOG(DEBUG) << __func__ << ": scope: " << toString(in_scope) << ", keys: " << in_rawKeys;

    AudioParameter parameterKeys(String8(in_rawKeys.c_str()));
    LOG(DEBUG) << __func__ << ": scope: " << toString(in_scope) << ", parameterKeys: " << parameterKeys.toString();
    for (int i = 0; i <  static_cast<int>(parameterKeys.size()); i++) {
        String8 key;
        parameterKeys.getAt(i,key);
        _aidl_return->push_back(std::string(key.c_str()));
    }
    LOG(DEBUG) << __func__ << ": scope: " << toString(in_scope) << ", _aidl_return: " << ::android::internal::ToString(*_aidl_return);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus ParameterParser::parseVendorParameters(ParameterScope in_scope,
                                                            const std::string& in_rawKeysAndValues,
                                                            std::vector<VendorParameter>* out_syncParameters,
                                                            std::vector<VendorParameter>* out_asyncParameters) {
    LOG(DEBUG) << __func__ << ": scope: " << toString(in_scope) << ", keys/values: " << in_rawKeysAndValues;
    //String8 str8_rawKeysAndValues(in_rawKeysAndValues.c_str());
    AudioParameter VendorPara(String8(in_rawKeysAndValues.c_str()));
    for (int i = 0; i <  static_cast<int>(VendorPara.size()); i++) {
        String8 key,value;
        VendorPara.getAt(i,key,value);
        VendorParameter vendorparameter{.id = std::string(key.c_str())};
        VendorParameter vendorparametervalue{.id = std::string(value.c_str())};
        vendorparameter.ext.setParcelable(vendorparametervalue);
        out_syncParameters->push_back(vendorparameter);
    }
    LOG(DEBUG) << __func__ << ": scope: " << toString(in_scope) << ", out_syncParameters: " << ::android::internal::ToString(*out_syncParameters);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus ParameterParser::parseBluetoothA2dpReconfigureOffload(
        const std::string& in_rawValue, std::vector<VendorParameter>*) {
    LOG(DEBUG) << __func__ << ": value: " << in_rawValue;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus ParameterParser::parseBluetoothLeReconfigureOffload(
        const std::string& in_rawValue, std::vector<VendorParameter>*) {
    LOG(DEBUG) << __func__ << ": value: " << in_rawValue;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus ParameterParser::processVendorParameters(
        ParameterScope in_scope, const std::vector<VendorParameter>& in_parameters, std::string* _aidl_return) {
    LOG(DEBUG) << __func__ << ": scope: " << toString(in_scope)
               << ", parameters: " << ::android::internal::ToString(in_parameters);
    AudioParameter param;
    for (const auto& p : in_parameters) {
        std::optional<VendorParameter> VendorParamvalue;
        if (p.ext.getParcelable(&VendorParamvalue) != ::android::OK) {
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
        param.add(String8(p.id.c_str()),String8(VendorParamvalue->id.c_str()));
    }
    * _aidl_return = std::string(param.toString().c_str());
    LOG(DEBUG) << __func__ << ": scope: " << toString(in_scope) << ", * _aidl_return: " << * _aidl_return;
    return ::ndk::ScopedAStatus::ok();
}

}  // namespace vendor::audio::parserservice
