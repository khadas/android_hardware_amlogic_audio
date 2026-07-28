/*
 * Copyright (C) 2018 The Android Open Source Project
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

#define LOG_TAG "audio_hw_hal_port"

#include <errno.h>
#include <stdlib.h>
#include <cutils/log.h>
#include <linux/ioctl.h>
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>
#include <string.h>
#include <alsa_device_parser.h>

#include "audio_port.h"
#include "alsa_device_parser.h"
#include "aml_ringbuffer.h"
#include "audio_hw_utils.h"
#include "audio_hwsync.h"
#include "audio_hwsync_wrap.h"
#include "aml_malloc_debug.h"
#include "aml_dump_debug.h"
#include "aml_audio_spdifout.h"
#include "tv_patch_ctrl.h"
#include "aml_mmap_audio.h"
#include "amlAudioMixer.h"
#include "dolby_lib_api.h"
#include "tv_private_object.h"
#include "audio_hw_resource_mgr.h"
#include "aml_audio_device_manager.h"
#include "aml_hwmixer_manager.h"
#include "aml_audio_command_worker.h"
#include "audio_post_process.h"
#include "aml_audio_ai_core.h"
#include "aml_volume_ease.h"
#include "device_proxy/channel_layout.h"
#include "device_proxy/alsa_proxy_manager.h"
#include "aml_audio_output.h"
#include "aml_audio_profile.h"
#include <audio_utils/primitives.h>

#ifdef ENABLE_AEC_APP
#include "audio_aec.h"
#endif

#define BUFF_CNT                    (4)
#define SYS_BUFF_CNT                (5)
#define DIRECT_BUFF_CNT             (8)
#define MMAP_BUFF_CNT               (8) /* Sometimes the time interval between BT stack writes is 40ms. */

#define DUMP_INPUT_PORT_READ        0x0100
#define DUMP_INPUT_PORT_WRITE       0x0200
#define DUMP_OUTPUT_PORT_WRITE      0x0400
#define DUMP_OUTPUT_PORT_PROCESS    0x0800

//function declaration
static ssize_t output_port_write_alsa(output_port *port, void *buffer, int bytes);

static int get_port_dump_enable(int dump_type) {
    int value = 0;
    value = get_debug_value(AML_DUMP_AUDIOHAL_SUBMIXING);
    return (value & dump_type);
}

input_port *aml_get_inport(void *dev)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    input_port *port = NULL;
    if (adev && adev->mixerData) {
        struct amlAudioMixer *audio_mixer = adev->mixerData;
        pthread_mutex_lock(&audio_mixer->inport_lock);
        int port_count = get_mixer_inport_count(audio_mixer);
        for (int i = 0; i < port_count; i++) {
             input_port *in_port = audio_mixer->in_ports[i];
             if (in_port && in_port->enInPortType == AML_MIXER_INPUT_PORT_PCM_DIRECT) {
                 port = in_port;
                 break;
             }
        }
        pthread_mutex_unlock(&audio_mixer->inport_lock);
    }
    return port;
}

void aml_reset_inport_buf(void *adev)
{
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev;

    if (aml_dev && aml_dev->mixerData) {
        struct amlAudioMixer *audio_mixer = aml_dev->mixerData;
        pthread_mutex_lock(&audio_mixer->inport_lock);
        int port_count = get_mixer_inport_count(audio_mixer);
        for (int i = 0; i < port_count; i++) {
             input_port *in_port = audio_mixer->in_ports[i];
             if (in_port && in_port->r_buf)
                 ring_buffer_reset(in_port->r_buf);
        }
        pthread_mutex_unlock(&audio_mixer->inport_lock);
    }
}

output_port *aml_get_outport(void *dev)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    output_port *port = NULL;
    if (adev && adev->mixerData) {
        struct amlAudioMixer *audio_mixer = adev->mixerData;
        if (audio_mixer->out_ports[audio_mixer->cur_output_port_type]) {
            port = audio_mixer->out_ports[audio_mixer->cur_output_port_type];
        } else {
            AM_LOGE("%s() Error, Failed to get output port, return!", __func__);
        }
    }
    return port;
}

static ssize_t input_port_write(input_port *port, const void *buffer, int bytes)
{
    unsigned char *data = (unsigned char *)buffer;
    int written = 0;

    written = ring_buffer_write(port->r_buf, data, bytes, UNCOVER_WRITE);
    if (get_port_dump_enable(DUMP_INPUT_PORT_WRITE)) {
        if (port->enInPortType == AML_MIXER_INPUT_PORT_PCM_SYSTEM)
            aml_dump_audio_bitstreams("/data/vendor/audiohal/inportSys.raw", buffer, written);
        else if (port->enInPortType == AML_MIXER_INPUT_PORT_PCM_DIRECT)
            aml_dump_audio_bitstreams("/data/vendor/audiohal/inportDirect.raw", buffer, written);
    }

    AM_LOGV("written %d", written);
    return written;
}

static ssize_t input_port_read(input_port *port, void *buffer, int bytes)
{
    int read = 0;
    read = ring_buffer_read(port->r_buf, buffer, bytes);
    if (read > 0)
        port->consumed_bytes += read;

    return read;
}

int inport_buffer_level(input_port *port)
{
    return get_buffer_read_space(port->r_buf);
}

int get_inport_avail_size(input_port *port)
{
    return get_buffer_read_space(port->r_buf);
}

bool is_direct_flags(audio_output_flags_t flags) {
    return flags & (AUDIO_OUTPUT_FLAG_DIRECT | AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD);
}

uint32_t inport_get_latency_frames(input_port *port) {
    int frame_size = port->cfg.frame_size;
    uint32_t latency_frames = inport_buffer_level(port) / frame_size;
    return latency_frames;
}

aml_mixer_input_port_type_e get_input_port_type(struct audio_config *config,
        audio_output_flags_t flags)
{
    int channel_cnt = 2;
    aml_mixer_input_port_type_e enPortType = AML_MIXER_INPUT_PORT_PCM_DIRECT;

    channel_cnt = audio_channel_count_from_out_mask(config->channel_mask);
    switch (config->format) {
        case AUDIO_FORMAT_DEFAULT:
        case AUDIO_FORMAT_PCM_16_BIT:
        case AUDIO_FORMAT_PCM_32_BIT:
            //if (config->sample_rate == 48000) {
            if (1) {
                AM_LOGI("samplerate:%d, flags:0x%x, channel_cnt:%d", config->sample_rate, flags, channel_cnt);
                // FIXME: remove channel check when PCM_SYSTEM_SOUND supports multi-channel
                if (AUDIO_OUTPUT_FLAG_MMAP_NOIRQ & flags) {
                    enPortType = AML_MIXER_INPUT_PORT_PCM_MMAP;
                } else if (is_direct_flags(flags) || channel_cnt > 2) {
                    enPortType = AML_MIXER_INPUT_PORT_PCM_DIRECT;
                } else {
                    enPortType = AML_MIXER_INPUT_PORT_PCM_SYSTEM;
                }
                break;
            }
        case AUDIO_FORMAT_AC3:
        case AUDIO_FORMAT_E_AC3:
            //port_index = MIXER_INPUT_PORT_BITSTREAM_RAW;
            //break;
        default:
            AM_LOGE("stream not supported for mFormat:%#x", config->format);
    }

    return enPortType;
}

void inport_reset(input_port *port)
{
    AM_LOGD("");
    port->port_status = STOPPED;
    //port->is_hwsync = false;
    port->data_valid = 0;
    port->bytes_to_insert = 0;
    port->bytes_to_skip = 0;
    port->consumed_bytes = 0;
    port->initial_frames = 0;
    port->mix_consumed_frames = 0;
    port->presentation_frames = 0;
    port->s64_negative_frames = 0;
    port->padding_frames = 0;
    port->pts_valid = false;
    port->first_read = true;
}

int send_inport_message(input_port *port, PORT_MSG msg)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");

    port_message *p_msg = aml_audio_calloc(1, sizeof(port_message));
    R_CHECK_POINTER_LEGAL(-ENOMEM, p_msg, "no memory, size:%zu", sizeof(port_message));

    p_msg->msg_what = msg;
    pthread_mutex_lock(&port->msg_lock);
    list_add_tail(&port->msg_list, &p_msg->list);
    pthread_mutex_unlock(&port->msg_lock);
    return 0;
}

int send_outport_message(output_port *port, PORT_MSG msg, void *info, int info_len)
{
    port_message *p_msg = aml_audio_calloc(1, sizeof(port_message) + info_len);
    R_CHECK_POINTER_LEGAL(-ENOMEM, p_msg, "no memory, size:%zu", sizeof(port_message));

    p_msg->msg_what = msg;
    if (info_len > 0) {
        p_msg->info_length = info_len;
        memcpy(p_msg->info, info, info_len);
        //ALOGD("", p_msg->info);
    }
    pthread_mutex_lock(&port->msg_lock);
    list_add_tail(&port->msg_list, &p_msg->list);
    pthread_mutex_unlock(&port->msg_lock);

    return 0;
}

const char *str_port_msg[MSG_CNT] = {
    "MSG_PAUSE",
    "MSG_FLUSH",
    "MSG_RESUME",
    "MSG_SINK_GAIN",
    "MSG_EQ_DATA",
    "MSG_SRC_GAIN",
    "MSG_EFFECT"
};

const char *port_msg_to_str(PORT_MSG msg)
{
    return str_port_msg[msg];
}

port_message *get_inport_message(input_port *port)
{
    port_message *p_msg = NULL;
    struct listnode *item = NULL;

    pthread_mutex_lock(&port->msg_lock);
    if (!list_empty(&port->msg_list)) {
        item = list_head(&port->msg_list);
        p_msg = node_to_item(item, port_message, list);
        AM_LOGI("msg: %s", port_msg_to_str(p_msg->msg_what));
    }
    pthread_mutex_unlock(&port->msg_lock);
    return p_msg;
}

int remove_inport_message(input_port *port, port_message *p_msg)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    R_CHECK_POINTER_LEGAL(-EINVAL, p_msg, "");
    pthread_mutex_lock(&port->msg_lock);
    list_remove(&p_msg->list);
    pthread_mutex_unlock(&port->msg_lock);
    aml_audio_free(p_msg);

    return 0;
}

int remove_all_inport_messages(input_port *port)
{
    port_message *p_msg = NULL;
    struct listnode *node = NULL, *n = NULL;
    pthread_mutex_lock(&port->msg_lock);
    list_for_each_safe(node, n, &port->msg_list) {
        p_msg = node_to_item(node, port_message, list);
        AM_LOGI("msg what %s", port_msg_to_str(p_msg->msg_what));
        if (p_msg->msg_what == MSG_PAUSE)
            aml_hwsync_wrap_set_pause(NULL);
        list_remove(&p_msg->list);
        aml_audio_free(p_msg);
    }
    pthread_mutex_unlock(&port->msg_lock);
    return 0;
}

port_message *get_outport_message(output_port *port)
{
    port_message *p_msg = NULL;
    struct listnode *item = NULL;

    pthread_mutex_lock(&port->msg_lock);
    if (!list_empty(&port->msg_list)) {
        item = list_head(&port->msg_list);
        p_msg = node_to_item(item, port_message, list);
        AM_LOGI("msg: %s", port_msg_to_str(p_msg->msg_what));
    }
    pthread_mutex_unlock(&port->msg_lock);
    return p_msg;
}

int remove_outport_message(output_port *port, port_message *p_msg)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    R_CHECK_POINTER_LEGAL(-EINVAL, p_msg, "");
    pthread_mutex_lock(&port->msg_lock);
    list_remove(&p_msg->list);
    pthread_mutex_unlock(&port->msg_lock);
    aml_audio_free(p_msg);

    return 0;
}

int remove_all_outport_messages(output_port *port)
{
    port_message *p_msg = NULL;
    struct listnode *node = NULL, *n = NULL;
    pthread_mutex_lock(&port->msg_lock);
    list_for_each_safe(node, n, &port->msg_list) {
        p_msg = node_to_item(node, port_message, list);
        AM_LOGI("msg what %s", port_msg_to_str(p_msg->msg_what));
        if (p_msg->msg_what == MSG_PAUSE)
            aml_hwsync_wrap_set_pause(NULL);
        list_remove(&p_msg->list);
        aml_audio_free(p_msg);
    }
    pthread_mutex_unlock(&port->msg_lock);
    return 0;
}

int setPortConfig(struct audioCfg *cfg, struct audio_config *config)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, cfg, "");
    R_CHECK_POINTER_LEGAL(-EINVAL, config, "");
    AM_LOGD("+++ch mask = %#x, fmt %#x, samplerate %d",
        config->channel_mask, config->format, config->sample_rate);
    if (config->channel_mask == 0)
        config->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    if (config->format == 0)
        config->format = AUDIO_FORMAT_PCM_16_BIT;

    cfg->channelMask = config->channel_mask;
    cfg->channelCnt = audio_channel_count_from_out_mask(config->channel_mask);
    cfg->format = config->format;
    cfg->sampleRate = config->sample_rate;
    cfg->frame_size = cfg->channelCnt * audio_bytes_per_sample(config->format);
    return 0;
}

/* padding buf with zero to avoid underrun of audioflinger */
static int inport_padding_zero(input_port *port, size_t bytes)
{
    char *feed_mem = NULL;
    AM_LOGI("padding size %zu 0s to inport %d", bytes, port->enInPortType);
    feed_mem = aml_audio_calloc(1, bytes);
    R_CHECK_POINTER_LEGAL(-ENOMEM, feed_mem, "no memory, size:%zu", bytes);
    input_port_write(port, feed_mem, bytes);
    port->padding_frames = bytes / port->cfg.frame_size;
    aml_audio_free(feed_mem);
    return 0;
}

int set_inport_padding_size(input_port *port, size_t bytes)
{
    port->padding_frames = bytes / port->cfg.frame_size;
    return 0;
}

static ssize_t ui_audio_inport_write(input_port *port, const void *buffer __unused, int bytes __unused)
{
    int ret = 0;
    struct audioCfg new_cfg = {0};
    int process_bytes = 0;
    int write_size_frame = 0;
    int buffer_burst_num = 0;
    void *mmap_audio_manager = NULL;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    R_CHECK_POINTER_LEGAL(0, port, "");
    R_CHECK_POINTER_LEGAL(0, adev, "");
    mmap_audio_manager = adev->mmap_audio_manager;
    if (mmap_audio_writer_should_standby(mmap_audio_manager)) {
        AM_LOGV("ui audio is inactive");
        port->port_status = PAUSED;
        return 0;
    } else {
        port->port_status = ACTIVE;
    }

    mmap_audio_get_burst_info(mmap_audio_manager, &write_size_frame, &buffer_burst_num);
    if (write_size_frame != port->data_buf_frame_cnt) {
        AM_LOGE("write_frame don't match inport(%d %zu)", write_size_frame, port->data_buf_frame_cnt);
        return 0;
    }

    if (mmap_audio_prepare_merge(mmap_audio_manager, &new_cfg) != 0) {
        AM_LOGE("mmap_audio_prepare_merge fail");
        return 0;
    }
    if (memcmp(&port->cfg, &new_cfg, sizeof(new_cfg))) {
        AM_LOGI("channelMask update 0x%x -> 0x%x", port->cfg.channelMask, new_cfg.channelMask);
        memcpy(&port->cfg, &new_cfg, sizeof(new_cfg));
        ring_buffer_clear(port->r_buf);
    }

    mmap_audio_process_data(mmap_audio_manager, port->data_buf_frame_cnt);
    process_bytes = mmap_audio_merge_data_to_rbuffer(mmap_audio_manager, &port->cfg, port->r_buf);
    if (process_bytes > 0) {
        port->consumed_bytes += process_bytes;
    }
    return process_bytes;
}


static int ui_audio_inport_get_avail_size(input_port *port)
{
    int ret = 0;
    size_t req_buf_bytes = 0;
    struct audioCfg new_cfg = {0};
    void *bufptr = NULL;
    size_t buflen = 0;
    int write_size_frame = 0;
    int buffer_burst_num = 0;
    void *mmap_audio_manager = NULL;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    R_CHECK_POINTER_LEGAL(-EINVAL, adev, "");
    mmap_audio_manager = adev->mmap_audio_manager;

    mmap_audio_get_burst_info(mmap_audio_manager, &write_size_frame, &buffer_burst_num);
    if (write_size_frame != port->data_buf_frame_cnt) {
        AM_LOGE("write_frame don't match inport(%d %zu)", write_size_frame, port->data_buf_frame_cnt);
        return 0;
    }

    // prepare for the data buffer
    req_buf_bytes = write_size_frame * port->cfg.frame_size;
    ret = aml_audio_check_and_realloc((void **)&port->data, &port->data_len_bytes, req_buf_bytes);
    if ((ret != 0) || (port->data == NULL)) {
        AM_LOGE("allocate data buf(%zu bytes) failed", req_buf_bytes);
        return 0;
    }

    return get_buffer_read_space(port->r_buf);
}

uint32_t ui_audio_inport_get_latency_frames(input_port *port) {
    return port->data_buf_frame_cnt;
}

static bool ui_audio_inport_is_active(input_port *port)
{
    void *mmap_audio_manager = NULL;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    R_CHECK_POINTER_LEGAL(false, port, "");
    R_CHECK_POINTER_LEGAL(false, adev, "");
    mmap_audio_manager = adev->mmap_audio_manager;
    if (mmap_audio_writer_should_standby(mmap_audio_manager)) {
        AM_LOGV("ui audio is inactive");
        port->port_status = PAUSED;
        return false;
    } else {
        port->port_status = ACTIVE;
    }
    return true;
}

static void mix_cfg_to_config(struct audio_config *config, const struct audioCfg* cfg)
{
    config->sample_rate = cfg->sampleRate;
    config->channel_mask = cfg->channelMask;
    config->format = cfg->format;
}

static void inport_reset_speed_info(input_port *in_port)
{
    port_speed_info *p_speed = &in_port->speed;
    memset(p_speed, 0, sizeof(*p_speed));
    p_speed->curr_speed = 1.0f;
    p_speed->next_speed = 1.0f;
    p_speed->speed_changed = false;
}

input_port *new_input_port(
        //aml_mixer_input_port_type_e port_index,
        //audio_format_t format//,
        size_t buf_frames,
        struct audioCfg *audCfg,
        audio_output_flags_t flags,
        float volume,
        bool direct_on,
        bool is_ui_audio)
{
    input_port *port = NULL;
    struct ring_buffer *ringbuf = NULL;
    aml_mixer_input_port_type_e enPortType;
    int channel_cnt = 2;
    char *data = NULL;
    int input_port_rbuf_size = 0;
    int thunk_size = 0;
    int ret = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    port = aml_audio_calloc(1, sizeof(input_port));
    if (port == NULL) {
        AM_LOGE("no memory");
        return NULL;
    }
    R_CHECK_POINTER_LEGAL(NULL, port, "no memory, size:%zu", sizeof(input_port));

    memcpy(&port->cfg, audCfg, sizeof(struct audioCfg));
    thunk_size = buf_frames * port->cfg.frame_size;
    AM_LOGD("buf_frames:%zu,frame_size:%d ==> thunk_size:%d", buf_frames, port->cfg.frame_size, thunk_size);
    data = aml_audio_calloc(1, thunk_size);
    if (!data) {
        AM_LOGE("no memory");
        goto err_data;
    }

    ringbuf = aml_audio_calloc(1, sizeof(struct ring_buffer));
    if (!ringbuf) {
        AM_LOGE("no memory");
        goto err_rbuf;
    }

    struct audio_config aConfig;
    mix_cfg_to_config(&aConfig, audCfg);
    enPortType = get_input_port_type(&aConfig, flags);
    if (is_ui_audio) {
        input_port_rbuf_size = thunk_size * 4;
    } else if (enPortType == AML_MIXER_INPUT_PORT_PCM_SYSTEM) {
        // system buffer larger than direct to cache more for mixing?
        input_port_rbuf_size = thunk_size * SYS_BUFF_CNT;
    } else if (AML_MIXER_INPUT_PORT_PCM_DIRECT == enPortType) {
        input_port_rbuf_size = thunk_size * DIRECT_BUFF_CNT;
    } else if (AML_MIXER_INPUT_PORT_PCM_MMAP == enPortType) {
        input_port_rbuf_size = thunk_size * MMAP_BUFF_CNT;
    } else {
        input_port_rbuf_size = thunk_size * BUFF_CNT;
    }

    AM_LOGD("inport:%s, buf:%d, direct:%d, format:%#x, rate:%d, ch:%d", mixerInputType2Str(enPortType),
            input_port_rbuf_size, direct_on, port->cfg.format, port->cfg.sampleRate, port->cfg.channelCnt);
    ret = ring_buffer_init(ringbuf, input_port_rbuf_size);
    if (ret) {
        AM_LOGE("init ring buffer fail, buffer_size = %d", input_port_rbuf_size);
        goto err_rbuf_init;
    }

    port->inport_start_threshold = 0;
    /* increase the input size to prevent underrun */
    if (enPortType == AML_MIXER_INPUT_PORT_PCM_MMAP) {
        port->inport_start_threshold = thunk_size * 2;
    } else if (AML_MIXER_INPUT_PORT_PCM_DIRECT == enPortType) {
        port->inport_start_threshold = input_port_rbuf_size * 3 / 4;
    }

    port->enInPortType = enPortType;
    //port->format = config->format;
    port->r_buf = ringbuf;
    port->data_valid = 0;
    port->data = data;
    port->data_buf_frame_cnt = buf_frames;
    port->data_len_bytes = thunk_size;
    port->buffer_len_ns = (int64_t)(input_port_rbuf_size / port->cfg.frame_size) * 1000000000LL / port->cfg.sampleRate;
    port->start_threshold_ns = (int64_t)(port->inport_start_threshold / port->cfg.frame_size) * 1000000000LL / port->cfg.sampleRate;
    if (is_ui_audio) {
        port->first_read = false;
        port->read = input_port_read;
        port->write = ui_audio_inport_write;
        port->rbuf_avail = ui_audio_inport_get_avail_size;
        port->get_latency_frames = ui_audio_inport_get_latency_frames;
        port->is_active = ui_audio_inport_is_active;
    } else {
        port->first_read = true;
        port->read = input_port_read;
        port->write = input_port_write;
        port->rbuf_avail = get_inport_avail_size;
        port->get_latency_frames = inport_get_latency_frames;
        port->is_active = NULL;
    }
    port->port_status = STOPPED;
    port->is_hwsync = false;
    port->consumed_bytes = 0;
    port->volume = volume;
    port->last_avail = 0;
    port->mute_flag = false;
    inport_reset_speed_info(port);
    list_init(&port->msg_list);
    //TODO
    //set_inport_hwsync(port);
    //if (port_index == AML_MIXER_INPUT_PORT_PCM_SYSTEM && !direct_on) {
    //if (port_index == AML_MIXER_INPUT_PORT_PCM_SYSTEM) {
    //    inport_padding_zero(port, rbuf_size);
    //}
    return port;

err_rbuf_init:
    aml_audio_free(ringbuf);
err_rbuf:
    aml_audio_free(data);
err_data:
    aml_audio_free(port);
    return NULL;
}

int free_input_port(input_port *port)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    remove_all_inport_messages(port);
    if (port->r_buf) {
        ring_buffer_release(port->r_buf);
        aml_audio_free(port->r_buf);
    }
    aml_audio_free(port->data);
    aml_audio_free(port);

    return 0;
}

int reset_input_port(input_port *port)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    inport_reset(port);
    inport_reset_speed_info(port);
    return ring_buffer_reset(port->r_buf);
}

int resize_input_port_buffer(input_port *port, uint buf_size)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    int ret = 0;
    if (port->data_len_bytes == buf_size) {
        return 0;
    }
    AM_LOGI("new size %d", buf_size);
    ring_buffer_release(port->r_buf);
    ret = ring_buffer_init(port->r_buf, buf_size * 4);
    if (ret) {
        AM_LOGE("init ring buffer fail, buffer_size = %d", buf_size * 4);
        ret = -ENOMEM;
        goto err_rbuf_init;
    }

    port->data = (char *)aml_audio_realloc(port->data, buf_size);
    if (!port->data) {
        AM_LOGE("no mem");
        ret = -ENOMEM;
        goto err_data;
    }
    port->data_len_bytes = buf_size;

    return 0;
err_data:
    ring_buffer_release(port->r_buf);
err_rbuf_init:
    return ret;
}

void set_inport_volume(input_port *port, float vol)
{
    AM_LOGD("volume %f", vol);
    port->volume = vol;
}

float get_inport_volume(input_port *port)
{
    return port->volume;
}

int set_port_notify_cbk(input_port *port,
        int (*on_notify_cbk)(void *data), void *data)
{
    port->on_notify_cbk = on_notify_cbk;
    port->notify_cbk_data = data;
    return 0;
}

int set_port_input_avail_cbk(input_port *port,
        int (*on_input_avail_cbk)(void *data), void *data)
{
    port->on_input_avail_cbk = on_input_avail_cbk;
    port->input_avail_cbk_data = data;
    return 0;
}

int set_port_meta_data_cbk(input_port *port,
        /*meta_data_cbk_t*/void *meta_data_cbk,
        void *data)
{
    if (false == port->is_hwsync) {
        AM_LOGE("can't set meta data callback");
        return -EINVAL;
    }
    port->meta_data_cbk = meta_data_cbk;
    port->meta_data_cbk_data = data;
    return 0;
}

int set_inport_state(input_port *port, port_state status)
{
    port->port_status = status;
    return 0;
}

int set_inport_start_threshold(input_port *port, int start_threshold)
{
    port->inport_start_threshold = start_threshold;
    if (port->cfg.frame_size > 0 && port->cfg.sampleRate > 0) {
        port->start_threshold_ns = (int64_t)(start_threshold / port->cfg.frame_size) * 1000000000LL / port->cfg.sampleRate;
    } else {
        port->start_threshold_ns = 0;
    }
    return 0;
}

port_state get_inport_state(input_port *port)
{
    return port->port_status;
}

size_t get_inport_consumed_size(input_port *port)
{
    return port->consumed_bytes;
}

static void process_outport_msg(output_port *out_port)
{
    port_message *msg = get_outport_message(out_port);
    if (msg) {
        AM_LOGI("msg: %s", port_msg_to_str(msg->msg_what));
        switch (msg->msg_what) {
        case MSG_SINK_GAIN: {
            memcpy(&out_port->sink_gain, msg->info, msg->info_length);
            ALOGD("%s(), sink_gain = %p", __func__, out_port->sink_gain);
            break;
        }
        case MSG_EQ_DATA: {
            memcpy(&out_port->eq_data, msg->info, msg->info_length);
            ALOGD("%s(), eq data = %p", __func__, out_port->eq_data);
            break;
        }
        case MSG_SRC_GAIN: {
            memcpy(&out_port->src_gain, msg->info, msg->info_length);
            ALOGD("%s(), src gain = %f", __func__, out_port->src_gain);
            break;
        }
        case MSG_EFFECT: {
            memcpy(&out_port->postprocess, msg->info, msg->info_length);
            ALOGD("%s() MSG_EFFECT postprocess->%p", __func__, out_port->postprocess);
            break;
        }
        default:
            AM_LOGE("msg:%d not support", msg->msg_what);
        }

        remove_outport_message(out_port, msg);
    }
}

static int output_port_start(output_port *port)
{
    if (port->pcm_handle) {
        AM_LOGW("port:%s already started", mixerOutputType2Str(port->enOutPortType));
        return 0;
    }
    struct audioCfg cfg = port->cfg;
    struct pcm_config pcm_cfg;
    int card = port->cfg.card;
    int device = port->cfg.device;
    struct pcm *pcm = NULL;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    struct tv_private_object *tv_obj = get_tv_object(adev);

    memset(&pcm_cfg, 0, sizeof(struct pcm_config));
    if (cfg.is_tv) {
        if (adev->board_config.config_alsa_output_ch > 0) {
            cfg.channelCnt = adev->board_config.config_alsa_output_ch;
        } else {
            cfg.channelCnt = 8;
        }
        cfg.format = AUDIO_FORMAT_PCM_32_BIT;
    }
    pcm_cfg.channels = cfg.channelCnt;
    pcm_cfg.rate = cfg.sampleRate;
    pcm_cfg.period_size = DEFAULT_PLAYBACK_PERIOD_SIZE;
    pcm_cfg.period_count = DEFAULT_PLAYBACK_PERIOD_CNT;
    pcm_cfg.start_threshold = pcm_cfg.period_size * pcm_cfg.period_count / 2;

    port->alsa_buffer_frames = pcm_cfg.period_size * pcm_cfg.period_count;
    //pcm_cfg.stop_threshold = pcm_cfg.period_size * pcm_cfg.period_count - 128;
    //pcm_cfg.silence_threshold = pcm_cfg.stop_threshold;
    pcm_cfg.silence_size = LONG_MAX;

    if (cfg.format == AUDIO_FORMAT_PCM_16_BIT)
        pcm_cfg.format = PCM_FORMAT_S16_LE;
    else if (cfg.format == AUDIO_FORMAT_PCM_32_BIT)
        pcm_cfg.format = PCM_FORMAT_S32_LE;
    else {
        ALOGE("%s(), unsupport", __func__);
        pcm_cfg.format = PCM_FORMAT_S16_LE;
    }
    ALOGI("%s(), open ALSA hw:%d,%d, channels:%d, format:%d",
            __func__, card, device, pcm_cfg.channels, pcm_cfg.format);
    pcm = pcm_open(card, device, PCM_OUT | PCM_MONOTONIC | PCM_MMAP, &pcm_cfg);
    if (!pcm) {
        ALOGE("%s, pcm %p open failed \n", __func__, pcm);
        return -EINVAL;
    } else if (!pcm_is_ready(pcm)) {
        ALOGE("%s, pcm %p open [ready %d] failed: %s", __func__, pcm, pcm_is_ready(pcm), pcm_get_error(pcm));
        pcm_close(pcm);
        return -EINVAL;
    }
    port->pcm_handle = pcm;
    port->port_status = ACTIVE;
    return 0;
}

static int output_port_standby(output_port *port)
{
    AM_LOGI("pcm_handle:%p",  port->pcm_handle);
    pthread_mutex_lock(&port->lock);
    struct pcm *pcm = port->pcm_handle;
    if (pcm) {
        pcm_close(pcm);
        pcm = NULL;
        port->pcm_handle = NULL;
        port->port_status = STOPPED;
    }
    pthread_mutex_unlock(&port->lock);
    return 0;
}

int outport_stop_pcm(output_port *port)
{
    if (port == NULL)
        return -EINVAL;

    if (port->port_status == ACTIVE && port->pcm_handle) {
        pcm_stop(port->pcm_handle);
    }
    return 0;
}

static int output_port_close_alsa(output_port *port)
{
    AM_LOGI("pcm_handle:%p",  port->pcm_handle);

    pthread_mutex_lock(&port->lock);
    struct pcm *pcm = port->pcm_handle;
    if (pcm) {
        pcm_close(pcm);
        port->pcm_handle = NULL;
        port->port_status = STOPPED;
    }
    pthread_mutex_unlock(&port->lock);
    return 0;
}

int outport_set_dummy(output_port *port, bool en)
{
    port->dummy = en;
    return 0;
}

#define STEREO_16BIT_TO_8CH_32BIT   8
#define STEREO_16BIT_TO_8CH_16BIT   4
#define STEREO_32BIT_TO_8CH_32BIT   4
#define STEREO_16BIT_TO_2CH_32BIT   2

static ssize_t audio_port_processing_multich_pcm(struct aml_audio_device *adev,
                                const void *buffer,
                                size_t in_bytes,
                                audio_data_info_t *in_data_info,
                                void **output_buffer,
                                size_t *output_buffer_bytes,
                                audio_data_info_t *out_data_info)
{
    int ret;
    uint32_t latency_frames = 0;
    uint64_t total_frame = 0;

    int nchannels = audio_channel_count_from_out_mask(in_data_info->channel_mask);
    int in_bytes_per_sample = audio_bytes_per_sample(in_data_info->audio_format);
    int in_frame_size = nchannels * in_bytes_per_sample;
    audio_format_t input_format = in_data_info->audio_format;
    audio_format_t output_format = input_format;
    int out_bytes_per_sample = audio_bytes_per_sample(output_format);
    int frames = in_bytes / in_frame_size;
    size_t buffer_need_size = frames * out_bytes_per_sample * nchannels;
    size_t out_bytes = buffer_need_size;
    struct ch_remap_info *remap_info = &adev->remap_info;
    int alsa_ch = 8;

    int enable_dump = get_debug_value(AML_DUMP_AUDIOHAL_TV);
    if (adev->debug_flag) {
        AM_LOGD("size %zu,format:%#x,ch:%d,frames:%d, alsa_ch:%d\n", in_bytes, input_format, nchannels, frames, alsa_ch);
    }

    if (in_data_info->audio_format != AUDIO_FORMAT_PCM_16_BIT && in_data_info->audio_format != AUDIO_FORMAT_PCM_32_BIT) {
        AM_LOGE("unsupported input format: %#x", in_data_info->audio_format);
        return -EINVAL;
    }

    if (enable_dump) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_mixer_out_spk.pcm", buffer, in_bytes);
    }

    ret = aml_audio_check_and_realloc((void **)&adev->out_32_buf, &adev->out_32_buf_size, out_bytes);
    R_CHECK_RET(ret, "alloc out_32_buf size:%zu fail", out_bytes);

    float gain_speaker = 1.0;

    if (is_bootvideo_running()) {
        gain_speaker = BOOT_VIDEO_FIXED_VOLUME;
    }
    if (input_format == AUDIO_FORMAT_PCM_32_BIT) {
        apply_volume(gain_speaker, (int32_t *)buffer, sizeof(uint32_t), in_bytes);
        memcpy(adev->out_32_buf, buffer, in_bytes);
    } else if (input_format == AUDIO_FORMAT_PCM_16_BIT) {
        apply_volume_16to32(gain_speaker, (int16_t *)buffer, adev->out_32_buf, in_bytes);
    }
    if (enable_dump) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_mixer_out_spk-volume-32bit.pcm", adev->out_32_buf, out_bytes);
    }
    /* nchannels 32 bit --> 8 channel 32 bit mapping */
    ret = aml_audio_check_and_realloc((void **)&adev->tmp_buffer_8ch, &adev->tmp_buffer_8ch_size,
            frames * out_bytes_per_sample * alsa_ch);
    R_CHECK_RET(ret, "alloc tmp_buffer_8ch size:%d fail", (int)(frames * out_bytes_per_sample * alsa_ch));

    //special routing code
    check_update_remap_info(remap_info, nchannels, alsa_ch);
    channel_remap_process(adev->tmp_buffer_8ch, alsa_ch, adev->out_32_buf, nchannels, remap_info->remap_table, out_bytes_per_sample, frames);
    *output_buffer = adev->tmp_buffer_8ch;
    *output_buffer_bytes = frames * out_bytes_per_sample * alsa_ch; /* from nchannels 32 bit to 8 ch 32 bit */
    out_data_info->audio_format = output_format;
    out_data_info->channel_mask = audio_channel_out_mask_from_count(alsa_ch);

    if (enable_dump) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_mixer_out_8_spk.pcm", adev->tmp_buffer_8ch, frames * 4 * alsa_ch);
    }

    return 0;
}

static ssize_t audio_port_post_data_process(struct aml_audio_device *adev,
                                const void *buffer,
                                size_t in_bytes,
                                audio_data_info_t *in_data_info,
                                void **output_buffer,
                                size_t *output_buffer_bytes,
                                audio_data_info_t *out_data_info)
{
    size_t buffer_need_size = in_bytes + EFFECT_PROCESS_BLOCK_SIZE;
    int ch = audio_channel_count_from_out_mask(in_data_info->channel_mask);
    int bytes_per_sample = audio_bytes_per_sample(in_data_info->audio_format);
    int source_frame_size = (ch * bytes_per_sample);
    int source_frames = in_bytes / source_frame_size;
    const void *processingBuffer = buffer;
    int processingBytes = in_bytes;
    int ret;

    if (is_TV(adev)) {
        AmlEffectBufferInfo sourceBufferInfo = {
            .format = in_data_info->audio_format,
            .channels = audio_channel_count_from_out_mask(in_data_info->channel_mask),
            .channelMask = in_data_info->channel_mask,
            .sampleRate = 48000,
            .frameCount = source_frames,
            .frameSize = source_frame_size,
            .sourceType = in_data_info->srcFrom,
        };
        AmlEffectBufferInfo outBufferInfo = sourceBufferInfo;
        ret = aml_audio_check_and_realloc((void **)&adev->out_32_buf, &adev->out_32_buf_size, buffer_need_size);
        R_CHECK_RET(ret, "alloc out_32_buf size:%zu fail", buffer_need_size);
        if (in_data_info->audio_format == AUDIO_FORMAT_PCM_16_BIT)
            memcpy_to_i32_from_i16((int32_t *)adev->out_32_buf, (int16_t *)buffer, source_frames * ch);
        else if (in_data_info->audio_format == AUDIO_FORMAT_PCM_32_BIT) {
            memcpy(adev->out_32_buf, buffer, in_bytes);
        } else {
            AM_LOGD("Unsupport PCM format:0x%x", in_data_info->audio_format);
        }

        if (adev->board_config.ai_audio_config == 1) {
            ret = aml_ai_audio_process(source_frames, ch, in_data_info->audio_format, in_data_info->channel_mask, (void *)adev->out_32_buf);
            if (ret < 0) {
                AM_LOGE("aml_ai_audio_process failed");
            }
        }

        float gain_speaker = 1.0;
        gain_speaker *= aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
        gain_speaker *= adev->eq_data.p_gain.speaker * adev->sink_gain[OUTPORT_SPEAKER];

        AML_AUDIO_PROFILE_START(aml_audio_post_process);
        ret = aml_audio_post_process(&adev->native_postprocess, adev->out_32_buf, source_frames, gain_speaker, OUTPORT_SPEAKER, &sourceBufferInfo, &outBufferInfo);
        AML_AUDIO_PROFILE_STOP(aml_audio_post_process);

        processingBuffer = adev->out_32_buf;
        processingBytes = outBufferInfo.frameSize * outBufferInfo.frameCount;

        in_data_info->channel_mask = outBufferInfo.channelMask;
    }

    audio_port_processing_multich_pcm(adev, processingBuffer, (size_t)processingBytes, in_data_info, output_buffer, output_buffer_bytes, out_data_info);

    return 0;
}

/* 1.output multi-channel speaker 8ch; 2. output headphone 2ch and spdif 2ch by proxy*/
static ssize_t output_port_post_multi_process(output_port *port, void *buffer, int bytes) {
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    void *sink_buffer = buffer;
    int sink_bytes = bytes;
    struct audioCfg *src_cfg = &port->src_cfg;
    struct audioCfg *target_cfg = &port->cfg;
    int samples = bytes / audio_bytes_per_sample(src_cfg->format);
    int frames = samples / src_cfg->channelCnt;
    void *output_buffer = NULL;

    audio_data_info_t in_data_info = { 0 };
    in_data_info.audio_format = src_cfg->format;
    in_data_info.channel_mask = src_cfg->channelMask;
    in_data_info.sample_rate = src_cfg->sampleRate;
    in_data_info.target_audio_device_out = AUDIO_DEVICE_OUT_SPEAKER;

    /*headphone|spdif output by alsa proxy*/
    audio_data_info_t out_data_info = { 0 };
    out_data_info.audio_format = target_cfg->format;
    out_data_info.channel_mask = target_cfg->channelMask;
    out_data_info.sample_rate = target_cfg->sampleRate;
    out_data_info.target_audio_device_out = AUDIO_DEVICE_OUT_WIRED_HEADPHONE;
    if (adev->proxy_restart_flag) {
        int ret = alsa_proxy_stop(&out_data_info);
        if (ret == 0)
            adev->proxy_restart_flag = false;
    }
    if (get_debug_value(AML_DUMP_AUDIOHAL_TV) || get_port_dump_enable(DUMP_OUTPUT_PORT_PROCESS)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_port_post_spk_first_in.raw", buffer, bytes);
    }

    /* headphone + spdif/arc pcm output */
    /* free alsa card if bt_sco exists */
    if (aml_audio_device_contains_out_sco(adev->cur_out_devices)) {
        alsa_proxy_close(&out_data_info); // only free once internal
    } else {
        /* write data to hp+spdif/arc */
        sink_device_volume_config(adev, &out_data_info);
        alsa_proxy_write(buffer, bytes, &out_data_info);
    }

    /*speaker 8ch multi pcm output*/
    size_t multi_pcm_out_buf_bytes = 0;
    audio_data_info_t multi_pcm_out_data_info = { 0 };
    multi_pcm_out_data_info.audio_format = target_cfg->format;
    multi_pcm_out_data_info.channel_mask = target_cfg->channelMask;
    multi_pcm_out_data_info.sample_rate = target_cfg->sampleRate;
    multi_pcm_out_data_info.target_audio_device_out = AUDIO_DEVICE_OUT_SPEAKER;

    audio_port_post_data_process(adev, sink_buffer, (size_t)sink_bytes, &in_data_info, &output_buffer, &multi_pcm_out_buf_bytes, &multi_pcm_out_data_info);
    memcpy(port->processed_buf, output_buffer, multi_pcm_out_buf_bytes);
    port->processed_bytes = frames * audio_bytes_per_sample(src_cfg->format) * 8;

    if (get_debug_value(AML_DUMP_AUDIOHAL_TV) || get_port_dump_enable(DUMP_OUTPUT_PORT_PROCESS)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_port_post_spk_multi_processed.raw", output_buffer, multi_pcm_out_buf_bytes);
    }

    return 0;
}

/* output multi-channel 8ch, contain speaker 2ch, headphone 2ch, spdif 2ch, other 2ch */
static ssize_t output_port_post_process(output_port *port, void *buffer, int bytes)
{
    struct audioCfg *src_cfg = &port->src_cfg;
    struct audioCfg *target_cfg = &port->cfg;
    int samples = bytes / audio_bytes_per_sample(src_cfg->format);
    int frames = samples / src_cfg->channelCnt;
    //TBD: All processing within this API is performed for 2 channels input buffer
    // if multi-channel support is required, you need to recalculate the values of src_frame_size
    size_t src_frame_size = audio_bytes_per_sample(src_cfg->format) * 2/*channel*/;
    int dest_sample_size = audio_bytes_per_sample(target_cfg->format);
    size_t buffer_need_size = bytes + EFFECT_PROCESS_BLOCK_SIZE;
    const int out_channels = 8;
    void *out_buffer = port->processed_buf;
    float vol = 1.0;
    int ret;
    int i = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    struct aml_stream_out *dts_active_stream = NULL;
    bool need_ease = false;
    enum OUT_PORT output_port = OUTPORT_SPEAKER;
    float speaker_vol = 1.0;
    bool is_dtsx_with_ai = false;

    if (adev->active_outputs[STREAM_RAW_DIRECT]) {
        dts_active_stream = adev->active_outputs[STREAM_RAW_DIRECT];
    } else if (adev->active_outputs[STREAM_RAW_HWSYNC]) {
        dts_active_stream = adev->active_outputs[STREAM_RAW_HWSYNC];
    }

    if (dts_active_stream && !is_dts_format(dts_active_stream->hal_internal_format)) {
        dts_active_stream = NULL;
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_TV) || get_port_dump_enable(DUMP_OUTPUT_PORT_PROCESS)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/port_before_postprocess.raw", buffer, bytes);
    }

    if (adev->board_config.ai_audio_config == 1) {
        ret = aml_ai_audio_process(frames, src_cfg->channelCnt, src_cfg->format, src_cfg->channelMask, buffer);
        if (ret < 0) {
            AM_LOGE("aml_ai_audio_process failed");
        }
        is_dtsx_with_ai = aml_ai_audio_get_enable(AML_AI_TYPE_LOUDNESS) ||
                          aml_ai_audio_get_enable(AML_AI_TYPE_ENHANCEMENT) ||
                          aml_ai_audio_get_enable(AML_AI_TYPE_VOCAL_ISOLATE);
    }

    for (int dev = AML_AUDIO_OUT_DEV_TYPE_SPEAKER; dev < AML_AUDIO_OUT_DEV_TYPE_BUTT; dev++) {
        ret = aml_audio_check_and_realloc((void **)&port->vol_buf, &port->vol_buf_size, buffer_need_size);
        R_CHECK_RET(ret, "alloc vol_buf size:%d fail", bytes);
        void *vol_buf = port->vol_buf;

        memcpy(vol_buf, buffer, bytes);
        apply_volume(port->src_gain, vol_buf, audio_bytes_per_sample(src_cfg->format), bytes);
        vol = 1.0;

        /* When the dts format uses DTS:X to decode and output pcm and output it through arc/spdif,
         * it is necessary to use data that has not been processed by DTS:X LnD.
         * FIXME: The data here is not mixed with data from other ports, such as system sound.
         */
        if (adev->dts_x.status && adev->dts_lib_type == eDTSXLib && dts_active_stream && dev == AML_AUDIO_OUT_DEV_TYPE_SPDIF && is_dtsx_with_ai == false) {
            dtsx_dec_t *p_dtsx = (dtsx_dec_t *)(dts_active_stream->aml_dec);
            if (p_dtsx && get_buffer_read_space(&p_dtsx->spdif_ring_buffer) >= (int)bytes) {
                ring_buffer_read(&p_dtsx->spdif_ring_buffer, vol_buf, bytes);
            }
        }

        if (port->eq_data && port->sink_gain) {
            if (dev == AML_AUDIO_OUT_DEV_TYPE_SPEAKER) {
                vol *= port->eq_data->p_gain.speaker * port->sink_gain[OUTPORT_SPEAKER];
                speaker_vol = vol;
                need_ease = false;
                if (port->postprocess) {
                    AmlEffectBufferInfo sourceBufferInfo = ASSIGN_AML_EFFECT_BUFFER_INFO_FORMAT_CHANNEL(src_cfg->format, 2, AUDIO_CHANNEL_OUT_STEREO, frames);
                    AmlEffectBufferInfo outBufferInfo;
                    aml_audio_post_process(port->postprocess, vol_buf, frames, vol, OUTPORT_SPEAKER, &sourceBufferInfo, &outBufferInfo);
                }
                output_port = OUTPORT_SPEAKER;
                if (get_debug_value(AML_DUMP_AUDIOHAL_TV) || get_port_dump_enable(DUMP_OUTPUT_PORT_PROCESS)) {
                    aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_spk_processed.raw", vol_buf, src_frame_size * frames);
                }
            } else if (dev == AML_AUDIO_OUT_DEV_TYPE_SPDIF) {
                vol *= port->eq_data->p_gain.spdif_arc;
                need_ease = false;
            } else if (dev == AML_AUDIO_OUT_DEV_TYPE_HEADPHONE) {
                vol *= port->eq_data->p_gain.headphone * port->sink_gain[OUTPORT_HEADPHONE];
                need_ease = true;
                output_port = OUTPORT_HEADPHONE;
            } else if (dev == AML_AUDIO_OUT_DEV_TYPE_OTHER) {
                /* apply speaker volume for hdmitx of BDS products */
                vol *= port->sink_gain[OUTPORT_SPEAKER];
                need_ease = false;
            }
        }

#ifdef ADD_AUDIO_DELAY_INTERFACE
        if (dev != AML_AUDIO_OUT_DEV_TYPE_OTHER) {
            aml_audio_delay_process(out_dev_convert_to_delay_type(dev), vol_buf, bytes, src_cfg->format, MM_FULL_POWER_SAMPLING_RATE, 2);
        }
#endif
        if (is_bootvideo_running()) {
            vol = BOOT_VIDEO_FIXED_VOLUME;
        }
        if (need_ease) {
            struct audio_data_info dataInfo = {
              .audio_format = src_cfg->format,
              .channels = 2,
              .sample_rate = 48000,
            };
            volume_ease_process(&adev->native_postprocess, dev, vol_buf, bytes, vol, &dataInfo);
        } else {
            //Speaker volume processing has already been applied in aml_audio_post_process
            if (dev != AML_AUDIO_OUT_DEV_TYPE_SPEAKER || is_bootvideo_running()) {
                apply_volume_2ch_by_format(vol, vol_buf, samples, src_cfg->format, target_cfg->format);
            }
        }

        if (target_cfg->format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *buf_proc = (int32_t *)out_buffer;
            int32_t *buf32 = (int32_t *)vol_buf;
            for (i = 0; i < frames; i++) {
                buf_proc[8 * i + 2 * dev] = buf32[i * 2];
                buf_proc[8 * i + 2 * dev + 1] = buf32[i * 2 + 1];
            }
        } else if (target_cfg->format == AUDIO_FORMAT_PCM_16_BIT) {
            int32_t *buf_proc = (int32_t *)out_buffer;
            int16_t *buf16 = (int16_t *)vol_buf;
            for (i = 0; i < frames; i++) {
                buf_proc[8 * i + 2 * dev] = (int32_t)buf16[i * 2] << 16;
                buf_proc[8 * i + 2 * dev + 1] = (int32_t)buf16[i * 2 + 1] << 16;
            }
        }
    }

    //TV fix config:PCM32/8ch/48000
    //expand 2ch to 8ch, so out bytes apply 4 by format
    port->processed_bytes = samples * audio_bytes_per_sample(AUDIO_FORMAT_PCM_32_BIT) * 4;

#if 0
    //This dump exist in next processing - output_port_write_alsa, so remove it
    if (get_debug_value(AML_DUMP_AUDIOHAL_TV) || get_port_dump_enable(DUMP_OUTPUT_PORT_PROCESS)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/port_processed.raw", port->processed_buf, port->processed_bytes);
    }
    AM_LOGI("src_format:%d src_frame_size:%d dest_format:%d dest_frame_size:%d in_bytes:%d",
        src_cfg->format, src_cfg->frame_size, target_cfg->format, target_cfg->frame_size, bytes);
#endif
    return 0;
}

static ssize_t output_port_stereo_post_process(output_port *port, void *buffer, int bytes)
{
    int16_t *buf16 = buffer;
    port->processed_buf = buffer;
    struct audioCfg *src_cfg = &port->src_cfg;
    struct audioCfg *target_cfg = &port->cfg;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    int frames = bytes / src_cfg->frame_size;
    int32_t ret = 0;

    if (get_debug_value(AML_DUMP_AUDIOHAL_TV) || get_port_dump_enable(DUMP_OUTPUT_PORT_PROCESS)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/port_before_postprocess.raw", buf16, bytes);
    }

    if (adev->board_config.ai_audio_config == 1) {
        ret = aml_ai_audio_process(frames, src_cfg->channelCnt, src_cfg->format, src_cfg->channelMask, buffer);
        if (ret < 0) {
            AM_LOGE("aml_ai_audio_process failed");
        }
    }

    //aidl_audio_post_process(&adev->native_postprocess, buffer, frames, src_cfg->format);
    //audio_post_process(&adev->native_postprocess, buffer, frames, src_cfg->format);
    //audio_post_process_all(&adev->native_postprocess, buffer, frames, src_cfg->format);

    if (adev->enable_soundbar_mode) {
        aml_audio_delay_type_e enDelayType = AML_DELAY_OUTPORT_SPDIF_PCM;
        if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_HDMI)) {
            enDelayType = AML_DELAY_OUTPORT_SPDIF_PCM;
        } else if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_SPEAKER)) {
            enDelayType = AML_DELAY_OUTPORT_SPEAKER;
        }
#ifdef ADD_AUDIO_DELAY_INTERFACE
        aml_audio_delay_process(enDelayType, port->processed_buf, bytes, src_cfg->format, MM_FULL_POWER_SAMPLING_RATE, 2);
#endif
    } else {
#ifdef ADD_AUDIO_DELAY_INTERFACE
        // output_port_stereo_post_process is only used for STB.
        // For STB: it will exist stereo-pcm + multi-ch-pcm at the same.
        //          stereo-pcm use delay_port_speaker, multi-ch-pcm use delay_port_spdif
        const int speaker_delay_ms = aml_audio_delay_get_time_ms(AML_DELAY_OUTPORT_SPEAKER);
        const int spdif_delay_ms = aml_audio_delay_get_time_ms(AML_DELAY_OUTPORT_SPDIF_PCM);

        if (speaker_delay_ms != spdif_delay_ms) {
            // Temporary, delay_port_speaker use delay_port_spdif setting.
            aml_audio_delay_set_time(AML_DELAY_OUTPORT_SPEAKER, spdif_delay_ms);
        }
        aml_audio_delay_process(AML_DELAY_OUTPORT_SPEAKER, port->processed_buf, bytes, src_cfg->format, MM_FULL_POWER_SAMPLING_RATE, 2);
#endif
    }

    //apply volume sink gain for OTT
    if (!is_TABLET(adev)) {
        float port_gain = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
        if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_HDMI)) {
            port_gain = port_gain * adev->sink_gain[OUTPORT_HDMI];
        } else if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_SPEAKER)) {
            port_gain = port_gain * adev->sink_gain[OUTPORT_SPEAKER];
        }
        int samples = bytes / audio_bytes_per_sample(src_cfg->format);
        apply_volume_2ch_by_format(port_gain, port->processed_buf, samples, src_cfg->format, target_cfg->format);
    }

    port->processed_bytes = bytes;
    if (get_debug_value(AML_DUMP_AUDIOHAL_TV) || get_port_dump_enable(DUMP_OUTPUT_PORT_PROCESS)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/port_processed.raw",
            port->processed_buf, port->processed_bytes);
    }
    return 0;
}

static ssize_t output_port_write_alsa(output_port *port, void *buffer, int bytes)
{
    int bytes_to_write = bytes;
    int ret = 0;
    bool request_start = false;
    uint32_t timeout_cnt = 0;
    struct amlAudioMixer *audio_mixer = port->audio_mixer;
    struct tv_private_object *tv_obj = get_tv_object(audio_mixer->adev);
    struct aml_audio_device *adev = audio_mixer->adev;

    // dummy means we abandon the data.
    if (port->dummy) {
        usleep(5000);
        return bytes;
    }

    if (port->pcm_handle == NULL) {
        output_port_start(port);
    }

    if (!port->pcm_handle)
        return bytes;

    if (port->pcm_restart) {
        //fix for speaker noise when switch out device from speaker to arc SWPL-228996
        if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_SPEAKER)) {
            uint32_t channelCnt =  port->cfg.is_tv ? 8 : 2;
            uint32_t frame_size = (audio_bytes_per_sample(port->cfg.format) * channelCnt);
            uint32_t delay_ms = bytes *1000 / frame_size  / port->cfg.sampleRate;
            aml_audio_command_mute_delay_unmute(adev->aml_command_worker, AUDIO_DEVICE_OUT_SPEAKER, 200 /*ms*/);
            aml_audio_sleep(delay_ms * 1000);//sleep one packet time to keep cmd msg done.
        }

        pcm_stop(port->pcm_handle);
        AM_LOGI("restart pcm device for same src");
        port->pcm_restart = false;
    }

    /* hwmixer switch output device if need */
    if (hwmixer_mgr_get_switch_outdev_status()) {          // 1.get status if need switch output device
        hwmixer_mgr_set_main_ready(false);                 // 2.set main status false to notice sub stream stop
        if (hwmixer_mgr_get_sub_stop()) {                  // 3.get sub stream if stop or not
            pcm_stop(port->pcm_handle);                    // 4.stop main stream
            hwmixer_mgr_switch_outdev();                   // 5.switch output device
        }
    }

    if (pcm_is_ready(port->pcm_handle)) {
        struct snd_pcm_status status;
        int delay_frames = 0;
        int ret2 = 0;

        pcm_ioctl(port->pcm_handle, SNDRV_PCM_IOCTL_STATUS, &status);
        if (status.state == PCM_STATE_XRUN) {
            AM_LOGD("alsa underrun");
        }
        if (status.state != PCM_STATE_RUNNING && port->alsa_limit_frame > 0) {
            AM_LOGD("status.state %d, alsa_limit_frame %d", status.state, port->alsa_limit_frame);

            ret2 = pcm_ioctl(port->pcm_handle, SNDRV_PCM_IOCTL_DELAY, &delay_frames);
            if (ret2 == 0) {
                if (delay_frames >= port->alsa_limit_frame) {
                    request_start = true;
                }
            }
        }
    }
    port->write_cnt++;

    if (port->write_cnt % 120 == 0) {
        snd_pcm_sframes_t frames = 0;
        ret = pcm_ioctl(port->pcm_handle, SNDRV_PCM_IOCTL_DELAY, &frames);
        ALOGI("%s delay_ms =%ld", __func__, frames/48);
    }

    do {
        int written = 0;
        AM_LOGV("");
        ret = pcm_write(port->pcm_handle, (void *)buffer, bytes);

        /* hwmixer set main ready to notice sub stream */
        if (!hwmixer_mgr_get_main_ready() && !hwmixer_mgr_get_switch_outdev_status()) {
            hwmixer_mgr_set_main_ready(true); // 6.set main stream ready
        }
#ifdef ENABLE_AEC_APP
        if (ret >= 0) {
            struct aec_info info;
            get_pcm_timestamp(port->pcm_handle, port->cfg.sampleRate, &info, true /*isOutput*/);
            info.bytes = bytes;
            int aec_ret = write_to_reference_fifo(port->aec, (void *)buffer, &info);
            if (aec_ret) {
                AM_LOGE("AEC: Write to speaker loopback FIFO failed!");
            }
        }
#endif
        if (ret == 0) {
            written += bytes;
            timeout_cnt = 0;
        } else {
            const char *err_str = pcm_get_error(port->pcm_handle);
            AM_LOGE("pcm_write failed ret = %d, pcm_get_error(port->pcm):%s", ret, err_str);
            /* Sometimes pcm_write will fail to write, making it impossible to exit the loop.
             * So, when the write times out by 30ms, exit loop.
             */
            if (timeout_cnt > 30) {
                break;
            } else {
                timeout_cnt++;
                usleep(1000);
            }
            if (strstr(err_str, "initial") > 0) {
               pcm_ioctl(port->pcm_handle, SNDRV_PCM_IOCTL_PREPARE);
            }

        }

        if (written > 0 && get_port_dump_enable(DUMP_OUTPUT_PORT_WRITE)) {
            aml_dump_audio_bitstreams("/data/vendor/audiohal/audioOutPort.raw", buffer, written);
        }
        if (get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT)) {
            check_audio_level("alsa_out", buffer, written);
        }
        if (get_debug_value(AML_DEBUG_AUDIOHAL_DETECT_ZERO_DATA)) {
            aml_check_buffer_zero_data("alsa_out", buffer, written, port->cfg.channelCnt, port->cfg.format);
        }

        bytes_to_write -= written;
    } while (bytes_to_write > 0);

    if (request_start) {
        request_start = false;
        if (pcm_start(port->pcm_handle) == 0) {
            AM_LOGI("pcm_start ok !");
        } else {
            AM_LOGE("pcm_start fail !");
        }
    }
    return bytes;
}

static ssize_t output_port_write(output_port *port, void *buffer, int bytes)
{
    if (!buffer || (bytes == 0)) {
        ALOGW("%s() warning, Invalid buffer:%p bytes:%d",__func__, buffer, bytes);
        return bytes;
    }
    void *sink_buffer = buffer;
    int sink_bytes = bytes;

#ifdef SUPPORT_KARAOKE
    /* set config to usb mic karaoke */
    struct kara_manager *kara = port->kara;
    if (karaoke_get_on(kara) && !karaoke_get_start(kara)) {
        //set main config for mixing
        memcpy(&kara->mixout_config, &port->src_cfg, sizeof(struct audioCfg));
    }
    /* compare new audioCfg with old audioCfg in karaoke */
    if (karaoke_get_on(kara) && karaoke_get_start(kara)) {
        if (!karaoke_compare_audioCfg(&kara->mixout_config, &port->src_cfg)) {
            karaoke_close(kara);// close karaoke to restart
        }
    }
    /*do mix usb mic karaoke*/
    karaoke_check_mix_output(kara, buffer, bytes);

    /* set config to linein mic karaoke */
    struct kara_manager *linein_kara = port->linein_kara;
    if (karaoke_get_on(linein_kara) && !karaoke_get_start(linein_kara)) {
        //set main config for mixing
        memcpy(&linein_kara->mixout_config, &port->src_cfg, sizeof(struct audioCfg));
        /*fix usb mic noise issue when linein mic work after usb*/
        if (karaoke_get_start(kara))
            karaoke_close(kara);
    }
    /* compare new audioCfg with old audioCfg in karaoke */
    if (karaoke_get_on(linein_kara) && karaoke_get_start(linein_kara)) {
        if (!karaoke_compare_audioCfg(&linein_kara->mixout_config, &port->src_cfg)) {
            karaoke_close(linein_kara);// close karaoke to restart
        }
    }
    /*do mix linein mic karaoke*/
    karaoke_check_mix_output(linein_kara, buffer, bytes);
#endif

    process_outport_msg(port);

    if (port->process) {
        port->process(port, buffer, bytes);
        sink_buffer = port->processed_buf;
        sink_bytes = port->processed_bytes;
    }

    output_port_write_alsa(port, sink_buffer, sink_bytes);
    return bytes;
}

int outport_get_latency_frames(output_port *port)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    int ret = 0;
    snd_pcm_sframes_t frames = 0;
    if (!port->pcm_handle || !pcm_is_ready(port->pcm_handle)) {
        return -EINVAL;
    }
    ret = pcm_ioctl(port->pcm_handle, SNDRV_PCM_IOCTL_DELAY, &frames);
    if (ret < 0)
        return ret;

    return frames;
}

static struct pcm *output_open_alsa(struct audioCfg *config, int alsa_port)
{
    struct pcm *pcm = NULL;
    int card = alsa_device_get_card_index();
    int device = alsa_device_update_pcm_index(alsa_port, PLAYBACK);
    int res = 0;

    struct pcm_config alsa_config = {};
    alsa_config.rate = config->sampleRate;
    alsa_config.channels = config->channelCnt;
    alsa_config.format = aml_pcm_format_from_audio_format(config->format);
    alsa_config.period_size = DEFAULT_PLAYBACK_PERIOD_SIZE;
    alsa_config.period_count = DEFAULT_PLAYBACK_PERIOD_CNT;
    alsa_config.start_threshold = alsa_config.period_size * alsa_config.period_count / 2;
    alsa_config.silence_size = LONG_MAX;
    AM_LOGI("open ALSA alsa_port:%d, hw:%d,%d", alsa_port, card, device);
    pcm = pcm_open(card, device, PCM_OUT | PCM_MONOTONIC | PCM_MMAP, &alsa_config);
    if (pcm == NULL || !pcm_is_ready(pcm)) {
        AM_LOGE("cannot open pcm_out driver: %s", pcm_get_error(pcm));
        pcm_close(pcm);
        return NULL;
    }
    return pcm;
}

static int output_close_alsa(struct pcm *pcm)
{
    pcm_close(pcm);
    return 0;
}

int output_get_default_config(struct audioCfg *cfg, bool is_tv)
{
    int card = alsa_device_get_card_index();
    int device = alsa_device_update_pcm_index(PORT_I2S, PLAYBACK);
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    R_CHECK_POINTER_LEGAL(-1, cfg, "");
    cfg->card = card;
    cfg->device = device;
    if (is_tv && adev->board_config.config_alsa_output_ch > 0) {
        is_tv = false;
    }
    cfg->is_tv = is_tv;
    cfg->is_automotive = false;
    cfg->channelCnt = 2;
    if (get_primary_out_format(aml_adev_get_handle()) == AUDIO_FORMAT_PCM_32_BIT) {
        cfg->format = AUDIO_FORMAT_PCM_32_BIT;
    } else {
        cfg->format = AUDIO_FORMAT_PCM_16_BIT;
    }
    cfg->sampleRate = 48000;
    cfg->channelMask = AUDIO_CHANNEL_OUT_STEREO;
    cfg->frame_size = cfg->channelCnt * audio_bytes_per_sample(cfg->format);

    AM_LOGD("is_tv:%d format:%x channels:%d frame_size:%d", is_tv, cfg->format, cfg->channelCnt, cfg->frame_size);
    return 0;
}

int output_get_codec_config(void)
{
    int ret = -1;

    /* Only get port_i2s for codec AMP index : codec_aml or codec_other */
    ret = alsa_device_get_codec_index(PORT_I2S, PLAYBACK);
    return ret;
}

int output_change_config_format(struct audioCfg *cfg, audio_format_t format)
{
    //if not TV product output_port format follow mixing_out format
    if ((cfg->format != format) && !cfg->is_tv) {
        cfg->format = format;
        cfg->frame_size = cfg->channelCnt * audio_bytes_per_sample(cfg->format);
    }
    return 0;
}

int output_get_default_bus_config(struct audioCfg *cfg)
{
    int card = alsa_device_get_card_index();
    int device = alsa_device_update_pcm_index(PORT_I2S, PLAYBACK);

    R_CHECK_POINTER_LEGAL(-1, cfg, "");
    cfg->card = card;
    cfg->device = device;
    cfg->is_tv = false;
    cfg->is_automotive = true;
    cfg->channelCnt = 8;
    cfg->format = AUDIO_FORMAT_PCM_16_BIT;
    cfg->sampleRate = 48000;
    cfg->channelMask = AUDIO_CHANNEL_OUT_7POINT1;
    cfg->frame_size = cfg->channelCnt * audio_bytes_per_sample(cfg->format);
    return 0;
}


int output_get_alsa_config(output_port *out_port, struct pcm_config *alsa_config)
{
    R_CHECK_POINTER_LEGAL(-1, out_port, "");
    R_CHECK_POINTER_LEGAL(-1, alsa_config, "");
    alsa_config->rate = out_port->cfg.sampleRate;
    alsa_config->channels = out_port->cfg.channelCnt;
    alsa_config->format = aml_pcm_format_from_audio_format(out_port->cfg.format);
    alsa_config->period_size = DEFAULT_PLAYBACK_PERIOD_SIZE;
    alsa_config->period_count = DEFAULT_PLAYBACK_PERIOD_CNT;
    alsa_config->start_threshold = alsa_config->period_size * alsa_config->period_count / 2;
    return 0;
}

output_port *new_output_port(
        MIXER_OUTPUT_PORT port_index,
        struct audioCfg *src_config, /*from audio mixer*/
        struct audioCfg *config, /* target config */
        size_t buf_frames)
{
    output_port *port = NULL;
    char *data = NULL;
    int rbuf_size = buf_frames * 32;
    int alsa_port = PORT_I2S;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    // MIXER_OUTPUT_PORT_MULTI_PCM should use audio_mixer->mc_out_port
    if (port_index != MIXER_OUTPUT_PORT_STEREO_PCM) {
        AM_LOGE("port_index:%d invalid", port_index);
        return NULL;
    }
    ALOGI("%s(), config channels %d, rate %d, bytes per sample %zu",
            __func__, config->channelCnt, config->sampleRate,
            audio_bytes_per_sample(config->format));
    port = aml_audio_calloc(1, sizeof(output_port));
    R_CHECK_POINTER_LEGAL(NULL, port, "no memory, size:%zu", sizeof(output_port));

    data = aml_audio_calloc(1, rbuf_size);
    if (!data) {
        AM_LOGE("allocate output_port ring_buf:%d no memory", rbuf_size);
        goto err_data;
    }

    config->device = alsa_device_update_pcm_index(alsa_port, PLAYBACK);

    memcpy(&port->src_cfg, src_config, sizeof(struct audioCfg));
    memcpy(&port->cfg, config, sizeof(struct audioCfg));

    AM_LOGI("--port:%s, frame_size:%d, format:%#x, sampleRate:%d, channels:%d", mixerOutputType2Str(port_index),
        config->frame_size, config->format, config->sampleRate, config->channelCnt);
    port->enOutPortType = port_index;
    port->data_buf_frame_cnt = buf_frames;
    port->data_buf_len = rbuf_size;
    port->data_buf = data;
    port->start = output_port_start;
    port->standby = output_port_standby;
    port->write = output_port_write;
    port->port_status = STOPPED;
    port->alsa_limit_frame = 0;
    list_init(&port->msg_list);

    port->volume = 1.0;
    port->eq_gain = 1.0;
    port->src_gain = 1.0;

    if (config->is_tv) {
        /* only TV platform need 2->8 process */
        char *proc_buf = NULL, *vol_buf = NULL;

        AM_LOGI("init TV postprocess handler");
        if (adev->board_config.is_multi_channel_spk) {
            AM_LOGD("to output_port_post_multi_process:%d", adev->board_config.default_alsa_ch);
            port->process = output_port_post_multi_process;
        } else {
            AM_LOGD("to output_port_post_process:%d", adev->board_config.default_alsa_ch);
            port->process = output_port_post_process;
        }
        proc_buf = aml_audio_calloc(1, rbuf_size * STEREO_16BIT_TO_8CH_32BIT);
        if (!proc_buf) {
            AM_LOGE("allocate output_port proc_buf, no memory");
            goto err_proc_buf;
        }
        port->processed_buf = proc_buf;
        port->processed_bytes = rbuf_size * STEREO_16BIT_TO_2CH_32BIT;

        vol_buf = aml_audio_calloc(1, rbuf_size * STEREO_16BIT_TO_2CH_32BIT);
        if (!vol_buf) {
            AM_LOGE("allocate output_port vol_buf, no memory");
            goto err_vol_buf;
        }
        port->vol_buf = vol_buf;
        port->vol_buf_size = rbuf_size * STEREO_16BIT_TO_2CH_32BIT;

        ALOGI("%s(), rbuf bytes %d", __func__, rbuf_size * STEREO_16BIT_TO_2CH_32BIT);
    } else if (config->is_automotive) {
        port->process = NULL;
        port->postprocess = NULL;
    } else {
        AM_LOGI("init Box postprocess handler, to output_port_stereo_post_process");
        port->process = output_port_stereo_post_process;
        ALOGI("%s(), rbuf bytes %d", __func__, rbuf_size * STEREO_16BIT_TO_2CH_32BIT);
    }
    return port;

err_vol_buf:
    aml_audio_free(port->processed_buf);
    port->processed_buf = NULL;
err_proc_buf:
    aml_audio_free(data);
    data = NULL;
err_data:
    aml_audio_free(port);
    port = NULL;

    return NULL;
}

int free_output_port(output_port *port)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    AM_LOGI("port:%s", mixerOutputType2Str(port->enOutPortType));
    if (port->pcm_handle) {
        pcm_close(port->pcm_handle);
    }
    port->pcm_handle = NULL;

    output_port_standby(port);
    aml_audio_free(port->data_buf);
    port->data_buf = NULL;

    if (port->cfg.is_tv) {
        aml_audio_free(port->processed_buf);
        port->processed_buf = NULL;
        aml_audio_free(port->vol_buf);
        port->vol_buf = NULL;
    }

    aml_audio_free(port);
    return 0;
}


static int multich_output_port_start(output_port *mc_port)
{
    spdif_config_t spdif_config = { 0 };
    int ret = 0;
    R_CHECK_POINTER_LEGAL(-EINVAL, mc_port, "");

    spdif_config.audio_format = mc_port->cfg.format;
    //spdif_config.sub_format   = sub_format;
    spdif_config.rate = mc_port->cfg.sampleRate;
    spdif_config.channel_mask = mc_port->cfg.channelMask;
    spdif_config.data_ch = mc_port->cfg.channelCnt;
    spdif_config.output_flag = AML_AUDIO_FLAG_PCM_TO_EARC;
    ret = aml_audio_spdifout_open(&mc_port->spdifout_handle, &spdif_config);
    if (ret == 0) {
        mc_port->port_status = ACTIVE;
    }
    AM_LOGI("ok");

    return ret;
}

static ssize_t multich_output_port_write(output_port *mc_port, void *buffer, int bytes)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, mc_port, "");
    R_CHECK_POINTER_LEGAL(-EINVAL, mc_port->spdifout_handle, "");
    struct timespec ts_start = {0};
    struct timespec ts_end = {0};
    int delay_ms = 0;
    int duration_ms = 0;
    ssize_t ret = 0;
    bool is_running = false;
    int64_t system_time_diff_ms = 0;
    int calculate_delay_ms = 0;

    if (mc_port->spdifout_handle == NULL) {
        multich_output_port_start(mc_port);
    }

    if (mc_port->pcm_restart) {
        aml_audio_spdifout_reset_hdmitx(mc_port->spdifout_handle);
        AM_LOGI("restart mc pcm device");
        mc_port->pcm_restart = false;
    }
    mc_port->write_cnt++;

    delay_ms = aml_audio_spdifout_get_delay(mc_port->spdifout_handle);
    if (delay_ms < 0) {
        delay_ms = 0;
    }
    if (mc_port->write_cnt % 120 == 0) {
        ALOGD("%s delay_ms =%d", __func__, delay_ms);
    }

    clock_gettime(CLOCK_MONOTONIC, &ts_start);
    ret = aml_audio_spdifout_process(mc_port->spdifout_handle, buffer, bytes);
    is_running = aml_audio_spdifout_get_status(mc_port->spdifout_handle);
    if (!is_running) {
        int delay_frames = delay_ms * 48;
        AM_LOGD("not running, delay_frames %d, alsa_limit_frame %d", delay_frames, mc_port->alsa_limit_frame);

        if (delay_frames >= mc_port->alsa_limit_frame) {
            if (aml_audio_spdifout_start(mc_port->spdifout_handle) == 0) {
                AM_LOGI("aml_audio_spdifout_start ok !");
            } else {
                AM_LOGE("aml_audio_spdifout_start fail !");
            }
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &ts_end);

    system_time_diff_ms = calc_time_interval_us(&ts_start, &ts_end) / MSEC_PER_SEC;
    duration_ms = bytes *1000 / mc_port->cfg.frame_size / mc_port->cfg.sampleRate;
    calculate_delay_ms = delay_ms + duration_ms - system_time_diff_ms;

    // some error issue happen !
    if (calculate_delay_ms <= 0 || calculate_delay_ms >= 200) {
        mc_port->alsa_delay_ms = delay_ms;
    } else {
        mc_port->alsa_delay_ms = calculate_delay_ms;
    }
    mc_port->alsa_delay_ts = ts_end;
    return ret;
}

static int multich_output_port_standby(output_port *mc_port)
{
    int ret = 0;
    R_CHECK_POINTER_LEGAL(-EINVAL, mc_port, "");

    if (mc_port->spdifout_handle) {
        ret = aml_audio_spdifout_close(mc_port->spdifout_handle);
    }
    mc_port->port_status = STOPPED;
    mc_port->spdifout_handle = NULL;

    AM_LOGI("ok");
    return ret;
}

output_port *new_mc_output_port(struct audioCfg *config, size_t buf_frames)
{
    int buf_size = 0;
    char *buf_ptr = NULL;
    output_port *mc_port = NULL;
    R_CHECK_POINTER_LEGAL(NULL, config, "config");

    ALOGI("%s(), config channels %d, rate %d, bytes per frame %zu",
            __func__, config->channelCnt, config->sampleRate,
            audio_bytes_per_sample(config->format));

    mc_port = aml_audio_calloc(1, sizeof(output_port));
    R_CHECK_POINTER_LEGAL(NULL, mc_port, "no memory, size:%zu", sizeof(output_port));

    buf_size = buf_frames * config->frame_size;
    buf_ptr = aml_audio_calloc(1, buf_size);
    if (!buf_ptr) {
        AM_LOGE("allocate output_port data_buf:%d no memory", buf_size);
        goto err_data;
    }
    mc_port->data_buf = buf_ptr;
    mc_port->data_buf_len = buf_size;
    mc_port->bytes_avail = 0;
    mc_port->enOutPortType = MIXER_OUTPUT_PORT_MULTI_PCM;
    mc_port->write = multich_output_port_write;
    mc_port->start = multich_output_port_start;
    mc_port->standby = multich_output_port_standby;
    mc_port->port_status = STOPPED;

    /*
     * For NTS ninja12 AUDIO-LATENCY-ABSOLUTE-WEBAUDIO-** test cases,
     * non-dolby aaudio pipeline is too large to pass netflix test requirements.
     *
     * We should reduce non-dolby multi-ch alsa buffer level to reduce aaudio pipeline latency.
     * currently use 24 ms.
    */
    mc_port->alsa_limit_frame = 48 * 24;  // 24 ms

    memcpy(&mc_port->cfg, config, sizeof(struct audioCfg));
    AM_LOGI("mc_port: frame_size:%d, format:%#x, sampleRate:%d, channels:%d, channelMask:0x%x",
        config->frame_size, config->format, config->sampleRate, config->channelCnt, config->channelMask);
    AM_LOGI("ok");
    return mc_port;

err_data:
    aml_audio_free(mc_port);
    mc_port = NULL;
    return NULL;
}


int free_mc_output_port(output_port *mc_port)
{
    AM_LOGI("enter");
    R_CHECK_POINTER_LEGAL(-EINVAL, mc_port, "");

    if (mc_port->spdifout_handle) {
        aml_audio_spdifout_close(mc_port->spdifout_handle);
        mc_port->spdifout_handle = NULL;
    }
    aml_audio_free(mc_port->data_buf);
    mc_port->data_buf = NULL;
    aml_audio_free(mc_port);

    AM_LOGI("ok");
    return 0;
}

int resize_output_port_buffer(output_port *port, size_t buf_frames)
{
    R_CHECK_POINTER_LEGAL(-EINVAL, port, "");
    int ret = 0;
    size_t buf_length = 0;

    if (port->buf_frames == buf_frames) {
        return 0;
    }
    AM_LOGI("new buf_frames %zu", buf_frames);
    buf_length = buf_frames * port->cfg.frame_size;
    port->data_buf = (char *)aml_audio_realloc(port->data_buf, buf_length);
    R_CHECK_POINTER_LEGAL(-ENOMEM, port->data_buf, "no memory, size:%zu", buf_length);
    port->data_buf_len = buf_length;
    return 0;
}

int set_inport_pts_valid(input_port *in_port, bool valid)
{
    in_port->pts_valid = valid;
    return 0;
}

bool is_inport_pts_valid(input_port *in_port)
{
    return in_port->pts_valid;
}

void outport_pcm_restart(output_port *port)
{
    port->pcm_restart = true;
}

#ifdef SUPPORT_KARAOKE
int outport_set_karaoke(output_port *port, struct kara_manager *kara)
{
    if (!port || !kara) {
        AM_LOGE("port/kara is null pointer");
        return -EINVAL;
    }
    kara_input_type_t kara_input_type = karaoke_get_input_type(kara);
    AM_LOGI("kara_input_type = %d", kara_input_type);
    if (KARA_INPUT_TYPE_USB_MIC == kara_input_type) {
        port->kara = kara;
    } else if (KARA_INPUT_TYPE_LINEIN_MIC == kara_input_type) {
        port->linein_kara = kara;
    } else {
        //use kara for other input type
        port->kara = kara;
    }
    return 0;
}
#endif

