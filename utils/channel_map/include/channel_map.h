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

#ifndef __CHANNEL_MAP_H__
#define __CHANNEL_MAP_H__

__BEGIN_DECLS
// 2 channel:   AUDIO_CHANNEL_OUT_STEREO 0x3                     OUT_FRONT_LEFT | OUT_FRONT_RIGHT
// 3 channels:
         //       AUDIO_CHANNEL_OUT_2POINT1 = 0xBu               OUT_FRONT_LEFT | OUT_FRONT_RIGHT | OUT_LOW_FREQUENCY
         //       AUDIO_CHANNEL_OUT_TRI = 0x7                    OUT_FRONT_LEFT | OUT_FRONT_RIGHT | OUT_FRONT_CENTER
         //       AUDIO_CHANNEL_OUT_TRI_BACK = 0x103             OUT_FRONT_LEFT | OUT_FRONT_RIGHT | OUT_BACK_CENTER

// 4 channels:
         //   AUDIO_CHANNEL_OUT_QUAD = 0x33u                     OUT_FRONT_LEFT | OUT_FRONT_RIGHT | OUT_BACK_LEFT | OUT_BACK_RIGHT
         //   AUDIO_CHANNEL_OUT_3POINT1 = 0xFu                   OUT_FRONT_LEFT | OUT_FRONT_RIGHT | OUT_FRONT_CENTER | OUT_LOW_FREQUENCY
         //   AUDIO_CHANNEL_OUT_SURROUND = 0x107                 OUT_FRONT_LEFT | OUT_FRONT_RIGHT | OUT_FRONT_CENTER | OUT_BACK_CENTER

// 5 channels:
         //   AUDIO_CHANNEL_OUT_PENTA = 0x37u

// 6 channels:
         //   AUDIO_CHANNEL_OUT_5POINT1 = 0x3Fu

// 7 channels:
         //   AUDIO_CHANNEL_OUT_6POINT1 = 0x13Fu

// 8 channesl:
         //   AUDIO_CHANNEL_OUT_7POINT1 = 0x63Fu

/*
 * CTA861-G: Figure-6 and Table-34
 * CTA speaker placement:
 *
 *                   BtFC
 *                    FC
 *             FLC          FRC
 *   BtFL   FL                  FR     BtFR
 *                   TpFC
 *     FLW    TpFL          TpFR     FRW
 *   SiL    TpSiL    TpC      TpSiR    SiR
 *     LS     TpBL          TpBR     RS
 *                   TpBC
 *          BL                 BR
 *                    BC
 *
 * The Left/Right Surround channel _notions_ LS/RS in SMPTE 320M corresponds to
 * CEA LS/RR; The SMPTE channel _assignment_ C/LFE1 is swapped to CEA LFE1/FC.
 */
enum cta_speaker_placement {
    CTA_FL    = (1 <<  0),  /* Front Left             */
    CTA_FR    = (1 <<  1),  /* Front Right            */
    CTA_FC    = (1 <<  2),  /* Front Center           */
    CTA_LFE1  = (1 <<  3),  /* Low Frequency Effect 1 */
    CTA_BL    = (1 <<  4),  /* Back Left              */
    CTA_BR    = (1 <<  5),  /* Back Right             */
    CTA_FLC   = (1 <<  6),  /* Front Left of Center   */
    CTA_FRC   = (1 <<  7),  /* Front Right of Center  */
    CTA_BC    = (1 <<  8),  /* Back Center            */
    CTA_LFE2  = (1 <<  9),  /* Low Frequency Effect 2 */
    CTA_SiL   = (1 << 10),  /* Side Left              */
    CTA_SiR   = (1 << 11),  /* Side Right             */
    CTA_TpFL  = (1 << 12),  /* Top Front Left         */
    CTA_TpFR  = (1 << 13),  /* Top Front Right        */
    CTA_TpFC  = (1 << 14),  /* Top Front Center       */
    CTA_TpC   = (1 << 15),  /* Top Center             */
    CTA_TpBL  = (1 << 16),  /* Top Back Left          */
    CTA_TpBR  = (1 << 17),  /* Top Back Right         */
    CTA_TpSiL = (1 << 18),  /* Top Side Left          */
    CTA_TpSiR = (1 << 19),  /* Top Side Right         */
    CTA_TpBC  = (1 << 20),  /* Top Back Center        */
    CTA_BtFC  = (1 << 21),  /* Bottom Front Center    */
    CTA_BtFL  = (1 << 22),  /* Bottom Front Left      */
    CTA_BtFR  = (1 << 23),  /* Bottom Front Right     */
    CTA_FLW   = (1 << 24),  /* Front Left Wide        */
    CTA_FRW   = (1 << 25),  /* Front Right Wide       */
    CTA_LS    = (1 << 26),  /* Left Surround          */
    CTA_RS    = (1 << 27),  /* Right Surround         */
    CTA_TpLS  = (1 << 28),  /* Top Left Surround      */
    CTA_TpRS  = (1 << 29),  /* Top Right Surround     */

    /* The split of the rear center is an artifact of the matrix surround era.
     * Some manufacturers chose to array center into two physical speakers,
     * but with the same signal to each speaker.
     */
    CTA_RLC   = (1 <<  10), /* Rear Left Center       */
    CTA_RRC   = (1 <<  11), /* Rear Right Center      */
};

#define CTA_SPEAKER_POSITION_NUM    30

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

#define SD_CP_LANE_NUM  4
enum SD_CP_CFG {
    SD_COPY_NONE,
    SD_COPY_LR
};

#define SPK_MAX_CHANNELS  8
struct ch_remap_info {
    int src_ch;
    int src_layout[SPK_MAX_CHANNELS];
    int sink_ch;
    int sink_layout[SPK_MAX_CHANNELS];
    int8_t remap_table[SPK_MAX_CHANNELS];
    int layout_update;
    // if sink_ch > src_ch, how to copy sink from src
    enum SD_CP_CFG cp_config[SD_CP_LANE_NUM];
    int cp_update;
};

const char *cta_speaker_position_to_name(enum cta_speaker_placement idx);

/**
 * Copy frames, selecting source samples based on an index array (idxary).
 * The idxary[] consists of dst_channels number of elements.
 * The ith element if idxary[] corresponds the ith destination channel.
 * A non-negative value is the channel index in the source frame.
 * A negative index (-1) represents filling with 0.
 *
 * Example: Swapping L and R channels for stereo streams
 * <PRE>
 * idxary[0] = 1;
 * idxary[1] = 0;
 * </PRE>
 *
 * Example: Copying a mono source to the front center 5.1 channel
 * <PRE>
 * idxary[0] = -1;
 * idxary[1] = -1;
 * idxary[2] = 0;
 * idxary[3] = -1;
 * idxary[4] = -1;
 * idxary[5] = -1;
 * </PRE>
 *
 * This copy allows swizzling of channels or replication of channels.
 *
 *  \param dst           Destination buffer
 *  \param dst_ch        Number of destination channels per frame
 *  \param src           Source buffer
 *  \param src_ch        Number of source channels per frame
 *  \param idxary        Array of indices representing channels in the source frame
 *  \param sample_size   Size of each sample in bytes.  Must be 1, 2, 3, or 4.
 *  \param frames        Number of frames to copy
 *
 * The destination and source buffers must be completely separate (non-overlapping).
 * If the sample size is not in range, the function will abort.
 */
void channel_remap_process(void *dst, int dst_ch, void *src, int src_ch, int8_t *idxary, int sample_size, int frames);

/**
 * Prepares remap array from src->sink speaker positions and a copy strategy
 * which can be later used by channel_remap_process().
 *
 * Note that idxary is a caller allocated array
 * of at least as many channels as present in the dst_mask.
 * Channels present in the channel mask are represented by set bits in the
 * uint32_t value and are matched without further interpretation.
 *
 * This function is typically used for converting audio data with different
 * channel position masks.
 *
 *  \param remap       Updated array of indices of channels in the src frame for the dst frame
 *  \param src_ary     Speakers position array corresponding to src channels present
 *  \param src_ch      Number of source channels per frame
 *  \param sink_ary    Speakers position array corresponding to sink channels present
 *  \param sin_ch      Number of sink channels per frame
 *  \param copy_ary    Copy strategy array to fill specific src channel
 */
void remap_array_initialization(int *src_ary, int src_ch, int *sink_ary, int sink_ch, int8_t *remap, int8_t *copy_ary);

/**
 * Prepares a copy array(cp_ary) from speaker data copy config.
 *
 *  \param cp_ary      Updated copy array. -1: fill 0; others: copy source idx channel
 *  \param cp_cfg_ary  Copy strategy config array.
 *  \param cfg_num     Copy strategy array number.
 */
void get_sdx_copy_array_by_cfg(const enum SD_CP_CFG *cp_cfg_ary, int cfg_num, int8_t *cp_ary);


void init_channel_allocations(void);
uint32_t ca_to_android_channel_in_mask(int ca);
uint32_t ca_to_android_channel_out_mask(int ca);

void channel_map_process(void *dst, uint32_t dst_mask,
          const void *src, uint32_t src_mask, size_t sample_size, size_t count);

__END_DECLS
#endif /* __CHANNEL_MAP_H__ */
