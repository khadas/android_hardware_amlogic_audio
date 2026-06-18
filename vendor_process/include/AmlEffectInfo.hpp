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

#pragma once

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <vector>
#include <string>
#include <cutils/properties.h>
#include <log/log.h>
#include <system/audio.h>
#include <system/audio_effect.h>
#include <hardware/audio_effect.h>

#include "aml_effect_base.h"
#include "aml_dts_chmask_table.h"


//#define DECF_SUB_EFFECT_PROFILING 1

class AmlPostEffect {
public:
    AmlPostEffect();
    AmlPostEffect(const char *name, effect_handle_t handle, const struct effect_insert_seq_desc *idesc, audio_port_handle_t portHandle, int index);
    ~AmlPostEffect();

    int32_t process(audio_buffer_t* inBuf, audio_buffer_t* outBuf, const AmlEffectBufferInfo *sourceBufferInf);

    int32_t setParam(uint32_t type, uint32_t const value);

    int setParam(uint32_t type, const std::vector<uint8_t>& values);

    int32_t getParam(uint32_t type, std::vector<uint8_t>& values, bool MULTI_VALUES = true);

    int32_t getParam(uint32_t type, uint32_t& values);

    int reset();

    bool isDtsVxInputChannelChanged(const AmlEffectBufferInfo *sourceBufferInfo);
    void flush();
    uint32_t getDtsDcaChannels();
    //Return the closet DTS-type channel mask information based on the data source.
    const AmlEffectBufferInfo getNewVxInputChanneInfo(const AmlEffectBufferInfo *sourceBufferInfo);

    int setDtsVxInputChannelInfo(const AmlEffectBufferInfo* inputBufferInfo);

    int checkAndsetInputChannelInfo(const AmlEffectBufferInfo *sourceBufferInfo);

    int setDtsVxOutputChannelInfo(const AmlEffectBufferInfo &inputBufferInfo);

    bool isSameOutputBufferInfo(const AmlEffectBufferInfo *outBufferInfo);

    int checkAndsetOutputChannelInfo(const AmlEffectBufferInfo *outBufferInfo);

    bool isInputChannelChanged(const AmlEffectBufferInfo *sourceBufferInfo) const {
        return (sourceBufferInfo->channels != mInputChannels ? true : false);
    }

    bool isDTSVx() const {
        return mIdesc && mIdesc->type ==  AmlPostEffectType::EFFECT_TYPE_VIRTUAL_X;
    }

    bool isBalance() const {
        return mIdesc && mIdesc->type ==  AmlPostEffectType::EFFECT_TYPE_BALANCE;
    }

    bool isDpe() const {
        return mIdesc && mIdesc->type == AmlPostEffectType::EFFECT_TYPE_DPE;
    }

    bool isHpeq() const {
        return mIdesc && mIdesc->type == AmlPostEffectType::EFFECT_TYPE_HPEQ;
    }

    bool isBypass2ChDtsVx(); // for 2ch dts virtual x, bypass it

    bool isDap() const {
        return mIdesc && mIdesc->type == AmlPostEffectType::EFFECT_TYPE_MS12_V2_DAP;
    }

    bool isSupportMultiChannel() {
        return mSupportMultiChannelProcess;
    }

    bool isMultiOutput() {
        return (mOutputChannels > 2 ? true : false);
    }

    bool isSameEffectHandle(effect_handle_t handle) const {
        return (mItfe == handle ? true : false);
    }

    const struct effect_insert_seq_desc* getInsertDesc() const {
        return mIdesc;
    }

    const char* getName() const {
        if (mIdesc) {
            return mIdesc->name;
        } else {
            return mName.c_str();
        }
    }

    int getIndex() const {
        return mIndex;
    }

    void setIndex(int index) {
        mIndex = index;
    }

    uint32_t getInChNum() const {
        return mInputChannels;
    }

    uint32_t getInChMask() const {
        return mInChMask;
    }

    uint32_t getOutChNum() const {
        return mOutputChannels;
    }

    uint32_t getOutChMask() const {
        return mOutChMask;
    }

    void updateInputChannelMask();

    void dump() const;

    enum aml_post_effect_impl_type {
        EFFECT_UNKNOWN_IMPL = 0,
        EFFECT_AML_IMPL_BASIC,
        EFFECT_AML_IMPL_THIRD_PARTY,
        EFFECT_CUSTOMER_IMPL,
    };

    const char* amlPostEffectImplTypeToString(enum aml_post_effect_impl_type impl_type) {
        switch (impl_type) {
            case EFFECT_UNKNOWN_IMPL:
                return "EFFECT_UNKNOWN_IMPL";
            case EFFECT_AML_IMPL_BASIC:
                return "EFFECT_AML_IMPL_BASIC";
            case EFFECT_AML_IMPL_THIRD_PARTY:
                return "EFFECT_AML_IMPL_THIRD_PARTY";
            case EFFECT_CUSTOMER_IMPL:
                return "EFFECT_CUSTOMER_IMPL";
            default:
                return "UNKNOWN_IMPL";
        }
    }

    uint32_t getClosestVxChMask(uint32_t inputChannels) {
        if (inputChannels <= 2) {
            return AML_DTS_CHANNEL_MASK_2_0;
        }
        if (inputChannels <= 6) {
            return AML_DTS_CHANNEL_MASK_5_1;
        }
        if (inputChannels <= 8) {
            return AML_DTS_CHANNEL_MASK_7_1;
        }
        if (inputChannels <= 10) {
            return AML_DTS_CHANNEL_MASK_5_1_4;
        }
        return AML_DTS_CHANNEL_MASK_7_1_4;
    }

    static constexpr uint32_t kVXSupportChannels[] = {
        AML_DTS_CHANNEL_MASK_2_0,
        AML_DTS_CHANNEL_MASK_5_1,
        AML_DTS_CHANNEL_MASK_7_1,
        AML_DTS_CHANNEL_MASK_5_1_2,
        AML_DTS_CHANNEL_MASK_5_1_4,
        AML_DTS_CHANNEL_MASK_7_1_4,
    };

    static constexpr audio_channel_mask_t kChMasks[] = {
              AUDIO_CHANNEL_OUT_MONO,          AUDIO_CHANNEL_OUT_STEREO,
              AUDIO_CHANNEL_OUT_2POINT1,       AUDIO_CHANNEL_OUT_2POINT0POINT2,
              AUDIO_CHANNEL_OUT_QUAD,          AUDIO_CHANNEL_OUT_QUAD_BACK,
              AUDIO_CHANNEL_OUT_QUAD_SIDE,     AUDIO_CHANNEL_OUT_SURROUND,
              AUDIO_CHANNEL_INDEX_MASK_4,      AUDIO_CHANNEL_OUT_2POINT1POINT2,
              AUDIO_CHANNEL_OUT_3POINT0POINT2, AUDIO_CHANNEL_OUT_PENTA,
              AUDIO_CHANNEL_INDEX_MASK_5,      AUDIO_CHANNEL_OUT_3POINT1POINT2,
              AUDIO_CHANNEL_OUT_5POINT1,       AUDIO_CHANNEL_OUT_5POINT1_BACK,
              AUDIO_CHANNEL_OUT_5POINT1_SIDE,  AUDIO_CHANNEL_INDEX_MASK_6,
              AUDIO_CHANNEL_OUT_6POINT1,       AUDIO_CHANNEL_INDEX_MASK_7,
              AUDIO_CHANNEL_OUT_5POINT1POINT2, AUDIO_CHANNEL_OUT_7POINT1,
              AUDIO_CHANNEL_INDEX_MASK_8,      AUDIO_CHANNEL_INDEX_MASK_9,
              AUDIO_CHANNEL_INDEX_MASK_10,     AUDIO_CHANNEL_INDEX_MASK_11,
              AUDIO_CHANNEL_INDEX_MASK_12,     AUDIO_CHANNEL_INDEX_MASK_13,
              AUDIO_CHANNEL_INDEX_MASK_14,     AUDIO_CHANNEL_INDEX_MASK_15,
              AUDIO_CHANNEL_INDEX_MASK_16,     AUDIO_CHANNEL_INDEX_MASK_17,
              AUDIO_CHANNEL_INDEX_MASK_18,     AUDIO_CHANNEL_INDEX_MASK_19,
              AUDIO_CHANNEL_INDEX_MASK_20,     AUDIO_CHANNEL_INDEX_MASK_21,
              AUDIO_CHANNEL_INDEX_MASK_22,     AUDIO_CHANNEL_INDEX_MASK_23,
              AUDIO_CHANNEL_INDEX_MASK_24,
      };

      static constexpr size_t kNumChMasks = std::size(kChMasks);
      static constexpr size_t kMaxSupportChannels = 12;

      static uint32_t androidToAmLDtsChannelMask(uint32_t adChannelMask);
      static uint32_t amlDtsToAndroidChannelMask(uint32_t dtsChannelMask);
      static bool validateChannelCountMatch(uint32_t androidChannelMask, uint32_t dtsChannelMask);

private:
    uint32_t getInputChannelMaskInternal();
    uint32_t getOutputChannelMaskIntenal();
    int32_t vxProcess(audio_buffer_t* inBuf, audio_buffer_t* outBuf, const AmlEffectBufferInfo *sourceBufferInf);

    effect_handle_t mItfe;
    //port_handle for device effect
    audio_port_handle_t mPortHandle;
    std::string mName;
    //bool effect_is_repeat_create;
    int mIndex;
    uint32_t mInputChannels;
    uint32_t mOutputChannels;
    //android channel mask
    uint32_t mInChMask;
    //android channel mask
    uint32_t mOutChMask;
    enum aml_post_effect_impl_type mImplType;
    int mOwner;
    //insert sequence descriptor
    const struct effect_insert_seq_desc *mIdesc;
    bool mSupportMultiChannelProcess;
    void* mProcessingBuffer;
    int mProcessingBufferSize;
    int8_t mChannelMap[kMaxSupportChannels];
    bool mIsFlushed;

#if DECF_SUB_EFFECT_PROFILING
    static constexpr float kDefaultMcpuFreqKHz = 1908000.0; // kHz

    int64_t mProcessed_time_us;
    int mProcessed_sample_count;
    int mCur_cpu_freq;   // kHZ
#endif
};
