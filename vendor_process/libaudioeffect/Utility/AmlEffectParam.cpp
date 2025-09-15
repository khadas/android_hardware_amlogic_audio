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


#define LOG_TAG "AmlEffectParam"

#include <algorithm>
#include <cstddef>
#include <android-base/logging.h>
#include <fmq/AidlMessageQueue.h>
#include <system/audio_effects/effect_uuid.h>
#include <android-base/no_destructor.h>

#include <system/audio_effect.h>
#include <system/audio_effects/audio_effects_utils.h>
#include <utils/Errors.h>
#include <aidl/android/hardware/audio/effect/VendorExtension.h>

#include <error/expected_utils.h>
#include <media/AidlConversionUtil.h>
using ::android::ConversionResult;
#include <media/AidlConversionEffect.h>

#include <utils/Log.h>

#include "AmlEffectParam.h"
#include "aml_android_aidl_utils.h"

using ::android::status_t;
using ::android::effect::utils::EffectParamReader;

class ScopedEffectParam {
public:
    ScopedEffectParam(int32_t status, uint32_t psize, uint32_t vsize, size_t data_len)
        : mParam(nullptr) {
        mParam = allocateParam(status, psize, vsize, data_len);
    }

    ~ScopedEffectParam() {
        if (mParam) free(mParam);
    }

    effect_param_t* get() const { return mParam; }

    void dupTo(ScopedEffectParam &dest) {
        memcpy(dest.get(), get() ,sizeof(effect_param_t));
    }

    ScopedEffectParam(const ScopedEffectParam&) = delete;
    ScopedEffectParam& operator=(const ScopedEffectParam&) = delete;

private:
    effect_param_t* mParam;

    static effect_param_t* allocateParam(int32_t status, uint32_t psize,
                                       uint32_t vsize, size_t data_len) {
        size_t total_size = sizeof(effect_param_t) + data_len;
        effect_param_t* param = static_cast<effect_param_t*>(malloc(total_size));
        if (param) {
            param->status = status;
            param->psize = psize;
            param->vsize = vsize;
            memset(param->data, 0, data_len);
        }
        return param;
    }
};

//static
void AmlEffectParamConverter::dumpEffectParam(const effect_param_t *param, const char *prefix)
{
    ALOGD("%s: %s", __func__, prefix);

    if (!param) return;

    int32_t paddingsize = ((param->psize - 1) / sizeof(int32_t) + 1) * sizeof(int32_t);
    int32_t totalsize = sizeof(effect_param_t) + paddingsize + param->vsize;
    ALOGD("%s: status:%d, psize:%d (padded:%d), vsize:%d, total:%d",
         prefix, param->status, param->psize, paddingsize, param->vsize, totalsize);

    ALOGD("%s: Param_p0:%d", prefix, *((int32_t*)param->data));
    if (param->psize >= 8) {
        ALOGD("%s: Param_p1:%d", prefix, *((int32_t*)(param->data + 2 * sizeof(int32_t))));
    }

    if (param->vsize >= 4) {
        ALOGD("%s: Param_v0:%d",prefix, *((int32_t*)(param->data + paddingsize)));
    }
}


Parameter AmlEffectParamConverter::createParameterFromId(const Parameter::Id& id) {
    switch (id.getTag()) {
        case Parameter::Id::Tag::vendorEffectTag:
            return Parameter::make<Parameter::Tag::specific>(
                Parameter::Specific::make<Parameter::Specific::Tag::vendorEffect>(id.get<Parameter::Id::Tag::vendorEffectTag>()));
        default: {
            LOG(INFO) << "Not support id convert, id::tag = ";
            return Parameter();
        }
    }
}

int32_t AmlEffectParamConverter::setParametersToLegacyEffect(const Parameter &aidlParam) {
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
    void* cmdData = (void*)param.get();
    uint32_t replySize = sizeof(int32_t);
    int32_t replyData = 0;
    int32_t ret = mLcEffect->command(EFFECT_CMD_SET_PARAM,
                                    cmdSize,
                                    cmdData,
                                    &replySize,
                                    &replyData);
    if (ret != 0) {
         ALOGE("%s() command: EFFECT_CMD_SET_PARAM fail!, ret:%d", __func__, ret);
         return -EINVAL;
    }

    dumpEffectParam(param.get(), "SetParam Request");
    return 0;
}

int32_t AmlEffectParamConverter::getParametersFromLegacyEffect(const Parameter &inParam, Parameter &outParam)
{
    if (!mLcEffect) {
        ALOGE("Invalid legacy effect handle");
        return -EINVAL;
    }

    ScopedEffectParam inLcParam(0, 16, 512, 1024);
    if (!inLcParam.get()) {
        ALOGE("Failed to allocate input parameter");
        return -ENOMEM;
    }

    ::android::effect::utils::EffectParamWriter reqWriter(*inLcParam.get());
    auto inConvResult = ::aidl::android::aidl2legacy_Parameter_EffectParameterWriter(
        inParam, reqWriter);
    if (!inConvResult.ok()) {
        ALOGE("Failed to convert input AIDL parameter");
        return -EINVAL;
    }

    ScopedEffectParam outLcParam(0, 16, 512, 1024);
    if (!outLcParam.get()) {
        ALOGE("Failed to allocate output parameter");
        return -ENOMEM;
    }

    uint32_t cmdSize = sizeof(effect_param_t) + reqWriter.getParameterSize();
    uint32_t replySize = sizeof(effect_param_t) + reqWriter.getTotalSize();

    dumpEffectParam(inLcParam.get(), "GetParam Input");

    int32_t ret = mLcEffect->command(
        EFFECT_CMD_GET_PARAM,
        cmdSize,
        inLcParam.get(),
        &replySize,
        outLcParam.get());

    if (ret != 0) {
        ALOGE("EFFECT_CMD_GET_PARAM failed, ret: %d", ret);
        return -EINVAL;
    }

    dumpEffectParam(outLcParam.get(), "GetParam Output");

    auto reader = ::android::effect::utils::EffectParamReader(*outLcParam.get());
    auto outConvResult = ::aidl::android::legacy2aidl_EffectParameterReader_Parameter(reader);
    if (!outConvResult.ok()) {
        ALOGE("Failed to convert output parameter to AIDL");
        return -EINVAL;
    }

    outParam = outConvResult.value();
    return 0;
}
