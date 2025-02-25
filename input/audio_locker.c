/*
 * Copyright (C) 2024 Amlogic Corporation.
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

#define LOG_TAG "audio_hw_locker"

#include <cutils/log.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "audio_locker.h"
#include "aml_malloc_debug.h"

struct audio_locker_clk_cnt {
    unsigned int input_cnt;
    unsigned int output_cnt;
};

struct audio_locker {
    struct locker_config config;
    struct audio_locker_clk_cnt clk_cnt;
    struct aml_mixer_handle *mixer_handle;

    struct listnode msg_list;
    pthread_mutex_t msg_lock;
    bool prepared;
    enum locker_state state;
};

int locker_get_default_config(struct locker_config *config)
{
    if (config == NULL)
        return -EINVAL;

    config->duration = 1;
    config->input_samplerate = 48000;
    config->input_src = LOCKER_ARCRX;

    config->output_samplerate = 48000;
    config->output_src = LOCKER_TDM_B;

    return 0;
}

static enum locker_state locker_get_state(struct audio_locker *locker)
{
    return locker->state;
}

static int locker_set_state(struct audio_locker *locker, enum locker_state state)
{
    locker->state = state;
    return 0;
}

int locker_sw_reset(struct audio_locker *locker)
{
    aml_mixer_ctrl_set_int(locker->mixer_handle, AML_MIXER_ID_AUDIO_LOCKER_RESET, 1);
    ALOGD("%s(): sw reset deviation", __func__);
    locker->prepared = true;
    locker->clk_cnt.input_cnt = 0;
    locker->clk_cnt.output_cnt = 0;
    locker_set_state(locker, LOCKER_STATE_RESET);

    return 0;
}

struct audio_locker *locker_init(struct locker_config config, struct aml_mixer_handle *mixer_handle)
{
    struct audio_locker *locker = NULL;

    if (mixer_handle == NULL) {
        ALOGE("%s(), NULL mixer handle.", __func__);
        return NULL;
    }

    ALOGD("%s()", __func__);
    locker = aml_audio_calloc(1, sizeof(struct audio_locker));
    if (locker == NULL) {
        ALOGE("%s(), NO memory line: %d", __func__, __LINE__);
        return NULL;
    }

    locker->config = config;
    locker->mixer_handle = mixer_handle;
    locker->state = LOCKER_STATE_STOPPED;

    list_init(&locker->msg_list);
    pthread_mutex_init(&locker->msg_lock, NULL);

    return locker;
}

void locker_release(struct audio_locker *locker)
{
    if (locker)
        aml_audio_free(locker);

    return;
}

int locker_stop(struct audio_locker *locker)
{
    if (locker == NULL) {
        ALOGE("%s(), NULL locker handle.", __func__);
        return -EINVAL;
    }

    aml_mixer_ctrl_set_int(locker->mixer_handle, AML_MIXER_ID_AUDIO_LOCKER_ENABLE, 0);
    locker->state = LOCKER_STATE_STOPPED;

    return 0;
}

int locker_start(struct audio_locker *locker)
{
    struct locker_config *config = &locker->config;
    struct aml_mixer_handle *mixer_handle = locker->mixer_handle;

    if (config == NULL || mixer_handle == NULL) {
        ALOGE("%s(), NULL pointer line %d.", __func__, __LINE__);
        return -EINVAL;
    }

    ALOGD("%s()", __func__);
    aml_mixer_ctrl_set_int(mixer_handle, AML_MIXER_ID_AUDIO_LOCKER_IN_SOURCE, config->input_src);
    aml_mixer_ctrl_set_int(mixer_handle, AML_MIXER_ID_AUDIO_LOCKER_OUT_SOURCE, config->output_src);
    aml_mixer_ctrl_set_int(mixer_handle, AML_MIXER_ID_AUDIO_LOCKER_DURATION, config->duration);
    aml_mixer_ctrl_set_int(mixer_handle, AML_MIXER_ID_AUDIO_LOCKER_ENABLE, 1);
    locker->state = LOCKER_STATE_PREPARED;

    return 0;
}

int locker_get_time_interval(struct audio_locker *locker, struct locker_time_interval *interval)
{
    struct audio_locker_clk_cnt *cnt = &locker->clk_cnt;
    struct audio_locker_clk_cnt new_cnt;
    double in_cnt, out_cnt;
    int overflow = 0;
    int ret = 0;

    if (locker == NULL) {
        ALOGE("%s(), NULL locker handle.", __func__);
        return -EINVAL;
    }

    if (!locker->prepared) {
        ALOGE("%s(), locker is not prepared.", __func__);
        return -EINVAL;
    }
    ret = aml_mixer_ctrl_get_array(locker->mixer_handle, AML_MIXER_ID_AUDIO_LOCKER_CLOCK_COUNT, &new_cnt, 8);
    if (ret) {
        ALOGE("%s(), audio locker mixer control get count fail", __func__);
        return ret;
    }
    if (new_cnt.output_cnt == 0) {
        ALOGE("%s(), out cnt zero", __func__);
        return -EINVAL;
    }

    if (new_cnt.input_cnt < cnt->input_cnt || new_cnt.output_cnt < cnt->output_cnt) {
        ALOGE("%s(), input/output counter overflow", __func__);
        overflow = 1;
    }

    cnt->input_cnt = new_cnt.input_cnt;
    cnt->output_cnt = new_cnt.output_cnt;
    in_cnt = new_cnt.input_cnt;
    out_cnt = new_cnt.output_cnt;

    interval->input_ms = in_cnt * 1000 / locker->config.input_samplerate;
    interval->output_ms = out_cnt * 1000 / locker->config.output_samplerate;

    if (overflow)
        return -EINVAL;

    ALOGD("%s(), in rate: %d, in cnt %d out rate: %d, out cnt %d\n",
        __func__, locker->config.input_samplerate, cnt->input_cnt, locker->config.output_samplerate, cnt->output_cnt);
    ALOGD("%s(), in_duration_ms: %f, out_duration_ms: %f\n",
        __func__, interval->input_ms, interval->output_ms);
    return 0;
}

const char *str_locker_msg[LOCKER_MSG_CNT] = {
    "LOCKER_MSG_INPUT_SOURCE",
    "LOCKER_MSG_INPUT_SAMPLERATE",
    "LOCKER_MSG_OUTPUT_SOURCE",
    "LOCKER_MSG_OUTPUT_SAMPLERATE",
    "LOCKER_MSG_RESET"
};

const char *locker_msg_to_str(LOCKER_MSG msg)
{
    return str_locker_msg[msg];
}

int send_locker_message(struct audio_locker *locker, LOCKER_MSG msg, void *info, int info_len)
{
    locker_message_t *p_msg = aml_audio_calloc(1, sizeof(locker_message_t) + info_len);
    int ret = 0;

    if (locker == NULL) {
        ALOGE("%s(), NULL locker handle.", __func__);
        return -EINVAL;
    }

    if (p_msg == NULL) {
        ALOGE("%s(), NO memory line: %d", __func__, __LINE__);
        return -ENOMEM;
    }

    p_msg->msg_what = msg;
    if (info_len > 0 && info != NULL) {
        p_msg->info_length = info_len;
        memcpy(p_msg->info, info, info_len);
    }
    pthread_mutex_lock(&locker->msg_lock);
    list_add_tail(&locker->msg_list, &p_msg->list);
    pthread_mutex_unlock(&locker->msg_lock);

    return 0;
}

locker_message_t *get_locker_message(struct audio_locker *locker)
{
    locker_message_t *p_msg = NULL;
    struct listnode *item = NULL;

    if (locker == NULL) {
        ALOGE("%s(), NULL locker handle.", __func__);
        return NULL;
    }

    pthread_mutex_lock(&locker->msg_lock);
    if (!list_empty(&locker->msg_list)) {
        item = list_head(&locker->msg_list);
        p_msg = node_to_item(item, locker_message_t, list);
    }
    pthread_mutex_unlock(&locker->msg_lock);

    return p_msg;
}

int remove_locker_message(struct audio_locker *locker, locker_message_t *p_msg)
{
    if (locker == NULL) {
        ALOGE("%s(), NULL locker handle.", __func__);
        return -EINVAL;
    }

    pthread_mutex_lock(&locker->msg_lock);
    list_remove(&p_msg->list);
    pthread_mutex_unlock(&locker->msg_lock);
    aml_audio_free(p_msg);

    return 0;
}

int remove_all_locker_messages(struct audio_locker *locker)
{
    locker_message_t *p_msg = NULL;
    struct listnode *node = NULL, *n = NULL;

    if (locker == NULL) {
        ALOGE("%s(), NULL locker handle.", __func__);
        return -EINVAL;
    }

    pthread_mutex_lock(&locker->msg_lock);
    list_for_each_safe(node, n, &locker->msg_list) {
        p_msg = node_to_item(node, locker_message_t, list);
        ALOGI("msg what %s", locker_msg_to_str(p_msg->msg_what));
        list_remove(&p_msg->list);
        aml_audio_free(p_msg);
    }
    pthread_mutex_unlock(&locker->msg_lock);
    return 0;
}

int check_locker_msg(struct audio_locker *locker)
{
    locker_message_t *msg = NULL;

    if (locker == NULL) {
        ALOGE("%s(), NULL locker handle.", __func__);
        return -EINVAL;
    }

    msg = get_locker_message(locker);
    if (msg) {
        ALOGD("msg: %s", locker_msg_to_str(msg->msg_what));
        switch (msg->msg_what) {
        case LOCKER_MSG_INPUT_SOURCE:
            break;
        case LOCKER_MSG_INPUT_SAMPLERATE:
            memcpy(&locker->config.input_samplerate, msg->info, msg->info_length);
            locker_set_state(locker, LOCKER_STATE_PREPARED);
            ALOGD("input new samplerate: %d", locker->config.input_samplerate);
            break;
        case LOCKER_MSG_OUTPUT_SOURCE:
            break;
        case LOCKER_MSG_OUTPUT_SAMPLERATE:
            memcpy(&locker->config.output_samplerate, msg->info, msg->info_length);
            ALOGD("output samplerate: %d", locker->config.output_samplerate);
            break;
        case LOCKER_MSG_RESET:
            locker_sw_reset(locker);
            break;
        default:
            ALOGE("not support");
        }

        remove_locker_message(locker, msg);
    }

    return 0;
}

