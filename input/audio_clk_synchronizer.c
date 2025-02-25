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

#define LOG_TAG "audio_clk_synchronizer"
// #define LOG_NDEBUG 0

#include <cutils/log.h>
#include <errno.h>
#include <math.h>
#include <audio_locker.h>

#include "aml_alsa_mixer.h"
#include "audio_clk_synchronizer.h"
#include "aml_malloc_debug.h"

#define AUDIO_PLL_PPM_TUNING_REF_VALUE   (1000)
int audio_clk_synchronizer_tuning_output(struct audio_clk_synchronizer *clk_sync, int devi)
{
    int val = devi;

    if (clk_sync == NULL) {
        ALOGE("%s(), NULL pointer line: %d", __func__, __LINE__);
        return -EINVAL;
    }

    ALOGD("%s(), deviation: %d", __func__, val);
    aml_mixer_ctrl_set_int(clk_sync->mixer_handle, AML_MIXER_ID_CHANGE_I2S_PLL_PPM, AUDIO_PLL_PPM_TUNING_REF_VALUE + val);

    return 0;
}

int audio_clk_synchronizer_clk_recover(struct audio_clk_synchronizer *clk_sync)
{
    if (clk_sync == NULL) {
        ALOGE("%s(), NULL pointer line: %d", __func__, __LINE__);
        return -EINVAL;
    }
    return audio_clk_synchronizer_tuning_output(clk_sync, 0);
}

int audio_clk_synchronizer_processing(struct audio_clk_synchronizer *clk_sync)
{
    struct locker_time_interval interval;
    struct pid_controller *pid = NULL;
    struct timespec ts;
    float err = 0;
    int ret = 0;

    if (clk_sync == NULL) {
        ALOGE("%s(), NULL pointer line: %d", __func__, __LINE__);
        return -EINVAL;
    }

    check_locker_msg(clk_sync->locker);

    clock_gettime(CLOCK_MONOTONIC, &ts);
    /* processing once per second */
    if (ts.tv_sec > clk_sync->last_ts.tv_sec) {
        ret = locker_get_time_interval(clk_sync->locker, &interval);
        if (ret < 0) {
            audio_clk_synchronizer_reset(clk_sync);
            ALOGE("%s(), get locker time fail or overflow: %d", __func__, ret);
            goto exit;
        }
        err = interval.input_ms - interval.output_ms;
        if (fabsf(err) > 20.0) {
            ALOGE("%s(), get locker time interval abnormal: %fms", __func__, err);
            ret = -EINVAL;
            goto exit;
        }

        pid = &clk_sync->pid;
        ret = pid_controller_calc(pid, err);
        if (ret == 0)
            audio_clk_synchronizer_tuning_output(clk_sync, pid->output);
    }

exit:
    clk_sync->last_ts = ts;
    return ret;
}

static int audio_clk_synchronizer_start(struct audio_clk_synchronizer *clk_sync)
{
    struct timespec ts;
    int ret = 0;

    if (clk_sync == NULL || clk_sync->locker == NULL) {
        ALOGE("%s(), NULL pointer line: %d", __func__, __LINE__);
        return -EINVAL;
    }

    ret = locker_start(clk_sync->locker);
    if (ret == 0) {
        clock_gettime(CLOCK_MONOTONIC, &ts);
        clk_sync->last_ts = ts;
    }

    return ret;
}

int audio_clk_synchronizer_set_input_samplerate(struct audio_clk_synchronizer *clk_sync, int samplerate)
{
    if (clk_sync == NULL || clk_sync->locker == NULL) {
        ALOGE("%s(), NULL pointer line: %d", __func__, __LINE__);
        return -EINVAL;
    }

    pid_controller_reset(&clk_sync->pid);
    return send_locker_message(clk_sync->locker, LOCKER_MSG_INPUT_SAMPLERATE, &samplerate, sizeof(int));
}

int audio_clk_synchronizer_reset(struct audio_clk_synchronizer *clk_sync)
{
    if (clk_sync == NULL || clk_sync->locker == NULL) {
        ALOGE("%s(), NULL pointer line: %d", __func__, __LINE__);
        return -EINVAL;
    }

    pid_controller_reset(&clk_sync->pid);
    return send_locker_message(clk_sync->locker, LOCKER_MSG_RESET, NULL, 0);
}

struct audio_clk_synchronizer *audio_clk_synchronizer_init_start(struct aml_mixer_handle *mixer_handle, enum locker_input_type input_type)
{
    struct locker_config config;
    struct audio_clk_synchronizer *clk_sync = NULL;
    int ret = 0;

    ALOGD("%s(), input type %d", __func__, input_type);
    if (!is_clk_synchronizer_input_type_valid(input_type)) {
        ALOGE("invalid locker input type: %d", input_type);
        return NULL;
    }

    // TODO: support more input type: HDMIRX, EARC, SPDIF
    if (input_type != LOCKER_INPUT_ARC) {
        ALOGW("%s(), input type %d not supported yet", __func__, input_type);
        return NULL;
    }

    clk_sync = aml_audio_calloc(1, sizeof(struct audio_clk_synchronizer));
    if (clk_sync == NULL) {
        ALOGE("audio clk synchronizer init fail, no enough memory");
        return NULL;
    }
    locker_get_default_config(&config);
    if (input_type == LOCKER_INPUT_EARC) {
        config.input_src = LOCKER_EARCRX;
    } else if (input_type == LOCKER_INPUT_ARC) {
        config.input_src = LOCKER_ARCRX;
    }

    clk_sync->locker = locker_init(config, mixer_handle);
    if (clk_sync->locker == NULL) {
        ALOGE("locker init fail, no enough memory");
        aml_audio_free(clk_sync);
        clk_sync = NULL;
    }

    clk_sync->mixer_handle = mixer_handle;
    pid_controller_init(&clk_sync->pid, 20, 0.5, 0, 100, 1000);
    ret = audio_clk_synchronizer_start(clk_sync);
    if (ret) {
        goto err;
    }
    ALOGD("%s(), done", __func__);
    return clk_sync;

err:
    audio_clk_synchronizer_release(clk_sync);
    return NULL;
}

void audio_clk_synchronizer_release(struct audio_clk_synchronizer *clk_sync)
{
    if (clk_sync == NULL || clk_sync->locker == NULL) {
        ALOGE("NULL pointer: clk_sync(%p), locker(%p)", clk_sync, clk_sync->locker);
        return;
    }

    remove_all_locker_messages(clk_sync->locker);
    locker_stop(clk_sync->locker);
    locker_release(clk_sync->locker);

    aml_audio_free(clk_sync->locker);
    aml_audio_free(clk_sync);
    ALOGD("%s(), done", __func__);

    return;
}

bool is_clk_synchronizer_input_type_valid(enum locker_input_type type)
{
    return (type > LOCKER_INPUT_INVALID) && (type < LOCKER_INPUT_CNT);
}

