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

#define LOG_TAG "audio_hw_limiter"

#include <math.h>
#include <string.h>
#include <stdint.h>
#include <cutils/log.h>
#include <system/audio.h>
#include <audio_utils/primitives.h>
#include "aml_malloc_debug.h"
#include "aml_dump_debug.h"
#include "aml_android_utils.h"
#include "audio_data_process.h"
#include "aml_audio_limiter.h"
#include "aml_volume_utils.h"
#ifdef AML_AUDIO_ARM_NEON
#include <arm_neon.h>
#endif

// NTS AUDIO-LIMITER-HEAAC-HEAAC :
// will detect sample max vule, left small room to avoid reach clipping detect range.
#define  LIMITER_INT32_0DB      ((INT32_MAX - 128 * INT16_MAX) & 0xFFFF0000)


typedef union {
    int32_t i;
    float   f;
} limiter_value;

typedef enum limiter_ease_type {
    LimEase_Linear = 0,   // small gain
    LimEase_InOutQuad,    // large gain
    LimEase_InOutCubic,   // not used it
    LimEase_InOutQuart,   // not used it
    LimEase_Max
} limiter_ease_type_e;

typedef struct limiter_curve {
    limiter_ease_type_e type;
    float *data_buf_ptr;
    size_t data_buf_size;
    int    data_len;
} limiter_curve_st;


typedef struct aml_audio_limiter {
    int            enable;
    audio_format_t format;
    int            process_frames;
    limiter_value  last_sample_max;
    float          curr_gain;
    float          last_gain;
    float          peak_float;
    int32_t        peak_int32;
    float          release_factor;
    float          response_factor;
    int            release_delay;
    int            release_delay_count;

    // data limit gain apply part
    // input data --> delay_buf -> output
    //float          pre_gain;
    float          post_gain;

    // the following member is the interleaved buffer info, is default buffer type.
    void          *delay_buf_ptr;
    size_t         delay_buf_size;
    void          *temp_buf_ptr;
    size_t         temp_buf_size;

    // planar buffer(a new buffer type), it is parallel with interleaved buffer
    aml_planar_buf_st delay_planar_buf;
    aml_planar_buf_st temp_planar_buf;

    // when process_frames is small,
    // use these member to improve waveform
    float          average_gain;
    float          out_curr_gain;
    float          out_last_gain;
    int            out_lazy_count;

    limiter_curve_st curves[LimEase_Max];
} aml_audio_limiter_st;


// function declare
static int limiter_gen_curve_data(aml_audio_limiter_st *lim, limiter_ease_type_e ease_type, int proc_frames);

void* aml_audio_limiter_new(audio_format_t data_format)
{
    aml_audio_limiter_st *limiter = NULL;

    limiter = (aml_audio_limiter_st *)aml_audio_calloc(1, sizeof(aml_audio_limiter_st));
    if (limiter == NULL) {
        ALOGE("%s malloc limiter failed!", __func__);
        return NULL;
    }
    if (data_format != AUDIO_FORMAT_PCM_32_BIT && data_format != AUDIO_FORMAT_PCM_FLOAT) {
        ALOGE("%s not support data_format %d", __func__, data_format);
        aml_audio_free(limiter);
        limiter = NULL;
        return NULL;
    }

    if (data_format == AUDIO_FORMAT_PCM_FLOAT) {
        limiter->last_sample_max.f = 0.0f;
    } else {
        limiter->last_sample_max.i = 0;
    }
    limiter->format = data_format;

    limiter->curr_gain = 1.0f;
    limiter->last_gain = 1.0f;
    limiter->out_curr_gain = 1.0f;
    limiter->out_last_gain = 1.0f;
    limiter->peak_float = 1.0f;
    limiter->peak_int32 = LIMITER_INT32_0DB;
    limiter->average_gain = 0.0f;
    //limiter->pre_gain = 1.0f;
    limiter->post_gain = 1.0f;
    limiter->delay_buf_ptr = NULL;
    limiter->delay_buf_size = 0;
    limiter->temp_buf_ptr = NULL;
    limiter->temp_buf_size = 0;

    ALOGI("%s success", __func__);
    return limiter;
}

void aml_audio_limiter_free(void *limiter)
{
    int i = 0;
    limiter_curve_st *p_curve = NULL;
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;

    if (lim == NULL) {
        ALOGE("%s limiter is NULL", __func__);
        return;
    }
    if (lim->delay_buf_ptr != NULL) {
        ALOGI("%s free delay_buf_ptr %p, bytes %d", __func__, lim->delay_buf_ptr, lim->delay_buf_size);
        aml_audio_free(lim->delay_buf_ptr);
        lim->delay_buf_ptr = NULL;
        lim->delay_buf_size = 0;
    }
    if (lim->temp_buf_ptr != NULL) {
        ALOGI("%s free temp_buf_ptr %p, bytes %d", __func__, lim->temp_buf_ptr, lim->temp_buf_size);
        aml_audio_free(lim->temp_buf_ptr);
        lim->temp_buf_ptr = NULL;
        lim->temp_buf_size = 0;
    }
    aml_planar_free_buf(&lim->delay_planar_buf);
    aml_planar_free_buf(&lim->temp_planar_buf);

    for (i = 0; i < LimEase_Max; i++) {
        p_curve = &lim->curves[i];
        if (p_curve->data_buf_ptr) {
            ALOGI("%s free curves type %d, bytes %d", __func__, p_curve->type, p_curve->data_buf_size);
            aml_audio_free(p_curve->data_buf_ptr);
            p_curve->data_buf_ptr = NULL;
            p_curve->data_buf_size = 0;
            p_curve->data_len = 0;
        }
    }

    lim->enable = 0;
    aml_audio_free(lim);
    ALOGI("%s success", __func__);
}

static void limiter_smooth_output_gain(aml_audio_limiter_st *lim)
{
    int percent = 0;
    float gain_step = 0.0f;
    float last_average = 0.0f;
    float diff_value = 0.0f;
    float adjust_gain = 0.0f;
    float out_curr_gain = 0.0f;
    const float AVERAGE_FACTOR = 0.05;

    // when process_frames >=256 frames, output gain is good enough to handle extreme case.
    if (lim == NULL || lim->process_frames <= 0 || lim->process_frames >= 256) {
        return;
    }
    lim->out_last_gain = lim->out_curr_gain;
    out_curr_gain = lim->curr_gain;

    if (is_float_equal(lim->last_gain, 1.0f) && is_float_equal(lim->curr_gain, 1.0f)) {
        lim->out_curr_gain = 1.0f;
        lim->average_gain = 0;
        lim->out_lazy_count = 0;
        return;
    }

    last_average = lim->average_gain;
    gain_step = (lim->curr_gain - lim->last_gain) / lim->process_frames;
    lim->average_gain = lim->average_gain * (1 - AVERAGE_FACTOR) + lim->curr_gain * AVERAGE_FACTOR;
    diff_value = lim->average_gain - last_average;
    percent = (diff_value * 100 / AVERAGE_FACTOR);

    // sinetone sample is stable, avoid tiny jitter
    ALOGV("%s percent %d, __gain_step %f, ", __func__, percent, gain_step);
    if (percent == 0) {
        if (gain_step > 0.000001) {
            lim->out_lazy_count += 1;
        } else if (gain_step < 0) {
            lim->out_lazy_count = 0;
        }

        if (gain_step > 0.000001 && lim->out_lazy_count <= 2 && (lim->curr_gain - lim->last_gain < 0.005)) {
            out_curr_gain = lim->out_last_gain;
        }
    }

    lim->out_curr_gain = out_curr_gain;
}

static float limiter_find_sample_max_float(const float *buffer, const int count)
{
    int i = 0;
    float sample_max = 0.0f;
    float sample_abs = 0.0f;

    for (i = 0; i < count; i++) {
        sample_abs = (buffer[i] < 0 ? -(buffer[i]) : buffer[i]);
        if (sample_max < sample_abs) {
            sample_max = sample_abs;
        }
    }
    return sample_max;
}

static float limiter_planar_find_sample_max_float(
        const aml_planar_buf_st *p_planar_buf, int frame_offset, int proc_frames)
{
    int i = 0;
    int j = 0;
    float sample_max = 0.0f;
    float sample_abs = 0.0f;
    const float *pch = NULL;
    const float **ppdata = (const float **)p_planar_buf->ch_data;
    int ch_num = p_planar_buf->ch_num;
    int buf_frames = p_planar_buf->per_ch_frames;

    if (frame_offset + proc_frames > buf_frames) {
        AM_LOGW("offset %d + proc %d > buf_frames %d", frame_offset, proc_frames, buf_frames);
        proc_frames = buf_frames - frame_offset;
        if (proc_frames < 0) {
            proc_frames = 0;
        }
    }

#ifndef AML_AUDIO_ARM_NEON
    for (i = 0; i < ch_num; i++) {
        pch = ppdata[i] + frame_offset;
        for (j = 0; j < proc_frames; j++) {
            sample_abs = (pch[j] < 0 ? -(pch[j]) : pch[j]);
            if (sample_max < sample_abs) {
                sample_max = sample_abs;
            }
        }
    }
#else
    float32x4_t vmax_vec = vdupq_n_f32(0.0f);
    int limit = proc_frames & ~3;

    for (i = 0; i < ch_num; i++) {
        pch = ppdata[i] + frame_offset;
        for (j = 0; j < limit; j += 4) {
            float32x4_t vdata = vld1q_f32(pch + j);
            float32x4_t vabs = vabsq_f32(vdata);
            vmax_vec = vmaxq_f32(vmax_vec, vabs);
        }

        for (; j < proc_frames; j++) {
            float sample_abs = (pch[j] < 0.0f ? -(pch[j]) : pch[j]);
            if (sample_max < sample_abs) {
                sample_max = sample_abs;
            }
        }
    }

    float vec_max = 0.0f;
#if defined(__aarch64__)
    vec_max = vmaxvq_f32(vmax_vec);
#else
    float temp[4];
    vst1q_f32(temp, vmax_vec);
    vec_max = temp[0];
    for (int k = 1; k < 4; k++) {
        if (vec_max < temp[k]) {
            vec_max = temp[k];
        }
    }
#endif
    sample_max = ((sample_max > vec_max) ? sample_max : vec_max);
#endif

    return sample_max;
}

static int32_t limiter_find_sample_max_int32(const int32_t *buffer, const int count)
{
    int i = 0;
    int32_t sample_max = 0;
    int32_t sample_abs = 0;

#ifndef AML_AUDIO_ARM_NEON
    for (i = 0; i < count; i++) {
        sample_abs = (buffer[i] < 0 ? -(buffer[i]) : buffer[i]);
        if (sample_max < sample_abs) {
            sample_max = sample_abs;
        }
    }
#else
    int32x4_t vmax_vec = vdupq_n_s32(0);
    int limit = count & ~3;

    for (i = 0; i < limit; i += 4) {
        int32x4_t vdata = vld1q_s32(buffer + i);
        int32x4_t vabs = vabsq_s32(vdata);
        vmax_vec = vmaxq_s32(vmax_vec, vabs);
    }

    int32_t vec_max = 0;
    #if defined(__aarch64__)
    vec_max = vmaxvq_s32(vmax_vec);
    #else
    int32x2_t vsum_high = vget_high_s32(vmax_vec);
    int32x2_t vsum_low = vget_low_s32(vmax_vec);
    int32x2_t vmax_2 = vmax_s32(vsum_high, vsum_low);
    int32x2_t vmax_p = vpmax_s32(vmax_2, vmax_2);
    vec_max = vget_lane_s32(vmax_p, 0);
    #endif

    if (vec_max > sample_max) {
        sample_max = vec_max;
    }
    for (; i < count; i++) {
        int32_t sample_abs = (buffer[i] < 0 ? -(buffer[i]) : buffer[i]);
        if (sample_max < sample_abs) {
            sample_max = sample_abs;
        }
    }
#endif

    return sample_max;
}

static int32_t limiter_planar_find_sample_max_int32(
        const aml_planar_buf_st *p_planar_buf, int frame_offset, int proc_frames)
{
    int i = 0;
    int j = 0;
    int32_t sample_max = 0.0f;
    int32_t sample_abs = 0.0f;
    const int32_t *pch = NULL;
    const int32_t **ppdata = (const int32_t **)p_planar_buf->ch_data;
    int ch_num = p_planar_buf->ch_num;
    int buf_frames = p_planar_buf->per_ch_frames;

    if (frame_offset + proc_frames > buf_frames) {
        AM_LOGW("offset %d + proc %d > buf_frames %d", frame_offset, proc_frames, buf_frames);
        proc_frames = buf_frames - frame_offset;
        if (proc_frames < 0) {
            proc_frames = 0;
        }
    }

    for (i = 0; i < ch_num; i++) {
        pch = ppdata[i] + frame_offset;
        for (j = 0; j < proc_frames; j++) {
            sample_abs = (pch[j] < 0 ? -(pch[j]) : pch[j]);
            if (sample_max < sample_abs) {
                sample_max = sample_abs;
            }
        }
    }
    return sample_max;
}

static limiter_value limiter_get_block_max_value(void *limiter,
            const void *buffer, const int sample_count)
{
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;
    limiter_value max_value;

    memset(&max_value, 0, sizeof(max_value));
    if (lim->format == AUDIO_FORMAT_PCM_FLOAT) {
        max_value.f = limiter_find_sample_max_float(buffer, sample_count);
    } else {
        max_value.i = limiter_find_sample_max_int32(buffer, sample_count);
    }
    return max_value;
}

static limiter_value limiter_planar_get_block_max_value(void *limiter,
            const aml_planar_buf_st *p_planar_buf, int frame_offset, int proc_frames)
{
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;
    limiter_value max_value;

    memset(&max_value, 0, sizeof(max_value));
    if (lim->format == AUDIO_FORMAT_PCM_FLOAT) {
        max_value.f = limiter_planar_find_sample_max_float(p_planar_buf, frame_offset, proc_frames);
    } else {
        max_value.i = limiter_planar_find_sample_max_int32(p_planar_buf, frame_offset, proc_frames);
    }
    return max_value;
}


static void limiter_calculate_gain(void *limiter, limiter_value block_max_value)
{
    float gain_new = 1.0f;
    const float PRECISION = 1e-04;
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;
    int debug_value = get_debug_value(AML_DEBUG_AUDIOHAL_LIMITER);

    float f_sample_max = 0.0f;
    float f_current_max = 0.0f;
    int   i_sample_max = 0;
    int   i_current_max = 0;

    if (lim == NULL || lim->enable == 0) {
        return;
    }

    // find out the max sample value
    if (lim->format == AUDIO_FORMAT_PCM_FLOAT) {
        f_current_max = block_max_value.f;
        f_sample_max = f_current_max;
        if (f_sample_max < lim->last_sample_max.f) {
            f_sample_max = lim->last_sample_max.f;
        }
        lim->last_sample_max.f = f_current_max;
        if (debug_value) {
            ALOGI("%s f_current_max %f, f_sample_max %f", __func__, f_current_max, f_sample_max);
        }
    } else {
        i_current_max = block_max_value.i;
        i_sample_max = i_current_max;
        if (i_sample_max < lim->last_sample_max.i) {
            i_sample_max = lim->last_sample_max.i;
        }
        lim->last_sample_max.i = i_current_max;
        if (debug_value) {
            ALOGI("%s i_current_max %d, i_sample_max %d", __func__, i_current_max, i_sample_max);
        }
    }
    lim->last_gain = lim->curr_gain;

    // limit output data level
    if (lim->format == AUDIO_FORMAT_PCM_FLOAT) {
        if (f_sample_max > lim->peak_float) {
            gain_new = lim->peak_float / f_sample_max;
        }
    } else {
        if (i_sample_max > lim->peak_int32) {
            gain_new = ((float)lim->peak_int32) / i_sample_max;
        }
    }

    // calculate a proper gain value
    if (!is_float_equal(gain_new, 1.0f) || !is_float_equal(lim->last_gain, 1.0f)) {
        if (gain_new <= lim->curr_gain) {
            lim->curr_gain = gain_new;
            lim->release_delay_count = 0;
        } else {
            if (lim->release_delay_count < lim->release_delay) {
                lim->release_delay_count += 1;
            } else {
                //slow release time
                lim->curr_gain += (gain_new - lim->curr_gain) * lim->release_factor;
            }
        }
    }

    if (lim->curr_gain > 1.0f) {
        lim->curr_gain = 1.0f;
    }
    if ((fabs(lim->curr_gain - 1.0f) < PRECISION)) {
        // Avoid gain value very close to 0.9999(0.0001)
        lim->curr_gain = 1.0f;
    }
    if (debug_value) {
        ALOGI("%s lim %p curr_gain %f", __func__, lim, lim->curr_gain);
    }

    // Patch for algorithm shortcoming
    limiter_smooth_output_gain(lim);

    return;
}

static inline void limiter_get_gain(aml_audio_limiter_st *limiter, float *last_gain, float *curr_gain)
{
    *last_gain = limiter->out_last_gain;
    *curr_gain = limiter->out_curr_gain;
}


static float limiter_calculate_factor(int time_ms, int proc_frames, int sample_rate)
{
    /*
     * Y = Y * factor + X * (1 - factor)
     * Yn − X = (factor)^n ∗(Y0 - X)
     * (factor)^n = (Yn - X) / (Y0 − X)
     * (factor)^n < target
     *
     * count * log(factor) < log(target)
     * log(factor) < log(target) / count
     *
     * factor = exp(log(target) / count)
    */

    double factor = 1.0f;
    float  count = (float)time_ms * sample_rate / (proc_frames * 1000);
    const float TARGET = 5.0f / 100;    // Diff 0.05 : is regarded attack or release action complete

    ALOGI("%s : count %.04f, proc_frames %d, sample_rate %d, time_ms %d, target %f", __func__,
        count, proc_frames, sample_rate, time_ms, TARGET);
    factor = exp(log(TARGET) / count);

    // arrvie 1/2 X :
    int half_index = log(1 - 0.5) / log(factor);
    ALOGI("%s : arrive half of target = %d\n", __func__, half_index);

    return factor;
}

static void limiter_verify_factor(float factor, int count)
{
    float X = 2.0f;
    float Y = 1.0f;

    int i = 0;
    for (i = 0; i < count; i++) {
        ALOGD("%f", Y);
        Y = Y * factor + X * (1.0f - factor);
    }
}

int aml_audio_limiter_set(void *limiter, float peak_level, int attack_time __unused, int release_time, int proc_frames)
{
    char info_buf[32];
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;

    if (lim == NULL) {
        return -1;
    }

    if (attack_time < 30) {
        attack_time = 30;
    } else if (attack_time > 300) {
        attack_time = 300;
    }

    if (release_time < 60) {
        release_time = 60;
    } else if (release_time > 600) {
        release_time = 600;
    }

    if (peak_level < 0.0f || peak_level > 1.0f) {
        ALOGE("%s fail, invalid peak_level %f !", __func__, peak_level);
        return -1;
    }

    lim->release_factor = limiter_calculate_factor(release_time, proc_frames, 48000);
    lim->response_factor = limiter_calculate_factor(attack_time, proc_frames, 48000);
    lim->process_frames = proc_frames;
    lim->release_delay = -1;

    switch (proc_frames) {
        case 384:
            lim->release_delay = 1;
            break;
        case 256:
            lim->release_delay = 2;
            break;
        case 120:
        case 128:
            lim->release_delay = 3;
            break;
        case 64:
            lim->release_delay = 6;
            break;
        default:
            break;
    }
    if (lim->release_delay <= 0) {
        ALOGE("%s fail, not support proc_frames %d !", __func__, proc_frames);
        return -1;
    }

    //limiter_gen_curve_data(lim, LimEase_Linear, proc_frames);
    limiter_gen_curve_data(lim, LimEase_InOutQuad, proc_frames);

    memset(info_buf, 0, sizeof(info_buf));
    if (lim->format == AUDIO_FORMAT_PCM_FLOAT) {
        lim->peak_float = peak_level;
        snprintf(info_buf, sizeof(info_buf)-1, "float %.03f", peak_level);
    } else {
        if (is_float_equal(peak_level, 0.125)) {
            lim->peak_int32 = LIMITER_INT32_0DB / 8;
        } else if (is_float_equal(peak_level, 0.25)) {
            lim->peak_int32 = LIMITER_INT32_0DB / 4;
        } else if (is_float_equal(peak_level, 0.5)) {
            lim->peak_int32 = LIMITER_INT32_0DB / 2;
        } else {
            lim->peak_int32 = LIMITER_INT32_0DB * peak_level;
        }
        snprintf(info_buf, sizeof(info_buf)-1, "int32 %d", lim->peak_int32);
    }
    //lim->pre_gain = peak_level;
    lim->post_gain = 1.0f / peak_level;

    lim->average_gain = 1.0f;
    lim->out_lazy_count = 0;

    ALOGI("%s release_factor = %f(release_time %d ms), process_frames = %d, release_delay = %d", __func__,
            lim->release_factor, release_time, lim->process_frames, lim->release_delay);
    ALOGI("%s peak_level: %f (dB %.03f, %s), post_gain %.03f,\n", __func__,
            peak_level, AmplToDb(peak_level), info_buf, lim->post_gain);

    return 0;
}

static inline float limiter_ease_next(limiter_ease_type_e ease, float t, float b, float c, float d)
{
    float result = 0.0f;

    switch (ease) {
        case LimEase_Linear:
            result = (c * t) / d + b;
            break;
        case LimEase_InOutQuad:
            if ((t /= d / 2) < 1) {
                result = ((c / 2) * (t * t)) + b;
            } else {
                --t;
                result = -c / 2 * (((t - 2) * t) - 1) + b;
            }
            break;
        case LimEase_InOutCubic:
            if ((t /= d / 2) < 1) {
                result = c / 2 * t * t * t + b;
            } else {
                t -= 2;
                result = c / 2 * (t * t * t + 2) + b;
            }
            break;
        case LimEase_InOutQuart:
            if ((t /= d / 2) < 1) {
                result = c / 2 * t * t * t * t + b;
            } else {
                t -= 2;
                result = -c / 2 * (t * t * t * t - 2) + b;
            }
            break;
        default:
            break;
    }
    return result;
}

static int limiter_gen_curve_data(aml_audio_limiter_st *lim, limiter_ease_type_e ease_type, int proc_frames)
{
    int i = 0;
    int ret = 0;
    int ease_frames = proc_frames;
    float vol_delta = 1.0f;
    float start_volume = 0.0f;
    float current_volume = 0.0f;
    float ease_frames_elapsed = 0.0f;
    limiter_curve_st *p_curve = NULL;
    size_t req_buf_size = 0;

    if (ease_type < 0 || ease_type >= LimEase_Max) {
        ALOGE("%s : invalid ease_type %d", __func__, ease_type);
        return -1;
    }
    p_curve = &lim->curves[ease_type];
    req_buf_size = sizeof(float) * proc_frames;

    ret = aml_audio_check_and_realloc((void **)&p_curve->data_buf_ptr, &p_curve->data_buf_size, req_buf_size);
    if ((ret != 0) || (p_curve->data_buf_ptr == NULL)) {
        ALOGE("allocate data_buf_ptr(%zu bytes) failed", req_buf_size);
        return -1;
    }
    memset(p_curve->data_buf_ptr, 0, p_curve->data_buf_size);

    for (i = 0; i < proc_frames; i++) {
        current_volume = limiter_ease_next(ease_type, ease_frames_elapsed, start_volume, vol_delta, ease_frames);
        p_curve->data_buf_ptr[i] = current_volume;
        ease_frames_elapsed++;
    }
    p_curve->type = ease_type;
    p_curve->data_len = proc_frames;

    return 0;
}

static inline float * get_curver_data(aml_audio_limiter_st *lim, limiter_ease_type_e ease_type, int proc_frames)
{
    float *p_curve_data = lim->curves[ease_type].data_buf_ptr;

    if (p_curve_data == NULL || lim->curves[ease_type].data_len < proc_frames) {
        if (limiter_gen_curve_data(lim, ease_type, proc_frames) != 0) {
            ALOGE("%s limiter_gen_curve_data type %d fail !", __func__, ease_type);
            return NULL;
        }
        p_curve_data = lim->curves[ease_type].data_buf_ptr;
    }
    return p_curve_data;
}

static void limiter_apply_fixed_gain(void *buf, float gain_val, int total_samples, int format)
{
    int i = 0;
    int32_t *input32 = (int32_t *)buf;
    float *input_float = (float *)buf;

    if (format == AUDIO_FORMAT_PCM_32_BIT) {
        for (i = 0; i < total_samples; i++) {
            input32[i] = clamp32((int64_t)(gain_val * input32[i]));
        }
    } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
        for (i = 0; i < total_samples; i++) {
            input_float[i] = clamp_float(gain_val * input_float[i]);
        }
    }
}

static void limiter_apply_diff_gain(void *buf, float last_gain, float diff_gain, float *p_fade_curve,
    int frame_num, int channels, int format)
{
    int i = 0, j = 0;
    int32_t *input32 = (int32_t *)buf;
    float *input_float = (float *)buf;
    float next_gain = 1.0f;

    if (format == AUDIO_FORMAT_PCM_32_BIT) {
        for (i = 0; i < frame_num; i++) {
            //next_gain = last_gain + i * gain_step;
            next_gain = last_gain + diff_gain * p_fade_curve[i];
            for (j = 0; j < channels; j ++) {
                input32[i * channels + j] = clamp32((int64_t)(next_gain * input32[i * channels + j]));
            }
        }
    } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
        for (i = 0; i < frame_num; i++) {
            //next_gain = last_gain + i * gain_step;
            next_gain = last_gain + diff_gain * p_fade_curve[i];
            for (j = 0; j < channels; j ++) {
                input_float[i * channels + j] = clamp_float((next_gain * input_float[i * channels + j]));
            }
        }
    }
}

#ifdef AML_AUDIO_ARM_NEON
static void limiter_apply_fixed_gain_neon(void *buf, float gain_val, int total_samples, int format)
{
    int i = 0;
    int32_t *input32 = (int32_t *)buf;
    float *input_float = (float *)buf;

    if (format == AUDIO_FORMAT_PCM_32_BIT) {
        float32x4_t vgain = vdupq_n_f32(gain_val);
        int limit = total_samples & ~3;

        for (i = 0; i < limit; i += 4) {
            int32x4_t vdata = vld1q_s32(input32 + i);
            float32x4_t vdata_f = vcvtq_f32_s32(vdata);
            float32x4_t vres_f = vmulq_f32(vdata_f, vgain);
            // Hardware-level conversion and saturation cutoff
            int32x4_t vres = vcvtq_s32_f32(vres_f);
            vst1q_s32(input32 + i, vres);
        }
        for (; i < total_samples; i++) {
            input32[i] = clamp32((int64_t)(gain_val * input32[i]));
        }
    } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
        float32x4_t vgain = vdupq_n_f32(gain_val);
        float32x4_t vmin_val = vdupq_n_f32(-1.0f);
        float32x4_t vmax_val = vdupq_n_f32(1.0f);
        int limit = total_samples & ~3;

        for (i = 0; i < limit; i += 4) {
            float32x4_t vdata = vld1q_f32(input_float + i);
            float32x4_t vres = vmulq_f32(vdata, vgain);
            // Hardware-level Clamp for smoothing out branches
            vres = vmaxq_f32(vres, vmin_val);
            vres = vminq_f32(vres, vmax_val);
            vst1q_f32(input_float + i, vres);
        }
        for (; i < total_samples; i++) {
            input_float[i] = clamp_float(gain_val * input_float[i]);
        }
    }
}

static void limiter_apply_diff_gain_neon(void *buf, float last_gain, float diff_gain, float *p_fade_curve,
    int frame_num, int channels, int format)
{
    int i = 0, j = 0;
    int32_t *input32 = (int32_t *)buf;
    float *input_float = (float *)buf;
    float next_gain = 1.0f;

    if (format == AUDIO_FORMAT_PCM_32_BIT) {
        if (channels == 2) {
            for (i = 0; i < frame_num; i++) {
                next_gain = last_gain + diff_gain * p_fade_curve[i];
                float32x2_t vgain = vdup_n_f32(next_gain);

                int32x2_t vdata = vld1_s32(input32 + i * 2);
                float32x2_t vdata_f = vcvt_f32_s32(vdata);
                float32x2_t vres_f = vmul_f32(vdata_f, vgain);
                int32x2_t vres = vcvt_s32_f32(vres_f);
                vst1_s32(input32 + i * 2, vres);
            }
        } else if (channels == 1) {
            int limit = frame_num & ~3;
            float32x4_t vlast = vdupq_n_f32(last_gain);

            for (i = 0; i < limit; i += 4) {
                float32x4_t vcurve = vld1q_f32(p_fade_curve + i);
                // vgain = vlast + vcurve * diff_gain
                float32x4_t vgain = vmlaq_n_f32(vlast, vcurve, diff_gain);

                int32x4_t vdata = vld1q_s32(input32 + i);
                float32x4_t vdata_f = vcvtq_f32_s32(vdata);
                float32x4_t vres_f = vmulq_f32(vdata_f, vgain);
                int32x4_t vres = vcvtq_s32_f32(vres_f);
                vst1q_s32(input32 + i, vres);
            }
            for (; i < frame_num; i++) {
                next_gain = last_gain + diff_gain * p_fade_curve[i];
                input32[i] = clamp32((int64_t)(next_gain * input32[i]));
            }
        } else {
            for (i = 0; i < frame_num; i++) {
                next_gain = last_gain + diff_gain * p_fade_curve[i];
                float32x4_t vgain = vdupq_n_f32(next_gain);

                int ch_limit = channels & ~3;
                int32_t *p_in = input32 + i * channels;

                for (j = 0; j < ch_limit; j += 4) {
                    int32x4_t vdata = vld1q_s32(p_in + j);
                    float32x4_t vdata_f = vcvtq_f32_s32(vdata);
                    float32x4_t vres_f = vmulq_f32(vdata_f, vgain);
                    int32x4_t vres = vcvtq_s32_f32(vres_f);
                    vst1q_s32(p_in + j, vres);
                }
                for (; j < channels; j++) {
                    p_in[j] = clamp32((int64_t)(next_gain * p_in[j]));
                }
            }
        }
    } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
        float32x4_t vmin_val = vdupq_n_f32(-1.0f);
        float32x4_t vmax_val = vdupq_n_f32(1.0f);
        float32x2_t vmin_val2 = vdup_n_f32(-1.0f);
        float32x2_t vmax_val2 = vdup_n_f32(1.0f);

        if (channels == 2) {
            for (i = 0; i < frame_num; i++) {
                next_gain = last_gain + diff_gain * p_fade_curve[i];
                float32x2_t vgain = vdup_n_f32(next_gain);

                float32x2_t vdata = vld1_f32(input_float + i * 2);
                float32x2_t vres = vmul_f32(vdata, vgain);
                vres = vmax_f32(vres, vmin_val2);
                vres = vmin_f32(vres, vmax_val2);
                vst1_f32(input_float + i * 2, vres);
            }
        } else if (channels == 1) {
            int limit = frame_num & ~3;
            float32x4_t vlast = vdupq_n_f32(last_gain);

            for (i = 0; i < limit; i += 4) {
                float32x4_t vcurve = vld1q_f32(p_fade_curve + i);
                float32x4_t vgain = vmlaq_n_f32(vlast, vcurve, diff_gain);
                float32x4_t vdata = vld1q_f32(input_float + i);
                float32x4_t vres = vmulq_f32(vdata, vgain);

                vres = vmaxq_f32(vres, vmin_val);
                vres = vminq_f32(vres, vmax_val);
                vst1q_f32(input_float + i, vres);
            }
            for (; i < frame_num; i++) {
                next_gain = last_gain + diff_gain * p_fade_curve[i];
                input_float[i] = clamp_float(next_gain * input_float[i]);
            }
        } else {
            for (i = 0; i < frame_num; i++) {
                next_gain = last_gain + diff_gain * p_fade_curve[i];
                float32x4_t vgain = vdupq_n_f32(next_gain);

                int ch_limit = channels & ~3;
                float *p_in = input_float + i * channels;

                for (j = 0; j < ch_limit; j += 4) {
                    float32x4_t vdata = vld1q_f32(p_in + j);
                    float32x4_t vres = vmulq_f32(vdata, vgain);
                    vres = vmaxq_f32(vres, vmin_val);
                    vres = vminq_f32(vres, vmax_val);
                    vst1q_f32(p_in + j, vres);
                }
                for (; j < channels; j++) {
                    p_in[j] = clamp_float(next_gain * p_in[j]);
                }
            }
        }
    }
}
#endif

static void limiter_apply_gain_fade(aml_audio_limiter_st *lim,
        float last_gain, float curr_gain, void *buf, int frame_num, int channels, int format)
{
    float diff_gain = 0.0f;
    float *p_fade_curve = NULL;
    int debug_value = get_debug_value(AML_DEBUG_AUDIOHAL_LIMITER);

    if (buf == NULL || channels == 0 || frame_num == 0) {
        return;
    }
    p_fade_curve = get_curver_data(lim, LimEase_InOutQuad, frame_num);
    if (p_fade_curve == NULL) {
        ALOGE("%s p_fade_curve is NULL", __func__);
        return;
    }

    if (!is_float_equal(last_gain, curr_gain)) {
        diff_gain = curr_gain - last_gain;
    } else {
        if (is_float_equal(curr_gain, 1.0f)) {
            goto exit;
        }
    }

#ifndef AML_AUDIO_ARM_NEON
    if (is_float_equal(diff_gain, 0.0f)) {
        limiter_apply_fixed_gain(buf, last_gain, frame_num * channels, format);
    } else {
        limiter_apply_diff_gain(buf, last_gain, diff_gain, p_fade_curve, frame_num, channels, format);
    }
#else
    if (is_float_equal(diff_gain, 0.0f)) {
        limiter_apply_fixed_gain_neon(buf, last_gain, frame_num * channels, format);
    } else {
        limiter_apply_diff_gain_neon(buf, last_gain, diff_gain, p_fade_curve, frame_num, channels, format);
    }
#endif

exit:
    if (debug_value) {
        char info_buf[32];

        memset(info_buf, 0, sizeof(info_buf));
        if (format == AUDIO_FORMAT_PCM_32_BIT) {
            int sample_max = limiter_find_sample_max_int32(buf, frame_num * channels);
            snprintf(info_buf, sizeof(info_buf)-1, "%d, %.03f", sample_max, ((float)sample_max)/INT32_MAX);
        } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
            float sample_max = limiter_find_sample_max_float(buf, frame_num * channels);
            snprintf(info_buf, sizeof(info_buf)-1, "%.03f", sample_max);
        }
        ALOGI("%s %p final sample_max %s", __func__, lim, info_buf);
    }

    return;
}

static void limiter_planar_apply_gain_fade(aml_audio_limiter_st *lim,
            float last_gain, float curr_gain, aml_planar_buf_st *p_planar_buf, int frame_num)
{
    unsigned int i = 0, j= 0;
    float gain_step = 0.0f;
    float next_gain = 1.0f;
    float diff_gain = 0.0f;
    float *p_fade_curve = NULL;
    int debug_value = get_debug_value(AML_DEBUG_AUDIOHAL_LIMITER);

    if (p_planar_buf == NULL || frame_num <= 0) {
        return;
    }
    p_fade_curve = get_curver_data(lim, LimEase_InOutQuad, frame_num);
    if (p_fade_curve == NULL) {
        ALOGE("%s p_fade_curve is NULL", __func__);
        return;
    }

    if (!is_float_equal(last_gain, curr_gain)) {
        gain_step = (curr_gain - last_gain)/frame_num;
        diff_gain = curr_gain - last_gain;
    } else {
        // if gain value is 1.0f, not need to process and exit
        if (is_float_equal(curr_gain, 1.0f)) {
            goto exit;
        }
    }

    if (frame_num > p_planar_buf->per_ch_frames) {
        ALOGW("%s : frame_num(%d)  truncate to %d", __func__, frame_num, p_planar_buf->per_ch_frames);
        frame_num = p_planar_buf->per_ch_frames;
    }

    for (i = 0; i < p_planar_buf->ch_num; i++) {
        if (p_planar_buf->format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *p_ch_int32 = p_planar_buf->ch_data[i];
            for (j = 0; j < frame_num; j++) {
                //next_gain = last_gain + i * gain_step;
                next_gain = last_gain + diff_gain * p_fade_curve[j];
                p_ch_int32[j] = clamp32((int64_t)(next_gain * p_ch_int32[j]));
            }
        } else if (p_planar_buf->format == AUDIO_FORMAT_PCM_FLOAT) {
            float *p_ch_float = p_planar_buf->ch_data[i];
            for (j = 0; j < frame_num; j++) {
                //next_gain = last_gain + i * gain_step;
                next_gain = last_gain + diff_gain * p_fade_curve[i];
                p_ch_float[j] = clamp_float((next_gain * p_ch_float[j]));
            }
        }
    }

exit:
    if (debug_value) {
        char info_buf[32];

        memset(info_buf, 0, sizeof(info_buf));
        if (p_planar_buf->format == AUDIO_FORMAT_PCM_32_BIT) {
            int sample_max = limiter_planar_find_sample_max_int32(p_planar_buf, 0, frame_num);
            snprintf(info_buf, sizeof(info_buf)-1, "%d, %.03f", sample_max, ((float)sample_max)/INT32_MAX);
        } else if (p_planar_buf->format == AUDIO_FORMAT_PCM_FLOAT) {
            float sample_max = limiter_planar_find_sample_max_float(p_planar_buf, 0, frame_num);
            snprintf(info_buf, sizeof(info_buf)-1, "%.03f", sample_max);
        }
        ALOGI("%s %p final sample_max %s", __func__, lim, info_buf);
    }

    return;
}


int aml_audio_limiter_process(void *limiter,
    void *dst_buf, const audio_format_t dst_format,
    const void *src_buf, const audio_format_t src_format,
    const int channels, const int frame_num)
{
    int i = 0;
    int ret = 0;
    int block_frames = 0;
    int block_samples = 0;
    int handle_samples = 0;
    const int sample_size = 4;
    size_t block_bytes = 0;
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;
    const void *delay_buf_src = NULL;
    int debug_value = get_debug_value(AML_DEBUG_AUDIOHAL_LIMITER);

    float last_gain = 1.0f;
    float curr_gain = 1.0f;
    float last_boost = 1.0f;
    float curr_boost = 1.0f;
    limiter_value block_max_value;

    if (limiter == NULL || dst_buf == NULL || src_buf == NULL || channels <= 0 || frame_num <= 0) {
        ALOGE("%s invalid param (limiter %p, buffer (%p, %p), channels %d, frame_num %d)", __func__,
            limiter, dst_buf, src_buf, channels, frame_num);
        return -1;
    }
    if (!lim->enable) {
        ALOGV("%s : limiter is not enable !", __func__);
        return -1;
    }
    memset(&block_max_value, 0, sizeof(block_max_value));

    if (lim->format != src_format) {
        ALOGE("%s limiter format(%d) does NOT match src format(%d)", __func__, lim->format, src_format);
        return -1;
    }
    if ((frame_num % lim->process_frames) != 0) {
        ALOGE("%s not support frame_num %d (limiter process_frames %d)", __func__, frame_num, lim->process_frames);
        return -1;
    }

    block_frames = lim->process_frames;
    block_samples = block_frames * channels;
    block_bytes = block_samples * sample_size;
    ret = aml_audio_check_and_realloc(&lim->delay_buf_ptr, &lim->delay_buf_size, block_bytes);
    if ((ret != 0) || (lim->delay_buf_ptr == NULL)) {
        AM_LOGE("allocate delay_buf_ptr(%d bytes) failed", block_bytes);
        return -1;
    }
    ret = aml_audio_check_and_realloc(&lim->temp_buf_ptr, &lim->temp_buf_size, block_bytes);
    if ((ret != 0) || (lim->temp_buf_ptr == NULL)) {
        AM_LOGE("allocate temp_buf_ptr(%d bytes) failed", block_bytes);
        return -1;
    }

    for (handle_samples = 0; handle_samples < frame_num * channels; handle_samples += block_samples) {
        // calculate gain
        block_max_value = limiter_get_block_max_value(lim, src_buf, block_samples);
        limiter_calculate_gain(lim, block_max_value);
        limiter_get_gain(lim, &last_gain, &curr_gain);
        if (debug_value) {
            ALOGI("%s limiter %p, last_gain %f, curr_gain %f", __func__, lim, last_gain, curr_gain);
        }

        // apply boost gain to delay buffer
        last_boost = last_gain * lim->post_gain;
        curr_boost = curr_gain * lim->post_gain;
        limiter_apply_gain_fade(lim, last_boost, curr_boost, lim->delay_buf_ptr, block_frames, channels, lim->format);

        // output delay buffer data, then move input buffer data into it
        delay_buf_src = src_buf;
        if (src_buf == dst_buf) {
            memcpy(lim->temp_buf_ptr, src_buf, block_bytes);
            delay_buf_src = lim->temp_buf_ptr;
        }

        if (lim->format == dst_format) {
            memcpy(dst_buf, lim->delay_buf_ptr, block_bytes);
        } else {
            memcpy_by_audio_format(dst_buf, dst_format, lim->delay_buf_ptr, lim->format, block_samples);
        }
        memcpy(lim->delay_buf_ptr, delay_buf_src, block_bytes);

        // update destination and source buffer pointer
        dst_buf = (uint8_t *)dst_buf + block_bytes;
        src_buf = (const uint8_t *)src_buf + block_bytes;
    }

    return 0;
}


int aml_audio_limiter_planar_process(void *limiter,
            aml_planar_buf_st *p_src_buf, aml_planar_buf_st *p_dst_buf, audio_format_t dst_format)
{
    int i = 0;
    int ret = 0;
    int block_frames = 0;
    int handle_frames = 0;
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;
    int ch_num = 0;
    int frame_num = 0;
    audio_format_t src_format;
    const void *p_src_ch = NULL;
    void *p_dst_ch = NULL;
    int debug_value = get_debug_value(AML_DEBUG_AUDIOHAL_LIMITER);

    float last_gain = 1.0f;
    float curr_gain = 1.0f;
    float last_boost = 1.0f;
    float curr_boost = 1.0f;
    limiter_value block_max_value;

    if (limiter == NULL || p_src_buf == NULL || p_dst_buf == NULL
        || p_src_buf->ch_num <= 0 || p_src_buf->per_ch_frames <= 0) {
        AM_LOGE("invalid param, limiter %p, buffer (src %p, dst %p), channels %d, frame_num %d)",
            limiter, p_src_buf, p_dst_buf, p_src_buf->ch_num, p_src_buf->per_ch_frames);
        return -1;
    }
    if (!lim->enable) {
        ALOGV("%s : limiter is not enable !", __func__);
        return -1;
    }
    memset(&block_max_value, 0, sizeof(block_max_value));

    ch_num = p_src_buf->ch_num;
    src_format = p_src_buf->format;
    frame_num = p_src_buf->per_ch_frames;

    if (lim->format != src_format) {
        ALOGE("%s limiter format(%d) does NOT match src format(%d)", __func__, lim->format, src_format);
        return -1;
    }
    if ((frame_num % lim->process_frames) != 0) {
        ALOGE("%s not support frame_num %d (limiter process_frames %d)", __func__, frame_num, lim->process_frames);
        return -1;
    }

    block_frames = lim->process_frames;
    ret = aml_planar_check_and_realloc_buf(&lim->delay_planar_buf, block_frames, ch_num, src_format);
    if (ret != 0) {
        AM_LOGE("allocate delay_planar_buf(%d frames) failed", block_frames);
        return -1;
    }
    ret = aml_planar_check_and_realloc_buf(&lim->temp_planar_buf, block_frames, ch_num, src_format);
    if (ret != 0) {
        AM_LOGE("allocate temp_planar_buf(%d frames) failed", block_frames);
        return -1;
    }

    for (handle_frames = 0; handle_frames < frame_num; handle_frames += block_frames) {
        // calculate gain
        block_max_value = limiter_planar_get_block_max_value(lim, p_src_buf, handle_frames, block_frames);
        limiter_calculate_gain(lim, block_max_value);
        limiter_get_gain(lim, &last_gain, &curr_gain);
        if (debug_value) {
            ALOGI("%s limiter %p, last_gain %f, curr_gain %f", __func__, lim, last_gain, curr_gain);
        }

        // apply boost gain to delay buffer
        last_boost = last_gain * lim->post_gain;
        curr_boost = curr_gain * lim->post_gain;
        limiter_planar_apply_gain_fade(lim, last_boost, curr_boost, &lim->delay_planar_buf, block_frames);

        if (p_src_buf == p_dst_buf) {
            // temporary save source buffer data, one block frames
            aml_planar_memcpy_buf(&lim->temp_planar_buf, 0, src_format, p_src_buf, handle_frames, block_frames);
        }

        // output the delay buffer data
        aml_planar_memcpy_buf(p_dst_buf, handle_frames, dst_format, &lim->delay_planar_buf, 0, block_frames);

        // move the source buffer data into the delay buffer
        if (p_src_buf == p_dst_buf) {
            p_src_buf->per_ch_frames = frame_num;
            aml_planar_memcpy_buf(&lim->delay_planar_buf, 0, src_format, &lim->temp_planar_buf, 0, block_frames);
        } else {
            aml_planar_memcpy_buf(&lim->delay_planar_buf, 0, src_format, p_src_buf, handle_frames, block_frames);
        }
    }

    return 0;
}


int aml_audio_limiter_enable(void *limiter, bool enable)
{
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;

    if (lim == NULL) {
        ALOGE("%s fail, limiter is NULL", __func__);
        return -1;
    }
    if (lim->enable != enable) {
        aml_audio_limiter_flush(limiter);
    }
    lim->enable = enable;

    ALOGI("%s enable=%d ok", __func__, enable);
    return 0;
}

int aml_audio_limiter_get_delay(void *limiter)
{
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;

    if (lim == NULL || (!lim->enable)) {
        return 0;
    }
    return lim->process_frames;
}

static void limiter_reset(aml_audio_limiter_st *limiter)
{
    limiter->curr_gain = 1.0f;
    limiter->last_gain = 1.0f;
    if (limiter->format == AUDIO_FORMAT_PCM_FLOAT) {
        limiter->last_sample_max.f = 0.0f;
    } else {
        limiter->last_sample_max.i = 0;
    }
    limiter->release_delay_count = 0;

    limiter->average_gain = 1.0f;
    limiter->out_curr_gain = 1.0f;
    limiter->out_last_gain = 1.0f;
    limiter->out_lazy_count = 0;
}

int aml_audio_limiter_flush(void *limiter)
{
    aml_audio_limiter_st *lim = (aml_audio_limiter_st *)limiter;

    if (lim == NULL) {
        return -1;
    }
    if (lim->delay_buf_ptr) {
        memset(lim->delay_buf_ptr, 0, lim->delay_buf_size);
    }
    if (lim->temp_buf_ptr) {
        memset(lim->temp_buf_ptr, 0, lim->temp_buf_size);
    }
    aml_planar_clear_buf(&lim->delay_planar_buf);
    aml_planar_clear_buf(&lim->temp_planar_buf);

    limiter_reset(lim);

    ALOGI("%s ok", __func__);
    return 0;
}
