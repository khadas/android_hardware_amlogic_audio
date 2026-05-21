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


#define LOG_TAG "audio_hw_avsync_sampler"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <pthread.h>
#include <sys/time.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <cutils/log.h>
#include <sys/prctl.h>
#include <errno.h>
#include <inttypes.h>
#include <cutils/list.h>
#include <audio_utils/primitives.h>

#include "audio_hw.h"
#include "dolby_lib_api.h"
#include "audio_hw_utils.h"
#include "aml_audio_timer.h"
#include "aml_audio_spdifdec.h"
#include "audio_hw_resource_mgr.h"

#include "aml_async_write.h"
#include "aml_avsync_sampler.h"


#ifndef NANO_SECOND_PER_MICROSECOND
#define NANO_SECOND_PER_MICROSECOND 1000LL
#endif

#ifndef NANO_SECOND_PER_MILLISECOND
#define NANO_SECOND_PER_MILLISECOND 1000000LL
#endif


#define STREAM_MAX_NUMBER   2

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif


struct aml_stream_out *g_active_outputs[STREAM_MAX_NUMBER][STREAM_TYPE_MAX] = {0};
pthread_mutex_t sampler_stream_lock = PTHREAD_MUTEX_INITIALIZER;


int get_avsync_sampler_debug(int req_audio_type)
{
    int value = 0;
    value = get_debug_value(AML_DEBUG_AUDIOHAL_AVSYNC_SAMPLER);
    return (value & req_audio_type);
}


void aml_avsync_sampler_add_stream(struct aml_stream_out *out, int type)
{
    int i = 0;
    bool status = false;

    if (out == NULL || type < 0 || type >= STREAM_TYPE_MAX) {
        ALOGE("%s invalid param (out %p, type %d)", __func__, out, type);
        return;
    }

    for (i = 0; i < STREAM_MAX_NUMBER; i++) {
        if (g_active_outputs[i][type] == NULL) {
            g_active_outputs[i][type] = out;
            status = true;
            break;
        }
    }

    if (status == false) {
        int offset = 0;
        int bytes = 0;
        const int INFO_LEN = 64;
        char info_buf[INFO_LEN];

        memset(info_buf, 0, sizeof(info_buf));
        for (i = 0; i < STREAM_MAX_NUMBER; i++) {
            bytes = snprintf(info_buf + offset, INFO_LEN - offset - 1, "%p ", g_active_outputs[i][type]);
            offset += bytes;
        }
        ALOGE("%s %p (type %d) fail !  exists stream : %s", __func__, out, type, info_buf);
    } else {
        ALOGI("%s %p (type %d) OK !", __func__, out, type);
    }
}

void aml_avsync_sampler_remove_stream(struct aml_stream_out *out, int type)
{
    int i = 0;

    if (out == NULL || type < 0 || type >= STREAM_TYPE_MAX) {
        ALOGE("%s invalid param (out %p, type %d)", __func__, out, type);
        return;
    }

    pthread_mutex_lock(&sampler_stream_lock);
    for (i = 0; i < STREAM_MAX_NUMBER; i++) {
        if (g_active_outputs[i][type] == out) {
            g_active_outputs[i][type] = NULL;
            ALOGI("%s %p (type %d) OK", __func__, out, type);
        }
    }
    pthread_mutex_unlock(&sampler_stream_lock);
}

static inline bool is_active_stream(struct aml_stream_out *out)
{
    if (out == NULL
        || out->pause_status
        || out->standby
        || out->is_closing
        || is_float_equal(out->volume_l, 0.0f))
    {
        return false;
    }
    return true;
}

static struct aml_stream_out *_sampler_get_active_stream(int audio_type, bool tunel_mode)
{
    int i = 0;
    struct aml_audio_device *adev = aml_adev_get_handle();
    struct aml_stream_out *out = NULL;
    struct aml_stream_out **pp_streams = NULL;

    pthread_mutex_lock(&sampler_stream_lock);
    for (i = 0; i < STREAM_MAX_NUMBER; i++) {
        pp_streams = g_active_outputs[i];

        if (audio_type & AVSYNC_SAMPLER_MAIN_AUDIO) {
            /* raw stream is at high priority */
            if (tunel_mode) {
                out = pp_streams[STREAM_RAW_HWSYNC];
            } else {
                out = pp_streams[STREAM_RAW_DIRECT];
            }

            if (!is_active_stream(out)) {
                if (tunel_mode) {
                    out = pp_streams[STREAM_PCM_HWSYNC];
                } else {
                    out = pp_streams[STREAM_PCM_DIRECT];
                }
            }
        }

        if (out == NULL && (audio_type & AVSYNC_SAMPLER_SYSTEM_AUDIO)) {
        #ifdef ENABLE_AML_DEEP_BUFFER
            if (pp_streams[STREAM_PCM_DEEP_BUF] != NULL) {
                out = pp_streams[STREAM_PCM_DEEP_BUF];
            } else
        #endif
            {
                out = pp_streams[STREAM_PCM_NORMAL];
            }
        } else if (audio_type & AVSYNC_SAMPLER_MMAP_AUDIO) {
            out = pp_streams[STREAM_PCM_MMAP];
        }

        if (is_active_stream(out)) {
            break;
        }
    }

    if (out) {
        out->sampler_info.is_active = true;
    }
    pthread_mutex_unlock(&sampler_stream_lock);
    ALOGV("%s : audio_type 0x%x, tunel_mode %d, out %p", __func__, audio_type, tunel_mode, out);

    return out;
}


static struct aml_stream_out *_sampler_get_source_stream(bool tunel_mode)
{
    struct aml_audio_device *adev = aml_adev_get_handle();
    struct aml_stream_out *src_stream = NULL;
    int req_audio_type = get_debug_value(AML_DEBUG_AUDIOHAL_AVSYNC_SAMPLER) & 0xFF;

    if ((req_audio_type & AVSYNC_SAMPLER_MAIN_AUDIO) && (req_audio_type & AVSYNC_SAMPLER_SYSTEM_AUDIO)) {
        // if main audio exist, main audio stream has higher priority
        src_stream = _sampler_get_active_stream(AVSYNC_SAMPLER_MAIN_AUDIO, tunel_mode);
        if (tunel_mode) {
            return src_stream;
        }
        if (src_stream == NULL) {
            src_stream = _sampler_get_active_stream(AVSYNC_SAMPLER_SYSTEM_AUDIO, false);
        }
    } else {
        src_stream = _sampler_get_active_stream(req_audio_type, tunel_mode);
    }

    return src_stream;
}


static inline uint64_t convert_monotime2us(struct timespec *ptimespec)
{
    return (ptimespec->tv_sec *1000*1000 + ptimespec->tv_nsec/NANO_SECOND_PER_MICROSECOND);
}

static inline int64_t convert_monotime2ms(struct timespec *ptimespec)
{
    return (ptimespec->tv_sec *1000 + ptimespec->tv_nsec/NANO_SECOND_PER_MILLISECOND);
}

void aml_avsync_sampler_out_set_tunel(struct aml_stream_out *aml_out, uint64_t pts, uint64_t pts_tune, uint64_t pcr, struct timespec *curr_ts)
{
    avsync_sampler_tunel_info *p_tunel_info = NULL;

    if (aml_out == NULL) {
        return;
    }
    p_tunel_info = &aml_out->sampler_info.output.tunel;

    p_tunel_info->pts = pts;
    p_tunel_info->pts_tune = pts_tune;
    p_tunel_info->pcr = pcr;
    p_tunel_info->pts_output_us = convert_monotime2us(curr_ts);
}

void aml_avsync_sampler_out_set_nontunel(struct aml_stream_out *aml_out, uint64_t frames, uint64_t frames_tune, struct timespec *timestamp)
{
    avsync_sampler_nontunel_info *p_nontunel_info = NULL;
    if (aml_out == NULL) {
        return;
    }
    p_nontunel_info = &aml_out->sampler_info.output.nontunel;
    ALOGV("%s aml_out %p, frames %"PRIu64"", __func__, aml_out, frames);

    p_nontunel_info->frames = frames;
    p_nontunel_info->frames_tune = frames_tune;
    p_nontunel_info->frames_mono_us = convert_monotime2us(timestamp);
}


static struct aml_stream_out * _sampler_get_active_pts_info
    (avsync_sampler_pts *p_pts_info, int audio_type, bool tunel_mode)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    struct aml_stream_out *aml_out = _sampler_get_source_stream(tunel_mode);
    avsync_sampler_info *p_avsync_info = NULL;
    avsync_sampler_tunel_info *p_tunel_src = NULL;
    avsync_sampler_nontunel_info *p_nontunel_src = NULL;

    if ((aml_out == NULL) || (p_pts_info == NULL)) {
        return NULL;
    }
    p_avsync_info = &aml_out->sampler_info.output;
    p_tunel_src = &p_avsync_info->tunel;
    p_nontunel_src = &p_avsync_info->nontunel;

    if (tunel_mode && (audio_type & AVSYNC_SAMPLER_MAIN_AUDIO)) {
        memcpy(p_pts_info, p_tunel_src, sizeof(*p_pts_info));
    } else {
        uint64_t frames = 0;
        uint64_t frames_tune = 0;
        uint64_t frames_mono_us = 0;
        struct timespec cur_timespec;
        avsync_sampler_nontunel_info *p_nontunel = &p_pts_info->nontunel;

        clock_gettime(CLOCK_MONOTONIC, &cur_timespec);
        frames = p_nontunel_src->frames;
        frames_tune = p_nontunel_src->frames_tune;
        frames_mono_us = p_nontunel_src->frames_mono_us;

        p_nontunel->frames = frames;
        p_nontunel->frames_tune = frames_tune;
        p_nontunel->frames_mono_us = frames_mono_us;
        p_nontunel->cur_mono_ms = convert_monotime2us(&cur_timespec);
        ALOGV("%s : nontunel mode, frames %"PRId64" sec=%"PRId64" msec=%"PRId64"", __func__,
            frames, frames_mono_us/1000000, (frames_mono_us/1000)%1000);
    }

    if (aml_out) {
        aml_out->sampler_info.is_active = false;
    }
    return aml_out;
}

static int get_max_samples_value(const void *in_data, size_t nframes, int nchannels, size_t ch_id, audio_format_t format)
{
    int buf_value = 0;
    int max_value = 0;
    uint32_t i = 0;
    short *p_data16 = (short*) in_data;
    int   *p_data32 = (int*) in_data;
    float *p_float = (float *) in_data;

    if (format == AUDIO_FORMAT_PCM_16_BIT) {
        for (i = 0; i < nframes; i++) {
            buf_value = p_data16[(i * nchannels) + ch_id];
            if (buf_value < 0)
                buf_value = (-buf_value);
            if (buf_value > max_value)
                max_value = buf_value;
        }
    } else if (format == AUDIO_FORMAT_PCM_32_BIT) {
        for (i = 0; i < nframes; i++) {
            buf_value = (p_data32[(i * nchannels) + ch_id] >> 16);
            if (buf_value < 0)
                buf_value = (-buf_value);
            if (buf_value > max_value)
                max_value = buf_value;
        }
    } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
        for (i = 0; i < nframes; i++) {
            buf_value = clamp16_from_float(p_float[(i * nchannels) + ch_id]);
            if (buf_value < 0)
                buf_value = (-buf_value);
            if (buf_value > max_value)
                max_value = buf_value;
        }
    }

    return max_value;
}

static int check_pcm_buf_ampl(const void *in_data, size_t nframes, int nchannels, audio_format_t format,
                                    size_t ch_id, int units, int *buffer, size_t buflen)
{
    int i = 0, j = 0;
    int amplitude = 0;
    const uint8_t *p_data = (const uint8_t *)in_data;

    memset(buffer, 0, buflen);
    if ((in_data == NULL) || (nframes == 0) || (nchannels <= 0)) {
        return 0;
    }
    if (format != AUDIO_FORMAT_PCM_16_BIT && format != AUDIO_FORMAT_PCM_32_BIT && format != AUDIO_FORMAT_PCM_FLOAT) {
        ALOGE("%s : not support format 0x%x", __func__, format);
        return 0;
    }

    while (i < nframes) {
        int handle_samples = nframes - i;
        if (handle_samples > units) {
            handle_samples = units;
        }

        amplitude = get_max_samples_value(p_data, handle_samples, nchannels, ch_id, format);
        p_data = p_data + (handle_samples * audio_bytes_per_sample(format) * nchannels);

        if (j >= buflen) {
            ALOGE("%s : buffer is too small(j %d, buflen %zu)", __func__, j, buflen);
            return -1;
        } else {
            buffer[j] = amplitude;
        }
        j += 1;
        i += handle_samples;
    }
    return j;
}

static void dump_buffer_value(const int *p_data, int data_num, char *pr_buf_ptr, int pr_buf_len)
{
    int i = 0;
    int bytes = 0;
    int offset = 0;
    int left_bytes = 0;

    memset(pr_buf_ptr, 0, pr_buf_len);
    for (i = 0; i < data_num; i++) {
        left_bytes = pr_buf_len - offset - 1;
        if (left_bytes <= 0) {
            break;
        }
        bytes = snprintf(pr_buf_ptr + offset, left_bytes, "%d ", p_data[i]);
        offset += bytes;
    }
}

static void _parse_tunel_stream_tone(avsync_sampler_pts *p_pts_info, struct aml_stream_out *aml_out_src,
                                int alsa_delay_ms, int tone_offset_us)
{
    int diff_us = 0;
    int diff_apts = 0;
    int total_latency_ms = 0;
    int64_t final_apts_diff = 0;
    uint64_t curr_us = 0;
    uint64_t new_apts = 0;
    uint64_t new_apts_tune = 0;
    uint64_t new_pcr = 0;
    struct timespec curr_ts;
    avsync_sampler_tunel_info *p_tunel_src = NULL;
    avsync_sampler_tunel_info *p_tunel_dst = &p_pts_info->tunel;
    const int MAX_TOLERATE_TIME_US = 1 * 1000 * 1000;   // 1 seconds

    new_apts = p_tunel_dst->pts;
    new_apts_tune = p_tunel_dst->pts_tune;
    new_pcr = p_tunel_dst->pcr;
    diff_us = tone_offset_us;

    clock_gettime(CLOCK_REALTIME, &curr_ts);
    curr_us = convert_monotime2us(&curr_ts);
    if (curr_us > p_tunel_dst->pts_output_us
        && (curr_us - p_tunel_dst->pts_output_us <= MAX_TOLERATE_TIME_US)) {
        diff_us += (curr_us - p_tunel_dst->pts_output_us);
    }
    diff_us += alsa_delay_ms * 1000;

    if (diff_us >= 0) {
        diff_apts = (diff_us * 90 / 1000);
        new_apts += diff_apts;
        new_apts_tune += diff_apts;
        new_pcr += diff_apts;
    } else {
        diff_apts = ((-diff_us) * 90 / 1000);
        if (new_apts > diff_apts) {
            new_apts -= diff_apts;
        } else {
            new_apts = 0;
        }
        if (new_apts_tune > diff_apts) {
            new_apts_tune -= diff_apts;
        } else {
            new_apts_tune = 0;
        }
        if (new_pcr > diff_apts) {
            new_pcr -= diff_apts;
        } else {
            new_pcr = 0;
        }
    }

    ALOGI("%p audio tone tunel : apts %" PRIu64 ", apts_tune %" PRIu64 ", pcr %" PRIu64 "",
        aml_out_src, new_apts, new_apts_tune, new_pcr);

    // Statistics audio tone's information between input and output.
    p_tunel_src = &aml_out_src->sampler_info.input.tunel;
    if (p_tunel_src->pts < new_apts_tune) {
        final_apts_diff =  (new_apts_tune - p_tunel_src->pts);
    } else {
        final_apts_diff = -(p_tunel_src->pts - new_apts_tune);
    }

    uint64_t tone_in_us = p_tunel_src->pts_output_us;
    uint64_t tone_out_us = curr_us + tone_offset_us;
    if (tone_in_us <= tone_out_us) {
        total_latency_ms = (tone_out_us - tone_in_us) / 1000 + alsa_delay_ms;
    } else {
        total_latency_ms = -(tone_in_us - tone_out_us) / 1000 + alsa_delay_ms;
    }
    ALOGI("------ result : stream tunel %p, apts_diff %4" PRId64 "(%2" PRId64 " ms), latency %3d ms ------",
        aml_out_src, final_apts_diff, final_apts_diff / 90, total_latency_ms);
}


static void _parse_nontunel_stream_tone(avsync_sampler_pts *p_pts_info, struct aml_stream_out *aml_out_src,
                                int alsa_delay_ms, int tone_offset_us)
{
    int diff_us = 0;
    int diff_frames = 0;
    int total_latency_ms = 0;
    int64_t final_frames_diff = 0;
    uint64_t curr_us = 0;
    uint64_t new_frames = 0;
    uint64_t new_frames_tune = 0;
    struct timespec curr_ts;
    avsync_sampler_nontunel_info *p_nontunel_src = NULL;
    avsync_sampler_nontunel_info *p_nontunel_dst = &p_pts_info->nontunel;
    const int MAX_TOLERATE_TIME_US = 1 * 1000 * 1000;   // 1 seconds

    new_frames = p_nontunel_dst->frames;
    new_frames_tune = p_nontunel_dst->frames_tune;
    diff_us = tone_offset_us;

    clock_gettime(CLOCK_MONOTONIC, &curr_ts);
    curr_us = convert_monotime2us(&curr_ts);
    if (curr_us > p_nontunel_dst->frames_mono_us
        && (curr_us - p_nontunel_dst->frames_mono_us <= MAX_TOLERATE_TIME_US)) {
        diff_us += (curr_us - p_nontunel_dst->frames_mono_us);
    }
    diff_us += alsa_delay_ms * 1000;

    if (diff_us >= 0) {
        diff_frames = (diff_us * 48 / 1000);
        new_frames += diff_frames;
        new_frames_tune += diff_frames;
    } else {
        diff_frames = ((-diff_us) * 48 / 1000);
        if (new_frames > diff_frames) {
            new_frames -= diff_frames;
        } else {
            new_frames = 0;
        }
        if (new_frames_tune > diff_frames) {
            new_frames_tune -= diff_frames;
        } else {
            new_frames_tune = 0;
        }
    }
    ALOGI("%p audio tone nontunel : frames %" PRIu64 ", frames_tune %" PRIu64 "",
        aml_out_src, new_frames, new_frames_tune);

    // Statistics audio tone's information between input and output.
    p_nontunel_src = &aml_out_src->sampler_info.input.nontunel;
    if (p_nontunel_src->frames < new_frames_tune) {
        final_frames_diff =  (new_frames_tune - p_nontunel_src->frames);
    } else {
        final_frames_diff = -(p_nontunel_src->frames - new_frames_tune);
    }

    uint64_t tone_in_us = p_nontunel_src->frames_mono_us;
    uint64_t tone_out_us = curr_us + tone_offset_us;
    if (tone_in_us <= tone_out_us) {
        total_latency_ms = (tone_out_us - tone_in_us) / 1000 + alsa_delay_ms;
    } else {
        total_latency_ms = -(tone_in_us - tone_out_us) / 1000 + alsa_delay_ms;
    }
    ALOGI("------ result : stream non-tunel %p, frames_diff %4" PRId64 "(%2" PRId64 " ms), latency %3d ms ------",
        aml_out_src, final_frames_diff, final_frames_diff / 48, total_latency_ms);
}


void aml_avsync_sampler_out_parse_tone(struct aml_stream_out *aml_out,
    const void *in_data, size_t in_frames,
    int channels, audio_format_t format,
    int threshold_16bit)
{
    struct aml_stream_out *aml_out_src = NULL;
    avsync_sampler_info *p_avsync_info = NULL;
    avsync_sampler_pts pts_info;
    int i = 0;
    int ampl_cnt = 0;
    int tone_offset_us = 0;
    int alsa_delay_ms = 0;
    int buffer[128];
    const int UNITS = 32;
    bool found = false;
    bool is_hwsync = false;
    int audio_type = get_debug_value(AML_DEBUG_AUDIOHAL_AVSYNC_SAMPLER);

    if (aml_out == NULL || in_data == NULL || (channels <= 0)) {
        return;
    }
    p_avsync_info = &aml_out->sampler_info.output;
    alsa_delay_ms = aml_out->sampler_info.alsa_delay_ms;
    ampl_cnt = check_pcm_buf_ampl(in_data, in_frames, channels, format, 0, UNITS, buffer, ARRAY_SIZE(buffer));

    if (audio_type & AVSYNC_SAMPLER_SHOW_BUFFER_VALUE) {
        char info_buf[320];
        dump_buffer_value(buffer, ampl_cnt, info_buf, sizeof(info_buf));
        ALOGI("%s : %s", __func__, info_buf);
    }

    for (i = 0; i < ARRAY_SIZE(buffer); i++) {
        if (buffer[i] >= threshold_16bit) {
            found = true;
            tone_offset_us = i * UNITS * 1000 / 48;
            break;
        }
    }

    if (!found) {
        return;
    } else {
        struct timespec curr_timestamp;
        clock_gettime(CLOCK_MONOTONIC, &curr_timestamp);
        int64_t curr_sys_ms = convert_monotime2ms(&curr_timestamp);
        int64_t diff_ms = curr_sys_ms - p_avsync_info->tone_sys_ms;

        if (diff_ms >= 100) {
            p_avsync_info->tone_sys_ms = curr_sys_ms;
        } else {
            ALOGV("%s : in audio tone stage, skip it", __func__);
            return;
        }
    }

    memset(&pts_info, 0, sizeof(pts_info));
    if (audio_type & AVSYNC_SAMPLER_MAIN_AUDIO) {
        aml_out_src = _sampler_get_active_pts_info(&pts_info, audio_type, true);
        if (aml_out_src == NULL) {
            aml_out_src = _sampler_get_active_pts_info(&pts_info, audio_type, false);
        } else {
            is_hwsync = true;
        }
    } else {
        aml_out_src = _sampler_get_active_pts_info(&pts_info, audio_type, false);
    }

    if (is_hwsync) {
        _parse_tunel_stream_tone(&pts_info, aml_out_src, alsa_delay_ms, tone_offset_us);
    } else {
        _parse_nontunel_stream_tone(&pts_info, aml_out_src, alsa_delay_ms, tone_offset_us);
    }
}


void aml_avsync_sampler_in_parse_tone(struct aml_stream_out *aml_out,
    aml_audio_buffer_t *audioBuffer, int threshold_16bit, const char *func_name)
{
    int i = 0;
    int ampl_cnt = 0;
    int buffer[128];
    const int UNITS = 32;
    bool found = false;
    int audio_type = get_debug_value(AML_DEBUG_AUDIOHAL_AVSYNC_SAMPLER);
    avsync_sampler_info *p_avsync_info = NULL;
    int diff_us = 0;

    const void *in_data = NULL;
    int channels = 0;
    int nframes = 0;
    int frame_size = 0;
    audio_format_t format;
    struct timespec curr_ts;

    if (aml_out == NULL || audioBuffer == NULL || audioBuffer->pData == NULL
        || audioBuffer->bufFormat.channelCount <= 0) {
        return;
    }
    if (!audio_is_linear_pcm(audioBuffer->bufFormat.format)) {
        AM_LOGE("not support format 0x%x", audioBuffer->bufFormat.format);
        return;
    }
    if (!is_active_stream(aml_out)) {
        AM_LOGV("stream %p is inactive !", aml_out);
        return;
    }

    in_data = audioBuffer->pData;
    channels = audioBuffer->bufFormat.channelCount;
    format = audioBuffer->bufFormat.format;
    frame_size = audio_bytes_per_frame(channels, format);
    nframes = audioBuffer->size / frame_size;
    p_avsync_info = &aml_out->sampler_info.input;

    ampl_cnt = check_pcm_buf_ampl(in_data, nframes, channels, format, 0, UNITS, buffer, ARRAY_SIZE(buffer));

    if (audio_type & AVSYNC_SAMPLER_SHOW_BUFFER_VALUE) {
        char info_buf[320];
        dump_buffer_value(buffer, ampl_cnt, info_buf, sizeof(info_buf));
        ALOGI("%s : %s", __func__, info_buf);
    }

    for (i = 0; i < ARRAY_SIZE(buffer); i++) {
        if (buffer[i] >= threshold_16bit) {
            found = true;
            diff_us = i * UNITS * 1000 / 48;
            break;
        }
    }

    if (!found) {
        return;
    } else {
        struct timespec curr_timestamp;
        clock_gettime(CLOCK_MONOTONIC, &curr_timestamp);
        int64_t curr_sys_ms = convert_monotime2ms(&curr_timestamp);
        int64_t diff_ms = curr_sys_ms - p_avsync_info->tone_sys_ms;

        if (diff_ms >= 100) {
            p_avsync_info->tone_sys_ms = curr_sys_ms;
        } else {
            ALOGV("%s : in audio tone stage, skip it", __func__);
            return;
        }
    }

    if (aml_out->hw_sync_mode) {
        uint64_t curr_apts = audioBuffer->apts;
        uint64_t diff_apts = (diff_us * 90 / 1000);;
        uint64_t new_apts = curr_apts + diff_apts;

        clock_gettime(CLOCK_REALTIME, &curr_ts);
        p_avsync_info->tunel.pts = new_apts;
        p_avsync_info->tunel.pts_output_us = convert_monotime2us(&curr_ts) + diff_us;
        ALOGI("%s %p audio tone tunel : apts %" PRIu64 "(origin %" PRIu64 ")", func_name, aml_out, new_apts, audioBuffer->apts);
        return;
    }

    {
        uint64_t curr_frames = aml_out->frame_write_sum;
        uint64_t diff_frames = (diff_us * 48 / 1000);
        uint64_t new_frames = curr_frames + diff_frames;

        clock_gettime(CLOCK_MONOTONIC, &curr_ts);
        p_avsync_info->nontunel.frames = new_frames;
        p_avsync_info->nontunel.frames_mono_us = convert_monotime2us(&curr_ts) + diff_us;
        ALOGI("%s %p audio tone nontunel : frames %" PRIu64 "(origin %" PRIu64 ")", func_name, aml_out, new_frames, curr_frames);
        return;
    }
}
