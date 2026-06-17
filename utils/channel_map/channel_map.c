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
#define LOG_TAG "audio_hw_utils_channel_map"
//#define LOG_NDEBUG 0

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <cutils/log.h>
#include <string.h>
#include <system/audio.h>
#include <audio_utils/primitives.h>

#include "channel_map.h"

const char *cta_speaker_placement_name[] = {
    "Front Left",
    "Front Right",
    "Front Center",
    "Low Frequency Effect 1",
    "Back Left",
    "Back Right",
    "Front Left of Center",
    "Front Right of Center",
    "Back Center",
    "Low Frequency Effect 2",
    "Side Left",
    "Side Right",
    "Top Front Left",
    "Top Front Right",
    "Top Front Center",
    "Top Center",
    "Top Back Left",
    "Top Back Right",
    "Top Side Left",
    "Top Side Right",
    "Top Back Center",
    "Bottom Front Center",
    "Bottom Front Left",
    "Bottom Front Right",
    "Front Left Wide",
    "Front Right Wide",
    "Left Surround",
    "Right Surround",
    "Top Left Surround",
    "Top Right Surround"
};

const char *cta_speaker_position_to_name(enum cta_speaker_placement idx)
{
    int bit_pos = __builtin_ctz(idx);

    if (idx <= 0 || __builtin_popcount(idx) != 1)
        return NULL;

    if (bit_pos >= (int)(sizeof(cta_speaker_placement_name) / sizeof(char *)))
        return NULL;

    return cta_speaker_placement_name[bit_pos];
}

void channel_remap_process(void *dst, int dst_ch, void *src, int src_ch, int8_t *remap_table, int sample_size, int frames)
{
    memcpy_by_index_array(dst, dst_ch, src, src_ch, remap_table, sample_size, frames);
}

/* example: remap[8] = {0,1,2,3,-1,-1,4,5}; -1:no copy data, >=0:copy src ch i data */
void remap_array_initialization(int *src_ary, int src_ch, int *sink_ary, int sink_ch, int8_t *remap, int8_t *copy_ary)
{
    int i, j;

    for (i = 0; i < sink_ch; i++) {
        bool found = false;
        for (j = 0; j < src_ch; j++) {
            if (sink_ary[i] == src_ary[j]) {
                remap[i] = j;
                found = true;
                break;
            }
        }
        if (!found) {
            remap[i] = copy_ary[i];
        }
    }
}

void get_sdx_copy_array_by_cfg(const enum SD_CP_CFG *cp_cfg_ary, int cfg_num, int8_t *cp_ary)
{
    int8_t *tmp_ary = cp_ary;
    int i;

    for (i = 0; i < cfg_num; i++) {
        if (cp_cfg_ary[i] == SD_COPY_LR) {
            *tmp_ary++ = 0;
            *tmp_ary++ = 1;
        } else {
            *tmp_ary++ = -1;
            *tmp_ary++ = -1;
        }
    }
}
