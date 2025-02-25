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

#ifndef _AUDIO_LOCKER_H_
#define _AUDIO_LOCKER_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <pthread.h>
#include <cutils/list.h>
#include "aml_alsa_mixer.h"


typedef enum {
    LOCKER_MSG_INPUT_SOURCE,
    LOCKER_MSG_INPUT_SAMPLERATE,
    LOCKER_MSG_OUTPUT_SOURCE,
    LOCKER_MSG_OUTPUT_SAMPLERATE,
    LOCKER_MSG_RESET,
    LOCKER_MSG_CNT
} LOCKER_MSG;

typedef struct {
    LOCKER_MSG msg_what;
    struct listnode list;
    int info_length;
    char info[0];
} locker_message_t;

enum locker_src {
    LOCKER_INVAL,
    LOCKER_TDM_A,
    LOCKER_TDM_B,
    LOCKER_TDM_C,
    LOCKER_TDM_D,
    LOCKER_SPDIF,
    LOCKER_SPDIF_B,
    LOCKER_EARCRX,
    LOCKER_ARCRX,
    LOCKER_SPDIFIN,
};

enum locker_state {
    LOCKER_STATE_PREPARED,
    LOCKER_STATE_RESET,
    LOCKER_STATE_RUNNING,
    LOCKER_STATE_STOPPED
};

struct locker_config {
    enum locker_src input_src;
    enum locker_src output_src;
    int duration;
    int input_samplerate;
    int output_samplerate;
};

struct locker_time_interval {
    float input_ms;
    float output_ms;
};

struct audio_locker;

int locker_get_default_config(struct locker_config *config);

struct audio_locker *locker_init(struct locker_config config, struct aml_mixer_handle *mixer_handle);

void locker_release(struct audio_locker *locker);

int locker_start(struct audio_locker *locker);

int locker_stop(struct audio_locker *locker);

int locker_get_time_interval(struct audio_locker *locker, struct locker_time_interval *interval);

int locker_sw_reset(struct audio_locker *locker);

const char *locker_msg_to_str(LOCKER_MSG msg);

int send_locker_message(struct audio_locker *locker, LOCKER_MSG msg, void *info, int info_len);

locker_message_t *get_locker_message(struct audio_locker *locker);

int remove_locker_message(struct audio_locker *locker, locker_message_t *p_msg);

int remove_all_locker_messages(struct audio_locker *locker);

int check_locker_msg(struct audio_locker *locker);

#ifdef __cplusplus
}
#endif

#endif
