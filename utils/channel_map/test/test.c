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

#include <sys/types.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <getopt.h>
#include <errno.h>
#include <stdbool.h>

#include "channel_map.h"

int scr_channel_layout[] = {
    CTA_FL,
    CTA_FR,
    CTA_FC,
    CTA_LFE1,
    CTA_LS,
    CTA_RS
};

int sink_channel_layout[SPK_MAX_CHANNELS] = {
    CTA_FL,
    CTA_FR,
    CTA_FC,
    CTA_LFE1,
    CTA_TpFL,
    CTA_TpFR,
    CTA_LS,
    CTA_RS
};

/* Speaker Data Copy Lane Configs */
enum SD_CP_CFG sdx_cp_config[SD_CP_LANE_NUM] = {
    SD_COPY_NONE,   /* SD0COPY */
    SD_COPY_LR,     /* SD1COPY */
    SD_COPY_NONE,   /* SD2COPY */
    SD_COPY_NONE    /* SD3COPY */
};

static void dump_results(const int *src, int src_ch, const int *sink, int sink_ch, const int8_t *remap)
{
    int i;

    for (i = 0; i < src_ch; i++) {
        printf("src val %d\n", src[i]);
    }
    for (i = 0; i < sink_ch; i++) {
        printf("remap table: %d\n", remap[i]);
    }
    for (i = 0; i < sink_ch; i++) {
        printf("sink val: %d\n", sink[i]);
    }
}

int8_t channel_remap_table[] = {
    0,
    1,
    3,
    2,
    -1,
    -1,
    2,
    3
};

int main(void)
{
    int input0[4] = {
        100,
        200,
        300,
        400
    };
    int input1[6] = {
        1000,
        2000,
        3000,
        4000,
        5000,
        6000
    };
    int8_t cp_table[SPK_MAX_CHANNELS] = { -1 };
    int outputs[8] = {0};
    int i;

    for (i = 0; i < ARRAY_SIZE(scr_channel_layout); i++) {
        const char *name = cta_speaker_position_to_name(scr_channel_layout[i]);
        if (name)
                printf("src ch:%d -- (%s)\n", i, name);
    }
    for (i = 0; i < ARRAY_SIZE(sink_channel_layout); i++) {
        const char *name = cta_speaker_position_to_name(sink_channel_layout[i]);
        if (name)
                printf("sink ch: %d -- (%s)\n", i, name);
    }
    printf("\n-------test default remap array; src 4 ch, sink 8 ch---------------------\n");
    get_sdx_copy_array_by_cfg(sdx_cp_config, 4, cp_table);
    channel_remap_process(outputs, 8, input0, 4, channel_remap_table, 4, 1);
    dump_results(input0, 4, outputs, 8, channel_remap_table);

    printf("\n-------test remap array by layout and default cp table; src 6 ch, sink 8 ch------------------\n");
    remap_array_initialization(scr_channel_layout, 6, sink_channel_layout, 8, channel_remap_table, cp_table);
    channel_remap_process(outputs, 8, input1, 6, channel_remap_table, 4, 1);
    printf("src 6 ch process------------------------------\n");
    dump_results(input1, 6, outputs, 8, channel_remap_table);

    printf("\n-------test remap array by layout and cp table by sdx config; src 2 ch, sink 8 ch-------------\n");
    get_sdx_copy_array_by_cfg(sdx_cp_config, 4, cp_table);
    remap_array_initialization(scr_channel_layout, 2, sink_channel_layout, 8, channel_remap_table, cp_table);
    channel_remap_process(outputs, 8, input0, 2, channel_remap_table, 4, 1);
    dump_results(input0, 2, outputs, 8, channel_remap_table);

    return 0;
}
