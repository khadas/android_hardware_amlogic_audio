/*
* Copyright (c) 2020 Amlogic, Inc. All rights reserved.
* *
This source code is subject to the terms and conditions defined in the
* file 'LICENSE' which is part of this source code package.
* *
Description:
*/


#define LOG_TAG "audio_hw_utils_dataprocess"
//#define LOG_NDEBUG 0

#include <errno.h>
#include <cutils/log.h>
#include <system/audio.h>
#include <audio_utils/primitives.h>

#include "aml_malloc_debug.h"
#include "audio_data_process.h"
#include "aml_audio_limiter.h"

#ifdef AML_AUDIO_ARM_NEON
#include <arm_neon.h>
#endif


#ifndef AM_LOGV
#define AM_LOGV(fmt, ...)  ALOGV("[%s:%d] " fmt, __func__,__LINE__, ##__VA_ARGS__)
#endif
#ifndef AM_LOGD
#define AM_LOGD(fmt, ...)  ALOGD("[%s:%d] " fmt, __func__,__LINE__, ##__VA_ARGS__)
#endif
#ifndef AM_LOGI
#define AM_LOGI(fmt, ...)  ALOGI("[%s:%d] " fmt, __func__,__LINE__, ##__VA_ARGS__)
#endif
#ifndef AM_LOGW
#define AM_LOGW(fmt, ...)  ALOGW("[%s:%d] " fmt, __func__,__LINE__, ##__VA_ARGS__)
#endif
#ifndef AM_LOGE
#define AM_LOGE(fmt, ...)  ALOGE("[%s:%d] " fmt, __func__,__LINE__, ##__VA_ARGS__)
#endif

#define MINUS_3_DB_IN_FLOAT 0.70710678f // -3dB = 0.70710678f
#define MINUS_6_DB_IN_FLOAT 0.5f        // -6dB = 0.5f


static void _interleaved_to_planar_2ch_float(aml_planar_buf_st *dst_buf, const float *src_buf, int src_frames);


static inline float clamp_float(float value) {
    return fmin(fmax(value, -1.f), 1.f);
}

static int ch2_ch8_n_b16_b32(void *data_mixed, void *data_sys, size_t frames)
{
    uint32_t *out_buf = data_mixed;
    uint16_t *in_buf = data_sys;
    uint i = 0;
    for (i = 0; i < frames; i++) {
        out_buf[8 * i] = in_buf[2 * i] << 16;
        out_buf[8 * i + 1] = in_buf[2 * i + 1] << 16;
        out_buf[8 * i + 2] = in_buf[2 * i] << 16;
        out_buf[8 * i + 3] = in_buf[2 * i + 1] << 16;
        out_buf[8 * i + 4] = in_buf[2 * i] << 16;
        out_buf[8 * i + 5] = in_buf[2 * i + 1] << 16;
        out_buf[8 * i + 6] = in_buf[2 * i] << 16;
        out_buf[8 * i + 7] = in_buf[2 * i + 1] << 16;
    }
    return 0;
}

int channel_num_to_channelmask(int channel_configuration)
{
    switch (channel_configuration) {
        case 0:
            return -1;//defined in GASpecificConfig
        case 0x1:
            return AUDIO_CHANNEL_OUT_MONO;
        case 0x2:
            return AUDIO_CHANNEL_OUT_STEREO;
        case 0x3:
            return AUDIO_CHANNEL_OUT_2POINT1;
        case 0x6:
            return AUDIO_CHANNEL_OUT_5POINT1;//center front speaker, left, right front speakers, left surround, right surround rear speakers, front low frequency effects speaker
        case 0x8:
            return AUDIO_CHANNEL_OUT_7POINT1;//center front speaker, left, right front speakers, left surround, right surround rear speakers, front low frequency effects speaker, left, right outside front speakers,
        default:
            ALOGE("%s line %d reserved channel_configuration %d\n", __func__, __LINE__, channel_configuration);
            return -1;
    }

}

/*****************************************************************************
*   Function Name:  downmix_channel_layout_swap
*   Description:    swap the channel layout
*   Parameters:     (void *)data; channels; out_frame;
*   Return value:   NULL
*   faad decoder 6ch map: C L R LS RS LFE
*   aml_dolby decoder 6ch map: L R C LFE LS RS
*   faad decoder 8ch map: C L R LS RS LRS RRS LFE
*   aml_dolby decoder 8ch map: L R C LFE LS RS LRS RRS
******************************************************************************/

void downmix_channel_layout_swap(void * data, int channels,int out_frame,audio_format_t output_format) {
    int i = 0, j = 0;
    if (data == NULL) {
        //ALOGE("%s(), NULL pointer", __func__);
        return;
    }
    if (channels == 0 || channels == 2) {
        //ALOGE("%s() channels=%d", __func__, channels);
        return;
    }
    if (output_format == AUDIO_FORMAT_PCM_16_BIT) {
        int16_t *temp = data;
        int16_t vale = 0;
        for (i = 0; i < out_frame; i++) {
            for (j = 0;j < channels ; j++) {
                if (j < 2) {
                    vale = temp[channels * i + j];
                    temp[channels * i + j] = temp[channels * i + j  + 1];
                    temp[channels * i + j + 1] = vale;
                }
                if (j > 2 && j < channels - 1) {
                    vale = temp[channels * i + channels - j + 1];
                    temp[channels * i + channels - j + 1] = temp[channels * i + channels - j  +  2];
                    temp[channels * i + channels - j  +  2] = vale;
                }
            }
        }
    } else if (output_format == AUDIO_FORMAT_PCM_32_BIT) {
        int32_t *temp = data;
        int32_t vale = 0;
        for (i = 0; i < out_frame; i++) {
            for (j = 0;j < channels ; j++) {
                if (j < 2) {
                    vale = temp[channels * i + j];
                    temp[channels * i + j] = temp[channels * i + j  + 1];
                    temp[channels * i + j + 1] = vale;
                }
                if (j > 2 && j < channels - 1) {
                    vale = temp[channels * i + channels - j + 1];
                    temp[channels * i + channels - j + 1] = temp[channels * i + channels - j  +  2];
                    temp[channels * i + channels - j  +  2] = vale;
                }
            }
        }
    }
}

int do_mixing_by_ch_mux(void *data_mixed,
                        uint32_t *out_ch_tab,
                        uint32_t out_mux_channels,
                        audio_format_t out_format,
                        void *data_in,
                        uint32_t *in_ch_tab,
                        uint32_t in_mux_channels,
                        uint32_t in_channels,
                        audio_format_t in_format,
                        size_t frames)
{
    uint32_t out_ch_count = out_mux_channels;
    int out_frames = 0;
    int i, j = 0;

    switch (out_format) {
    case AUDIO_FORMAT_PCM_32_BIT:
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int32_t *out = data_mixed;
            while (out_frames < frames) {
                for (j = 0; j < out_ch_count; j++) {
                    for (i = 0; i < in_mux_channels; i++) {
                        if (in_ch_tab[i] == out_ch_tab[j]) {
                            int64_t tmp = (int64_t)out[j] + (int64_t)(in[i] << 16);
                            out[j] = CLIPINT(tmp);
                        }
                    }
                }
                out += out_ch_count;
                in += in_channels;
                out_frames++;
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int32_t *out = data_mixed;
            while (out_frames < frames) {
                for (j = 0; j < out_ch_count; j++) {
                    for (i = 0; i < in_mux_channels; i++) {
                        if (in_ch_tab[i] == out_ch_tab[j]) {
                            int64_t tmp = (int64_t)out[j] + (int64_t)in[i];
                            out[j] = CLIPINT(tmp);
                        }
                    }
                }
                out += out_ch_count;
                in += in_channels;
                out_frames++;
            }
        }
        break;
     case AUDIO_FORMAT_PCM_16_BIT:
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int16_t *out = data_mixed;
            int ch_sel = 0;
            while (out_frames < frames) {
                for (j = 0; j < out_ch_count; j++) {
                    for (i = 0; i < in_mux_channels; i++) {
                        if (in_ch_tab[i] == out_ch_tab[j]) {
                            ch_sel = i % in_channels;
                            int32_t tmp = (int32_t)out[j] + (int32_t)in[i];
                            out[j] = CLIPSHORT(tmp);
                        }
                    }
                }
                out += out_ch_count;
                in += in_channels;
                out_frames++;
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int16_t *out = data_mixed;
            while (out_frames < frames) {
                for (j = 0; j < out_ch_count; j++) {
                    for (i = 0; i < in_mux_channels; i++) {
                        if (in_ch_tab[i] == out_ch_tab[j]) {
                            int32_t tmp = (int32_t)out[j] + (int32_t)(in[i] >> 16);
                            out[j] = CLIPSHORT(tmp);
                        }
                    }
                }
                out += out_ch_count;
                in += in_channels;
                out_frames++;
            }
        }
        break;
    default:
        ALOGE("do_mixing_by_ch_mux() Invalid in_format:%#x out_format:%#x", in_format, out_format);
        break;
    }

    return out_frames;
}

//should be same channelCnt 2
int do_mixing_2ch(void *data_mixed,
        void *data_in, size_t frames,
        audio_format_t in_format, audio_format_t out_format)
{
    int i = 0;
    if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int32_t *out = data_mixed;
            int64_t tmp = 0;
            for (i = 0; i < frames * 2; i++) {
                tmp = (int64_t)*out + (int64_t)((*in++) << 16);
                *out++ = CLIPINT(tmp);
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int32_t *out = data_mixed;
            int64_t tmp = 0;
            for (i = 0; i < frames * 2; i++) {
                tmp = (int64_t)*out + (int64_t)*in++;
                *out++ = CLIPINT(tmp);
            }
        }
    } else if (out_format == AUDIO_FORMAT_PCM_16_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int16_t *out = data_mixed;
            int32_t tmp = 0;
            for (i = 0; i < frames * 2; i++) {
                tmp = (int32_t)*out + (int32_t)*in++;
                *out++ = CLIPSHORT(tmp);
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int16_t *out = data_mixed;
            int32_t tmp = 0;
            for (i = 0; i < frames * 2; i++) {
                tmp = (int32_t)*out + ((*in++) >> 16);
                *out++ = CLIPSHORT(tmp);
            }
        }
    } else {
        ALOGE("do_mixing_2ch invalid in_format:%#x out_format:%#x invalid", in_format, out_format);
        return 0;
    }
    return frames;
}

/* Mix a 2-channel input (AD) into the first two channels of a multi-channel main buffer.
 * data_mixed  : interleaved main buffer, has main_channels channels.
 * main_channels: channel count of the main buffer (must be >= 2).
 * data_in     : interleaved 2-channel input.
 * frames      : number of frames in the main buffer (data_in must have at least frames*2 samples).
 * in_format   : sample format of data_in.
 * out_format  : sample format of data_mixed.
 * Returns     : number of frames mixed.
 */
int do_mixing_2ch_to_multi_ch(void *data_mixed, int main_channels,
        void *data_in, size_t frames,
        audio_format_t in_format, audio_format_t out_format)
{
    if (main_channels < 2 || frames == 0) {
        return 0;
    }

    if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int32_t *out = data_mixed;
            for (size_t f = 0; f < frames ; f++) {
                int64_t tmp = (int64_t)out[0] + ((int64_t)in[0] << 16);
                out[0] = CLIPINT(tmp);
                tmp = (int64_t)out[1] + ((int64_t)in[1] << 16);
                out[1] = CLIPINT(tmp);
                in += 2;
                out += main_channels;
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int32_t *out = data_mixed;
            for (size_t f = 0; f < frames ; f++) {
                int64_t tmp = (int64_t)out[0] + (int64_t)in[0];
                out[0] = CLIPINT(tmp);
                tmp = (int64_t)out[1] + (int64_t)in[1];
                out[1] = CLIPINT(tmp);
                in += 2;
                out += main_channels;
            }
        } else {
            ALOGE("do_mixing_2ch_to_multi_ch invalid in_format:%#x out_format:%#x", in_format, out_format);
            return 0;
        }
    } else if (out_format == AUDIO_FORMAT_PCM_16_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int16_t *out = data_mixed;
            for (size_t f = 0; f < frames  ; f++) {
                int32_t tmp = (int32_t)out[0] + (int32_t)in[0];
                out[0] = CLIPSHORT(tmp);
                tmp = (int32_t)out[1] + (int32_t)in[1];
                out[1] = CLIPSHORT(tmp);
                in += 2;
                out += main_channels;
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int16_t *out = data_mixed;
            for (size_t f = 0; f < frames ; f++) {
                int32_t tmp = (int32_t)out[0] + (in[0] >> 16);
                out[0] = CLIPSHORT(tmp);
                tmp = (int32_t)out[1] + (in[1] >> 16);
                out[1] = CLIPSHORT(tmp);
                in += 2;
                out += main_channels;
            }
        } else {
            ALOGE("do_mixing_2ch_to_multi_ch invalid in_format:%#x out_format:%#x", in_format, out_format);
            return 0;
        }
    } else {
        ALOGE("do_mixing_2ch_to_multi_ch invalid in_format:%#x out_format:%#x", in_format, out_format);
        return 0;
    }
    return frames;
}

/* do mixing with specified channel count and should be same channel count*/
int do_mixing_specified_channel_cnt(void *data_mixed,
        void *data_in, size_t frames,
        audio_format_t in_format, audio_format_t out_format,
        unsigned int channel_cnt)
{
    if (0 == channel_cnt || 0 == frames) {
        return 0;
    }
    int i = 0;
    if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int32_t *out = data_mixed;
            int64_t tmp = 0;
            for (i = 0; i < frames * channel_cnt; i++) {
                tmp = (int64_t)*out + (int64_t)((*in++) << 16);
                *out++ = CLIPINT(tmp);
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int32_t *out = data_mixed;
            int64_t tmp = 0;
            for (i = 0; i < frames * channel_cnt; i++) {
                tmp = (int64_t)*out + (int64_t)*in++;
                *out++ = CLIPINT(tmp);
            }
        }
    } else if (out_format == AUDIO_FORMAT_PCM_16_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = data_in;
            int16_t *out = data_mixed;
            int32_t tmp = 0;
            for (i = 0; i < frames * channel_cnt; i++) {
                tmp = (int32_t)*out + (int32_t)*in++;
                *out++ = CLIPSHORT(tmp);
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = data_in;
            int16_t *out = data_mixed;
            int32_t tmp = 0;
            for (i = 0; i < frames * channel_cnt; i++) {
                tmp = (int32_t)*out + ((*in++) >> 16);
                *out++ = CLIPSHORT(tmp);
            }
        }
    } else {
        ALOGE("do_mixing_specified_channel_cnt invalid in_format:%#x out_format:%#x invalid", in_format, out_format);
        return 0;
    }
    return frames;
}

// 2->8ch, 32bit, in out no overlap
int extend_channel_2_8(void *data_out, void *data_in,
        size_t frames, int ch_cnt_out, int ch_cnt_in)
{
    (void) ch_cnt_out;
    (void) ch_cnt_in;
    int32_t *in = (int32_t *)data_in;
    int32_t *out = (int32_t *)data_out;
    int32_t Lval = 0, Rval = 0;
    uint i = 0 , j = 0;

    for (i = 0; i < frames; i++) {
        Lval = *in++;
        Rval = *in++;
        for (j = 0; j < 4; j++) {
            *out++ = Lval;
            *out++ = Rval;
        }
    }
    return 0;
}

int extend_channel_5_8(void *data_out, void *data_in,
        size_t frames, int ch_cnt_out, int ch_cnt_in)
{
    (void) ch_cnt_out;
    (void) ch_cnt_in;
    int32_t *out = data_out;
    int32_t *in = data_in;
    uint i = 0;
    for (i = 0; i < frames; i++) {
        out[8 * i] = in[5 * i + 2];
        out[8 * i + 1] = in[5 * i + 3];
        out[8 * i + 2] = in[5 * i];
        out[8 * i + 3] = in[5 * i + 1];
        out[8 * i + 4] = in[5 * i + 4];
        out[8 * i + 5] = 0;
        out[8 * i + 6] = 0;
        out[8 * i + 7] = 0;
    }

    return 0;
}


int processing_and_convert(void *data_mixed,
        void *data_sys, size_t frames,
        struct audioCfg inCfg, struct audioCfg mixerCfg)
{
    if (data_mixed == NULL || data_sys == NULL) {
        ALOGE("%s(), NULL pointer", __func__);
        return -EINVAL;
    }

    if (inCfg.format == AUDIO_FORMAT_PCM_16_BIT && mixerCfg.format == AUDIO_FORMAT_PCM_32_BIT
            && inCfg.channelCnt == 2 && mixerCfg.channelCnt == 8) {
        ch2_ch8_n_b16_b32(data_mixed, data_sys, frames);
    } else {
        ALOGE("%s(), not support", __func__);
    }

    return 0;
}

/*
 * convert L R C LFE *** -> L R LFE C **
 *
 */
void channel_layout_swap_center_lfe(void * data, int size, int channels, audio_format_t audio_format) {
    int i = 0;
    int frames = 0;

    if (data == NULL) {
        ALOGE("%s(), NULL pointer", __func__);
        return;
    }
    if (channels == 0 || size <= 0) {
        ALOGE("%s() channels=%d size=%d", __func__, channels, size);
        return;
    }

    if (audio_format == AUDIO_FORMAT_PCM_16_BIT) {
        int16_t *in_buf = data;
        int16_t temp = 0;
        frames = size / (channels * 2);
        for (i = 0; i < frames; i++) {
            temp = in_buf[channels * i + 2];
            in_buf[channels * i + 2] = in_buf[channels * i + 3];
            in_buf[channels * i + 3] = temp;
        }
    } else if (audio_format == AUDIO_FORMAT_PCM_32_BIT) {
        int32_t *in_buf = data;
        int32_t temp = 0;
        frames = size / (channels * 4);
        for (i = 0; i < frames; i++) {
            temp = in_buf[channels * i + 2];
            in_buf[channels * i + 2] = in_buf[channels * i + 3];
            in_buf[channels * i + 3] = temp;
        }
    }
}

int init_aml_pcm_mixer(aml_pcm_mixing_st *p_mixer, const struct audioCfg *p_mixer_cfg, int mixed_frames)
{
    int i = 0;

    memset(p_mixer, 0, sizeof(*p_mixer));
    p_mixer->mixed_frame_size = p_mixer_cfg->channelCnt * audio_bytes_per_sample(p_mixer_cfg->format);
    p_mixer->mixed_buf_size = mixed_frames * p_mixer->mixed_frame_size;
    p_mixer->mixed_frames = mixed_frames;
    p_mixer->mixed_buf = aml_audio_realloc(p_mixer->mixed_buf, p_mixer->mixed_buf_size);
    if (p_mixer->mixed_buf == NULL) {
        AM_LOGE("allocate mixed_buf no memory");
        return -1;
    }
    p_mixer->limiter = NULL;
    p_mixer->limiter_enable = false;
    p_mixer->pre_gain = 1.0f;
    memcpy(&p_mixer->cfg, p_mixer_cfg, sizeof(p_mixer->cfg));
    AM_LOGI("channelCnt %d, format %d, mixed_frames %d, mixed_buf_size %d",
        p_mixer_cfg->channelCnt, p_mixer_cfg->format, mixed_frames, p_mixer->mixed_buf_size);

    return 0;
}


void deinit_aml_pcm_mixer(aml_pcm_mixing_st *p_mixer)
{
    if (p_mixer == NULL) {
        return;
    }
    if (p_mixer->limiter) {
        aml_audio_limiter_free(p_mixer->limiter);
        p_mixer->limiter = NULL;
    }
    if (p_mixer->limiter_buf) {
        aml_audio_free(p_mixer->limiter_buf);
        p_mixer->limiter_buf = NULL;
    }
    if (!p_mixer->mixed_buf_is_static) {
        if (p_mixer->mixed_buf) {
            aml_audio_free(p_mixer->mixed_buf);
        }
        aml_planar_free_buf(&p_mixer->mixed_planar_buf);
    }
    if (p_mixer->format_buf) {
        aml_audio_free(p_mixer->format_buf);
    }
    if (p_mixer->channel_buf) {
        aml_audio_free(p_mixer->channel_buf);
    }
    memset(p_mixer, 0, sizeof(*p_mixer));
}

int pcm_mixer_enable_limiter(aml_pcm_mixing_st *p_mixer, bool enable)
{
    int ret = 0;

    if (p_mixer == NULL) {
        ALOGE("%s fail, p_mixer is NULL", __func__);
        return -1;
    }
    if (enable == p_mixer->limiter_enable) {
        ALOGV("%s enable status %d does NOT change", __func__, enable);
        return -1;
    }

    if (enable && p_mixer->limiter == NULL) {
        ALOGE("%s : pcm_mixer_set_limiter first !", __func__);
        return -1;
    }

    ret = aml_audio_limiter_enable(p_mixer->limiter, enable);
    if (ret != 0) {
        ALOGE("%s : aml_audio_limiter_enable fail", __func__);
    } else {
        ALOGI("%s mixer %p, enable %d, ok", __func__, (void *)p_mixer, enable);
    }
    p_mixer->limiter_enable = enable;
    return ret;
}

int pcm_mixer_set_limiter(aml_pcm_mixing_st *p_mixer, float peak_level, int proc_frames, int release_time_ms, audio_format_t format)
{
    int ret = 0;
    if (p_mixer == NULL) {
        ALOGE("%s fail, p_mixer is NULL", __func__);
        return -1;
    }

    /*
     * mixer will attenuate data first, then limiter boost back after process.
     * If source data precision is low, then the final data precision is awful.
    */
    if (format != AUDIO_FORMAT_PCM_FLOAT && format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGE("%s : not support format %d", __func__, format);
        return -1;
    }

    if (peak_level <= 0 || peak_level >= 1.0) {
        ALOGE("%s : invalid peak_level %f", __func__, peak_level);
        return -1;
    }
    if (proc_frames <= 0) {
        ALOGE("%s : invalid proc_frames %d", __func__, proc_frames);
        return -1;
    }

    if (p_mixer->limiter == NULL) {
        p_mixer->limiter = aml_audio_limiter_new(format);
        if (p_mixer->limiter == NULL) {
            ALOGE("%s : aml_audio_limiter_new fail", __func__);
            return -1;
        }
    }
    ret = aml_audio_limiter_set(p_mixer->limiter, peak_level, 1, release_time_ms, proc_frames);
    if (ret != 0) {
        ALOGE("%s : aml_audio_limiter_set fail", __func__);
        aml_audio_limiter_free(p_mixer->limiter);
        p_mixer->limiter = NULL;
        p_mixer->pre_gain = 1.0f;
        return -1;
    }

    p_mixer->limiter_format = format;
    p_mixer->pre_gain = peak_level;
    return ret;
}

static int pcm_mixer_check_limiter_buffer(aml_pcm_mixing_st *p_mixer)
{
    int ret = 0;
    int channels = p_mixer->cfg.channelCnt;
    int frame_num = p_mixer->mixed_frames;
    audio_format_t format = p_mixer->limiter_format;
    size_t req_buf_size = frame_num * channels * audio_bytes_per_sample(format);

    ret = aml_audio_check_and_realloc(&p_mixer->limiter_buf, &p_mixer->limiter_buf_size, req_buf_size);
    if ((ret != 0) || (p_mixer->limiter_buf == NULL)) {
        AM_LOGE("allocate limiter_buf(%d bytes) failed", req_buf_size);
    }
    return ret;
}

int pcm_mixer_mix_start(aml_pcm_mixing_st *p_mixer)
{
    if (p_mixer == NULL) {
        return -1;
    }
    p_mixer->first_mix = true;
    return 0;
}

int pcm_mixer_mix_end(aml_pcm_mixing_st *p_mixer)
{
    int ret = 0;
    if (p_mixer == NULL) {
        return -1;
    }

    if (p_mixer->limiter_enable) {
        void *dst_buf = p_mixer->mixed_buf;
        void *src_buf = p_mixer->limiter_buf;
        audio_format_t dst_format = p_mixer->cfg.format;
        audio_format_t src_format = p_mixer->limiter_format;
        int channels = p_mixer->cfg.channelCnt;
        int frame_num = p_mixer->mixed_frames;

        ret = pcm_mixer_check_limiter_buffer(p_mixer);
        if (ret != 0) {
            return ret;
        }
        src_buf = p_mixer->limiter_buf;

        if (p_mixer->first_mix && p_mixer->limiter_buf) {
            memset(p_mixer->limiter_buf, 0, p_mixer->limiter_buf_size);
        }
        aml_audio_limiter_process(p_mixer->limiter, dst_buf, dst_format, src_buf, src_format, channels, frame_num);
    } else {
        if (p_mixer->first_mix && p_mixer->mixed_buf) {
            memset(p_mixer->mixed_buf, 0, p_mixer->mixed_buf_size);
        }
    }
    p_mixer->first_mix = false;
    return ret;
}

static int pcm_mixer_first_mix(aml_pcm_mixing_st *p_mixer,
    const void *src_buf, const int in_samples, const audio_format_t format)
{
    int i = 0;
    int ret = 0;
    int sample_size = audio_bytes_per_sample(format);
    int req_samples = p_mixer->mixed_frames * p_mixer->cfg.channelCnt;
    uint8_t *p_zero_buf = NULL;

    if (p_mixer->limiter_enable) {
        if (format == AUDIO_FORMAT_PCM_32_BIT) {
            const int32_t *in = src_buf;
            int32_t *out = p_mixer->limiter_buf;
            for (i = 0; i < in_samples; i++) {
                *out++ = (*in++) * p_mixer->pre_gain;
            }
        } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
            const float *in = src_buf;
            float *out = p_mixer->limiter_buf;
            for (i = 0; i < in_samples; i++) {
                *out++ = (*in++) * p_mixer->pre_gain;
            }
        } else {
            ret = -1;
        }
        p_zero_buf = (uint8_t *)p_mixer->limiter_buf + in_samples * sample_size;
    } else {
        if (format == AUDIO_FORMAT_PCM_16_BIT
            || format == AUDIO_FORMAT_PCM_32_BIT
            || format == AUDIO_FORMAT_PCM_FLOAT) {
            memcpy(p_mixer->mixed_buf, src_buf, in_samples * sample_size);
        } else {
            ret = -1;
        }
        p_zero_buf = (uint8_t *)p_mixer->mixed_buf + in_samples * sample_size;
    }

    if (ret == 0 && in_samples < req_samples) {
        memset(p_zero_buf, 0, (req_samples - in_samples) * sample_size);
    }

    if (ret != 0) {
        AM_LOGE("not support format:0x%x", format);
    }
    return ret;
}

int pcm_mixer_add_data(aml_pcm_mixing_st *p_mixer, void *p_in_data, size_t in_frames, const struct audioCfg *p_in_cfg)
{
    int i = 0;
    int ret = 0;
    size_t req_buf_size = 0;
    void *data_src = p_in_data;
    void *mixer_src = p_in_data;
    bool limiter_enable = p_mixer->limiter_enable;

    audio_format_t in_format = p_in_cfg->format;
    uint32_t in_channelCnt = p_in_cfg->channelCnt;
    audio_channel_mask_t in_channelMask = p_in_cfg->channelMask;
    audio_format_t out_format = p_mixer->cfg.format;
    uint32_t out_channelCnt = p_mixer->cfg.channelCnt;
    audio_channel_mask_t out_channelMask = p_mixer->cfg.channelMask;

    if (in_frames > p_mixer->mixed_frames) {
        AM_LOGE("in_frames(%d > %d) is too large !", in_frames, p_mixer->mixed_frames);
        return -1;
    }
    if (out_channelCnt == 0 || in_channelCnt == 0) {
        AM_LOGE("invalid : out_channelCnt(%d) in_channelCnt(%d) !", out_channelCnt, in_channelCnt);
        return -1;
    }

    if (limiter_enable) {
        out_format = p_mixer->limiter_format;
        ret = pcm_mixer_check_limiter_buffer(p_mixer);
        if (ret != 0) {
            return ret;
        }
    }

    if (out_format != in_format) {
        req_buf_size = in_frames * audio_bytes_per_frame(in_channelCnt, out_format);
        ret = aml_audio_check_and_realloc(&p_mixer->format_buf, &p_mixer->format_buf_size, req_buf_size);
        if ((ret != 0) || (p_mixer->format_buf == NULL)) {
            AM_LOGE("allocate format_buf(%d bytes) failed", req_buf_size);
            return -1;
        }
        data_src = p_mixer->format_buf;
        memcpy_by_audio_format(data_src, out_format, p_in_data, in_format, in_channelCnt*in_frames);
    }

    if (in_channelMask == out_channelMask) {
        mixer_src = data_src;
    } else {
        int out_sample_size = audio_bytes_per_sample(out_format);
        req_buf_size = out_sample_size * out_channelCnt * in_frames;
        ret = aml_audio_check_and_realloc(&p_mixer->channel_buf, &p_mixer->channel_buf_size, req_buf_size);
        if ((ret != 0) || (p_mixer->channel_buf == NULL)) {
            AM_LOGE("allocate channel_buf(%d bytes) failed", req_buf_size);
            return -1;
        }
        mixer_src = p_mixer->channel_buf;
        memcpy_by_channel_mask(mixer_src, out_channelMask, data_src, in_channelMask, out_sample_size, in_frames);
    }

    if (p_mixer->first_mix) {
        pcm_mixer_first_mix(p_mixer, mixer_src, in_frames * out_channelCnt, out_format);
        p_mixer->first_mix = false;
        return in_frames;
    }

    if (limiter_enable) {
        if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = mixer_src;
            int32_t *out = p_mixer->limiter_buf;
            int64_t tmp = 0;
            for (i = 0; i < in_frames * out_channelCnt; i++) {
                tmp = (int64_t)*out + ((int64_t)*in++) * p_mixer->pre_gain;
                *out++ = CLIPINT(tmp);
            }
        } else if (out_format == AUDIO_FORMAT_PCM_FLOAT) {
            float *in = mixer_src;
            float *out = p_mixer->limiter_buf;
            for (i = 0; i < in_frames * out_channelCnt; i++) {
                *out = clamp_float(*out + (*in++) * p_mixer->pre_gain);
                out++;
            }
        } else {
            AM_LOGE("not support limiter format:0x%x", out_format);
            return -1;
        }
    } else {
        if (out_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *in = mixer_src;
            int16_t *out = p_mixer->mixed_buf;
            int64_t tmp = 0;
            for (i = 0; i < in_frames * out_channelCnt; i++) {
                tmp = (int64_t)*out + (int64_t)*in++;
                *out++ = CLIPSHORT(tmp);
            }
        } else if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *in = mixer_src;
            int32_t *out = p_mixer->mixed_buf;
            int64_t tmp = 0;
            for (i = 0; i < in_frames * out_channelCnt; i++) {
                tmp = (int64_t)*out + (int64_t)*in++;
                *out++ = CLIPINT(tmp);
            }
        } else if (out_format == AUDIO_FORMAT_PCM_FLOAT) {
            float *in = mixer_src;
            float *out = p_mixer->mixed_buf;
            for (i = 0; i < in_frames * out_channelCnt; i++) {
                *out = clamp_float(*out + *in);
                out++;
                in++;
            }
        } else {
            AM_LOGE("not support p_mixer format:0x%x", out_format);
            return -1;
        }
    }
    return in_frames;
}

/*
 * Reduce unnecessary memory usage and mixing.
 *
 * "static_pcm_mix_end" should be called after "static_pcm_mix_start"
*/
void static_pcm_mixer_start(aml_pcm_mixing_st *p_mixer, const struct audioCfg *p_data_cfg, void *p_in_data, size_t data_bytes)
{
    if (p_mixer == NULL || p_data_cfg == NULL || p_in_data == NULL) {
        return;
    }
    p_mixer->mixed_frame_size = p_data_cfg->channelCnt * audio_bytes_per_sample(p_data_cfg->format);
    p_mixer->mixed_buf_size = data_bytes;
    p_mixer->mixed_frames = data_bytes/p_mixer->mixed_frame_size;
    p_mixer->mixed_buf = p_in_data;
    p_mixer->mixed_buf_is_static = true;

    // If limiter enabled, should flush limiter internal delay buffer when channel count changed.
    if (p_data_cfg->channelCnt != p_mixer->cfg.channelCnt && p_mixer->limiter_enable) {
        AM_LOGI("channelCnt change from %d to %d, limiter_enable, should flush mixer", \
            p_mixer->cfg.channelCnt, p_data_cfg->channelCnt);
        pcm_mixer_flush(p_mixer);
    }
    memcpy(&p_mixer->cfg, p_data_cfg, sizeof(p_mixer->cfg));

    if (p_mixer->limiter_enable) {
        p_mixer->first_mix = true;
        pcm_mixer_add_data(p_mixer, p_mixer->mixed_buf, p_mixer->mixed_frames, p_data_cfg);
    } else {
        p_mixer->first_mix = false;
    }
}

void static_pcm_mixer_end(aml_pcm_mixing_st *p_mixer)
{
    if (p_mixer && p_mixer->mixed_buf_is_static) {
        if (p_mixer->limiter_enable) {
            void *dst_buf = p_mixer->mixed_buf;
            void *src_buf = p_mixer->limiter_buf;
            audio_format_t dst_format = p_mixer->cfg.format;
            audio_format_t src_format = p_mixer->limiter_format;
            int channels = p_mixer->cfg.channelCnt;
            int frame_num = p_mixer->mixed_frames;

            aml_audio_limiter_process(p_mixer->limiter, dst_buf, dst_format, src_buf, src_format, channels, frame_num);
        }
        p_mixer->mixed_frame_size = 0;
        p_mixer->mixed_buf_size = 0;
        p_mixer->mixed_frames = 0;
        p_mixer->mixed_buf = NULL;
        p_mixer->mixed_buf_is_static = false;
        p_mixer->first_mix = false;
    }
}


int planar_pcm_mixer_add_data(aml_pcm_mixing_st *p_mixer, const aml_planar_buf_st *p_input_buf, bool unlimited_float)
{
    int i = 0;
    int j = 0;
    int ret = 0;
    int in_frames = 0;
    int mix_frames = 0;
    size_t req_buf_size = 0;
    const aml_planar_buf_st *p_planar_src = NULL;
    aml_planar_buf_st *p_planar_dst = NULL;
    void *data_dst = NULL;
    const void *data_src = NULL;

    if (p_mixer == NULL || p_input_buf == NULL) {
        AM_LOGE("invalid p_mixer %p, p_input_buf %p", p_mixer, p_input_buf);
        return -1;
    }
    p_planar_src = p_input_buf;
    p_planar_dst = &p_mixer->mixed_planar_buf;
    in_frames = p_planar_src->per_ch_frames;
    mix_frames = p_planar_dst->per_ch_frames;

    audio_format_t in_format = p_planar_src->format;
    uint32_t in_channelCnt = p_planar_src->ch_num;
    audio_format_t out_format = p_planar_dst->format;
    uint32_t out_channelCnt = p_planar_dst->ch_num;

    if (in_frames > mix_frames) {
        AM_LOGE("in_frames(%d > %d) is too large !", in_frames, mix_frames);
        return -1;
    }
    if (out_channelCnt == 0 || in_channelCnt == 0 || in_channelCnt > out_channelCnt) {
        AM_LOGE("invalid : out_channelCnt(%d) in_channelCnt(%d) !", out_channelCnt, in_channelCnt);
        return -1;
    }

    for (i = 0; i < in_channelCnt; i++) {
        data_src = p_planar_src->ch_data[i];
        data_dst = p_planar_dst->ch_data[i];
        if (out_format != in_format) {
            req_buf_size = in_frames * audio_bytes_per_sample(out_format);
            ret = aml_audio_check_and_realloc(&p_mixer->format_buf, &p_mixer->format_buf_size, req_buf_size);
            if ((ret != 0) || (p_mixer->format_buf == NULL)) {
                AM_LOGE("allocate format_buf(%zu bytes) failed", req_buf_size);
                return -1;
            }
            memcpy_by_audio_format(p_mixer->format_buf, out_format, data_src, in_format, in_frames);
            data_src = p_mixer->format_buf;
        }

        if (out_format == AUDIO_FORMAT_PCM_16_BIT) {
            const int16_t *in = data_src;
            int16_t *out = data_dst;
            int32_t tmp = 0;
            for (j = 0; j < in_frames; j++) {
                tmp = (int32_t)*out + (int32_t)*in++;
                *out++ = CLIPSHORT(tmp);
            }
        } else if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
            const int32_t *in = data_src;
            int32_t *out = data_dst;
            int64_t tmp = 0;
            for (j = 0; j < in_frames; j++) {
                tmp = (int64_t)*out + (int64_t)*in++;
                *out++ = CLIPINT(tmp);
            }
        } else if (out_format == AUDIO_FORMAT_PCM_FLOAT) {
            const float *in = data_src;
            float *out = data_dst;
            if (unlimited_float) {
                for (j = 0; j < in_frames; j++) {
                    *out = *out + *in;
                    out++;
                    in++;
                }
            } else {
                for (j = 0; j < in_frames; j++) {
                    *out = clamp_float(*out + *in);
                    out++;
                    in++;
                }
            }
        } else {
            AM_LOGE("not support p_mixer format:0x%x", out_format);
            return -1;
        }
    }

    return in_frames;
}


void static_planar_pcm_mixer_start(aml_pcm_mixing_st *p_mixer, const aml_planar_buf_st *p_planar_buf)
{
    if (p_mixer == NULL || p_planar_buf == NULL) {
        return;
    }
    memcpy(&p_mixer->mixed_planar_buf, p_planar_buf, sizeof(*p_planar_buf));
    p_mixer->mixed_buf_is_static = true;
    p_mixer->first_mix = false;
}

void static_planar_pcm_mixer_end(aml_pcm_mixing_st *p_mixer)
{
    if (p_mixer && p_mixer->mixed_buf_is_static) {
        memset(&p_mixer->mixed_planar_buf, 0, sizeof(p_mixer->mixed_planar_buf));
        p_mixer->mixed_buf_is_static = false;
        p_mixer->first_mix = false;
    }
}

// return value unit : frame
int pcm_mixer_get_delay(aml_pcm_mixing_st *p_mixer)
{
    if (p_mixer == NULL) {
        return 0;
    }
    return aml_audio_limiter_get_delay(p_mixer->limiter);
}

// return true  : limiter is enabled
// return false : limiter is disabled
bool pcm_mixer_get_limiter_status(aml_pcm_mixing_st *p_mixer)
{
    if (p_mixer == NULL) {
        return false;
    }
    return p_mixer->limiter_enable;
}

int pcm_mixer_flush(aml_pcm_mixing_st *p_mixer)
{
    if (p_mixer == NULL) {
        return -1;
    }

    if (p_mixer->limiter && p_mixer->limiter_enable) {
        aml_audio_limiter_flush(p_mixer->limiter);
    }

    if (p_mixer->channel_buf && p_mixer->channel_buf_size > 0) {
        memset(p_mixer->channel_buf, 0, p_mixer->channel_buf_size);
    }
    if (p_mixer->format_buf && p_mixer->format_buf_size > 0) {
        memset(p_mixer->format_buf, 0, p_mixer->format_buf_size);
    }
    if (p_mixer->limiter_buf && p_mixer->limiter_buf_size > 0) {
        memset(p_mixer->limiter_buf, 0, p_mixer->limiter_buf_size);
    }
    ALOGI("%s ok", __func__);
    return 0;
}


void init_aml_pcm_downmix(aml_pcm_downmix_st *p_downmix)
{
    int i = 0;

    memset(p_downmix, 0, sizeof(*p_downmix));
    for (i = 0; i < MAX_INPUT_CHANNELS_SUPPORTED; i++) {
        p_downmix->mMatrix[i][0] = 0;
        p_downmix->mMatrix[i][1] = 0;
    }
    p_downmix->mInputChannelMask = AUDIO_CHANNEL_NONE;
    p_downmix->mLastValidChannelIndexPlusOne = 0;
    p_downmix->mInputChannelCount = 0;
}

void deinit_aml_pcm_downmix(aml_pcm_downmix_st *p_downmix)
{
    if (p_downmix->output_buf) {
        aml_audio_free(p_downmix->output_buf);
    }
    memset(p_downmix, 0, sizeof(*p_downmix));
}


/*
 * reference : system/media/audio_utils/include/audio_utils/ChannelMix.h
*/
static bool specificProcess_16bit(const int16_t *src, int16_t *dst, size_t frameCount, int channelCount)
{
    while (frameCount > 0) {
        int64_t ch[2]; // left, right
        if (channelCount == 4) { // QUAD
            // sample at index 0 is FL
            // sample at index 1 is FR
            // sample at index 2 is RL (or SL)
            // sample at index 3 is RR (or SR)
            // FL + RL
            ch[0] = src[0] + src[2] * MINUS_3_DB_IN_FLOAT;
            // FR + RR
            ch[1] = src[1] + src[3] * MINUS_3_DB_IN_FLOAT;
        } else if  (channelCount == 6) { // 5.1
            // sample at index 0 is FL
            // sample at index 1 is FR
            // sample at index 2 is FC
            // sample at index 3 is LFE
            // sample at index 4 is RL (or SL)
            // sample at index 5 is RR (or SR)
            const int64_t centerPlusLfeContrib = src[2] + src[3] * MINUS_3_DB_IN_FLOAT;
            // FL + RL + centerPlusLfeContrib
            ch[0] = src[0] + (src[4] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
            // FR + RR + centerPlusLfeContrib
            ch[1] = src[1] + (src[5] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
        } else if (channelCount == 8) { // 7.1
            // sample at index 0 is FL
            // sample at index 1 is FR
            // sample at index 2 is FC
            // sample at index 3 is LFE
            // sample at index 4 is RL
            // sample at index 5 is RR
            // sample at index 6 is SL
            // sample at index 7 is SR
            const int64_t centerPlusLfeContrib = src[2] + src[3] * MINUS_3_DB_IN_FLOAT;
            // FL + RL + SL + centerPlusLfeContrib
            ch[0] = src[0] + (src[4] + src[6] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
            // FR + RR + SR + centerPlusLfeContrib
            ch[1] = src[1] + (src[5] + src[7] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
        } else {
            return false;
        }
        dst[0] = CLIPSHORT(ch[0]);
        dst[1] = CLIPSHORT(ch[1]);

        src += channelCount;
        dst += 2;
        --frameCount;
    }
    return true;
}


static bool specificProcess_32bit(const int32_t *src, int32_t *dst, size_t frameCount, int channelCount)
{
    while (frameCount > 0) {
        int64_t ch[2]; // left, right
        if (channelCount == 4) { // QUAD
            // sample at index 0 is FL
            // sample at index 1 is FR
            // sample at index 2 is RL (or SL)
            // sample at index 3 is RR (or SR)
            // FL + RL
            ch[0] = src[0] + src[2] * MINUS_3_DB_IN_FLOAT;
            // FR + RR
            ch[1] = src[1] + src[3] * MINUS_3_DB_IN_FLOAT;
        } else if (channelCount == 6) { // 5.1
            // sample at index 0 is FL
            // sample at index 1 is FR
            // sample at index 2 is FC
            // sample at index 3 is LFE
            // sample at index 4 is RL (or SL)
            // sample at index 5 is RR (or SR)
            const int64_t centerPlusLfeContrib = src[2] + src[3] * MINUS_3_DB_IN_FLOAT;
            // FL + RL + centerPlusLfeContrib
            ch[0] = src[0] + (src[4] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
            // FR + RR + centerPlusLfeContrib
            ch[1] = src[1] + (src[5] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
        } else if (channelCount == 8) { // 7.1
            // sample at index 0 is FL
            // sample at index 1 is FR
            // sample at index 2 is FC
            // sample at index 3 is LFE
            // sample at index 4 is RL
            // sample at index 5 is RR
            // sample at index 6 is SL
            // sample at index 7 is SR
            const int64_t centerPlusLfeContrib = src[2] + src[3] * MINUS_3_DB_IN_FLOAT;
            // FL + RL + SL + centerPlusLfeContrib
            ch[0] = src[0] + (src[4] + src[6] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
            // FR + RR + SR + centerPlusLfeContrib
            ch[1] = src[1] + (src[5] + src[7] + centerPlusLfeContrib) * MINUS_3_DB_IN_FLOAT;
        } else {
            return false;
        }
        dst[0] = CLIPINT(ch[0]);
        dst[1] = CLIPINT(ch[1]);

        src += channelCount;
        dst += 2;
        --frameCount;
    }
    return true;
}


static bool setInputChannelMask(aml_pcm_downmix_st *p_downmix, audio_channel_mask_t inputChannelMask)
{
    float (*mMatrix)[2] = p_downmix->mMatrix;

    if (p_downmix->mInputChannelMask != inputChannelMask) {
        if (inputChannelMask & ~((1 << MAX_INPUT_CHANNELS_SUPPORTED) - 1)) {
            return false;  // not channel position mask, or has unknown channels.
        }

        // Compute at what index each channel is: samples will be in the following order:
        //     FL  FR  FC    LFE     BL  BR  BC    SL  SR
        //
        // Prior to API 32, use of downmix resulted in channels being scaled in half amplitude.
        // We now use a compliant downmix matrix for 5.1 with the following standards:
        // ITU-R 775-2, ATSC A/52, ETSI TS 101 154, IEC 14496-3, which is unity gain for the
        // front left and front right channel contribution.
        //
        // For 7.1 to 5.1 we set equal contributions for the side and back channels
        // which follow Dolby downmix recommendations.
        //
        // We add contributions from the LFE into the L and R channels
        // at a weight of 0.5 (rather than the power preserving 0.707)
        // which is to ensure that headphones can still experience LFE
        // with lesser risk of speaker overload.
        //
        // Note: geometrically left and right channels contribute only to the corresponding
        // left and right outputs respectively.  Geometrically center channels contribute
        // to both left and right outputs, so they are scaled by 0.707 to preserve power.
        //
        //    (transfer matrix)
        //     FL  FR  FC    LFE    BL    BR       BC  SL     SR
        //     1.0     0.707 0.5    0.707       0.5 0.707
        //         1.0 0.707 0.5         0.707 0.5         0.707
        int index = 0;
        const float COEF_25 = 0.2508909536f;
        const float COEF_35 = 0.3543928915f;
        const float COEF_36 = 0.3552343859f;
        const float COEF_61 = 0.6057043428f;
        for (unsigned tmp = inputChannelMask; tmp != 0; ++index) {
            const unsigned lowestBit = tmp & -(signed)tmp;
            switch (lowestBit) {
                case AUDIO_CHANNEL_OUT_FRONT_LEFT:
                case AUDIO_CHANNEL_OUT_TOP_FRONT_LEFT:
                case AUDIO_CHANNEL_OUT_BOTTOM_FRONT_LEFT:
                    mMatrix[index][0] = 1.f;
                    mMatrix[index][1] = 0.f;
                    break;
                case AUDIO_CHANNEL_OUT_SIDE_LEFT:
                case AUDIO_CHANNEL_OUT_BACK_LEFT:
                case AUDIO_CHANNEL_OUT_TOP_BACK_LEFT:
                case AUDIO_CHANNEL_OUT_FRONT_WIDE_LEFT: // FRONT_WIDE closer to SIDE.
                    mMatrix[index][0] = MINUS_3_DB_IN_FLOAT;
                    mMatrix[index][1] = 0.f;
                    break;
                case AUDIO_CHANNEL_OUT_FRONT_RIGHT:
                case AUDIO_CHANNEL_OUT_TOP_FRONT_RIGHT:
                case AUDIO_CHANNEL_OUT_BOTTOM_FRONT_RIGHT:
                    mMatrix[index][0] = 0.f;
                    mMatrix[index][1] = 1.f;
                    break;
                case AUDIO_CHANNEL_OUT_SIDE_RIGHT:
                case AUDIO_CHANNEL_OUT_BACK_RIGHT:
                case AUDIO_CHANNEL_OUT_TOP_BACK_RIGHT:
                case AUDIO_CHANNEL_OUT_FRONT_WIDE_RIGHT: // FRONT_WIDE closer to SIDE.
                    mMatrix[index][0] = 0.f;
                    mMatrix[index][1] = MINUS_3_DB_IN_FLOAT;
                    break;
                case AUDIO_CHANNEL_OUT_FRONT_CENTER:
                case AUDIO_CHANNEL_OUT_TOP_FRONT_CENTER:
                case AUDIO_CHANNEL_OUT_BOTTOM_FRONT_CENTER:
                    mMatrix[index][0] = mMatrix[index][1] = MINUS_3_DB_IN_FLOAT;
                    break;
                case AUDIO_CHANNEL_OUT_TOP_SIDE_LEFT:
                    mMatrix[index][0] = COEF_61;
                    mMatrix[index][1] = 0.f;
                    break;
                case AUDIO_CHANNEL_OUT_TOP_SIDE_RIGHT:
                    mMatrix[index][0] = 0.f;
                    mMatrix[index][1] = COEF_61;
                    break;
                case AUDIO_CHANNEL_OUT_FRONT_LEFT_OF_CENTER:
                    mMatrix[index][0] = COEF_61;
                    mMatrix[index][1] = COEF_25;
                    break;
                case AUDIO_CHANNEL_OUT_FRONT_RIGHT_OF_CENTER:
                    mMatrix[index][0] = COEF_25;
                    mMatrix[index][1] = COEF_61;
                    break;
                case AUDIO_CHANNEL_OUT_TOP_CENTER:
                    mMatrix[index][0] = mMatrix[index][1] = COEF_36;
                    break;
                case AUDIO_CHANNEL_OUT_TOP_BACK_CENTER:
                    mMatrix[index][0] = mMatrix[index][1] = COEF_35;
                    break;
                case AUDIO_CHANNEL_OUT_LOW_FREQUENCY_2:
                    mMatrix[index][0] = 0.f;
                    mMatrix[index][1] = MINUS_3_DB_IN_FLOAT;
                    break;
                case AUDIO_CHANNEL_OUT_LOW_FREQUENCY:
                    if (inputChannelMask & AUDIO_CHANNEL_OUT_LOW_FREQUENCY_2) {
                        mMatrix[index][0] = MINUS_3_DB_IN_FLOAT;
                        mMatrix[index][1] = 0.f;
                        break;
                    }
                    FALLTHROUGH_INTENDED;
                case AUDIO_CHANNEL_OUT_BACK_CENTER:
                    mMatrix[index][0] = mMatrix[index][1] = 0.5f;
                    break;
            }
            tmp ^= lowestBit;
        }
        p_downmix->mInputChannelMask = inputChannelMask;
        // Note: mLastValidChannelIndexPlusOne is the same as mInputChannelCount for
        // this particular matrix, as it has a nonzero column for every channel position.
        p_downmix->mInputChannelCount = index;
        p_downmix->mLastValidChannelIndexPlusOne = index;
    }
    return true;
}


static bool matrixProcess_16bit(aml_pcm_downmix_st *p_downmix, const int16_t *src, int16_t *dst, size_t frameCount)
{
    // matrix multiply
    if (p_downmix->mInputChannelMask == AUDIO_CHANNEL_NONE) return false;
    while (frameCount) {
        int64_t ch[2] = {0, 0}; // left, right
        for (size_t i = 0; i < p_downmix->mLastValidChannelIndexPlusOne; ++i) {
            ch[0] += p_downmix->mMatrix[i][0] * src[i];
            ch[1] += p_downmix->mMatrix[i][1] * src[i];
        }

        dst[0] = CLIPSHORT(ch[0]);
        dst[1] = CLIPSHORT(ch[1]);
        src += p_downmix->mInputChannelCount;
        dst += 2;
        --frameCount;
    }
    return true;
}


static bool matrixProcess_32bit(aml_pcm_downmix_st *p_downmix, const int32_t *src, int32_t *dst, size_t frameCount)
{
    // matrix multiply
    if (p_downmix->mInputChannelMask == AUDIO_CHANNEL_NONE) return false;
    while (frameCount) {
        int64_t ch[2] = {0, 0}; // left, right
        for (size_t i = 0; i < p_downmix->mLastValidChannelIndexPlusOne; ++i) {
            ch[0] += p_downmix->mMatrix[i][0] * src[i];
            ch[1] += p_downmix->mMatrix[i][1] * src[i];
        }

        dst[0] = CLIPINT(ch[0]);
        dst[1] = CLIPINT(ch[1]);
        src += p_downmix->mInputChannelCount;
        dst += 2;
        --frameCount;
    }
    return true;
}

static bool processSwitch_16bit(aml_pcm_downmix_st *p_downmix, const int16_t *src, int16_t *dst, size_t frameCount)
{
    switch (p_downmix->mInputChannelMask) {
        case AUDIO_CHANNEL_OUT_QUAD_BACK:
        case AUDIO_CHANNEL_OUT_QUAD_SIDE:
            return specificProcess_16bit(src, dst, frameCount, 4);
        case AUDIO_CHANNEL_OUT_5POINT1_BACK:
        case AUDIO_CHANNEL_OUT_5POINT1_SIDE:
            return specificProcess_16bit(src, dst, frameCount, 6);
        case AUDIO_CHANNEL_OUT_7POINT1:
            return specificProcess_16bit(src, dst, frameCount, 8);
        default:
            break; // handled below.
    }

    return matrixProcess_16bit(p_downmix, src, dst, frameCount);
}


static bool processSwitch_32bit(aml_pcm_downmix_st *p_downmix, const int32_t *src, int32_t *dst, size_t frameCount)
{
    switch (p_downmix->mInputChannelMask) {
        case AUDIO_CHANNEL_OUT_QUAD_BACK:
        case AUDIO_CHANNEL_OUT_QUAD_SIDE:
            return specificProcess_32bit(src, dst, frameCount, 4);
        case AUDIO_CHANNEL_OUT_5POINT1_BACK:
        case AUDIO_CHANNEL_OUT_5POINT1_SIDE:
            return specificProcess_32bit(src, dst, frameCount, 6);
        case AUDIO_CHANNEL_OUT_7POINT1:
            return specificProcess_32bit(src, dst, frameCount, 8);
        default:
            break; // handled below.
    }

    return matrixProcess_32bit(p_downmix, src, dst, frameCount);
}


/*
 * FIXME : Maybe we should use Android Downmix regardless of latency/performance.
 *
 * Reference : system/media/audio_utils/include/audio_utils/ChannelMix.h
*/
int do_downmix_to_2ch(aml_pcm_downmix_st *p_downmix, void *data_in, size_t in_frames, struct audioCfg *p_in_cfg)
{
    int ret = 0;
    audio_format_t out_format = p_in_cfg->format;
    uint32_t in_channelCnt = p_in_cfg->channelCnt;
    int req_buf_size = in_frames * 2 * audio_bytes_per_sample(out_format);

    ret = aml_audio_check_and_realloc(&p_downmix->output_buf, &p_downmix->output_buf_size, req_buf_size);
    if ((ret != 0) || (p_downmix->output_buf == NULL)) {
        AM_LOGE("allocate output_buf(%d bytes) failed", req_buf_size);
        return -1;
    }

    if (in_channelCnt == 2) {
        memcpy(p_downmix->output_buf, data_in, req_buf_size);
        return 0;
    }

    if ((out_format != AUDIO_FORMAT_PCM_16_BIT) && (out_format != AUDIO_FORMAT_PCM_32_BIT)) {
        AM_LOGE("not support output format 0x%x", out_format);
        return -1;
    }
    if (setInputChannelMask(p_downmix, p_in_cfg->channelMask) != true) {
        AM_LOGE("setInputChannelMask(0x%x) failed !", p_in_cfg->channelMask);
        return -1;
    }

    if (out_format == AUDIO_FORMAT_PCM_16_BIT) {
        ret = processSwitch_16bit(p_downmix, data_in, p_downmix->output_buf, in_frames);
    } else if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
        ret = processSwitch_32bit(p_downmix, data_in, p_downmix->output_buf, in_frames);
    }
    return ret;
}

/*----------------------------------------------------------------------------
 * Downmix_foldFrom7Point1()
 *----------------------------------------------------------------------------
 * Purpose:
 * downmix a 7.1 signal to stereo
 *
 * Inputs:
 *  pSrc       7.1 audio samples to downmix
 *  numFrames  the number of 7.1 frames to downmix
 *  accumulate whether to mix (when true) the result of the downmix with the contents of pDst,
 *               or overwrite pDst (when false)
 *
 * Outputs:
 *  pDst       downmixed stereo audio samples
 *
 *----------------------------------------------------------------------------
 */
void Downmix_foldFrom7Point1(float *pSrc, float *pDst, size_t numFrames, bool accumulate) {
    float lt, rt, centerPlusLfeContrib; // samples in Q19.12 format
    // sample at index 0 is FL
    // sample at index 1 is FR
    // sample at index 2 is FC
    // sample at index 3 is LFE
    // sample at index 4 is RL
    // sample at index 5 is RR
    // sample at index 6 is SL
    // sample at index 7 is SR
    // code is mostly duplicated between the two values of accumulate to avoid repeating the test
    // for every sample
    if (accumulate) {
        while (numFrames) {
            // centerPlusLfeContrib = FC(-3dB) + LFE(-3dB)
            centerPlusLfeContrib = (pSrc[2] * MINUS_3_DB_IN_FLOAT)
                    + (pSrc[3] * MINUS_3_DB_IN_FLOAT);
            // FL + centerPlusLfeContrib + SL + RL
            lt = pSrc[0] + centerPlusLfeContrib + pSrc[6] + pSrc[4];
            // FR + centerPlusLfeContrib + SR + RR
            rt = pSrc[1] + centerPlusLfeContrib + pSrc[7] + pSrc[5];
            //accumulate in destination
            pDst[0] = clamp_float(pDst[0] + (lt / 2.0f));
            pDst[1] = clamp_float(pDst[1] + (rt / 2.0f));
            pSrc += 8;
            pDst += 2;
            numFrames--;
        }
    } else { // same code as above but without adding and clamping pDst[i] to itself
        while (numFrames) {
            // centerPlusLfeContrib = FC(-3dB) + LFE(-3dB)
            centerPlusLfeContrib = (pSrc[2] * MINUS_3_DB_IN_FLOAT)
                    + (pSrc[3] * MINUS_3_DB_IN_FLOAT);
            // FL + centerPlusLfeContrib + SL + RL
            lt = pSrc[0] + centerPlusLfeContrib + pSrc[6] + pSrc[4];
            // FR + centerPlusLfeContrib + SR + RR
            rt = pSrc[1] + centerPlusLfeContrib + pSrc[7] + pSrc[5];
            // store in destination
            pDst[0] = clamp_float(lt / 2.0f); // differs from when accumulate is true above
            pDst[1] = clamp_float(rt / 2.0f); // differs from when accumulate is true above
            pSrc += 8;
            pDst += 2;
            numFrames--;
        }
    }
}

/* audio format convert */
int aml_convert_audio_format(unsigned int samples, void *in_buffer, void *out_buffer,
                              audio_format_t in_format, audio_format_t out_format)
{
    if (0 == samples || !in_buffer || !out_buffer ) {
        return -EINVAL;
    }

    switch (out_format) {
        case AUDIO_FORMAT_PCM_16_BIT:
            switch (in_format) {
                case AUDIO_FORMAT_PCM_16_BIT:
                    break;
                case AUDIO_FORMAT_PCM_32_BIT:
                {
                    int32_t *input32 = (int32_t *)in_buffer;
                    int16_t *output16 = (int16_t *)out_buffer;
                    for (int i = samples - 1; i >= 0; i--) {
                        int32_t samp = ((int32_t)input32[i]);
                        output16[i] = CLIPSHORT((int32_t)(samp));
                    }
                    break;
                }
                default:
                    goto err;
            }
            break;
        case AUDIO_FORMAT_PCM_32_BIT:
            switch (in_format) {
                case AUDIO_FORMAT_PCM_16_BIT:
                {
                    int16_t *input16 = (int16_t *)in_buffer;
                    int32_t *output32 = (int32_t *)out_buffer;
                    for (int i = samples - 1; i >= 0; i--) {
                        int32_t samp = ((int32_t)input16[i]) << 16;
                        output32[i] = CLIPINT((int64_t)(samp));
                    }
                    break;
                }
                case AUDIO_FORMAT_PCM_32_BIT:
                    break;
                default:
                    goto err;
            }
            break;
        default:
            goto err;
    }

    return 0;
err:
    AM_LOGE("out_format:%#x in_format:%#x not supported", out_format, in_format);
    return -EINVAL;
}

int aml_planar_to_interleaved_pcm(const aml_planar_buf_st *p_src_buf, void *p_dst_buf, int dst_buf_size)
{
    if (p_src_buf == NULL || p_src_buf->per_ch_frames <= 0 || p_src_buf->ch_num <= 0
        || p_dst_buf == NULL || dst_buf_size <= 0) {
        ALOGE("%s invalid parameters", __func__);
        return 0;
    }

    int i, j;
    int convert_ch_frames = 0;
    const int ch_num = p_src_buf->ch_num;
    const int frame_bytes = audio_bytes_per_frame(ch_num, p_src_buf->format);
    const int src_ch_frames = p_src_buf->per_ch_frames;

    if (frame_bytes <= 0) {
        AM_LOGE("not support format 0x%x or ch_num %d", p_src_buf->format, ch_num);
        return 0;
    }
    convert_ch_frames = dst_buf_size / frame_bytes;
    if (convert_ch_frames >= src_ch_frames) {
        convert_ch_frames = src_ch_frames;
    } else {
        AM_LOGW("dst_buf_size %d is too small, convert_ch_frames %d, src_ch_frames %d", \
            dst_buf_size, convert_ch_frames, src_ch_frames);
    }

    switch (p_src_buf->format) {
        case AUDIO_FORMAT_PCM_16_BIT:
            for (i = 0; i < ch_num; i++) {
                for (j = 0; j < convert_ch_frames; j++) {
                    ((short *)p_dst_buf)[j * ch_num + i] = ((short *)p_src_buf->ch_data[i])[j];
                }
            }
            break;
        case AUDIO_FORMAT_PCM_32_BIT:
            for (i = 0; i < ch_num; i++) {
                for (j = 0; j < convert_ch_frames; j++) {
                    ((int32_t *)p_dst_buf)[j * ch_num + i] = ((int32_t *)p_src_buf->ch_data[i])[j];
                }
            }
            break;
        case AUDIO_FORMAT_PCM_FLOAT:
            for (i = 0; i < ch_num; i++) {
                for (j = 0; j < convert_ch_frames; j++) {
                    ((float *)p_dst_buf)[j * ch_num + i] = ((float *)p_src_buf->ch_data[i])[j];
                }
            }
            break;
        default:
            AM_LOGE("not support format 0x%x", p_src_buf->format);
            convert_ch_frames = 0;
            break;
    }
    return convert_ch_frames;
}


int aml_interleaved_to_planar_pcm(const void *p_src_buf, int src_ch_num, int src_frames,
            audio_format_t src_format, aml_planar_buf_st *p_dst_buf)
{
    int i = 0, j = 0, k = 0;
    size_t req_buf_size = 0;

    if (p_src_buf == NULL || src_frames <= 0 || p_dst_buf == NULL) {
        ALOGE("%s invalid parameters", __func__);
        return 0;
    }
    if (src_ch_num <= 0 || src_ch_num > AML_PLANAR_MAX_CH_NUM) {
        ALOGE("%s : not support src_ch_num %d", __func__, src_ch_num);
        return 0;
    }
    req_buf_size = audio_bytes_per_sample(src_format) * src_frames;

    for (i = 0; i < src_ch_num; i++) {
        if (p_dst_buf->ch_buf_size[i] < req_buf_size) {
            ALOGE("%s : ch_buf_size[%d] %zu < req_buf_size %zu, too small !", __func__, \
                i, p_dst_buf->ch_buf_size[i], req_buf_size);
            return 0;
        }
    }
    p_dst_buf->ch_num = src_ch_num;
    p_dst_buf->per_ch_frames = src_frames;
    p_dst_buf->format = src_format;
    p_dst_buf->data_valid = true;

    switch (src_format) {
        case AUDIO_FORMAT_PCM_16_BIT:
            for (j = 0; j < src_frames; j++) {
                for (i = 0; i < src_ch_num; i++) {
                    ((short *)p_dst_buf->ch_data[i])[j] = ((short *)p_src_buf)[k++];
                }
            }
            break;
        case AUDIO_FORMAT_PCM_32_BIT:
            for (j = 0; j < src_frames; j++) {
                for (i = 0; i < src_ch_num; i++) {
                    ((int32_t *)p_dst_buf->ch_data[i])[j] = ((int32_t *)p_src_buf)[k++];
                }
            }
            break;
        case AUDIO_FORMAT_PCM_FLOAT:
            if (src_ch_num == 2) {
                _interleaved_to_planar_2ch_float(p_dst_buf, p_src_buf, src_frames);
            } else {
                for (j = 0; j < src_frames; j++) {
                    for (i = 0; i < src_ch_num; i++) {
                        ((float *)p_dst_buf->ch_data[i])[j] = ((float *)p_src_buf)[k++];
                    }
                }
            }
            break;
        default:
            AM_LOGE("not support format 0x%x", src_format);
            src_frames = 0;
            p_dst_buf->data_valid = false;
            break;
    }
    return src_frames;
}

void aml_planar_fill_buf(aml_planar_buf_st *p_buffer,
            void **ppdata, int frames, int ch_num, audio_format_t format)
{
    int i = 0;
    int ch_buf_size = 0;
    if (p_buffer == NULL || ppdata == NULL || ch_num <= 0 || ch_num > AML_PLANAR_MAX_CH_NUM) {
        return;
    }
    ch_buf_size = audio_bytes_per_sample(format) * frames;

    for (i = 0; i < ch_num; i++) {
        p_buffer->ch_data[i] = ppdata[i];
        p_buffer->ch_buf_size[i] = ch_buf_size;
    }
    for (; i < AML_PLANAR_MAX_CH_NUM; i++) {
        p_buffer->ch_data[i] = NULL;
        p_buffer->ch_buf_size[i] = 0;
    }

    p_buffer->ch_num = ch_num;
    p_buffer->per_ch_frames = frames;
    p_buffer->format = format;
    p_buffer->data_valid = true;
}

int aml_planar_malloc_buf(aml_planar_buf_st *p_buffer,
            int frame_count, int ch_num, audio_format_t format)
{
    int i = 0;
    size_t req_buf_size = 0;
    if (p_buffer == NULL || frame_count <= 0 || ch_num <= 0 || ch_num > AML_PLANAR_MAX_CH_NUM) {
        ALOGE("%s : invalid param, p_buffer %p, frame_count %d, ch_num %d !", __func__, \
            p_buffer, frame_count, ch_num);
        return -1;
    }

    req_buf_size = audio_bytes_per_sample(format) * frame_count;
    memset(p_buffer, 0, sizeof(*p_buffer));

    for (i = 0; i < ch_num; i++) {
        p_buffer->ch_data[i] = aml_audio_malloc(req_buf_size);
        if (p_buffer->ch_data[i] == NULL) {
            ALOGE("%s : malloc %d bytes fail !", __func__, req_buf_size);
            return -1;
        }
        p_buffer->ch_buf_size[i] = req_buf_size;
    }
    p_buffer->ch_num = ch_num;
    p_buffer->per_ch_frames = frame_count;
    p_buffer->format = format;
    p_buffer->data_valid = false;
    return 0;
}

int aml_planar_check_and_realloc_buf(aml_planar_buf_st *p_buffer,
            int frame_count, int ch_num, audio_format_t format)
{
    int i = 0;
    int ret = 0;
    size_t req_buf_size = 0;
    if (p_buffer == NULL || frame_count <= 0 || ch_num <= 0 || ch_num > AML_PLANAR_MAX_CH_NUM) {
        ALOGE("%s : invalid param, p_buffer %p, frame_count %d, ch_num %d !", __func__, \
            p_buffer, frame_count, ch_num);
        return -1;
    }

    if (p_buffer->ch_num == ch_num
        && p_buffer->per_ch_frames == frame_count
        && p_buffer->format == format) {
        ALOGV("%s : not need to check", __func__);
        return 0;
    }
    req_buf_size = audio_bytes_per_sample(format) * frame_count;

    for (i = 0; i < ch_num; i++) {
        ret = aml_audio_check_and_realloc(&p_buffer->ch_data[i], &p_buffer->ch_buf_size[i], req_buf_size);
        if (ret != 0 || p_buffer->ch_data[i] == NULL) {
            ALOGE("%s : ch %d, realloc %zu bytes fail !", __func__, i, req_buf_size);
            return -1;
        }
    }
    p_buffer->ch_num = ch_num;
    p_buffer->per_ch_frames = frame_count;
    p_buffer->format = format;
    p_buffer->data_valid = false;
    return 0;
}


int aml_planar_memcpy_buf(
            aml_planar_buf_st *p_dst_buf, int dst_frame_offset, audio_format_t dst_format,
            const aml_planar_buf_st *p_src_buf, int src_frame_offset, int copy_frames)
{
    int i = 0;
    int src_ch_num = 0;
    int src_sample_size = 0;
    int src_frame_num = 0;
    int dst_sample_size = 0;
    int dst_ch_buf_size = 0;
    void *p_dst_ch = NULL;
    const void *p_src_ch = NULL;

    if (p_dst_buf == NULL || p_src_buf == NULL) {
        ALOGE("%s : invalid p_dst_buf %p, p_src_buf %p", __func__, p_dst_buf, p_src_buf);
        return -1;
    }
    if (dst_frame_offset < 0 || src_frame_offset < 0 || copy_frames <= 0) {
        ALOGE("%s : invalid dst_frame_offset %d, src_frame_offset %d, copy_frames %d",
            __func__, dst_frame_offset, src_frame_offset, copy_frames);
        return -1;
    }
    src_frame_num = p_src_buf->per_ch_frames;

    if (src_frame_offset + copy_frames > src_frame_num) {
        ALOGW("%s : offset %d + copy %d > buf_frames %d", __func__, src_frame_offset, copy_frames, src_frame_num);
        copy_frames = src_frame_num - src_frame_offset;
        ALOGW("%s : copy_frames truncate to %d", __func__, copy_frames);
        if (copy_frames <= 0) {
            return -1;
        }
    }

    src_ch_num = p_src_buf->ch_num;
    src_sample_size = audio_bytes_per_sample(p_src_buf->format);
    dst_sample_size = audio_bytes_per_sample(dst_format);

    for (i = 0; i < src_ch_num; i++) {
        if (p_src_buf->ch_data[i] == NULL || p_dst_buf->ch_data[i] == NULL) {
            ALOGE("%s ch_data[%d] src %p, dst %p, skip ...", __func__, i,
                p_src_buf->ch_data[i], p_dst_buf->ch_data[i]);
            continue;
        }
        dst_ch_buf_size = (dst_frame_offset + copy_frames) * dst_sample_size;
        if (p_dst_buf->ch_buf_size[i] < dst_ch_buf_size) {
            ALOGE("%s dst ch_buf_size[%d] %zu < %d, skip ...", __func__, i,
                p_dst_buf->ch_buf_size[i], dst_ch_buf_size);
            continue;
        }

        p_dst_ch = (uint8_t *)p_dst_buf->ch_data[i] + dst_sample_size * dst_frame_offset;
        p_src_ch = (uint8_t *)p_src_buf->ch_data[i] + src_sample_size * src_frame_offset;

        if (dst_format != p_src_buf->format) {
            memcpy_by_audio_format(p_dst_ch, dst_format, p_src_ch, p_src_buf->format, copy_frames);
        } else {
            memcpy(p_dst_ch, p_src_ch, copy_frames * src_sample_size);
        }
    }

    p_dst_buf->ch_num = src_ch_num;
    if (p_dst_buf != p_src_buf) {
        p_dst_buf->per_ch_frames = dst_frame_offset + copy_frames;
    } else {
        // nothing to do
    }
    p_dst_buf->format = dst_format;
    p_dst_buf->data_valid = true;
    return 0;
}

int aml_planar_clear_buf(aml_planar_buf_st *p_planar_buf)
{
    int i = 0;
    if (p_planar_buf == NULL) {
        ALOGE("%s : p_planar_buf is NULL", __func__);
        return -1;
    }

    for (i = 0; i < AML_PLANAR_MAX_CH_NUM; i++) {
        if (p_planar_buf->ch_data[i] == NULL || p_planar_buf->ch_buf_size[i] == 0) {
            continue;
        }
        memset(p_planar_buf->ch_data[i], 0, p_planar_buf->ch_buf_size[i]);
    }
    return 0;
}

void aml_planar_free_buf(aml_planar_buf_st *p_buffer)
{
    int i = 0;
    if (p_buffer == NULL) {
        return;
    }

    for (i = 0; i < AML_PLANAR_MAX_CH_NUM; i++) {
        if (p_buffer->ch_data[i] != NULL) {
            aml_audio_free(p_buffer->ch_data[i]);
            p_buffer->ch_data[i] = NULL;
        }
        p_buffer->ch_buf_size[i] = 0;
    }
    p_buffer->ch_num = 0;
    p_buffer->per_ch_frames = 0;
    p_buffer->format = AUDIO_FORMAT_INVALID;
    p_buffer->data_valid = false;
}

#ifdef AML_AUDIO_ARM_NEON
void aml_endian16_convert(void *buf, int size)
{
    if (!buf || size < 2) {
        return;
    }
    int num_elements = size / 2;

    // NEON : Utilizes a 128-bit register to process eight 16-bit elements (16 bytes in total) at a time.
    int limit = num_elements & ~7;
    int i = 0;
    uint8_t *p8 = (uint8_t *)buf;

    for (; i < limit; i += 8) {
        // Load 16 bytes of contiguous memory at once
        uint8x16_t v_data = vld1q_u8(p8);

        // Hardware-level byte swapping: Within each 16-bit block, reverse the order of 8 bits.
        // Effect: [A, B, C, D, E, F...] instantly transforms into [B, A, D, C, F, E...]
        v_data = vrev16q_u8(v_data);

        // Write the swapped 16 bytes back to memory
        vst1q_u8(p8, v_data);

        p8 += 16;
    }

    // Processing remaining data with fewer than 8 elements at the end
    unsigned short *p16 = (unsigned short *)p8;
    for (; i < num_elements; i++, p16++) {
        *p16 = ((*p16 & 0xff) << 8) | ((*p16) >> 8);
    }
}

static void _interleaved_to_planar_2ch_float(aml_planar_buf_st *dst_buf, const float *src_buf, int src_frames)
{
    int j = 0;
    int neon_frames = src_frames & ~3;
    float *dst_ch0 = (float *)dst_buf->ch_data[0];
    float *dst_ch1 = (float *)dst_buf->ch_data[1];

    for (j = 0; j < neon_frames; j += 4) {
        // 1. Automatic deinterleaving loading.         // v_src.val[0] = {L0, L1, L2, L3}
        // v_src.val[1] = {R0, R1, R2, R3}
        float32x4x2_t v_src = vld2q_f32(src_buf);

        // 2. Continuous writing to the non-interleaved left and right channel buffers
        vst1q_f32(dst_ch0 + j, v_src.val[0]);
        vst1q_f32(dst_ch1 + j, v_src.val[1]);

        // 3. Move source pointer (4 frames * 2 channels = 8 floats)
        src_buf += 8;
    }

    for (; j < src_frames; j++) {
        dst_ch0[j] = src_buf[0];
        dst_ch1[j] = src_buf[1];
        src_buf += 2;
    }
}

void aml_apply_volume(float volume, void *buf, audio_format_t format, int samples, bool unlimited_float)
{
    int i = 0;
    int16_t *input_16 = (int16_t *)buf;
    int32_t *input_32 = (int32_t *)buf;
    float   *input_float = (float *)buf;

    float32x4_t v_vol = vdupq_n_f32(volume);

    switch (format) {
        case AUDIO_FORMAT_PCM_FLOAT: {
            if (unlimited_float) {
                for (i = 0; i <= samples - 4; i += 4) {
                    float32x4_t v_in = vld1q_f32(&input_float[i]);
                    float32x4_t v_out = vmulq_f32(v_in, v_vol);
                    vst1q_f32(&input_float[i], v_out);
                }
                for (; i < samples; i++) {
                    input_float[i] *= volume;
                }
            } else {
                float32x4_t v_min = vdupq_n_f32(-1.0f);
                float32x4_t v_max = vdupq_n_f32(1.0f);
                for (i = 0; i <= samples - 4; i += 4) {
                    float32x4_t v_in = vld1q_f32(&input_float[i]);
                    float32x4_t v_out = vmulq_f32(v_in, v_vol);
                    // Implement efficient clamping using NEON's larger/smaller commands.
                    v_out = vmaxq_f32(v_out, v_min);
                    v_out = vminq_f32(v_out, v_max);
                    vst1q_f32(&input_float[i], v_out);
                }
                for (; i < samples; i++) {
                    input_float[i] = clamp_float(volume * input_float[i]);
                }
            }
            break;
        }
        case AUDIO_FORMAT_PCM_32_BIT: {
            for (i = 0; i <= samples - 4; i += 4) {
                int32x4_t v_in = vld1q_s32(&input_32[i]);
                // Convert the 32-bit integer to a 32-bit floating-point number, that it can be multiplied by volume.
                float32x4_t v_f = vcvtq_f32_s32(v_in);
                v_f = vmulq_f32(v_f, v_vol);

                // Convert floating-point numbers back to 32-bit integers
                // The default vcvtq_s32_f32 instruction has a zero-truncation feature
                // and automatically saturates to the int32 boundary when a floating-point number overflows.
                int32x4_t v_out = vcvtq_s32_f32(v_f);
                vst1q_s32(&input_32[i], v_out);
            }
            for (; i < samples; i++) {
                int64_t samp = (int64_t)(input_32[i]);
                input_32[i] = clamp32((int64_t)(volume * samp));
            }
            break;
        }
        case AUDIO_FORMAT_PCM_16_BIT: {
            for (i = 0; i <= samples - 8; i += 8) {
                int16x8_t v_in = vld1q_s16(&input_16[i]);

                // 16-bit integers have a small data range, so multiplication conversion
                // requires first widening the range to 32-bit integers.
                int32x4_t v_in_l = vmovl_s16(vget_low_s16(v_in));
                int32x4_t v_in_h = vmovl_s16(vget_high_s16(v_in));

                // Convert to float and multiply by volume
                float32x4_t v_f_l = vcvtq_f32_s32(v_in_l);
                float32x4_t v_f_h = vcvtq_f32_s32(v_in_h);
                v_f_l = vmulq_f32(v_f_l, v_vol);
                v_f_h = vmulq_f32(v_f_h, v_vol);

                // Convert back to 32-bit integer
                int32x4_t v_out_l = vcvtq_s32_f32(v_f_l);
                int32x4_t v_out_h = vcvtq_s32_f32(v_f_h);

                // The original clamp16 was directly replaced with vqmovn_s32
                // (an efficient narrowing instruction with saturation).
                int16x4_t v_narrow_l = vqmovn_s32(v_out_l);
                int16x4_t v_narrow_h = vqmovn_s32(v_out_h);

                // Reassemble into 8 int16 and write back to memory.
                int16x8_t v_out = vcombine_s16(v_narrow_l, v_narrow_h);
                vst1q_s16(&input_16[i], v_out);
            }
            for (; i < samples; i++) {
                int32_t samp = (int32_t)(input_16[i]);
                input_16[i] = clamp16((int32_t)(volume * samp));
            }
            break;
        }
        default:
            ALOGE("%s, unsupported audio format: %d!\n", __FUNCTION__, format);
            break;
    }
}

#else
void aml_endian16_convert(void *buf, int size)
{
    int i;
    unsigned short *p = (unsigned short *)buf;
    for (i = 0; i < size / 2; i++, p++) {
        *p = ((*p & 0xff) << 8) | ((*p) >> 8);
    }
}

static void _interleaved_to_planar_2ch_float(aml_planar_buf_st *dst_buf, const float *src_buf, int src_frames)
{
    int j = 0;
    float *dst_ch0 = (float *)dst_buf->ch_data[0];
    float *dst_ch1 = (float *)dst_buf->ch_data[1];

    for (j = 0; j < src_frames; j++) {
        dst_ch0[j] = src_buf[0];
        dst_ch1[j] = src_buf[1];
        src_buf += 2;
    }
}

void aml_apply_volume(float volume, void *buf, audio_format_t format, int samples, bool unlimited_float)
{
    int i = 0;
    int16_t *input_16 = (int16_t *)buf;
    int32_t *input_32 = (int32_t *)buf;
    float   *input_float = (float *)buf;

    switch (format) {
        case AUDIO_FORMAT_PCM_FLOAT:
            if (unlimited_float) {
                for (i = 0; i < samples; i++) {
                    input_float[i] *= volume;
                }
            } else {
                for (i = 0; i < samples; i++) {
                    input_float[i] = clamp_float(volume * input_float[i]);
                }
            }
            break;
        case AUDIO_FORMAT_PCM_32_BIT:
            for (i = 0; i < samples; i++) {
                int64_t samp = (int64_t)(input_32[i]);
                input_32[i] = clamp32((int64_t)(volume * samp));
            }
            break;
        case AUDIO_FORMAT_PCM_16_BIT:
            for (i = 0; i < samples; i++) {
                int32_t samp = (int32_t)(input_16[i]);
                input_16[i] = clamp16((int32_t)(volume * samp));
            }
            break;
        default:
            ALOGE("%s, unsupported audio format: %d!\n", __FUNCTION__, format);
            break;
    }
}

#endif
