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

#ifndef _AML_AUDIO_COMMAND_WORKER_H_
#define _AML_AUDIO_COMMAND_WORKER_H_

#include <tinyalsa/asoundlib.h>
#include <system/audio.h>
#include <stdbool.h>

#include "aml_audio_types_fwd.h"

#define CMD_TIMER_INFO_NUM (8)

typedef enum aml_cmd_type {
    AML_CMD_TYPE_NONE = 0,
    AML_CMD_TYPE_DELAY_MUTE,
    AML_CMD_TYPE_DELAY_UNMUTE,
    AML_CMD_TYPE_MUTE_DELAY_UNMUTE,
    AML_CMD_TYPE_DELAY_EASEIN,
    // Fade-in/fade-out effect commands
    AML_CMD_TYPE_FADE_OUT_IN,
    AML_CMD_TYPE_FADE_OUT_DONE,
    AML_CMD_TYPE_FADE_IN_DONE,
    AML_CMD_TYPE_EQ_BAND_PARAM,
    AML_CMD_TYPE_MAX,
} aml_cmd_type_t;

typedef struct aml_cmd_delay_unmute{
    unsigned int delayTime;
    audio_devices_t cmdDevice;
    bool isUnmute;
    void *privObject;
} aml_cmd_delay_unmute_t;

// Fade-in/fade-out command data structure
typedef struct aml_cmd_fade_data {
    void *fade_handle;           // Pointer to aml_fade_handle_t
    int duration_ms;             // Duration in milliseconds (for FADE_OUT_IN)
    int silence_duration_ms;     // Silence duration (optional, for FADE_OUT_IN)
    int fade_out_duration_ms;    // Fade-out duration (optional, for FADE_OUT_IN)
    int fade_in_duration_ms;     // Fade-in duration (optional, for FADE_OUT_IN)
    void *callback_user_data;    // User data for callback
} aml_cmd_fade_data_t;

typedef struct aml_cmd_eq_band_param{
    void *eqData;
    unsigned int delayTime;
} aml_cmd_eq_band_param_t;

int aml_get_device_unmute_status(void *pCmdCtrl, int msgDevice);
int aml_audio_command_delay_mute(void *pCmdCtrl, audio_devices_t handleDevice, int delayTime);
int aml_audio_command_delay_unmute(void *pCmdCtrl, audio_devices_t handleDevice, int delayTime);
int aml_audio_command_mute_delay_unmute(void *pCmdCtrl, audio_devices_t handleDevice, int delayTime);
int aml_command_process_mute(void *aDev, int cmdDevice, bool isMute);
int aml_audio_handle_command(void *pCmdCtrl, aml_cmd_type_t cmdType, void *pCmdData);


int aml_audio_command_delay_easein(void *pCmdCtrl, void *pPrivObj, int delayTime);
int aml_audio_command_easeout_and_delay_easein(void *pCmdCtrl, void *pPrivObj, int delayTime);
int aml_command_process_easein(void *pPrivObj);
int aml_audio_command_eq_band_param(void *pCmdCtrl, void *pPeqObj, int delayTime);
int aml_command_process_eq_param(aml_cmd_eq_band_param_t *pCmdData, bool is_eq_enable);
int aml_audio_cmd_worker_thread_destroy(struct aml_audio_device *adev);
int aml_audio_cmd_worker_thread_create(struct aml_audio_device *adev);

#endif //end of _AML_AUDIO_COMMAND_WORKER_H_