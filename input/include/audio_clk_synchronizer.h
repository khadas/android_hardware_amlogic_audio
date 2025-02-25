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

#ifndef __AUDIO_CLK_SYNCHRONIZER_H__
#define __AUDIO_CLK_SYNCHRONIZER_H__

#include <time.h>
#include <pid_controller.h>

struct audio_clk_synchronizer {
    struct audio_locker *locker;
    struct pid_controller pid;
    int drift_value_ms;
    int tuning_val_ppm;
    int tune_handle;
    int out_clk_mixer_ID;
    struct timespec last_ts;
    struct aml_mixer_handle *mixer_handle;
};

enum locker_input_type {
    LOCKER_INPUT_INVALID = 0,
    LOCKER_INPUT_ARC,
    LOCKER_INPUT_EARC,
    LOCKER_INPUT_CNT
};

int audio_clk_synchronizer_processing(struct audio_clk_synchronizer *clk_sync);
int audio_clk_synchronizer_set_input_samplerate(struct audio_clk_synchronizer *clk_sync, int samplerate);
int audio_clk_synchronizer_reset(struct audio_clk_synchronizer *clk_sync);
int audio_clk_synchronizer_tuning_output(struct audio_clk_synchronizer *clk_sync, int devi);
struct audio_clk_synchronizer *audio_clk_synchronizer_init_start(struct aml_mixer_handle *mixer_handle, enum locker_input_type input_type);
void audio_clk_synchronizer_release(struct audio_clk_synchronizer *clk_sync);
bool is_clk_synchronizer_input_type_valid(enum locker_input_type type);

#endif
