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

#ifndef __AML_EFFECT_BASE_H__
#define __AML_EFFECT_BASE_H__

#include <cutils/log.h>
#include <system/audio.h>
#include "aml_audio_types_def.h"

#define AML_POST_EFFECT_DEFAULT_SAMPLE_RATE         48000
#define AML_POST_EFFECT_DEFAULT_FORMAT              AUDIO_FORMAT_PCM_32_BIT

typedef enum aml_post_effect_info_type {
    EFFECT_TYPE_VIRTUAL_X = 0,
    EFFECT_TYPE_TRUE_SURROUND_HD,
    EFFECT_TYPE_HPEQ,
    EFFECT_TYPE_BALANCE,
    EFFECT_TYPE_TREBLEBASE,
    EFFECT_TYPE_DBX,
    EFFECT_TYPE_DPE,
    EFFECT_TYPE_MS12_V2_DAP,
    EFFECT_TYPE_VIRTUAL_SURROUND,
    EFFECT_TYPE_MAX,
} AmlPostEffectType;

enum aml_effect_owner_type {
    EFFECT_OWNEDBY_STREAMOUT = 0,
    EFFECT_OWNEDBY_DEVICE,
};

/*
 *  Dual audio effect control mode
*/
enum audio_effect_mode {
    EFFECT_MODE_OFF = 1,
    EFFECT_MODE_DAP,
    EFFECT_MODE_VX,
    EFFECT_MODE_AUTO,
};

struct effect_insert_seq_desc {
    int type;
    int seq;
    const char *name;
    bool isSupportMultiChannel;
};

typedef struct aml_effect_buffer_info {
    audio_format_t format;
    int channels;
    uint32_t channelMask;
    int sampleRate;
    int frameSize;
    uint32_t frameCount;
    aml_audio_data_from_type sourceType;
} AmlEffectBufferInfo;

#define ASSIGN_AML_EFFECT_BUFFER_INFO_FORMAT_CHANNEL(_format, _channels, _channelMask, _frameCount) \
{                                                                                   \
    .format = (_format),  /*default 32bit PCM */                                    \
    .channels = (int)(_channels),                                                   \
    .channelMask = (uint32_t)(_channelMask),                                        \
    .sampleRate = 48000,                /*default sample rate 48kHz*/               \
    .frameSize =(int)(_channels * audio_bytes_per_sample(_format)),                 \
    .frameCount = (uint32_t)(_frameCount),                                          \
    .sourceType = AUDIO_SOURCE_NONE     /*default source type NONE*/                \
}

#define ASSIGN_AML_EFFECT_BUFFER_INFO_CHANNEL(_channels, _channelMask, _frameCount) \
{                                                                                   \
    .format = AUDIO_FORMAT_PCM_32_BIT,  /*default 32bit PCM */                      \
    .channels = (int)(_channels),                                                   \
    .channelMask = (uint32_t)(_channelMask),                                        \
    .sampleRate = 48000,                /*default sample rate 48kHz*/               \
    .frameSize =(int)(_channels * audio_bytes_per_sample(AUDIO_FORMAT_PCM_32_BIT)), \
    .frameCount = (uint32_t)(_frameCount),                                          \
    .sourceType = AUDIO_SOURCE_NONE     /*default source type NONE*/                \
}

#define ASSIGN_AML_EFFECT_BUFFER_INFO_ALL(_format, _channels, _channelMask, _sampleRate, _frameSize, _frameCount, _sourceType) \
{                                                                                                                              \
    .format = (_format),                                                                                                       \
    .channels = int(_channels),                                                                                                \
    .channelMask = (_channelMask),                                                                                             \
    .sampleRate = int(_sampleRate),                                                                                            \
    .frameSize = (int)(_frameSize),                                                                                            \
    .frameCount = (uint32_t)_frameCount,                                                                                       \
    .sourceType = _sourceType                                                                                                  \
}

typedef struct aml_effect_io_buffer_info {
    AmlEffectBufferInfo in;
    AmlEffectBufferInfo out;
} AmlEffectIOBufferInfo;

#define ASSIGN_AML_EFFECT_IO_BUFFER_INFO_IN(_channels, _channelMask, _frameCount) \
{                                                                                   \
    .in = {                                                                         \
        .format = AUDIO_FORMAT_PCM_32_BIT,                                          \
        .channels = (int)(_channels),                                               \
        .channelMask = (uint32_t)(_channelMask),                                    \
        .sampleRate = 48000,                                                        \
        .frameSize = (int)(_channels * audio_bytes_per_sample(AUDIO_FORMAT_PCM_32_BIT)), \
        .frameCount = (uint32_t)(_frameCount),                                      \
        .sourceType = AUDIO_SOURCE_NONE                                             \
    }                                                                               \
}

#define ASSIGN_AML_EFFECT_IO_BUFFER_INFO_OUT(_channels, _channelMask, _frameCount) \
{                                                                                   \
    .out = {                                                                         \
        .format = AUDIO_FORMAT_PCM_32_BIT,                                          \
        .channels = (int)(_channels),                                               \
        .channelMask = (uint32_t)(_channelMask),                                    \
        .sampleRate = 48000,                                                        \
        .frameSize = (int)(_channels * audio_bytes_per_sample(AUDIO_FORMAT_PCM_32_BIT)), \
        .frameCount = (uint32_t)(_frameCount),                                      \
        .sourceType = AUDIO_SOURCE_NONE                                             \
    }                                                                               \
}

typedef struct aml_effect_output_config {
    uint32_t channels;
    uint32_t channelMask;
} AmlEffectOutputConfig;

#define DEFAULT_EFFECT_OUTPUT_CONFIG    {.channels = 3, .channelMask = AUDIO_CHANNEL_OUT_2POINT1}


static const char* amlPostEffectTypeToString(AmlPostEffectType type) {
    switch (type) {
        case EFFECT_TYPE_VIRTUAL_X:
            return "VIRTUAL_X";
        case EFFECT_TYPE_TRUE_SURROUND_HD:
            return "TRUE_SURROUND_HD";
        case EFFECT_TYPE_HPEQ:
            return "HPEQ";
        case EFFECT_TYPE_BALANCE:
            return "BALANCE";
        case EFFECT_TYPE_TREBLEBASE:
            return "TREBLEBASE";
        case EFFECT_TYPE_DBX:
            return "DBX";
        case EFFECT_TYPE_DPE:
            return "DPE";
        case EFFECT_TYPE_MS12_V2_DAP:
            return "MS12_V2_DAP";
        case EFFECT_TYPE_VIRTUAL_SURROUND:
            return "VIRTUAL_SURROUND";
        case EFFECT_TYPE_MAX:
            return "EFFECT_TYPE_MAX";
        default:
            return "UNKNOWN_EFFECT";
    }
}
static const char* aml_audio_effect_source_enum_to_string(aml_audio_data_from_type type) {
    switch (type) {
        case AUDIO_SOURCE_NONE:
            return "NONE";
        case AUDIO_SOURCE_DTS:
            return "DTS";
        case AUDIO_SOURCE_MS12:
            return "MS12";
        default:
            return "UNKNOWN";
    }
}

static void dumpAmlEffectBufferInfo(const AmlEffectBufferInfo* info, const char * tag) {
    if (!info) {
        ALOGD("info is nullptr");
        return;
    }
    ALOGD("%s: sourceType: %s format: 0x%x channels: %d channelMask: 0x%x sampleRate: %d frameSize: %d frameCount: %d",
        tag!=NULL? tag : "dumpAmlEffectBufferInfo", aml_audio_effect_source_enum_to_string(info->sourceType), info->format, info->channels, info->channelMask, info->sampleRate, info->frameSize, info->frameCount);
}

#endif /* __AML_EFFECT_BASE_H__ */