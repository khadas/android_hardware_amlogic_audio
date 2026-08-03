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

#define LOG_TAG "audio_hw_hal_cmd_worker"
//#define LOG_NDEBUG 0
#define __USE_GNU

#include <cutils/log.h>
#include <aml_android_utils.h>
#include <sys/prctl.h>
#include <cutils/properties.h>
#include <inttypes.h>

#include "audio_hw_resource_mgr.h"
#include "audio_hw_utils.h"
#include "aml_audio_command_worker.h"
#include "aml_audio_stream.h"
#include "aml_stream_manager.h"
#include "audio_eq_drc_compensation.h"

static int get_audio_command_delay(void)
{
    char buf[PROPERTY_VALUE_MAX];
    int ret = -1;
    int delayTime = 1;
    char *propName = "vendor.media.audio.hal.delaytime";

    if (propName) {
        ret = property_get(propName, buf, NULL);
        if (ret > 0) {
            delayTime = atoi(buf);
        }
    }
    AM_LOGV("  delay time ms:%d", delayTime);
    return delayTime;
}

int aml_audio_command_delay_mute(void *pCmdCtrl, audio_devices_t handleDevice, int delayTime)
{
    struct aml_cmd_delay_unmute *pCmdData = aml_audio_calloc(1, sizeof(struct aml_cmd_delay_unmute));
    pCmdData->delayTime = delayTime;//currently delay time is 0
    pCmdData->cmdDevice = handleDevice;
    pCmdData->isUnmute = false;
    return aml_audio_handle_command(pCmdCtrl, AML_CMD_TYPE_DELAY_MUTE, (void *)pCmdData);
}

int aml_audio_command_delay_unmute(void *pCmdCtrl, audio_devices_t handleDevice, int delayTime)
{
    struct aml_cmd_delay_unmute *pCmdData = aml_audio_calloc(1, sizeof(struct aml_cmd_delay_unmute));
    pCmdData->delayTime = delayTime;
    pCmdData->cmdDevice = handleDevice;
    pCmdData->isUnmute = true;
    if (delayTime < get_audio_command_delay())
        pCmdData->delayTime = get_audio_command_delay();
    return aml_audio_handle_command(pCmdCtrl, AML_CMD_TYPE_DELAY_UNMUTE, (void *)pCmdData);
}

int aml_audio_command_mute_delay_unmute(void *pCmdCtrl, audio_devices_t handleDevice, int delayTime)
{
    struct aml_cmd_delay_unmute *pCmdData = aml_audio_calloc(1, sizeof(struct aml_cmd_delay_unmute));
    pCmdData->delayTime = delayTime;
    pCmdData->cmdDevice = handleDevice;
    return aml_audio_handle_command(pCmdCtrl, AML_CMD_TYPE_MUTE_DELAY_UNMUTE, (void *)pCmdData);
}

int aml_command_process_mute(void *aDev, int cmdDevice, bool isMute)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)aDev;

    if (cmdDevice == AUDIO_DEVICE_OUT_SPEAKER) {
        //set_output_aed_mute(adev, cmdDevice, isMute, true/*fade*/);
        set_tdmout_mute(adev, isMute);
    } else {
        set_output_device_mute(adev, cmdDevice, isMute, true/*fade*/);
    }
    return 0;
}

int aml_audio_command_delay_easein(void *pCmdCtrl, void *pPrivObj, int delayTime)
{
    struct aml_cmd_delay_unmute *pCmdData = aml_audio_calloc(1, sizeof(struct aml_cmd_delay_unmute));
    pCmdData->delayTime = delayTime;
    pCmdData->privObject = pPrivObj;
    return aml_audio_handle_command(pCmdCtrl, AML_CMD_TYPE_DELAY_EASEIN, (void *)pCmdData);
}

int aml_audio_command_easeout_and_delay_easein(void *pCmdCtrl, void *pPrivObj, int delayTime)
{
    int retValue = -1;
    struct aml_audio_device *adev = aml_adev_get_handle();

    pthread_mutex_lock(&adev->cmd_ease_lock);
    aml_audio_set_ease((struct aml_stream_out *)pPrivObj, EaseOut, false/*is_async*/);
    retValue = aml_audio_command_delay_easein(pCmdCtrl, pPrivObj, delayTime);
    pthread_mutex_unlock(&adev->cmd_ease_lock);

    return retValue;
}

int aml_command_process_easein(void *pPrivObj)
{
    struct aml_audio_device *adev = aml_adev_get_handle();

    pthread_mutex_lock(&adev->cmd_ease_lock);
    if (!aml_out_is_active_stream((struct aml_stream_out *)pPrivObj)) {
        AM_LOGI(" stream(%p) is not active, so exit directly.", pPrivObj);
        goto exit;
    }
    aml_audio_set_ease((struct aml_stream_out *)pPrivObj, EaseIn, false/*is_async*/);

exit:
    pthread_mutex_unlock(&adev->cmd_ease_lock);
    return 0;
}

int aml_audio_command_eq_band_param(void *pCmdCtrl, void *pPeqObj, int delayTime)
{
    struct aml_cmd_eq_band_param *pCmdData = aml_audio_calloc(1, sizeof(struct aml_cmd_eq_band_param));
    pCmdData->delayTime = delayTime;
    pCmdData->eqData = pPeqObj;
    return aml_audio_handle_command(pCmdCtrl, AML_CMD_TYPE_EQ_BAND_PARAM, (void *)pCmdData);
}

int aml_command_process_eq_param(aml_cmd_eq_band_param_t *pCmdData, bool is_eq_enable)
{
    eq_drc_set_eq_param((void *)pCmdData->eqData, is_eq_enable);
    if (is_eq_enable && pCmdData)
        aml_audio_free(pCmdData);
    return 0;
}
