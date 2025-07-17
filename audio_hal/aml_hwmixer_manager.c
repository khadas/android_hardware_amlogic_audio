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

/*
 * Hwmixer Manager
 * 1.lane source switch when device change
 * 2.volume control
 */

#define LOG_TAG "audio_hw_hal_hwmixer_mgr"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <cutils/properties.h>
#include <audio_route/audio_route.h>
#include "aml_hwmixer_manager.h"
#include "audio_hw_resource_mgr.h"
#include "audio_hw_utils.h"
#include "aml_hwmixer_handle.h"
#include "audio_hw_resource_def.h"
#include "aml_dump_debug.h"
#include "alsa_manager.h"

// internal static hwmixer manager
static struct hwmixer_manager *g_hwmix_mgr = NULL;

/* start internal function definitions */
static bool get_device_exist()
{
    if (!g_hwmix_mgr) {
        return false;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    bool status = g_hwmix_mgr->device_exist;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
    return status;
}

static void set_device_exist(bool status)
{
    if (!g_hwmix_mgr) {
        return;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    g_hwmix_mgr->device_exist = status;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
}

static bool get_switch_enable()
{
    if (!g_hwmix_mgr) {
        return false;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    bool status = g_hwmix_mgr->switch_enable;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
    return status;
}

static void set_switch_enable(bool enable)
{
    if (!g_hwmix_mgr) {
        return;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    g_hwmix_mgr->switch_enable = enable;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
}

static bool get_lane_source_switch()
{
    if (!g_hwmix_mgr) {
        return false;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    bool status = g_hwmix_mgr->lane_source_switch;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
    return status;
}

static void set_lane_source_switch(bool status)
{
    if (!g_hwmix_mgr) {
        return;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    g_hwmix_mgr->lane_source_switch = status;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
}

static bool get_main_ready()
{
    if (!g_hwmix_mgr) {
        return false;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    bool status = g_hwmix_mgr->main_ready;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
    return status;
}

static void set_main_ready(bool status)
{
    if (!g_hwmix_mgr) {
        return;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    g_hwmix_mgr->main_ready = status;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
}

static aml_audio_out_dev_type_e get_current_device()
{
    if (!g_hwmix_mgr) {
        return AML_AUDIO_OUT_DEV_TYPE_OTHER;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    aml_audio_out_dev_type_e device = g_hwmix_mgr->current_device;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
    return device;
}

static void set_current_device(aml_audio_out_dev_type_e device)
{
    if (!g_hwmix_mgr) {
        return;
    }
    pthread_mutex_lock(&g_hwmix_mgr->lock);
    g_hwmix_mgr->current_device = device;
    pthread_mutex_unlock(&g_hwmix_mgr->lock);
}

/* get hwmxier volume by kcontrol "mixer vol" */
static int get_hwmixer_volume()
{
    struct aml_audio_device *adev = aml_adev_get_handle();
    int value = -1;
    // get value from kcontrol "mixer vol"
    value = aml_mixer_ctrl_get_int(&adev->alsa_mixer, AML_MIXER_ID_HW_MIXER_VOLUME);
    AM_LOGD("hw register volume(%d)", value);

    return value;
}

/* set hwmxier volume with coefficient converted after DbToAmpl exp(dB * ln(10) / 20) */
static int set_hwmixer_volume(float value)
{
    float orig_value = value;
    if (orig_value < 0) {
        AM_LOGE("input value(%f) is invalid", orig_value);
        return -EINVAL;
    }

    struct aml_audio_device *adev = aml_adev_get_handle();
    int ret = -1;
    // register value: volume coefficient * 2^23
    int hw_value = (int)(orig_value * 0x800000);

    // set value to mixer kcontrol "mixer vol"
    ret = aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_HW_MIXER_VOLUME, hw_value);
    AM_LOGD("aml_mixer_ctrl_set_int orig_value(%f) hw_volume(%d)", orig_value, hw_value);

    return ret;
}

/* set kcontrol of lane source select of hwmixer */
static void do_hwmix_lane_source_control(aml_audio_out_dev_type_e aml_dev)
{
    AM_LOGI("device_type:%d", aml_dev);
    struct aml_audio_device *adev = aml_adev_get_handle();
    switch (aml_dev) {
        case AML_AUDIO_OUT_DEV_TYPE_SPEAKER:
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_HW_MIXER_LANE_SOURCE, AML_HWMIX_LANE_SRC_0);
            break;
        case AML_AUDIO_OUT_DEV_TYPE_SPDIF:
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_HW_MIXER_LANE_SOURCE, AML_HWMIX_LANE_SRC_1);
            break;
        case AML_AUDIO_OUT_DEV_TYPE_HEADPHONE:
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_HW_MIXER_LANE_SOURCE, AML_HWMIX_LANE_SRC_2);
            break;
        case AML_AUDIO_OUT_DEV_TYPE_OTHER:
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_HW_MIXER_LANE_SOURCE, AML_HWMIX_LANE_SRC_3);
            break;
        default:
            AM_LOGI("cur device type:%d do not need switch hwmixer lane source", aml_dev);
            break;
    }
}

/* end internal function definitions */


/* start external function definitions */

/* init hwmix manager */
int hwmixer_mgr_init(struct hwmixer_manager *hwmixer_manager) {
    AM_LOGI("enter");
    if (!hwmixer_manager) {
        return -1;
    }
    // store hwmixer manager
    g_hwmix_mgr = hwmixer_manager;
    pthread_mutex_init(&g_hwmix_mgr->lock, NULL);

    // query if hwmixer exist
    bool hwmixer_exist = aml_hwmixer_query_exist();
    set_device_exist(hwmixer_exist);
    if (!hwmixer_exist) {
        return -1; // do nothing if hwmixer not exists
    }

    //init parameters
    bool hw_switch_enable = property_get_bool(PROP_HWMIXER_SWITCH_ENABLE, false);
    set_switch_enable(hw_switch_enable);
    set_lane_source_switch(false);
    set_main_ready(false);
    set_current_device(AML_AUDIO_OUT_DEV_TYPE_SPEAKER);

    // sync hwmixer volume with speaker
    hwmixer_mgr_set_volume_by_dev_type(AML_AUDIO_OUT_DEV_TYPE_SPEAKER);

    return 0;
}

/* set device enable info to apply mixer lane source select */
int hwmixer_mgr_set_device_enable(audio_devices_t device, bool enable)
{
    AM_LOGI("enter device=%#x enable=%d", device, enable);
    if (!g_hwmix_mgr) {
        return -1;
    }

    // do nothing if hwmixer do not exist
    if (!get_device_exist()) {
        return -1;
    }

    if (!enable || !g_hwmix_mgr->switch_enable) {
        AM_LOGI("do nothing  %s = %d enable = %d", PROP_HWMIXER_SWITCH_ENABLE, g_hwmix_mgr->switch_enable, enable);
        return 0;
    }

    aml_audio_out_dev_type_e target_aml_device = AML_AUDIO_OUT_DEV_TYPE_SPEAKER;
    switch (device) {
        case AUDIO_DEVICE_OUT_SPEAKER:
            target_aml_device = AML_AUDIO_OUT_DEV_TYPE_SPEAKER;
            break;
        case AUDIO_DEVICE_OUT_HDMI_ARC:
        case AUDIO_DEVICE_OUT_SPDIF:
            target_aml_device = AML_AUDIO_OUT_DEV_TYPE_SPDIF;
            break;
        case AUDIO_DEVICE_OUT_WIRED_HEADSET:
        case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
            target_aml_device = AML_AUDIO_OUT_DEV_TYPE_HEADPHONE;
            break;
        default:
            AM_LOGI("cur device:%#x do not need switch hwmixer output device info", device);
            return 0;
    }

    aml_audio_out_dev_type_e current_aml_device = get_current_device();
    AM_LOGI("target_aml_device = %d, current_aml_device = %d",target_aml_device, current_aml_device);

    //sync info and set lane source switch flag
    if (target_aml_device != current_aml_device) {
        set_current_device(target_aml_device);
        set_lane_source_switch(true);
    }

    return 0 ;
}

/*get status of main stream */
bool hwmixer_mgr_get_main_ready()
{
    return get_main_ready();
}

/*set status of main stream */
int hwmixer_mgr_set_main_ready(bool status)
{
    AM_LOGI("status %d", status);
    if (!g_hwmix_mgr || !get_device_exist()) {
        return -1;
    }
    if (status) {
        property_set(PROP_HWMIXER_MAIN_READY, "1");
    } else {
        property_set(PROP_HWMIXER_MAIN_READY, "0");
    }
    set_main_ready(status);
    return 0;
}

/* wait sub stream stop */
int hwmixer_mgr_wait_sub_stop()
{
    bool hwmix_sub_stop = false;
    unsigned int sleep_us = 5000;
    int max_cnt = 5;
    int try_cnt = 0;
    int ret = -1;
    // wait sub stop
    while (!hwmix_sub_stop && try_cnt < max_cnt) {
        try_cnt++;
        hwmix_sub_stop = property_get_bool(PROP_HWMIXER_SUB_STOP, false);
        if (hwmix_sub_stop) {
            AM_LOGD("hwmix_sub_stop true");
            ret = 0;
            break;
        }
        usleep(sleep_us);
    }
    if (try_cnt == max_cnt) {
        AM_LOGD("timeout wait (%d) us", try_cnt * sleep_us);
    }

    return ret;
}

/* query sub stream stop status */
int hwmixer_mgr_get_sub_stop()
{
    bool hwmix_sub_stop = false;
    hwmix_sub_stop = property_get_bool(PROP_HWMIXER_SUB_STOP, false);
    if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
        AM_LOGI("%s = %d", PROP_HWMIXER_SUB_STOP, hwmix_sub_stop);
    }
    return hwmix_sub_stop;
}

/* switch output device of hwmixer */
int hwmixer_mgr_switch_outdev()
{
    if (!get_switch_enable()) {
        AM_LOGI("do nothing  %s = false", PROP_HWMIXER_SWITCH_ENABLE);
        return 0;
    }

    if (!get_lane_source_switch()) {
        AM_LOGI("do not need switch lane source");
        return 0;
    }
    AM_LOGI("apply lane according to device=%d", get_current_device());

    aml_audio_out_dev_type_e aml_dev = get_current_device();

    // set kcontrol of lane source select
    do_hwmix_lane_source_control(aml_dev);

    // set volume by aml output dev type
    hwmixer_mgr_set_volume_by_dev_type(aml_dev);

    // reset flag
    set_lane_source_switch(false);

    return 0 ;
}

/* get flag of switch output device */
bool hwmixer_mgr_get_switch_outdev_status()
{
    bool status = get_lane_source_switch();
    if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
        AM_LOGI("switch lane status = %d", status);
    }
    return status;
}

/* set flag of switch output device */
int hwmixer_mgr_set_switch_outdev_status(bool status)
{
    AM_LOGI("status = %d", status);
    set_lane_source_switch(status);
    return 0;
}

/* get volume of hwmixer */
int hwmixer_mgr_get_volume()
{
    int vol = get_hwmixer_volume();
    if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
        AM_LOGI("volume = %d", vol);
    }
    return vol;
}

/* set volume of hwmixer with aml_audio_out_dev_type_e */
int hwmixer_mgr_set_volume_by_dev_type(unsigned int device)
{
    // do nothing if device does not exist
    if (!g_hwmix_mgr || !get_device_exist()) {
        return -1;
    }

    // get sink volume
    float sink_volume = aml_get_output_volume_by_dev_type(device);
    // update sink volume to hwmixer handle
    aml_hwmixer_set_sink_volume(sink_volume);

    // get source volume
    float src_volume = aml_hwmixer_get_src_volume();
    // calculate final volume
    float final_volume = src_volume * sink_volume;
    AM_LOGI("src_volume = %f, sink_volume = %f, final_volume = %f",
             src_volume, sink_volume, final_volume);

    // set volume to hwmixer
    set_hwmixer_volume(final_volume);
    return 0;
}

/* sync volume of hwmixer by OUT_PORT */
int hwmixer_mgr_sync_volume_by_port(unsigned int outport)
{
    // do nothing if device does not exist
    if (!g_hwmix_mgr || !get_device_exist()) {
        return -1;
    }
    aml_audio_out_dev_type_e device = AML_AUDIO_OUT_DEV_TYPE_SPEAKER;
    switch (outport) {
        case OUTPORT_SPEAKER:
            device = AML_AUDIO_OUT_DEV_TYPE_SPEAKER;
            break;
        case OUTPORT_HDMI_ARC:
        case OUTPORT_SPDIF:
            device = AML_AUDIO_OUT_DEV_TYPE_SPDIF;
            break;
        case OUTPORT_HEADPHONE:
            device = AML_AUDIO_OUT_DEV_TYPE_HEADPHONE;
            break;
        default:
            AM_LOGI("cur port:%d do not need sync hwmixer volume", outport);
            return 0;
    }

    // get sink volume
    float sink_volume = aml_get_output_volume_by_dev_type(device);
    // update sink volume to hwmixer handle
    aml_hwmixer_set_sink_volume(sink_volume);

    // get source volume
    float src_volume = aml_hwmixer_get_src_volume();
    // calculate final volume
    float final_volume = src_volume * sink_volume;
    AM_LOGI("src_volume = %f, sink_volume = %f, final_volume = %f",
             src_volume, sink_volume, final_volume);

    // set volume to hwmixer
    set_hwmixer_volume(final_volume);
    return 0;
}

/* end external function definitions */
