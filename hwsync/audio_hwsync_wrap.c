/*
 * Copyright (C) 2010 Amlogic Corporation.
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

#define LOG_TAG "audio_hw_hal_hwsync"
//#define LOG_NDEBUG 0

#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <stdint.h>
#include <inttypes.h>
#include <cutils/log.h>
#include <cutils/properties.h>
#include <sys/utsname.h>
#include <utils/Timers.h>

#include "audio_hw_utils.h"
#include "audio_hwsync.h"
#include "aml_audio_sysfs.h"
#include "dolby_lib_api.h"
#include "audio_mediasync_wrap.h"

void aml_hwsync_wrap_set_playback_rate(audio_hwsync_t *p_hwsync, float rate);

/***************  wrap hwsync interfaces.   *****************/
//wrap hwsync interfaces.
void aml_hwsync_wrap_set_pause(audio_hwsync_t *p_hwsync)
{
    ALOGI("%s(), send pause event", __func__);
    if (!p_hwsync || (p_hwsync && !p_hwsync->use_mediasync)) {
        return;
    }
    mediasync_wrap_setPause(p_hwsync->mediasync, true);
    p_hwsync->sync_status = SYNC_STATUS_PAUSED;
}

void aml_hwsync_wrap_set_resume(audio_hwsync_t *p_hwsync)
{
    ALOGI("%s(), send resume event", __func__);
    bool ret = false;
    sync_mode mode = MEDIA_SYNC_MODE_MAX;
    if (!p_hwsync || (p_hwsync && !p_hwsync->use_mediasync)) {
        return;
    }
    ret = mediasync_wrap_getSyncMode(p_hwsync->mediasync, &mode);
    if (ret && (mode == MEDIA_SYNC_VMASTER)) {
        ALOGI("%s(), vmaster do not send resume event", __func__);
        return;
    }
    mediasync_wrap_setPause(p_hwsync->mediasync, false);
    p_hwsync->sync_status = SYNC_STATUS_RUNNING;
}

void aml_hwsync_wrap_set_stop(audio_hwsync_t *p_hwsync)
{
    ALOGI("%s(), send stop event", __func__);
    if (!p_hwsync->use_mediasync) {
        return;
    }
    mediasync_wrap_clearAnchor(p_hwsync->mediasync);
    p_hwsync->sync_status = SYNC_STATUS_STOP;
}

int aml_hwsync_wrap_set_start_pts(audio_hwsync_t *p_hwsync, uint32_t pts)
{
    ALOGI("%s(), set sync start pts: %d", __func__, pts);
    if (!p_hwsync->use_mediasync) {
        return -1;
    }
    int64_t timeus = ((int64_t)pts) / 90 *1000;
    mediasync_wrap_setStartingTimeMedia(p_hwsync->mediasync, timeus);
    return 0;
}

int aml_hwsync_wrap_set_start_pts64(audio_hwsync_t *p_hwsync, uint64_t pts)
{
    ALOGI("%s(), set start pts64: %" PRId64 "", __func__, pts);
    if (!p_hwsync->use_mediasync) {
        return -1;
    }
    int64_t timeus = pts / 90 *1000;
    mediasync_wrap_setStartingTimeMedia(p_hwsync->mediasync, timeus);
    return 0;
}

int aml_hwsync_wrap_get_pts(audio_hwsync_t *p_hwsync, uint64_t *pts)
{
    int64_t timeus = 0;
    int ret = 0;
    ALOGV("%s(), get tsync pts", __func__);
    if (!p_hwsync->use_mediasync || !pts) {
        return -1;
    }
    ret = mediasync_wrap_getMediaTime(p_hwsync->mediasync, systemTime(SYSTEM_TIME_MONOTONIC) / 1000LL, &timeus, 0);
    if (!ret) {
        return ret;
    }
    *pts = (uint64_t)(timeus / 1000 * 90);
    return 0;
}

int aml_hwsync_wrap_get_vpts(audio_hwsync_t *p_hwsync, uint32_t *pts)
{
    ALOGI("%s(), [To do ]get sync vpts", __func__);
    if (!p_hwsync->use_mediasync) {
        return -1;
    }
    /*To do*/
    (void)p_hwsync;
    (void)pts;
    return 0;
}

int aml_hwsync_wrap_get_firstvpts(audio_hwsync_t *p_hwsync, uint32_t *pts)
{
    ALOGI("%s(), [To do ]get sync firstvpts", __func__);
    if (!p_hwsync->use_mediasync) {
        return -1;
    }
    /*To do*/
    (void)p_hwsync;
    (void)pts;
    return 0;
}

int aml_hwsync_wrap_reset_pcrscr(audio_hwsync_t *p_hwsync, uint64_t pts)
{
    ALOGV("%s(), reset sync pcr:(%" PRIu64 ")", __func__, pts);
    if (!p_hwsync->use_mediasync) {
        return -1;
    }
    int64_t timeus = ((int64_t)pts) / 90 *1000;
    mediasync_wrap_updateAnchor(p_hwsync->mediasync, timeus, 0, 0);

    return 0;
}

int aml_hwsync_wrap_force_reset_pcrscr(audio_hwsync_t *p_hwsync, uint64_t pts)
{
    ALOGI("%s(), reset mediasync pcr:(%" PRIu64 ")", __func__, pts);
    if (!p_hwsync->use_mediasync) {
        ALOGE("%s : not support sync", __func__);
        return -1;
    }
    int64_t timeus = ((int64_t)pts) / 90 *1000;
    bool ret = mediasync_wrap_forceUpdateAnchor(p_hwsync->mediasync, timeus, 0, 0);
    if (ret == false) {
        ALOGE("mediasync_wrap_forceUpdateAnchor error");
        return -1;
    }
    return 0;
}

int aml_hwsync_wrap_reset_pcrscr_speed(audio_hwsync_t *p_hwsync, uint64_t pts, float speed, bool forceUpdate)
{
    if (forceUpdate) {
        ALOGI("%s(), reset mediasync pcr:(%" PRIu64 "), forceUpdate true, speed %.3f", __func__, pts, speed);
    } else {
        ALOGV("%s(), reset mediasync pcr:(%" PRIu64 "), forceUpdate false, speed %.3f", __func__, pts, speed);
    }

    if (!p_hwsync->use_mediasync) {
        ALOGE("%s : not support sync", __func__);
        return -1;
    }

    int result = 0;
    bool debug = get_debug_value(AML_DEBUG_AUDIOHAL_HW_SYNC);
    int64_t timeus = ((int64_t)pts) / 90 *1000;
    bool ret = mediasync_wrap_updateSpeedAnchor(p_hwsync->mediasync, timeus, 0, 0, forceUpdate, speed);
    if (ret == false) {
        if (debug) {
            ALOGD("mediasync_wrap_updateSpeedAnchor error, try reset_pcrscr and set_playback_rate");
        }
        if (forceUpdate) {
            result = aml_hwsync_wrap_force_reset_pcrscr(p_hwsync, pts);
        }
        if (result != 0 || !forceUpdate) {
            result = aml_hwsync_wrap_reset_pcrscr(p_hwsync, pts);
        }

        if (!is_float_equal(p_hwsync->play_rate, speed)) {
            aml_hwsync_wrap_set_playback_rate(p_hwsync, speed);
        }
        return result;
    }
    return 0;
}

void aml_hwsync_wrap_set_playback_rate(audio_hwsync_t *p_hwsync, float rate)
{
    if (!p_hwsync->use_mediasync) {
        return;
    }
    if (p_hwsync->mediasync) {
        AM_LOGV("p_hwsync->mediasync=%p, set rate=%f\n", p_hwsync->mediasync, rate);
        p_hwsync->play_rate = rate;
        mediasync_wrap_setPlaybackRate(p_hwsync->mediasync, rate);
        p_hwsync->play_rate = rate;
        return;
    }
    return;
}
void aml_hwsync_wrap_get_playback_rate(audio_hwsync_t *p_hwsync, float *rate)
{
    if (!p_hwsync->use_mediasync) {
        return;
    }
    if (p_hwsync->mediasync) {
        mediasync_wrap_getPlaybackRate(p_hwsync->mediasync, rate);
        AM_LOGV("p_hwsync->mediasync=%p, get rate=%f\n", p_hwsync->mediasync, *rate);
        return;
    }
    return;
}

bool check_support_mediasync(void)
{
    /*************************************************/
    /*    check_support_mediasync                    */
    /*    1. vendor.media.omx.use.omx2 be set true   */
    /*    2. android R use 5.4 kernel                */
    /*************************************************/
    struct utsname info;
    int kernel_version_major = 4;
    int kernel_version_minor = 9;
    char buf[PROPERTY_VALUE_MAX];
    int ret = -1;

    if (uname(&info) || sscanf(info.release, "%d.%d", &kernel_version_major, &kernel_version_minor) <= 0) {
        ALOGW("Could not get linux version: %s", strerror(errno));
    }

    ALOGI("%s kernel_version_major:%d", __func__, kernel_version_major);
    if (kernel_version_major > 4) {
        ALOGI("%s kernel 5.4 use mediasync", __func__);
        return true;
    }
    return false;
}

/***************  mediasync interfaces.   *****************/
//mediasync interfaces.
void* aml_hwsync_wrap_mediasync_create (void) {
    ALOGI("%s", __func__);
    void *pMediaSyncHandle =NULL;
    if (check_support_mediasync()) {
        ALOGI("%s use mediasync", __func__);
        int retryCount = 0;
        while (pMediaSyncHandle == NULL && retryCount <= 3) {
            pMediaSyncHandle = mediasync_wrap_create();
            retryCount++;
        }
    }
    ALOGI("%s use do not use mediasync", __func__);
    return pMediaSyncHandle;
}

bool aml_hwsync_wrap_get_id(void *mediasync, int32_t* id)
{
    if (mediasync) {
        return mediasync_wrap_allocInstance(mediasync, 0, 0, id);
    }
    return false;
}

bool aml_hwsync_wrap_set_id(void *mediasync, uint32_t id)
{
    int ret = false;
    if (mediasync) {
        ret = mediasync_wrap_bindInstance(mediasync, id, MEDIA_AUDIO);
        if (ret == false) {
            ALOGI("mediasync set hwsync id fail, try gMediaSync_bindStaticInstance");
            ret = mediasync_wrap_bindStaticInstance(mediasync, id, MEDIA_AUDIO);
        }
        if (ret == false) {
            ALOGI("mediasync set hwsync id fail, need get new one");
            ret = mediasync_wrap_allocInstance(mediasync, 0, 0, (int32_t*)&id);
            if (ret && id != -1) {
                //adev->hw_sync_id = out->hwsync->hwsync_id;
                ret = mediasync_wrap_bindInstance(mediasync, id, MEDIA_AUDIO);
            }
        }
    }
    return ret;
}

bool aml_hwsync_wrap_set_static_id(audio_hwsync_t *p_hwsync, uint32_t id)
{
    if (p_hwsync->mediasync) {
        return mediasync_wrap_bindStaticInstance(p_hwsync->mediasync, id, MEDIA_AUDIO);
    }
    return false;
}

bool aml_hwsync_wrap_mediasync_destroy(void *mediasync)
{

    if (mediasync) {
        mediasync_wrap_destroy(mediasync);
        return true;
    }
    return false;
}

bool aml_hwsync_wrap_setparameter(audio_hwsync_t *p_hwsync, mediasync_parameter type, void* arg)
{
    bool ret = false;
    if (p_hwsync) {
        pthread_mutex_lock(&p_hwsync->lock);
        ret = mediasync_wrap_setParameter(p_hwsync->mediasync, type, arg);
        pthread_mutex_unlock(&p_hwsync->lock);
    }
    return ret;
}

bool aml_hwsync_wrap_setPause(audio_hwsync_t *p_hwsync, bool pause)
{
    bool ret = false;
    if (p_hwsync) {
        pthread_mutex_lock(&p_hwsync->lock);
        ret = mediasync_wrap_setPause(p_hwsync->mediasync, pause);
        pthread_mutex_unlock(&p_hwsync->lock);
    }
    return ret;
}

bool aml_hwsync_wrap_reset(audio_hwsync_t *p_hwsync)
{
    bool ret = false;
    if (p_hwsync) {
        pthread_mutex_lock(&p_hwsync->lock);
        ret = mediasync_wrap_reset(p_hwsync->mediasync);
        pthread_mutex_unlock(&p_hwsync->lock);
    }
    return ret;
}

bool aml_hwsync_wrap_queue_audio_frame(audio_hwsync_t *p_hwsync, struct mediasync_audio_queue_info* info)
{
    bool ret = false;
    if (p_hwsync) {
        pthread_mutex_lock(&p_hwsync->lock);
        ret = mediasync_wrap_queueAudioFrame(p_hwsync->mediasync, info);
        pthread_mutex_unlock(&p_hwsync->lock);
    }
    return ret;
}

void aml_hwsync_wrap_wait_video_start(audio_hwsync_t *p_hwsync, uint32_t wait_count)
{
    bool ret = false;
    int count = 0;
    int64_t outMediaUs = -1;
    sync_mode mode = MEDIA_SYNC_MODE_MAX;

    if (!p_hwsync->mediasync) {
        return;
     }
    ret = mediasync_wrap_getSyncMode(p_hwsync->mediasync, &mode);
    if (!ret || (mode != MEDIA_SYNC_VMASTER)) {
        return;
    }

    ret = mediasync_wrap_getTrackMediaTime(p_hwsync->mediasync, &outMediaUs);
    if (!ret) {
        ALOGI("mediasync_wrap_getTrackMediaTime error");
        return;
    }
    ALOGI("start sync with video %" PRId64 "", outMediaUs);
    if (outMediaUs <= 0) {
        ALOGI("wait video start");
        while (count < wait_count) {
            usleep(20000);
            ret = mediasync_wrap_getTrackMediaTime(p_hwsync->mediasync, &outMediaUs);
            if (!ret) {
                return;
            }
            if (outMediaUs > 0) {
                break;
            }
            count++;
        }
    }
    ALOGI("video start");
    return;
}

void aml_hwsync_wrap_wait_video_drop(audio_hwsync_t *p_hwsync, uint64_t cur_pts, uint32_t wait_count)
{
    bool ret = false;
    int count = 0;
    int64_t outMediaUs = -1;
    int64_t outMediaPts = 0;
    int64_t audio_cur_pts = 0;
    sync_mode mode = MEDIA_SYNC_MODE_MAX;

    if (!p_hwsync->mediasync) {
        return;
    }
    ret = mediasync_wrap_getSyncMode(p_hwsync->mediasync, &mode);
    if (!ret) {
        return;
    }
    if (mode != MEDIA_SYNC_VMASTER) {
        AM_LOGE("not support mode %d", mode);
        return;
    }
    ret = mediasync_wrap_getTrackMediaTime(p_hwsync->mediasync, &outMediaUs);
    if (!ret) {
        return;
    }
    outMediaPts = outMediaUs / 1000LL * 90;
    audio_cur_pts = (int64_t)cur_pts;
    ALOGI("====================, now audio pts %" PRId64 " vpts  %" PRId64 " ", audio_cur_pts, outMediaPts);
    if ((audio_cur_pts - outMediaPts) > SYSTIME_CORRECTION_THRESHOLD) {
        bool ispause = false;
        bool ret = mediasync_wrap_getPause(p_hwsync->mediasync, &ispause);
        if (ret && ispause) {
            mediasync_wrap_setPause(p_hwsync->mediasync, false);
        }
        count = 0;
        while (count < wait_count) {
            ret = mediasync_wrap_getTrackMediaTime(p_hwsync->mediasync, &outMediaUs);
            if (!ret) {
                return;
            }
            outMediaPts = outMediaUs / 1000LL * 90;
            if ((audio_cur_pts - outMediaPts) <= SYSTIME_CORRECTION_THRESHOLD)
                break;
            usleep(20000);
            count++;
            ALOGI("first audio wait video %d ms,now audiopts %" PRId64 " vpts %" PRId64 " ", count * 20, audio_cur_pts, outMediaPts);
        }
    } else {
        bool ispause = false;
        bool ret = mediasync_wrap_getPause(p_hwsync->mediasync, &ispause);
        if (ret && ispause) {
            mediasync_wrap_setPause(p_hwsync->mediasync, false);
        }
    }
    mediasync_wrap_setSyncMode(p_hwsync->mediasync, MEDIA_SYNC_AMASTER);

    return;
}


void aml_hwsync_wait_video_start(audio_hwsync_t *p_hwsync)
{
    int waitcount = 0;
    int ret = -1;

    if (!p_hwsync->use_mediasync) {
        return;
    }

    waitcount = property_get_int32("vendor.media.audio.hal.waitvpts.count", 100);
    aml_hwsync_wrap_wait_video_start(p_hwsync, waitcount);
    return;
}

void aml_hwsync_wait_video_drop(audio_hwsync_t *p_hwsync, uint64_t cur_pts)
{
    int waitcount = 0;
    int ret = -1;

    if (!p_hwsync->use_mediasync) {
        return;
    }

    waitcount = property_get_int32("vendor.media.audio.hal.waitvpts.count", 100);
    aml_hwsync_wrap_wait_video_drop(p_hwsync, cur_pts, waitcount);
    return;
}


bool aml_audio_hwsync_set_time_gap_threshold(audio_hwsync_t *p_hwsync, int64_t threshold_value)
{
    int64_t value = 0;
    bool ret = false;

    ret = mediasync_wrap_getUpdateTimeThreshold(p_hwsync->mediasync, &value);
    if (ret && value != threshold_value) {
        ret = mediasync_wrap_setUpdateTimeThreshold(p_hwsync->mediasync, threshold_value);
        ALOGD("%s, ret:%d threshold value is changed from %" PRId64 " to %" PRId64 "", __func__,ret, value, threshold_value);
    } else {
        ALOGV("%s, ret:%d, threshold value is same %" PRId64 ", not to set again.", __func__, ret, value);
    }

    return ret;
}

bool aml_audio_hwsync_update_threshold(audio_hwsync_t *p_hwsync)
{
    bool ret = false;
    int64_t avsync_time_threshold_value = 0;
    struct aml_audio_device *adev = p_hwsync->aout->dev;
    /* the threshold default value is 50ms,
     * it will be changed to 100ms for drop when pass through mode.
     * this modification is for MiBox plist passthrough of NTS cases
     */
    if (adev && (AML_DIGITAL_AUDIO_MODE_BYPASS == adev->digital_audio_mode || eDolbyMS12Lib != adev->dolby_lib_type)) {
        avsync_time_threshold_value = 100*1000;
        ret = aml_audio_hwsync_set_time_gap_threshold(p_hwsync, avsync_time_threshold_value);
    } else {
        avsync_time_threshold_value = 50*1000;
        ret = aml_audio_hwsync_set_time_gap_threshold(p_hwsync, avsync_time_threshold_value);
    }
    ALOGV("%s, avsync_time_threshold_value:%" PRId64 ", update threshold finished.",
            __func__, avsync_time_threshold_value);

    return ret;
}

void aml_hwsync_wrap_is_amaster(audio_hwsync_t *p_hwsync, bool *b_amaster) {
    bool ret = false;
    sync_mode mode = MEDIA_SYNC_MODE_MAX;
    ret = mediasync_wrap_getSyncMode(p_hwsync->mediasync, &mode);
    ALOGV("%s ret =%d sync mode =%d", __func__, ret, mode);
    if (mode == MEDIA_SYNC_AMASTER) {
        *b_amaster = true;
    } else {
        *b_amaster = false;
    }
    return;
}

void aml_hwsync_wrap_set_amaster(audio_hwsync_t *p_hwsync, bool b_amster)
{
    if (p_hwsync == NULL || p_hwsync->mediasync == NULL) {
        ALOGE("%s : p_hwsync(%p) or mediasync(%p) is NULL", __func__, p_hwsync, p_hwsync ? p_hwsync->mediasync : NULL);
        return;
    }
    if (b_amster) {
        mediasync_wrap_setSyncMode(p_hwsync->mediasync, MEDIA_SYNC_AMASTER);
    } else {
        mediasync_wrap_setSyncMode(p_hwsync->mediasync, MEDIA_SYNC_VMASTER);
    }
}
