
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

#ifndef _AI_AUDIO_PROCESS_H_
#define _AI_AUDIO_PROCESS_H_

#include <stdint.h>
#include <system/audio_effect.h>
#include "aml_alsa_mixer.h"

struct aml_audio_device;
struct aml_mixer_handle;

enum aiaq_cmd_e {
    AIAQ_CMD_DISABLE = 0,
    AIAQ_CMD_ENABLE = 1,
    AIAQ_CMD_RESET = 2,
    AIAQ_CMD_INSTANT = 3,
    AIAQ_CMD_GRADUAL = 4,
};

void *aml_aiaq_open_module(audio_config_base_t *audio_config, int channel_width, struct aml_mixer_handle* alsa_mixer);

int aml_aiaq_close_module(void *handle);

int aml_aiaq_process(void *handle, audio_buffer_t *inBuf, audio_buffer_t *outBuf, audio_format_t format);

int aml_aiaq_get_process_result(void *handle);

int aml_aiaq_module_command(void *handle, int32_t cmdCode);
#endif
