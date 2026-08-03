/*
 * Copyright (C) 2018 Amlogic Corporation.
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


#ifndef _AUDIO_DATA_PROCESS_H_
#define _AUDIO_DATA_PROCESS_H_

#include <system/audio.h>

#define MAX_MAIN_CHANNEL_COUNT 8


#define AML_NORMAL_MIXER_HEADROOM           2
#define AML_NORMAL_MIXER_PROC_FRAMES        128
#define AML_NORMAL_MIXER_RELEASE_TIME_MS    100


#define AML_FAST_MIXER_HEADROOM             1
#define AML_FAST_MIXER_PROC_FRAMES          64
#define AML_FAST_MIXER_RELEASE_TIME_MS      100

#define AML_AUDIO_ARM_NEON                  1

struct audioCfg {
    int card;
    int device;
    int is_tv;
    int is_automotive;
    uint32_t sampleRate;
    uint32_t channelCnt;
    audio_channel_mask_t channelMask;
    audio_format_t format;
    uint32_t frame_size;
};

#define AML_PLANAR_MAX_CH_NUM   16

typedef struct _aml_planar_buf {
    void    *ch_data[AML_PLANAR_MAX_CH_NUM];
    size_t  ch_buf_size[AML_PLANAR_MAX_CH_NUM];
    int     ch_num;
    int     per_ch_frames;
    audio_format_t format;
    bool    data_valid;
} aml_planar_buf_st;


typedef struct _aml_pcm_mixing_st {
    // the following member is the interleaved buffer info, is default buffer type.
    struct audioCfg cfg;
    void *mixed_buf;
    size_t mixed_buf_size;
    int mixed_out_bytes;
    int mixed_frame_size;
    int mixed_frames;

    // planar buffer(a new buffer type), it is parallel with interleaved buffer
    aml_planar_buf_st mixed_planar_buf;

    bool first_mix;
    bool mixed_buf_is_static; // decide the owner of "interleaved buffer" and "planar buffer"

    void *limiter;
    bool limiter_enable;
    audio_format_t limiter_format;
    float pre_gain;

    // allocate memory when needed
    void *channel_buf;
    size_t channel_buf_size;
    void *format_buf;
    size_t format_buf_size;
    void *limiter_buf;
    size_t limiter_buf_size;
    // for channel mux mixer
    uint32_t main_channel_table[MAX_MAIN_CHANNEL_COUNT];
} aml_pcm_mixing_st;

static inline short CLIPSHORT(int32_t r)
{
    if (r > 32767)
        r = 32767;
    else if (r < -32768)
        r = -32768;
    return r;
}

static inline int CLIPINT(int64_t r)
{
    if (r > 2147483647)
        r = 2147483647;
    else if (r < -2147483648)
        r = -2147483648;
    return r;
}

#define MAX_INPUT_CHANNELS_SUPPORTED 26
typedef struct _aml_pcm_downmix_st {
    float mMatrix[MAX_INPUT_CHANNELS_SUPPORTED][2];
    audio_channel_mask_t mInputChannelMask;
    size_t mLastValidChannelIndexPlusOne;
    size_t mInputChannelCount;

    // allocate memory when needed
    void *output_buf;
    size_t output_buf_size;
}aml_pcm_downmix_st;

extern void memcpy_by_audio_format(void *dst, audio_format_t dst_format,
          const void *src, audio_format_t src_format, size_t count);

int processing_and_convert(void *data_mixed,
        void *data_sys, size_t frames, struct audioCfg inCfg, struct audioCfg mixerCfg);
int do_mixing_by_ch_mux(void *data_mixed,
                        uint32_t *out_ch_tab,
                        uint32_t out_mux_channels,
                        audio_format_t out_format,
                        void *data_in,
                        uint32_t *in_ch_tab,
                        uint32_t in_mux_channels,
                        uint32_t in_channels,
                        audio_format_t in_format,
                        size_t frames);
int do_mixing_2ch(void *data_mixed,
        void *data_in, size_t frames,
        audio_format_t in_format, audio_format_t out_format);
int do_mixing_2ch_to_multi_ch(void *data_mixed, int main_channels,
        void *data_in, size_t frames,
        audio_format_t in_format, audio_format_t out_format);
int do_mixing_specified_channel_cnt(void *data_mixed,
        void *data_in, size_t frames,
        audio_format_t in_format, audio_format_t out_format,
        unsigned int channel_cnt);
int extend_channel_2_8(void *data_out, void *data_in,
        size_t frames, int ch_cnt_out, int ch_cnt_in);
int extend_channel_5_8(void *data_out, void *data_in,
        size_t frames, int ch_cnt_out, int ch_cnt_in);

void channel_layout_swap_center_lfe(void * data, int size, int channels, audio_format_t audio_format);
int channel_num_to_channelmask(int channel_configuration);
void downmix_channel_layout_swap(void * data, int channels,int out_frame, audio_format_t output_format);

int init_aml_pcm_mixer(aml_pcm_mixing_st *p_mixer, const struct audioCfg *p_mixer_cfg, int mixed_frames);
void deinit_aml_pcm_mixer(aml_pcm_mixing_st *p_mixer);
void static_pcm_mixer_start(aml_pcm_mixing_st *p_mixer, const struct audioCfg *p_data_cfg, void *p_in_data, size_t data_bytes);
void static_pcm_mixer_end(aml_pcm_mixing_st *p_mixer);
int pcm_mixer_mix_start(aml_pcm_mixing_st *p_mixer);
int pcm_mixer_mix_end(aml_pcm_mixing_st *p_mixer);
int pcm_mixer_add_data(aml_pcm_mixing_st *p_mixer, void *data_in, size_t in_frames, const struct audioCfg *p_in_cfg);
int pcm_mixer_enable_limiter(aml_pcm_mixing_st *p_mixer, bool enable);
int pcm_mixer_set_limiter(aml_pcm_mixing_st *p_mixer, float peak_level, int proc_frames, int release_time_ms, audio_format_t format);
int pcm_mixer_get_delay(aml_pcm_mixing_st *p_mixer);
bool pcm_mixer_get_limiter_status(aml_pcm_mixing_st *p_mixer);
int pcm_mixer_flush(aml_pcm_mixing_st *p_mixer);


void init_aml_pcm_downmix(aml_pcm_downmix_st *p_downmix);
void deinit_aml_pcm_downmix(aml_pcm_downmix_st *p_downmix);
int do_downmix_to_2ch(aml_pcm_downmix_st *p_downmix, void *data_in, size_t in_frames, struct audioCfg *p_in_cfg);
void Downmix_foldFrom7Point1(float *pSrc, float *pDst, size_t numFrames, bool accumulate);

int aml_convert_audio_format(unsigned int samples, void *in_buffer, void *out_buffer,
                              audio_format_t in_format, audio_format_t out_format);

/*
 * @brief planar_pcm_mixer add data to mix
 *
 * @*p_mixer        : planar_pcm_mixer pointer
 * @*p_input_buf    : planar buffer pointer
 * @unlimited_float : unlimited float means some data's absolute value will exceed 1.0f,
 *                    only take effect in float data mixing.
*/
int planar_pcm_mixer_add_data(aml_pcm_mixing_st *p_mixer,
            const aml_planar_buf_st *p_input_buf, bool unlimited_float);

/*
 * @brief static_planar_pcm_mixer prepare for the mixing
 *
 * @*p_mixer        : planar_pcm_mixer pointer
 * @*p_planar_buf   : planar buffer pointer(for mixer main data initialization)
*/
void static_planar_pcm_mixer_start(aml_pcm_mixing_st *p_mixer,
            const aml_planar_buf_st *p_planar_buf);

/*
 * @brief static_planar_pcm_mixer finish
 *
 * @*p_mixer        : planar_pcm_mixer pointer
*/
void static_planar_pcm_mixer_end(aml_pcm_mixing_st *p_mixer);

/*
 * @brief planar_pcm data convert to interleaved_pcm
 *
 * @*p_src_buf      : source planar_pcm buffer pointer
 * @*p_dst_buf      : destination interleaved_pcm buffer pointer
 * @dst_buf_size    : destination interleaved_pcm buffer size
*/
int aml_planar_to_interleaved_pcm(const aml_planar_buf_st *p_src_buf,
            void *p_dst_buf, int dst_buf_size);

/*
 * @brief interleaved_pcm data convert to planar_pcm
 *
 * @*p_src_buf      : source interleaved_pcm buffer pointer
 * @src_ch_num      : source interleaved_pcm channel number
 * @src_frames      : source interleaved_pcm data frames
 * @src_format      : source interleaved_pcm data format
 * @*p_dst_buf      : destination planar_pcm buffer pointer
*/
int aml_interleaved_to_planar_pcm(const void *p_src_buf, int src_ch_num,
            int src_frames, audio_format_t src_format, aml_planar_buf_st *p_dst_buf);

/*
 * @brief packet the channel base pcm into a planar pcm buffer
 *
 * @*p_buffer       : target planar pcm buffer pointer
 * @**ppdata        : channel base pcm data array
 * @frames          : channel base pcm frames
 * @ch_num          : channel base pcm channel number
 * @format          : channel base pcm data format
*/
void aml_planar_fill_buf(aml_planar_buf_st *p_buffer, void **ppdata,
            int frames, int ch_num, audio_format_t format);

/*
 * @brief check and realloc the planar internal channel buffer
 *
 * @*p_buffer       : planar pcm buffer pointer
 * @frame_count     : pcm data frame count
 * @ch_num          : pcm channel number
 * @format          : pcm data format
*/
int aml_planar_check_and_realloc_buf(aml_planar_buf_st *p_buffer,
            int frame_count, int ch_num, audio_format_t format);

/*
 * @brief memory copy the planar buffer data
 *
 * @*p_dst_buf       : destination planar_pcm buffer pointer
 * @dst_frame_offset : destination planar_pcm buffer offset
 * @dst_format       : destination planar_pcm format
 * @*p_src_buf       : source planar_pcm buffer pointer
 * @src_frame_offset : source planar_pcm buffer offset
 * @copy_frames      : memory copy frame number
*/
int aml_planar_memcpy_buf(
            aml_planar_buf_st *p_dst_buf, int dst_frame_offset, audio_format_t dst_format,
            const aml_planar_buf_st *p_src_buf, int src_frame_offset, int copy_frames);

/*
 * @brief memset planar pcm buffer to zero data
 *
 * @*p_planar_buf   : planar_pcm buffer pointer
*/
int aml_planar_clear_buf(aml_planar_buf_st *p_planar_buf);

/*
 * @brief malloc the planar internal channel buffer
 *
 * @*p_buffer       : planar pcm buffer pointer
 * @frame_count     : pcm data frame count
 * @ch_num          : pcm channel number
 * @format          : pcm data format
*/
int aml_planar_malloc_buf(aml_planar_buf_st *p_buffer,
            int frame_count, int ch_num, audio_format_t format);

/*
 * @brief release the planar pcm internal buffer
 *
 * @*p_buffer       : planar_pcm buffer pointer
*/
void aml_planar_free_buf(aml_planar_buf_st *p_buffer);

void aml_endian16_convert(void *buf, int size);

void aml_apply_volume(float volume, void *buf, audio_format_t format, int samples, bool unlimited_float);

#endif
