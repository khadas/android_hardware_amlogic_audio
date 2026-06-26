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

#define LOG_TAG "audio_hw_ms12_expand_app"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <aml_dump_debug.h>
#include "audio_data_process.h"
#include "aml_malloc_debug.h"
#include "aml_fast_mixer.h"
#include "audio_hw_ms12_v2.h"
#include "audio_hw_ms12_expand.h"
#include "audio_hw_ms12_expand_app.h"
#include "audio_hw_utils.h"

#ifdef ALIGN
#undef ALIGN
#endif
#define ALIGN(size, align) ((size + align - 1) & (~(align - 1)))


typedef struct ms12_sys_expand_handle_s {
    void *fast_mixer; // an external worker
} ms12_sys_expand_handle_t;


static void *ms12_sys_expand_open(void *priv_data)
{
    ms12_sys_expand_handle_t *expand_handle;
    void *fast_mixer = priv_data;

    expand_handle = (ms12_sys_expand_handle_t *)aml_audio_calloc(1, sizeof(ms12_sys_expand_handle_t));
    if (expand_handle == NULL) {
        AM_LOGE("calloc %zu bytes fail !", sizeof(ms12_sys_expand_handle_t));
        return NULL;
    }
    expand_handle->fast_mixer = fast_mixer;
    AM_LOGI("handle %p, successful !", expand_handle);
    return expand_handle;
}

static void ms12_sys_expand_close(void *handle, void *priv_data __unused)
{
    ms12_sys_expand_handle_t *expand_handle = (ms12_sys_expand_handle_t *)handle;

    AM_LOGI("handle %p", expand_handle);
    if (expand_handle != NULL) {
        aml_audio_free(expand_handle);
        expand_handle = NULL;
    }
}

static int ms12_sys_expand_mix_prepare(void *handle, void *priv_data __unused, int process_frame)
{
    ms12_sys_expand_handle_t *expand_handle = (ms12_sys_expand_handle_t *)handle;
    void *fast_mixer = expand_handle->fast_mixer;

    aml_fast_mixer_inports_read(fast_mixer, process_frame);
    AM_LOGV("process_frame %d", process_frame);
    return 0;
}

static int ms12_sys_expand_mix_done(void *handle, void *priv_data __unused)
{
    ms12_sys_expand_handle_t *expand_handle = (ms12_sys_expand_handle_t *)handle;
    void *fast_mixer = expand_handle->fast_mixer;

    if (aml_fast_mixer_get_data_used(fast_mixer)) {
        aml_fast_mixer_inports_invalid(fast_mixer);
        aml_fast_mixer_set_data_used(fast_mixer, false);
        AM_LOGV("done");
    }
    return 0;
}

static int ms12_sys_expand_mix_process(void *handle, void *priv_data __unused, ms12_expand_mixer_info_t *mixer_info)
{
    ms12_sys_expand_handle_t *sys_expand_handle = (ms12_sys_expand_handle_t *)handle;
    ms12_buffer_t *tmp_mix_buffer = mixer_info->mix_buffer;
    bool dump_enable = get_debug_value(AML_DUMP_AUDIOHAL_FAST_MIXER);

    void *fast_mixer = sys_expand_handle->fast_mixer;
    void **ppdata = tmp_mix_buffer->data;
    int frames = mixer_info->mix_frame;
    audio_channel_mask_t channelMask = ms12_acmod_convert_to_channel_mask(mixer_info->acmod[0], mixer_info->acmod[1]);
    int ch_num = audio_channel_count_from_out_mask(channelMask);

    int sample_rate = 48000;   // currently fixed on 48KHz
    audio_format_t format = AUDIO_FORMAT_PCM_FLOAT;  // currently fixed on float data
    aml_fast_mixer_pcm_t pcm_type = AML_FAST_MIXER_PCM_STEREO;

    switch (mixer_info->type) {
        case MIXER_BUFFER_STEREO:
            pcm_type = AML_FAST_MIXER_PCM_STEREO;
            break;
        case MIXER_BUFFER_DAP:
            pcm_type = AML_FAST_MIXER_PCM_EFFECT;
            break;
        case MIXER_BUFFER_MCH:
            pcm_type = AML_FAST_MIXER_PCM_MULTI_CH;
            break;
        case MIXER_BUFFER_ENC:
            pcm_type = AML_FAST_MIXER_PCM_ENCODE;
            break;
        default:
            pcm_type = AML_FAST_MIXER_PCM_STEREO;
            break;
    }

    if (dump_enable && ch_num > 0 && mixer_info->type == MIXER_BUFFER_ENC) {
        const char *filepath = "/data/vendor/audiohal/sys_exp_enc_bf_mix.pcm";
        aml_dump_audio_bitstreams(filepath, ppdata[0], frames*4);
    }

    aml_fast_mixer_planar_mix(fast_mixer, ppdata, frames, ch_num, sample_rate, format, true, pcm_type);

    if (dump_enable && ch_num > 0 && mixer_info->type == MIXER_BUFFER_ENC) {
        const char *filepath = "/data/vendor/audiohal/sys_exp_enc_af_mix.pcm";
        aml_dump_audio_bitstreams(filepath, ppdata[0], frames*4);
    }

    return 0;
}

static ms12_expand_base_operations_t expand_sys_operations =
{
    ms12_sys_expand_open,
    ms12_sys_expand_close,
    ms12_sys_expand_mix_prepare,
    NULL,
    ms12_sys_expand_mix_process,
    NULL,
    NULL,
    ms12_sys_expand_mix_process,
    NULL,
    NULL,
    ms12_sys_expand_mix_process,
    NULL,
    NULL,
    ms12_sys_expand_mix_process,
    NULL,
    ms12_sys_expand_mix_done,
};

static bool g_expand_sys_mix_enable = false;


int ms12_expand_sys_mix_inport_add(void *fast_mixer, aml_fast_mixer_inport_param_st *param)
{
    if (!g_expand_sys_mix_enable) {
        ALOGE("%s : exapnd_sys_mix disable, return -1", __func__);
        return -1;
    }
    return aml_fast_mixer_inport_add(fast_mixer, param);
}

int ms12_expand_sys_mix_inport_remove(void *fast_mixer, int port_id)
{
    return aml_fast_mixer_inport_remove(fast_mixer, port_id);
}

int ms12_expand_sys_mix_inport_write(void *fast_mixer, int port_id, const void *buffer, int bytes)
{
    int writable_bytes = 0;
    int written_bytes = 0;

    writable_bytes = aml_fast_mixer_inport_write_space(fast_mixer, port_id);
    if (writable_bytes > bytes) {
        writable_bytes = bytes;
    }
    if (writable_bytes <= 0) {
        ALOGV("%s : without write space, return", __func__);
        return 0;
    }

    written_bytes = aml_fast_mixer_inport_write(fast_mixer, port_id, buffer, writable_bytes);
    ALOGV("%s, in bytes %d, written_bytes %d", __func__, bytes, written_bytes);
    return written_bytes;
}

int ms12_expand_sys_mix_inport_avail_frames(void *fast_mixer, int port_id)
{
    int avail_frames = aml_fast_mixer_inport_avail_frames(fast_mixer, port_id);
    if (avail_frames < 0) {
        avail_frames = 0;
    }
    return avail_frames;
}

int ms12_expand_sys_mix_inport_get_position(void *fast_mixer, int port_id, uint64_t *frames, struct timespec *timestamp)
{
    return aml_fast_mixer_inport_get_position(fast_mixer, port_id, frames, timestamp);
}

void ms12_expand_sys_mix_inport_send_msg(void *fast_mixer, int port_id, aml_fast_mixer_msg_t msg)
{
    aml_fast_mixer_inport_send_message(fast_mixer, port_id, msg);
}

void *ms12_open_expand_sys_handle(void *ms12_expand_handle, void *fast_mixer)
{
    if (ms12_expand_handle == NULL || fast_mixer == NULL) {
        AM_LOGE("invalid param, ms12_expand_handle %p, fast_mixer %p", ms12_expand_handle, fast_mixer);
        return NULL;
    }
    return ms12_expand_third_party_mixer_open(ms12_expand_handle, &expand_sys_operations, fast_mixer);
}

void ms12_close_expand_sys_handle(void *ms12_expand_handle, void *expand_sys_handle)
{
    if (ms12_expand_handle == NULL || expand_sys_handle == NULL) {
        AM_LOGE("invalid param, ms12_expand_handle %p, expand_sys_handle %p", ms12_expand_handle, expand_sys_handle);
        return ;
    }
    ms12_expand_third_party_mixer_close(ms12_expand_handle, expand_sys_handle);
}

void adev_create_ms12_expand_sys_mixer(struct aml_audio_device *adev)
{
    if (adev == NULL || adev->ms12_expand_sys_mixer != NULL) {
        return;
    }

    // currently, only ms12 v2.8 support
    if (eDolbyMS12Lib != adev->dolby_lib_type || eDolbyMS12_V282 != adev->dev_ms12_version) {
        ALOGI("%s : dolby_lib_type %d, dev_ms12_version %d, not support !", __func__,
            adev->dolby_lib_type, adev->dev_ms12_version);
        return;
    }

    adev->ms12_expand_sys_mixer = aml_fast_mixer_new("sys", true);
    if (adev->ms12_expand_sys_mixer == NULL) {
        AM_LOGE("fail !");
    } else {
        aml_fast_mixer_enable_limiter(adev->ms12_expand_sys_mixer, false);
        AM_LOGI("ok !");
    }
    adev->sys_audio_stream_mixer_port_id = -1;
}

void adev_destroy_ms12_expand_sys_mixer(struct aml_audio_device *adev)
{
    if (adev == NULL || adev->ms12_expand_sys_mixer == NULL) {
        return;
    }

    aml_fast_mixer_free(adev->ms12_expand_sys_mixer);
    adev->ms12_expand_sys_mixer = NULL;
    adev->sys_audio_stream_mixer_port_id = -1;
    AM_LOGI("ok");
}

void set_ms12_expand_sys_mixer_enable(bool enable)
{
    if (enable) {
        bool debug_val = property_get_bool(MS12_EXPAND_MIX_DISABLE_PROP, false);
        if (debug_val) {
            enable = false;
            ALOGW("%s : %s true, disabled !", __func__, MS12_EXPAND_MIX_DISABLE_PROP);
        }
    }

    g_expand_sys_mix_enable = enable;
    ALOGI("%s : expand_sys_mix %s", __func__, enable ? "enable" : "disable");
}

bool get_ms12_expand_sys_mixer_enable(void)
{
    return g_expand_sys_mix_enable;
}



/*********************  new expand handle  ***********************/

typedef struct ms12_post_expand_handle_s {
    void *fast_mixer; // an external worker
    int read_frames;
} ms12_post_expand_handle_t;


static void *ms12_post_expand_open(void *priv_data)
{
    ms12_post_expand_handle_t *expand_handle;
    void *fast_mixer = priv_data;

    expand_handle = (ms12_post_expand_handle_t *)aml_audio_calloc(1, sizeof(ms12_post_expand_handle_t));
    if (expand_handle == NULL) {
        AM_LOGE("calloc %zu bytes fail !", sizeof(ms12_post_expand_handle_t));
        return NULL;
    }
    expand_handle->fast_mixer = fast_mixer;
    AM_LOGI("handle %p, successful !", expand_handle);
    return expand_handle;
}

static void ms12_post_expand_close(void *handle, void *priv_data __unused)
{
    ms12_post_expand_handle_t *expand_handle = (ms12_post_expand_handle_t *)handle;

    AM_LOGI("handle %p", expand_handle);
    if (expand_handle != NULL) {
        aml_audio_free(expand_handle);
        expand_handle = NULL;
    }
}

static int ms12_post_expand_mix_prepare(void *handle, void *priv_data __unused, int process_frame)
{
    ms12_post_expand_handle_t *expand_handle = (ms12_post_expand_handle_t *)handle;
    void *fast_mixer = expand_handle->fast_mixer;

    expand_handle->read_frames = aml_fast_mixer_inports_read(fast_mixer, process_frame);
    AM_LOGV("process_frame %d", process_frame);
    return 0;
}

static ms12_expand_base_operations_t expand_post_operations =
{
    ms12_post_expand_open,
    ms12_post_expand_close,
    ms12_post_expand_mix_prepare,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
};

static bool g_expand_post_enable = false;


void *ms12_open_expand_post_handle(void *ms12_expand_handle, void *fast_mixer)
{
    void *handle = NULL;
    bool debug_val = false;
    if (ms12_expand_handle == NULL || fast_mixer == NULL) {
        AM_LOGE("invalid param, ms12_expand_handle %p, fast_mixer %p", ms12_expand_handle, fast_mixer);
        return NULL;
    }

    debug_val = property_get_bool(MS12_EXPAND_MIX_DISABLE_PROP, false);
    if (debug_val) {
        ALOGW("%s : %s true, disabled !", __func__, MS12_EXPAND_MIX_DISABLE_PROP);
        return NULL;
    }

    handle = ms12_expand_third_party_mixer_open(ms12_expand_handle, &expand_post_operations, fast_mixer);
    if (handle != NULL) {
        g_expand_post_enable = true;
    } else {
        g_expand_post_enable = false;
    }
    return handle;
}

void ms12_close_expand_post_handle(void *ms12_expand_handle, void *expand_post_handle)
{
    if (ms12_expand_handle == NULL || expand_post_handle == NULL) {
        AM_LOGE("invalid param, ms12_expand_handle %p, expand_post_handle %p", ms12_expand_handle, expand_post_handle);
        return ;
    }
    g_expand_post_enable = false;
    ms12_expand_third_party_mixer_close(ms12_expand_handle, expand_post_handle);
}

bool get_ms12_expand_post_enable(void)
{
    return g_expand_post_enable;
}

int get_ms12_expand_post_read_frames(void *handle)
{
    ms12_post_expand_handle_t *expand_handle = (ms12_post_expand_handle_t *)handle;
    if (expand_handle == NULL) {
        return 0;
    }
    return expand_handle->read_frames;
}

void set_ms12_expand_post_read_frames(void *handle, int value)
{
    ms12_post_expand_handle_t *expand_handle = (ms12_post_expand_handle_t *)handle;
    if (expand_handle == NULL) {
        return;
    }
    expand_handle->read_frames = value;
}



/*********************  new expand handle  ***********************/

typedef struct dts_input_handle_s {
    void *fast_mixer;
    int port_id;
    uint32_t channelCnt;
    audio_channel_mask_t channelMask;
    pthread_mutex_t lock;
    bool is_pending;
    bool is_closing;
} dts_input_handle_t;


typedef struct ms12_dts_expand_handle_s {
    dts_input_handle_t input[AML_FAST_MIXER_PCM_MAX];
} ms12_dts_expand_handle_t;


static void *ms12_dts_expand_open(void *priv_data __unused)
{
    int index = 0;
    ms12_dts_expand_handle_t *expand_handle = NULL;
    dts_input_handle_t *p_input = NULL;

    expand_handle = (ms12_dts_expand_handle_t *)aml_audio_calloc(1, sizeof(ms12_dts_expand_handle_t));
    if (expand_handle == NULL) {
        AM_LOGE("calloc %zu bytes fail !", sizeof(ms12_dts_expand_handle_t));
        return NULL;
    }

    for (index = 0; index < AML_FAST_MIXER_PCM_MAX; index++) {
        p_input = &expand_handle->input[index];
        pthread_mutex_init(&p_input->lock, NULL);
        p_input->is_pending = false;
        p_input->is_closing = false;
        p_input->port_id = -1;
    }
    AM_LOGI("handle %p, successful !", expand_handle);
    return expand_handle;
}

static void _close_dts_input_source(dts_input_handle_t *p_input)
{
    int retry_count = 100;
    void *fast_mixer = NULL;

    pthread_mutex_lock(&p_input->lock);
    if (p_input->fast_mixer == NULL) {
        pthread_mutex_unlock(&p_input->lock);
        return;
    }
    p_input->is_closing = true;

    while (retry_count > 0) {
        if (p_input->is_pending) {
            pthread_mutex_unlock(&p_input->lock);
            aml_audio_sleep(4000);
            pthread_mutex_lock(&p_input->lock);
        } else {
            break;
        }
        retry_count--;
        AM_LOGI("input is pending ...");
    }
    if (retry_count <= 0 && p_input->is_pending) {
        AM_LOGE("wait input idle fail, close fail !");
    } else {
        fast_mixer = p_input->fast_mixer;
        p_input->fast_mixer = NULL;
    }
    pthread_mutex_unlock(&p_input->lock);

    if (fast_mixer != NULL) {
        aml_fast_mixer_free(fast_mixer);
        p_input->fast_mixer = NULL;
        p_input->is_pending = false;
        p_input->is_closing = false;
        p_input->port_id = -1;
    }
    p_input->channelCnt = 0;
    p_input->channelMask = 0;
}

static void ms12_dts_expand_close(void *handle, void *priv_data __unused)
{
    int index = 0;
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    AM_LOGI("handle %p", expand_handle);

    if (expand_handle != NULL) {
        for (index = 0; index < AML_FAST_MIXER_PCM_MAX; index++) {
            p_input = &expand_handle->input[index];
            if (p_input == NULL) {
                continue;
            }
            _close_dts_input_source(p_input);
            pthread_mutex_destroy(&p_input->lock);
        }
        aml_audio_free(expand_handle);
        expand_handle = NULL;
    }
}

static int ms12_dts_expand_mix_prepare(void *handle, void *priv_data __unused, int process_frame)
{
    int index = 0;
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    for (index = 0; index < AML_FAST_MIXER_PCM_MAX; index++) {
        p_input = &expand_handle->input[index];
        pthread_mutex_lock(&p_input->lock);
        if (p_input->fast_mixer == NULL || p_input->is_closing) {
            pthread_mutex_unlock(&p_input->lock);
            continue;
        }
        p_input->is_pending = true;
        pthread_mutex_unlock(&p_input->lock);

        aml_fast_mixer_inports_read(p_input->fast_mixer, process_frame);

        pthread_mutex_lock(&p_input->lock);
        p_input->is_pending = false;
        pthread_mutex_unlock(&p_input->lock);
    }

    AM_LOGV("process_frame %d", process_frame);
    return 0;
}

static int ms12_dts_expand_mix_done(void *handle, void *priv_data __unused)
{
    int index = 0;
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;
    for (index = 0; index < AML_FAST_MIXER_PCM_MAX; index++) {
        p_input = &expand_handle->input[index];
        pthread_mutex_lock(&p_input->lock);
        if (p_input->fast_mixer == NULL || p_input->is_closing) {
            pthread_mutex_unlock(&p_input->lock);
            continue;
        }
        p_input->is_pending = true;
        pthread_mutex_unlock(&p_input->lock);

        if (aml_fast_mixer_get_data_used(p_input->fast_mixer)) {
            aml_fast_mixer_inports_invalid(p_input->fast_mixer);
            aml_fast_mixer_set_data_used(p_input->fast_mixer, false);
            AM_LOGV("done");
        }

        pthread_mutex_lock(&p_input->lock);
        p_input->is_pending = false;
        pthread_mutex_unlock(&p_input->lock);
    }
    return 0;
}

static int ms12_dts_expand_effect_start(void *handle, void *priv_data __unused, ms12_expand_mixer_info_t *mixer_info)
{
    int acmod = 0;
    int lfe = 0;
    int ch_num = 0;
    audio_channel_mask_t channelMask = AUDIO_CHANNEL_OUT_5POINT1;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;
    dts_input_handle_t *p_input = NULL;
    const aml_fast_mixer_pcm_t pcm_type = AML_FAST_MIXER_PCM_EFFECT;
    bool debug_enable = get_debug_value(AML_DEBUG_AUDIOHAL_FAST_MIXER);

    if (mixer_info->type != MIXER_BUFFER_DAP) {
        return 0;
    }
    p_input = &expand_handle->input[pcm_type];
    channelMask = ms12_acmod_convert_to_channel_mask(mixer_info->acmod[0], mixer_info->acmod[1]);
    ch_num = audio_channel_count_from_out_mask(channelMask);
    AM_LOGV("%s channelCnt = %d, ch_num = %d, p_input->channelMask = %d",__func__, p_input->channelCnt, ch_num, p_input->channelMask);
    if (p_input->channelCnt > 0 && p_input->channelCnt > ch_num) {
        acmod = dolby_ms12_get_channel_config(p_input->channelMask);
        lfe = dolby_ms12_get_lfe_config(p_input->channelMask);
        if (acmod < 0 || lfe < 0) {
            ALOGE("%s invalid channel_mask 0x%x, acmod %d, lfe %d", __func__, p_input->channelMask, acmod, lfe);
        } else {
            mixer_info->acmod[0] = acmod;
            mixer_info->acmod[1] = lfe;
            if (debug_enable) {
                ALOGD("%s : ch_num %d -> %d, channelMask 0x%x -> 0x%x", __func__, \
                    ch_num, p_input->channelCnt, channelMask, p_input->channelMask);
            }
        }
    }
    return 0;
}


static int ms12_dts_expand_mch_start(void *handle, void *priv_data __unused, ms12_expand_mixer_info_t *mixer_info)
{
    int acmod = 0;
    int lfe = 0;
    int ch_num = 0;
    audio_channel_mask_t channelMask = AUDIO_CHANNEL_OUT_5POINT1;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;
    dts_input_handle_t *p_input = NULL;
    const aml_fast_mixer_pcm_t pcm_type = AML_FAST_MIXER_PCM_MULTI_CH;
    bool debug_enable = get_debug_value(AML_DEBUG_AUDIOHAL_FAST_MIXER);

    if (mixer_info->type != MIXER_BUFFER_MCH) {
        return 0;
    }
    p_input = &expand_handle->input[pcm_type];
    channelMask = ms12_acmod_convert_to_channel_mask(mixer_info->acmod[0], mixer_info->acmod[1]);
    ch_num = audio_channel_count_from_out_mask(channelMask);
    AM_LOGV("%s channelCnt = %d, ch_num = %d, p_input->channelMask = %d",__func__, p_input->channelCnt, ch_num, p_input->channelMask);
    if (p_input->channelCnt > 0 && p_input->channelCnt > ch_num) {
        acmod = dolby_ms12_get_channel_config(p_input->channelMask);
        lfe = dolby_ms12_get_lfe_config(p_input->channelMask);
        if (acmod < 0 || lfe < 0) {
            ALOGE("%s invalid channel_mask 0x%x, acmod %d, lfe %d", __func__, p_input->channelMask, acmod, lfe);
        } else {
            mixer_info->acmod[0] = acmod;
            mixer_info->acmod[1] = lfe;
            if (debug_enable) {
                ALOGD("%s : ch_num %d -> %d, channelMask 0x%x -> 0x%x", __func__, \
                    ch_num, p_input->channelCnt, channelMask, p_input->channelMask);
            }
        }
    }
    return 0;
}

static int ms12_dts_expand_mix_process(void *handle, void *priv_data __unused, ms12_expand_mixer_info_t *mixer_info)
{
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;
    ms12_buffer_t *tmp_mix_buffer = mixer_info->mix_buffer;
    dts_input_handle_t *p_input = NULL;
    bool dump_enable = get_debug_value(AML_DUMP_AUDIOHAL_FAST_MIXER);

    void *fast_mixer = NULL;
    void **ppdata = tmp_mix_buffer->data;
    int frames = mixer_info->mix_frame;
    audio_channel_mask_t channelMask = ms12_acmod_convert_to_channel_mask(mixer_info->acmod[0], mixer_info->acmod[1]);
    int ch_num = audio_channel_count_from_out_mask(channelMask);

    int sample_rate = 48000;   // currently fixed on 48KHz
    audio_format_t format = AUDIO_FORMAT_PCM_FLOAT;  // currently fixed on float data
    aml_fast_mixer_pcm_t pcm_type = AML_FAST_MIXER_PCM_STEREO;

    switch (mixer_info->type) {
        case MIXER_BUFFER_STEREO:
            pcm_type = AML_FAST_MIXER_PCM_STEREO;
            break;
        case MIXER_BUFFER_DAP:
            pcm_type = AML_FAST_MIXER_PCM_EFFECT;
            break;
        case MIXER_BUFFER_MCH:
            pcm_type = AML_FAST_MIXER_PCM_MULTI_CH;
            break;
        case MIXER_BUFFER_ENC:
            pcm_type = AML_FAST_MIXER_PCM_ENCODE;
            break;
        default:
            pcm_type = AML_FAST_MIXER_PCM_STEREO;
            break;
    }

    p_input = &expand_handle->input[pcm_type];
    pthread_mutex_lock(&p_input->lock);
    if (p_input->fast_mixer == NULL || p_input->is_closing) {
        pthread_mutex_unlock(&p_input->lock);
        return 0;
    }
    p_input->is_pending = true;
    fast_mixer = p_input->fast_mixer;
    pthread_mutex_unlock(&p_input->lock);

    aml_fast_mixer_planar_mix(fast_mixer, ppdata, frames, ch_num, sample_rate, format, true, pcm_type);

    pthread_mutex_lock(&p_input->lock);
    p_input->is_pending = false;
    pthread_mutex_unlock(&p_input->lock);
    return 0;
}

static ms12_expand_base_operations_t expand_dts_operations =
{
    ms12_dts_expand_open,
    ms12_dts_expand_close,
    ms12_dts_expand_mix_prepare,
    NULL,
    ms12_dts_expand_mix_process,
    NULL,
    ms12_dts_expand_effect_start,
    ms12_dts_expand_mix_process,
    NULL,
    ms12_dts_expand_mch_start,
    ms12_dts_expand_mix_process,
    NULL,
    NULL,
    ms12_dts_expand_mix_process,
    NULL,
    ms12_dts_expand_mix_done,
};

void *ms12_open_expand_dts_handle(void *ms12_expand_handle)
{
    void *handle = NULL;
    if (ms12_expand_handle == NULL) {
        AM_LOGE("invalid param, ms12_expand_handle %p", ms12_expand_handle);
        return NULL;
    }
    handle = ms12_expand_third_party_mixer_open(ms12_expand_handle, &expand_dts_operations, NULL);
    return handle;
}

void ms12_close_expand_dts_handle(void *ms12_expand_handle, void *expand_dts_handle)
{
    if (ms12_expand_handle == NULL || expand_dts_handle == NULL) {
        AM_LOGE("invalid param, ms12_expand_handle %p, expand_dts_handle %p", ms12_expand_handle, expand_dts_handle);
        return ;
    }
    ms12_expand_third_party_mixer_close(ms12_expand_handle, expand_dts_handle);
}

int ms12_expand_dts_mix_inport_add(void *handle, aml_fast_mixer_pcm_t pcm_type, aml_fast_mixer_inport_param_st *param)
{
    int port_id = -1;
    void *fast_mixer = NULL;
    const char *mixer_name = "dts_2ch";
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    if (expand_handle == NULL || param == NULL) {
        AM_LOGE("invalid param, expand_handle %p, param %p", expand_handle, param);
        return -1;
    }
    if (pcm_type < 0 || pcm_type >= AML_FAST_MIXER_PCM_MAX) {
        AM_LOGE("invalid pcm_type %d", pcm_type);
        return -1;
    }
    p_input = &expand_handle->input[pcm_type];

    switch (pcm_type) {
        case AML_FAST_MIXER_PCM_STEREO:
            mixer_name = "dts_2ch";
            break;
        case AML_FAST_MIXER_PCM_EFFECT:
            mixer_name = "dts_eft";
            break;
        case AML_FAST_MIXER_PCM_MULTI_CH:
            mixer_name = "dts_mch";
            break;
        default:
            mixer_name = "dts_2ch";
            break;
    }

    pthread_mutex_lock(&p_input->lock);
    if (p_input->fast_mixer == NULL) {
        fast_mixer = aml_fast_mixer_new(mixer_name, true);
        p_input->fast_mixer = fast_mixer;
        aml_fast_mixer_enable_limiter(fast_mixer, false);
        port_id = aml_fast_mixer_inport_add(fast_mixer, param);
        if (port_id < 0) {
            AM_LOGE("inport add failed!");
            aml_fast_mixer_free(p_input->fast_mixer);
            p_input->fast_mixer = NULL;
            pthread_mutex_unlock(&p_input->lock);
            return port_id;
        }
        p_input->is_pending = false;
        p_input->is_closing = false;
        p_input->port_id = port_id;
    } else {
        fast_mixer = p_input->fast_mixer;
        aml_fast_mixer_inport_remove(fast_mixer, p_input->port_id);
        port_id = aml_fast_mixer_inport_add(fast_mixer, param);
        p_input->port_id = port_id;
        AM_LOGI("input port already exist !");
    }
    p_input->channelMask = param->config.channelMask;
    p_input->channelCnt = param->config.channelCnt;
    pthread_mutex_unlock(&p_input->lock);

    return port_id;
}

int ms12_expand_dts_mix_inport_remove(void *handle, aml_fast_mixer_pcm_t pcm_type)
{
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    if (expand_handle == NULL) {
        AM_LOGE("invalid expand_handle %p", expand_handle);
        return -1;
    }
    if (pcm_type < 0 || pcm_type >= AML_FAST_MIXER_PCM_MAX) {
        AM_LOGE("invalid pcm_type %d", pcm_type);
        return -1;
    }

    p_input = &expand_handle->input[pcm_type];
    _close_dts_input_source(p_input);
    return 0;
}

bool ms12_expand_dts_mix_inport_compatible(void *handle, aml_fast_mixer_pcm_t pcm_type, int ch_num)
{
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    if (expand_handle == NULL || ch_num < 0) {
        AM_LOGE("invalid param, expand_handle %p, ch_num %d", expand_handle, ch_num);
        return -1;
    }
    if (pcm_type < 0 || pcm_type >= AML_FAST_MIXER_PCM_MAX) {
        AM_LOGE("invalid pcm_type %d", pcm_type);
        return -1;
    }
    p_input = &expand_handle->input[pcm_type];

    if (p_input->channelCnt != ch_num)
        return false;
    return true;
}
int ms12_expand_dts_mix_inport_write(void *handle, aml_fast_mixer_pcm_t pcm_type, const void *buffer, int bytes)
{
    int writable_bytes = 0;
    int written_bytes = 0;
    void *fast_mixer = NULL;
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    if (expand_handle == NULL) {
        AM_LOGE("invalid expand_handle %p", expand_handle);
        return -1;
    }
    if (pcm_type < 0 || pcm_type >= AML_FAST_MIXER_PCM_MAX) {
        AM_LOGE("invalid pcm_type %d", pcm_type);
        return -1;
    }
    p_input = &expand_handle->input[pcm_type];
    fast_mixer = p_input->fast_mixer;

    writable_bytes = aml_fast_mixer_inport_write_space(fast_mixer, 0);
    if (writable_bytes > bytes) {
        writable_bytes = bytes;
    }
    if (writable_bytes <= 0) {
        ALOGV("%s : without write space, return", __func__);
        return 0;
    }

    written_bytes = aml_fast_mixer_inport_write(fast_mixer, p_input->port_id, buffer, writable_bytes);
    ALOGV("%s, in bytes %d, written_bytes %d", __func__, bytes, written_bytes);
    return written_bytes;
}

int ms12_expand_dts_mix_inport_avail_frames(void *handle, aml_fast_mixer_pcm_t pcm_type)
{
    int avail_frames = 0;
    void *fast_mixer = NULL;
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    if (expand_handle == NULL) {
        AM_LOGE("invalid expand_handle %p", expand_handle);
        return -1;
    }
    if (pcm_type < 0 || pcm_type >= AML_FAST_MIXER_PCM_MAX) {
        AM_LOGE("invalid pcm_type %d", pcm_type);
        return -1;
    }
    p_input = &expand_handle->input[pcm_type];
    fast_mixer = p_input->fast_mixer;

    avail_frames = aml_fast_mixer_inport_avail_frames(fast_mixer, p_input->port_id);
    if (avail_frames < 0) {
        avail_frames = 0;
    }
    return avail_frames;
}

int ms12_expand_dts_mix_inport_get_position(void *handle, aml_fast_mixer_pcm_t pcm_type, uint64_t *frames, struct timespec *timestamp)
{
    int ret = 0;
    void *fast_mixer = NULL;
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    if (expand_handle == NULL) {
        AM_LOGE("invalid expand_handle %p", expand_handle);
        return -1;
    }
    if (pcm_type < 0 || pcm_type >= AML_FAST_MIXER_PCM_MAX) {
        AM_LOGE("invalid pcm_type %d", pcm_type);
        return -1;
    }
    p_input = &expand_handle->input[pcm_type];
    fast_mixer = p_input->fast_mixer;

    ret = aml_fast_mixer_inport_get_position(fast_mixer, p_input->port_id, frames, timestamp);
    return ret;
}

void ms12_expand_dts_mix_inport_send_msg(void *handle, aml_fast_mixer_msg_t msg)
{
    int index = 0;
    void *fast_mixer = NULL;
    dts_input_handle_t *p_input = NULL;
    ms12_dts_expand_handle_t *expand_handle = (ms12_dts_expand_handle_t *)handle;

    if (expand_handle == NULL) {
        AM_LOGE("invalid expand_handle %p", expand_handle);
        return;
    }

    for (index = 0; index < AML_FAST_MIXER_PCM_MAX; index++) {
        p_input = &expand_handle->input[index];
        fast_mixer = p_input->fast_mixer;

        aml_fast_mixer_inport_send_message(fast_mixer, p_input->port_id, msg);
    }
}
