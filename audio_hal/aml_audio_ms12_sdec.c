/*
 * Copyright (C) 2026 Amlogic Corporation.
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

#define LOG_TAG "aml_ms12_sdec"

#include <cutils/log.h>
#include <system/audio.h>
#include <audio_utils/primitives.h>
#include <audio_utils/channels.h>

#include "aml_audio_sdec_wrapper.h"
#include "aml_audio_ms12_sdec.h"
#include "aml_malloc_debug.h"
#include "audio_hw.h"
#include "audio_hw_ms12.h"

/*
 * MS12 DAP raw PCM is always 10ch int32 with fixed channel order:
 * L, R, C, LFE, LS, RS, LRS, RRS, LTF, RTF (SDEC_CH_L .. SDEC_CH_RTF).
 * Map each destination role (from acmod/lfe channel mask) to the source index.
 */
static int dap_role_to_src_index(SDEC_ChannelRole role)
{
    switch (role) {
    case SDEC_ROLE_MONO:
        return SDEC_CH_C;
    case SDEC_ROLE_FL:
        return SDEC_CH_L;
    case SDEC_ROLE_FR:
        return SDEC_CH_R;
    case SDEC_ROLE_FC:
        return SDEC_CH_C;
    case SDEC_ROLE_LFE:
        return SDEC_CH_LFE;
    case SDEC_ROLE_SL:
        return SDEC_CH_LS;
    case SDEC_ROLE_SR:
        return SDEC_CH_RS;
    case SDEC_ROLE_RL:
        return SDEC_CH_LRS;
    case SDEC_ROLE_RR:
        return SDEC_CH_RRS;
    case SDEC_ROLE_TFL:
        return SDEC_CH_LTF;
    case SDEC_ROLE_TFR:
        return SDEC_CH_RTF;
    /* MS12 10ch: LRS/RRS carry rear-surround or top-rear (Tbl/Tbr) content */
    case SDEC_ROLE_TRL:
        return SDEC_CH_LRS;
    case SDEC_ROLE_TRR:
        return SDEC_CH_RRS;
    default:
        return -1;
    }
}

static uint32_t dap_sdec_out_mask_from_adev(struct aml_audio_device *adev)
{
    uint32_t mask = (uint32_t)adev->speaker_channel_masks;

    if (mask == 0)
        mask = AUDIO_CHANNEL_OUT_STEREO;
    return mask;
}

static uint32_t dap_sdec_mask_from_data_info(const audio_data_info_t *data_info)
{
    if (!data_info)
        return AUDIO_CHANNEL_OUT_STEREO;

    if (data_info->channel_mask != 0)
        return (uint32_t)data_info->channel_mask;

    if (data_info->channels > 0) {
        ALOGW("%s channel_mask missing, fallback from ch %u",
              __func__, data_info->channels);
        return (uint32_t)audio_channel_out_mask_from_count(data_info->channels);
    }

    return AUDIO_CHANNEL_OUT_STEREO;
}

static int dap_sdec_ensure_route(struct aml_audio_device *adev,
                                 uint32_t in_mask)
{
    struct dolby_ms12_desc *ms12 = &adev->ms12;
    SDEC_Context *ctx = (SDEC_Context *)ms12->dap_sdec_ctx;
    uint32_t out_mask = dap_sdec_out_mask_from_adev(adev);

    if (!ctx)
        return -1;

    if (in_mask == ms12->dap_sdec_in_mask && out_mask == ms12->dap_sdec_out_mask)
        return 0;

    if (aml_audio_sdec_reconfigure(in_mask, out_mask, ctx) != SDEC_OK) {
        ALOGE("%s reconfigure failed in 0x%x out 0x%x", __func__, in_mask, out_mask);
        return -1;
    }

    ms12->dap_sdec_in_mask = in_mask;
    ms12->dap_sdec_out_mask = out_mask;
    ALOGI("%s reconfigured in 0x%x out 0x%x", __func__, in_mask, out_mask);
    return 0;
}

int aml_ms12_dap_sdec_init(struct aml_audio_device *adev)
{
    struct dolby_ms12_desc *ms12;
    uint32_t out_mask;
    SDEC_Context *ctx = NULL;
    SDEC_Error err;
    size_t buf_sz;

    if (!adev)
        return -EINVAL;

    ms12 = &adev->ms12;
    if (ms12->dap_sdec_ctx)
        return 0;

    out_mask = dap_sdec_out_mask_from_adev(adev);
    err = aml_audio_sdec_create(out_mask, out_mask, SAMPLE_NUMS_IN_ONE_BLOCK,
                                0.f, &ctx);
    if (err != SDEC_OK || !ctx) {
        ALOGE("%s create failed err=%d", __func__, err);
        return -1;
    }

    buf_sz = (size_t)SDEC_MAX_CHANNELS * (size_t)SAMPLE_NUMS_IN_ONE_BLOCK *
             sizeof(int32_t);
    ms12->dap_sdec_out_buf = aml_audio_calloc(1, buf_sz);
    if (!ms12->dap_sdec_out_buf) {
        ALOGE("%s out_buf alloc failed size %zu", __func__, buf_sz);
        aml_audio_sdec_destroy(ctx);
        return -1;
    }

    ms12->dap_sdec_ctx = ctx;
    ms12->dap_sdec_in_mask = out_mask;
    ms12->dap_sdec_out_mask = out_mask;
    ms12->dap_sdec_out_buf_sz = buf_sz;
    ALOGI("%s ok out_mask 0x%x block %d", __func__, out_mask,
          SAMPLE_NUMS_IN_ONE_BLOCK);
    return 0;
}

void aml_ms12_dap_sdec_destroy(struct dolby_ms12_desc *ms12)
{
    if (!ms12)
        return;

    if (ms12->dap_sdec_ctx) {
        aml_audio_sdec_destroy((SDEC_Context *)ms12->dap_sdec_ctx);
        ms12->dap_sdec_ctx = NULL;
    }
    if (ms12->dap_sdec_out_buf) {
        aml_audio_free(ms12->dap_sdec_out_buf);
        ms12->dap_sdec_out_buf = NULL;
    }
    if (ms12->dap_sdec_remap_buf) {
        aml_audio_free(ms12->dap_sdec_remap_buf);
        ms12->dap_sdec_remap_buf = NULL;
    }
    ms12->dap_sdec_out_buf_sz = 0;
    ms12->dap_sdec_remap_buf_sz = 0;
    ms12->dap_sdec_in_mask = 0;
    ms12->dap_sdec_out_mask = 0;
}

/*
 * Convert MS12 DAP raw PCM (fixed L..RTF layout) to acmod/lfe layout.
 * in_channels: interleaved input channel count (e.g. MS12 DAP raw 10ch).
 * data_info_out->channel_mask must be set from acmod/lfe before the call.
 * Returns 0 when output was written to *out_buf / *out_bytes.
 * Returns -1 to passthrough the original buffer unchanged.
 */
int aml_ms12_dap_raw_pcm_ch_remap(struct aml_audio_device *adev,
                                  void *in_buf,
                                  size_t in_bytes,
                                  int in_channels,
                                  audio_data_info_t *data_info_out,
                                  void **out_buf,
                                  size_t *out_bytes)
{
    struct dolby_ms12_desc *ms12;
    uint32_t dst_mask;
    SDEC_LayoutDesc dst_layout;
    int8_t remap_table[SDEC_MAX_CHANNELS] = { 0 };
    int dst_ch;
    int src_ch;
    const int sample_size = (int)sizeof(int32_t);
    int frames;
    size_t need_bytes;
    int ret;
    int i;

    if (!adev || !in_buf || !data_info_out || !out_buf || !out_bytes || in_bytes == 0)
        return -1;

    src_ch = in_channels;
    if (src_ch <= 0)
        return -1;

    ms12 = &adev->ms12;

    dst_mask = dap_sdec_mask_from_data_info(data_info_out);
    dst_ch = audio_channel_count_from_out_mask((audio_channel_mask_t)dst_mask);
    if (dst_ch <= 0 || dst_ch > src_ch) {
        ALOGW("%s skip remap src %d dst %d out_mask 0x%x",
              __func__, src_ch, dst_ch, dst_mask);
        return -1;
    }

    if (aml_audio_sdec_layout_from_mask(dst_mask, &dst_layout) != SDEC_OK)
        return -1;

    if (dst_layout.count != dst_ch) {
        ALOGW("%s layout count %d != dst_ch %d mask 0x%x",
              __func__, dst_layout.count, dst_ch, dst_mask);
        return -1;
    }

    for (i = 0; i < dst_ch; i++) {
        remap_table[i] = (int8_t)dap_role_to_src_index(dst_layout.roles[i]);
        if (remap_table[i] < 0 || remap_table[i] >= src_ch) {
            ALOGW("%s invalid remap dst[%d] role %d src_ch %d",
                  __func__, i, dst_layout.roles[i], src_ch);
            return -1;
        }
    }

    if (data_info_out->audio_format != 0 &&
        data_info_out->audio_format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGW("%s expect int32, got 0x%x", __func__, data_info_out->audio_format);
        return -1;
    }

    if (in_bytes % ((size_t)src_ch * (size_t)sample_size) != 0) {
        ALOGW("%s size %zu not aligned to %dch int32", __func__, in_bytes, src_ch);
        return -1;
    }

    frames = (int)(in_bytes / ((size_t)src_ch * (size_t)sample_size));
    if (frames <= 0)
        return -1;

    need_bytes = (size_t)frames * (size_t)dst_ch * (size_t)sample_size;
    ret = aml_audio_check_and_realloc((void **)&ms12->dap_sdec_remap_buf,
                                      &ms12->dap_sdec_remap_buf_sz,
                                      need_bytes);
    if (ret != 0)
        return -1;

    memcpy_by_index_array(ms12->dap_sdec_remap_buf, dst_ch, in_buf, src_ch,
                          remap_table, sample_size, frames);

    data_info_out->audio_format = AUDIO_FORMAT_PCM_32_BIT;
    data_info_out->channel_mask = (audio_channel_mask_t)dst_mask;
    data_info_out->channels = (uint32_t)dst_ch;
    *out_buf = ms12->dap_sdec_remap_buf;
    *out_bytes = need_bytes;
    return 0;
}


int aml_ms12_dap_sdec_process_s32(struct aml_audio_device *adev,
                              void *in_buf,
                              size_t in_bytes,
                              audio_data_info_t *data_info_in,
                              audio_data_info_t *data_info_out,
                              void **out_buf,
                              size_t *out_bytes)
{
    struct dolby_ms12_desc *ms12;
    SDEC_Context *ctx;
    const int32_t *in_s32;
    int32_t *out_s32;
    uint32_t in_mask;
    uint32_t out_mask;
    int in_ch;
    int out_ch;
    int total_frames;
    int block_frames;
    int processed_frames;
    size_t need_out_bytes;
    SDEC_Error err;
    int ret;

    if (!adev || !in_buf || !data_info_in || !data_info_out || !out_buf || !out_bytes || in_bytes == 0)
        return -1;

    ms12 = &adev->ms12;
    ctx = (SDEC_Context *)ms12->dap_sdec_ctx;
    if (!ctx || !ms12->dap_sdec_out_buf)
        return -1;

    if (data_info_in->audio_format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGW("%s expect int32_t input, got 0x%x", __func__, data_info_in->audio_format);
        return -1;
    }

    in_mask = dap_sdec_mask_from_data_info(data_info_in);
    out_mask = dap_sdec_out_mask_from_adev(adev);
    if (in_mask == out_mask)
        return -1;

    if (dap_sdec_ensure_route(adev, in_mask) != 0)
        return -1;

    in_ch = aml_audio_sdec_in_channels(ctx);
    out_ch = aml_audio_sdec_out_channels(ctx);
    if (in_ch <= 0 || out_ch <= 0)
        return -1;

    if (in_bytes % ((size_t)in_ch * sizeof(int32_t)) != 0) {
        ALOGW("%s size %zu not aligned to %dch int32_t (in_mask 0x%x out_mask 0x%x)",
              __func__, in_bytes, in_ch, in_mask, out_mask);
        return -1;
    }

    if (in_buf == ms12->dap_sdec_out_buf) {
        ALOGW("%s in/out buffer overlap, skip sdec", __func__);
        return -1;
    }

    total_frames = (int)(in_bytes / ((size_t)in_ch * sizeof(int32_t)));
    if (total_frames <= 0)
        return -1;

    need_out_bytes = (size_t)total_frames * (size_t)out_ch * sizeof(int32_t);
    ret = aml_audio_check_and_realloc((void **)&ms12->dap_sdec_out_buf,
                                      &ms12->dap_sdec_out_buf_sz,
                                      need_out_bytes);
    if (ret != 0)
        return -1;

    in_s32 = (const int32_t *)in_buf;
    out_s32 = (int32_t *)ms12->dap_sdec_out_buf;
    processed_frames = 0;
    block_frames = SAMPLE_NUMS_IN_ONE_BLOCK;

    while (processed_frames < total_frames) {
        int frames = total_frames - processed_frames;

        if (frames > block_frames)
            frames = block_frames;

        err = aml_audio_sdec_process_s32(ctx,
                                     in_s32 + (size_t)processed_frames * (size_t)in_ch,
                                     out_s32 + (size_t)processed_frames * (size_t)out_ch,
                                     frames);
        if (err != SDEC_OK) {
            ALOGE("%s process failed at frame %d err=%d",
                  __func__, processed_frames, err);
            return -1;
        }
        processed_frames += frames;
    }

    data_info_out->audio_format = data_info_in->audio_format;
    data_info_out->sample_rate = data_info_in->sample_rate;
    data_info_out->srcFrom = data_info_in->srcFrom;
    data_info_out->channel_mask = (audio_channel_mask_t)out_mask;
    data_info_out->channels = (uint32_t)out_ch;
    *out_buf = ms12->dap_sdec_out_buf;
    *out_bytes = need_out_bytes;
    ALOGV("%s in %dch(0x%x) out %dch(0x%x) frames %d bytes %zu",
          __func__, in_ch, in_mask, out_ch, out_mask, total_frames, need_out_bytes);
    return 0;
}

