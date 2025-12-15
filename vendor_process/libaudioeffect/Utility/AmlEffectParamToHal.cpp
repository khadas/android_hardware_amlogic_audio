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
#define LOG_TAG "AmlEffectParamToHal"

#include <aidl/android/hardware/audio/effect/VendorExtension.h>
#include <android-base/logging.h>
#include <android-base/no_destructor.h>
#include <error/expected_utils.h>
#include <fmq/AidlMessageQueue.h>
#include <media/AidlConversionUtil.h>
#include <system/audio_effect.h>
#include <system/audio_effects/audio_effects_utils.h>
#include <system/audio_effects/effect_uuid.h>
#include <utils/Errors.h>

#include <cstddef>
using ::android::ConversionResult;
#include <media/AidlConversionEffect.h>
#include <utils/Log.h>
#include <utils/String8.h>

#include "AmlEffectParamToHal.h"
#include "aml_android_aidl_utils.h"

extern "C" {
#include "aml_base64.h"
}

using ::android::getVendorParameters;
using ::android::setVendorParameters;
using ::android::status_t;
using ::android::String8;
using ::android::effect::utils::EffectParamReader;

class ScopedEffectParam {
   public:
    ScopedEffectParam(int32_t status, uint32_t psize, uint32_t vsize, size_t data_len) : mParam(nullptr) {
        mParam = allocateParam(status, psize, vsize, data_len);
    }

    ~ScopedEffectParam() {
        if (mParam) free(mParam);
    }

    effect_param_t *get() const { return mParam; }

    ScopedEffectParam(const ScopedEffectParam &) = delete;
    ScopedEffectParam &operator=(const ScopedEffectParam &) = delete;

   private:
    effect_param_t *mParam;

    static effect_param_t *allocateParam(int32_t status, uint32_t psize, uint32_t vsize, size_t data_len) {
        size_t total_size = sizeof(effect_param_t) + data_len;
        effect_param_t *param = static_cast<effect_param_t *>(malloc(total_size));
        if (param) {
            param->status = status;
            param->psize = psize;
            param->vsize = vsize;
            memset(param->data, 0, data_len);
        }
        return param;
    }
};

// static
void AmlEffectParamToHal::dumpEffectParam(const effect_param_t *param, const char *prefix) {
    ALOGV("%s: %s", __func__, prefix);

    if (!param) return;

    int32_t paddingsize = ((param->psize - 1) / sizeof(int32_t) + 1) * sizeof(int32_t);
    int32_t totalsize = sizeof(effect_param_t) + paddingsize + param->vsize;
    ALOGV("%s: status:%d, psize:%d (padded:%d), vsize:%d, total:%d", prefix, param->status, param->psize, paddingsize,
          param->vsize, totalsize);

    ALOGV("%s: Param_p0:%d", prefix, *((int32_t *)param->data));
    if (param->psize >= 8) {
        ALOGV("%s: Param_p1:%d", prefix, *((int32_t *)(param->data + 2 * sizeof(int32_t))));
    }

    if (param->vsize >= 4) {
        ALOGV("%s: Param_v0:%d", prefix, *((int32_t *)(param->data + paddingsize)));
    }
}

Parameter AmlEffectParamToHal::createParameterFromId(const Parameter::Id &id) {
    switch (id.getTag()) {
        case Parameter::Id::Tag::vendorEffectTag:
            return Parameter::make<Parameter::Tag::specific>(
                Parameter::Specific::make<Parameter::Specific::Tag::vendorEffect>(
                    id.get<Parameter::Id::Tag::vendorEffectTag>()));
        default: {
            LOG(INFO) << "Not support id convert, id::tag = ";
            return Parameter();
        }
    }
}

int32_t AmlEffectParamToHal::setParametersToLegacyEffect(aml_effect_type_e type, const Parameter &aidlParam) {
    ScopedEffectParam param(0, 16, 1024, 1040);
    if (!param.get()) {
        ALOGE("Failed to allocate effect parameter");
        return -ENOMEM;
    }

    ::android::effect::utils::EffectParamWriter writer(*param.get());
    auto statusOrWriter = ::aidl::android::aidl2legacy_Parameter_EffectParameterWriter(aidlParam, writer);
    if (!statusOrWriter.ok()) {
        ALOGE("Failed to convert AIDL parameter to legacy format");
        return -EINVAL;
    }

    uint32_t cmdSize = writer.getTotalSize();
    void *cmdData = (void *)param.get();
    uint32_t replySize = sizeof(int32_t);
    int32_t replyData = 0;

    char *input = (char *)param.get();
    int32_t input_length = writer.getTotalSize();
    char *output = NULL;
    int32_t output_length = 0;
    int32_t ret = base64_encode((const char *)input, input_length, &output, &output_length);
    if (ret == 0) {
        ALOGV("base64_encode success");
        String8 cmd(effect_type_name[type]);
        cmd.append("=");
        String8 param(output);
        String8 cmd_param = cmd + param;
        ALOGV("cmd_param:%s", cmd_param.c_str());
        setVendorParameters(cmd_param);
    }
    if (output != NULL) {
        free(output);
    }
    dumpEffectParam(param.get(), "SetParam Request");
    return 0;
}

static int32_t split_first_equal(const std::string &input, std::string &out_key, std::string &out_value) {
    // 1. 检查输入参数有效性（避免空字符串）
    if (input.empty()) {
        return -1;
    }
    size_t equal_pos = input.find('=');
    if (equal_pos == std::string::npos) {
        return -1;
    }
    out_key = input.substr(0, equal_pos);
    out_value = input.substr(equal_pos + 1);
    return 0;
}

int32_t AmlEffectParamToHal::getParametersFromLegacyEffect(aml_effect_type_e type, const Parameter &inParam,
                                                           Parameter &outParam) {
    ScopedEffectParam inLcParam(0, 16, 512, 1024);
    if (!inLcParam.get()) {
        ALOGE("Failed to allocate input parameter");
        return -ENOMEM;
    }

    ::android::effect::utils::EffectParamWriter reqWriter(*inLcParam.get());
    auto inConvResult = ::aidl::android::aidl2legacy_Parameter_EffectParameterWriter(inParam, reqWriter);
    if (!inConvResult.ok()) {
        ALOGE("Failed to convert input AIDL parameter");
        return -EINVAL;
    }

    uint32_t cmdSize = sizeof(effect_param_t) + reqWriter.getParameterSize();
    uint32_t replySize = sizeof(effect_param_t) + reqWriter.getTotalSize();

    dumpEffectParam(inLcParam.get(), "GetParam Input");

    char *input = (char *)inLcParam.get();
    int32_t input_length = cmdSize;
    char *dec_output = NULL;
    int32_t dec_output_length = 0;
    char *enc_output = NULL;
    int32_t enc_output_length = 0;
    int32_t ret = 0;
    do {
        ret = base64_encode((const char *)input, input_length, &enc_output, &enc_output_length);
        if (ret == 0 && enc_output != NULL && enc_output_length > 0) {
            ALOGV("base64_encode success");
            String8 cmd(effect_type_name[type]);
            cmd.append("=");
            String8 param(enc_output);
            String8 cmd_param = cmd + param;
            ALOGV("cmd_param:%s", cmd_param.c_str());
            String8 convertStr = getVendorParameters(cmd_param);
            if (convertStr == "") {
                ALOGE("base64_encode failed");
                ret = -EINVAL;
                break;
            }
            ALOGV("convertStr:%s", convertStr.c_str());
            int32_t decodeRet =
                base64_decode((const char *)convertStr.c_str(), convertStr.length(), &dec_output, &dec_output_length);
            if (decodeRet == 0 && dec_output != NULL && dec_output_length > 0) {
                ALOGV("base64_decode success, dec_output_length:%d", dec_output_length);
                auto reader = ::android::effect::utils::EffectParamReader(*(effect_param_t *)dec_output);
                auto outConvResult = ::aidl::android::legacy2aidl_EffectParameterReader_Parameter(reader);
                if (!outConvResult.ok()) {
                    ALOGE("Failed to convert output parameter to AIDL");
                    ret = -EINVAL;
                    break;
                }
                outParam = outConvResult.value();
            } else {
                ALOGE("base64_decode failed");
                ret = -EINVAL;
                break;
            }
        }
    } while (0);
    if (enc_output_length > 0 && enc_output == NULL) {
        ALOGE("invalid state: enc_output_length=%d >0 but enc_output=NULL", enc_output_length);
        enc_output_length = 0;
    }
    if (enc_output != NULL) {
        free(enc_output);
        enc_output = NULL;
        enc_output_length = 0;
    }
    if (dec_output_length > 0 && dec_output == NULL) {
        ALOGE("invalid state: dec_output_length=%d >0 but dec_output=NULL", dec_output_length);
        dec_output_length = 0;
    }
    if (dec_output != NULL) {
        free(dec_output);
        dec_output = NULL;
        dec_output_length = 0;
    }
    return ret;
}

int32_t AmlEffectParamToHal::setParametersToDevice(aml_effect_type_e type, bool setup) {
    String8 params(effect_type_name[type]);
    params.append("_setup=");
    params.append(setup ? "on" : "off");
    setVendorParameters(params);
    return 0;
}
