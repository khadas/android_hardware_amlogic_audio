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


typedef struct _aml_pcm_mixing_st {
    struct audioCfg cfg;
    void *mixed_buf;
    size_t mixed_buf_size;
    int mixed_out_bytes;
    int mixed_buf_is_static;
    int mixed_frame_size;
    int mixed_frames;
    bool first_mix;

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

#endif
