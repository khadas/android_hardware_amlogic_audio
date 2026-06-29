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

#include "aml_audio_timer.h"
#include "audio_hw_utils.h"
#include "aml_audio_command_worker.h"
#include "aml_audio_device_manager.h"

// Include fade-in/out effect header
#include "../../vendor_process/include/aml_effect_fade_in_out.h"


typedef struct aml_cmdtimer_info{
    int cmdTimerId;
    int cmdDevice;
    int cmdEqSet;
    bool isUnmute;
    void *pPrivObj;
} aml_cmdtimer_info_t;

typedef struct aml_cmd_info{
    struct listnode listNode;
    aml_cmd_type_t cmdType;
    void *pPrivData;
} aml_cmd_info_t;

typedef struct aml_audio_command_worker {
    pthread_t cmdThreadId;
    pthread_mutex_t cmdMutexLock;
    pthread_cond_t cmdCondition;
    bool cmdThreadExitFlag;
    struct listnode cmdListHead;
    uint32_t threadTimerId;
    aml_cmdtimer_info_t cmdTimerInfo[CMD_TIMER_INFO_NUM];
    int debugFlag;
    void *adev;
    uint64_t handleDelayCmdSysTime;
} aml_audio_command_worker_t;



/*
 *@brief
 *transfer mesg type to string,
 *for more easy to read log.
 */
static const char* cmdType2Str(aml_cmd_type_t type)
{
    ENUM_TYPE_TO_STR_START(" AML_CMD_TYPE_");
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_NONE)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_DELAY_MUTE)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_DELAY_UNMUTE)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_MUTE_DELAY_UNMUTE)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_DELAY_EASEIN)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_FADE_OUT_IN)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_FADE_OUT_DONE)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_FADE_IN_DONE)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_EQ_BAND_PARAM)
    ENUM_TYPE_TO_STR(AML_CMD_TYPE_MAX)
    ENUM_TYPE_TO_STR_END
}

/*****************************************************************************
*   Function Name:  aml_audio_handle_command
*   Description:    receive audio command and put into cmdList.
*   Parameters:     aml_audio_command_worker_t: pAudioCmdWorker variable pointer.
*                   aml_cmd_type: command type.
*                   void *: command data.
*   Return value:   0: Successful, or Failed
******************************************************************************/
int aml_audio_handle_command(void *pCmdCtrl, aml_cmd_type_t cmdType, void *pCmdData)
{
    int ret = -1;
    aml_audio_command_worker_t *pAudioCmdWorker = (aml_audio_command_worker_t *)pCmdCtrl;

    if (0 != pAudioCmdWorker->cmdThreadId) {
        struct aml_cmd_info *pCmdInfo = aml_audio_calloc(1, sizeof(struct aml_cmd_info));
        pthread_mutex_lock(&pAudioCmdWorker->cmdMutexLock);
        if (pCmdInfo) {
            //add command to list.
            pCmdInfo->cmdType = cmdType;
            pCmdInfo->pPrivData = pCmdData;
            list_add_tail(&pAudioCmdWorker->cmdListHead, &pCmdInfo->listNode);
        } else {
            pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);
            goto error_calloc;
        }
        pthread_cond_signal(&pAudioCmdWorker->cmdCondition);
        pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);
        if (pAudioCmdWorker->debugFlag > 1) {
            ALOGI("%s mesg_type:%d %s pCmdData:%p  exit", __func__, cmdType, cmdType2Str(cmdType), pCmdData);
        }
        ret = 0;
    } else {
        ALOGW("%s cmd thread id is 0, add cmd:%d failed and exit directly", __func__, cmdType);
        ret = -1;
    }

error_calloc:
    return ret;
}


static int get_cmd_time_id_from_device(aml_audio_command_worker_t *pAudioCmdWorker, int cmdDevice)
{
    int cmdTimerId = -1;
    aml_cmdtimer_info_t *pCmdTimerInfo = pAudioCmdWorker->cmdTimerInfo;

    for (int i = 0; i < CMD_TIMER_INFO_NUM; i++) {
        if (pCmdTimerInfo[i].cmdDevice == cmdDevice) {
            cmdTimerId = pCmdTimerInfo[i].cmdTimerId;
            break;
        }
    }

    return cmdTimerId;
}

static int get_cmd_device_from_timer_id(aml_audio_command_worker_t *pAudioCmdWorker, int cmdTimerId)
{
    int cmdDevice = -1;
    aml_cmdtimer_info_t *pCmdTimerInfo = pAudioCmdWorker->cmdTimerInfo;

    for (int i = 0; i < CMD_TIMER_INFO_NUM; i++) {
        if (pCmdTimerInfo[i].cmdTimerId == cmdTimerId) {
            cmdDevice = pCmdTimerInfo[i].cmdDevice;
            break;
        }
    }

    return cmdDevice;
}

static aml_cmdtimer_info_t *get_timer_info_from_timer_id(aml_audio_command_worker_t *pAudioCmdWorker, int cmdTimerId)
{
    aml_cmdtimer_info_t *pCmdTimerInfo = pAudioCmdWorker->cmdTimerInfo;
    int i = -1;

    for (i = 0; i < CMD_TIMER_INFO_NUM; i++) {
        if (pCmdTimerInfo[i].cmdTimerId == cmdTimerId) {
            break;
        }
    }

    return (&pCmdTimerInfo[i]);
}

static bool is_contain_cmddevice_in_active_devices(void *pHandle, int cmdDevice)
{
    return aml_audio_device_contains(pHandle, cmdDevice);
}

static void aml_audio_command_ease_timer_callback(union sigval sigv)
{
    struct aml_audio_device *adev = aml_adev_get_handle();
    aml_audio_command_worker_t *pAudioCmdWorker = (aml_audio_command_worker_t *)adev->aml_command_worker;
    unsigned int timerId = sigv.sival_int;
    aml_cmdtimer_info_t *pCmdTimerInfo = get_timer_info_from_timer_id(pAudioCmdWorker, timerId);
    void *pPrivObj = pCmdTimerInfo->pPrivObj;

    pthread_mutex_lock(&pAudioCmdWorker->cmdMutexLock);
    //do ease action
    aml_command_process_easein(pPrivObj);

    if (pAudioCmdWorker->debugFlag > 1)
        AM_LOGI(" sigv.sival_int:%d pPrivObj:%p,   execute cmd, callback time-out period:%d ms", sigv.sival_int, pPrivObj, (int)((aml_audio_get_systime() - pAudioCmdWorker->handleDelayCmdSysTime)/1000LL));
    pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);

    pCmdTimerInfo->pPrivObj = NULL;
    pCmdTimerInfo->cmdTimerId = -1;
    pCmdTimerInfo->cmdDevice = -1;
    pCmdTimerInfo->cmdEqSet = -1;
    aml_audio_timer_delete(timerId);
    return ;
}


/*****************************************************************************
*   Function Name:  aml_audio_command_timer_callback
*   Description:    async func for command process,continue to handle next work.
*   Parameters:     union sigval sigv.
*   Return value:   void
******************************************************************************/
static void aml_audio_command_timer_callback(union sigval sigv)
{
    struct aml_audio_device *adev = aml_adev_get_handle();
    aml_audio_command_worker_t *pAudioCmdWorker = (aml_audio_command_worker_t *)adev->aml_command_worker;
    unsigned int timerId = sigv.sival_int;
    int cmdDevice = get_cmd_device_from_timer_id(pAudioCmdWorker, timerId);
    aml_cmdtimer_info_t *pCmdTimerInfo = get_timer_info_from_timer_id(pAudioCmdWorker, timerId);
    bool is_processing_action = is_contain_cmddevice_in_active_devices(adev->cur_out_devices, cmdDevice);

    pthread_mutex_lock(&pAudioCmdWorker->cmdMutexLock);
    //do unmute action
    if (is_processing_action || (cmdDevice == AUDIO_DEVICE_OUT_SPEAKER)) {
        aml_command_process_mute(pAudioCmdWorker->adev, cmdDevice, false);
    } else if (cmdDevice == AUDIO_DEVICE_OUT_SPDIF) {
        /* add for spdif unmute because spdif not in cur_out_devices */
        aml_command_process_mute(pAudioCmdWorker->adev, cmdDevice, false);
    } else {
        AM_LOGI(" skip unmute process action, cmdDevice:0x%x ", cmdDevice);
    }
    if (pAudioCmdWorker->debugFlag > 1)
        AM_LOGI(" sigv.sival_int:%d cmdDevice:0x%x,   execute cmd, callback time-out period:%d ms", sigv.sival_int, cmdDevice, (int)((aml_audio_get_systime() - pAudioCmdWorker->handleDelayCmdSysTime)/1000LL));
    pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);

    pCmdTimerInfo->cmdEqSet = -1;
    pCmdTimerInfo->cmdDevice = -1;
    pCmdTimerInfo->cmdTimerId = -1;
    aml_audio_timer_delete(timerId);
    return ;
}

static aml_cmdtimer_info_t *
get_timer_info_from_cmd_device(aml_audio_command_worker_t *pAudioCmdWorker, audio_devices_t cmdDevice)
{
enum {
    AML_AUDIO_CMD_TIMER_NONE = 0,
    AML_AUDIO_CMD_TIMER_NOT_CREATE,
    AML_AUDIO_CMD_TIMER_CREATED,
    AML_AUDIO_CMD_TIMER_MAX
};
    int index = 0;
    int cmdTimerState = AML_AUDIO_CMD_TIMER_NONE;
    aml_cmdtimer_info_t *pCmdTimerInfo = pAudioCmdWorker->cmdTimerInfo;

    for (index = 0; index < CMD_TIMER_INFO_NUM; ++index) {
        pCmdTimerInfo[index].cmdDevice;
        if (pCmdTimerInfo[index].cmdDevice == cmdDevice && pCmdTimerInfo[index].cmdTimerId != -1) {
            //timer of cmdDevice has been created.
            cmdTimerState = AML_AUDIO_CMD_TIMER_CREATED;
            break;
        }
    }
    if (cmdTimerState == AML_AUDIO_CMD_TIMER_CREATED) {
        AM_LOGV(" timer found, index:%d", index);
        pCmdTimerInfo = &(pAudioCmdWorker->cmdTimerInfo[index]);
        goto timer_found_exit;
    }


    for (index = 0; index < CMD_TIMER_INFO_NUM; ++index) {
        if (pCmdTimerInfo[index].cmdDevice == -1 || pCmdTimerInfo[index].cmdTimerId == -1) {
            //found the first unused position in cmdTimerInfo table.
            break;
        }
    }

    if (index < CMD_TIMER_INFO_NUM) {
        pCmdTimerInfo = &(pAudioCmdWorker->cmdTimerInfo[index]);
        pCmdTimerInfo->cmdEqSet = 0xFF;//magic No.
        pCmdTimerInfo->cmdDevice = cmdDevice;
        pCmdTimerInfo->cmdTimerId = aml_audio_timer_create(aml_audio_command_timer_callback, NULL);
        AM_LOGI(" timer create done, index:%d  cmdTimerId:%d  cmdDevice:0x%x", index, pCmdTimerInfo->cmdTimerId, pCmdTimerInfo->cmdDevice);
    } else {
        AM_LOGW(" index:%d, not found available position in cmdTimerInfo table", index);
    }

timer_found_exit:
    return pCmdTimerInfo;
}

static int aml_command_process_mute_delay_unmute(aml_audio_command_worker_t *pAudioCmdWorker, struct aml_cmd_info *pCmdInfo)
{
    unsigned int remaining_time = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)pAudioCmdWorker->adev;
    aml_cmd_delay_unmute_t *pCmdData = (aml_cmd_delay_unmute_t *)pCmdInfo->pPrivData;
    R_CHECK_POINTER_LEGAL(-EINVAL, pCmdData, "");

    aml_cmdtimer_info_t *pCmdTimerInfo = get_timer_info_from_cmd_device(pAudioCmdWorker, pCmdData->cmdDevice);

    remaining_time = audio_timer_remaining_time(pCmdTimerInfo->cmdTimerId);
    AM_LOGI(" remaining_time:%u  delay time:%u", remaining_time, (unsigned int)pCmdData->delayTime);
    if (remaining_time > 0) {
        if (remaining_time < pCmdData->delayTime) {
            //last mute delay not finished but remaining time is less than this mute delay,
            //so restart this timer and use this mute delay as cmdTimer time-out period.
            audio_timer_stop(pCmdTimerInfo->cmdTimerId);
            audio_one_shot_timer_start(pCmdTimerInfo->cmdTimerId, (unsigned int)pCmdData->delayTime);
        }
    } else {
        aml_command_process_mute(pAudioCmdWorker->adev, pCmdData->cmdDevice, true);
        audio_one_shot_timer_start(pCmdTimerInfo->cmdTimerId, (unsigned int)pCmdData->delayTime);
        pAudioCmdWorker->handleDelayCmdSysTime = aml_audio_get_systime();
    }

    return 0;
}


static int aml_command_process_delay_unmute(aml_audio_command_worker_t *pAudioCmdWorker, struct aml_cmd_info *pCmdInfo)
{
    unsigned int remaining_time = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)pAudioCmdWorker->adev;
    aml_cmd_delay_unmute_t *pCmdData = (aml_cmd_delay_unmute_t *)pCmdInfo->pPrivData;
    R_CHECK_POINTER_LEGAL(-EINVAL, pCmdData, "");
    aml_cmdtimer_info_t *pCmdTimerInfo = get_timer_info_from_cmd_device(pAudioCmdWorker, pCmdData->cmdDevice);

    remaining_time = audio_timer_remaining_time(pCmdTimerInfo->cmdTimerId);
    if (remaining_time > 0) {
        if (remaining_time < pCmdData->delayTime) {
            //last delay not finished but remaining time is less than this delay,
            //so restart this timer and use this delay as cmdTimer time-out period.
            audio_timer_stop(pCmdTimerInfo->cmdTimerId);
            audio_one_shot_timer_start(pCmdTimerInfo->cmdTimerId, (unsigned int)pCmdData->delayTime);
        }
    } else {
        audio_one_shot_timer_start(pCmdTimerInfo->cmdTimerId, (unsigned int)pCmdData->delayTime);
        pAudioCmdWorker->handleDelayCmdSysTime = aml_audio_get_systime();
    }

    return 0;
}


static int aml_command_process_delay_mute(aml_audio_command_worker_t *pAudioCmdWorker, struct aml_cmd_info *pCmdInfo)
{
    unsigned int remaining_time = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)pAudioCmdWorker->adev;
    aml_cmd_delay_unmute_t *pCmdData = (aml_cmd_delay_unmute_t *)pCmdInfo->pPrivData;
    R_CHECK_POINTER_LEGAL(-EINVAL, pCmdData, "");

    if (pCmdData->delayTime == 0) {
        aml_command_process_mute(pAudioCmdWorker->adev, pCmdData->cmdDevice, true);
    }

    return 0;
}

static aml_cmdtimer_info_t *get_timer_info(aml_audio_command_worker_t *pAudioCmdWorker)
{
    int index = 0;
    aml_cmdtimer_info_t *pCmdTimerInfo = pAudioCmdWorker->cmdTimerInfo;

    for (index = 0; index < CMD_TIMER_INFO_NUM; ++index) {
        if (pCmdTimerInfo[index].cmdTimerId == -1) {
            //found the first unused position in cmdTimerInfo table.
            break;
        }
    }

    if (index >= CMD_TIMER_INFO_NUM) {
        pCmdTimerInfo = NULL;
        AM_LOGW(" index:%d timer had been used completely, return null", index);
        return NULL;
    }

    pCmdTimerInfo = &(pAudioCmdWorker->cmdTimerInfo[index]);
    pCmdTimerInfo->cmdEqSet = 0xFF;//magic No.
    pCmdTimerInfo->cmdDevice = 0xFF;//magic No.
    pCmdTimerInfo->cmdTimerId = aml_audio_timer_create(aml_audio_command_ease_timer_callback, NULL);
    AM_LOGI(" timer create done, index:%d  cmdTimerId:%d", index, pCmdTimerInfo->cmdTimerId);

    return pCmdTimerInfo;
}

/*****************************************************************************
*   Function Name:  aml_audio_command_eq_band_param_timer_callback
*   Description:    async func for command process,continue to handle next work.
*   Parameters:     union sigval sigv.
*   Return value:   void
******************************************************************************/
static void aml_audio_command_eq_band_param_timer_callback(union sigval sigv)
{
    struct aml_audio_device *adev = aml_adev_get_handle();
    aml_audio_command_worker_t *pAudioCmdWorker = (aml_audio_command_worker_t *)adev->aml_command_worker;
    unsigned int timerId = sigv.sival_int;
    aml_cmdtimer_info_t *pCmdTimerInfo = get_timer_info_from_timer_id(pAudioCmdWorker, timerId);
    int cmdDevice = get_cmd_device_from_timer_id(pAudioCmdWorker, timerId);
    void *pPrivObj = pCmdTimerInfo->pPrivObj;

    pthread_mutex_lock(&pAudioCmdWorker->cmdMutexLock);
   /* once timeout, set eq enable */
    aml_command_process_eq_param(pPrivObj, true);
    if (pAudioCmdWorker->debugFlag > 1)
        AM_LOGI(" sigv.sival_int:%d cmdDevice:0x%x,   execute cmd, callback time-out period:%d ms", sigv.sival_int, cmdDevice, (int)((aml_audio_get_systime() - pAudioCmdWorker->handleDelayCmdSysTime)/1000LL));
    pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);

    pCmdTimerInfo->pPrivObj = NULL;
    pCmdTimerInfo->cmdDevice = -1;
    pCmdTimerInfo->cmdEqSet = -1;
    pCmdTimerInfo->cmdTimerId = -1;
    aml_audio_timer_delete(timerId);
    return ;
}

static aml_cmdtimer_info_t *eq_band_param_get_timer_info(aml_audio_command_worker_t *pAudioCmdWorker , int cmdEqSet)
{
    enum {
        AML_AUDIO_CMD_TIMER_NONE = 0,
        AML_AUDIO_CMD_TIMER_NOT_CREATE,
        AML_AUDIO_CMD_TIMER_CREATED,
        AML_AUDIO_CMD_TIMER_MAX
    };

    int index = 0;
    int cmdTimerState = AML_AUDIO_CMD_TIMER_NONE;
    aml_cmdtimer_info_t *pCmdTimerInfo = pAudioCmdWorker->cmdTimerInfo;

    for (index = 0; index < CMD_TIMER_INFO_NUM; ++index) {
        if (pCmdTimerInfo[index].cmdEqSet == cmdEqSet && pCmdTimerInfo[index].cmdTimerId != -1) {
            //timer of cmdDevice has been created.
            cmdTimerState = AML_AUDIO_CMD_TIMER_CREATED;
            break;
        }
    }
    if (cmdTimerState == AML_AUDIO_CMD_TIMER_CREATED) {
        AM_LOGV(" timer found, index:%d", index);
        pCmdTimerInfo = &(pAudioCmdWorker->cmdTimerInfo[index]);
        goto timer_found_exit;
    }

    for (index = 0; index < CMD_TIMER_INFO_NUM; ++index) {
        if (pCmdTimerInfo[index].cmdTimerId == -1 || pCmdTimerInfo[index].cmdEqSet == -1) {
            //found the fist unused position in cmdTimerInfo table.
            break;
        }
    }

    if (index >= CMD_TIMER_INFO_NUM) {
        pCmdTimerInfo = NULL;
        AM_LOGW(" index:%d timer had been used completely, return null", index);
        return NULL;
    }

    pCmdTimerInfo = &(pAudioCmdWorker->cmdTimerInfo[index]);
    pCmdTimerInfo->cmdEqSet = cmdEqSet;
    pCmdTimerInfo->cmdDevice = 0xFF;//magic No.
    pCmdTimerInfo->cmdTimerId = aml_audio_timer_create(aml_audio_command_eq_band_param_timer_callback, NULL);
    AM_LOGI("timer create done, index:%d  cmdTimerId:%d", index, pCmdTimerInfo->cmdTimerId);
timer_found_exit:
    return pCmdTimerInfo;

}

static int aml_command_process_eq_band_param(aml_audio_command_worker_t *pAudioCmdWorker, struct aml_cmd_info *pCmdInfo)
{
    unsigned int remaining_time = 0;
    int ret = 0;

    int card = alsa_device_get_card_index();
    aml_cmd_eq_band_param_t *pCmdData = (aml_cmd_eq_band_param_t *)pCmdInfo->pPrivData;
    R_CHECK_POINTER_LEGAL(-EINVAL, pCmdData, "");
    /* ? always get timer? */
    aml_cmdtimer_info_t *pCmdTimerInfo = eq_band_param_get_timer_info(pAudioCmdWorker, 0x1);
    R_CHECK_POINTER_LEGAL(-EINVAL, pCmdTimerInfo, "");
    /* save  aml_cmd_eq_band_param_t info*/
    pCmdTimerInfo->pPrivObj = pCmdData;
    /* always set eq band param firstly */
    aml_command_process_eq_param(pCmdData, false);

    remaining_time = audio_timer_remaining_time(pCmdTimerInfo->cmdTimerId);
    AM_LOGI("remaining_time:%u  delay time:%u", remaining_time, (unsigned int)pCmdData->delayTime);
    if (remaining_time > 0) {
        if (remaining_time < pCmdData->delayTime) {
            //last mute delay not finished but remaining time is less than this mute delay,
            //so restart this timer and use this mute delay as cmdTimer time-out period.
            //once the next param set
            audio_timer_stop(pCmdTimerInfo->cmdTimerId);
            audio_one_shot_timer_start(pCmdTimerInfo->cmdTimerId, (unsigned int)pCmdData->delayTime);
        }
    } else {
        /* always start a timer for band 0 with first time*/
        ALOGI("%s() set AED EQ parameter need close AED EQ first!", __func__);
        ret = eq_drc_ctl_value_set(card, 0, "AED EQ enable");
        if (ret < 0) {
            ALOGI("%s:close AED EQ enable fail", __func__);
        }
        audio_one_shot_timer_start(pCmdTimerInfo->cmdTimerId, (unsigned int)pCmdData->delayTime);
        pAudioCmdWorker->handleDelayCmdSysTime = aml_audio_get_systime();
    }

    return 0;
}

static int aml_command_process_delay_easein(aml_audio_command_worker_t *pAudioCmdWorker, struct aml_cmd_info *pCmdInfo)
{
    unsigned int remaining_time = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)pAudioCmdWorker->adev;
    aml_cmd_delay_unmute_t *pCmdData = (aml_cmd_delay_unmute_t *)pCmdInfo->pPrivData;
    R_CHECK_POINTER_LEGAL(-EINVAL, pCmdData, "");
    aml_cmdtimer_info_t *pCmdTimerInfo = get_timer_info(pAudioCmdWorker);
    R_CHECK_POINTER_LEGAL(-EINVAL, pCmdTimerInfo, "");
    pCmdTimerInfo->pPrivObj = pCmdData->privObject;

    AM_LOGI("  delay time:%u", (unsigned int)pCmdData->delayTime);
    audio_one_shot_timer_start(pCmdTimerInfo->cmdTimerId, (unsigned int)pCmdData->delayTime);
    pAudioCmdWorker->handleDelayCmdSysTime = aml_audio_get_systime();

    return 0;
}


/*****************************************************************************
*   Function Name:  aml_audio_command_process
*   Description:    handle command.
*   Parameters:     aml_audio_command_worker_t: pAudioCmdWorker variable pointer.
*   Return value:   0
******************************************************************************/
static int aml_audio_command_process(aml_audio_command_worker_t *pAudioCmdWorker)
{
    struct aml_cmd_info *pCmdInfo = NULL;
    struct listnode *item = NULL;
    struct aml_audio_device *adev = (struct aml_audio_device *)pAudioCmdWorker->adev;
    pAudioCmdWorker->debugFlag = adev->debug_flag;

    if (!list_empty(&pAudioCmdWorker->cmdListHead)) {
        item = list_head(&pAudioCmdWorker->cmdListHead);
        pCmdInfo = (aml_cmd_info_t *)item;
        if (pAudioCmdWorker->debugFlag > 1) {
            AM_LOGI(" cmdType:%d %s  privData:%p", pCmdInfo->cmdType, cmdType2Str(pCmdInfo->cmdType), pCmdInfo->pPrivData);
        }
        switch (pCmdInfo->cmdType) {
        case AML_CMD_TYPE_DELAY_MUTE:
            aml_command_process_delay_mute(pAudioCmdWorker, pCmdInfo);
            break;
        case AML_CMD_TYPE_DELAY_UNMUTE:
            aml_command_process_delay_unmute(pAudioCmdWorker, pCmdInfo);
            break;
        case AML_CMD_TYPE_MUTE_DELAY_UNMUTE:
            aml_command_process_mute_delay_unmute(pAudioCmdWorker, pCmdInfo);
            break;
        case AML_CMD_TYPE_DELAY_EASEIN:
            aml_command_process_delay_easein(pAudioCmdWorker, pCmdInfo);
            break;
        case AML_CMD_TYPE_FADE_OUT_IN: {
            aml_cmd_fade_data_t *pCmdData = (aml_cmd_fade_data_t *)pCmdInfo->pPrivData;
            if (pCmdData) {
                aml_fade_handle_t *fade_handle = (aml_fade_handle_t *)pCmdData->fade_handle;
                if (fade_handle) {
                    if (pCmdData->silence_duration_ms > 0 && pCmdData->fade_out_duration_ms > 0 && pCmdData->fade_in_duration_ms > 0) {
                        aml_audio_fade_in_out_trigger_ex(fade_handle,
                                                         pCmdData->silence_duration_ms,
                                                         pCmdData->fade_out_duration_ms,
                                                         pCmdData->fade_in_duration_ms);
                    } else {
                        aml_audio_fade_in_out_trigger(fade_handle, pCmdData->duration_ms);
                    }
                }
            }
            break;
        }
        case AML_CMD_TYPE_FADE_OUT_DONE: {
            aml_cmd_fade_data_t *pCmdData = (aml_cmd_fade_data_t *)pCmdInfo->pPrivData;
            if (pCmdData) {
                aml_fade_handle_t *fade_handle = (aml_fade_handle_t *)pCmdData->fade_handle;
                if (fade_handle) {
                    aml_audio_fade_handle_out_done(fade_handle);
                }
            }
            break;
        }
        case AML_CMD_TYPE_FADE_IN_DONE: {
            aml_cmd_fade_data_t *pCmdData = (aml_cmd_fade_data_t *)pCmdInfo->pPrivData;
            if (pCmdData) {
                aml_fade_handle_t *fade_handle = (aml_fade_handle_t *)pCmdData->fade_handle;
                if (fade_handle) {
                    aml_audio_fade_handle_in_done(fade_handle);
                }
            }
            break;
        }
        case AML_CMD_TYPE_EQ_BAND_PARAM:
            aml_command_process_eq_band_param(pAudioCmdWorker, pCmdInfo);
            break;
        default:
            break;
        };

        list_remove(&pCmdInfo->listNode);
        pCmdInfo->listNode.prev = NULL;
        pCmdInfo->listNode.next = NULL;
        if (pCmdInfo->pPrivData) {
            aml_audio_free(pCmdInfo->pPrivData);
            pCmdInfo->pPrivData = NULL;
        }
        aml_audio_free(pCmdInfo);
    }

    return 0;
}

/*****************************************************************************
*   Function Name:  aml_audio_command_threadloop
*   Description:    loop handle command until cmdThreadExitFlag.
*   Parameters:     void *data: private pointer for callback func.
*   Return value:   ((void *)0)
******************************************************************************/
static void *aml_audio_command_threadloop(void *data)
{
    aml_audio_command_worker_t *pAudioCmdWorker = (aml_audio_command_worker_t *)data;
    unsigned long cmdThreadId  = (unsigned long)pAudioCmdWorker->cmdThreadId;
    struct timespec cmdTs;
    int retValue = -1;

    prctl(PR_SET_NAME, (unsigned long)"cmdThread");
    aml_set_thread_sched_priority("cmdThread", pthread_self(), AUDIO_FIFO_THREAD_DEFAULT_PRIORITY - 3);

    while (!pAudioCmdWorker->cmdThreadExitFlag) {
        pthread_mutex_lock(&pAudioCmdWorker->cmdMutexLock);
        if (list_empty(&pAudioCmdWorker->cmdListHead)) {
            ts_wait_time(&cmdTs, 5000*1000);//5s timeout
            retValue = pthread_cond_timedwait(&pAudioCmdWorker->cmdCondition, &pAudioCmdWorker->cmdMutexLock, &cmdTs);
        } else {
            //list not empty, so continue to process command.
            retValue = 0;
        }
        if (retValue == 0 || retValue == ETIMEDOUT) {
            //receive condition signal, or wait timeout.
            aml_audio_command_process(pAudioCmdWorker);
        } else {
            //some error
            AM_LOGE(" error happened, errno:%s", strerror(errno));
            pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);
            goto exit_loop;
        }

        pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);
        if (pAudioCmdWorker->debugFlag > 1) {
            ALOGI("%s  retValue:%d  cmdThreadId:0x%lx  pthread_self:0x%lx", __func__, retValue, cmdThreadId, pthread_self());
        }
    }

exit_loop:
    AM_LOGI("  retValue:%d, exit this loop", retValue);
    return ((void *)0);
}

/*****************************************************************************
*   Function Name:  aml_audio_cmd_worker_thread_destroy
*   Description:    destroy audio command worker thread.
*   Parameters:     struct aml_audio_device: adev variable pointer
*   Return value:   0: Successful, or Failed
******************************************************************************/
int aml_audio_cmd_worker_thread_destroy(struct aml_audio_device *adev)
{
    int retValue = 0;
    aml_audio_command_worker_t *pAudioCmdWorker = (aml_audio_command_worker_t *)adev->aml_command_worker;

    if (pAudioCmdWorker && pAudioCmdWorker->cmdThreadId != 0) {
        pthread_mutex_lock(&pAudioCmdWorker->cmdMutexLock);
        if (!list_empty(&pAudioCmdWorker->cmdListHead)) {
            aml_cmd_info_t *pCmdInfo = NULL;
            struct listnode *item = NULL;
            struct listnode *temp = NULL;

            list_for_each_safe(item, temp, &pAudioCmdWorker->cmdListHead){
                item = list_head(&pAudioCmdWorker->cmdListHead);
                pCmdInfo = (aml_cmd_info_t *)item;
                list_remove(&pCmdInfo->listNode);
                pCmdInfo->listNode.prev = NULL;
                pCmdInfo->listNode.next = NULL;
                if (pCmdInfo->pPrivData) {
                    aml_audio_free(pCmdInfo->pPrivData);
                    pCmdInfo->pPrivData = NULL;
                }
                aml_audio_free(pCmdInfo);
            }
        } else {
            AM_LOGI(" cmd list is_empty:%d", list_empty(&pAudioCmdWorker->cmdListHead));
        }

        pAudioCmdWorker->cmdThreadExitFlag = true;
        pthread_cond_signal(&pAudioCmdWorker->cmdCondition);
        pthread_mutex_unlock(&pAudioCmdWorker->cmdMutexLock);
        pthread_join(pAudioCmdWorker->cmdThreadId, NULL);
        pAudioCmdWorker->cmdThreadId = 0;
        pAudioCmdWorker->adev = NULL;
        pAudioCmdWorker->cmdListHead.prev = NULL;
        pAudioCmdWorker->cmdListHead.next = NULL;

        /*destroy cond & mutex*/
        pthread_cond_destroy(&pAudioCmdWorker->cmdCondition);
        pthread_mutex_destroy(&pAudioCmdWorker->cmdMutexLock);

        aml_audio_timer_delete(pAudioCmdWorker->threadTimerId);
        aml_audio_free(pAudioCmdWorker);
        AM_LOGI(" finished");
    } else {
        AM_LOGI(" do nothing, as cmdThreadId:%lu", pAudioCmdWorker?(unsigned long)pAudioCmdWorker->cmdThreadId:0);
    }
    return retValue;
}

/*****************************************************************************
*   Function Name:  aml_audio_cmd_worker_thread_create
*   Description:    create audio command worker thread.
*   Parameters:     struct aml_audio_device: adev variable pointer
*   Return value:   0: Successful, or Failed
******************************************************************************/
int aml_audio_cmd_worker_thread_create(struct aml_audio_device *adev)
{
    int retValue = 0;
    aml_audio_command_worker_t *pAudioCmdWorker = NULL;

    pAudioCmdWorker = (aml_audio_command_worker_t *)aml_audio_calloc(1, sizeof(aml_audio_command_worker_t));
    if (pAudioCmdWorker == NULL) {
        AM_LOGE("malloc aml_parser failed, errno:%d %s\n", errno, strerror(errno));
        retValue = errno;
        goto calloc_cmdDescp_error_exit;
    }


    list_init(&pAudioCmdWorker->cmdListHead);
    pAudioCmdWorker->cmdThreadExitFlag = false;
    pAudioCmdWorker->threadTimerId = aml_audio_timer_create(aml_audio_command_timer_callback, NULL);
    if (pAudioCmdWorker->threadTimerId < 0) {
        AM_LOGE("  threadTimerId:%d fail, errno:%s", pAudioCmdWorker->threadTimerId, strerror(errno));
        goto timer_error_exit;
    }

    aml_cmdtimer_info_t *pCmdTimerInfo = pAudioCmdWorker->cmdTimerInfo;
    //init cmd timer info
    for (int i = 0; i < CMD_TIMER_INFO_NUM; ++i) {
        pCmdTimerInfo[i].cmdTimerId = -1;
        pCmdTimerInfo[i].cmdDevice = -1;
        pCmdTimerInfo[i].cmdEqSet = -1;
        pCmdTimerInfo[i].pPrivObj = NULL;
    }

    retValue = pthread_mutex_init (&pAudioCmdWorker->cmdMutexLock, NULL);
    if (retValue != 0) {
        AM_LOGE("  pthread_mutex_init fail, errno:%s", strerror(errno));
        goto mutx_error_exit;
    }

    retValue = pthread_cond_init(&pAudioCmdWorker->cmdCondition, NULL);
    if (retValue != 0) {
        AM_LOGE("  pthread_cond_init fail, errno:%s", strerror(errno));
        goto cond_error_exit;
    }

    retValue = pthread_create(&(pAudioCmdWorker->cmdThreadId), NULL, &aml_audio_command_threadloop, (void *)pAudioCmdWorker);
    if (retValue != 0) {
        AM_LOGE("  pthread_create fail, errno:%s", strerror(errno));
        goto create_error_exit;
    } else {
        AM_LOGI("  cmdThreadId:%lu", (unsigned long)pAudioCmdWorker->cmdThreadId);
    }
    pAudioCmdWorker->adev = (void *)adev;
    pAudioCmdWorker->debugFlag = adev->debug_flag;

    adev->aml_command_worker = (void *)pAudioCmdWorker;
    return retValue;

create_error_exit:
    pAudioCmdWorker->cmdThreadId = 0;
    pthread_cond_destroy(&pAudioCmdWorker->cmdCondition);
cond_error_exit:
    pthread_mutex_destroy(&pAudioCmdWorker->cmdMutexLock);
mutx_error_exit:
    aml_audio_timer_delete(pAudioCmdWorker->threadTimerId);
timer_error_exit:
    pAudioCmdWorker->cmdListHead.prev = NULL;
    pAudioCmdWorker->cmdListHead.next = NULL;
    pAudioCmdWorker->cmdThreadExitFlag = true;
    aml_audio_free(pAudioCmdWorker);
calloc_cmdDescp_error_exit:
    return retValue;
}

