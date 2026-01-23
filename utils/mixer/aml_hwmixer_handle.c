/*
 * Copyright (C) 2024 Amlogic Corporation.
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
#define LOG_TAG "audio_hw_utils_hwmixer"
//#define LOG_NDEBUG 0

#include <stdint.h>
#include <dirent.h>
#include <sys/types.h>
#include <errno.h>
#include <inttypes.h>
#include <sys/time.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdbool.h>
#include <cutils/log.h>
#include <string.h>
#include <hardware/audio_alsaops.h>
#include <audio_utils/channels.h>
#include <cJSON.h>
#include <sound/asound.h>
#include <linux/ioctl.h>
#include <cutils/properties.h>
#include "aml_hwmixer_handle.h"
#include "aml_malloc_debug.h"
#include "alsa_device_parser.h"
#include "aml_dump_debug.h"
#include "aml_ringbuffer.h"
#include "audio_data_process.h"
#include "aml_config_parser.h"

// debug flag
#define DEBUG_FLAG 0

/* initial config */
#define HW_MIXER_PERIOD_SIZE        128
#define HW_MIXER_PERIOD_COUNT       16
#define HW_MIXER_PERIOD_SIZE_MMAP   48
#define HW_MIXER_PERIOD_COUNT_MMAP  512

/* base config of mixer stream depends on
   1.capability of hwmixer
   2.config of main stream
*/
/* normal config without mmap */
static struct pcm_config pcm_config_normal = {
    .channels = 2,                      //capability of hwmixer
    .rate = 48000,                      //same to main stream
    .format = PCM_FORMAT_S32_LE,        //same to main stream
    .period_size = HW_MIXER_PERIOD_SIZE,
    .period_count = HW_MIXER_PERIOD_COUNT,
    .start_threshold = HW_MIXER_PERIOD_SIZE,
    .stop_threshold = 0,
    .silence_threshold = 0,
    .silence_size = 0,
    .avail_min = 0,
};

/* pcm config with mmap */
static struct pcm_config pcm_config_mmap = {
    .channels = 2,                      //capability of hwmixer
    .rate = 48000,                      //same to main stream
    .format = PCM_FORMAT_S32_LE,        //same to main stream
    .period_size = HW_MIXER_PERIOD_SIZE_MMAP,
    .period_count = HW_MIXER_PERIOD_COUNT_MMAP,
    .start_threshold = HW_MIXER_PERIOD_SIZE_MMAP * 8,
    .stop_threshold = LONG_MAX,
    .silence_threshold = 0,
    .silence_size = 0,
    .avail_min = 0,
};

/* global source and sink volume */
static float g_hwmixer_src_volume = 1.0;
static float g_hwmixer_sink_volume = 1.0;

/* update pcm config according to capability of hwmixer and config of main stream */
static void update_hwmixer_pcm_config(struct aml_hwmixer_handle *mixer) {
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return;
    }
    struct aml_hwmixer_param *hw_param = &mixer->param;

    /* if user pcm config exit
       apply param except channel/format/samplerate */
    if (mixer->user_pcm_cfg) {
        if (mixer->user_pcm_cfg->period_size != 0)
            hw_param->mixer_pcm_config.period_size = mixer->user_pcm_cfg->period_size;
        if (mixer->user_pcm_cfg->period_count != 0)
            hw_param->mixer_pcm_config.period_count = mixer->user_pcm_cfg->period_count;
        if (mixer->user_pcm_cfg->start_threshold != 0)
            hw_param->mixer_pcm_config.start_threshold = mixer->user_pcm_cfg->start_threshold;
        if (mixer->user_pcm_cfg->stop_threshold != 0)
            hw_param->mixer_pcm_config.stop_threshold = mixer->user_pcm_cfg->stop_threshold;
        if (mixer->user_pcm_cfg->silence_threshold != 0)
            hw_param->mixer_pcm_config.silence_threshold = mixer->user_pcm_cfg->silence_threshold;
        if (mixer->user_pcm_cfg->silence_size != 0)
            hw_param->mixer_pcm_config.silence_size = mixer->user_pcm_cfg->silence_size;
    }

    //todo: modify channel/format/samplerate when hwmixer support more
    return;
}

/* volume coefficient converted by exp(dB * ln(10) / 20) */
static int set_hw_mixer_volume(struct aml_hwmixer_handle *mixer, float value)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    float orig_value = value;

    if (orig_value < 0) {
        AM_LOGE("input value(%f) is invalid", orig_value);
        return -EINVAL;
    }

    if (NULL == mixer->alsa_mixer.pMixer) {
        if (open_mixer_handle(&mixer->alsa_mixer)) {
            AM_LOGE("open_mixer_handle error");
            return -1;
        }
    }

    int ret = -1;
    // register value: volume coefficient * 2^23
    int hw_value = (int)(orig_value * 0x800000);

    ret = aml_mixer_ctrl_set_int(&mixer->alsa_mixer, AML_MIXER_ID_HW_MIXER_VOLUME, hw_value);
    AM_LOGD("aml_mixer_ctrl_set_int orig_value(%f) hw_volume(%d)", orig_value, hw_value);

    return ret;
}

/* do data preprocess and write to hw mixer */
static int do_process_write_hw_mixer(struct aml_hwmixer_handle *mixer, void *buffer, unsigned int bytes)
{
    if (!mixer || !buffer || 0 == bytes) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    unsigned int temp_size = 0;
    unsigned int original_size = bytes;
    unsigned int after_process_size = bytes;
    void *read_buff = buffer;
    void *out_buff = buffer;
    /* init config */
    unsigned int orig_channels = mixer->param.orig_cfg.channelCnt;
    unsigned int req_channels = mixer->param.mixer_pcm_config.channels;
    audio_format_t orig_android_format = mixer->param.orig_cfg.format;
    enum pcm_format orig_pcm_format = pcm_format_from_audio_format(orig_android_format);
    unsigned int orig_sample_size = pcm_format_to_bits(orig_pcm_format) / 8;
    enum pcm_format req_pcm_format = mixer->param.mixer_pcm_config.format;
    audio_format_t req_android_format = audio_format_from_pcm_format(req_pcm_format);
    unsigned int req_sample_size = pcm_format_to_bits(req_pcm_format) / 8;
    unsigned int orig_samples = bytes / orig_sample_size;

    /* 1.format convert */
    if (orig_android_format != req_android_format) {
        after_process_size = (after_process_size * req_sample_size) / orig_sample_size;
        // reuse conversion_buffer for saving data after format convert
        if (after_process_size > mixer->conversion_buffer_size) {
            mixer->conversion_buffer = aml_audio_realloc(mixer->conversion_buffer, after_process_size);
            if (!mixer->conversion_buffer) {
                AM_LOGE("channel adjust conversion_buffer realloc error!");
                return -1;
            }
            mixer->conversion_buffer_size = after_process_size;
         }
        out_buff = mixer->conversion_buffer;
        if (aml_convert_audio_format(orig_samples, read_buff, out_buff, orig_android_format, req_android_format)) {
            AM_LOGE("convert_audio_format error!");
            return -1;
        }
        read_buff = out_buff;

        if (get_debug_value(AML_DUMP_AUDIOHAL_OUT)) {
            aml_dump_audio_bitstreams("/data/audio/audio_hw_mixer_format_convert.pcm", out_buff, after_process_size);
        }
    }

    /* 2.channel adjust */
    if (orig_channels != req_channels) {
        temp_size = after_process_size; // input size for channel adjust
        after_process_size = (after_process_size * req_channels) / orig_channels;
        /* realloc buffer to store output data after channel adjust */
        if (after_process_size > mixer->conversion_buffer_size) {
            mixer->conversion_buffer = aml_audio_realloc(mixer->conversion_buffer, after_process_size);
            if (!mixer->conversion_buffer) {
                AM_LOGE("channel adjust conversion_buffer realloc error");
                return -1;
            }
            mixer->conversion_buffer_size = after_process_size;
        }
        /* do channel adjust */
        read_buff = buffer;
        out_buff = mixer->conversion_buffer;
        after_process_size = adjust_channels(read_buff, orig_channels,
                                             out_buff, req_channels,
                                             req_sample_size, temp_size);

        read_buff = out_buff;

        if (get_debug_value(AML_DUMP_AUDIOHAL_OUT)) {
            aml_dump_audio_bitstreams("/data/audio/audio_hw_mixer_hw_channel_adjust.pcm", out_buff, after_process_size);
        }
    }


    /* 3.do resample */
    /* need define start_threshold to cache buffer cause length of resample output each time might change*/
    if (mixer->resample_handle) {
        if (!aml_audio_resample_process(mixer->resample_handle, read_buff, after_process_size)) {
            after_process_size = mixer->resample_handle->resample_size;
            out_buff = mixer->resample_handle->resample_buffer;
        } else {
            AM_LOGE("resample error!");
            return -1;
        }
        read_buff = out_buff;

        if (get_debug_value(AML_DUMP_AUDIOHAL_OUT)) {
            aml_dump_audio_bitstreams("/data/audio/audio_hw_mixer_resample.pcm", out_buff, after_process_size);
        }
    }


    /* 4.write to hw mixer */
    if (!aml_hwmixer_pcm_write(mixer, read_buff, after_process_size)) {
        if (get_debug_value(AML_DUMP_AUDIOHAL_OUT)) {
            aml_dump_audio_bitstreams("/data/audio/audio_hw_mixer_write_to_hw.pcm", out_buff, after_process_size);
        }
    } else {
        AM_LOGE("aml_hwmixer_pcm_write error!");
        return -1;
    }

    return 0;
}

/* get main stream ready status */
static bool get_main_stream_ready_status()
{
    bool main_ready = false;
    main_ready = property_get_bool(PROP_HWMIXER_MAIN_READY, false);
    if (DEBUG_FLAG) {
        AM_LOGI("%s = %d", PROP_HWMIXER_MAIN_READY, main_ready);
    }
    return main_ready;
}

/* get sub stream stop status */
static bool get_sub_stream_stop_status()
{
    bool sup_stop = false;
    sup_stop = property_get_bool(PROP_HWMIXER_SUB_STOP, false);
    if (DEBUG_FLAG) {
        AM_LOGI("%s = %d", PROP_HWMIXER_SUB_STOP, sup_stop);
    }
    return sup_stop;
}

/* set sub stream stop status */
static int set_sub_stream_stop_status(bool status)
{
    AM_LOGI("status %d", status);
    if (status) {
        property_set(PROP_HWMIXER_SUB_STOP, "1");
    } else {
        property_set(PROP_HWMIXER_SUB_STOP, "0");
    }
    return 0;
}

/* source volume */
float aml_hwmixer_get_src_volume()
{
    float src_volume = g_hwmixer_src_volume;
    return src_volume;
}

void aml_hwmixer_set_src_volume(struct aml_hwmixer_handle *mixer, float volume)
{
    if (!mixer) {
        return;
    }
    mixer->src_volume = volume;
    g_hwmixer_src_volume = volume;
}

/* sink volume only updated by hwmixer manager */
float aml_hwmixer_get_sink_volume()
{
    float src_volume = g_hwmixer_sink_volume;
    return src_volume;
}

void aml_hwmixer_set_sink_volume(float volume)
{
    g_hwmixer_sink_volume = volume;
}

int dump_pcm_config(struct pcm_config *config)
{
    AM_LOGD("channel cnt:%d, sample rate:%d, format:%d, start_threshold:%ld, period_size:%d, period_count:%d",
            config->channels, config->rate, config->format,
            config->start_threshold, config->period_size, config->period_count);
    return 0;
}

/* external api defined below */

/* start: pcm operation for hwmxier */
int aml_hwmixer_pcm_open(struct aml_hwmixer_handle *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    struct aml_hwmixer_param *hw_param = &mixer->param;
    unsigned int card = CARD_AMLOGIC_BOARD;
    int device = 0;
    card = alsa_device_get_card_index();
    device = alsa_device_update_pcm_index(PORT_HW_MIXER, PLAYBACK);
    if (device < 0) {
        AM_LOGE("hw mixer device does not exist");
        hw_param->pcm_handle = NULL;
        return -1;
    }

    //init pcm config
    struct pcm_config *temp_cfg = &pcm_config_normal;
    if (mixer->param.mmap_type == AML_HWMIXER_MMAP ||
        mixer->param.mmap_type == AML_HWMIXER_MMAP_NOIRQ) {
        temp_cfg = &pcm_config_mmap;
    }
    memcpy(&hw_param->mixer_pcm_config, temp_cfg, sizeof(struct pcm_config));

    //update start_threshold when no mmap
    if (mixer->param.mmap_type == AML_HWMIXER_MMAP_NONE) {
        uint32_t orig_sample_rate = hw_param->orig_cfg.sampleRate;
        uint32_t req_sample_rate = hw_param->mixer_pcm_config.rate;
        if (orig_sample_rate != req_sample_rate) {
            /* define start_threshold to cache buffer because length of each time by resample is not equail or sure */
            hw_param->mixer_pcm_config.start_threshold = hw_param->mixer_pcm_config.period_size * 2;
        } else {
            /* low latency */
            hw_param->mixer_pcm_config.start_threshold = hw_param->mixer_pcm_config.period_size;
        }
    }

    //update hwmixer config for different ic or usage scene
    update_hwmixer_pcm_config(mixer);

    //update flag for mmap
    unsigned int flags = PCM_OUT;
    if (mixer->param.mmap_type == AML_HWMIXER_MMAP) {
        flags = flags|PCM_MMAP|PCM_MONOTONIC;
    } else if(mixer->param.mmap_type == AML_HWMIXER_MMAP_NOIRQ) {
        flags = flags|PCM_MMAP|PCM_MONOTONIC|PCM_NOIRQ;
    }

    dump_pcm_config(&hw_param->mixer_pcm_config);
    hw_param->pcm_handle = pcm_open(card, device, flags, &hw_param->mixer_pcm_config);
    if (!pcm_is_ready(hw_param->pcm_handle)) {
         AM_LOGE("cannot open hw mixer, err: %s", pcm_get_error(hw_param->pcm_handle));
         pcm_close(hw_param->pcm_handle);
         hw_param->pcm_handle = NULL;
         return -1;
    }

    return 0;
}

int aml_hwmixer_pcm_mmap_begin(struct aml_hwmixer_handle *mixer, void **pcm_areas,
                               unsigned int *pcm_offset, unsigned int *frames) {
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    int ret = -1;
    if (mixer->param.pcm_handle) {
        void *temp_areas;
        unsigned int temp_offset = 0, temp_frames = 0;
        ret = pcm_mmap_begin(mixer->param.pcm_handle, &temp_areas, &temp_offset, &temp_frames);
        if (ret < 0) {
            AM_LOGE("err: %s", pcm_get_error(mixer->param.pcm_handle));
            return -1;
        }
        *pcm_areas = temp_areas;
        *pcm_offset = temp_offset;
        *frames = temp_frames;
    } else {
        AM_LOGE("mixer_handle is null");
    }

    return ret;
}

int aml_hwmixer_pcm_mmap_commit(struct aml_hwmixer_handle *mixer, unsigned int frames) {
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    int ret = -1;
    if (mixer->param.pcm_handle) {
        ret = pcm_mmap_commit(mixer->param.pcm_handle, 0, frames);
        if (ret < 0) {
            AM_LOGE("err: %s", pcm_get_error(mixer->param.pcm_handle));
            return -1;
        }
    } else {
        AM_LOGE("mixer_handle is null");
    }

    return ret;
}

int aml_hwmixer_pcm_mmap_get_hw_ptr(struct aml_hwmixer_handle *mixer,
                                    unsigned int *hw_offset,
                                    struct timespec *tstamp) {
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    int ret = -1;
    if (mixer->param.pcm_handle) {
        ret = pcm_mmap_get_hw_ptr(mixer->param.pcm_handle, hw_offset, tstamp);
        if (ret < 0) {
            AM_LOGE("err: %s", pcm_get_error(mixer->param.pcm_handle));
            return -1;
        }
    } else {
        AM_LOGE("mixer_handle is null");
    }

    return ret;
}

int aml_hwmixer_pcm_get_poll_fd(struct aml_hwmixer_handle *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (mixer->param.pcm_handle) {
        return pcm_get_poll_fd(mixer->param.pcm_handle);
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }
}

int aml_hwmixer_pcm_get_buffer_size(struct aml_hwmixer_handle *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (mixer->param.pcm_handle) {
        return pcm_get_buffer_size(mixer->param.pcm_handle);
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }
}

int aml_hwmixer_pcm_frames_to_bytes(struct aml_hwmixer_handle *mixer, unsigned int frames)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (mixer->param.pcm_handle) {
        return pcm_frames_to_bytes(mixer->param.pcm_handle, frames);
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }
}

int aml_hwmixer_pcm_write(struct aml_hwmixer_handle *mixer, void* buffer, unsigned int size)
{
    if (!mixer || !buffer || 0 == size) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    int ret = -1;
    if (mixer->param.pcm_handle) {
        // query dma buffer delay
        if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
            snd_pcm_sframes_t delay_frames = 0;
            pcm_ioctl(mixer->param.pcm_handle, SNDRV_PCM_IOCTL_DELAY, &delay_frames);
            AM_LOGD("hw mixer output delay_frames = %d", (int)delay_frames);
        }
        ret = pcm_write(mixer->param.pcm_handle, buffer, size);
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }
    return 0;
}

int aml_hwmixer_pcm_start(struct aml_hwmixer_handle *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (mixer->param.pcm_handle) {
        pcm_start(mixer->param.pcm_handle);
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }

    return 0;
}

int aml_hwmixer_pcm_stop(struct aml_hwmixer_handle *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (mixer->param.pcm_handle) {
        pcm_stop(mixer->param.pcm_handle);
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }

    return 0;
}

int aml_hwmixer_pcm_close(struct aml_hwmixer_handle *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (mixer->param.pcm_handle) {
        pcm_close(mixer->param.pcm_handle);
        mixer->param.pcm_handle = NULL;
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }

    return 0;
}
/* end: pcm operation for hwmxier sound device */

/* query if hwmixer is reserved for 3rd party
   reserved hw mixer resource by jason because 3rd party might use alsa card directly
   default 0 means hw mixer is not reserved and can call aml_hwmixer_pcm_open
*/
bool aml_hwmixer_is_reserved_for_3rd()
{
    bool reserved = false;
    if (!aml_audio_config_parser()) {
        if (!!aml_get_jason_int_value("hw_mixer_reserved", 0)) {
            AM_LOGD("jason define hw_mixer_reserved = 1 for 3rd");
            reserved = true;
        }
    }
    return reserved;
}

/* query if hwmixer sound device exists or not */
bool aml_hwmixer_query_exist()
{
    bool exist = false;
    int device_id = alsa_device_update_pcm_index(PORT_HW_MIXER, PLAYBACK);
    if (device_id >= 0) {
        AM_LOGI("hwmixer sound device exists");
        exist = true;
    } else {
        AM_LOGI("hwmixer sound device does not exist");
        exist = false;
    }
    return exist;
}

/* query if hwmixer available
   1.hwmixer sound device exists or not
   2.hwmixer reserverd for 3rd in audio jason */
bool aml_hwmixer_is_avail()
{
    bool exist = false;
    bool avail = false;
    exist = aml_hwmixer_query_exist(); // query if hwmixer exists
    // hwmixer exist and not reserved for 3rd party
    if (exist && !aml_hwmixer_is_reserved_for_3rd()) {
        avail = true;
    }
    return avail;
}

/* get data size of cached in dma buffer */
int aml_hwmixer_get_avail_frames(struct aml_hwmixer_handle *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    snd_pcm_sframes_t cache_frames = 0;
    struct pcm * temp_pcm = mixer->param.pcm_handle;
    if (temp_pcm) {
        pcm_ioctl(temp_pcm, SNDRV_PCM_IOCTL_DELAY, &cache_frames);
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }

    if (DEBUG_FLAG) {
        AM_LOGI("available cached frames = %d", (int)cache_frames);
    }
    return (int)cache_frames;
}

/* start: hwmixer handle functions */
/* init hwmixer handle */
int aml_hwmixer_handle_init(struct aml_hwmixer_handle *mixer, struct audioCfg *data_cfg, struct pcm_config *user_pcm_cfg) {
    AM_LOGI("enter");
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    int ret = 0;
    pthread_mutex_init(&mixer->lock, NULL);
    pthread_mutex_lock(&mixer->lock);

    if (!aml_hwmixer_is_avail()) {
        AM_LOGE("init fail because hwmixer is not available");
        return -1;
    }
    // get user pcm config
    mixer->user_pcm_cfg = user_pcm_cfg;

    /* open hw mixer pcm handle */
    if (aml_hwmixer_pcm_open(mixer)) {
        AM_LOGE("aml_hwmixer_pcm_open error");
        return -1;
    }

    // init original data config
    memcpy(&mixer->param.orig_cfg, data_cfg, sizeof(struct audioCfg));

    /* init resample config */
    if (mixer->param.mmap_type == AML_HWMIXER_MMAP_NONE) {
        uint32_t orig_sample_rate = mixer->param.orig_cfg.sampleRate;
        uint32_t req_sample_rate = mixer->param.mixer_pcm_config.rate;
        if (orig_sample_rate != req_sample_rate) {
            mixer->resample_config.aformat   = mixer->param.orig_cfg.format;
            mixer->resample_config.channels  = mixer->param.mixer_pcm_config.channels; // do channel adjust first
            mixer->resample_config.input_sr  = orig_sample_rate;
            mixer->resample_config.output_sr = req_sample_rate;
            AM_LOGI("init resample from in-samplerate(%d) to out-samplerate(%d) channels(%d) format(%d)\n",
                mixer->resample_config.input_sr, mixer->resample_config.output_sr,
                mixer->resample_config.channels, mixer->resample_config.aformat);
            ret = aml_audio_resample_init((aml_audio_resample_t **)&mixer->resample_handle,
                                           AML_AUDIO_SIMPLE_RESAMPLE, &mixer->resample_config);
            if (ret < 0) {
                AM_LOGE("resample init error\n");
                mixer->resample_handle = NULL;
                return -1;
            }
        } else {
            mixer->resample_handle = NULL;
        }
    }

    /* init config */
    mixer->conversion_buffer = NULL;
    mixer->conversion_buffer_size = 0;

    pthread_mutex_unlock(&mixer->lock);

    AM_LOGI("success and exit");
    return ret;
}

/* hwmixer handle write process data and write to hwmixer hardware */
int aml_hwmixer_handle_write(struct aml_hwmixer_handle *mixer, void *buffer, unsigned int bytes)
{
    //AM_LOGI("enter");
    if (!mixer || !buffer || 0 == bytes) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    int ret = 0;
    pthread_mutex_lock(&mixer->lock);

    // drop sub data and set status prop when main stream not ready
    if (!get_main_stream_ready_status()) {
        // do pcm_stop and set sub stream stop prop true
        if (!get_sub_stream_stop_status()) {
            aml_hwmixer_pcm_stop(mixer);
            set_sub_stream_stop_status(true);
        }
        ret = -1;
        goto exit;
    }

    // process data and write data to hw mixer
    if (mixer->param.mmap_type == AML_HWMIXER_MMAP_NONE) {
        ret = do_process_write_hw_mixer(mixer, buffer, bytes);
    }

    // set sub stream stop status false to notice hwmixer manager
    if (get_sub_stream_stop_status()) {
        set_sub_stream_stop_status(false);
    }

exit:
    pthread_mutex_unlock(&mixer->lock);
    return ret;
}

/* config of mixer handle */
int aml_hwmixer_handle_config(struct aml_hwmixer_handle *mixer, aml_hwmixer_cfg_type_t cfg_type, void *value)
{
    AM_LOGI("enter");
    if (!mixer || !value) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    pthread_mutex_lock(&mixer->lock);
    void *p_temp_value = value;

    int ret = -1;
    switch (cfg_type) {
        case AML_HWMIXER_CFG_TYPE_SRC_VOLUME: {
            float src_vol = *(float *)p_temp_value;
            /* sync source volume */
            aml_hwmixer_set_src_volume(mixer, src_vol);
            /* calculate final volume and set to hwmixer */
            float sink_vol = aml_hwmixer_get_sink_volume();
            float final_vol = src_vol * sink_vol;
            ret = set_hw_mixer_volume(mixer, final_vol);
            break;
        }
        default:
            //add open function for other input type here
            AM_LOGE("cfg type not supported");
            ret = -EINVAL;
    }

    pthread_mutex_unlock(&mixer->lock);

    return ret;
}

/* reset hwmixer handle */
int aml_hwmixer_handle_reset(struct aml_hwmixer_handle *mixer)
{
    AM_LOGI("enter");
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    pthread_mutex_lock(&mixer->lock);

    /* reset config */
    if (mixer->resample_handle) {
        aml_audio_resample_reset(mixer->resample_handle);
        mixer->resample_handle = NULL;
    }

    pthread_mutex_unlock(&mixer->lock);
    return 0;
}

/* deinit hwmixer handle */
int aml_hwmixer_handle_deinit(struct aml_hwmixer_handle *mixer)
{
    AM_LOGI("enter");
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    pthread_mutex_lock(&mixer->lock);

    /* close hw_mixer pcm handle */
    aml_hwmixer_pcm_close(mixer);

    /* deinit related config */
    aml_audio_free(mixer->conversion_buffer);
    mixer->conversion_buffer = NULL;
    mixer->conversion_buffer_size = 0;
    memset(&mixer->param, 0, sizeof(mixer->param));
    memset(&mixer->resample_config, 0, sizeof(mixer->resample_config));
    if (mixer->resample_handle) {
        aml_audio_resample_close(mixer->resample_handle);
        mixer->resample_handle = NULL;
    }

    close_mixer_handle(&mixer->alsa_mixer);

    pthread_mutex_unlock(&mixer->lock);
    pthread_mutex_destroy(&mixer->lock);

    AM_LOGI("success and exit");
    return 0;
}
/* end: hwmixer handle operation */
