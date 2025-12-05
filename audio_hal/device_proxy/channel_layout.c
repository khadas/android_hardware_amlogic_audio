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
#define LOG_TAG "audio_hw_channel_layout"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <cutils/str_parms.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include <channel_map.h>

#include "channel_layout.h"

int scr_stereo_layout[] = {
    CTA_FL,
    CTA_FR,
};

int scr_2p1_layout[] = {
    CTA_FL,
    CTA_FR,
    CTA_LFE1,
};

int scr_2p1p2_layout[] = {
    CTA_FL,
    CTA_FR,
    CTA_LFE1,
    CTA_TpFL,
    CTA_TpFR,
};

int scr_4p1p2_layout[] = {
    CTA_FL,
    CTA_FR,
    CTA_LFE1,
    CTA_SiL,
    CTA_SiR,
    CTA_TpFL,
    CTA_TpFR,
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

int set_speakers_channel_layout(struct ch_remap_info *info, struct str_parms *parms)
{
    char value[128] = {'\0'};
    int *layout = info->sink_layout;
    int FL_FR = 0, C_LFE = 0, Ls_Rs = 0, Lt_Rt = 0;
    int ret = 0, update = 0;

    ret = str_parms_get_str(parms, "I2S_Path__L_R", value, sizeof(value));
    if (ret >= 0) {
        FL_FR = atoi(value);
        if (FL_FR > 3 || FL_FR < 0) {
            ret = -1;
            goto exit;
        }
        layout[FL_FR * 2] = CTA_FL;
        layout[FL_FR * 2 + 1] = CTA_FR;
        update = 1;
    }
    ret = str_parms_get_str(parms, "I2S_Path__C_Lfe", value, sizeof(value));
    if (ret >= 0) {
        C_LFE = atoi(value);
        if (C_LFE > 3 || C_LFE < 0) {
            ret = -1;
            goto exit;
        }
        layout[C_LFE * 2] = CTA_FC;
        layout[C_LFE * 2 + 1] = CTA_LFE1;
        update = 1;
    }
    ret = str_parms_get_str(parms, "I2S_Path__Ls_Rs", value, sizeof(value));
    if (ret >= 0) {
        Ls_Rs = atoi(value);
        if (Ls_Rs > 3 || Ls_Rs < 0) {
            ret = -1;
            goto exit;
        }
        layout[Ls_Rs * 2] = CTA_LS;
        layout[Ls_Rs * 2 + 1] = CTA_RS;
        update = 1;
    }
    ret = str_parms_get_str(parms, "I2S_Path__Lt_Rt", value, sizeof(value));
    if (ret >= 0) {
        Lt_Rt = atoi(value);
        if (Lt_Rt > 3 || Lt_Rt < 0) {
            ret = -1;
            goto exit;
        }
        layout[Lt_Rt * 2] = CTA_TpFL;
        layout[Lt_Rt * 2 + 1] = CTA_TpFR;
        update = 1;
    }

    if (update) {
        info->layout_update = 1;
        ALOGI("%s(): I2S path[%d %d %d %d]", __func__, FL_FR, C_LFE, Ls_Rs, Lt_Rt);
    }
exit:
    return ret;
}

int set_speakers_data_copy(struct ch_remap_info *info, struct str_parms *parms)
{
    char value[128] = {'\0'};
    enum SD_CP_CFG *cp_cfg = info->cp_config;
    int sd0 = 0, sd1 = 0, sd2 = 0, sd3 = 0;
    int ret = 0, update = 0;

    ret = str_parms_get_str(parms, "SD0Copy", value, sizeof(value));
    if (ret >= 0) {
        sd0 = atoi(value);
        if (sd0 > SD_COPY_LR || sd0 < SD_COPY_NONE) {
            ret = -1;
            goto exit;
        }
        cp_cfg[0] = sd0;
        update = 1;
    }
    ret = str_parms_get_str(parms, "SD1Copy", value, sizeof(value));
    if (ret >= 0) {
        sd1 = atoi(value);
        if (sd1 > SD_COPY_LR || sd1 < SD_COPY_NONE) {
            ret = -1;
            goto exit;
        }
        cp_cfg[1] = sd1;
        update = 1;
    }
    ret = str_parms_get_str(parms, "SD2Copy", value, sizeof(value));
    if (ret >= 0) {
        sd2 = atoi(value);
        if (sd2 > SD_COPY_LR || sd2 < SD_COPY_NONE) {
            ret = -1;
            goto exit;
        }
        cp_cfg[2] = sd2;
        update = 1;
    }
    ret = str_parms_get_str(parms, "SD3Copy", value, sizeof(value));
    if (ret >= 0) {
        sd3 = atoi(value);
        if (sd3 > SD_COPY_LR || sd3 < SD_COPY_NONE) {
            ret = -1;
            goto exit;
        }
        cp_cfg[3] = sd3;
        update = 1;
    }

    if (update) {
        info->cp_update = 1;
        ALOGI("%s(): I2S data copy[%d %d %d %d]", __func__,
            info->cp_config[0], info->cp_config[1], info->cp_config[2], info->cp_config[3]);
    }

exit:
    return ret;
}

static int ch_2_layout(int ch, int *layout)
{
    int *layout_config;

    memset(layout, 0, SPK_MAX_CHANNELS * sizeof(int));
    switch (ch) {
    case 2:
        layout_config = scr_stereo_layout;
        break;
    case 3:
        layout_config = scr_2p1_layout;
        break;
    case 5:
        layout_config = scr_2p1p2_layout;
        break;
    case 7:
        layout_config = scr_4p1p2_layout;
        break;
    default:
        return -1;
    }
    if (layout_config)
        memcpy(layout, layout_config, ch * sizeof(int));
    return 0;
}

/* Speaker Data Copy Lane Configs */
enum SD_CP_CFG sdx_cp_config[SD_CP_LANE_NUM] = {
    SD_COPY_LR,     /* SD0COPY */
    SD_COPY_LR,     /* SD1COPY */
    SD_COPY_LR,     /* SD2COPY */
    SD_COPY_NONE    /* SD3COPY */
};

int int_default_remap_info(struct ch_remap_info *info)
{
    if (info == NULL)
        return -1;

    info->src_ch = 0;
    info->sink_ch = 8;
    memcpy(info->sink_layout, sink_channel_layout, SPK_MAX_CHANNELS * sizeof(int));
    memcpy(info->cp_config, sdx_cp_config, SD_CP_LANE_NUM * sizeof(int));
    return 0;
}

int check_update_remap_info(struct ch_remap_info *info, int src_ch, int sink_ch)
{
    int i = 0;
    int8_t cp_table[SPK_MAX_CHANNELS] = { -1 };
    int8_t *remap = info->remap_table;

    // TODO: add layout check when ac_mode channel mask is ready
    if (src_ch != info->src_ch || sink_ch != info->sink_ch || info->layout_update || info->cp_update) {
        ALOGD("remap config changed: src_ch=%d, sink_ch=%d, layout_update:%d, cp_update:%d",
            src_ch, sink_ch, info->layout_update, info->cp_update);
    } else {
        ALOGV("same channel config, keep remap: src_ch=%d, sink_ch=%d", src_ch, sink_ch);
        return 0;
    }

    info->src_ch = src_ch;
    info->sink_ch = sink_ch;
    ch_2_layout(src_ch, info->src_layout);
    memcpy(info->sink_layout, sink_channel_layout, SPK_MAX_CHANNELS * sizeof(int));

    get_sdx_copy_array_by_cfg(info->cp_config, SD_CP_LANE_NUM, cp_table);

    remap_array_initialization(info->src_layout, src_ch, info->sink_layout, sink_ch, remap, cp_table);
    info->layout_update = 0;
    info->cp_update = 0;
    for (i = 0; i < 8; i++)
        ALOGV("new remap value %d", remap[i]);

    return 0;
}

int dump_remap_info(struct ch_remap_info *info, int fd)
{
    int i;

    if (info == NULL) {
        dprintf(fd, "[AML_HAL]-------------remap info: NULL------------------\n");
        return 0;
    }

    dprintf(fd, "[AML_HAL]-------------remap info: src_ch: %d------------------\n", info->src_ch);
    dprintf(fd, "[AML_HAL]-------------remap info: sink_ch: %d------------------\n", info->sink_ch);
    for (i = 0; i < SD_CP_LANE_NUM; i++)
        dprintf(fd, "[AML_HAL]-------------remap info: I2S data copy[%d]: %d------------------\n", i, info->cp_config[i]);
    for (i = 0; i < info->src_ch; i++)
        dprintf(fd, "[AML_HAL]-------------remap info: src_layout[%d]: %#x------------------\n", i, info->src_layout[i]);
    for (i = 0; i < info->sink_ch; i++)
        dprintf(fd, "[AML_HAL]-------------remap info: sink_layout[%d]: %#x------------------\n", i, info->sink_layout[i]);

    for (i = 0; i < info->sink_ch; i++)
        dprintf(fd, "[AML_HAL]-------------remap info: remap[%d]: %d------------------\n", i, info->remap_table[i]);

    return 0;
}