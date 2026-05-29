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


/*  HDMIN multi channel infos   */
struct cta_channel_speaker_allocation {
    int ca_index;
    int speakers[8];

    /* derived values, just for convenience */
    int channels;
    /* speaker placement masks*/
    int spk_pos_mask;
    /* channel slots mask which located in max 8 data slots */
    int in_slots_mask;
    /* android audio channel mask */
    audio_channel_mask_t out_channel_mask;
};

static const char * const cta_speaker_allocation_names[] = {
    /*  0 */ "FL/FR",
    /*  1 */ "LFE1",
    /*  2 */ "FC",
    /*  3 */ "LS/RS",
    /*  4 */ "RC",
    /*  5 */ "FLC/FRC",
    /*  6 */ "RLC/RRC",
    /*  7 */ "FLW/FRW",
    /*  8 */ "FLH/FRH",
    /*  9 */ "TC",
    /* 10 */ "FCH",
};

/*
 * This is an ordered list!
 *
 * The preceding ones have better chances to be selected by
 * hdmi_channel_allocation().
 */
static struct cta_channel_speaker_allocation channel_allocations[] = {
/*                        channel:        7          6        5        4        3         2         1        0  */
{ .ca_index = 0x00,  .speakers = {        0,         0,       0,       0,       0,         0,  CTA_FR,  CTA_FL } },
                            /* 2.1 */
{ .ca_index = 0x01,  .speakers = {        0,         0,       0,       0,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
                            /* Dolby Surround */
{ .ca_index = 0x02,  .speakers = {        0,         0,       0,       0,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
                            /* surround40 */
{ .ca_index = 0x08,  .speakers = {        0,         0,  CTA_BR,  CTA_BL,       0,         0,  CTA_FR,  CTA_FL } },
                            /* surround50 */
{ .ca_index = 0x0a,  .speakers = {        0,         0,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
                            /* surround41 */
{ .ca_index = 0x09,  .speakers = {        0,         0,  CTA_BR,  CTA_BL,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
                            /* surround51 */
{ .ca_index = 0x0b,  .speakers = {        0,         0,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
                            /* 6.1 */
{ .ca_index = 0x0f,  .speakers = {        0,    CTA_BC,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
                            /* surround71 */
{ .ca_index = 0x13,  .speakers = {  CTA_RRC,   CTA_RLC,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },

{ .ca_index = 0x03,  .speakers = {        0,         0,       0,       0,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x04,  .speakers = {        0,         0,       0,  CTA_BC,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x05,  .speakers = {        0,         0,       0,  CTA_BC,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x06,  .speakers = {        0,         0,       0,  CTA_BC,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x07,  .speakers = {        0,         0,       0,  CTA_BC,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x0c,  .speakers = {        0,    CTA_BC,  CTA_BR,  CTA_BL,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x0d,  .speakers = {        0,    CTA_BC,  CTA_BR,  CTA_BL,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x0e,  .speakers = {        0,    CTA_BC,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x10,  .speakers = {  CTA_RRC,   CTA_RLC,  CTA_BR,  CTA_BL,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x11,  .speakers = {  CTA_RRC,   CTA_RLC,  CTA_BR,  CTA_BL,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x12,  .speakers = {  CTA_RRC,   CTA_RLC,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x14,  .speakers = {  CTA_FRC,   CTA_FLC,       0,       0,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x15,  .speakers = {  CTA_FRC,   CTA_FLC,       0,       0,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x16,  .speakers = {  CTA_FRC,   CTA_FLC,       0,       0,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x17,  .speakers = {  CTA_FRC,   CTA_FLC,       0,       0,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x18,  .speakers = {  CTA_FRC,   CTA_FLC,       0,  CTA_BC,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x19,  .speakers = {  CTA_FRC,   CTA_FLC,       0,  CTA_BC,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x1a,  .speakers = {  CTA_FRC,   CTA_FLC,       0,  CTA_BC,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x1b,  .speakers = {  CTA_FRC,   CTA_FLC,       0,  CTA_BC,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x1c,  .speakers = {  CTA_FRC,   CTA_FLC,  CTA_BR,  CTA_BL,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x1d,  .speakers = {  CTA_FRC,   CTA_FLC,  CTA_BR,  CTA_BL,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x1e,  .speakers = {  CTA_FRC,   CTA_FLC,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x1f,  .speakers = {  CTA_FRC,   CTA_FLC,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x20,  .speakers = {        0,  CTA_TpFC,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x21,  .speakers = {        0,  CTA_TpFC,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x22,  .speakers = {  CTA_TpC,         0,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x23,  .speakers = {  CTA_TpC,         0,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x24,  .speakers = { CTA_TpFR,  CTA_TpFL,  CTA_BR,  CTA_BL,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x25,  .speakers = { CTA_TpFR,  CTA_TpFL,  CTA_BR,  CTA_BL,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x26,  .speakers = {  CTA_FRW,   CTA_FLW,  CTA_BR,  CTA_BL,       0,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x27,  .speakers = {  CTA_FRW,   CTA_FLW,  CTA_BR,  CTA_BL,       0,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x28,  .speakers = {  CTA_TpC,    CTA_BC,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x29,  .speakers = {  CTA_TpC,    CTA_BC,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x2a,  .speakers = { CTA_TpFC,    CTA_BC,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x2b,  .speakers = { CTA_TpFC,    CTA_BC,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x2c,  .speakers = {  CTA_TpC,  CTA_TpFC,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x2d,  .speakers = {  CTA_TpC,  CTA_TpFC,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x2e,  .speakers = { CTA_TpFR,  CTA_TpFL,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x2f,  .speakers = { CTA_TpFR,  CTA_TpFL,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x30,  .speakers = {  CTA_FRW,   CTA_FLW,  CTA_BR,  CTA_BL,  CTA_FC,         0,  CTA_FR,  CTA_FL } },
{ .ca_index = 0x31,  .speakers = {  CTA_FRW,   CTA_FLW,  CTA_BR,  CTA_BL,  CTA_FC,  CTA_LFE1,  CTA_FR,  CTA_FL } },
};
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

struct channel_map_table {
    audio_channel_mask_t map;       /* android channel mask 1 bit*/
    unsigned int spk_pos;           /* speaker position bit mask */
};

/* android to CEA table */
static struct channel_map_table map_tables[] = {
    { AUDIO_CHANNEL_OUT_FRONT_LEFT,	            CTA_FL },
    { AUDIO_CHANNEL_OUT_FRONT_RIGHT,	        CTA_FR },
    { AUDIO_CHANNEL_OUT_BACK_LEFT,	            CTA_BL },
    { AUDIO_CHANNEL_OUT_BACK_RIGHT,	            CTA_BR },
    { AUDIO_CHANNEL_OUT_LOW_FREQUENCY,	        CTA_LFE1 },
    { AUDIO_CHANNEL_OUT_FRONT_CENTER,	        CTA_FC },
    { AUDIO_CHANNEL_OUT_SIDE_LEFT,	            CTA_SiL },
    { AUDIO_CHANNEL_OUT_SIDE_RIGHT,	            CTA_SiR },
    { AUDIO_CHANNEL_OUT_BACK_CENTER,	        CTA_BC },
    { AUDIO_CHANNEL_OUT_FRONT_LEFT_OF_CENTER,	CTA_FLC },
    { AUDIO_CHANNEL_OUT_FRONT_RIGHT_OF_CENTER,	CTA_FRC },
    { AUDIO_CHANNEL_OUT_TOP_FRONT_LEFT,	        CTA_TpFL },
    { AUDIO_CHANNEL_OUT_TOP_FRONT_RIGHT,	    CTA_TpFR },
    { AUDIO_CHANNEL_OUT_FRONT_WIDE_LEFT,	    CTA_FLW },
    { AUDIO_CHANNEL_OUT_FRONT_WIDE_RIGHT,	    CTA_FRW },
    { AUDIO_CHANNEL_OUT_TOP_CENTER,	            CTA_TpC },
    { AUDIO_CHANNEL_OUT_TOP_FRONT_CENTER,	    CTA_TpFC },
    {} /* terminator */
};
/* from speaker bit mask to Android API channel position */
int spk_pos_to_chmap(unsigned int spk)
{
    struct channel_map_table *t = map_tables;

    for (; t->map; t++) {
        if (t->spk_pos == spk)
            return t->map;
    }
    return 0;
}

static int get_channel_allocation_order(int ca)
{
    int i;

    for (i = 0; i < ARRAY_SIZE(channel_allocations); i++) {
        if (channel_allocations[i].ca_index == ca)
            break;
    }
    return i;
}

uint32_t ca_to_valid_channel_count(int ca)
{
    struct cta_channel_speaker_allocation *ch_alloc;
    int order;
    unsigned int valid_channel_count = 0;

    order = get_channel_allocation_order(ca);
    ch_alloc = &channel_allocations[order];

    valid_channel_count = ch_alloc->channels;
    ALOGI("%s(), ca:%d, valid_channel_count: %#x", __func__, ca, valid_channel_count);
    return valid_channel_count;
}

/*
 * The transformation takes two steps:
 *
 * spk_CA => spk_mask => android in data channel masks
 *
 * TODO: it could select the wrong CA from multiple candidates.
*/
uint32_t ca_to_android_channel_in_mask(int ca)
{
    struct cta_channel_speaker_allocation *ch_alloc;
    int i;
    int err;
    int order;
    audio_channel_mask_t channel_mask = AUDIO_CHANNEL_NONE;

    order = get_channel_allocation_order(ca);
    ch_alloc = &channel_allocations[order];

    channel_mask = ch_alloc->in_slots_mask;
    channel_mask = audio_channel_mask_from_representation_and_bits(AUDIO_CHANNEL_REPRESENTATION_INDEX, ch_alloc->in_slots_mask);
    ALOGI("%s(), ca:%d, in_slots_mask:%#x  chmask:%#x", __func__, ca, ch_alloc->in_slots_mask, channel_mask);
    return channel_mask;
}

uint32_t ca_to_android_channel_out_mask(int ca)
{
    struct cta_channel_speaker_allocation *ch_alloc;
    int err;
    int order;
    audio_channel_mask_t channel_mask = AUDIO_CHANNEL_NONE;

    order = get_channel_allocation_order(ca);
    ch_alloc = &channel_allocations[order];

    channel_mask = ch_alloc->out_channel_mask;
    ALOGI("%s(), ca: %d,  android out chmask: %#x", __func__, ca, channel_mask);
    return channel_mask;
}


/*
 * Channel mapping routines
 */

/*
 * Compute derived values in channel_allocations[].
 */
void init_channel_allocations(void)
{
    int i, j;
    struct cta_channel_speaker_allocation *p;
    int spk_pos = 0;
    audio_channel_mask_t in_mask = (1 << 8) - 1;

    for (i = 0; i < ARRAY_SIZE(channel_allocations); i++) {
        p = channel_allocations + i;
        p->channels = 0;
        p->spk_pos_mask = 0;
        p->in_slots_mask = 0;
        for (j = 0; j < ARRAY_SIZE(p->speakers); j++) {
            spk_pos = p->speakers[j];
            if (spk_pos) {
                p->channels++;
                p->in_slots_mask |= 1 << (7 - j);
                p->spk_pos_mask |= spk_pos;
                p->out_channel_mask |= spk_pos_to_chmap(spk_pos);
            }
        }
        audio_is_output_channel(p->out_channel_mask);
        ALOGI("ca: %#4x, channels: %d, slots mask: %#10x, pos mask: %#10x, android chmask: %#10x", p->ca_index, p->channels, p->in_slots_mask, p->spk_pos_mask, p->out_channel_mask);
        if (p->channels != __builtin_popcount(p->spk_pos_mask) || p->channels != __builtin_popcount(p->out_channel_mask))
            ALOGE("FATAL error");
    }

    for (int i = 1; i < 9; i++) {
       ALOGI("ch num: %d, mask %#x", i, audio_channel_out_mask_from_count(i));
    }
}

void print_channel_allocation(int spk_alloc, char *buf, int buflen)
{
    int i, j;

    for (i = 0, j = 0; i < ARRAY_SIZE(cta_speaker_allocation_names); i++) {
        if (spk_alloc & (1 << i))
            j += snprintf(buf + j, buflen - j,  " %s", cta_speaker_allocation_names[i]);
    }
    buf[j] = '\0';	/* necessary when j == 0 */
}

void channel_map_process(void *dst, uint32_t dst_mask,
          const void *src, uint32_t src_mask, size_t sample_size, size_t count)
{
    memcpy_by_channel_mask(dst, dst_mask, src, src_mask, sample_size, count);
}

