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

#define LOG_TAG "audio_hw_hal_ffv"

#include <time.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>

#include <dlfcn.h>
#include "audio_hw_dsp.h"
#include "audio_hw_ffv.h"
#include "audio_hw_utils.h"
#include <cutils/properties.h>

#if defined(__LP64__)
#define SOUND_TRIGGER_HAL_LIBRARY_PATH  "/vendor/lib64/hw/sound_trigger.primary.amlogic.so"
#else
#define SOUND_TRIGGER_HAL_LIBRARY_PATH    "/vendor/lib/hw/sound_trigger.primary.amlogic.so"
#endif

#define SYS_SHUTDOWN_REQUESTED  "sys.shutdown.requested"
#define SHUTDOWN_TRUE           "0userrequested"
int sound_trigger_open(struct aml_stream_in *in, unsigned int port, unsigned int card)
{
    struct aml_audio_device *adev = in->dev;
    int ret;

    unsigned int alsa_device = alsa_device_update_pcm_index_dsp(port, CAPTURE);
    ret = send_pcm_open_config_dsp(card, alsa_device, PCM_IN | PCM_NONBLOCK, &in->config);
    if (ret) {
        ALOGE("%s: send pcm open config fail", __func__);
        return -EIO;
    }
    if (!adev->dsp_ffv->sound_trigger_open_for_streaming) {
        ALOGE("%s: No handle to sound trigger HAL", __func__);
        return -EIO;
    }
    in->pcm = NULL;
    in->dsp_ffv_in_t->sound_trigger_handle =
            adev->dsp_ffv->sound_trigger_open_for_streaming();
    if (in->dsp_ffv_in_t->sound_trigger_handle <= 0) {
        ALOGE("%s: Failed to open DSP for streaming", __func__);
        return -EIO;
    }
    ALOGV("Opened DSP successfully");
    return 0;
}

int sound_trigger_close(struct aml_stream_in *in)
{
    struct aml_audio_device *adev = in->dev;
    if (!adev->dsp_ffv->sound_trigger_close_for_streaming) {
        ALOGE("%s: No handle to sound trigger HAL", __func__);
        return -EIO;
    }
    adev->dsp_ffv->sound_trigger_close_for_streaming(in->dsp_ffv_in_t->sound_trigger_handle);
    in->dsp_ffv_in_t->sound_trigger_handle = 0;
    return 0;
}

/**
 * @brief Open suspend_mode node
 * @param adev Pointer to aml audio device context
 */
static void open_suspend_mode(struct aml_audio_device *adev)
{
    adev->dsp_ffv->suspend_mode_fd = open("/sys/class/meson_pm/suspend_mode", O_RDWR);
    if (adev->dsp_ffv->suspend_mode_fd < 0) {
        ALOGE("%s suspend_mode open failed fd = %d", __func__, adev->dsp_ffv->suspend_mode_fd);
    }
}

/**
 * @brief Set suspend_mode node
 * @param adev Pointer to aml audio device context
 * @param val Suspend mode value: 0 = resume, 1 = suspend
 */
static void set_suspend_mode(struct aml_audio_device *adev, int val)
{
    char val_char;

    if (adev && adev->dsp_ffv->suspend_mode_fd < 0) {
        ALOGE("%s: suspend_mode file not opened", __func__);
        return;
    }

    val_char = (val == 0) ? '0' : '1';
    adev->dsp_ffv->suspend_mode_size = write(adev->dsp_ffv->suspend_mode_fd, &val_char, sizeof(val_char));

    if (adev->dsp_ffv->suspend_mode_size != sizeof(val_char)) {
        ALOGE("%s: suspend_mode write failed, expected %zu bytes, got %d",
              __func__, sizeof(val_char), adev->dsp_ffv->suspend_mode_size);
    }
}

/**
 * @brief Read system shutdown property status
 * @return 1 = sys.shutdown.requested, 0 = not requested, negative = read error
 */
static int get_shut_down_property(void)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = -1;

    ret = property_get(SYS_SHUTDOWN_REQUESTED, buf, NULL);
    if (ret > 0) {
        if (strcmp(buf, SHUTDOWN_TRUE) == 0) {
            ALOGI("%s: shutdown requested", __func__);
            return 1;
        }
        return 0;
    }

    return ret;
}

int sound_trigger_to_suspend(struct aml_stream_in *in)
{
    struct aml_audio_device *adev = in->dev;
    int ret;

    ret = get_shut_down_property();
    if (ret == 1)
        set_sound_trigger_cmd(SOUND_TRIGGER_CLOSE_DEVICE);

    ALOGI("%s cmd=%d", __func__, get_sound_trigger_cmd());
    if ((get_sound_trigger_cmd() == SOUND_TRIGGER_CLOSE_DEVICE) && (in->device & AUDIO_DEVICE_IN_BUILTIN_MIC)) {
        ret = sound_trigger_close(in);
        if (ret != 0)
            return ret;

        set_suspend_mode(in->dev, 0);
        return 0;
    }
    if ((in->dsp_ffv_in_t->sound_trigger_handle > 0) && (in->device & AUDIO_DEVICE_IN_BUILTIN_MIC)) {
        set_suspend_mode(in->dev, 1);
        send_ffv_suspend_status(in->dsp_ffv_in_t->sound_trigger_handle, true);
        set_sound_trigger_cmd(SOUND_TRIGGER_DEFAULT);
    }
    return 0;
}

ssize_t in_read_from_fetch_buf(struct audio_stream_in *stream, void* buffer, size_t bytes)
{
    struct aml_stream_in *in = (struct aml_stream_in *)stream;
    struct aml_audio_device *adev = in->dev;
    if (get_sound_trigger_cmd() == SOUND_TRIGGER_WAKEUP_KEYWORD) {
        if (in->dsp_ffv_in_t->fetch_buffer == NULL) {
            in->dsp_ffv_in_t->fetch_size = in->config.rate * (pcm_format_to_bits(in->config.format) >> 3) * in->config.channels * 2;
            in->dsp_ffv_in_t->fetch_buffer = aml_audio_malloc(in->dsp_ffv_in_t->fetch_size);
            in->dsp_ffv_in_t->fetch_size = fetch_suspend_data_from_dsp(in->dsp_ffv_in_t->fetch_buffer);
            in->dsp_ffv_in_t->fetched_size = 0;
        }
        ssize_t rd = MIN(bytes, in->dsp_ffv_in_t->fetch_size);
        if (rd < 0 || rd > bytes) {
            AM_LOGE("%s invalid rd value: %zd", __func__, rd);
            rd = 0;
        }

        memcpy(buffer, (void*)((char *)in->dsp_ffv_in_t->fetch_buffer + in->dsp_ffv_in_t->fetched_size), rd);
        if (getprop_bool("vendor.media.audiohal.indump")) {
            aml_dump_audio_bitstreams("/data/audio/fetch_buffer.raw", buffer, rd);
        }
        if (rd > 0) {
            in->frames_read += rd / (pcm_format_to_bits(in->config.format) >> 3) * in->config.channels;
        }
        in->dsp_ffv_in_t->fetched_size += rd;
        in->dsp_ffv_in_t->fetch_size -= rd;
        if (in->dsp_ffv_in_t->fetch_size == 0) {
            set_sound_trigger_cmd(SOUND_TRIGGER_DEFAULT);
            aml_audio_free(in->dsp_ffv_in_t->fetch_buffer);
            in->dsp_ffv_in_t->fetch_buffer = NULL;
        }
        return rd;
    }

    return 0;
}

int sound_trigger_read(struct aml_stream_in *in, void* buffer, size_t bytes)
{
    int ret;
    struct aml_audio_device *adev = in->dev;
    if (!adev->dsp_ffv->sound_trigger_read_samples) {
        ALOGE("%s: No handle to sound trigger HAL", __func__);
        return -EIO;
    }
    ret = adev->dsp_ffv->sound_trigger_read_samples(in->dsp_ffv_in_t->sound_trigger_handle, buffer, bytes);
    if (ret <= 0) {
        ALOGE("fail to read ret=%d\n", ret);
    }
    return ret;
}

void dsp_ffv_stream_init(struct aml_stream_in *in)
{
    struct aml_audio_device *adev = in->dev;
    if (adev->dsp_ffv->suspend_mode_fd < 0)
        open_suspend_mode(adev);

    in->dsp_ffv_in_t = aml_audio_calloc(1, sizeof(struct dsp_ffv_in));
    in->dsp_ffv_in_t->fetch_buffer = NULL;
    in->dsp_ffv_in_t->sound_trigger_handle = 0;
}

void dsp_ffv_stream_deinit(struct aml_stream_in *in)
{
    if (in->dsp_ffv_in_t)
        aml_audio_free(in->dsp_ffv_in_t);
}

void dsp_ffv_dev_init(struct aml_audio_device *adev)
{
    adev->dsp_ffv = aml_audio_calloc(1, sizeof(struct dsp_ffv_dev));
    adev->dsp_ffv->suspend_mode_fd = open("/sys/class/meson_pm/suspend_mode", O_RDWR);
    if (adev->dsp_ffv->suspend_mode_fd < 0) {
        ALOGW("%s suspend_mode open failed fd = %d, try later", __func__, adev->dsp_ffv->suspend_mode_fd);
    }

    if (access(SOUND_TRIGGER_HAL_LIBRARY_PATH, R_OK) == 0) {
        adev->dsp_ffv->sound_trigger_lib = dlopen(SOUND_TRIGGER_HAL_LIBRARY_PATH,
                                         RTLD_NOW);
        if (adev->dsp_ffv->sound_trigger_lib == NULL) {
            ALOGE("%s: DLOPEN failed for %s", __func__,
                  SOUND_TRIGGER_HAL_LIBRARY_PATH);
        } else {
            ALOGD("%s: DLOPEN successful for %s", __func__,
                  SOUND_TRIGGER_HAL_LIBRARY_PATH);
            adev->dsp_ffv->sound_trigger_open_for_streaming =
                    (int (*)(void))dlsym(adev->dsp_ffv->sound_trigger_lib,
                                         "sound_trigger_open_for_streaming");
            adev->dsp_ffv->sound_trigger_read_samples =
                    (size_t (*)(int, void *, size_t))dlsym(
                            adev->dsp_ffv->sound_trigger_lib,
                            "sound_trigger_read_samples");
            adev->dsp_ffv->sound_trigger_close_for_streaming =
                        (int (*)(int))dlsym(
                                adev->dsp_ffv->sound_trigger_lib,
                                "sound_trigger_close_for_streaming");
            if (!adev->dsp_ffv->sound_trigger_open_for_streaming ||
                !adev->dsp_ffv->sound_trigger_read_samples ||
                !adev->dsp_ffv->sound_trigger_close_for_streaming) {
                ALOGE("%s: Error grabbing functions in %s", __func__,
                      SOUND_TRIGGER_HAL_LIBRARY_PATH);
                adev->dsp_ffv->sound_trigger_open_for_streaming = 0;
                adev->dsp_ffv->sound_trigger_read_samples = 0;
                adev->dsp_ffv->sound_trigger_close_for_streaming = 0;
            }
        }
    } else {
        ALOGE("%s: there is no SoundTrigger lib %s", __func__,
              SOUND_TRIGGER_HAL_LIBRARY_PATH);
    }
}

void dsp_ffv_dev_deinit(struct aml_audio_device *adev)
{
    if (adev->dsp_ffv->suspend_mode_fd >= 0)
        close(adev->dsp_ffv->suspend_mode_fd);
    adev->dsp_ffv->suspend_mode_fd = -1;

    if (adev->dsp_ffv->sound_trigger_lib != NULL)
        dlclose(adev->dsp_ffv->sound_trigger_lib);
    adev->dsp_ffv->sound_trigger_lib = NULL;

    if (adev->dsp_ffv)
        aml_audio_free(adev->dsp_ffv);
    adev->dsp_ffv = NULL;
}

void get_vwe_wakeup_event(void)
{
    ALOGI("%s", __func__);
    callback_wakeup_event();
    set_sound_trigger_cmd(SOUND_TRIGGER_WAKEUP_KEYWORD);
}

