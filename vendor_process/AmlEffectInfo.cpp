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

#define LOG_TAG "audio_hw_process_effect_AmlEffectInfo"

#include <cerrno>
#include <system/audio.h>
#include <audio_utils/primitives.h>
#include "cutils/bitops.h"

extern "C" {
#include "aml_audio_nonms12_render.h"
#include "Virtualx_v4.h"
#include "aml_dts_chmask_table.h"
#include "aml_effect_param.h"
#include "aml_dump_debug.h"
#include "aml_audio_types_def.h"
}

#include "AmlEffectInfo.hpp"

#define AML_POST_EFFECT_DEFAULT_CHANNELS    (2)

AmlPostEffect::AmlPostEffect() :
    mItfe(nullptr),
    mPortHandle(0),
    mIndex(-1),
    mInputChannels(2),
    mOutputChannels(2),
    mInChMask(AUDIO_CHANNEL_OUT_STEREO),
    mOutChMask(AUDIO_CHANNEL_OUT_STEREO),
    mImplType(EFFECT_UNKNOWN_IMPL),
    mOwner(0),
    mIdesc(nullptr),
    mSupportMultiChannelProcess(true),
    mProcessingBuffer(nullptr),
    mProcessingBufferSize(0)
{
    ALOGD("AmlPostEffect()");
}

AmlPostEffect::AmlPostEffect(const char *name,
    effect_handle_t handle,
    const struct effect_insert_seq_desc *idesc,
    audio_port_handle_t portHandle,
    int index) :
        mItfe(handle),
        mPortHandle(portHandle),
        mIndex(index),
        mOwner(0),
        mSupportMultiChannelProcess(false),
        mProcessingBuffer(nullptr),
        mProcessingBufferSize(0)
{
    mName = name;
    mIdesc = idesc;
    if (mItfe == nullptr || *mItfe == nullptr) {
        ALOGE("AmlPostEffect(%s)  Invalid effect handle: %p", name, *mItfe);
        return;
    }

    if (mIdesc != nullptr) {
        mSupportMultiChannelProcess = mIdesc->isSupportMultiChannel;
        switch (mIdesc->type)
        {
        case EFFECT_TYPE_VIRTUAL_X:
        case EFFECT_TYPE_DBX:
        case EFFECT_TYPE_MS12_V2_DAP: //effect chain do not include DAP process, do not check it io channels
            mImplType = EFFECT_AML_IMPL_THIRD_PARTY;
            break;
        case EFFECT_TYPE_TRUE_SURROUND_HD:
        case EFFECT_TYPE_HPEQ:
        case EFFECT_TYPE_TREBLEBASE:
        case EFFECT_TYPE_DPE:
        case EFFECT_TYPE_BALANCE:
        case EFFECT_TYPE_VIRTUAL_SURROUND:
            mImplType = EFFECT_AML_IMPL_BASIC; //Not implementate
            break;
        default:
            mImplType = EFFECT_UNKNOWN_IMPL;
            break;
        }
    } else {
        mImplType = EFFECT_CUSTOMER_IMPL;
    }

    if (isDTSVx()) {
        reset();
    }

    mInChMask = getInputChannelMaskInternal();
    mInputChannels = popcount(mInChMask);

    mOutChMask = getOutputChannelMaskIntenal();
    mOutputChannels = popcount(mOutChMask);

    mIsFlushed = true;

    ALOGD("%s: [%s] implType(%s) mInChannels:%d mInChMask:0x%x mOutChannels:%d mOutChMask:0x%x", __func__,
        name, amlPostEffectImplTypeToString(mImplType),
        mInputChannels, mInChMask,
        mOutputChannels, mOutChMask);
}

AmlPostEffect::~AmlPostEffect() {
    if (isDTSVx()) {
        reset();
    }

    if (mProcessingBuffer) {
        free(mProcessingBuffer);
        mProcessingBuffer = nullptr;
        mProcessingBufferSize = 0;
    }
    ALOGD("~AmlPostEffect()");
}

void AmlPostEffect::dump() const {
    if (mIdesc != nullptr) {
       ALOGD("%s() mName: %s, effect: %s, handle: %p, type: %d, port_handle: %d, index: %d", __func__,
            mName.c_str(), mIdesc->name, mItfe, mIdesc->type, mPortHandle, mIndex);
    } else {
        ALOGD("%s() mName: %s, idesc: null, handle: %p, type: %d, port_handle: %d, index: %d", __func__,
            mName.c_str(), mItfe, mImplType, mPortHandle, mIndex);
    }
}

int32_t AmlPostEffect::process(audio_buffer_t* inBuf, audio_buffer_t* outBuf, const AmlEffectBufferInfo *sourceBufferInfo) {
    int ret = 0;
    mIsFlushed = false;

#if DECF_SUB_EFFECT_PROFILING
    struct timespec measure_ts;
    int64_t measure_start_us;
    int64_t measure_end_us;
    int32_t sample_count;
    float mcps_mhz = 0;

    clock_gettime(CLOCK_MONOTONIC, &measure_ts);
    measure_start_us = measure_ts.tv_sec * 1000000LL + measure_ts.tv_nsec / 1000LL;
#endif

    if (isDTSVx()) {
        ret = vxProcess(inBuf, outBuf, sourceBufferInfo);
    } else {
        ret = (*mItfe)->process(mItfe, inBuf, outBuf);
    }

#if DECF_SUB_EFFECT_PROFILING
    clock_gettime(CLOCK_MONOTONIC, &measure_ts);
    measure_end_us = measure_ts.tv_sec * 1000000LL + measure_ts.tv_nsec / 1000LL;
    mProcessed_time_us += (measure_end_us - measure_start_us);
    mProcessed_sample_count += outBuf->frameCount;
    if (mProcessed_sample_count >= 48000) {
        mcps_mhz = (float)mProcessed_time_us * /*cpu freq*/ kDefaultMcpuFreqKHz / 1000000.0 / 1000.0; /*MHz*/
        if (isDpe()) {
            ALOGV("%s process_time_us:%lld us process_sample_count:%d frames, MCPS:%6.2f MHz\n", mName.c_str(),
                mProcessed_time_us, mProcessed_sample_count, mcps_mhz);
        }
        mProcessed_sample_count = 0;
        mProcessed_time_us = 0;
    }
    //pstDynamicEffectChain->total_mcps_mhz += mcps_mhz;
#endif

    return ret;
}

int32_t AmlPostEffect::setParam(uint32_t type, uint32_t const value) {
    int reply = 0;
    uint32_t replySize = sizeof(reply);

    uint8_t paramData[sizeof(effect_param_t) + sizeof(type) + sizeof(value)];
    auto effectParam = (effect_param_t*)paramData;

    memcpy(&effectParam->data[0], &type, sizeof(type));
    memcpy(&effectParam->data[sizeof(type)], &value, sizeof(value));
    effectParam->psize = sizeof(type);
    effectParam->vsize = sizeof(value);
    int status = (*mItfe)->command(mItfe, EFFECT_CMD_SET_PARAM,
                                    sizeof(effect_param_t) + sizeof(type) + sizeof(value),
                                    effectParam, &replySize, &reply);
    if (status != 0) {
        ALOGE("set_param returned an error: %d", status);
        return status;
    }
    if (reply != 0) {
        ALOGE("set_param reply non zero: %d", reply);
        return reply;
    }
    return 0;
};

int AmlPostEffect::setParam(uint32_t type, const std::vector<uint8_t>& values) {
    int reply = 0;
    uint32_t replySize = sizeof(reply);

    uint32_t cmd[sizeof(effect_param_t) / sizeof(uint32_t) + 1 + values.size()];
    effect_param_t* p = (effect_param_t*)cmd;
    p->psize = sizeof(uint32_t);
    p->vsize = sizeof(uint8_t) * values.size();
    *(uint32_t*)p->data = type;
    memcpy((uint32_t*)p->data + 1, values.data(), sizeof(uint8_t) * values.size());

    int status = (*mItfe)->command(mItfe, EFFECT_CMD_SET_PARAM,
                                sizeof(effect_param_t) + p->psize + p->vsize, p, &replySize,
                                &reply);
    if (status) {
        return status;
    }
    if (reply) {
        return reply;
    }
    return 0;
}

int32_t AmlPostEffect::getParam(uint32_t type, std::vector<uint8_t>& values, bool MULTI_VALUES) {
    const int kMaxEffectParamValues = 10;
    uint32_t cmd[sizeof(effect_param_t) / sizeof(uint32_t) + 1];
    uint32_t reply[sizeof(effect_param_t) / sizeof(uint32_t) + 1 + 1 + kMaxEffectParamValues];

    effect_param_t* p = (effect_param_t*)cmd;
    p->psize = sizeof(uint32_t);
    if (MULTI_VALUES) {
        p->vsize = (kMaxEffectParamValues + 1) * sizeof(uint8_t);
    } else {
        p->vsize = sizeof(uint8_t);
    }
    *(uint32_t*)p->data = type;
    uint32_t replySize = sizeof(effect_param_t) + p->psize + p->vsize;

    int32_t status = (*mItfe)->command(mItfe, EFFECT_CMD_GET_PARAM,
                                        sizeof(effect_param_t) + sizeof(uint32_t), cmd,
                                        &replySize, reply);
    if (status) {
        return status;
    }
    if (p->status) {
        return p->status;
    }
    if (replySize <
        //(MULTI_VALUES ? 2 : 1) if MULTI_VALUES is true, return 2 uint8_t values at least
        //or else return failed
        sizeof(effect_param_t) + sizeof(uint32_t) + (MULTI_VALUES ? 2 : 1) * sizeof(uint8_t)) {
        return -EINVAL;
    }

    uint8_t* params = (uint8_t*)((uint8_t*)reply + sizeof(effect_param_t) + sizeof(uint32_t));
    int numParams = 1;
    if (MULTI_VALUES) {
        numParams = (int)*params++;
    }
    if (numParams > kMaxEffectParamValues) {
        return -EINVAL;
    }
    values.clear();
    std::copy(&params[0], &params[numParams], back_inserter(values));
    return 0;
}

int32_t AmlPostEffect::getParam(uint32_t type, uint32_t& values) {
    const int kMaxEffectParamValues = 1;
    uint32_t cmd[sizeof(effect_param_t) / sizeof(uint32_t) + 1];
    uint32_t reply[sizeof(effect_param_t) / sizeof(uint32_t) + 1 + 1 + kMaxEffectParamValues];

    effect_param_t* p = (effect_param_t*)cmd;
    p->psize = sizeof(uint32_t);
    p->vsize = sizeof(uint32_t);

    *(uint32_t*)p->data = type;
    uint32_t replySize = sizeof(effect_param_t) + p->psize + p->vsize;

    int32_t status = (*mItfe)->command(mItfe, EFFECT_CMD_GET_PARAM,
                                        sizeof(effect_param_t) + sizeof(uint32_t), cmd,
                                        &replySize, reply);
    if (status) {
        return status;
    }
    if (p->status) {
        return p->status;
    }
    if (replySize <
        sizeof(effect_param_t) + sizeof(uint32_t) + sizeof(uint32_t)) {
        return -EINVAL;
    }

    uint8_t* params = (uint8_t*)((uint8_t*)reply + sizeof(effect_param_t) + sizeof(uint32_t));
    values = *(uint32_t*)params;
    return 0;
}

int AmlPostEffect::reset() {
    int reply = 0;
    uint32_t replySize = sizeof(reply);
    int type = 0;
    int value = 0;
    uint8_t paramData[sizeof(effect_param_t) + sizeof(type) + sizeof(value)];
    auto effectParam = (effect_param_t*)paramData;

    memcpy(&effectParam->data[0], &type, sizeof(type));
    memcpy(&effectParam->data[sizeof(type)], &value, sizeof(value));
    effectParam->psize = sizeof(type);
    effectParam->vsize = sizeof(value);
    int status = (*mItfe)->command(mItfe, EFFECT_CMD_RESET,
                                    sizeof(effect_param_t) + sizeof(type) + sizeof(value),
                                    effectParam, &replySize, &reply);
    if (status != 0) {
        ALOGE("reset returned an error %d", status);
    }
    if (reply != 0) {
        ALOGE("reset reply non zero %d", reply);
    }
    return status;
}


uint32_t AmlPostEffect::getInputChannelMaskInternal() {
    if (!mIdesc) {
        ALOGD("%s: mIdesc=null! return default channels:%d", __func__, AUDIO_CHANNEL_OUT_STEREO);
        return AUDIO_CHANNEL_OUT_STEREO;
    }

    if (mImplType == EFFECT_UNKNOWN_IMPL || mImplType == EFFECT_CUSTOMER_IMPL) {
        ALOGD("%s: Not AML post effect, return default channels:%d", __func__, AUDIO_CHANNEL_OUT_STEREO);
        return AUDIO_CHANNEL_OUT_STEREO;
    }

    int ret = 0;
    uint32_t libChannelMask = 0;
    uint32_t libVxInputChannelMask = 0;
    switch (mIdesc->type) {
    case EFFECT_TYPE_VIRTUAL_X:
        ret = this->getParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, libVxInputChannelMask);
        libChannelMask = amlDtsToAndroidChannelMask(libVxInputChannelMask);
        break;
    case EFFECT_TYPE_TRUE_SURROUND_HD:
        // TODO
         libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_HPEQ:
        // TODO
        libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_BALANCE:
        ret = this->getParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, libChannelMask);
        break;
    case EFFECT_TYPE_TREBLEBASE:
         // TODO
        libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_DBX:
         // TODO
          libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_DPE:
        ret = this->getParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, libChannelMask);
        break;
    case EFFECT_TYPE_MS12_V2_DAP:
         // TODO
          libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_VIRTUAL_SURROUND:
         // TODO
          libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    default:
        ALOGW("%s: %s: unknown effect type:%d, return default chMask:0x%d", __func__, mName.c_str(),
            mIdesc->type, AUDIO_CHANNEL_OUT_STEREO);
        libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    }

    if (libChannelMask == 0) {
        libChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        ALOGW("%s: %s: Failed to get inChannelMask from Lib! ret=%d, using default:0x%x",__func__, mName.c_str(),
            ret, AUDIO_CHANNEL_OUT_STEREO);
    }

    return libChannelMask;
}

uint32_t AmlPostEffect::getOutputChannelMaskIntenal() {
if (!mIdesc) {
        ALOGD("%s: %s: mIdesc=null! return default channels:%d", __func__, mName.c_str(), AUDIO_CHANNEL_OUT_STEREO);
        return AUDIO_CHANNEL_OUT_STEREO;
    }

    if (mImplType == EFFECT_UNKNOWN_IMPL || mImplType == EFFECT_CUSTOMER_IMPL) {
        ALOGD("%s: :%s Not AML post effect, return default channels:%d", __func__, mName.c_str(), AUDIO_CHANNEL_OUT_STEREO);
        return AUDIO_CHANNEL_OUT_STEREO;
    }

    int ret = 0;
    uint32_t libOutChannelMask = 0;
    uint32_t tempChMask = 0;
    switch (mIdesc->type) {
    case EFFECT_TYPE_VIRTUAL_X:
        ret = getParam(PARAM_POST_EFFECT_OUT_CHANNEL_MASK, tempChMask);
        libOutChannelMask = amlDtsToAndroidChannelMask(tempChMask);
        break;
    case EFFECT_TYPE_TRUE_SURROUND_HD:
         // TODO
         libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_HPEQ:
         // TODO
         libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_BALANCE:
        ret = this->getParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, libOutChannelMask);
        break;
    case EFFECT_TYPE_TREBLEBASE:
         // TODO
         libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_DBX:
         // TODO
         libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_DPE:
        ret = this->getParam(PARAM_POST_EFFECT_OUT_CHANNEL_MASK, libOutChannelMask);
        break;
    case EFFECT_TYPE_MS12_V2_DAP:
         // TODO
         libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    case EFFECT_TYPE_VIRTUAL_SURROUND:
         // TODO
         libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    default:
        ALOGW("%s: %s: unknown effect type:%d, return default chMask:0x%d",__func__, mName.c_str(),
            mIdesc->type, AUDIO_CHANNEL_OUT_STEREO);
        libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        break;
    }

    if (libOutChannelMask == 0) {
        libOutChannelMask = AUDIO_CHANNEL_OUT_STEREO;
        ALOGW("%s: %s: Failed to get inChannelMask from Lib! ret=%d, using default:0x%x",__func__, mName.c_str(),
            ret, AUDIO_CHANNEL_OUT_STEREO);
    }
    return libOutChannelMask;
}

void AmlPostEffect::updateInputChannelMask() {
    mInChMask = getInputChannelMaskInternal();
    mInputChannels = popcount(mInChMask);
}

bool AmlPostEffect::isBypass2ChDtsVx() {
    if (mInputChannels > 2) {
        return true;
    }
    return false;
}

int32_t AmlPostEffect::vxProcess(audio_buffer_t* inBuf, audio_buffer_t* outBuf, const AmlEffectBufferInfo *sourceBufferInf)
{
    void *sourceBuffer = inBuf->raw;
    size_t sourceFrameCount = inBuf->frameCount;
    const size_t src_channel_num = sourceBufferInf->channels;
    const size_t dst_channel_num = mInputChannels;
    int32_t ret = 0;

    if (src_channel_num != dst_channel_num) {
        const size_t sample_bytes = (sourceBufferInf->format == AUDIO_FORMAT_PCM_16_BIT) ? 2 : 4;
        const size_t sample_count = inBuf->frameCount;
        const size_t single_channel_byte_count = sample_bytes * sample_count;
        const size_t required_buffer_size = dst_channel_num * single_channel_byte_count;

        if (mProcessingBuffer == nullptr) {
            mProcessingBuffer = malloc(required_buffer_size);
            if (mProcessingBuffer == nullptr) {
                ret = -ENOMEM;
                goto exit;
            }
            mProcessingBufferSize = required_buffer_size;
            memset(mProcessingBuffer, 0, mProcessingBufferSize);
        }
        else if (mProcessingBufferSize < required_buffer_size) {
            free(mProcessingBuffer);
            mProcessingBuffer = malloc(required_buffer_size);
            if (mProcessingBuffer == nullptr) {
                ret = -ENOMEM;
                mProcessingBufferSize = 0;
                goto exit;
            }
            mProcessingBufferSize = required_buffer_size;
            memset(mProcessingBuffer, 0, mProcessingBufferSize);
        }

        for (size_t i = 0; i < dst_channel_num; i++) {
            mChannelMap[i] = (i < src_channel_num) ? i :  - 1;
        }

        if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
            char filePathName[256] = {0};
            snprintf(filePathName, 256, "/data/vendor/audiohal/pre_remap_%zuch.raw", src_channel_num);
            aml_dump_audio_bitstreams(filePathName, inBuf->raw, inBuf->frameCount * sourceBufferInf->frameSize);
        }

        memcpy_by_index_array(
            mProcessingBuffer,               // dest buffer
            dst_channel_num,        // dest channel count
            inBuf->raw,                      // source buffer
            src_channel_num,        // source channel count
            mChannelMap,                  // channel map (int8_t*, size = dest_channel_count)
            sample_bytes,            // sample size
            inBuf->frameCount              // frame count (inBuf->frame_count)
        );

        if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
            char filePathName[256] = {0};
            snprintf(filePathName, 256, "/data/vendor/audiohal/after_remap_%zuch.raw", dst_channel_num);
            aml_dump_audio_bitstreams(filePathName, mProcessingBuffer, required_buffer_size);
        }

        sourceBuffer = mProcessingBuffer;
        sourceFrameCount = inBuf->frameCount;
    }

exit:
    audio_buffer_t tempBuffer;
    tempBuffer.raw = sourceBuffer;
    tempBuffer.frameCount = sourceFrameCount;
    if (ret == 0) {
        ret = (*mItfe)->process(mItfe, &tempBuffer, outBuf);
    }

    return ret;
}


bool AmlPostEffect::isDtsVxInputChannelChanged(const AmlEffectBufferInfo *sourceBufferInfo) {
    bool isChanged = false;
    //if data source form DTS decoder output then check DTS decoder output channel info changed
    if (sourceBufferInfo->sourceType == AUDIO_SOURCE_DTS) {
        uint32_t amlDtsDecoderChMask = dca_get_out_chmask_internal();
        uint32_t amlDtsDecoderChannels = popcount(amlDtsDecoderChMask);
        if (amlDtsDecoderChMask == 0) {
            amlDtsDecoderChMask = AML_DTS_CHANNEL_MASK_2_0;
            amlDtsDecoderChannels = 2;
        }

        if (amlDtsDecoderChannels != mInputChannels || amlDtsDecoderChMask != androidToAmLDtsChannelMask(mInChMask)) {
            ALOGD("%s() From:%s dtsOutChannels:%d, dtsOutChMask:0x%x, mInputChannels:%d, mInChMask:0x%x",
                    __func__, aml_audio_effect_source_enum_to_string(sourceBufferInfo->sourceType),
                    amlDtsDecoderChannels, amlDtsDecoderChMask, mInputChannels, mInChMask);
            isChanged = true;
        }
        if (sourceBufferInfo->channels != amlDtsDecoderChannels) {
            ALOGW("%s() Warning! DTS outChannels:%d != sourceChannels:%d", __func__, amlDtsDecoderChannels, sourceBufferInfo->channels);
        }
    } else if(sourceBufferInfo->sourceType == AUDIO_SOURCE_MS12 || sourceBufferInfo->sourceType == AUDIO_SOURCE_NONE) {
        int newClosetChMask = getClosestVxChMask(sourceBufferInfo->channels);
        int newClosetChannels = popcount(newClosetChMask);
        if (mInputChannels != newClosetChannels) {
            ALOGW("%s() From:%s closetChannels:%d sourceChannels:%d mInputChannels:%d",
                __func__, aml_audio_effect_source_enum_to_string(sourceBufferInfo->sourceType),
                newClosetChannels, sourceBufferInfo->channels, mInputChannels);
            isChanged = true;
        }
    } else {
        if (mInputChannels != sourceBufferInfo->channels) {
            isChanged = true;
            ALOGW("%s() From:%s mInputChannels:%d sourceChannels:%d", __func__, aml_audio_effect_source_enum_to_string(sourceBufferInfo->sourceType),
                mInputChannels, sourceBufferInfo->channels);
        }
    }
    return isChanged;
}

uint32_t AmlPostEffect::getDtsDcaChannels()
{
    uint32_t chmask = dca_get_out_chmask_internal();
    return popcount(chmask);
}

void AmlPostEffect::flush() {
    if (!mIsFlushed) {
        reset();

        mInChMask = 0;
        mInputChannels = 0;

        mOutChMask = getOutputChannelMaskIntenal();
        mOutputChannels = popcount(mOutChMask);
        mIsFlushed = true;
        ALOGI("%s() done! mInputChannels:%d", __func__, mInputChannels);
    }
}

//Return the closet DTS-type channel mask information based on the data source.
const AmlEffectBufferInfo AmlPostEffect::getNewVxInputChanneInfo(const AmlEffectBufferInfo *sourceBufferInfo)
{
    AmlEffectBufferInfo inputBufferInfo = *sourceBufferInfo;
    //if data source form DTS decoder output then check DTS decoder output channel info changed
    if (sourceBufferInfo->sourceType == AUDIO_SOURCE_DTS) {
        uint32_t amlDtsDecoderChMask = dca_get_out_chmask_internal();
        uint32_t amlDtsDecoderChannels = popcount(amlDtsDecoderChMask);

        if (amlDtsDecoderChMask == 0) {
            amlDtsDecoderChMask = AML_DTS_CHANNEL_MASK_2_0;
            amlDtsDecoderChannels = 2;
        }
        inputBufferInfo.channelMask = amlDtsDecoderChMask;
        inputBufferInfo.channels = amlDtsDecoderChannels;
    } else if(sourceBufferInfo->sourceType == AUDIO_SOURCE_MS12 || sourceBufferInfo->sourceType == AUDIO_SOURCE_NONE) {
        inputBufferInfo.channelMask = getClosestVxChMask(sourceBufferInfo->channels);;
        inputBufferInfo.channels = popcount(inputBufferInfo.channelMask);
    } else {
        inputBufferInfo.channelMask = sourceBufferInfo->channelMask;
        inputBufferInfo.channels = sourceBufferInfo->channels;
    }

    inputBufferInfo.sourceType = sourceBufferInfo->sourceType;

    return inputBufferInfo;
}

int AmlPostEffect::setDtsVxInputChannelInfo(const AmlEffectBufferInfo* inputBufferInfo) {
    uint32_t closetInputChMask = inputBufferInfo->channelMask;
    uint32_t closetInputchannels = inputBufferInfo->channels;

    reset();

    int retChannels = setParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, closetInputChMask);
    if (retChannels != popcount(closetInputChMask)) {
        /* if VX can't set input mode, force dts decoder stereo output */
        if (retChannels == 2) {
            dca_set_out_ch_internal(2);
            ALOGW("%s() Failed to set inputChannelMask:0x%x, force dts decoder stereo output! retChannels: %d", __func__, closetInputChMask, retChannels);
        }
    }

    mInChMask = getInputChannelMaskInternal();
    mInputChannels = popcount(mInChMask);

    //update mInputChannels & mInputChannelMask checkAndsetInputChannelInfo
    ALOGD("%s: %s! newInputChmask: 0x%x, newInputChannels: %d, mInputChannels: %d", __func__,
        mInputChannels == popcount(closetInputChMask) ? "success" : "failed",
        closetInputChMask, closetInputchannels, mInputChannels);
    return 0;
}

int AmlPostEffect::checkAndsetInputChannelInfo(const AmlEffectBufferInfo *sourceBufferInfo) {
    if (sourceBufferInfo->channels != popcount(sourceBufferInfo->channelMask)) {
        ALOGW("%s: Warning! Invalid sourceBufferInfo, channels:%d, channelMask:0x%x",
            __func__, sourceBufferInfo->channels, sourceBufferInfo->channelMask);
        return -EINVAL;
    }

    if (mInputChannels == sourceBufferInfo->channels && mInChMask == sourceBufferInfo->channelMask) {
        ALOGI("[%s] [%s] Not changed inputChannelMask:0x%x", __func__, mName.c_str(), sourceBufferInfo->channelMask);
        return 0;
    }

    int ret = 0;
    bool resetInputChannels = false;
    if (isDTSVx()) {
        ret = setDtsVxInputChannelInfo(sourceBufferInfo);
        resetInputChannels = true;
    }
    if (isBalance()) {
        setParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, sourceBufferInfo->channelMask);
        resetInputChannels = true;
    }
    if (isDpe()) {
        setParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, sourceBufferInfo->channelMask);
        resetInputChannels = true;
    }

    if (resetInputChannels) {
        mInChMask = getInputChannelMaskInternal();
        mInputChannels = popcount(mInChMask);

        mOutChMask = getOutputChannelMaskIntenal();
        mOutputChannels = popcount(mOutChMask);
        ALOGD("%s: [%s] %s mInputChannels:%d newInputChannels:%d", __func__, mName.c_str(),
                    (sourceBufferInfo->channels == mInputChannels ? "Success!" : "Failed!"), mInputChannels, sourceBufferInfo->channels);
    }

    return ret;
}

bool AmlPostEffect::isSameOutputBufferInfo(const AmlEffectBufferInfo *outBufferInfo) {
    if (mOutputChannels == outBufferInfo->channels && mOutChMask == outBufferInfo->channelMask) {
        return true;
    }
    return false;
}

int AmlPostEffect::setDtsVxOutputChannelInfo(const AmlEffectBufferInfo &outputBufferInfo) {
    int setChannels = outputBufferInfo.channels;
    uint32_t setChMask = outputBufferInfo.channelMask;
    uint32_t dtsChMask = androidToAmLDtsChannelMask(setChMask);
    int ret = 0;
    uint32_t libCurOutChMask = 0;

    ret = getParam(PARAM_POST_EFFECT_IN_CHANNEL_MASK, libCurOutChMask);
    if (ret != 0) {
        ALOGW("%s: Failed to get outChannelMask, ret:%d", __FUNCTION__, ret);
        return ret;
    }

    reset();

    int retChannels = setParam(PARAM_POST_EFFECT_OUT_CHANNEL_MASK, dtsChMask);
    if (retChannels != popcount(dtsChMask)) {
        ALOGW("%s: Failed to set outChannelMask:0x%x, ret:%d", __func__, dtsChMask, ret);
        return -EINVAL;
    }

    //update mOutputChannels & mOutChMask in checkAndsetOutputChannelInfo
    ALOGI("%s: OK, [%s] newOutChanelMask:0x%x newOutChannels:%d mOutputChannels: %d", __func__, getName(), setChMask, setChannels, mOutputChannels);
    return ret;
}

int AmlPostEffect::checkAndsetOutputChannelInfo(const AmlEffectBufferInfo *outBufferInfo) {
    if (outBufferInfo->channels != popcount(outBufferInfo->channelMask)) {
        ALOGW("%s: [%s] Invalid AmlEffectBufferInfo, channels:%d, channelMask:0x%x",
            __func__,  mName.c_str(), outBufferInfo->channels, outBufferInfo->channelMask);
        return -EINVAL;
    }

    if (mOutputChannels == outBufferInfo->channels && mOutChMask == outBufferInfo->channelMask) {
        ALOGI("[%s] [%s] Not changed outputChannelMask:0x%x", __func__, mName.c_str(), outBufferInfo->channelMask);
        return 0;
    }

    int ret = 0;
    if (isDTSVx()) {
        ret = setDtsVxOutputChannelInfo(*outBufferInfo);
    }
    if (isBalance()) {
       ret = setParam(PARAM_POST_EFFECT_OUT_CHANNEL_MASK, outBufferInfo->channelMask);
    }
    if (isDpe()) {
       ret = setParam(PARAM_POST_EFFECT_OUT_CHANNEL_MASK, outBufferInfo->channelMask);
    }

    mInChMask = getInputChannelMaskInternal();
    mInputChannels = popcount(mInChMask);
    mOutChMask = getOutputChannelMaskIntenal();
    mOutputChannels = popcount(mOutChMask);
    ALOGD("%s: [%s] %s mOutputChannels: %d newOutputChannels: %d", __func__, mName.c_str(),
        (outBufferInfo->channels == mOutputChannels ? "Success!" : "Failed!"), mOutputChannels, outBufferInfo->channels);
    return ret;
}

//static API
uint32_t AmlPostEffect::androidToAmLDtsChannelMask(uint32_t adChannelMask) {
    uint32_t dtsMask = 0;
    uint32_t adChannels = audio_channel_count_from_out_mask(adChannelMask);
    switch (adChannels) {
        case 2:
            dtsMask = AML_DTS_CHANNEL_MASK_2_0;
            break;
        case 3:
            dtsMask = AML_DTS_CHANNEL_MASK_2_1;
            break;
        case 5:
            dtsMask = AML_DTS_CHANNEL_MASK_2_1_2;
            break;
        case 6:
            dtsMask = AML_DTS_CHANNEL_MASK_5_1;
            break;
         case 8:
            if (adChannelMask & AUDIO_CHANNEL_OUT_SIDE_LEFT) {
                dtsMask = AML_DTS_CHANNEL_MASK_7_1;
            } else {
                dtsMask = AML_DTS_CHANNEL_MASK_5_1_2;
            }
            break;
        case 10:
            dtsMask = AML_DTS_CHANNEL_MASK_5_1_4;
            break;
        case 12:
            dtsMask = AML_DTS_CHANNEL_MASK_7_1_4;
            break;
        default:
            dtsMask = adChannelMask;
            ALOGW("%s: unsupport adChannelMask:0x%x adChannels:%d",__func__, adChannelMask, adChannels);
            break;
    }
    return dtsMask;
}

//static API
uint32_t AmlPostEffect::amlDtsToAndroidChannelMask(uint32_t amlDtsChannelMask) {
    // Initialize Android mask to 0 (default: no channels mapped)
    uint32_t androidMask = 0;

    // Validate input (reject mask with only unmapped DTS channels)
    const uint32_t DTS_UNMAPPED_MASK = (AML_DTS_MASK_SPEAKER_Ltf | AML_DTS_MASK_SPEAKER_Rtf |
                                        AML_DTS_MASK_SPEAKER_Ltr | AML_DTS_MASK_SPEAKER_Rtr);
    if ((amlDtsChannelMask & ~DTS_UNMAPPED_MASK) == 0) {
        return 0; // No valid mapped channels
    }

    // -------------------------- Basic Front/Center Channels --------------------------
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_LEFT) {
        androidMask |= AUDIO_CHANNEL_OUT_FRONT_LEFT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_RIGHT) {
        androidMask |= AUDIO_CHANNEL_OUT_FRONT_RIGHT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_CENTER) {
        androidMask |= AUDIO_CHANNEL_OUT_FRONT_CENTER;
    }

    // -------------------------- Surround Channels (Back/Side) --------------------------
    // Prioritize LS/RS for Back Left/Right; fallback to Lsr/Rsr if LS/RS not set
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_LS) {
        androidMask |= AUDIO_CHANNEL_OUT_BACK_LEFT;
    } else if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Lsr) {
        androidMask |= AUDIO_CHANNEL_OUT_BACK_LEFT;
    }

    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_RS) {
        androidMask |= AUDIO_CHANNEL_OUT_BACK_RIGHT;
    } else if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rsr) {
        androidMask |= AUDIO_CHANNEL_OUT_BACK_RIGHT;
    }

    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Cs) {
        androidMask |= AUDIO_CHANNEL_OUT_BACK_CENTER;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Lss) {
        androidMask |= AUDIO_CHANNEL_OUT_SIDE_LEFT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rss) {
        androidMask |= AUDIO_CHANNEL_OUT_SIDE_RIGHT;
    }

    // -------------------------- Center Side Channels (Front Left/Right of Center) --------------------------
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Lc) {
        androidMask |= AUDIO_CHANNEL_OUT_FRONT_LEFT_OF_CENTER;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rc) {
        androidMask |= AUDIO_CHANNEL_OUT_FRONT_RIGHT_OF_CENTER;
    }

    // -------------------------- Low Frequency Channels (LFE/LFE2) --------------------------
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_LFE1) {
        androidMask |= AUDIO_CHANNEL_OUT_LOW_FREQUENCY;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_LFE2) {
        androidMask |= AUDIO_CHANNEL_OUT_LOW_FREQUENCY_2;
    }

    // -------------------------- Top/Height Channels --------------------------
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Lh) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_FRONT_LEFT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Ch) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_FRONT_CENTER;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rh) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_FRONT_RIGHT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Oh) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_CENTER;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Lhr) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_BACK_LEFT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Chr) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_BACK_CENTER;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rhr) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_BACK_RIGHT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Lhs) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_SIDE_LEFT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rhs) {
        androidMask |= AUDIO_CHANNEL_OUT_TOP_SIDE_RIGHT;
    }

    // -------------------------- Wide Front Channels --------------------------
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Lw) {
        androidMask |= AUDIO_CHANNEL_OUT_FRONT_WIDE_LEFT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rw) {
        androidMask |= AUDIO_CHANNEL_OUT_FRONT_WIDE_RIGHT;
    }

    // -------------------------- Bottom Front Channels --------------------------
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Llf) {
        androidMask |= AUDIO_CHANNEL_OUT_BOTTOM_FRONT_LEFT;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Clf) {
        androidMask |= AUDIO_CHANNEL_OUT_BOTTOM_FRONT_CENTER;
    }
    if (amlDtsChannelMask & AML_DTS_MASK_SPEAKER_Rlf) {
        androidMask |= AUDIO_CHANNEL_OUT_BOTTOM_FRONT_RIGHT;
    }

    // -------------------------- Special Notes --------------------------
    // 1. DTS Ltf/Rtf/Ltr/Rtr: No Android equivalent → ignored
    // 2. Android HAPTIC_A/B: No DTS equivalent → not set in conversion
    // 3. Lsr/Rsr (DTS) → fallback for Back Left/Right (Android) if LS/RS not present

    return androidMask;
}

//static API
bool AmlPostEffect::validateChannelCountMatch(uint32_t androidChannelMask, uint32_t amlDtsChannelMask) {
    uint32_t androidOutputChannels = audio_channel_count_from_out_mask(androidChannelMask);
    uint32_t dtsChannels = popcount(amlDtsChannelMask);
    return (androidOutputChannels == dtsChannels ? true : false);
}
