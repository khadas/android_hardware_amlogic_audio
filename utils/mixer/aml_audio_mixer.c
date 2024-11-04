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
#define LOG_TAG "audio_hw_utils_audio_mixer"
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
#include "aml_audio_mixer.h"
#include "aml_malloc_debug.h"
#include "alsa_device_parser.h"
#include "aml_dump_debug.h"
#include "aml_ringbuffer.h"
#include "audio_data_process.h"
#include "aml_config_parser.h"

/* initial config */
#define HW_MIXER_PERIOD_SIZE        128
#define HW_MIXER_PERIOD_COUNT       16

/* base config of sub stream depends on
   1.capability of hwmixer
   2.config of main stream
*/
static const struct pcm_config pcm_config_hw_mixer = {
    .channels = 2,                      //capability of hwmixer
    .rate = 48000,                      //same to main stream
    .format = PCM_FORMAT_S32_LE,        //same to main stream
    .period_size = HW_MIXER_PERIOD_SIZE,
    .period_count = HW_MIXER_PERIOD_COUNT,
};

/* update pcm config according to capability of hwmixer and config of main stream */
static void update_hwmixer_pcm_config(struct pcm_config *pcm_cfg) {
    if (!pcm_cfg) {
        AM_LOGE("invalid parameter");
        return;
    }

    //todo: modify pcm config when hwmixer support more
    return;
}

static int open_hw_mixer_handle(struct aml_audio_mixer *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    unsigned int card = CARD_AMLOGIC_BOARD;
    int device = 0;
    card = alsa_device_get_card_index();
    device = alsa_device_update_pcm_index(PORT_HW_MIXER, PLAYBACK);
    if (device < 0) {
        AM_LOGE("hw mixer device does not exist");
        mixer->sub_data.mixer_handle = NULL;
        return -1;
    }

    memcpy(&mixer->sub_data.mixer_pcm_config, &pcm_config_hw_mixer, sizeof(struct pcm_config));

    update_hwmixer_pcm_config(&mixer->sub_data.mixer_pcm_config);

    uint32_t orig_sample_rate = mixer->sub_data.orig_cfg.sampleRate;
    uint32_t req_sample_rate = mixer->sub_data.mixer_pcm_config.rate;
    if (orig_sample_rate != req_sample_rate) {
        /* define start_threshold to cache buffer because length of each time by resample is not equail or sure */
        mixer->sub_data.mixer_pcm_config.start_threshold = mixer->sub_data.mixer_pcm_config.period_size * 2;
    } else {
        /* low latency */
        mixer->sub_data.mixer_pcm_config.start_threshold = 0;
    }

    mixer->sub_data.mixer_handle = pcm_open(card, device, PCM_OUT, &mixer->sub_data.mixer_pcm_config);
    if (!pcm_is_ready(mixer->sub_data.mixer_handle)) {
         AM_LOGE("cannot open hw mixer, err: %s", pcm_get_error(mixer->sub_data.mixer_handle));
         pcm_close(mixer->sub_data.mixer_handle);
         mixer->sub_data.mixer_handle = NULL;
         return -1;
    }

    return 0;
}

static int write_hw_mixer_by_handle(struct aml_audio_mixer *mixer, void* buffer, unsigned int size)
{
    if (!mixer || !buffer || 0 == size) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    int ret = -1;
    if (mixer->sub_data.mixer_handle) {
        ret = pcm_write(mixer->sub_data.mixer_handle, buffer, size);
        // query dma buffer delay
        if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
            snd_pcm_sframes_t delay_frames = 0;
            pcm_ioctl(mixer->sub_data.mixer_handle, SNDRV_PCM_IOCTL_DELAY, &delay_frames);
            AM_LOGD("hw mixer output delay_frames = %d", (int)delay_frames);
        }
    } else {
        AM_LOGE("mixer_handle is null");
        return -1;
    }

    return 0;
}

/* volume coefficient converted by exp(dB * ln(10) / 20) */
static int set_hw_mixer_volume(struct aml_audio_mixer *mixer, float* value)
{
    if (!mixer || !value) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    float orig_value = *value;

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

static int close_hw_mixer_handle(struct aml_audio_mixer *mixer)
{
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (mixer->sub_data.mixer_handle) {
        pcm_close(mixer->sub_data.mixer_handle);
        mixer->sub_data.mixer_handle = NULL;
    } else {
        AM_LOGD("mixer_handle is null");
    }

    return 0;
}

/* preprocess before write to hw mixer */
static int audio_process_write_hw_mixer(struct aml_audio_mixer *mixer, void *buffer, unsigned int bytes)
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
    unsigned int orig_channels = mixer->sub_data.orig_cfg.channelCnt;
    unsigned int req_channels = mixer->sub_data.mixer_pcm_config.channels;
    audio_format_t orig_android_format = mixer->sub_data.orig_cfg.format;
    enum pcm_format orig_pcm_format = pcm_format_from_audio_format(orig_android_format);
    unsigned int orig_sample_size = pcm_format_to_bits(orig_pcm_format) / 8;
    enum pcm_format req_pcm_format = mixer->sub_data.mixer_pcm_config.format;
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
    if (!write_hw_mixer_by_handle(mixer, read_buff, after_process_size)) {
        if (get_debug_value(AML_DUMP_AUDIOHAL_OUT)) {
            aml_dump_audio_bitstreams("/data/audio/audio_hw_mixer_write_to_hw.pcm", out_buff, after_process_size);
        }
    } else {
        AM_LOGE("write_hw_mixer_by_handle error!");
        return -1;
    }

    return 0;
}

/* init mixer */
int aml_audio_mixer_init(struct aml_audio_mixer *mixer) {
    AM_LOGI("enter");
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    int ret = 0;
    pthread_mutex_init(&mixer->lock, NULL);
    pthread_mutex_lock(&mixer->lock);

    /* use hardware mixer */
    if (AML_MIXER_TYPE_HW == mixer->mixer_type) {
        /* reserved hw mixer resource by jason because 3rd party might use alsa card directly
           default 0 means hw mixer is not reserved and can call open_hw_mixer_handle
        */
        if (!aml_audio_config_parser()) {
            if (!!aml_get_jason_int_value("hw_mixer_reserved", 0)) {
                AM_LOGE("jason define hw mixer has been reserved for 3rd party");
                return -1;
            }
        }

        /* open hw mixer pcm handle */
        if (open_hw_mixer_handle(mixer)) {
            AM_LOGE("open_hw_mixer_handle error");
            return -1;
        }

        /* init resample config */
        uint32_t orig_sample_rate = mixer->sub_data.orig_cfg.sampleRate;
        uint32_t req_sample_rate = mixer->sub_data.mixer_pcm_config.rate;
        if (orig_sample_rate != req_sample_rate) {
            mixer->resample_config.aformat   = mixer->sub_data.orig_cfg.format;
            mixer->resample_config.channels  = mixer->sub_data.mixer_pcm_config.channels; // do channel adjust first
            mixer->resample_config.input_sr  = orig_sample_rate;
            mixer->resample_config.output_sr = req_sample_rate;
            AM_LOGI("init resampler from in-samplerate(%d) to out-samplerate(%d) channels(%d) format(%d)\n",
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
    } else {
        // todo
    }

    /* init config */
    mixer->conversion_buffer = NULL;
    mixer->conversion_buffer_size = 0;

    pthread_mutex_unlock(&mixer->lock);

    AM_LOGI("success and exit");
    return ret;
}

/* deinit mixer */
int aml_audio_mixer_deinit(struct aml_audio_mixer *mixer)
{
    AM_LOGI("enter");
    if (!mixer) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    pthread_mutex_lock(&mixer->lock);

    if (AML_MIXER_TYPE_HW == mixer->mixer_type) {
        /* close hw_mixer pcm handle */
        close_hw_mixer_handle(mixer);
    }

    /* deinit config */
    aml_audio_free(mixer->conversion_buffer);
    mixer->conversion_buffer = NULL;
    mixer->conversion_buffer_size = 0;
    mixer->mixer_type = AML_MIXER_TYPE_NONE;
    memset(&mixer->main_data, 0, sizeof(mixer->main_data));
    memset(&mixer->sub_data, 0, sizeof(mixer->sub_data));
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

/* sub stream write */
int aml_audio_mixer_write(struct aml_audio_mixer *mixer, void *buffer, unsigned int bytes)
{
    //AM_LOGI("enter");
    if (!mixer || !buffer || 0 == bytes) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    pthread_mutex_lock(&mixer->lock);

    int ret = -1;
    if (AML_MIXER_TYPE_HW == mixer->mixer_type) {
        ret = audio_process_write_hw_mixer(mixer, buffer, bytes);
    } else {
        // todo
    }

    pthread_mutex_unlock(&mixer->lock);

    return ret;
}

/* main stream mix with sub stream  */
int aml_audio_mixer_mixing(struct aml_audio_mixer *mixer, void *buffer, unsigned int bytes)
{
    AM_LOGI("enter");
    if (!mixer || !buffer || 0 == bytes) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }

    if (AML_MIXER_TYPE_HW == mixer->mixer_type) {
        // do nothing
    } else {
        // todo
    }

    return 0;
}

/* config for mixer */
int aml_audio_mixer_config(struct aml_audio_mixer *mixer, aml_mixer_cfg_type_t cfg_type, void* value)
{
    AM_LOGI("enter");
    if (!mixer || !value) {
        AM_LOGE("invalid parameter");
        return -EINVAL;
    }
    pthread_mutex_lock(&mixer->lock);

    int ret = -1;
    switch (cfg_type) {
        case AML_MIXER_CFG_TYPE_VOLUME_SET:
            /* volume coefficient converted by exp(dB * ln(10) / 20) */
            ret = set_hw_mixer_volume(mixer, (float *)value);
            break;
        default:
            //add open function for other input type here
            AM_LOGE("cfg type not supported");
            ret = -EINVAL;
    }

    pthread_mutex_unlock(&mixer->lock);

    return ret;
}

/* reset mixer */
int aml_audio_mixer_reset(struct aml_audio_mixer *mixer)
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

