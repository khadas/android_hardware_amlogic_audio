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

#define AML_LOG_TAG "audio_hw_utils_bt_plc_wrapper"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <cutils/list.h>
#include <cutils/log.h>
#include "aml_bt_plc_wrapper.h"
#include "aml_malloc_debug.h"
#include "aml_dump_debug.h"

void plc_bt_init(struct aml_bt_plc *bt_plc, size_t bytes, int fraction_ch)
{
    if (bt_plc == NULL) {
        AM_LOGE("bt_plc is NULL\n");
        return;
    }
    int buf_size = bytes * 3 * fraction_ch;
    bt_plc->window_buffer = aml_audio_calloc(1, buf_size);
    if (bt_plc->window_buffer == NULL) {
        AM_LOGE("window_buffer is NULL\n");
        return;
    }
    bt_plc->plc_extra_read_times = 0;
    bt_plc->global_sample_count = 0;
    bt_plc->valid_cur = 0;
    bt_plc->valid_f1 = 0;
    bt_plc->fraction_ch = fraction_ch;
    memset(&bt_plc->plc_state, 0, sizeof(adaptive_state_t));
    AM_LOGI("calloc buf %d\n", buf_size);
}

void plc_bt_deinit(struct aml_bt_plc *bt_plc)
{
    if (bt_plc && bt_plc->window_buffer) {
        aml_audio_free(bt_plc->window_buffer);
        bt_plc->window_buffer = NULL;
    }
}

void plc_process(struct aml_bt_plc *bt_plc, void* buffer, size_t bytes, size_t frame_size)
{
    if (bt_plc == NULL || bt_plc->window_buffer == NULL) {
        AM_LOGE("bt_plc or window_buffer is NULL\n");
        return;
    }
    size_t frames = bytes / frame_size;

    if (bt_plc->plc_extra_read_times < 1) {
        AM_LOGI("plc_extra_read_times %d\n", bt_plc->plc_extra_read_times);
        memcpy(bt_plc->window_buffer + frames, buffer, bt_plc->valid_cur * sizeof(int16_t));
        bt_plc->plc_extra_read_times++;
        bt_plc->valid_his = frames;
        bt_plc->valid_cur = frames;
        bt_plc->valid_f1 = frames;
        memset(buffer, 0, bt_plc->valid_his * sizeof(int16_t));
        return;
    }

    if (frames != bt_plc->valid_cur) {
        bt_plc->window_buffer = aml_audio_realloc(bt_plc->window_buffer, bytes * 3 * bt_plc->fraction_ch);
        if (!bt_plc->window_buffer) {
            AM_LOGE("malloc fail");
            return;
        }
        AM_LOGI("valid_cur: %d valid_f1: %d\n", bt_plc->valid_cur, bt_plc->valid_f1);
        bt_plc->valid_f1 = frames;
    }
    memcpy(bt_plc->window_buffer + bt_plc->valid_his + bt_plc->valid_cur, buffer, bt_plc->valid_f1 * sizeof(int16_t));

    int current_start_idx = bt_plc->valid_his;
    for (int i = 0; i < frames; i++) {
        int idx = current_start_idx + i;
        short val = bt_plc->window_buffer[idx];
        // Check if value exceeds threshold (Positive or Negative)
        if (val >= ABNORMAL_THRESHOLD || val <= -ABNORMAL_THRESHOLD) {
            // Found abnormal sample at 'idx'
            // Strategy: Recover 4 samples starting from 'idx - 1'
            int fix_start = idx - 1;
            int fix_len = 4;
            cubic_spline_interpolation_fixed(bt_plc->window_buffer + bt_plc->valid_his, fix_start, fix_len);
            if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
                AM_LOGI("Fixed abnormal value %d at sample %ld\n", val, bt_plc->global_sample_count + i);
            }
            i += 3;
        }
    }
    // Anti-glitch completed.

    if (get_debug_value(AML_DUMP_AUDIOHAL_IN)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/alsa_read_anti-glitch.raw",
            bt_plc->window_buffer + bt_plc->valid_his, bt_plc->valid_cur * sizeof(int16_t));
    }

    // Current window_buffer layout: [History | Current | Future1]
    long current_frame_start_global = bt_plc->global_sample_count;
    // Check whether there is a packet loss starting point within the Current frame.
    int loss_len = 0;
    bt_plc->valid_f1 = frames;
    int rel_offset = get_loss_offset_in_frame_adaptive_dynamic(bt_plc->window_buffer + bt_plc->valid_his, frames, bt_plc->window_buffer[bt_plc->valid_his - frame_size], &loss_len,&bt_plc->plc_state);
    if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
        AM_LOGI("valid_cur %d loss_len %d current_frame_start_global\n", bt_plc->valid_cur, loss_len);
        AM_LOGI("Current frame start sample: %ld, rel_offset: %d", current_frame_start_global, rel_offset);
    }
    if (rel_offset >= 0) {
        // Detect packet loss and recover
        // Convert to absolute index in buffer
        int buffer_loss_start_idx = bt_plc->valid_his + rel_offset;
        // Invoke PLC interface
        // Calculate total valid data length: History + Current + F1
        int buffer_valid_len = bt_plc->valid_his + bt_plc->valid_cur + bt_plc->valid_f1;
        if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
            AM_LOGI("PLC-LPC at sample %ld (rel: %d)\n", current_frame_start_global + rel_offset, rel_offset);
        }
        plc_recover_lpc_bidirectional(bt_plc->window_buffer, buffer_valid_len,
                        buffer_loss_start_idx, loss_len,
                        LPC_ORDER, ANALYSIS_LEN);
    }

    // Apply Band Pass Filter (200Hz - 2000Hz)
    // Replaced Low Pass Filter
    plc_apply_bandpass_filter(bt_plc->window_buffer, bt_plc->valid_his, bt_plc->valid_cur, &bt_plc->plc_state);

    // Write Current to buffer
    memcpy(buffer, bt_plc->window_buffer + bt_plc->valid_his, bt_plc->valid_cur  * sizeof(int16_t));

    bt_plc->global_sample_count += bt_plc->valid_cur;

    // Shift: [History | Current | Future1] -> [Current | Future1 | New]
    memcpy(bt_plc->window_buffer, bt_plc->window_buffer + bt_plc->valid_his, bt_plc->valid_cur * sizeof(int16_t)); // C -> H
    memcpy(bt_plc->window_buffer + bt_plc->valid_his, bt_plc->window_buffer + bt_plc->valid_his + bt_plc->valid_cur, bt_plc->valid_f1 * sizeof(int16_t)); // F1 -> C

    // Update length status
    bt_plc->valid_his = bt_plc->valid_cur;
    bt_plc->valid_cur = bt_plc->valid_f1;
}

