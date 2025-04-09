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
#define LOG_TAG "audio_hw_utils_fast_mixer"
//#define LOG_NDEBUG 0

#include <stdint.h>
#include <dirent.h>
#include <sys/types.h>
#include <errno.h>
#include <inttypes.h>
#include <sys/time.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <stdbool.h>
#include <cutils/log.h>
#include <string.h>
#include <hardware/audio_alsaops.h>
#include <sound/asound.h>
#include <linux/ioctl.h>
#include "aml_malloc_debug.h"
#include "aml_dump_debug.h"
#include "aml_ringbuffer.h"
#include "audio_data_process.h"
#include "aml_android_utils.h"
#include "aml_fast_mixer.h"


/*****************************************************************
 * Private struct or define, do not move to header file.
*******************************************************************/

#define AML_FAST_MIXER_INPORT_NUM    8

typedef struct aml_fast_mixer_buffer {
    struct ring_buffer rbuffer;
    struct pcm *mixer_handle;
    struct pcm_config mixer_pcm_config;
    struct aml_mixer_handle alsa_mixer;
    audio_resample_config_t resample_config;
    aml_audio_resample_t *resample_handle;
    aml_pcm_downmix_st *downmixer;
} aml_fast_mixer_buffer_st;

typedef struct aml_fast_mixer_inport {
    aml_fast_mixer_inport_param_st param;
    aml_fast_mixer_buffer_st buffer;
    aml_fast_mixer_inport_state_t state;
    int port_id;
    uint64_t drop_frames;
    uint64_t last_frames_position;
    struct timespec lasttimestamp;
    pthread_mutex_t apts_lock;
    int64_t write_time_us;
    bool use_hw_mixer;
    bool first_read;
} aml_fast_mixer_inport_st;

typedef struct aml_fast_mixer {
    pthread_mutex_t lock;
    aml_fast_mixer_inport_st *inports[AML_FAST_MIXER_INPORT_NUM];
    aml_pcm_mixing_st sw_mixer;
    uint8_t *temp_buf;
    size_t temp_buf_size;
    bool initialized;
    bool drop_enable;
} aml_fast_mixer_st;



/* alloc new fast mixer */
void* aml_fast_mixer_new()
{
    aml_fast_mixer_st *mixer = NULL;

    mixer = (aml_fast_mixer_st *)aml_audio_calloc(1, sizeof(aml_fast_mixer_st));
    if (mixer == NULL) {
        AM_LOGE("calloc aml_fast_mixer_st failed !");
        return NULL;
    }
    pthread_mutex_init(&mixer->lock, NULL);
    mixer->initialized = true;
    mixer->drop_enable = false;
    AM_LOGI("success");
    return mixer;
}

/* release fast mixer */
void aml_fast_mixer_free(void *fast_mixer)
{
    int port_id = 0;
    aml_fast_mixer_st *mixer = fast_mixer;
    AM_LOGI("enter");
    if (mixer == NULL) {
        AM_LOGE("fast_mixer is NULL");
        return;
    }

    pthread_mutex_lock(&mixer->lock);
    mixer->initialized = false;
    for (port_id = 0; port_id < AML_FAST_MIXER_INPORT_NUM; port_id++) {
        if (mixer->inports[port_id] != NULL) {
            aml_fast_mixer_inport_remove(mixer, port_id);
        }
    }

    deinit_aml_pcm_mixer(&mixer->sw_mixer);
    if (mixer->temp_buf) {
        aml_audio_free(mixer->temp_buf);
        mixer->temp_buf = NULL;
        mixer->temp_buf_size = 0;
    }
    pthread_mutex_unlock(&mixer->lock);

    pthread_mutex_destroy(&mixer->lock);
    aml_audio_free(fast_mixer);
    AM_LOGI("success");
}

static bool aml_fast_mixer_init_buffer(aml_fast_mixer_inport_st *input_port, aml_fast_mixer_inport_param_st *param)
{
    int ret = 0;
    int rbuffer_size = 0;
    bool use_sw_mixer = true;
    aml_fast_mixer_buffer_st *mix_buffer = NULL;

    if (input_port == NULL || param == NULL) {
        return false;
    }
    mix_buffer = &input_port->buffer;

    if (param->mixer_type == AML_FAST_MIX_TYPE_HW || param->mixer_type == AML_FAST_MIX_TYPE_HW_NOIRQ) {
        // to do

        input_port->use_hw_mixer = true;
        use_sw_mixer = false;
    }

    // currently hw mixer does not support
    use_sw_mixer = true;

    if (use_sw_mixer) {
        rbuffer_size = param->buffer_frame_count * param->config.frame_size;
        ret = ring_buffer_init(&mix_buffer->rbuffer, rbuffer_size);
        if (ret != 0) {
            AM_LOGE("ring_buffer_init failed");
            return false;
        }
        input_port->use_hw_mixer = false;
    }

    return true;
}

static void aml_fast_mixer_deinit_buffer(aml_fast_mixer_inport_st *input_port)
{
    aml_fast_mixer_buffer_st *mix_buffer = NULL;
    if (input_port == NULL) {
        return;
    }
    mix_buffer = &input_port->buffer;

    if (input_port->use_hw_mixer) {
        // to do

    } else {
        ring_buffer_release(&mix_buffer->rbuffer);
    }

    memset(&mix_buffer->resample_config, 0, sizeof(mix_buffer->resample_config));
    if (mix_buffer->resample_handle) {
        aml_audio_resample_close(mix_buffer->resample_handle);
        mix_buffer->resample_handle = NULL;
    }
    if (mix_buffer->downmixer) {
        deinit_aml_pcm_downmix(mix_buffer->downmixer);
        aml_audio_free(mix_buffer->downmixer);
        mix_buffer->downmixer = NULL;
    }
}

static void aml_fast_mixer_logParameters(const aml_fast_mixer_inport_param_st *param)
{
    if (param == NULL) {
        return;
    }

    // This is very helpful for debugging in the future. Please leave it in.
    ALOGI("config : sampleRate = %6d, channelCnt = %d, channelMask = %#x, format = 0x%x, frame_size = %d",
          param->config.sampleRate, param->config.channelCnt, param->config.channelMask,
          param->config.format, param->config.frame_size);
    // to do
    ALOGI("hw_mixer_config :");

    ALOGI("mixer_type = %d, estimate_buffer_level = %d, start_threshold_frame = %d, buffer_frame_count = %d",
          param->mixer_type, param->estimate_buffer_level, param->start_threshold_frame,
          param->buffer_frame_count);
    ALOGI("read_callback = %p, callback_data = %p", param->read_callback, param->callback_data);
}

int aml_fast_mixer_inport_add(void *fast_mixer, aml_fast_mixer_inport_param_st *param)
{
    int ret = 0;
    int port_id = 0;
    aml_fast_mixer_st *mixer = fast_mixer;
    aml_fast_mixer_inport_st *new_port = NULL;
    const struct audioCfg *input_cfg = NULL;

    if (mixer == NULL || !mixer->initialized || param == NULL) {
        AM_LOGE("mixer %p or not initialized, param %p", mixer, param);
        return -1;
    }
    if (!param->read_callback && param->buffer_frame_count <= 0) {
        AM_LOGE("invalid param : read_callback is NULL, bufferFrameCount %d", param->buffer_frame_count);
        return -1;
    }

    ALOGI("%s ----------------------------------->", __func__);
    aml_fast_mixer_logParameters(param);
    ALOGI("%s <-----------------------------------", __func__);

    input_cfg = &param->config;
    if (input_cfg->sampleRate == 0|| input_cfg->channelCnt == 0
        || !audio_channel_mask_is_valid(input_cfg->channelMask)
        || !audio_is_linear_pcm(input_cfg->format)
        || input_cfg->frame_size == 0) {
        AM_LOGE("invalid config : sampleRate %d, channelCnt %d, channelMask 0x%x, format %d, frame_size %d",
            input_cfg->sampleRate, input_cfg->channelCnt, input_cfg->channelMask, input_cfg->format, input_cfg->frame_size);
        return -1;
    }

    pthread_mutex_lock(&mixer->lock);
    for (port_id = 0; port_id < AML_FAST_MIXER_INPORT_NUM; port_id++) {
        if (mixer->inports[port_id] == NULL) {
            break;
        }
    }
    if (port_id >= AML_FAST_MIXER_INPORT_NUM) {
        AM_LOGE("can not find avail input port");
        pthread_mutex_unlock(&mixer->lock);
        return -1;
    }

    new_port = (aml_fast_mixer_inport_st *)aml_audio_calloc(1, sizeof(aml_fast_mixer_inport_st));
    if (new_port == NULL) {
        AM_LOGE("calloc %zu bytes fail", sizeof(aml_fast_mixer_inport_st));
        pthread_mutex_unlock(&mixer->lock);
        return -1;
    }
    mixer->inports[port_id] = new_port;
    new_port->state = AML_FAST_MIXER_INPORT_IDLE;
    new_port->port_id = port_id;
    memcpy(&new_port->param, param, sizeof(*param));
    pthread_mutex_init(&new_port->apts_lock, NULL);
    pthread_mutex_unlock(&mixer->lock);

    if (!aml_fast_mixer_init_buffer(new_port, param)) {
        pthread_mutex_lock(&mixer->lock);
        aml_audio_free(new_port);
        mixer->inports[port_id] = NULL;
        pthread_mutex_unlock(&mixer->lock);
        return -1;
    }
    new_port->first_read = true;
    new_port->state = AML_FAST_MIXER_INPORT_ACTIVE;
    AM_LOGI("port_id %d success !", port_id);
    return port_id;
}


int aml_fast_mixer_inport_remove(void *fast_mixer, int port_id)
{
    aml_fast_mixer_inport_st *input_port = NULL;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (mixer == NULL || !mixer->initialized) {
        AM_LOGE("mixer is NULL or not initialized");
        return -1;
    }
    if (port_id < 0 || port_id >= AML_FAST_MIXER_INPORT_NUM) {
        AM_LOGE("invalid inport_id %d", port_id);
        return -1;
    }

    pthread_mutex_lock(&mixer->lock);
    input_port = mixer->inports[port_id];
    if (input_port == NULL) {
        pthread_mutex_unlock(&mixer->lock);
        return -1;
    }
    mixer->inports[port_id] = NULL;
    pthread_mutex_unlock(&mixer->lock);

    aml_fast_mixer_deinit_buffer(input_port);
    aml_audio_free(input_port);
    AM_LOGI("port_id %d ok !", port_id);
    return 0;
}

void aml_fast_mixer_inport_set_state(void *fast_mixer, int port_id, aml_fast_mixer_inport_state_t state)
{
    aml_fast_mixer_inport_state_t last_state;
    aml_fast_mixer_inport_st *input_port = NULL;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (mixer == NULL || !mixer->initialized) {
        AM_LOGE("mixer is NULL or not initialized");
        return;
    }
    if (port_id < 0 || port_id >= AML_FAST_MIXER_INPORT_NUM) {
        AM_LOGE("invalid port_id %d", port_id);
        return;
    }
    if (state < AML_FAST_MIXER_INPORT_IDLE || state >= AML_FAST_MIXER_INPORT_STATE_MAX) {
        AM_LOGE("port_id %d, invalid state %d", port_id, state);
        return;
    }

    input_port = mixer->inports[port_id];
    if (input_port == NULL) {
        AM_LOGE("port_id %d, input port is NULL", port_id);
        return;
    }

    last_state = input_port->state;
    input_port->state = state;
    if ((state == AML_FAST_MIXER_INPORT_ACTIVE)
         && (last_state == AML_FAST_MIXER_INPORT_IDLE || last_state == AML_FAST_MIXER_INPORT_STOP)) {
        input_port->first_read = true;
    }
    AM_LOGI("port_id %d, state %d", port_id, state);
}


int aml_fast_mixer_inport_get_position(void *fast_mixer, int port_id, uint64_t *frames, struct timespec *timestamp)
{
    aml_fast_mixer_inport_st *input_port = NULL;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (mixer == NULL || !mixer->initialized) {
        AM_LOGE("mixer is NULL or not initialized");
        return -1;
    }
    if (port_id < 0 || port_id >= AML_FAST_MIXER_INPORT_NUM || frames == NULL || timestamp == NULL) {
        AM_LOGE("invalid parameter");
        return -1;
    }

    input_port = mixer->inports[port_id];
    if (input_port == NULL) {
        AM_LOGE("input_port is NULL");
        return -1;
    }

    pthread_mutex_lock(&input_port->apts_lock);
    *frames = input_port->last_frames_position + input_port->drop_frames;
    *timestamp = input_port->lasttimestamp;
    pthread_mutex_unlock(&input_port->apts_lock);
    return 0;
}

int aml_fast_mixer_inport_avail_frames(void *fast_mixer, int port_id)
{
    int avail_frames = 0;
    aml_fast_mixer_inport_st *input_port = NULL;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (mixer == NULL || !mixer->initialized) {
        AM_LOGE("mixer is NULL or not initialized");
        return -1;
    }
    if (port_id < 0 || port_id >= AML_FAST_MIXER_INPORT_NUM) {
        AM_LOGE("invalid parameter");
        return -1;
    }

    input_port = mixer->inports[port_id];
    if (input_port == NULL) {
        AM_LOGE("input_port is NULL");
        return -1;
    }
    avail_frames = get_buffer_read_space(&input_port->buffer.rbuffer) / input_port->param.config.frame_size;
    return avail_frames;
}


int aml_fast_mixer_inport_write(void *fast_mixer, int port_id, void *buffer, int bytes)
{
    int ret = 0;
    int avail_bytes = 0;
    int frame_size = 0;
    const struct audioCfg *input_cfg = NULL;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (mixer == NULL || !mixer->initialized) {
        AM_LOGE("mixer is NULL or not initialized");
        return -1;
    }
    if (buffer == NULL || bytes <= 0 || port_id < 0 || port_id >= AML_FAST_MIXER_INPORT_NUM) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    aml_fast_mixer_inport_st *input_port = mixer->inports[port_id];
    if (input_port == NULL) {
        AM_LOGE("input_port is NULL");
        return -EINVAL;
    }
    input_cfg = &input_port->param.config;
    frame_size = input_cfg->frame_size;

    if (mixer->drop_enable) {
        avail_bytes = get_buffer_read_space(&input_port->buffer.rbuffer);
        if (avail_bytes > 0) {
            ring_buffer_reset(&input_port->buffer.rbuffer);
            AM_LOGI("mixer drop enable, drop ringbuffer %d frames", avail_bytes / frame_size);
        }
        input_port->first_read = true;

        pthread_mutex_lock(&input_port->apts_lock);
        input_port->drop_frames += ((bytes + avail_bytes) / frame_size);
        clock_gettime(CLOCK_MONOTONIC, &input_port->lasttimestamp);
        pthread_mutex_unlock(&input_port->apts_lock);
        AM_LOGI("mixer drop enable, drop %d frames", bytes / frame_size);
        return -1;
    }

    if (input_port->first_read && input_port->param.estimate_buffer_level) {
        input_port->write_time_us = aml_get_systime_us();
    }

    if (input_port->param.read_callback) {
        // nothing to do ?

    } else {
        ring_buffer_write(&input_port->buffer.rbuffer, buffer, bytes, COVER_WRITE);
    }
    return ret;
}

static int _aml_fast_mixer_inport_reset(aml_fast_mixer_inport_st *input_port)
{
    int avail_frames = 0;
    aml_fast_mixer_buffer_st *mix_buffer = NULL;

    if (input_port == NULL) {
        return -1;
    }
    mix_buffer = &input_port->buffer;

    pthread_mutex_lock(&input_port->apts_lock);
    input_port->drop_frames = 0;
    input_port->last_frames_position = 0;
    memset(&input_port->lasttimestamp, 0, sizeof(input_port->lasttimestamp));
    pthread_mutex_unlock(&input_port->apts_lock);

    avail_frames = get_buffer_read_space(&mix_buffer->rbuffer) / input_port->param.config.frame_size;
    ALOGI("%s : drop %d frames", __func__, avail_frames);

    ring_buffer_reset(&mix_buffer->rbuffer);
    memset(&mix_buffer->resample_config, 0, sizeof(mix_buffer->resample_config));
    if (mix_buffer->resample_handle) {
        aml_audio_resample_close(mix_buffer->resample_handle);
        mix_buffer->resample_handle = NULL;
    }
    if (mix_buffer->downmixer) {
        deinit_aml_pcm_downmix(mix_buffer->downmixer);
        aml_audio_free(mix_buffer->downmixer);
        mix_buffer->downmixer = NULL;
    }
    input_port->state = AML_FAST_MIXER_INPORT_IDLE;
    input_port->first_read = true;
    return 0;
}

int aml_fast_mixer_inport_flush(void *fast_mixer, int port_id)
{
    int ret = 0;
    aml_fast_mixer_inport_state_t last_state;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (mixer == NULL || !mixer->initialized) {
        AM_LOGE("mixer is NULL or not initialized");
        return -1;
    }
    if (port_id < 0 || port_id >= AML_FAST_MIXER_INPORT_NUM) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    aml_fast_mixer_inport_st *input_port = mixer->inports[port_id];
    if (input_port == NULL) {
        AM_LOGE("input_port is NULL");
        return -EINVAL;
    }

    pthread_mutex_lock(&mixer->lock);
    last_state = input_port->state;
    input_port->state = AML_FAST_MIXER_INPORT_IDLE;
    pthread_mutex_unlock(&mixer->lock);

    _aml_fast_mixer_inport_reset(input_port);
    input_port->state = last_state;
    return 0;
}


static int aml_fast_mixer_inport_resample(aml_fast_mixer_buffer_st *mix_buffer,
    void *in_buffer, int in_bytes, const struct audioCfg *in_cfg, const struct audioCfg *mix_cfg)
{
    int ret = 0;

    /* init resample config */
    if (in_cfg->sampleRate != mix_buffer->resample_config.output_sr) {
        if (mix_buffer->resample_handle) {
            aml_audio_resample_close(mix_buffer->resample_handle);
            mix_buffer->resample_handle = NULL;
        }

        mix_buffer->resample_config.aformat   = in_cfg->format;
        mix_buffer->resample_config.channels  = in_cfg->channelCnt;
        mix_buffer->resample_config.input_sr  = in_cfg->sampleRate;
        mix_buffer->resample_config.output_sr = mix_cfg->sampleRate;
        AM_LOGI("init resampler from in-samplerate(%d) to out-samplerate(%d) channels(%d) format(%d)\n",
            mix_buffer->resample_config.input_sr, mix_buffer->resample_config.output_sr,
            mix_buffer->resample_config.channels, mix_buffer->resample_config.aformat);
        ret = aml_audio_resample_init((aml_audio_resample_t **)&mix_buffer->resample_handle,
                                       AML_AUDIO_SIMPLE_RESAMPLE, &mix_buffer->resample_config);
        if (ret < 0) {
            AM_LOGE("resample init error\n");
            mix_buffer->resample_handle = NULL;
            return -1;
        }
    } else {
        mix_buffer->resample_handle = NULL;
    }

    if (mix_buffer->resample_handle) {
        if (aml_audio_resample_process(mix_buffer->resample_handle, in_buffer, in_bytes) != 0) {
            return -1;
        }
    }
    return 0;
}


static int aml_fast_mixer_inport_read(aml_fast_mixer_st *mixer, int port_id, int req_frames,
                    void **ptr_out_buffer, int *ptr_out_bytes, struct audioCfg *out_cfg, const struct audioCfg *mix_cfg)
{
    int ret = 0;
    int read_bytes = 0;
    int read_frames = 0;
    int avail_frames = 0;
    int64_t estimated_frames = 0;
    int request_bytes = 0;
    const struct audioCfg *input_cfg = NULL;
    aml_fast_mixer_inport_st *input_port = NULL;
    aml_fast_mixer_buffer_st *mix_buffer = NULL;
    aml_fast_mixer_inport_param_st *input_param = NULL;

    *ptr_out_buffer = NULL;
    *ptr_out_bytes = 0;

    input_port = mixer->inports[port_id];
    input_param = &input_port->param;
    input_cfg = &input_param->config;
    mix_buffer = &input_port->buffer;
    request_bytes = req_frames * input_cfg->frame_size;

    ret = aml_audio_check_and_realloc((void **)&mixer->temp_buf, &mixer->temp_buf_size, request_bytes);
    if ((ret != 0) || (mixer->temp_buf == NULL)) {
        AM_LOGE("allocate input_port %d temp_buf(%d bytes) failed", input_port->port_id, request_bytes);
        goto read_end;
    }

    // process port state
    if (input_port->state == AML_FAST_MIXER_INPORT_STOP) {
        _aml_fast_mixer_inport_reset(input_port);
        input_port->state = AML_FAST_MIXER_INPORT_IDLE;
        goto read_end;
    }

    // read data
    if (input_param->read_callback) {
        read_bytes = input_param->read_callback(input_param->callback_data, mixer->temp_buf, request_bytes);
    } else {
        if (input_port->first_read) {
            avail_frames = get_buffer_read_space(&mix_buffer->rbuffer) / input_cfg->frame_size;
            if (input_port->param.estimate_buffer_level && avail_frames > 0) {
                int64_t curr_time_us = aml_get_systime_us();
                if (curr_time_us > input_port->write_time_us) {
                    estimated_frames = (curr_time_us - input_port->write_time_us) * input_cfg->sampleRate / 1000000L;
                    ALOGI("%s port %d, curr_time_us %" PRId64 ", write_time_us %" PRId64 ", sampleRate %d", __func__, port_id,
                        curr_time_us, input_port->write_time_us, input_cfg->sampleRate);

                    if (estimated_frames > input_port->param.buffer_frame_count/2) {
                        ALOGE("%s port %d, invalid estimated_frames %" PRId64 " (discard it), buffer_frame_count %d",
                            __func__, port_id, estimated_frames, input_port->param.buffer_frame_count);
                        estimated_frames = 0;
                    }
                }
                ALOGI("%s port %d, avail_frames %d, estimated_frames %" PRId64 "",
                    __func__, port_id, avail_frames, estimated_frames);
                avail_frames += estimated_frames;
            }

            if (avail_frames < input_port->param.start_threshold_frame) {
                goto read_end;
            }
            input_port->first_read = false;
        }
        if (get_debug_value(AML_DEBUG_AUDIOHAL_FAST_MIXER)) {
            avail_frames = get_buffer_read_space(&mix_buffer->rbuffer) / input_cfg->frame_size;
            ALOGI("%s port %d, avail_frames %d, latency %d ms", __func__, port_id, avail_frames,
                avail_frames * 1000 / input_cfg->sampleRate);
        }

        read_bytes = ring_buffer_read(&mix_buffer->rbuffer, mixer->temp_buf, request_bytes);
    }
    read_frames = read_bytes / input_cfg->frame_size;
    *ptr_out_buffer = mixer->temp_buf;
    *ptr_out_bytes = read_bytes;
     memcpy(out_cfg, input_cfg, sizeof(*out_cfg));

    // do downmix
    if (out_cfg->channelCnt > 2 && out_cfg->channelCnt > mix_cfg->channelCnt) {
        if (mix_buffer->downmixer == NULL) {
            mix_buffer->downmixer = aml_audio_malloc(sizeof(*mix_buffer->downmixer));
            if (mix_buffer->downmixer) {
                init_aml_pcm_downmix(mix_buffer->downmixer);
            } else {
                AM_LOGE("malloc %zu bytes fail !", sizeof(*mix_buffer->downmixer));
            }
        }
        if (mix_buffer->downmixer) {
            if (do_downmix_to_2ch(mix_buffer->downmixer, *ptr_out_buffer, read_frames, out_cfg) == 0) {
                out_cfg->channelCnt = 2;
                out_cfg->channelMask = AUDIO_CHANNEL_OUT_STEREO;
                *ptr_out_buffer = mix_buffer->downmixer->output_buf;
                *ptr_out_bytes = read_frames * 2 * audio_bytes_per_sample(out_cfg->format);
            }
        }
    }

    /* do resample */
    /* need define start_threshold to cache buffer cause length of resample output each time might change*/
    if (out_cfg->sampleRate != mix_cfg->sampleRate) {
        if (aml_fast_mixer_inport_resample(mix_buffer, *ptr_out_buffer, *ptr_out_bytes, out_cfg, mix_cfg) == 0) {
            out_cfg->sampleRate = mix_cfg->sampleRate;
            *ptr_out_buffer = mix_buffer->resample_handle->resample_buffer;
            *ptr_out_bytes = mix_buffer->resample_handle->resample_size;
            read_frames = mix_buffer->resample_handle->resample_size / mix_buffer->resample_handle->frame_bytes;
        }
    }

    pthread_mutex_lock(&input_port->apts_lock);
    input_port->last_frames_position += read_frames;
    clock_gettime(CLOCK_MONOTONIC, &input_port->lasttimestamp);
    pthread_mutex_unlock(&input_port->apts_lock);

read_end:
    return read_frames;
}

int aml_fast_mixer_mixing(void *fast_mixer, void *buffer, int bytes, const struct audioCfg *mix_config)
{
    int ret = 0;
    int index = 0;
    int read_frames = 0;
    int mix_frames = 0;
    void *read_buf = NULL;
    int read_size = 0;
    struct audioCfg read_cfg;
    aml_fast_mixer_inport_st *input_port = NULL;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (mixer == NULL || !mixer->initialized) {
        AM_LOGE("mixer is NULL or not initialized");
        return -1;
    }
    if (buffer == NULL || 0 == bytes || mix_config == NULL) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    mix_frames = bytes / mix_config->frame_size;

    pthread_mutex_lock(&mixer->lock);
    static_pcm_mix_start(&mixer->sw_mixer, mix_config, buffer, bytes);

    for (index = 0; index < AML_FAST_MIXER_INPORT_NUM; index++) {
        input_port = mixer->inports[index];
        if (input_port == NULL || input_port->state == AML_FAST_MIXER_INPORT_IDLE) {
            continue;
        }

        // reading data ...
        read_frames = aml_fast_mixer_inport_read(mixer, index, mix_frames, &read_buf, &read_size, &read_cfg, mix_config);
        if (read_frames <= 0) {
            continue;
        }

        // mixing data ...
        if (input_port->use_hw_mixer) {
            // to do

        } else {
            do_mixing_multi_ch(&mixer->sw_mixer, read_buf, read_frames, &read_cfg);
        }
    }

    static_pcm_mix_end(&mixer->sw_mixer);
    pthread_mutex_unlock(&mixer->lock);

    return 0;
}

int aml_fast_mixer_config(void *fast_mixer, aml_fast_mixer_cfg_type_t cfg_type, void* value)
{
    int ret = 0;
    int enable = 0;
    aml_fast_mixer_st *mixer = fast_mixer;

    if (!mixer || !value) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    pthread_mutex_lock(&mixer->lock);

    switch (cfg_type) {
        case AML_FAST_MIXER_CFG_TYPE_DROP:
            enable = (*(int *)value != 0);
            if (enable != mixer->drop_enable || get_debug_value(AML_DEBUG_AUDIOHAL_FAST_MIXER)) {
                ALOGI("%s AML_FAST_MIXER_CFG_TYPE_DROP, value %d", __func__, enable);
            }
            mixer->drop_enable = enable;
            break;
        default:
            //add open function for other input type here
            AM_LOGE("cfg_type %d not supported", cfg_type);
            ret = -EINVAL;
    }

    pthread_mutex_unlock(&mixer->lock);
    return 0;
}
