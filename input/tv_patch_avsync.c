/*
 * Copyright (C) 2017 Amlogic Corporation.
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

#define LOG_TAG "audio_hw_input_tv"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <linux/ioctl.h>
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>
#include <aml_android_utils.h>

#include "audio_hw.h"
#include "audio_hw_utils.h"
#include "aml_audio_stream.h"
#include "tv_patch_avsync.h"
#include "alsa_manager.h"
#include "dolby_lib_api.h"
#include "aml_alsa_mixer.h"
#include "audio_hw_resource_mgr.h"

#include "amlAudioMixer.h"
#include "audio_port.h"

#include "tv_patch_ctrl.h"
#include "audio_hw_ms12_v2.h"

#define  ONE_DD_FRAME_TIME     32
#define  ONE_MAT_FRAME_TIME    20

enum error_status {
    INPUT_ERROR = 1,
    OUTPUT_I2S_ERROR = 2,
    OUTPUT_SPDIF_ERROR = 3,
    VIDEO_ERROR = 4,
};

extern unsigned int muted_frame_dd[];
extern unsigned int muted_frame_ddp[];
extern unsigned int muted_frame_mat[];

static inline int find_61937_sync_word(char *buffer, int size)
{
    int i = -1;
    if (size < 8) {
        return i;
    }

    for (i = 0; i < (size - 3); i++) {
        if (buffer[i + 0] == 0x72 && buffer[i + 1] == 0xF8 && buffer[i + 2] == 0x1F && buffer[i + 3] == 0x4E) {
            return i;
        }
        if (buffer[i + 0] == 0xF8 && buffer[i + 1] == 0x72 && buffer[i + 2] == 0x4E && buffer[i + 3] == 0x1F) {
            return i;
        }
    }
    return -1;
}

static int get_tvin_delay(struct aml_mixer_handle *mixer_handle)
{
    int delay = 0;

    delay = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_TVIN_VIDEO_DELAY);

    return delay;
}

static int get_tvin_max_delay(struct aml_mixer_handle *mixer_handle)
{
    int delay = 0;

    delay = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_TVIN_VIDEO_MAX_DELAY);

    return delay;
}

static int get_tvin_min_delay(struct aml_mixer_handle *mixer_handle)
{
    int delay = 0;

    delay = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_TVIN_VIDEO_MIN_DELAY);

    return delay;
}

static void check_skip_frames(struct aml_audio_device *aml_dev)
{
    struct aml_audio_patch *patch = get_dev_patch(aml_dev);
    snd_pcm_sframes_t frames = 0;
    struct pcm *pcm_handle = aml_dev->pcm_handle[I2S_DEVICE];
    struct pcm *pcm_handle_spdif = aml_dev->pcm_handle[DIGITAL_DEVICE];
    int alsa_out_i2s_ltcy = -1;
    if (!patch) {
        ALOGE("%s(), patch is NULL", __func__);
        return ;
    }
    patch->skip_frames = 0;
    /* for spk, check i2s device latency */
    if (pcm_handle && patch->need_do_avsync == true &&
        patch->is_avsync_start == false && !is_arc_connected(aml_dev)) {
        if (pcm_ioctl(pcm_handle, SNDRV_PCM_IOCTL_DELAY, &frames) >= 0) {
            alsa_out_i2s_ltcy = frames / SAMPLE_RATE_MS;

            /* start to skip the output frames to reduce alsa out latency */
            if (alsa_out_i2s_ltcy >= AVSYNC_ALSA_OUT_MAX_LATENCY) {
                patch->skip_frames = 1;
            }
        }
    }

    int alsa_out_spdif_ltcy = -1;
    /* for arc, check spdif device latency */
    if (pcm_handle_spdif && patch->need_do_avsync == true &&
        patch->is_avsync_start == false && is_arc_connected(aml_dev)) {
        if (pcm_ioctl(pcm_handle_spdif, SNDRV_PCM_IOCTL_DELAY, &frames) >= 0) {
            alsa_out_spdif_ltcy = calc_frame_to_latency(frames, aml_dev->sink_format);

            /* start to skip the output frames to reduce alsa out latency */
            if (alsa_out_spdif_ltcy >= AVSYNC_ALSA_OUT_MAX_LATENCY_ARC) {
                patch->skip_frames = 1;
            }
        }
    }
    if (patch->skip_frames > 0) {
        ALOGI("spdif latency:%d i2s latency:%d skip frame:%d",
                alsa_out_spdif_ltcy, alsa_out_i2s_ltcy, patch->skip_frames);
    }
}

int calc_frame_to_latency(int frames, audio_format_t format)
{
    int latency = frames / SAMPLE_RATE_MS;

    if (format == AUDIO_FORMAT_E_AC3) {
        latency /= EAC3_MULTIPLIER;
    } else if (format == AUDIO_FORMAT_MAT ||
            (format == AUDIO_FORMAT_DOLBY_TRUEHD)) {
        latency /= MAT_MULTIPLIER;
    }
    return latency;
}

static int calc_latency_to_frame(int latency, audio_format_t format)
{
    int frames = 0;
    int coefficient = 1;

    if (format == AUDIO_FORMAT_E_AC3) {
        coefficient = EAC3_MULTIPLIER;
    } else if (format == AUDIO_FORMAT_MAT || (format == AUDIO_FORMAT_DOLBY_TRUEHD)) {
        coefficient = MAT_MULTIPLIER;
    }

    frames = latency * SAMPLE_RATE_MS * coefficient;

    return frames;
}

static inline audio_format_t check_format_for_cal_latency(audio_format_t format)
{
    /* Input PCM 32bit data to calculate latency with PCM 32 bit format,Input */
    /* raw data and 16bit data to calculate latency with PCM 16 bit format */
    if (format == AUDIO_FORMAT_PCM_32_BIT)
        return AUDIO_FORMAT_PCM_32_BIT;
    else
        return AUDIO_FORMAT_PCM_16_BIT;
}

int clear_buffer_for_avsync(struct aml_audio_patch *patch)
{
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int ret = 0;

    if (aml_dev->dolby_lib_type == eDolbyDcvLib && aml_dev->useAudioMixer) {
        input_port *in_port = aml_get_inport(aml_dev);
        if (!in_port) {
            AM_LOGE("%s() Error, Failed to get input port, return!", __func__);
            return 0;
        }
        ring_buffer_reset(in_port->r_buf);
    }
    if ((audio_is_linear_pcm(patch->aformat)) && is_game_mode(aml_dev)) {
        ring_buffer_reset(&patch->aml_ringbuffer);
        if (aml_dev->pcm_handle[I2S_DEVICE]) {
            ret = pcm_ioctl(aml_dev->pcm_handle[I2S_DEVICE], SNDRV_PCM_IOCTL_RESET, 0);
            if (ret < 0) {
                AM_LOGE("cannot reset pcm!");
            }
        }
    }
    return 0;
}

static int ringbuffer_seek(struct aml_audio_patch *patch, int tune_val)
{
    int space = 0, seek_space = 0, frame_size = 0;
    audio_format_t format;

    format = check_format_for_cal_latency(patch->aformat);
    frame_size = CHANNEL_CNT * audio_bytes_per_sample(format);
    space = calc_latency_to_frame(tune_val, patch->aformat) * frame_size;

    seek_space = ring_buffer_seek(&patch->aml_ringbuffer, space);

    if (seek_space == space) {
        ALOGV("  --tuning audio ringbuffer %dms successfully!\n", tune_val);
    } else {
        ALOGV("  --tuning audio ringbuffer require %d vs actual seek %d\n", space, seek_space);
        tune_val = calc_frame_to_latency(seek_space/frame_size, patch->aformat);
    }

    return tune_val;
}

static int smringbuffer_seek(struct aml_audio_patch *patch, int tune_val)
{
    struct aml_audio_device *aml_dev;
    aml_dev = (struct aml_audio_device *)patch->dev;
    input_port *in_port = aml_get_inport(aml_dev);
    struct amlAudioMixer *audio_mixer = aml_dev->mixerData;
    input_port *port = audio_mixer->in_ports[aml_dev->port_index];
    int space = 0, seek_space = 0, frame_size = 0;
    audio_format_t format;

    if (!in_port) {
        AM_LOGE("%s() Error, Failed to get input port, return!", __func__);
        return 0;
    }

    format = check_format_for_cal_latency(patch->aformat);
    frame_size = CHANNEL_CNT * audio_bytes_per_sample(format);
    space = calc_latency_to_frame(tune_val, patch->aformat) * frame_size;

    seek_space = ring_buffer_seek(in_port->r_buf, space);

    if (seek_space == space) {
        ALOGV("  --tuning audio smringbuffer %dms successfully!\n", tune_val);
    } else {
        ALOGV("  --tuning audio smringbuffer require %d vs actual seek %d\n", space, seek_space);
        tune_val = calc_frame_to_latency(seek_space/frame_size, patch->aformat);
    }

    return tune_val;
}

static int ringbuffer_seek_for_raw_data(struct aml_audio_patch *patch, int tune_val)
{
    int space = 0, seek_space = 0, frame_size = 0, ret = 0, sync_word_offset = 0, time_value = 0;
    int rbuf_avail = 0, new_rbuf_avail = 0;
    void *temp_buf = NULL, *temp_buf1 = NULL, *buffer = NULL;
    int frame_time = 0;
    unsigned char *addr = NULL;

    if (patch->aformat == AUDIO_FORMAT_AC3 || patch->aformat == AUDIO_FORMAT_E_AC3) {
        frame_time = ONE_DD_FRAME_TIME;
    } else if (patch->aformat == AUDIO_FORMAT_MAT || patch->aformat == AUDIO_FORMAT_DOLBY_TRUEHD) {
        frame_time = ONE_MAT_FRAME_TIME;
    }
    if (frame_time)
        time_value = tune_val / frame_time;

    if ((tune_val < 0) && (tune_val != (time_value * frame_time))) {
        time_value += -1;
    }

    tune_val = time_value * frame_time;
    if (time_value == 0) {
        ALOGD("No enough data to seek\n");
        return tune_val;
    }

    frame_size = CHANNEL_CNT * audio_bytes_per_sample(AUDIO_FORMAT_PCM_16_BIT);
    space = calc_latency_to_frame(tune_val, patch->aformat) * frame_size;

    rbuf_avail = get_buffer_read_space(&patch->aml_ringbuffer);
    if (rbuf_avail >= 0) {
        temp_buf = aml_audio_calloc(1, rbuf_avail);
        if (!temp_buf) {
            ALOGE("aml_audio_calloc fail!\n");
            return tune_val;
        }
    } else {
        ALOGE("get_buffer_read_space fail!\n");
        return tune_val;
    }

    buffer = temp_buf;
    ret = ring_buffer_read(&patch->aml_ringbuffer,
                        (unsigned char*)buffer, rbuf_avail);

    sync_word_offset = find_61937_sync_word((char *)buffer, rbuf_avail);
    if (sync_word_offset >= 0)
        addr = (unsigned char*)buffer + sync_word_offset;
    else
        addr = (unsigned char*)buffer;

    ALOGV("Ring buffer Seek sync word %x %x %x %x %d %d %d %d",
        addr[0],  addr[1], addr[2], addr[3], tune_val, rbuf_avail, sync_word_offset, space);

    new_rbuf_avail = get_buffer_read_space(&patch->aml_ringbuffer);

    if (rbuf_avail < new_rbuf_avail) {
        ALOGV("Reallocate buffer");
        temp_buf1 = aml_audio_calloc(1, new_rbuf_avail);
        buffer = temp_buf1;
        rbuf_avail = new_rbuf_avail;
        ret = ring_buffer_read(&patch->aml_ringbuffer,
                               (unsigned char*)buffer, new_rbuf_avail);
    }

    if (sync_word_offset >= 0) {
        ring_buffer_reset(&patch->aml_ringbuffer);
        if (sync_word_offset > 0) {
            ret = ring_buffer_write(&patch->aml_ringbuffer,
                                            (unsigned char*)buffer,
                                            sync_word_offset, UNCOVER_WRITE);
            if (ret != sync_word_offset) {
                ALOGE("%s(), fill data fail! %d %d", __func__,sync_word_offset,ret);
            }
        }
    } else {
        if (tune_val > 0) {
            if (temp_buf != NULL) {
                aml_audio_free(temp_buf);
            }

            if (temp_buf1 != NULL) {
                aml_audio_free(temp_buf1);
            }

            ALOGD("No iec sync word found sync_word_offset %d rbuf_avail %d\n", sync_word_offset, rbuf_avail);

            return 0;
        }
        ring_buffer_reset(&patch->aml_ringbuffer);
    }

    if (tune_val > 0)
    {
        addr = (unsigned char*)buffer + sync_word_offset + space;
        int data_size = rbuf_avail - sync_word_offset - space;
        if (data_size > 0) {
            ret = ring_buffer_write(&patch->aml_ringbuffer,
                                                      addr,
                                   data_size, UNCOVER_WRITE);
            if (ret != data_size) {
                ALOGE("%s(), fill data fail! %d", __func__,ret);
            }
            seek_space += space;
        } else {
            int value = calc_frame_to_latency((rbuf_avail - sync_word_offset) / frame_size, patch->aformat);

            ALOGD("seek value %d %d %d", (rbuf_avail - sync_word_offset) / frame_size, value, value / frame_time);
            value /= frame_time;

            if (value >= 1) {
                space = calc_latency_to_frame(value * frame_time, patch->aformat) * frame_size;
                tune_val = value * frame_time;
                addr = (unsigned char*)buffer + sync_word_offset + space;
                data_size = rbuf_avail - sync_word_offset - space;
                if (data_size > 0) {
                    ret = ring_buffer_write(&patch->aml_ringbuffer, addr,
                                           data_size, UNCOVER_WRITE);
                    if (ret != data_size) {
                        ALOGE("%s(), fill data fail! %d", __func__, ret);
                    }
                }
                seek_space += space;
            } else {
                tune_val = value * frame_time;
                addr = (unsigned char*)buffer + sync_word_offset;
                data_size = rbuf_avail - sync_word_offset;

                ret = ring_buffer_write(&patch->aml_ringbuffer, addr,
                                       data_size, UNCOVER_WRITE);
                if (ret != data_size) {
                    ALOGE("%s(), fill data fail! %d", __func__,ret);
                }

                if (temp_buf != NULL) {
                    aml_audio_free(temp_buf);
                }

                if (temp_buf1 != NULL) {
                    aml_audio_free(temp_buf1);
                }

                ALOGD("No enough data to seek\n");

                return tune_val;
            }
        }
    } else {
        int i, data_size = 0;
        unsigned int *mute_data = NULL;

        if (patch->aformat == AUDIO_FORMAT_AC3) {
            mute_data = muted_frame_dd;
            data_size = DD_MUTE_FRAME_SIZE * 4;
        } else if (patch->aformat == AUDIO_FORMAT_E_AC3) {
            mute_data = muted_frame_ddp;
            data_size = DDP_MUTE_FRAME_SIZE * 4;
        } else if (patch->aformat == AUDIO_FORMAT_MAT || patch->aformat == AUDIO_FORMAT_DOLBY_TRUEHD) {
            mute_data = muted_frame_mat;
            data_size = MAT_MUTE_FRAME_SIZE * 4;
        }

        time_value *= -1;
        for (i = 0; i < time_value; i++) {
             ret = ring_buffer_write(&patch->aml_ringbuffer,
                                         (unsigned char*)mute_data,
                                          data_size, UNCOVER_WRITE);
             if (ret != data_size) {
                 ALOGE("%s(), fill silence data fail! %d", __func__,ret);
             }
             seek_space += ret;
        }
        seek_space *= -1;

        if (sync_word_offset >= 0) {
            addr = (unsigned char*)buffer + sync_word_offset;
            data_size = rbuf_avail - sync_word_offset;
        } else {
            addr = (unsigned char*)buffer;
            data_size = rbuf_avail;
        }
        ret = ring_buffer_write(&patch->aml_ringbuffer,
                                                  addr,
                                data_size, UNCOVER_WRITE);
        if (ret != data_size) {
            ALOGE("%s(), fill data fail! %d", __func__,ret);
        }
    }

    if (temp_buf != NULL) {
        aml_audio_free(temp_buf);
    }

    if (temp_buf1 != NULL) {
        aml_audio_free(temp_buf1);
    }

    if (seek_space == space) {
        ALOGD("  --tuning raw data audio ringbuffer %dms successfully!\n", tune_val);
    } else {
        ALOGD("  --tuning raw data audio ringbuffer require %d vs actual seek %d space %d\n", tune_val, seek_space, space);
        tune_val = calc_frame_to_latency(seek_space/frame_size, patch->aformat);
    }

    return tune_val;
}

int aml_dev_sample_audio_path_latency(struct aml_audio_device *aml_dev, char *latency_details)
{
    struct aml_stream_in *in = aml_dev->active_input;
    struct aml_audio_patch *patch = get_dev_patch(aml_dev);
    int rbuf_ltcy = 0, smrbuf_ltcy = 0, spk_tuning_ltcy = 0, ms12_ltcy = 0, alsa_in_ltcy = 0;
    int alsa_out_i2s_ltcy = 0, alsa_out_spdif_ltcy = 0, alsa_output_latency = 0;;
    int whole_path_ltcy = 0, in_path_ltcy = 0, out_path_ltcy = 0;
    snd_pcm_sframes_t frames = 0;
    int frame_size = 0;
    int ret = 0;
    size_t rbuf_avail = 0;
    struct pcm *pcm = NULL;
    int ms12_latency_pipeline = 0;
    audio_format_t latency_format;

    if (!patch) {
        return 0;
    }
    latency_format = check_format_for_cal_latency(patch->aformat);
    frame_size = CHANNEL_CNT * audio_bytes_per_sample(latency_format);
    rbuf_avail = get_buffer_read_space(&patch->aml_ringbuffer);
    frames = rbuf_avail / frame_size;
    rbuf_ltcy = calc_frame_to_latency(frames, patch->aformat);
    patch->audio_latency.ringbuffer_latency = rbuf_ltcy;

    if (aml_dev->dolby_lib_type == eDolbyDcvLib && aml_dev->useAudioMixer) {
        input_port *in_port = aml_get_inport(aml_dev);
        if (in_port) {
            rbuf_avail = get_buffer_read_space(in_port->r_buf);
            frames = rbuf_avail / frame_size;
            smrbuf_ltcy = calc_frame_to_latency(frames, patch->aformat);
            patch->audio_latency.smringbuffer_latency = smrbuf_ltcy;
        }
        output_port *out_port = aml_get_outport(aml_dev);
        if (out_port) {
            pcm = out_port->pcm_handle;
        }
    } else {
        pcm = aml_dev->pcm_handle[I2S_DEVICE];
    }
    ALOGV(" audio ringbuf latency = %d, audio submixer ringbuf latency = %d",
        rbuf_ltcy, smrbuf_ltcy);

    if (aml_dev->spk_tuning_lvl) {
        rbuf_avail = get_buffer_read_space(&aml_dev->spk_tuning_rbuf);
        frames = rbuf_avail / frame_size;
        spk_tuning_ltcy = frames / SAMPLE_RATE_MS;
        patch->audio_latency.user_tune_latency = spk_tuning_ltcy;
        ALOGV("  audio spk tuning latency = %d", spk_tuning_ltcy);
    } else {
        patch->audio_latency.user_tune_latency = 0;
    }

    if ((eDolbyMS12Lib == aml_dev->dolby_lib_type) &&
        aml_dev->ms12.dolby_ms12_enable &&
        aml_dev->ms12_out) {

        audio_format_t format = aml_dev->ms12_out->hal_internal_format;
        int ms12_latency_dap = MS12_DAP_LATENCY;
        struct dolby_ms12_desc *ms12 = &(aml_dev->ms12);

        if (aml_dev->sink_format == AUDIO_FORMAT_PCM_16_BIT) {
            ms12_latency_pipeline = dolby_ms12_get_latency(ms12, latency_format);
        } else if (aml_dev->sink_format == AUDIO_FORMAT_AC3 ||
            aml_dev->sink_format == AUDIO_FORMAT_E_AC3 ||
            aml_dev->sink_format == AUDIO_FORMAT_MAT) {
            if ((aml_dev->optical_format == AUDIO_FORMAT_AC3) ||
                (aml_dev->optical_format == AUDIO_FORMAT_E_AC3)) {
                /* For dd/ddp output of AVR, add more 80ms latency */
                ms12_latency_pipeline = dolby_ms12_get_latency(ms12, AUDIO_FORMAT_AC3);
            } else if (aml_dev->optical_format == AUDIO_FORMAT_MAT) {
                ms12_latency_pipeline = dolby_ms12_get_latency(ms12, AUDIO_FORMAT_MAT);
            }
        }

        ms12_latency_pipeline = calc_frame_to_latency(ms12_latency_pipeline, latency_format);
        ms12_ltcy += ms12_latency_pipeline;

        if (aml_dev->sink_format == AUDIO_FORMAT_PCM_16_BIT) {
            ms12_ltcy += ms12_latency_dap;
        }

        /* if arc is connected and format setting is "Passthrough", bypass MS12 */
        if (is_arc_connected(aml_dev) && aml_dev->digital_audio_mode == AML_DIGITAL_AUDIO_MODE_BYPASS)
            ms12_ltcy = 0;

        patch->audio_latency.ms12_latency = ms12_ltcy;
        ALOGV("  audio ms12 latency = %d, format = 0x%x", ms12_ltcy, format);
    } else {
        patch->audio_latency.ms12_latency = 0;
    }

    if (pcm) {
        ret = pcm_ioctl(pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        if (ret >= 0) {
            alsa_out_i2s_ltcy = frames / SAMPLE_RATE_MS;
        }

        patch->audio_latency.alsa_i2s_out_latency = alsa_out_i2s_ltcy;
        ALOGV("  audio_hw_primary audio i2s latency = %d", alsa_out_i2s_ltcy);
    } else {
        alsa_out_i2s_ltcy = 40;
        patch->audio_latency.alsa_i2s_out_latency = 0;
    }

    if (aml_dev->alsa_handle[DIGITAL_DEVICE]) {
        aml_alsa_output_getinfo(aml_dev->alsa_handle[DIGITAL_DEVICE],
                                OUTPUT_INFO_DELAYFRAME,
                                (alsa_output_info_t *)&alsa_out_spdif_ltcy);
        patch->audio_latency.alsa_spdif_out_latency = alsa_out_spdif_ltcy;
        ALOGV("  audio spdif latency = %d", alsa_out_spdif_ltcy);
    } else {
        alsa_out_spdif_ltcy = 40;
        patch->audio_latency.alsa_spdif_out_latency = 0;
    }

    if (in && in->pcm) {
        ret = pcm_ioctl(in->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        if (ret >= 0) {
            frames = frames%(in->config.period_size*in->config.period_count);
            alsa_in_ltcy = calc_frame_to_latency(frames, patch->aformat);
        }
        patch->audio_latency.alsa_in_latency = alsa_in_ltcy;
        ALOGV("  audio alsa in latency = %d", alsa_in_ltcy);
    } else {
        patch->audio_latency.alsa_in_latency = 0;
    }

    if (aml_dev->sink_format == AUDIO_FORMAT_PCM_16_BIT) {
        if ((eDolbyMS12Lib == aml_dev->dolby_lib_type) &&
             aml_dev->ms12.dolby_ms12_enable &&
             aml_dev->ms12_out)
            out_path_ltcy += spk_tuning_ltcy;
        else
            out_path_ltcy = alsa_out_i2s_ltcy + spk_tuning_ltcy;
        alsa_output_latency = alsa_out_i2s_ltcy;
        /* In AVR case, for PCM only AVR or UI setting to PCM */
        /* add more 10ms AVR latency */
        if (aml_dev->cur_out_devices & AUDIO_DEVICE_OUT_HDMI_ARC) {
            alsa_output_latency += AVR_LATENCY_PCM;
        }
    } else if (aml_dev->sink_format == AUDIO_FORMAT_AC3 ||
            aml_dev->sink_format == AUDIO_FORMAT_E_AC3 ||
            aml_dev->sink_format == AUDIO_FORMAT_MAT) {
        if ((aml_dev->optical_format == AUDIO_FORMAT_AC3) ||
            (aml_dev->optical_format == AUDIO_FORMAT_E_AC3)) {
            /* For dd/ddp output of AVR, add more 80ms latency */
            out_path_ltcy = alsa_out_spdif_ltcy + AVR_LATENCY;
            alsa_output_latency = alsa_out_spdif_ltcy;
        } else if (aml_dev->optical_format == AUDIO_FORMAT_MAT) {
            /* For mat output of AVR, add more 20ms latency */
            out_path_ltcy = alsa_out_spdif_ltcy + AVR_RAW_PCM_LATENCY;
            alsa_output_latency = alsa_out_spdif_ltcy;
        } else {
            out_path_ltcy = alsa_out_spdif_ltcy;
            alsa_output_latency = alsa_out_spdif_ltcy;
        }
    }
    if ((aml_dev->out_device & AUDIO_DEVICE_OUT_ALL_A2DP) || (aml_dev->out_device &  AUDIO_DEVICE_OUT_ALL_USB)) {
        out_path_ltcy += BT_PATH_EXTRA_LATENCY;
    }
    patch->audio_latency.out_path_latency = out_path_ltcy;

    /* calc whole path latency considering with format */
    in_path_ltcy = alsa_in_ltcy + rbuf_ltcy + ms12_ltcy;
    out_path_ltcy += smrbuf_ltcy;
    whole_path_ltcy = in_path_ltcy + out_path_ltcy;

    if (latency_details) {
        sprintf(latency_details, "alsa in:%d rbuf:%d ms12:%d mixer rbuf:%d alsa out:%d "
                "speak tuning rbuf:%d",
                alsa_in_ltcy, rbuf_ltcy, ms12_ltcy, smrbuf_ltcy, alsa_output_latency,
                spk_tuning_ltcy);
    }
    patch->audio_latency.total_latency = whole_path_ltcy;
    return whole_path_ltcy;
}

int aml_dev_sample_video_path_latency(struct aml_audio_patch *patch)
{
    struct aml_audio_device *aml_dev;
    int vltcy = 0;
    aml_dev = (struct aml_audio_device *)patch->dev;


    patch->max_video_latency = get_tvin_max_delay(&aml_dev->alsa_mixer);
    if (patch->max_video_latency <= 0) {
        return -1;
    }

    patch->min_video_latency = get_tvin_min_delay(&aml_dev->alsa_mixer);
    if (patch->min_video_latency <= 0) {
        return -1;
    }

    vltcy = get_tvin_delay(&aml_dev->alsa_mixer);

    return vltcy;
}

static inline int calc_diff(int altcy, int vltcy)
{
    return altcy - vltcy;
}

int aml_dev_avsync_diff_in_path(struct aml_audio_patch *patch, int *Vltcy, int *Altcy, char *latency_details)
{
    struct aml_audio_device *aml_dev;
    int altcy = 0, vltcy = 0;
    int src_diff_err = 0;
    int ret = 0;

    if (!patch || !Vltcy || !Altcy) {
        ret = -EINVAL;
        goto err;
    }
    aml_dev = (struct aml_audio_device *)patch->dev;

    /* if i2s output and input are not ready, skip avsync*/
    struct pcm *pcm_handle_i2s = aml_dev->pcm_handle[I2S_DEVICE];
    struct aml_stream_in *in = aml_dev->active_input;
    void *pcm_handle_spdif = aml_dev->alsa_handle[DIGITAL_DEVICE];


    if (!in || !in->pcm) {
        ret = -INPUT_ERROR;
        goto err;
    }

    check_skip_frames(aml_dev);

    vltcy = aml_dev_sample_video_path_latency(patch);
    if (vltcy < 0) {
        ret = -VIDEO_ERROR;
        goto err;
    }
    *Vltcy = vltcy;

    altcy = aml_dev_sample_audio_path_latency(aml_dev, latency_details);
    *Altcy = altcy + src_diff_err;

    // FIXME: should be careful of overflow of latency_details
    int len = strlen(latency_details);
    sprintf(&latency_details[len], " video:%d", vltcy);
    ALOGV("  altcy: %dms, vltcy: %dms\n\n", altcy, vltcy);

    return 0;

err:
    return ret;
}

static inline void aml_dev_accumulate_avsync_diff(struct aml_audio_patch *patch, int vltcy, int altcy)
{
    patch->vltcy += vltcy;
    patch->altcy += altcy;
    patch->avsync_sample_accumulated++;
    patch->average_vltcy = patch->vltcy / patch->avsync_sample_accumulated;
    patch->average_altcy = patch->altcy / patch->avsync_sample_accumulated;

    ALOGV("  latency status[%d]: average average_vltcy = %dms, average_altcy = %dms\n\n",
            patch->avsync_sample_accumulated, patch->average_vltcy, patch->average_altcy);
}

static int aml_dev_tune_video_path_latency(struct aml_mixer_handle *mixer_handle, unsigned int video_val)
{
    int ret = 0;

    ret = aml_mixer_ctrl_set_int(mixer_handle, AML_MIXER_ID_TVIN_VIDEO_DELAY, video_val);

    return ret;
}

static inline void aml_dev_avsync_reset(struct aml_audio_patch *patch)
{
    patch->avsync_sample_accumulated = 0;
    patch->vltcy = 0;
    patch->average_vltcy = 0;
    patch->need_do_avsync = false;
    patch->is_avsync_start = false;
    patch->timeout_avsync_cnt = 0;
    patch->altcy = 0;
    patch->average_altcy = 0;
    patch->max_video_latency = 0;
    patch->min_video_latency = 0;
}

int aml_dev_try_avsync(struct aml_audio_patch *patch)
{
    int vltcy = 0, factor, altcy = 0;
    struct aml_audio_device *aml_dev;
    struct audio_stream_in *in;
    int ret = 0;

    if (!patch) {
        return 0;
    }
    aml_dev = (struct aml_audio_device *)patch->dev;
    in = (struct audio_stream_in *)aml_dev->active_input;
    factor = (patch->aformat == AUDIO_FORMAT_E_AC3) ? 2 : 1;

    /* if Aux-in has no video-in module, no need do av sync */
    if (is_same_patch_src(aml_dev, SRC_LINEIN) && get_tvin_delay(&aml_dev->alsa_mixer) < 0) {
        patch->need_do_avsync = false;
        return 0;
    }

    char latency_details[256] = {0};
    ret = aml_dev_avsync_diff_in_path(patch, &vltcy, &altcy, latency_details);
    if (ret < 0) {
        /* timeout to wait video stability, don't do avsync */
        patch->timeout_avsync_cnt++;
        usleep(10*1000);
        if (patch->timeout_avsync_cnt > AVSYNC_TIMEOUT_CNT) {
            aml_dev_avsync_reset(patch);
            ALOGI(" timeout to tune avsync! error status = %d", ret);
        }
        return 0;
    }

    if (patch->is_avsync_start == false) {
        patch->is_avsync_start = true;
        /*flush the alsa input buffer*/
        aml_alsa_input_flush(in);
        ALOGV("  /* start calc the average latency of audio & video */");
    }

    aml_dev_accumulate_avsync_diff(patch, vltcy, altcy);

    int tune_val = patch->average_altcy;
    int user_tune_val = 0;//aml_audio_get_src_tune_latency(aml_dev->patch_src);
    int seek_duration_ret = 0;
    int seek_duration = tune_val;
    int avDiff = 0;
    int sm_tune_val = 0;

    if (patch->avsync_sample_accumulated >= AVSYNC_SAMPLE_MAX_CNT) {
        tune_val += user_tune_val;

        avDiff = calc_diff(tune_val, patch->min_video_latency);

        ALOGD("  --vmax latency = [%dms], vmin latency = [%dms], vltcy = [%dms], altcy = [%dms], altcy - vmin = [%dms]",
                patch->max_video_latency, patch->min_video_latency, patch->average_vltcy, tune_val, avDiff);
        /* if min video latency is larger than audio latency, seek audio buffer to enlarge the audio delay */
        if (avDiff < 0) {
#if 0
            if (((aml_dev->cur_out_devices & AUDIO_DEVICE_OUT_SPEAKER) != 0) &&
                (patch->aformat == AUDIO_FORMAT_AC3 || patch->aformat == AUDIO_FORMAT_E_AC3 ||
                patch->aformat == AUDIO_FORMAT_MAT || patch->aformat == AUDIO_FORMAT_DOLBY_TRUEHD))
            {
                seek_duration_ret = ringbuffer_seek_for_raw_data(patch, avDiff);
                if (seek_duration_ret == 0)
                {
                    tune_val = patch->min_video_latency;
                }
            }
            else
#endif
            {
                seek_duration_ret = ringbuffer_seek(patch, avDiff);
                if (audio_is_linear_pcm(patch->aformat) && (aml_dev->cur_out_devices & AUDIO_DEVICE_OUT_SPEAKER)) {
                    ret = ringbuffer_seek(patch, DELAY_DIFF);
                    if (ret >= 0)
                        AM_LOGE("Failed to make up the delay, ret = %d", ret);
                }
            }
        } else if (patch->audio_latency.ringbuffer_latency > AVSYNC_RINGBUFFER_MIN_LATENCY) {
            if (((aml_dev->cur_out_devices & AUDIO_DEVICE_OUT_SPEAKER) != 0) &&
                (patch->aformat == AUDIO_FORMAT_AC3 || patch->aformat == AUDIO_FORMAT_E_AC3 ||
                patch->aformat == AUDIO_FORMAT_MAT || patch->aformat == AUDIO_FORMAT_DOLBY_TRUEHD))
            {
                 seek_duration_ret = ringbuffer_seek_for_raw_data(patch, avDiff);
            }
            else
            {
                 /* if it need reduce audio latency, first do ringbuffer seek */
                 int valid_tune_space = patch->audio_latency.ringbuffer_latency - AVSYNC_RINGBUFFER_MIN_LATENCY;
                 seek_duration = (avDiff < valid_tune_space) ? avDiff : valid_tune_space;
                 seek_duration_ret = ringbuffer_seek(patch, seek_duration);
            }
        }
        tune_val -= seek_duration_ret;

        /* for submix ringbuffer tuning */
        if (aml_dev->dolby_lib_type == eDolbyDcvLib && aml_dev->useAudioMixer) {
                sm_tune_val = avDiff - seek_duration_ret;
                seek_duration_ret = 0;
                if (sm_tune_val < 0) {
                    seek_duration_ret = smringbuffer_seek(patch, sm_tune_val);
                } else if (patch->audio_latency.smringbuffer_latency > AVSYNC_RINGBUFFER_MIN_LATENCY) {
                    /* if it need reduce audio latency, first do submix ringbuffer seek*/
                    int valid_tune_space = patch->audio_latency.smringbuffer_latency - AVSYNC_RINGBUFFER_MIN_LATENCY;
                    seek_duration = (sm_tune_val < valid_tune_space) ? sm_tune_val : valid_tune_space;
                    seek_duration_ret = smringbuffer_seek(patch, seek_duration);
                    ALOGD("%s(), seek_duration_ret:%d, tune_val:%d", __func__, seek_duration_ret, tune_val);
                }
                tune_val -= seek_duration_ret;
        }

        vltcy = aml_dev_sample_video_path_latency(patch);
        altcy = aml_dev_sample_audio_path_latency(aml_dev, latency_details);

        if (tune_val > patch->max_video_latency) {
            tune_val = patch->max_video_latency;
        } else if (tune_val < patch->min_video_latency) {
            tune_val = patch->min_video_latency;
        }

        if ((aml_dev->out_device & AUDIO_DEVICE_OUT_ALL_A2DP) || (aml_dev->out_device &  AUDIO_DEVICE_OUT_ALL_USB)) {
            tune_val = patch->max_video_latency;
        }

        if (patch->max_video_latency != patch->min_video_latency)
        {
            ret = aml_dev_tune_video_path_latency(&aml_dev->alsa_mixer, tune_val);
        }
        ALOGD("  --start avsync, tuning video total latency: value [%dms], real vltcy [%dms], real altcy [%dms]",
                tune_val, vltcy, altcy);

        aml_dev_avsync_reset(patch);
    }
    return 0;
}

