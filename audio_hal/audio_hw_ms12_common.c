/*
 * Copyright (C) 2021 Amlogic Corporation.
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

#define LOG_TAG "audio_hw_hal_ms12common"
//#define LOG_NDEBUG 0
#define __USE_GNU

#include <cutils/log.h>
#include <dolby_ms12.h>
#include <dolby_ms12_config_params.h>
#include <dolby_ms12_status.h>
#include <aml_android_utils.h>
#include <sys/prctl.h>
#include <cutils/properties.h>
#include <inttypes.h>

#include "audio_hw_ms12.h"
#include "audio_hw_ms12_common.h"
#include "alsa_config_parameters.h"
#include "aml_ac3_parser.h"
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>
#include "audio_hw.h"
#include "alsa_manager.h"
#include "aml_audio_stream.h"
#include "dolby_lib_api.h"
#include "aml_audio_timer.h"
#include "audio_virtual_buf.h"
#include "ac3_parser_utils.h"
#include "audio_hw_utils.h"
#include "alsa_device_parser.h"
#include "spdif_encoder_api.h"
#include "aml_audio_spdifout.h"
#include "aml_audio_ac3parser.h"
#include "aml_audio_spdifdec.h"
#include "aml_audio_ms12_bypass.h"
#include "aml_malloc_debug.h"
#include "audio_hwsync_wrap.h"
#include "dtv_private_object.h"
#include "audio_hw_resource_mgr.h"
#include "aml_mmap_audio.h"
#include "aml_stream_manager.h"
#include "aml_audio_device_manager.h"
#include "audio_hw_ms12_expand_app.h"
#include <audio_hw_ms12_expand.h>

/*
 *@brief
 *Convert from ms12 pointer to aml_audio_device pointer.
 */
#define ms12_to_adev(ms12_ptr)  (struct aml_audio_device *) (((char*) (ms12_ptr)) - offsetof(struct aml_audio_device, ms12))


#define DOLBY_DRC_LINE_MODE 0
#define DOLBY_DRC_RF_MODE   1

/* Delay samples in different nodes,
 * get these value from dolby spec.
 */
#define SYSTEM_APPLICATION_AUDIO_MIXER_DELAY    (32)
#define PCM_RENDER_DELAY                        (256)
#define DAP_EXCLUDING_VIRTUAL_BASS              (512)
#define DAP_INCLUDING_VIRTUAL_BASS              (1536)


/*
 *@brief
 *transfer mesg type to string,
 *for more easy to read log.
 */
const char *mesg_type_2_string[MS12_MESG_TYPE_MAX] = {
    "MS12_MESG_TYPE_NONE",
    "MS12_MESG_TYPE_FLUSH",
    "MS12_MESG_TYPE_PAUSE",
    "MS12_MESG_TYPE_RESUME",
    "MS12_MESG_TYPE_SET_MAIN_DUMMY",
    "MS12_MESG_TYPE_UPDATE_RUNTIME_PARAMS",
    "MS12_MESG_TYPE_RESET_MS12_ENCODER",
    "MS12_MESG_TYPE_EXIT_THREAD",
    "MS12_MESG_TYPE_SCHEDULER_STATE",
};

/*
 *@brief
 *convert scheduler state to string,
 *for more easy to check out log.
 */
const char *scheduler_state_2_string[MS12_SCHEDULER_MAX] = {
    "SCHEDULER_RUNNING",
    "SCHEDULER_STANDBY",
};

#ifdef AUDIO_HAL_DISABLE_MS12
void dolby_ms12_set_pause_flag(bool flag __unused) {
    return;
}

int aml_ms12_update_runtime_params(struct dolby_ms12_desc *ms12_desc __unused, char *cmd __unused) {
    return 0;
}

unsigned long long dolby_ms12_get_consumed_sys_audio(void) {
    return 0;
}
int dolby_ms12_enable_atmos_drop(int atmos_drop __unused) {
    return 0;
}
int dolby_ms12_get_channel_config(audio_channel_mask_t channel_mask __unused) {
    return 0;
}

int dolby_ms12_get_lfe_config(audio_channel_mask_t channel_mask __unused) {
    return 0;
}

int dolby_ms12_set_scheduler_state(int sch_state __unused) {
    return 0;
}

#endif

/*****************************************************************************
*   Function Name:  ms12_msg_list_is_empty
*   Description:    check whether the msg list is empty
*   Parameters:     struct dolby_ms12_desc: ms12 variable pointer
*   Return value:   0: not empty, 1 empty
******************************************************************************/
bool ms12_msg_list_is_empty(struct dolby_ms12_desc *ms12)
{
    bool is_empty = true;
    if (0 != ms12->ms12_mesg_threadID) {
        pthread_mutex_lock(&ms12->mutex);
        if (!list_empty(&ms12->mesg_list)) {
            is_empty = false;
        }
        pthread_mutex_unlock(&ms12->mutex);
    }
    return is_empty;
}

/*****************************************************************************
*   Function Name:  audiohal_send_msg_2_ms12
*   Description:    receive message from audio hardware.
*   Parameters:     struct dolby_ms12_desc: ms12 variable pointer
*                   ms12_mesg_type_t: message type
*   Return value:   0: success, or else fail
******************************************************************************/
int audiohal_send_msg_2_ms12(struct dolby_ms12_desc *ms12, ms12_mesg_type_t mesg_type)
{
    int ret = -1;
    if (0 != ms12->ms12_mesg_threadID) {
        struct ms12_mesg_desc *mesg_p = aml_audio_calloc(1, sizeof(struct ms12_mesg_desc));

        if (NULL == mesg_p) {
            ALOGE("%s calloc fail, errno:%s", __func__, strerror(errno));
            return -ENOMEM;
        }

        ALOGI("%s mesg_type:%s entry", __func__, mesg_type_2_string[mesg_type]);
        pthread_mutex_lock(&ms12->mutex);
        mesg_p->mesg_type = mesg_type;
        ALOGV("%s add mesg item", __func__);
        list_add_tail(&ms12->mesg_list, &mesg_p->list);
        pthread_mutex_unlock(&ms12->mutex);
        pthread_cond_signal(&ms12->cond);
        ALOGI("%s mesg_type:%s exit", __func__, mesg_type_2_string[mesg_type]);
        ret = 0;
    } else {
        ALOGE("%s ms12_mesg_threadID is 0, exit directly as ms12_message_thread had some issues!", __func__);
        ret = -1;
    }
    return ret;
}

/*****************************************************************************
*   Function Name:  ms12_message_threadloop
*   Description:    ms12 receive message thread,
*                   it always loop until receive exit message.
*   Parameters:     void *data
*   Return value:   NULL pointer
******************************************************************************/
static void *ms12_message_threadloop(void *data)
{
    struct dolby_ms12_desc *ms12 = (struct dolby_ms12_desc *)data;
    struct aml_audio_device *adev = NULL;

    ALOGI("%s entry.", __func__);
    if (ms12 == NULL) {
        ALOGE("%s ms12 pointer invalid!", __func__);
        goto Error;
    }

    adev = ms12_to_adev(ms12);
    prctl(PR_SET_NAME, (unsigned long)"MS12_CommThread");
    aml_set_thread_sched_priority("MS12_CommThread", pthread_self(), AUDIO_FIFO_THREAD_DEFAULT_PRIORITY - 1);

    do {
        struct ms12_mesg_desc *mesg_p = NULL;
        struct listnode *item = NULL;

        pthread_mutex_lock(&ms12->mutex);
        if (list_empty(&ms12->mesg_list)) {
            ALOGD("%s  mesg_list is empty, loop waiting......", __func__);
            pthread_cond_wait(&ms12->cond, &ms12->mutex);
        }

Repop_Mesg:
        if (list_empty(&ms12->mesg_list)) {
            ALOGD("%s list is empty", __func__);
            pthread_mutex_unlock(&ms12->mutex);
            continue;
        }
        item = list_head(&ms12->mesg_list);
        mesg_p = (struct ms12_mesg_desc *)item;
        if (mesg_p->mesg_type > MS12_MESG_TYPE_MAX) {
            ALOGE("%s wrong message type =%d", __func__, mesg_p->mesg_type);
            mesg_p->mesg_type = MS12_MESG_TYPE_NONE;
        }
        if (mesg_p->mesg_type < MS12_MESG_TYPE_MAX) {
            ALOGD("%s(), msg type: %s", __func__, mesg_type_2_string[mesg_p->mesg_type]);
        }
        pthread_mutex_unlock(&ms12->mutex);

        if (ms12->CommThread_ExitFlag) {
            goto Error;
        }
        /*coverity[missing_lock]*/
        switch (mesg_p->mesg_type) {
            case MS12_MESG_TYPE_FLUSH:
                break;
            case MS12_MESG_TYPE_PAUSE:
                break;
            case MS12_MESG_TYPE_RESUME:
                break;
            case MS12_MESG_TYPE_SET_MAIN_DUMMY:
                break;
            case MS12_MESG_TYPE_UPDATE_RUNTIME_PARAMS:
                break;
            case MS12_MESG_TYPE_RESET_MS12_ENCODER:
                dolby_ms12_encoder_reconfig(ms12);
                break;
            case MS12_MESG_TYPE_EXIT_THREAD:
                ALOGD("%s mesg exit thread.", __func__);
                break;
            case MS12_MESG_TYPE_SCHEDULER_STATE:
                //aml_set_ms12_scheduler_state(&ms12->ms12_main_stream_out->stream);
                //ALOGD("%s scheduler state.", __func__);
                break;
            default:
                ALOGD("%s  msg type not support.", __func__);
        }

        pthread_mutex_lock(&ms12->mutex);
        list_remove(&mesg_p->list);
        aml_audio_free(mesg_p);
        if (!list_empty(&ms12->mesg_list)) {
            ALOGD("%s  list no empty and Repop_Mesg again.", __func__);
            goto Repop_Mesg;
        }
        pthread_mutex_unlock(&ms12->mutex);

    } while(true != ms12->CommThread_ExitFlag);

Error:
    ALOGI("%s  exit.", __func__);
    return ((void *)0);
}

/*****************************************************************************
*   Function Name:  ms12_mesg_thread_create
*   Description:    ms12 message thread create, so need to do create work.
*   Parameters:     struct dolby_ms12_desc: ms12 variable pointer
*   Return value:   0: success, or fail
******************************************************************************/
int ms12_mesg_thread_create(struct dolby_ms12_desc *ms12)
{
    int ret = 0;

    list_init(&ms12->mesg_list);
    ms12->CommThread_ExitFlag = false;
    if ((ret = pthread_mutex_init (&ms12->mutex, NULL)) != 0) {
        ALOGE("%s  pthread_mutex_init fail, errno:%s", __func__, strerror(errno));
    } else if((ret = pthread_cond_init(&ms12->cond, NULL)) != 0) {
        ALOGE("%s  pthread_cond_init fail, errno:%s", __func__, strerror(errno));
    } else if((ret = pthread_create(&(ms12->ms12_mesg_threadID), NULL, &ms12_message_threadloop, (void *)ms12)) != 0) {
        ALOGE("%s  pthread_create fail, errno:%s", __func__, strerror(errno));
    } else {
        ALOGD("%s ms12 thread init & create successful, ms12_mesg_threadID:%#lx ret:%d", __func__, ms12->ms12_mesg_threadID, ret);
    }

    return ret;
}

/*****************************************************************************
*   Function Name:  ms12_mesg_thread_destroy
*   Description:    ms12 message thread exit, so need to do release work.
*   Parameters:     struct dolby_ms12_desc: ms12 variable pointer
*   Return value:   0: success
******************************************************************************/
int ms12_mesg_thread_destroy(struct dolby_ms12_desc *ms12)
{
    int ret = 0;

    ALOGD("%s entry, ms12_mesg_threadID:%#lx", __func__, ms12->ms12_mesg_threadID);
    if (ms12->ms12_mesg_threadID != 0) {
        if (!list_empty(&ms12->mesg_list)) {
            struct ms12_mesg_desc *mesg_p = NULL;
            struct listnode *item = NULL;
            struct listnode *temp = NULL;

            list_for_each_safe(item, temp, &ms12->mesg_list){
                item = list_head(&ms12->mesg_list);
                mesg_p = (struct ms12_mesg_desc *)item;
                list_remove(&mesg_p->list);
                aml_audio_free(mesg_p);
            }
        }

        ms12->CommThread_ExitFlag = true;
        ret = audiohal_send_msg_2_ms12(ms12, MS12_MESG_TYPE_EXIT_THREAD);

        pthread_join(ms12->ms12_mesg_threadID, NULL);
        ms12->ms12_mesg_threadID = 0;

        /* destroy cond & mutex*/
        pthread_cond_destroy(&ms12->cond);
        pthread_mutex_destroy(&ms12->mutex);
        ALOGD("%s() ms12_mesg_threadID reset to %ld\n", __FUNCTION__, ms12->ms12_mesg_threadID);
    }

    return ret;
}

/*****************************************************************************
*   Function Name:  aml_send_ms12_scheduler_state_2_ms12
*   Description:    send scheduler state to ms12 after timer expiration.
*   Parameters:     void
*   Return value:   0: success, -1: error
******************************************************************************/
int aml_send_ms12_scheduler_state_2_ms12(void)
{
    struct aml_audio_device *adev = aml_adev_get_handle();
    struct dolby_ms12_desc *ms12 = &(adev->ms12);
    int sch_state = MS12_SCHEDULER_NONE;
    pthread_mutex_lock(&ms12->lock);
    sch_state = ms12->ms12_scheduler_state;
    if (sch_state <= MS12_SCHEDULER_NONE ||  sch_state >= MS12_SCHEDULER_MAX) {
           ALOGE("%s  sch_state:%d is an invalid scheduler state.", __func__, sch_state);
           pthread_mutex_unlock(&ms12->lock);
           return -1;
    } else {
#ifdef SUPPORT_KARAOKE
        if (MS12_SCHEDULER_STANDBY == sch_state) {
            /*Do not standby when usb/linein mic karaoke working*/
            if (karaoke_get_on(&adev->usb_audio.karaoke)
                || karaoke_get_on(&adev->linein_karaoke)) {
                pthread_mutex_unlock(&ms12->lock);
                return 0;
            }
        }
#endif
        set_dolby_ms12_continuous_state(ms12, ms12->ms12_scheduler_state);
        ALOGD("%s adev:%p, sch_state:%d(%s) ", __func__, adev, sch_state, scheduler_state_2_string[sch_state]);
    }
    pthread_mutex_unlock(&ms12->lock);

    return 0;
}

void ms12_timer_callback_handler(union sigval sigv)
{
    ALOGD("func:%s sigv:%d ~~~~~~~~~~", __func__, sigv.sival_int);
    aml_send_ms12_scheduler_state_2_ms12();
    return ;
}

/*****************************************************************************
*   Function Name:  aml_set_ms12_scheduler_state
*   Description:    send scheduler state to ms12 or start a timer to delay.
*   Parameters:     struct dolby_ms12_desc:ms12 pointer
*   Return value:   0: success, -1: error
******************************************************************************/
int aml_set_ms12_scheduler_state(struct dolby_ms12_desc *ms12)
{
    struct aml_audio_device *adev = aml_adev_get_handle();
    int sch_state = ms12->ms12_scheduler_state;
    bool is_hdmi_connecting = is_HDMI_connected(adev);
    bool is_netflix = adev->is_netflix;
    unsigned int remaining_time = 0;
    bool is_karaoke_on = false; /* do not standby when karaoke on*/
    bool need_schedule = !is_hdmi_connecting || adev->low_power;

    if (sch_state == MS12_SCHEDULER_STANDBY) {
        /*If there are other streams present, the ms12 status to running*/
        if (aml_get_is_exist_active_stream() || !(!is_TV(adev) || need_schedule) || mmap_audio_has_active_client(adev->mmap_audio_manager)) {
            sch_state = MS12_SCHEDULER_RUNNING;
        }
    }
    if (sch_state <= MS12_SCHEDULER_NONE ||  sch_state >= MS12_SCHEDULER_MAX) {
          ALOGE("%s  sch_state:%d is an invalid scheduler state.", __func__, sch_state);
          return -1;
    } else if (ms12->last_scheduler_state == sch_state) {
       ALOGW("%s  sch_state:%d %s, ms12 scheduler state not changed.", __func__, sch_state, scheduler_state_2_string[sch_state]);
       return 0;
    }

#ifdef SUPPORT_KARAOKE
        if (karaoke_get_on(&adev->usb_audio.karaoke) ||
            karaoke_get_on(&adev->linein_karaoke)) {
            is_karaoke_on = true;
        }
#endif
    if ((!is_TV(adev) || need_schedule) && !is_netflix && !is_karaoke_on) {
        remaining_time = audio_timer_remaining_time(ms12->ms12_timer_id);
        if (remaining_time > 0) {
            audio_timer_stop(ms12->ms12_timer_id);
        }

        if (sch_state == MS12_SCHEDULER_STANDBY) {
            //audio_one_shot_timer_start(AML_TIMER_ID_1, AML_TIMER_DELAY);
            audio_one_shot_timer_start(ms12->ms12_timer_id, AML_TIMER_DELAY);
        } else {
            set_dolby_ms12_continuous_state(ms12, sch_state);
        }

        ALOGI("%s  ms12_scheduler_state:%d, sch_state:%d %s is sent to ms12", __func__,
            ms12->ms12_scheduler_state, sch_state, scheduler_state_2_string[sch_state]);
    } else {
        remaining_time = audio_timer_remaining_time(ms12->ms12_timer_id);
        if (remaining_time > 0) {
            audio_timer_stop(ms12->ms12_timer_id);
        }

        sch_state = MS12_SCHEDULER_RUNNING;
        set_dolby_ms12_continuous_state(ms12, sch_state);
        ALOGI("%s  is_hdmi_connecting:%d, is_netflix:%d, sch_state:%d %s is sent to ms12", __func__,
            is_hdmi_connecting, is_netflix, sch_state, scheduler_state_2_string[sch_state]);
    }
    ms12->last_scheduler_state = sch_state;

    return 0;
}

/*****************************************************************************
*   Function Name:  aml_audiohal_sch_state_2_ms12
*   Description:    audio hal send message to ms12.
*   Parameters:     struct dolby_ms12_desc:ms12 pointer
*   Return value:   0: success, -1: error
******************************************************************************/
int aml_audiohal_sch_state_2_ms12(struct dolby_ms12_desc *ms12, int sch_state)
{
    if (ms12->dolby_ms12_enable) {
        pthread_mutex_lock(&ms12->lock);
        ms12->ms12_scheduler_state = sch_state;
        aml_set_ms12_scheduler_state(ms12);
        pthread_mutex_unlock(&ms12->lock);
    }

    return 0;
}

/*
 * if dual_decoder_support is true;
 * when passthrough mode(BYPASS), audio_hw_dtv do not send the ad data;
 * when AUTO/PCM mode(PCM/AUTO), audio_hw_dtv send the main&ad data;
 */
bool is_ad_data_available(int digital_audio_mode)
{
    if (digital_audio_mode != AML_DIGITAL_AUDIO_MODE_BYPASS) {
        return true;
    }
    else {
        return false;
    }
}


/*****************************************************************************
*   Function Name:  set_continuous_audio_mode
*   Description:    set continuous_audio_mode for audio hal
*   Parameters:     struct aml_audio_device : audio hw pointer
*                   int : enable/disable continuous_audio_mode
*                   int : is suspend(resume) case
*   Return value:   void
******************************************************************************/
void set_continuous_audio_mode(struct aml_audio_device *adev, int enable, int is_suspend)
{
    int ret = 0;
    int disable_continuous = !enable;

    // if exit netflix, we need disable atmos lock
    if (disable_continuous) {
        adev->atoms_lock_flag = false;
        set_ms12_atmos_lock(&(adev->ms12), adev->atoms_lock_flag);
        ALOGI("exit netflix, set atmos lock as 0");
    }
    {
        bool acmod2ch_lock = !enable;
        //when in netflix, we should always keep ddp5.1, exit netflix we can output ddp2ch
        set_ms12_acmod2ch_lock(&(adev->ms12), acmod2ch_lock);
    }

    ALOGI("%s ignore the continuous_audio_mode!\n", __func__ );
    /*in netflix case, we enable atmos drop at the beginning*/
    dolby_ms12_enable_atmos_drop(enable);

    // Early suspend case, need to response right now.
    if (is_suspend) {
        ALOGI("%s continuous_audio_mode set to %d\n", __func__ , enable);
        char buf[PROPERTY_VALUE_MAX] = {0};
        ret = property_get(DISABLE_CONTINUOUS_OUTPUT, buf, NULL);
        if (ret > 0) {
            sscanf(buf, "%d", &disable_continuous);
            ALOGI("%s[%s] disable_continuous %d\n", DISABLE_CONTINUOUS_OUTPUT, buf, disable_continuous);
        }
        if (disable_continuous) {
            adev_ms12_cleanup((struct audio_hw_device *)adev);
        } else {
            adev_ms12_prepare((struct audio_hw_device *)adev);
        }
    }
}

void set_ms12_full_dap_disable(struct dolby_ms12_desc *ms12, int full_dap_disable)
{
    int ret = 0;
    char parm[64] = "";
    int old_val;

    if (!ms12)
        return;

    old_val = ms12->dap_full_disable;
    if (old_val == full_dap_disable)
        return;

    snprintf(parm, 64, "%s %d", "-full_dap_disable", full_dap_disable);
    ret = aml_ms12_update_runtime_params(ms12, parm);
    if (ret >= 0) {
        ms12->dap_full_disable = full_dap_disable;
        ALOGI("%s dap_full_disable %d -> %d", __func__, old_val, full_dap_disable);
    }
}

void update_ms12_dap_route_by_effect(struct aml_audio_device *adev)
{
    struct dolby_ms12_desc *ms12;
    int desired = MS12_FULL_DAP_RAW;

    if (!adev || eDolbyMS12Lib != adev->dolby_lib_type)
        return;

    ms12 = &adev->ms12;
    if (!ms12->dolby_ms12_enable)
        return;

    /* force-disable scenarios keep mute path (1); do not override with effect raw (2) */
    if (is_arc_connected(adev) || is_tv_game_mode(adev) ||
        (adev->is_netflix && adev->aaudio_low_latency) ||
        (is_SBR(adev) && !adev->enable_soundbar_mode)) {
        return;
    }

    switch (adev->effect_ctrl.effect_mode) {
    case EFFECT_MODE_DAP:
        desired = MS12_FULL_DAP_ENABLE;
        break;
    case EFFECT_MODE_VX:
        desired = MS12_FULL_DAP_RAW;
        break;
    case EFFECT_MODE_OFF:
        /* OFF: Dolby -> bypass dap, DTS -> surround decoder via dap_raw */
        desired = adev->dts_x.status ? MS12_FULL_DAP_RAW : MS12_FULL_DAP_MUTE;
        break;
    case EFFECT_MODE_AUTO:
        /* AUTO: Dolby -> DAP, DTS -> VX via dap_raw */
        desired = adev->dts_x.status ? MS12_FULL_DAP_RAW : MS12_FULL_DAP_ENABLE;
        break;
    default:
        desired = MS12_FULL_DAP_MUTE;
        break;
    }
    ALOGI("%s effect=%d dts=%d desired mode=%d", __func__, adev->effect_ctrl.effect_mode, adev->dts_x.status, desired);
    set_ms12_full_dap_disable(ms12, desired);
}

void set_ms12_mc_enable(struct dolby_ms12_desc *ms12, int mc_enable)
{
    char parm[64] = "";
    if (!ms12) {
        ALOGE("set_ms12_mc_enable ms12 is null");
        return ;
    }
    if (!(ms12->output_config & MS12_OUTPUT_MASK_MC)) {
        return;
    }
    sprintf(parm, "%s %d", "-mc", mc_enable);
    if ((strlen(parm)) > 0 )
        aml_ms12_update_runtime_params(ms12, parm);
}

float dtv_get_ms12_volume_on_non_TV_device(struct aml_stream_out *aml_out)
{
    struct aml_audio_device *adev = aml_out->dev;

    float out_gain = 1.0f;

    /* For dev->mix case, eg: dtv -> usb card. We control the volume in in_read function. */
    if (!adev->dev2mix_patch) {
        out_gain = adev->sink_gain[aml_audio_device_get_single_device(adev->cur_out_devices)];
    }
    if (aml_out->offload_mute && is_tv_stream_out(aml_out)) {
        out_gain = 0.0f;
    }
    /*
    for tv case, volume control it in audio_hal_data_processing
    for non tv case, dtv stream vol control in dolby_ms12_set_main_volume
    */
    if (!is_TV(adev) && !adev->enable_soundbar_mode) {
        if (is_dtv_stream_out(&aml_out->stream)) {
            //when Dolby MS12 use not 1.0 volume "-sys_prim_mixgain <3 int>
            //the PCM Render can not output at a same volume for both DDP and AC4.
            //AC4 should use the 1.0 volume and control the volume through the PCM output.
            //After add this patch, the Bitstream output volume will always 1.0,
            //its volume should be controlled by the Sink Device.
            if (!is_AC4_stream_with_pcm_sink_on_stb(aml_out)) {
                out_gain *= aml_out->volume_l;
            }
            else {
                out_gain = 1.0f;
            }
            //aml_out->stream.set_volume(&aml_out->stream, out_gain, out_gain);
            aml_out->ms12_vol_ctrl = true;
        }
    }
    return out_gain;
}

void set_ms12_ext_pcm_acmod_lfe(struct dolby_ms12_desc *ms12, audio_channel_mask_t channel_mask)
{
    char param[64];
    int acmod = 0;
    int lfe = 0;

    acmod = dolby_ms12_get_channel_config(channel_mask);
    lfe = dolby_ms12_get_lfe_config(channel_mask);
    if (acmod < 0 || lfe < 0) {
        ALOGE("%s invalid channel_mask 0x%x, acmod %d, lfe %d", __func__, channel_mask, acmod, lfe);
        return;
    }

    memset(param, 0, sizeof(param));
    sprintf(param, "%s %d", "-chp", acmod);
    if ((strlen(param)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, param);
    }

    memset(param, 0, sizeof(param));
    sprintf(param, "%s %d", "-lp", lfe);
    if ((strlen(param)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, param);
    }
}

void set_ms12_sys_pcm_acmod_lfe(struct dolby_ms12_desc *ms12, audio_channel_mask_t channel_mask)
{
    char param[64];
    int acmod = 0;
    int lfe = 0;

    acmod = dolby_ms12_get_channel_config(channel_mask);
    lfe = dolby_ms12_get_lfe_config(channel_mask);
    if (acmod < 0 || lfe < 0) {
        ALOGE("%s invalid channel_mask 0x%x, acmod %d, lfe %d", __func__, channel_mask, acmod, lfe);
        return;
    }

    memset(param, 0, sizeof(param));
    sprintf(param, "%s %d", "-chs", acmod);
    if ((strlen(param)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, param);
    }

    memset(param, 0, sizeof(param));
    sprintf(param, "%s %d", "-ls", lfe);
    if ((strlen(param)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, param);
    }
}


void set_ms12_app_pcm_acmod_lfe(struct dolby_ms12_desc *ms12, audio_channel_mask_t channel_mask)
{
    char param[64];
    int acmod = 0;
    int lfe = 0;

    acmod = dolby_ms12_get_channel_config(channel_mask);
    lfe = dolby_ms12_get_lfe_config(channel_mask);
    if (acmod < 0 || lfe < 0) {
        ALOGE("%s invalid channel_mask 0x%x, acmod %d, lfe %d", __func__, channel_mask, acmod, lfe);
        return;
    }

    memset(param, 0, sizeof(param));
    sprintf(param, "%s %d", "-chas", acmod);
    if ((strlen(param)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, param);
    }

    memset(param, 0, sizeof(param));
    sprintf(param, "%s %d", "-las", lfe);
    if ((strlen(param)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, param);
    }
}

void set_ms12_app_start_threshold(struct dolby_ms12_desc *ms12, int frame_num)
{
    char param[64];

    if (frame_num <= 0 || frame_num >= 6144) {
        ALOGI("%s : invalid frame_num %d", __func__, frame_num);
        return;
    }
    memset(param, 0, sizeof(param));
    sprintf(param, "%s %d", "-app_start_threshold", frame_num);
    if ((strlen(param)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, param);
    }
}

#ifndef AUDIO_HAL_DISABLE_MS12
void set_ms12_drc_boost_value_for_2ch_downmixed_output(struct dolby_ms12_desc *ms12, int boost)
{
    char parm[64] = "";
    sprintf(parm, "%s %d", "-bs", boost);
    if ((strlen(parm)) > 0 && ms12)
        aml_ms12_update_runtime_params(ms12, parm);
}

void set_ms12_drc_cut_value_for_2ch_downmixed_output(struct dolby_ms12_desc *ms12, int cut)
{
    char parm[64] = "";
    sprintf(parm, "%s %d", "-cs", cut);
    if ((strlen(parm)) > 0 && ms12)
        aml_ms12_update_runtime_params(ms12, parm);
}

void set_ms12_drc_mode_for_2ch_downmixed_output(struct dolby_ms12_desc *ms12, bool drc_mode)
{
    char parm[64] = "";
    sprintf(parm, "%s %d", "-drc", drc_mode);
    if ((strlen(parm)) > 0 && ms12)
        aml_ms12_update_runtime_params(ms12, parm);
}

void set_ms12_drc_boost_value(struct dolby_ms12_desc *ms12, int boost)
{
    char parm[64] = "";
    sprintf(parm, "%s %d", "-b", boost);
    if ((strlen(parm)) > 0 && ms12)
        aml_ms12_update_runtime_params(ms12, parm);
}

void set_ms12_drc_cut_value(struct dolby_ms12_desc *ms12, int cut)
{
    char parm[64] = "";
    sprintf(parm, "%s %d", "-c", cut);
    if ((strlen(parm)) > 0 && ms12)
        aml_ms12_update_runtime_params(ms12, parm);
}

void set_ms12_drc_mode_for_multichannel_and_dap_output(struct dolby_ms12_desc *ms12, bool drc_mode)
{
    char parm[64] = "";
    sprintf(parm, "%s %d", "-dap_drc", drc_mode);
    if ((strlen(parm)) > 0 && ms12)
        aml_ms12_update_runtime_params(ms12, parm);
}


void set_ms12_drc_parameters_for_2ch_downmix_output(struct dolby_ms12_desc *ms12, int drc_mode, int drc_cut, int drc_boost)
{
    if (ms12) {
        set_ms12_drc_boost_value_for_2ch_downmixed_output(ms12, drc_boost);
        set_ms12_drc_cut_value_for_2ch_downmixed_output(ms12, drc_cut);
        set_ms12_drc_mode_for_2ch_downmixed_output(ms12, drc_mode);
    }
}

void set_ms12_drc_parameters_for_multi_and_dap_output(struct dolby_ms12_desc *ms12, int drc_mode, int drc_cut, int drc_boost)
{
    if (ms12) {
        set_ms12_drc_boost_value(ms12, drc_boost);
        set_ms12_drc_cut_value(ms12, drc_cut);
        set_ms12_drc_mode_for_multichannel_and_dap_output(ms12, drc_mode);
    }
}

void dynamic_get_dolby_ms12_drc_parameters(struct audio_stream_out *stream, struct dolby_ms12_desc *ms12, audio_format_t format)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    int drc_mode = 0;
    int drc_cut = 0;
    int drc_boost = 0;
    int dolby_ms12_drc_mode = DOLBY_DRC_RF_MODE;
    int dolby_ms12_dap_drc_mode = DOLBY_DRC_RF_MODE;

    if (!ms12) {
        ALOGE("%s() input ms12 is NULL!\n", __FUNCTION__);
        return ;
    }

    if (0 == aml_audio_get_dolby_drc_mode(ms12, &drc_mode, &drc_cut, &drc_boost))
        dolby_ms12_drc_mode = drc_mode;

    //if non-dolby format, use the DRC Line mode;
    if (!is_dolby_ms12_support_compression_format(format)) {
        dolby_ms12_drc_mode = DOLBY_DRC_LINE_MODE;
    }

    ms12->stereo_drc.boost = drc_boost;
    ms12->stereo_drc.cut = drc_cut;
    ms12->stereo_drc.mode = dolby_ms12_drc_mode;

    if (ms12->output_config & MS12_OUTPUT_MASK_SPEAKER) {
        if (0 == aml_audio_get_dolby_dap_drc_mode(ms12, &drc_mode, &drc_cut, &drc_boost))
            dolby_ms12_dap_drc_mode = drc_mode;

        //if non-dolby format, use the DRC Line mode;
        if (!is_dolby_ms12_support_compression_format(format)) {
            dolby_ms12_dap_drc_mode = DOLBY_DRC_LINE_MODE;
        }

        if (aml_audio_device_contains_out_arc(adev->cur_out_devices) && adev->sink_format == AUDIO_FORMAT_PCM_16_BIT) {
            dolby_ms12_dap_drc_mode = DOLBY_DRC_LINE_MODE;
        }
        ms12->multi_dap_drc.boost = drc_boost;
        ms12->multi_dap_drc.cut = drc_cut;
        ms12->multi_dap_drc.mode = dolby_ms12_dap_drc_mode;
    }

}

void set_ms12_drc_params_for_stereo_and_dap_multi_pcm_output(
    struct audio_stream_out *stream
    , struct dolby_ms12_desc *ms12
    , audio_format_t format)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    audio_format_t hal_internal_format = ms12_get_audio_hal_format(aml_out->hal_internal_format);

    if (ms12->dolby_ms12_enable) {
        ALOGI("%s line %d format %#x aml_out %p [format %#x]\n", __FUNCTION__, __LINE__, format, aml_out, aml_out->hal_internal_format);
        dynamic_get_dolby_ms12_drc_parameters(stream, ms12, format);
    }

    if (is_dolby_ms12_support_compression_format(hal_internal_format)) {
        ALOGI("%s line %d drc_rf_stream_cnt is %d\n", __FUNCTION__, __LINE__, adev->drc_rf_stream_cnt);
        if ((ms12->stereo_drc.mode == DOLBY_DRC_LINE_MODE) && (adev->drc_rf_stream_cnt > 0)) {
            ALOGI("%s line %d drc_rf_stream_cnt is %d just return, to keep PCM OUT at DRC RF mode\n", __FUNCTION__, __LINE__, adev->drc_rf_stream_cnt);
            return ;
        }
    }
    else { //pcm stream
        if (adev->drc_rf_stream_cnt > 0) { //there is at least 1 dolby decoder active;
            ALOGI("%s line %d aml_out %p format[%#x] drc_rf_stream_cnt is %d just return, to keep PCM OUT at DRC RF mode\n",
                __FUNCTION__, __LINE__, aml_out, aml_out->hal_internal_format, adev->drc_rf_stream_cnt);
            return ;
        }
    }

    set_ms12_drc_parameters_for_2ch_downmix_output(ms12, ms12->stereo_drc.mode, ms12->stereo_drc.cut, ms12->stereo_drc.boost);
    ALOGI("%s line %d dynamic set drc %s boost %d cut %d for stereo downmix output!\n", __FUNCTION__, __LINE__,
        (ms12->stereo_drc.mode == DOLBY_DRC_RF_MODE) ? "RF MODE" : "LINE MODE", ms12->stereo_drc.cut, ms12->stereo_drc.boost);

    set_ms12_drc_parameters_for_multi_and_dap_output(ms12, ms12->multi_dap_drc.mode, ms12->multi_dap_drc.cut, ms12->multi_dap_drc.boost);
    ALOGI("%s line %d dynamic set drc %s boost %d cut %d for multichannel and DAP output!\n", __FUNCTION__, __LINE__,
        (ms12->multi_dap_drc.mode == DOLBY_DRC_RF_MODE) ? "RF MODE" : "LINE MODE", ms12->multi_dap_drc.cut, ms12->multi_dap_drc.boost);
}
#endif

#define DRC_RF_MODE_ADD_LEVEL (11)
#define DVB_LEVEL (-3)
#define ATSC_LEVEL (-4)
#define DTMB_LEVEL (-4)
#define ISDB_LEVEL (0)//TODO
#define SBTVD_LEVEL (0)//TODO


int get_ms12_syss_mixgain_target(void)
{
    int target = 0;
    tv_standards_t current_tv_standards = get_digital_terresteral_tv_standards();
    switch (current_tv_standards) {
        case DVB:
            target = DRC_RF_MODE_ADD_LEVEL + DVB_LEVEL;
            break;
        case ATSC:
            target = DRC_RF_MODE_ADD_LEVEL + ATSC_LEVEL;
            break;
        case DTMB:
            target = DRC_RF_MODE_ADD_LEVEL + DTMB_LEVEL;
            break;
        case ISDB:
        case SBTVD:
        default:
            target = DRC_RF_MODE_ADD_LEVEL;
            break;
    }
    return target;
}

int get_ms12_out_tv_target(void)
{
    int target = 0;
    tv_standards_t current_tv_standards = get_digital_terresteral_tv_standards();
    switch (current_tv_standards) {
        case DVB:
            target = DVB_LEVEL;
            break;
        case ATSC:
            target = ATSC_LEVEL;
            break;
        case DTMB:
            target = DTMB_LEVEL;
            break;
        case ISDB:
        case SBTVD:
        default:
            target = 0;
            break;
    }
    return target;
}

void pcm_data_do_pre_attenuation(const void *buffer
    , size_t bytes
    , bool dolby_ms12_enable
    , bool is_valid_patch
    , bool is_drc_rf_mode
    , int syss_target
    , audio_format_t format
    , bool unlimited_float
    )
{
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    if (adev->debug_flag) {
        ALOGI("%s() dolby_ms12_enable %d is_valid_patch %d is_drc_rf_mode %d syss_target %d\n", __FUNCTION__, dolby_ms12_enable, is_valid_patch, is_drc_rf_mode,  syss_target);
    }

    if (dolby_ms12_enable && is_valid_patch && is_drc_rf_mode) {
        int samples = bytes / audio_bytes_per_sample(format);
        float pre_attenuation = DbToAmpl((float)syss_target);
        //apply_volume(pre_attenuation, (void *)buffer, bytes_per_sample, bytes);
        aml_apply_volume(pre_attenuation, (void *)buffer, format, samples, unlimited_float);
        ALOGV("%s() pre_attenuation(%f) about %d dB for system sound\n", __FUNCTION__, pre_attenuation, syss_target);
    }
}


int ms12_get_system_next_write_timestamp(const struct audio_stream_out *stream, int64_t *timestamp) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    int64_t ms12_hal_latencyInHrt = 0;
    int64_t  ms12_frame_latency = 0;
    size_t frame_size = audio_stream_out_frame_size(stream);
    int debug = get_debug_value(AML_DEBUG_AUDIOHAL_MRM);

    if (!adev->ms12.dolby_ms12_enable) {
        return INVALID_STATE;
    }

    if (adev->ms12.sys_data_write2alsa_status == 0) {
        ALOGE("ms12 system sound is not ready to write");
        return INVALID_STATE;
    }

    pthread_mutex_lock (&adev->ms12.sys_timestamp_lock);
    if (frame_size != 0) {
        ms12_frame_latency = (adev->ms12.sys_audio_bytes_send - adev->ms12.sys_audio_bytes_cost) / frame_size;
        if (ms12_frame_latency < 0) {
            ms12_frame_latency = 0;
            ALOGE("wrong ms12 latency send=%" PRId64 " cost=%" PRId64 "  ", adev->ms12.sys_audio_bytes_send, adev->ms12.sys_audio_bytes_cost);
        }
    }

    ms12_hal_latencyInHrt = (ms12_frame_latency * NSEC_PER_SEC / aml_out->hal_rate);  //nanosecond precision, Local HRT clock on POP1 SOC
    if (debug)
        ALOGI("%s send =%" PRId64 " cost =%" PRId64 " ms12_frame_latency=%" PRId64 " ms12 hal latency %" PRId64 " ",
        __func__, adev->ms12.sys_audio_bytes_send, adev->ms12.sys_audio_bytes_cost, ms12_frame_latency, ms12_hal_latencyInHrt);
    *timestamp = adev->ms12.sys_audio_frame_next_timestamp + ms12_hal_latencyInHrt;
    pthread_mutex_unlock (&adev->ms12.sys_timestamp_lock);

    if (aml_out->last_timestamp > (long long)(*timestamp)) {
        ALOGE("%s(), wrong get Next buffer last timestamp=%" PRId64 " now =%" PRId64 " ", __FUNCTION__, aml_out->last_timestamp, *timestamp);
        return INVALID_STATE;
    }
    if (debug)
        ALOGI("%s(), get Next buffer timestamp=%" PRId64 " diff=%" PRId64 " ", __FUNCTION__, *timestamp, *timestamp - aml_out->last_timestamp);
    aml_out->last_timestamp = (long long)(*timestamp);

    return 0;
}

int ms12_update_system_current_write_timestamp(const struct audio_stream_out *stream) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    uint64_t  sys_total_cost = 0;
    int debug = get_debug_value(AML_DEBUG_AUDIOHAL_MRM);
    int delay  = 0;
    if (!adev->ms12.dolby_ms12_enable) {
        return INVALID_STATE;
    }

    pthread_mutex_lock (&adev->ms12.sys_timestamp_lock);
    //dolby_ms12_get_decoder_nframes_pcm_output(adev->ms12.dolby_ms12_ptr, AUDIO_SYSTEM_MIXER_NODE_SYSTEM, MAIN_INPUT_STREAM);
    struct timespec temp_timestamp;
    void *expand_mixer = adev->ms12_expand_sys_mixer;
    int mixer_port_id = adev->sys_audio_stream_mixer_port_id;

    if (expand_mixer && mixer_port_id >= 0) {
        ms12_expand_sys_mix_inport_get_position(expand_mixer, mixer_port_id, &sys_total_cost, &temp_timestamp);
    } else {
        sys_total_cost = dolby_ms12_get_consumed_sys_audio();
    }

#ifndef AUDIO_HAL_DISABLE_MS12
    if ((adev->sink_format == AUDIO_FORMAT_E_AC3) || (adev->sink_format == AUDIO_FORMAT_E_AC3_JOC)) {
        dolby_ms12_get_latency_for_ddp_out(&delay);
    } else if (adev->sink_format == AUDIO_FORMAT_MAT) {
        dolby_ms12_get_latency_for_mat_out(&delay);
    } else {
        dolby_ms12_get_latency_for_stereo_out(&delay);
    }
#endif
    if (delay > 0 && sys_total_cost >= (delay)) {
        sys_total_cost -= delay;
    }
    adev->ms12.sys_audio_bytes_cost = sys_total_cost * audio_stream_out_frame_size(stream);
    //ALOGI("%s cost diff =%lld", __func__, sys_total_cost / 4 - dolby_ms12_get_decoder_nframes_pcm_output(adev->ms12.dolby_ms12_ptr, AUDIO_SYSTEM_MIXER_NODE_SYSTEM, MAIN_INPUT_STREAM));
    get_alsa_next_write_timestamp((struct audio_stream_out *)aml_out, &adev->ms12.sys_audio_frame_next_timestamp);
    pthread_mutex_unlock (&adev->ms12.sys_timestamp_lock);
    if (debug)
        ALOGI("delay =%d sys_total_cost=%" PRId64 " diff =%" PRId64 " time diff =%" PRId64 "ms timestamp=%" PRId64 " diff =%" PRId64 "",
            delay, sys_total_cost, (sys_total_cost - adev->ms12.last_sys_audio_bytes_cost), (sys_total_cost - adev->ms12.last_sys_audio_bytes_cost) / (48),
            adev->ms12.sys_audio_frame_next_timestamp, adev->ms12.sys_audio_frame_next_timestamp - adev->ms12.last_sys_audio_frame_next_timestamp);

    adev->ms12.last_sys_audio_bytes_cost = sys_total_cost;
    adev->ms12.last_sys_audio_frame_next_timestamp = adev->ms12.sys_audio_frame_next_timestamp;
    return 0;
}

//return delay time unit ms.
//this function should be put in ms12 code, this project implement here.
static unsigned int dolby_ms12_get_pipeline_delay(int pipeline_type, bool is_dap_enable)
{
    unsigned int delay_time = 0, delay_samples = 0;
    int sample_rate = 48;//sample rate per millisecond

    switch (pipeline_type) {
    case AML_MS12_PIPELINE_MAIN1:
    case AML_MS12_PIPELINE_MAIN2:
    case AML_MS12_PIPELINE_UI_AUDIO:
        break;
    case AML_MS12_PIPELINE_SYSTEM_SOUND:
    case AML_MS12_PIPELINE_APPLICATION_AUDIO:
        if (is_dap_enable) {
            delay_samples = (SYSTEM_APPLICATION_AUDIO_MIXER_DELAY + PCM_RENDER_DELAY + DAP_EXCLUDING_VIRTUAL_BASS);
        } else {
            delay_samples = (SYSTEM_APPLICATION_AUDIO_MIXER_DELAY + PCM_RENDER_DELAY);
        }
        break;
    default:
        break;
    };
    //not loss delay frames.
    if (delay_samples % sample_rate > 0) {
        delay_time = delay_samples / sample_rate + 1;
    } else {
        delay_time = delay_samples / sample_rate;
    }
    ALOGV("%s() delay_time:%u, delay_samples:%u\n", __FUNCTION__, delay_time, delay_samples);

    return delay_time;
}

//this is delay of ms12 algorithm.
unsigned int aml_get_ms12_pipeline_delay(AML_MS12_PIPELENE_TYPE pipeline_type)
{
    unsigned int ret_value = 0;
    struct aml_audio_device *adev = aml_adev_get_handle();
    bool is_dap_enable = is_audio_postprocessing_add_dolbyms12_dap(adev);
    ret_value = dolby_ms12_get_pipeline_delay(pipeline_type, is_dap_enable);
    ALOGV("func:%s  is_dap_enable:%d, ret_value:%u",__func__, is_dap_enable, ret_value);

    return ret_value;
}

#ifndef AUDIO_HAL_DISABLE_MS12
void set_ms12_dap_tuning_dat(struct dolby_ms12_desc *ms12, char *dat_path)
{
    char parm[512] = "";
    sprintf(parm, "%s %s", "-dap_tuning", dat_path);
    ALOGI("%s  parm %s",__func__, parm);
    if ((strlen(parm)) > 0 && ms12) {
        aml_ms12_update_runtime_params(ms12, parm);
    }
}

void convert_channel_mask_2_tuning_data_file(struct aml_audio_device *adev)
{
    struct dolby_ms12_desc *ms12 = &(adev->ms12);
    if (adev->dev_ms12_version == eDolbyMS12_V242) {
        switch (adev->speaker_channel_masks) {
        case AUDIO_CHANNEL_OUT_STEREO:
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning.dat");
            break;
        case AUDIO_CHANNEL_OUT_QUAD:
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_4.0.0.dat");
            break;
        case AUDIO_CHANNEL_OUT_2POINT1://2.1
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_2.1.0.dat");
            break;
        case AUDIO_CHANNEL_OUT_2POINT1POINT2://2.1.2
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_2.1.2.dat");
            break;
        case AUDIO_CHANNEL_OUT_QUAD_SIDE | AUDIO_CHANNEL_OUT_LOW_FREQUENCY | AUDIO_CHANNEL_OUT_TOP_SIDE_LEFT | AUDIO_CHANNEL_OUT_TOP_SIDE_RIGHT://4.1.2
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_4.1.2.dat");
        default:
            ALOGW("%s line %d %#x TODO", __func__, __LINE__, adev->speaker_channel_masks);
            break;
        };
    }
    else if (adev->dev_ms12_version == eDolbyMS12_V282) {
        switch (adev->speaker_channel_masks) {
        case AUDIO_CHANNEL_OUT_STEREO:
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_v28.dat");
            break;
        case AUDIO_CHANNEL_OUT_2POINT1://2.1
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_v28_2.1.0.dat");
            break;
        case AUDIO_CHANNEL_OUT_QUAD:
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_v28_4.0.0.dat");
            break;
        case AUDIO_CHANNEL_OUT_5POINT1://5.1
            set_ms12_dap_tuning_dat(ms12, "/vendor/etc/ms12_tuning_v28_5.1.0.dat");
            break;
        default:
            ALOGW("%s line %d %#x TODO", __func__, __LINE__, adev->speaker_channel_masks);
            break;

        };
    }

}
#endif

void ms12_set_encoder_volume(struct aml_audio_device *adev, float volume)
{
    struct dolby_ms12_desc *ms12 = &(adev->ms12);

    if (ms12->ms12_expand_handle && (aml_audio_device_get_single_device(adev->cur_out_devices) == OUTPORT_HDMI)) {
        int control_enable = true;
        ms12_expand_set(ms12->ms12_expand_handle, MS12_EXPAND_PARAMS_TYPE_ENCODER_CONTROL_ENABLE, (int *)(&control_enable));
        ms12_expand_set(ms12->ms12_expand_handle, MS12_EXPAND_PARAMS_TYPE_ENCODER_VOLUME, (float *)(&volume));
    }
}


