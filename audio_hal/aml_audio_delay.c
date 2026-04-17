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

#define LOG_TAG "audio_hw_hal_delay"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "aml_audio_delay.h"
#include "audio_hw_utils.h"

static bool g_bAudioDelayInit = false;

/*
 * PCM delay contexts (cross-fade engine).
 * Keep legacy API surface, but replace old ringbuffer algorithm for PCM.
 *
 * RAW (AC3/EAC3/MAT) is intentionally NOT processed by cross-fade.
 */
#define AML_DELAY_FADE_TIME_MS (20)
#define AML_DELAY_EXTRA_BUFFER_MS (10)

static AudioDelay *g_delay_handle[AML_DELAY_OUTPORT_BUTT];
static int g_delay_setting_ms[AML_DELAY_OUTPORT_BUTT];
static const int g_delay_max_ms[AML_DELAY_OUTPORT_BUTT] = {
    AUDIO_DELAY_MAX, AUDIO_DELAY_MAX, AUDIO_DELAY_MAX, AUDIO_DELAY_MAX, AUDIO_DELAY_MAX, AUDIO_DELAY_MAX,AUDIO_DELAY_MAX
};

static inline int aml_delay_get_read_idx(int wp, int delay_frames, int size_frames)
{
    int idx = wp - delay_frames;
    if (idx < 0) idx += size_frames;
    return idx;
}

static inline void aml_delay_update_fade_state(AudioDelay *delay_handle)
{
    if (!delay_handle || !delay_handle->is_fading) {
        return;
    }

    delay_handle->fade_pos += delay_handle->fade_step;
    if (delay_handle->fade_pos >= 1.0f) {
        delay_handle->is_fading = 0;
        delay_handle->fade_pos = 1.0f;
        delay_handle->last_delay_frames = delay_handle->target_delay_frames;

        if (delay_handle->pending_delay_frames != delay_handle->target_delay_frames) {
            delay_handle->last_delay_frames = delay_handle->target_delay_frames;
            delay_handle->target_delay_frames = delay_handle->pending_delay_frames;
            delay_handle->is_fading = 1;
            delay_handle->fade_pos = 0.0f;
        }
    }
}

static inline int aml_delay_bytes_per_sample(aml_delay_pcm_format_t fmt)
{
    return (fmt == AML_DELAY_FORMAT_32BIT_INT) ? 4 : 2;
}

static void aml_delay_free_handle(AudioDelay *delay_handle)
{
    if (!delay_handle) return;
    if (delay_handle->buffer) free(delay_handle->buffer);
    free(delay_handle);
}

static void aml_delay_clear_handle(AudioDelay *delay_handle)
{
    if (!delay_handle) return;
    if (delay_handle->buffer && delay_handle->buffer_size_frames > 0 && delay_handle->channels > 0) {
        const size_t bytes = (size_t)delay_handle->buffer_size_frames * (size_t)delay_handle->channels *
                (size_t)aml_delay_bytes_per_sample(delay_handle->pcm_format);
        memset(delay_handle->buffer, 0, bytes);
    }
    delay_handle->write_pos = 0;
    delay_handle->last_delay_frames = 0;
    delay_handle->target_delay_frames = 0;
    delay_handle->pending_delay_frames = 0;
    delay_handle->is_fading = 0;
    delay_handle->fade_pos = 1.0f;
}

static AudioDelay *aml_delay_get_or_create_handle(aml_audio_delay_type_e type,
        uint32_t sample_rate, uint32_t channels, aml_delay_pcm_format_t fmt, bool is_iec)
{
    if (channels == 0 || channels > 32 || sample_rate == 0) {
        return NULL;
    }

    AudioDelay *delay_handle = g_delay_handle[type];
    const int max_ms = g_delay_max_ms[type];

    /* (Re)create if format/channels changed, or if not created yet. */
    if (delay_handle && (delay_handle->channels != (int)channels || delay_handle->pcm_format != fmt)) {
        aml_delay_free_handle(delay_handle);
        delay_handle = NULL;
        g_delay_handle[type] = NULL;
    }

    if (!delay_handle) {
        delay_handle = (AudioDelay *)calloc(1, sizeof(AudioDelay));
        if (!delay_handle) return NULL;

        delay_handle->channels = (int)channels;
        delay_handle->pcm_format = fmt;
        delay_handle->is_iec = is_iec;
        delay_handle->max_delay_ms = max_ms;
        delay_handle->setting_delay_ms = g_delay_setting_ms[type];
        delay_handle->sample_rate = (int)sample_rate;

        delay_handle->buffer_size_frames = ((max_ms + AML_DELAY_EXTRA_BUFFER_MS) * (int)sample_rate) / 1000;
        if (delay_handle->buffer_size_frames <= 0) {
            aml_delay_free_handle(delay_handle);
            return NULL;
        }

        const size_t bytes = (size_t)delay_handle->buffer_size_frames * (size_t)delay_handle->channels *
                (size_t)aml_delay_bytes_per_sample(fmt);
        delay_handle->buffer = calloc(1, bytes);
        delay_handle->buf_size = bytes;
        if (!delay_handle->buffer) {
            aml_delay_free_handle(delay_handle);
            return NULL;
        }

        delay_handle->fade_pos = 1.0f;
        delay_handle->fade_step = 1.0f; /* will be updated below */

        g_delay_handle[type] = delay_handle;
    }

    /* Update sample_rate dependent params if needed. */
    if (delay_handle->sample_rate != (int)sample_rate) {
        delay_handle->sample_rate = (int)sample_rate;
    }
    const float fade_frames = (float)sample_rate * ((float)AML_DELAY_FADE_TIME_MS / 1000.0f);
    delay_handle->fade_step = (fade_frames > 1.0f) ? (1.0f / fade_frames) : 1.0f;

    /* Clamp setting and sync target/pending if needed. */
    if (delay_handle->setting_delay_ms < 0) delay_handle->setting_delay_ms = 0;
    if (delay_handle->setting_delay_ms > delay_handle->max_delay_ms) delay_handle->setting_delay_ms = delay_handle->max_delay_ms;
    return delay_handle;
}

static void aml_delay_set_ms(AudioDelay *delay_handle, int delay_ms)
{
    if (!delay_handle) return;
    if (delay_ms < 0) delay_ms = 0;
    if (delay_ms > delay_handle->max_delay_ms) delay_ms = delay_handle->max_delay_ms;
    delay_handle->setting_delay_ms = delay_ms;

    if (delay_handle->is_processing) {
        ALOGI("%s delay is processing, update it later", __func__);
        return;
    }

    const int new_delay_frames = (int)((int64_t)delay_ms * (int64_t)delay_handle->sample_rate / 1000);
    delay_handle->pending_delay_frames = new_delay_frames;

    /* for IEC case, when delay changes, need reset the buf
     * for pcm case, use fade to change the delay
     */
    if (delay_handle->is_iec && delay_handle->pending_delay_frames != delay_handle->target_delay_frames) {
        delay_handle->target_delay_frames = delay_handle->pending_delay_frames;
        delay_handle->last_delay_frames = delay_handle->target_delay_frames;
        memset(delay_handle->buffer, 0, delay_handle->buf_size);
    } else if (!delay_handle->is_fading && delay_handle->pending_delay_frames != delay_handle->target_delay_frames) {
        delay_handle->last_delay_frames = delay_handle->target_delay_frames;
        delay_handle->target_delay_frames = delay_handle->pending_delay_frames;
        delay_handle->is_fading = 1;
        delay_handle->fade_pos = 0.0f;
    }
}

static void aml_delay_process_pcm(AudioDelay *delay_handle, void *data, int frames)
{
    if (!delay_handle || !delay_handle->buffer || !data || frames <= 0) return;

    const int chs = delay_handle->channels;
    const int size = delay_handle->buffer_size_frames;
    int wp = delay_handle->write_pos;
    int last_delay_frames = delay_handle->last_delay_frames;
    int target_delay_frames = delay_handle->target_delay_frames;
    delay_handle->is_processing = true;
    if (delay_handle->pcm_format == AML_DELAY_FORMAT_16BIT_INT) {
        int16_t *buf = (int16_t *)delay_handle->buffer;
        int16_t *io = (int16_t *)data;
        for (int i = 0; i < frames; i++) {
            const int idx_old = aml_delay_get_read_idx(wp, last_delay_frames, size);
            const int idx_new = aml_delay_get_read_idx(wp, target_delay_frames, size);
            for (int c = 0; c < chs; c++) {
                buf[wp * chs + c] = io[i * chs + c];
                const int16_t s_old = buf[idx_old * chs + c];
                const int16_t s_new = buf[idx_new * chs + c];
                if (delay_handle->is_fading) {
                    io[i * chs + c] = (int16_t)((float)s_old * (1.0f - delay_handle->fade_pos) +
                            (float)s_new * delay_handle->fade_pos);
                } else {
                    io[i * chs + c] = s_new;
                }
            }
            aml_delay_update_fade_state(delay_handle);
            wp = (wp + 1 == size) ? 0 : (wp + 1);
        }
    } else { /* 32bit */
        int32_t *buf = (int32_t *)delay_handle->buffer;
        int32_t *io = (int32_t *)data;
        for (int i = 0; i < frames; i++) {
            const int idx_old = aml_delay_get_read_idx(wp, last_delay_frames, size);
            const int idx_new = aml_delay_get_read_idx(wp, target_delay_frames, size);
            for (int c = 0; c < chs; c++) {
                buf[wp * chs + c] = io[i * chs + c];
                const int32_t s_old = buf[idx_old * chs + c];
                const int32_t s_new = buf[idx_new * chs + c];
                if (delay_handle->is_fading) {
                    io[i * chs + c] = (int32_t)((float)s_old * (1.0f - delay_handle->fade_pos) +
                            (float)s_new * delay_handle->fade_pos);
                } else {
                    io[i * chs + c] = s_new;
                }
            }
            aml_delay_update_fade_state(delay_handle);
            wp = (wp + 1 == size) ? 0 : (wp + 1);
        }
    }
    delay_handle->is_processing = false;

    delay_handle->write_pos = wp;
}

static void aml_delay_process_raw(AudioDelay *delay_handle, void *data, int frames)
{
    if (!delay_handle || !delay_handle->buffer || !data || frames <= 0) return;

    const int chs = delay_handle->channels;
    const int size = delay_handle->buffer_size_frames;
    int wp = delay_handle->write_pos;
    delay_handle->is_processing = true;

    if (delay_handle->pcm_format == AML_DELAY_FORMAT_16BIT_INT) {
        int16_t *buf = (int16_t *)delay_handle->buffer;
        int16_t *io = (int16_t *)data;
        for (int i = 0; i < frames; i++) {
            const int idx_new = aml_delay_get_read_idx(wp, delay_handle->target_delay_frames, size);
            for (int c = 0; c < chs; c++) {
                buf[wp * chs + c] = io[i * chs + c];
                const int16_t s_new = buf[idx_new * chs + c];
                io[i * chs + c] = s_new;
            }
            wp = (wp + 1 == size) ? 0 : (wp + 1);
        }
    }
    delay_handle->is_processing = false;

    delay_handle->write_pos = wp;
}


int aml_audio_delay_init()
{
    memset(g_delay_handle, 0, sizeof(g_delay_handle));
    memset(g_delay_setting_ms, 0, sizeof(g_delay_setting_ms));
    g_bAudioDelayInit = true;
    return 0;
}

int aml_audio_delay_deinit()
{
    if (!g_bAudioDelayInit) {
        ALOGW("[%s:%d] audio delay not initialized", __func__, __LINE__);
        return -1;
    }
    for (unsigned int i = 0; i < AML_DELAY_OUTPORT_BUTT; i++) {
        aml_delay_free_handle(g_delay_handle[i]);
        g_delay_handle[i] = NULL;
        g_delay_setting_ms[i] = 0;
    }
    g_bAudioDelayInit = false;
    return 0;
}

/*
* s32DelayTimeMs: In milliseconds
*/
int aml_audio_delay_set_time(aml_audio_delay_type_e enAudioDelayType, int s32DelayTimeMs)
{
    if (!g_bAudioDelayInit) {
        ALOGW("[%s:%d] audio delay not initialized", __func__, __LINE__);
        return -1;
    }

    if ((int)enAudioDelayType < AML_DELAY_OUTPORT_SPEAKER || enAudioDelayType >= AML_DELAY_OUTPORT_BUTT) {
        ALOGW("[%s:%d] delay type:%d invalid, min:%d, max:%d",
            __func__, __LINE__, enAudioDelayType, AML_DELAY_OUTPORT_SPEAKER, AML_DELAY_OUTPORT_BUTT-1);
        return -1;
    }

    if (s32DelayTimeMs < 0 || s32DelayTimeMs > g_delay_max_ms[enAudioDelayType]) {
        ALOGW("[%s:%d] unsupport delay time:%dms, min:%dms, max:%dms",
            __func__, __LINE__, s32DelayTimeMs, 0, g_delay_max_ms[enAudioDelayType]);
        return -1;
    }

    g_delay_setting_ms[enAudioDelayType] = s32DelayTimeMs;

    /*if it is, we should set all the delay*/
    if (AML_DELAY_OUTPORT_ALL == enAudioDelayType) {
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPEAKER] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_HEADPHONE] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF_RAW] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF_B_RAW] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF_PCM] = s32DelayTimeMs;
    }


    // spdif/spdif raw/spdif b raw use same delay value
    if (enAudioDelayType == AML_DELAY_OUTPORT_SPDIF ||
            enAudioDelayType == AML_DELAY_OUTPORT_SPDIF_RAW ||
            enAudioDelayType == AML_DELAY_OUTPORT_SPDIF_B_RAW ||
            enAudioDelayType == AML_DELAY_OUTPORT_SPDIF_PCM) {
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF_RAW] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF_B_RAW] = s32DelayTimeMs;
        g_delay_setting_ms[AML_DELAY_OUTPORT_SPDIF_PCM] = s32DelayTimeMs;
    }

    /* Apply to existing PCM delay_handle immediately (if created). */
    if (enAudioDelayType == AML_DELAY_OUTPORT_ALL) {
        for (int i = AML_DELAY_OUTPORT_SPEAKER; i < AML_DELAY_OUTPORT_BUTT; i++) {
            if (g_delay_handle[i]) {
                aml_delay_set_ms(g_delay_handle[i], s32DelayTimeMs);
                //if (s32DelayTimeMs == 0) aml_delay_clear_handle(g_delay_handle[i]);
            }
        }
    } else {
        if (g_delay_handle[enAudioDelayType]) {
            aml_delay_set_ms(g_delay_handle[enAudioDelayType], s32DelayTimeMs);
            //if (s32DelayTimeMs == 0) aml_delay_clear_handle(g_delay_handle[enAudioDelayType]);
        }
    }

    ALOGI("set audio output type:%d, delay time: %dms", enAudioDelayType, s32DelayTimeMs);
    return 0;
}

int aml_audio_delay_get_time_ms(aml_audio_delay_type_e enAudioDelayType)
{
    int delay_time_ms = 0;

    if (!g_bAudioDelayInit) {
        ALOGV("[%s:%d] audio delay not initialized", __func__, __LINE__);
        return delay_time_ms;
    }

    if ((int)enAudioDelayType < AML_DELAY_OUTPORT_SPEAKER || enAudioDelayType >= AML_DELAY_OUTPORT_BUTT) {
        ALOGV("[%s:%d] delay type:%d invalid, min:%d, max:%d",
            __func__, __LINE__, enAudioDelayType, AML_DELAY_OUTPORT_SPEAKER, AML_DELAY_OUTPORT_BUTT-1);
        return delay_time_ms;
    }
    delay_time_ms = g_delay_setting_ms[enAudioDelayType];
    return delay_time_ms;
}

int aml_audio_delay_clear(aml_audio_delay_type_e enAudioDelayType)
{
    if (!g_bAudioDelayInit) {
        ALOGW("[%s:%d] audio delay not initialized", __func__, __LINE__);
        return -1;
    }
    if ((int)enAudioDelayType < AML_DELAY_OUTPORT_SPEAKER || enAudioDelayType >= AML_DELAY_OUTPORT_BUTT) {
        ALOGW("[%s:%d] delay type:%d invalid, min:%d, max:%d",
            __func__, __LINE__, enAudioDelayType, AML_DELAY_OUTPORT_SPEAKER, AML_DELAY_OUTPORT_BUTT-1);
        return -1;
    }

    if (enAudioDelayType == AML_DELAY_OUTPORT_ALL) {
        for (int i = AML_DELAY_OUTPORT_SPEAKER; i < AML_DELAY_OUTPORT_BUTT; i++) {
            if (g_delay_handle[i]) aml_delay_clear_handle(g_delay_handle[i]);
        }
    } else {
        if (g_delay_handle[enAudioDelayType]) aml_delay_clear_handle(g_delay_handle[enAudioDelayType]);
    }
    return 0;
}

int aml_audio_delay_process(aml_audio_delay_type_e enAudioDelayType, void *pData, const int s32Size,
        audio_format_t enFormat, uint32_t sample_rate, uint32_t pcm_ch_num)
{
    bool is_iec = false;
    if (!g_bAudioDelayInit) {
        //ALOGW("[%s:%d] audio delay not initialized", __func__, __LINE__);
        return -1;
    }

    if ((int)enAudioDelayType < AML_DELAY_OUTPORT_SPEAKER || enAudioDelayType >= AML_DELAY_OUTPORT_BUTT) {
        ALOGW("[%s:%d] delay type:%d invalid, min:%d, max:%d",
            __func__, __LINE__, enAudioDelayType, AML_DELAY_OUTPORT_SPEAKER, AML_DELAY_OUTPORT_BUTT-1);
        return -1;
    }

    if (s32Size == 0) {
        ALOGV("%s:%d delay type:%d, 0byte size, do nothing", __func__, __LINE__, enAudioDelayType);
        return 0;
    }
    if (pcm_ch_num == 0 || pcm_ch_num > 32) {
        AM_LOGE("invalid channel_num %d", pcm_ch_num);
        return 0;
    }


    if (enFormat != AUDIO_FORMAT_PCM_16_BIT && enFormat != AUDIO_FORMAT_PCM_32_BIT) {
        is_iec = true;
    }
    /*raw format is IEC format, we can treat it as AUDIO_FORMAT_PCM_16_BIT*/
    const aml_delay_pcm_format_t fmt = (enFormat == AUDIO_FORMAT_PCM_32_BIT) ? AML_DELAY_FORMAT_32BIT_INT : AML_DELAY_FORMAT_16BIT_INT;
    AudioDelay *delay_handle = aml_delay_get_or_create_handle(enAudioDelayType, sample_rate, pcm_ch_num, fmt, is_iec);
    if (!delay_handle) return 0;

    /* Apply current setting (may come from set_time before handle created). */
    aml_delay_set_ms(delay_handle, g_delay_setting_ms[enAudioDelayType]);

    const int bytes_per_frame = (int)(pcm_ch_num * (uint32_t)aml_delay_bytes_per_sample(fmt));
    if (bytes_per_frame <= 0) return 0;
    const int frames = s32Size / bytes_per_frame;
    if (frames <= 0) return 0;

    if (enFormat == AUDIO_FORMAT_PCM_16_BIT || enFormat == AUDIO_FORMAT_PCM_32_BIT) {
        aml_delay_process_pcm(delay_handle, pData, frames);
    } else {
        aml_delay_process_raw(delay_handle, pData, frames);
    }
    return 0;
}

aml_audio_delay_type_e out_dev_convert_to_delay_type(aml_audio_out_dev_type_e type)
{
    aml_audio_delay_type_e ret = AML_DELAY_OUTPORT_SPEAKER;
    switch (type) {
    case AML_AUDIO_OUT_DEV_TYPE_SPEAKER:
        ret = AML_DELAY_OUTPORT_SPEAKER;
        break;
    case AML_AUDIO_OUT_DEV_TYPE_SPDIF:
        ret = AML_DELAY_OUTPORT_SPDIF_PCM;
        break;
    case AML_AUDIO_OUT_DEV_TYPE_HEADPHONE:
        ret = AML_DELAY_OUTPORT_HEADPHONE;
        break;
    default:
        AM_LOGW("unsupport type:%d, return SPK.", type);
        break;
    }
    return ret;
}
