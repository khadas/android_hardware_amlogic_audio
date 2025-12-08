/*
 * Copyright 2023 Amlogic Inc. All rights reserved.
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

#ifndef __AI_AUDIO_COMMON__
#define __AI_AUDIO_COMMON__

#include <stdint.h>
#include <system/audio.h>

typedef enum {
    AML_AI_TYPE_UNKNOWN = -1,
    AML_AI_TYPE_LOUDNESS = 0,
    AML_AI_TYPE_ENHANCEMENT,
    AML_AI_TYPE_VOCAL_ISOLATE,
    AML_AI_TYPE_ALOOP,
    AML_AI_TYPE_AIAQ,
    AML_AI_TYPE_ALL,
} AmlAiAudioTypes;

typedef enum {
    AI_CMD_UNKNOWN = -1,
    // loudness
    LOUDNESS_ENABLE,
    LOUDNESS_GAIN,
    LOUDNESS_MUSIC_VOLUME,
    // enhancement
    ENHANCEMENT_ENABLE,
    ENHANCEMENT_GAIN,
    // vocal_isolate
    VOCAL_ISOLATE_ENABLE,
    VOCAL_ISOLATE_VOLUME_GAIN,
    VOCAL_ISOLATE_GAIN,
    // aloop_record
    ALOOP_RECORD_ENABLE,
    ALOOP_RECORD_DELAY,
    // aiaq
    AIAQ_ENABLE,
    AIAQ_RESULT,
    //
    AI_CMD_MAX,
} AmlAiCmds;

typedef union {
    int32_t value;
    float fvalue;
}AmlAiValues;

typedef struct {
    int32_t channels;
    int32_t samplerate;
    audio_format_t format;
    audio_channel_mask_t channel_mask;
} AmlAiConfig;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Set the global configuration for AI audio processing.
 * @param config  A structure containing channels, sample rate, format, and channel mask.
 * @return 0 on success, negative error code on failure.
 */
extern int32_t aml_ai_set_config(AmlAiConfig config);

/**
 * @brief Open an AI audio processing module.
 * @param config        Desired stream configuration.
 * @param input_channel Input channel index to be used.
 * @param type          AI module type to open.
 * @param tag           User-defined pointer to associate with this instance.
 * @return 0 on success, negative error code on failure.
 */
extern int32_t aml_ai_audio_open_module(AmlAiConfig config, int32_t input_channel, AmlAiAudioTypes type, void *tag);

/**
 * @brief Close an AI audio processing module.
 * @param type AI module type to close.
 * @return 0 on success, negative error code on failure.
 */
extern int32_t aml_ai_audio_close_module(AmlAiAudioTypes type);

/**
 * @brief Query whether an AI audio module is currently open.
 * @param type AI module type to query.
 * @return true if the module is open, false otherwise.
 */
extern bool aml_ai_audio_query_module(AmlAiAudioTypes type);

/**
 * @brief Enable or disable an AI audio processing module.
 * @param type   AI module type.
 * @param enable true to enable, false to disable.
 * @return 0 on success, negative error code on failure.
 */
extern int32_t aml_ai_audio_set_enable(AmlAiAudioTypes type, bool enable);

/**
 * @brief Get the enable state of an AI audio processing module.
 * @param type AI module type.
 * @return true if enabled, false if disabled.
 */
extern bool aml_ai_audio_get_enable(AmlAiAudioTypes type);

/**
 * @brief Set a parameter for an AI audio processing module.
 * @param type  AI module type.
 * @param key   Parameter command to set.
 * @param value Union holding the parameter value (int32_t or float).
 * @return 0 on success, negative error code on failure.
 */
extern int32_t aml_ai_audio_set_param(AmlAiAudioTypes type, AmlAiCmds key, AmlAiValues value);

/**
 * @brief Get a parameter from an AI audio processing module.
 * @param type AI module type.
 * @param key  Parameter command to query.
 * @return Union containing the requested parameter value.
 */
extern AmlAiValues aml_ai_audio_get_param(AmlAiAudioTypes type, AmlAiCmds key);

/**
 * @brief Process audio data through the AI pipeline.
 * @param frames       Number of frames to process.
 * @param channels     Number of channels in the buffer.
 * @param format       Audio sample format.
 * @param channel_mask Channel layout mask.
 * @param data         Pointer to the audio buffer (in-place processing).
 * @return 0 on success, negative error code on failure.
 */
extern int32_t aml_ai_audio_process(int32_t frames, int32_t channels, audio_format_t format,
                                    audio_channel_mask_t channel_mask, uint8_t* data);

#ifdef __cplusplus
}
#endif

#endif