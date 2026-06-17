/*
 * Copyright (C) 2025 Amlogic Corporation.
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

#ifndef _ALSA_PROXY_MANAGER_H_
#define _ALSA_PROXY_MANAGER_H_

#include "aml_audio_types_def.h"

typedef enum usecase {
    USECASE_INVALID = -1,
    USECASE_PLAYBACK_NONE = 0, /* no output */
    USECASE_PLAYBACK_STEREO_HEADPHONE, /* hp only */
    USECASE_PLAYBACK_STEREO_SPDIF, /* spdif only */
    USECASE_PLAYBACK_STEREO_HEADPHONE_SPDIF,/* both hp and spdif */
    USECASE_PLAYBACK_MULTI_CHANNEL_SPEAKER,
    USECASE_PLAYBACK_OFFLOAD_SPDIF,
    USECASE_PLAYBACK_BTSCO,
    AUDIO_USECASE_MAX
} audio_usecase_t;

struct aml_device_proxy;
struct pcm_config;

/**
 * @brief init device proxy by usecase
 * @param 0 alsa pcm config
 * @param 1 audio usecase for output
 * @return success: proxy handle, fail: NULL
 */
struct aml_device_proxy *alsa_device_proxy_init(struct pcm_config *config, audio_usecase_t usecase);

/**
 * @brief deinit device proxy by usecase
 * @param 0 device proxy to deinit
 * @param 1 audio usecase for output
 * @return success: 0, fail: < 0
 */
int alsa_device_proxy_deinit(struct aml_device_proxy *aml_proxy, audio_usecase_t usecase);

/**
 * @brief init AML ALSA profile by card ID
 * @param 0 AML ALSA card ID
 * @return success: 0, fail: < 0
 */
int alsa_profiles_init(int card);

/**
 * @brief deinit all device proxy
 * @return success: 0, fail: < 0
 */
int alsa_device_proxy_deinit_all(void);

/**
 * @brief print all device proxy
 */
void log_proxy_array(void);

/**
 * @brief write buffer data to device proxy
 * @param 0 buffer pointer to write data
 * @param 1 size in bytes for write data
 * @param 2 audio data info for write data
 * @return success: 0, fail: < 0
 */
int alsa_proxy_write(const void *buffer, size_t bytes, audio_data_info_t *info);

/**
 * @brief close the ALSA proxy device
 * @param 0 audio data info to close
 * @return success: 0, fail: < 0
 */
int alsa_proxy_close(audio_data_info_t *info);

/**
 * @brief close/start the ALSA proxy device to trigger same source
 * @param 0 audio data info to close
 * @return success: 0, fail: < 0
 */
int alsa_proxy_stop(audio_data_info_t *info);

/**
 * @brief set proxy use case
 * @param 0 usecase type
 */
void aml_proxy_set_use_case(audio_usecase_t usecase);

/**
 * @brief get proxy use case
 * @return usecase type
 */
audio_usecase_t aml_proxy_get_use_case(void);

#endif //_ALSA_PROXY_MANAGER_H_