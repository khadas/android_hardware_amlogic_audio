/*
* Copyright 2023 Amlogic Inc. All rights reserved.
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

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <fcntl.h>
#include <time.h>
#include <inttypes.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <utils/Timers.h>
#include <cutils/log.h>
#include <cutils/atomic.h>
#include <hardware/audio.h>
#include <aml_data_utils.h>
#include <audio_utils/channels.h>
#if ANDROID_PLATFORM_SDK_VERSION >= 25 // 8.0
#include <system/audio-base.h>
#endif

#include "audio_hw.h"
#include "aml_audio_stream.h"
#include "audio_hw_utils.h"
#include "aml_audio_timer.h"
#include "alsa_config_parameters.h"
#include "tv_patch_avsync.h"
#include "aml_ng.h"
#include "alsa_device_parser.h"
#include "tv_patch_ctrl.h"
#include "tv_patch.h"
#include "device_patch_mgr.h"
#include "audio_hw_resource_mgr.h"
#include "component_noise_gate.h"
#include "tv_private_object.h"
#include "dolby_lib_api.h"
#include "spdif_encoder_api.h"
#include "audio_port.h"
#include "aml_audio_device_manager.h"
#include "audio_hw_ms12_v2.h"
#include <cutils/properties.h>

void audio_digital_input_format_check(struct aml_audio_patch *patch)
{
    struct aml_stream_out *aml_out = patch->output_stream;
    struct aml_audio_device *adev = NULL;
    audio_format_t cur_aformat;

    if (!aml_out)
        return;

    adev = aml_out->dev;

    if (aml_out->is_tv_src_stream && IS_DIGITAL_IN_HW(patch->input_src)) {
        cur_aformat = audio_parse_get_audio_type (patch->audio_parse_para);
        if (audio_is_linear_pcm(cur_aformat)) {
            cur_aformat = get_primary_out_format(adev);
        }
        if (cur_aformat != patch->aformat || is_audio_parse_fmt_change(patch->audio_parse_para)) {
            ALOGI ("HDMI/SPDIF/EARCin input format changed from %#x to %#x   hal_format changed from %#x to %#x\n", patch->aformat, cur_aformat, aml_out->hal_format, cur_aformat);
            patch->aformat = cur_aformat;
            //FIXME: if patch audio format change, the hal_format need to redefine.
            //then the out_get_format() can get it.
            if (cur_aformat != AUDIO_FORMAT_PCM_16_BIT && cur_aformat != AUDIO_FORMAT_PCM_32_BIT) {
                aml_out->hal_format = AUDIO_FORMAT_IEC61937;
                patch->IEC61937_format = true;
            } else {
                aml_out->hal_format = cur_aformat ;
                patch->IEC61937_format = false;
            }
            aml_out->digital_input_fmt_change = true;
            patch->mode_reconfig_flag = true;
            aml_out->hal_channel_mask = audio_parse_get_audio_out_channel_mask(patch->audio_parse_para);
            ALOGI ("%s hal_channel_mask %#x, mode_reconfig_flag %d\n", __FUNCTION__, aml_out->hal_channel_mask, patch->mode_reconfig_flag);
            /* reset audio patch ringbuffer */
            ring_buffer_reset(&patch->aml_ringbuffer);
            adev->spdif_encoder_init_flag = false;

            //set format change flag
            patch->format_change = true;
            patch->input_teardown_over = false;
            patch->output_teardown_over = false;
            clear_audio_parse_fmt_change(patch->audio_parse_para);
            AM_LOGI("+++set format change flag:%d", patch->format_change);
        }
    }
}

static bool reconfig_stream_param(struct aml_stream_in *stream_in, struct aml_audio_patch *patch)
{
    int period_size = DEFAULT_CAPTURE_PERIOD_SIZE;
    int period_count = CAPTURE_PERIOD_COUNT;
    int buf_size = 0;
    int channel = 2;
    int ring_buffer_size;
    ring_buffer_t *ringbuffer = NULL;
    int read_bytes = 0, ret = 0;
    int channel_count = audio_channel_count_from_in_mask(stream_in->hal_channel_mask);

    if (patch) {
        ring_buffer_size = patch->ringbuffer_size;
        buf_size = ring_buffer_size;
        ringbuffer = & (patch->aml_ringbuffer);
    }

    read_bytes = stream_in->config.period_size * audio_stream_in_frame_size(&stream_in->stream);
    ret = aml_audio_check_and_realloc((void **)&patch->in_buf, &patch->in_buf_size, read_bytes);
    R_CHECK_RET(ret, "alloc patch->in_buf size:%d fail", read_bytes);

    if (patch->input_src != AUDIO_DEVICE_IN_HDMI && patch->input_src != AUDIO_DEVICE_IN_HDMI_ARC)
        return 0;

    if (patch->input_src == AUDIO_DEVICE_IN_HDMI) {
        stream_in->tv_param.audio_packet_type = patch->param_config.audio_packet_type_tmp;

        ALOGI("%s Reconfig stream parameters audio_packet_type %d change_to_none_HBR %d size %d", __func__, stream_in->tv_param.audio_packet_type, patch->param_config.change_to_none_HBR, ringbuffer->size);

        if (stream_in->tv_param.audio_packet_type == AUDIO_PACKET_HBR) {
            // if it is high bitrate bitstream, use PAO and increase the buffer size
            period_size = DEFAULT_CAPTURE_PERIOD_SIZE * 4;
            // increase the buffer size
            buf_size = ring_buffer_size * 8;
            channel = 8;
            if (patch->param_config.change_to_HBR) {
                stream_in->tv_param.is_HBR_stream = true;
                patch->param_config.change_to_HBR = false;
            }
        } else if (audio_is_linear_pcm(stream_in->hal_format) && channel_count > 2) {
            //do 8 times in_buf_size for ringbuffer_size, this is for multi ch pcm.
            period_size = DEFAULT_CAPTURE_PERIOD_SIZE;
            //ring_buffer_size = patch->in_buf_size * 8;
            buf_size = patch->in_buf_size * 8;
            channel = audio_parse_get_audio_in_channel_count(patch->audio_parse_para);
            patch->chann_allocation = audio_parse_get_audio_channel_allocation(patch->audio_parse_para);
            AM_LOGI(" channel_count:%d, update ring_buffer_size to %d", channel_count, buf_size);
        } else {
            period_size = DEFAULT_CAPTURE_PERIOD_SIZE;
            // reset to original one
            buf_size = ring_buffer_size;
        }

        if (patch->param_config.change_to_none_HBR) {
            period_size = DEFAULT_CAPTURE_PERIOD_SIZE;
            // reset to original one
            buf_size = ring_buffer_size;
            channel = 2;
            patch->param_config.change_to_none_HBR = false;
        }
    } else if (patch->input_src == AUDIO_DEVICE_IN_HDMI_ARC) {
        int type = audio_parse_get_audio_type_direct(patch->audio_parse_para);

        patch->input_sample_rate = 48000;
        if (type == MULTICH_LPCM) {
            channel = 8;
            buf_size = patch->in_buf_size * 3;
            if (patch->input_sample_rate > 96000) {
                period_size = DEFAULT_CAPTURE_PERIOD_SIZE * 4;
            } else if (patch->input_sample_rate > 48000) {
                period_size = DEFAULT_CAPTURE_PERIOD_SIZE * 2;
            }
        } else if (type == LPCM) {
            buf_size = DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT * 4;
        } else if (type == MAT) {
            buf_size = ring_buffer_size * 8;
            period_count = 16;
        } else {
            period_count = 16;
            buf_size = ring_buffer_size;
        }
        /* update rate to SW resampler */
        patch->input_sample_rate = audio_parse_get_audio_samplerate(patch->audio_parse_para);
        AM_LOGD("audio type:%d, samplerate:%d", type, patch->input_sample_rate);
    }

    if (ringbuffer) {
        ring_buffer_reset_size(ringbuffer, buf_size);
    }
    stream_in->config.period_size = period_size;
    stream_in->config.period_count = period_count;
    stream_in->config.channels = channel;

    return 0;
}

bool check_stream_reconfigure(struct aml_stream_in *stream_in, struct aml_audio_patch *patch)
{
     if (patch && (patch->input_src == AUDIO_DEVICE_IN_HDMI) && is_data_packet_changed(stream_in)) {
         if (stream_in->tv_param.cur_audio_packet_type == AUDIO_PACKET_HBR) {
             stream_in->tv_param.change_to_HBR_stream = true;
             ALOGI("%s Change to HBR stream %d", __func__, stream_in->tv_param.change_to_HBR_stream);
             return true;
         } else if (stream_in->tv_param.is_HBR_stream && stream_in->tv_param.cur_audio_packet_type == AUDIO_PACKET_AUDS) {
             ALOGI("%s Change to none HBR stream", __func__);
             return true;
         }
     }

     return false;
}

void update_tv_stream_info(struct aml_audio_device *adev, struct audio_stream_out *stream, struct aml_audio_patch *patch)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    bool need_reconfig_samplerate = false;

    if (aml_out->digital_input_fmt_change) {
        ALOGI("%s() update tv stream configuration", __func__);
        aml_out->tv_param.need_reconfig_output = true;
        aml_out->tv_param.need_reset_decoder = true;
        need_reconfig_samplerate = true;

        // HDMI input && HDMI ARC output case, when input format change, output format need also change
        // for example: hdmi input DD+ => DD,  HDMI ARC DD +=> DD
        // so we need to notify to reset spdif output format here.
        // adev->spdif_encoder_init_flag will be checked elsewhere when doing output.
        // and spdif_encoder will be initialize by correct format then.
        if (aml_out->spdifenc_init) {
            aml_spdif_encoder_close(aml_out->spdifenc_handle);
            aml_out->spdifenc_handle = NULL;
            aml_out->spdifenc_init = false;
        }
    } else {
        need_reconfig_samplerate = false;
    }

    if (adev->dtslib_bypass_enable || adev->dcvlib_bypass_enable) {
        int cur_samplerate = audio_parse_get_audio_samplerate(patch->audio_parse_para);
        if (cur_samplerate != patch->input_sample_rate || need_reconfig_samplerate) {
            ALOGI ("HDMI/SPDIF input samplerate from %d to %d, or need_reconfig_samplerate\n",
                    patch->input_sample_rate, cur_samplerate);
            patch->input_sample_rate = cur_samplerate;
            if (patch->aformat == AUDIO_FORMAT_DTS ||  patch->aformat == AUDIO_FORMAT_DTS_HD) {
                if (aml_out->hal_format == AUDIO_FORMAT_IEC61937) {
                    if (cur_samplerate == 44100 || cur_samplerate == 32000) {
                        aml_out->config.rate = cur_samplerate;
                    } else {
                        aml_out->config.rate = 48000;
                    }
                }
            } else if (patch->aformat == AUDIO_FORMAT_AC3) {
                if (aml_out->hal_format == AUDIO_FORMAT_IEC61937) {
                    aml_out->config.rate = cur_samplerate;
                }
            } else if (patch->aformat == AUDIO_FORMAT_E_AC3) {
                if (aml_out->hal_format == AUDIO_FORMAT_IEC61937) {
                    if (cur_samplerate == 192000 || cur_samplerate == 176400) {
                        aml_out->config.rate = cur_samplerate / 4;
                    } else {
                        aml_out->config.rate = cur_samplerate;
                    }
                }
            } else {
                aml_out->config.rate = 48000;
            }
            ALOGI("adev->dtslib_bypass_enable :%d,adev->dcvlib_bypass_enable:%d, aml_out->config.rate :%d\n",adev->dtslib_bypass_enable,
            adev->dcvlib_bypass_enable,aml_out->config.rate);
        }
    }
}

void set_start_threshold_for_ms12(struct aml_stream_out *aml_out)
{
    audio_format_t hal_internal_format = ms12_get_audio_hal_format(aml_out->hal_internal_format);
    struct aml_audio_patch *patch = aml_out->tv_param.patch;
    struct aml_audio_device *adev = aml_out->dev;

    if (patch && patch->input_src == AUDIO_DEVICE_IN_HDMI) {
        int start_threshold = 0;

        if (hal_internal_format == AUDIO_FORMAT_PCM_16_BIT || hal_internal_format == AUDIO_FORMAT_PCM_32_BIT) {
            if (patch->input_src == AUDIO_DEVICE_IN_HDMI && is_game_mode(adev, patch))
                start_threshold = 256 * 2;
            else
                start_threshold = 512;
        } else {
            start_threshold = 1536;
        }
        /* For MAT HBR, set ms12 start threshold about 2 frames */
        set_ms12_set_main_start_threshold(&aml_out->stream, start_threshold);
        ALOGI("hdmi in  format:%s case, set start threshold %d",  audioFormat2Str(hal_internal_format), start_threshold);
    } else if (patch && patch->input_src == AUDIO_DEVICE_IN_HDMI_ARC) {
        //ARC/EARC IN need low latency, user syncpolicy precise control of buffer cache.
        patch->async_policy.audiopolicy = HDMI_SYNC_AUDIO_INSERT;
        patch->async_policy.drop_frames = 0;
        patch->async_policy.insert_frames = 0;
        if (hal_internal_format == AUDIO_FORMAT_MAT) {
            patch->async_policy.insert_frames = 768;
        } else if (hal_internal_format == AUDIO_FORMAT_AC3 || hal_internal_format == AUDIO_FORMAT_E_AC3) {
            patch->async_policy.insert_frames = 512;
        } else if (hal_internal_format == AUDIO_FORMAT_PCM_16_BIT || hal_internal_format == AUDIO_FORMAT_PCM_32_BIT) {
            patch->async_policy.insert_frames = 512;
        }
        set_ms12_set_main_start_threshold(&aml_out->stream, 0);
        ALOGI("arc/earc in ddp/mat case, set policy %d, drop_frames %d, insert_frames %d", patch->async_policy.audiopolicy, patch->async_policy.drop_frames, patch->async_policy.insert_frames);
    }
}


/*==================================patch & threadloops=========================================*/
// buffer/period ratio, bigger will add more latency
int teardown_input_format_change(struct aml_audio_patch *patch, struct audio_stream_in *old_stream, struct audio_stream_in **new_stream)
{
    struct audio_config stream_config;
    struct aml_stream_in *old_aml_in = (struct aml_stream_in *)old_stream;
    struct audio_stream_in *stream_in = NULL;
    struct aml_stream_in *new_aml_in = NULL;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)patch->dev;
    int ret = 0;
    patch->param_config.audio_packet_type_tmp = AUDIO_PACKET_AUDS;

    if (!old_stream) {
        AM_LOGW("old_stream_in is NULL, return!");
        return -1;
    }

    if (audio_is_linear_pcm(patch->aformat)) {
        stream_config.sample_rate = patch->in_sample_rate;
        stream_config.channel_mask = audio_parse_get_audio_in_channel_mask(patch->audio_parse_para);
        stream_config.format = patch->aformat;
        AM_LOGI("old_format:%x new_format:%x chmask %#x samplerat %d for PCM", old_aml_in->hal_format,
                stream_config.format, stream_config.channel_mask, stream_config.sample_rate);
    } else {
        stream_config.sample_rate = patch->in_sample_rate;
        stream_config.channel_mask = patch->in_chanmask;
        stream_config.format = AUDIO_FORMAT_PCM_16_BIT;
        AM_LOGI("old_format:%x new_format:%x channel_mask:0x%x for RAW", old_aml_in->hal_format, stream_config.format, stream_config.channel_mask);
    }

    if (patch->input_src == AUDIO_DEVICE_IN_HDMI) {
       if (!old_aml_in->tv_param.change_to_HBR_stream && !audio_is_linear_pcm(patch->aformat) && old_aml_in->hal_format == AUDIO_FORMAT_PCM_16_BIT) {
           /* Case 1: This modification can works in one special case. The channel status still indicate HBR type when stop playback for HBR stream. */
           /* At this time, it needs to reconfigure ALSA device for HBR stream if the stream change to raw data again. */

           /* Case 2: This modification can works in another special case. The channel status change from HBR type to AUDS when it still plays raw data stream. */
           /* At this time, it needs to reconfigure ALSA device for AUDS stream again.*/
           if (!old_aml_in->tv_param.is_HBR_stream && old_aml_in->tv_param.cur_audio_packet_type == AUDIO_PACKET_HBR) {                         /* Case 1 */
               old_aml_in->tv_param.change_to_HBR_stream = true;
               AM_LOGI("Audio packet type is still HBR, change to HBR stream");
           } else if (old_aml_in->tv_param.is_HBR_stream && old_aml_in->tv_param.cur_audio_packet_type == AUDIO_PACKET_AUDS) {                  /* Case 2 */
               AM_LOGI("Audio packet type change to AUDS now when it also indicates HBR stream.");
           } else {
               *new_stream = old_stream;
               AM_LOGW("StreamIn already foramt:AUDIO_FORMAT_PCM_16_BIT for RAW patch->foramt:%x", patch->aformat);
               return 0;
           }
       }

       if (old_aml_in->hal_format == AUDIO_FORMAT_PCM_32_BIT && stream_config.format == AUDIO_FORMAT_PCM_16_BIT &&
                 old_aml_in->tv_param.cur_audio_packet_type == AUDIO_PACKET_HBR) {
           old_aml_in->tv_param.change_to_HBR_stream = true;
           ALOGI("%s Format Change to HBR stream", __func__);
       }
        /* For HDMI case, it needs to change stream to 16bit to reconfigure ALSA device first when it switch to HBR stream. */
        if (old_aml_in->tv_param.change_to_HBR_stream) {
            stream_config.format = AUDIO_FORMAT_PCM_16_BIT;
            patch->param_config.change_to_HBR = old_aml_in->tv_param.change_to_HBR_stream;
        }

        /* For HDMI case, it needs to update packet type to the new stream. */
        patch->param_config.audio_packet_type_tmp = old_aml_in->tv_param.cur_audio_packet_type;

        /* It needs to reconfigure alsa device when it switch from HBR stream to none HBR stream. */
        if (old_aml_in->tv_param.is_HBR_stream) {
            patch->param_config.change_to_none_HBR = true;
            ALOGI("%s Change to none HBR stream %d", __func__, patch->param_config.change_to_none_HBR);
        }

        if (get_dev_pic_mode(aml_dev) == PQ_GAME) {
            struct low_latency_param *game_mode_param = get_game_mode_param(aml_dev);

            pthread_mutex_lock(&game_mode_param->game_mode_mutex);
            patch->game_mode_param.none_pcm_stream = true;
            update_game_mode_stream_info(aml_dev, patch);
            pthread_mutex_unlock(&game_mode_param->game_mode_mutex);
        }

    }
    do_input_standby(old_aml_in);
    adev_close_input_stream(patch->dev, old_stream);

    adev_open_input_stream(patch->dev, 0, patch->input_src, &stream_config, &stream_in, 0, "AML_TV_SOURCE", 0);
    if (ret < 0) {
        AM_LOGE("%s: open input steam failed ret = %d", __func__, ret);
        return -1;
    }

    new_aml_in = (struct aml_stream_in *)stream_in;

    reconfig_stream_param(new_aml_in, patch);
    if (is_game_mode(aml_dev, patch) && audio_is_linear_pcm(new_aml_in->hal_format)) {
        struct low_latency_param *game_mode_param = get_game_mode_param(aml_dev);

        pthread_mutex_lock(&game_mode_param->game_mode_mutex);
        patch->game_mode_param.none_pcm_stream = true;
        update_game_mode_stream_info(aml_dev, patch);
        patch->switch_to_multi_ch_pcm = true;
        pthread_mutex_unlock(&game_mode_param->game_mode_mutex);
        AM_LOGI("%s: Change to multi-channel pcm", __func__);
    }
    *new_stream = stream_in;
    return 0;
}

void *audio_patch_input_threadloop(void *data)
{
    struct aml_audio_patch *patch = (struct aml_audio_patch *)data;
    struct audio_hw_device *dev = patch->dev;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *) dev;
    ring_buffer_t *ringbuffer = & (patch->aml_ringbuffer);
    struct audio_stream_in *stream_in = NULL;
    struct patch_manager *patch_manager = get_patch_manager(aml_dev);
    struct low_latency_param *game_mode_param = get_game_mode_param(aml_dev);
    struct aml_stream_in *in;
    struct audio_config stream_config;
    struct timespec ts;
    int read_bytes;
    // FIXME: add calc for read_bytes;
    read_bytes = DEFAULT_CAPTURE_PERIOD_SIZE * CAPTURE_PERIOD_COUNT;
    int ret = 0, retry = 0;
    audio_format_t cur_aformat;
    int ring_buffer_size = 0;
    bool stable_flag = false;
    bool first_start = true;
    patch->read_size = 0;
    patch->sync_offset = -1;
    patch->start_mute = false;
    patch->mdelay = 0;
    int old_chip_with_hw_det = check_chip_name("t5d", 3, &aml_dev->alsa_mixer);
    unsigned char *buffer = NULL;
    patch->game_mode_param.s32PostMixPortId = -1;
    patch->game_mode_param.use_hw_mixer = false;
    patch->param_config.pcpd_fmt_hw = 0;
    patch->switch_to_multi_ch_pcm = false;

    ALOGI("++%s", __FUNCTION__);

    ALOGD("%s: enter", __func__);
    patch->chanmask = stream_config.channel_mask = patch->in_chanmask;
    patch->sample_rate = stream_config.sample_rate = patch->in_sample_rate;
    /*coverity[ missing_lock]*/
    patch->aformat = stream_config.format = patch->in_format;

    ret = adev_open_input_stream(patch->dev, 0, patch->input_src, &stream_config, &stream_in, 0, "AML_TV_SOURCE", 0);
    if (ret < 0) {
        ALOGE("%s: open input steam failed ret = %d", __func__, ret);
        return (void *)0;
    }

    in = (struct aml_stream_in *)stream_in;
    /* CVBS IN signal is stable very quickly, sometimes there is no unstable state,
     * we need to do ease in before playing CVBS IN at in_read func.
     */
    if (in->device & AUDIO_DEVICE_IN_LINE) {
        in->mute_flag = true;
    }

    patch->in_buf_size = read_bytes = in->config.period_size * audio_stream_in_frame_size(&in->stream);
    patch->in_buf = aml_audio_calloc(1, patch->in_buf_size);
    if (!patch->in_buf) {
        AM_LOGE("calloc failed,  patch->in_buf is null ");
        adev_close_input_stream(patch->dev, &in->stream);
        return (void *)0;
    }
    in->tv_param.patch = patch;
    AM_LOGI(" calloc in_buf:%p  size:%zu  period_size:%u, framesize:%zu", patch->in_buf, patch->in_buf_size, in->config.period_size, audio_stream_in_frame_size(&in->stream));

    prctl(PR_SET_NAME, (unsigned long)"audio_input_patch");
    aml_set_thread_sched_priority("audio_input_patch", patch->audio_input_threadID, AUDIO_FIFO_THREAD_DEFAULT_PRIORITY - 2);
    aml_audio_set_cpu_affinity(false);

    if (ringbuffer) {
        ring_buffer_size = ringbuffer->size;
        patch->ringbuffer_size = ring_buffer_size;
    }

    check_status_of_pcpd_monitor(aml_dev, patch);

    while (!patch->input_thread_exit) {
        int bytes_avail = 0;
        int period_mul = 1;
        int read_threshold = 0;

        if ((patch->format_change && !patch->input_teardown_over) || check_stream_reconfigure(in, patch)) {
            struct audio_stream_in *new_stream = NULL;
            pthread_mutex_lock(&patch->patch_lock);
            ret = teardown_input_format_change(patch, (struct audio_stream_in *)in, &new_stream);
            if (ret == 0) {
                in = (struct aml_stream_in *)new_stream;
                patch->input_teardown_over = true;
                in->tv_param.patch = patch;
            } else {
                AM_LOGE("old stream or new stream is NULL");
                pthread_mutex_unlock(&patch->patch_lock);
                break;
            }
            pthread_mutex_unlock(&patch->patch_lock);
            ring_buffer_reset(ringbuffer);
            //notify input teardown OK
            pthread_cond_signal(&patch->cond);
            AM_LOGE("---input handle format change over and reset ringbuffer, ret:%d", ret);
        }

        /* For HBR audio from hdmiin/earcin device, set read bytes size to 4 times */
        if (IS_DIGITAL_IN_HW(patch->input_src) &&
                (audio_parse_get_audio_packet_type(patch->audio_parse_para) == AUDIO_PACKET_HBR
                    || patch->param_config.spdif_fmt_hw == MAT
                    || patch->param_config.spdif_fmt_hw == DTSHD_MA)) {
            period_mul = 4;
            in->tv_param.read_mul_factor = HBR_MULTIPLIER;
        } else if (patch->aformat == AUDIO_FORMAT_E_AC3) {
            period_mul = 1;
            in->tv_param.read_mul_factor = EAC3_MULTIPLIER;
        } else if (patch->aformat == AUDIO_FORMAT_DTS_HD) {
            if (patch->param_config.hdmi_in_samplerate <= 48000) {
                in->tv_param.read_mul_factor = 2;
            } else {
                in->tv_param.read_mul_factor = EAC3_MULTIPLIER;
            }
            period_mul = 1;
        } else {
            period_mul = 1;
            in->tv_param.read_mul_factor = 2;
        }

        aml_check_pic_mode(patch);
        set_tv_game_mode(aml_dev, is_game_mode(aml_dev, patch));
        if (!is_game_mode(aml_dev, patch)) {
            read_bytes = DEFAULT_CAPTURE_PERIOD_SIZE * audio_stream_in_frame_size(&in->stream) * period_mul;
        } else {
            if (patch->game_mode_param.use_hw_mixer)
                read_bytes = (LOW_LATENCY_CAPTURE_PERIOD_SIZE / 2) * audio_stream_in_frame_size(&in->stream);
            else
                read_bytes = LOW_LATENCY_CAPTURE_PERIOD_SIZE * audio_stream_in_frame_size(&in->stream);
        }

        if (patch->input_src == AUDIO_DEVICE_IN_LINE) {
            read_threshold = 4 * read_bytes;
        } else if ((patch->input_src == AUDIO_DEVICE_IN_HDMI_ARC || patch->input_src == AUDIO_DEVICE_IN_SPDIF)
                && patch->aformat == AUDIO_FORMAT_AC3 && patch->input_sample_rate == 44100) {
            read_threshold = 2 * read_bytes;
        }

        // buffer size diff from allocation size, need to resize.
        if (patch->in_buf_size < (size_t)read_bytes) {
            ALOGI("%s: !!realloc in buf size from %zu to %d", __func__, patch->in_buf_size, read_bytes);
            patch->in_buf = aml_audio_realloc(patch->in_buf, read_bytes);
            if (!patch->in_buf) {
               break;
            }
            patch->in_buf_size = read_bytes;
            memset(patch->in_buf, 0, patch->in_buf_size);
        }
        /* SW resampler may change the buffer pointer */
        buffer = patch->in_buf;

        pthread_mutex_lock(&game_mode_param->game_mode_mutex);
        if (in->standby) {
            ret = start_input_stream(in);
            if (ret >= 0) {
                in->standby = 0;
            } else {
                AM_LOGE(" start_input_stream failed, and continue next !");
                pthread_mutex_unlock(&game_mode_param->game_mode_mutex);
                usleep(1000);
                continue;
            }
        }
        pthread_mutex_unlock(&game_mode_param->game_mode_mutex);

        bytes_avail = read_bytes;
        /* if audio is unstable, don't read data from hardware */
        stable_flag = check_tv_stream_signal(&in->stream, patch);
        if (!stable_flag) {
            /* case 1:we need keep read from arc so the format will be keep stable */
            /* case 2:For data type detect of hardware, it needs to read data from driver to help detecting quickly if it is HBR stream.   */
            if ((in->device & AUDIO_DEVICE_IN_HDMI_ARC) && patch->arc_layout_b) {
                input_stream_channels_adjust(&in->stream, patch, read_bytes, false);
            } else {
                ret = aml_alsa_input_read(&in->stream, patch->in_buf, read_bytes);
                enable_tv_mute(aml_dev, true);
            }
            memset(patch->in_buf, 0, bytes_avail);
            ring_buffer_clear(ringbuffer);
        } else {
            if (is_same_patch_src(aml_dev, SRC_HDMIIN) && in->tv_param.audio_packet_type == AUDIO_PACKET_AUDS && in->config.channels != 2) {
                if (is_tv_mute(aml_dev)) {
                    clear_buffer_for_avsync();
                    enable_tv_mute(aml_dev, false);
                }
                /* we now don't downmix multich pcm of input */
                if (is_game_mode(aml_dev, patch)) {
                    usleep(LOW_LATENCY_CAPTURE_PERIOD_SIZE / 48 * 1000);
                } else {
                    input_stream_channels_adjust(&in->stream, patch, read_bytes, false);
                }
            } else if (is_same_patch_src(aml_dev, SRC_ARCIN) && (patch->arc_layout_b || in->config.channels > 2)) {
                input_stream_channels_adjust(&in->stream, patch, read_bytes, false);
                buffer = input_stream_do_resample(&in->stream, patch->in_buf, &bytes_avail);
            }else {
                if (is_tv_mute(aml_dev)) {
                    clear_buffer_for_avsync();
                    enable_tv_mute(aml_dev, false);
                }

                aml_audio_trace_int("input_read_thread", read_bytes);

                if (is_game_mode(aml_dev, patch) &&
                    !patch->game_mode_param.use_hw_mixer) {
                    usleep(LOW_LATENCY_CAPTURE_PERIOD_SIZE / 48 * 1000);
                    memset(patch->in_buf, 0, read_bytes);
                } else {
                    ret = aml_alsa_input_read(&in->stream, patch->in_buf, read_bytes);
                    if (ret < 0) {
                        AM_LOGE("alsa read fail: %s", strerror(ret));
                        usleep(1000);
                        continue;
                    }
                }

                aml_audio_trace_int("input_read_thread", 0);

                if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                    aml_dump_audio_bitstreams("/data/vendor/audiohal/tv_read.raw", patch->in_buf, read_bytes);
                }

                if (IS_DIGITAL_IN_HW(patch->input_src) && !check_digital_in_stream_signal(&in->stream, patch)) {
                    memset(patch->in_buf, 0, bytes_avail);
                }

                if (!check_tv_stream_signal(&in->stream, patch)) {
                    ring_buffer_reset(ringbuffer);
                    memset(patch->in_buf, 0, bytes_avail);
                }
            }
        }

        if (patch->format_change && !patch->input_teardown_over) {
            AM_LOGI("+++ detect input format change, continue!");
            continue;
        }

        audio_pcpd_format_detect(patch->audio_parse_para);
        /* For chip T5D or older version chip, there is limitation to process data type detection in hardware design.*/
        /* So it needs to do process below to make data detection fast than before to avoid noise happen. */
        if (old_chip_with_hw_det && IS_DIGITAL_IN_HW(patch->input_src)) {
            cur_aformat = audio_parse_get_audio_type (patch->audio_parse_para);
            if (patch && patch->audio_parse_para && audio_is_linear_pcm(cur_aformat)) {
                audio_fmt_check(patch->audio_parse_para, patch->in_buf, bytes_avail);
            }
        }

        /*noise gate is only used in Linein 2ch audio input*/
        if (is_same_patch_src(aml_dev, SRC_LINEIN) && is_ng_enable(aml_dev)) {
            int sample_size = (in->config.format == PCM_FORMAT_S32_LE) ? sizeof(int32_t) : sizeof(int16_t);
            int ng_status = noise_gate_process(aml_dev, patch->in_buf, (bytes_avail/sample_size), sample_size);
            //ALOGD("noise gate status: %s, sample size = %d, sample count = %d",
            //    (ng_status == NG_MUTE) ? "mute" : "unmute", sample_size, bytes_avail/sample_size);
        }

        if (aml_dev->debug_flag) {
            ALOGI("++%s in read over read_bytes = %d, in_read returns = %d, threshold %d",
                     __FUNCTION__, read_bytes, bytes_avail, read_threshold);
        }
        if (bytes_avail > 0) {
            do {
                if (patch->input_src == AUDIO_DEVICE_IN_HDMI)
                {
                    pthread_mutex_lock(&in->lock);
                    reconfig_read_param_through_hdmiin(aml_dev, in, patch, ringbuffer, ring_buffer_size);
                    pthread_mutex_unlock(&in->lock);
                    if (!is_tv_mute(aml_dev) && is_game_mode(aml_dev, patch) && patch->game_mode_param.use_hw_mixer) {
                        if (patch->game_mode_param.is_mixer_inited) {
                            patch->game_mode_param.is_mixer_inited = false;
                            ALOGI("%s The first time of reading data for hw mixer", __FUNCTION__);
                        } else {
                            hdmiin_gamemode_audio_stream_write(patch, patch->in_buf, read_bytes);
                            if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                                aml_dump_audio_bitstreams("/data/vendor/audiohal/tv_hwmixer_write.raw", patch->in_buf, bytes_avail);
                            }
                        }
                        break;
                    }
                }

                if (!stable_flag) {
                    AM_LOGV(" hdmiin signal stable_flag:%d, so break this data", stable_flag);
                    break;
                }
                if (get_buffer_write_space(ringbuffer) >= bytes_avail) {
                    retry = 0;
                    aml_audio_trace_int("input_thread_write2buf", bytes_avail);
                    ret = ring_buffer_write(ringbuffer, buffer, bytes_avail, UNCOVER_WRITE);
                    if (is_game_mode(aml_dev, patch))
                        ring_buffer_clear(ringbuffer);
                    if (ret != bytes_avail) {
                        ALOGE("%s(), write buffer fails!", __func__);
                    } else {
                        if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                            aml_dump_audio_bitstreams("/data/vendor/audiohal/tv_input_ringbuf.raw", patch->in_buf, bytes_avail);
                        }
                    }
                    aml_audio_trace_int("input_thread_write2buf", 0);

                    /* for audio first start or read bytes size is more than output threshold, start output */
                    if (first_start || get_buffer_read_space(ringbuffer) >= read_threshold) {
                        pthread_cond_signal(&patch->cond);
                        first_start = false;
                    }
                } else {
                    retry = 1;
                    first_start = true;
                    /* if ringbuffer is full enough but no output, reset ringbuffer, wait a short while, go to read once more */
                    ALOGD("%s(), ring buffer no space to write, buffer free size:%d, need write size:%d, total buffer size:%d", __func__,
                        get_buffer_write_space(ringbuffer), bytes_avail, ringbuffer->size);
                    if (bytes_avail >= ringbuffer->size) {
                        AM_LOGE("****FATAL**** error(buffer too small): write size: %d >= buffer_size:%d, TEMP enlarge buffer size. Please check patch src: %#x, format: %#x buffer config",
                                bytes_avail, ringbuffer->size, patch->input_src, cur_aformat);
                        ret = ring_buffer_realloc(ringbuffer, bytes_avail * 2);
                        if (ret < 0) {
                            AM_LOGE("NO memory!");
                            break;
                        }
                    }

                    ring_buffer_reset(ringbuffer);//normally it should not run to here.
                    usleep(3000);
                }
            } while (retry && !patch->input_thread_exit);
        } else {
            ALOGV("%s(), read alsa pcm fails, to _read(%d), bytes_avail(%d)!",
                  __func__, read_bytes, bytes_avail);
            if (get_buffer_read_space(ringbuffer) >= bytes_avail) {
                pthread_cond_signal(&patch->cond);
            }
            usleep(3000);
        }

        //reset input teardown flag
        if (!patch->format_change) {
            patch->input_teardown_over = false;
        }
    }
    patch->output_thread_exit = 1;
    /* If quit input thread, there is no need to wait data for output thread. */
    pthread_cond_signal(&patch->cond);

    hdmiin_gamemode_audio_stream_deinit(aml_dev, patch);
    aml_dev->native_postprocess.effect_ctrl.is_low_latency_mode = false;

    /* converity[deref_after_free] */
    adev_close_input_stream(patch->dev, &in->stream);
    if (patch->in_buf) {
        aml_audio_free(patch->in_buf);
        patch->in_buf = NULL;
    }

    ALOGD("%s: exit", __func__);

    return (void *)0;
}

void do_fade_out_before_teardown_for_output(struct aml_audio_device *adev, struct aml_stream_out *aml_out)
{
    if (aml_out->is_tv_src_stream) {
        int fadeout_ms = property_get_int32("vendor.media.audio.tvsrc.fadeout.ms", AUDIO_FADEIN_TV_DURATION_MS);
        if (fadeout_ms > 0) {
            if (eDolbyMS12Lib == adev->dolby_lib_type) {
                set_ms12_decoder_mute(&aml_out->stream, true, fadeout_ms);
                usleep(AUDIO_FADEIN_TV_DURATION_1_MS * 1000);
                set_ms12_decoder_continuous_mute(&aml_out->stream, true);
                AM_LOGI("%s() fade out %dms before teardown (ms12)", __func__, fadeout_ms);
            } else {
                aml_audio_set_ease(aml_out, EaseOut, true);
                AM_LOGI("%s() fade out %dms before teardown (non-ms12)", __func__, fadeout_ms);
            }
        }
    }
}

int teardown_output_format_change(struct aml_audio_patch *patch, struct audio_stream_out *old_stream, struct audio_stream_out **new_stream)
{
    struct audio_config stream_config = AUDIO_CONFIG_INITIALIZER;
    struct audio_stream_out *stream_out = NULL;
    struct aml_stream_out *old_aml_out = (struct aml_stream_out *)old_stream;
    struct aml_stream_out *new_aml_out = NULL;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)patch->dev;
    int ret = 0;

    if (!old_stream) {
        AM_LOGW("Warning, old_stream_in is NULL, return!");
        return -1;
    }
    if (!audio_is_linear_pcm(patch->aformat) && old_aml_out->hal_format == AUDIO_FORMAT_PCM_16_BIT) {
        *new_stream = old_stream;
        AM_LOGW("StreamOut already foramt:AUDIO_FORMAT_PCM_16_BIT for RAW patch->foramt:%x", patch->aformat);
        return 0;
    }

    if (audio_is_linear_pcm(patch->aformat)) {
        stream_config.sample_rate = patch->out_sample_rate;
        stream_config.channel_mask = audio_parse_get_audio_out_channel_mask(patch->audio_parse_para);
        stream_config.format = patch->aformat;
        AM_LOGI("old_format:%x new_format:%x chmask: %#xfor PCM", old_aml_out->hal_format, stream_config.format, stream_config.channel_mask);
    } else {
        audio_format_t new_aformat = patch->aformat;
        stream_config.sample_rate = patch->out_sample_rate;
        stream_config.channel_mask = patch->out_chanmask;
        stream_config.format = new_aformat;
        stream_config.channel_mask = audio_parse_get_audio_out_channel_mask(patch->audio_parse_para);
        AM_LOGI("old_format:%x new_format:%x for RAW", old_aml_out->hal_format, stream_config.format);
    }

    do_fade_out_before_teardown_for_output(aml_dev, old_aml_out);
    do_output_standby_l((struct audio_stream *)old_aml_out);
    adev_close_output_stream_new(patch->dev, &old_aml_out->stream);

    ret = adev_open_output_stream_new(patch->dev,
                                      0,
                                      patch->output_src,
                                      AUDIO_OUTPUT_FLAG_DIRECT,
                                      &stream_config,
                                      &stream_out,
                                      "AML_TV_SOURCE");
    if (ret != 0) {
        AM_LOGE("%s: open input steam failed ret = %d", __func__, ret);
        return -1;
    }

    new_aml_out = (struct aml_stream_out *)stream_out;
    *new_stream = stream_out;

    if (is_dts_format(new_aml_out->hal_internal_format)) {
        if (new_aml_out->hal_internal_format == AUDIO_FORMAT_DTS_HD) {
            /* For DTS-HD case, needs enlarge buffer and start threshold to anti-xrun */
            patch->dts_pcm_config.period_count = 12;
            patch->dts_pcm_config.period_size = DEFAULT_PLAYBACK_PERIOD_SIZE;
            /* The maximum dts-hd frame duration is 4096 frames, needs to be greater than this to avoid underruns at the start.
             * When the 44.1K bitstream is resampled and aligned, the maximum frame size becomes 4608,
             * so the final adjusted value is 4864 = 4096 + 512 + 256.
             */
            patch->dts_pcm_config.start_threshold = 4864;
        } else {
            // reset to default
            patch->dts_pcm_config.period_count = DEFAULT_PLAYBACK_PERIOD_CNT;
            patch->dts_pcm_config.period_size = DEFAULT_PLAYBACK_PERIOD_SIZE;
            patch->dts_pcm_config.start_threshold = DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT;
        }

        if (audio_parse_get_audio_type_direct(patch->audio_parse_para) == DTSCD ) {
            patch->is_dtscd = true;
        } else {
            patch->is_dtscd = false;
        }

        new_aml_out->config.period_count = patch->dts_pcm_config.period_count;
        new_aml_out->config.period_size = patch->dts_pcm_config.period_size;
        new_aml_out->config.start_threshold = patch->dts_pcm_config.start_threshold;
        new_aml_out->is_dtscd = patch->is_dtscd;
    } else {
        aml_dev->dolby_lib_type = aml_dev->dolby_lib_type_last;
        // reset to default
        patch->dts_pcm_config.period_count = DEFAULT_PLAYBACK_PERIOD_CNT;
        patch->dts_pcm_config.period_size = DEFAULT_PLAYBACK_PERIOD_SIZE;
        patch->dts_pcm_config.start_threshold = DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT;
    }

    new_aml_out->digital_input_fmt_change = patch->format_change;

    return  0;
}

void *audio_patch_output_threadloop(void *data)
{
    struct aml_audio_patch *patch = (struct aml_audio_patch *)data;
    struct audio_hw_device *dev = NULL;
    struct audio_stream_out *stream_out = NULL;
    struct aml_stream_out *out = NULL;
    struct audio_config stream_config = AUDIO_CONFIG_INITIALIZER;
    struct timespec ts;
    int write_bytes = DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT;
    int ret;
    if (!patch) {
        ALOGE("%s: patch is NULL", __func__);
        return (void *)0;
    }

    patch->output_stream = NULL;
    dev = patch->dev;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *) dev;
    ring_buffer_t *ringbuffer = & (patch->aml_ringbuffer);

    ALOGD("%s: enter", __func__);
    stream_config.channel_mask = patch->out_chanmask;
    stream_config.sample_rate = patch->out_sample_rate;
    stream_config.format = patch->out_format;

#ifdef DOLBY_MS12_INPUT_FORMAT_TEST
    char buf[PROPERTY_VALUE_MAX] = {0};
    int prop_ret = -1;
    int format = 0;
    prop_ret = property_get("vendor.dolby.ms12.input.format", buf, NULL);
    if (prop_ret > 0) {
        format = atoi(buf);
        if (format == 1) {
            stream_config.format = AUDIO_FORMAT_AC3;
        } else if (format == 2) {
            stream_config.format = AUDIO_FORMAT_E_AC3;
        }
    }
#endif

    aml_dev->mix_init_flag = false;
    aml_dev->mute_start = true;
    ret = adev_open_output_stream_new(patch->dev,
                                      0,
                                      patch->output_src,
                                      AUDIO_OUTPUT_FLAG_DIRECT,
                                      &stream_config,
                                      &stream_out,
                                      "AML_TV_SOURCE");
    if (ret < 0) {
        ALOGE("%s: open output stream failed", __func__);
        return (void *)0;
    }

    out = (struct aml_stream_out *)stream_out;
    out->digital_input_fmt_change = false;
    out->tv_param.need_reconfig_output = false;
    out->tv_param.need_reset_decoder = false;
    out->tv_param.patch = patch;
    patch->out_buf_size = write_bytes = out->config.period_size * audio_stream_out_frame_size(&out->stream);
    patch->out_buf = aml_audio_calloc(1, patch->out_buf_size);
    patch->output_stream = (struct aml_stream_out *)stream_out;
    if (!patch->out_buf) {
        adev_close_output_stream_new(patch->dev, &out->stream);
        return (void *)0;
    }
    prctl(PR_SET_NAME, (unsigned long)"audio_output_patch");
    aml_set_thread_sched_priority("audio_output_patch", patch->audio_output_threadID, AUDIO_FIFO_THREAD_DEFAULT_PRIORITY - 1);
    /*affinity the thread to cpu/apu which has few IRQ*/
    aml_audio_set_cpu_affinity(true);

    while (!patch->output_thread_exit) {
        int period_mul;

        /* for submix ringbuffer */
        if (aml_dev->dolby_lib_type == eDolbyDcvLib && aml_dev->useAudioMixer)
            aml_dev->port_index = out->inputPortID;

        if (patch->format_change && !patch->output_teardown_over) {
            struct audio_stream_out *new_stream_out = NULL;
            ret = teardown_output_format_change(patch, stream_out, &new_stream_out);
            if (ret == 0) {
                out = (struct aml_stream_out *)new_stream_out;
                stream_out = new_stream_out;
                patch->output_stream = (struct aml_stream_out *)new_stream_out;
                patch->output_teardown_over = true;
                write_bytes = out->config.period_size * audio_stream_out_frame_size(&out->stream);
                out->tv_param.patch = patch;
            }
            AM_LOGI("---output handle format change done, ret:%d", ret);
        }
        if (!patch->output_thread_exit && patch->format_change && !patch->input_teardown_over) {
            AM_LOGI("Sleep a little to wait input handle format change over!");
            pthread_mutex_lock(&patch->mutex);
            ts_wait_time(&ts, 100000);
            pthread_cond_timedwait(&patch->cond, &patch->mutex, &ts);
            pthread_mutex_unlock(&patch->mutex);
            continue;
        }

        if (patch->aformat == AUDIO_FORMAT_E_AC3)
            period_mul = EAC3_MULTIPLIER;
        else if (IS_DIGITAL_IN_HW(patch->input_src) && (audio_parse_get_audio_packet_type(patch->audio_parse_para) == AUDIO_PACKET_HBR ||
            patch->aformat == AUDIO_FORMAT_MAT))
            period_mul = HBR_MULTIPLIER;    // 16
        else if (IS_DIGITAL_IN_HW(patch->input_src) && patch->aformat == AUDIO_FORMAT_DTS_HD
            && audio_parse_get_audio_packet_type(patch->audio_parse_para) != AUDIO_PACKET_HBR)
            period_mul = HBR_MULTIPLIER / 2;
        else
            period_mul = 1;

        if (is_game_mode(aml_dev, patch))
            write_bytes = LOW_LATENCY_PLAYBACK_PERIOD_SIZE * audio_stream_out_frame_size(&out->stream);

        //easily to complete the ac3/eac3 iec61937 one frame.
        if ((patch->aformat == AUDIO_FORMAT_AC3) || (patch->aformat == AUDIO_FORMAT_E_AC3)) {
            write_bytes = LOW_LATENCY_CAPTURE_PERIOD_SIZE;
            ALOGV("%s line %d write_bytes %d aformat %#x", __func__, __LINE__, write_bytes, patch->aformat);
        }

        // buffer size diff from allocation size, need to resize.
        ret = aml_audio_check_and_realloc(&patch->out_buf, &patch->out_buf_size, write_bytes * period_mul);
        if (ret != 0) {
            AM_LOGE("aml_audio_check_and_realloc fail");
            return (void *)-1;
        }
        memset(patch->out_buf, 0, write_bytes * period_mul);
        pthread_mutex_lock(&patch->mutex);
        ALOGV("%s(), ringbuffer level read before wait--%d",
              __func__, get_buffer_read_space(ringbuffer));
        if (!patch->output_thread_exit && (get_buffer_read_space(ringbuffer) < (write_bytes * period_mul))) {
            // wait 300ms
            ALOGV("%s(),   wait 300ms    ", __func__);
            ts_wait_time(&ts, 300000);
            pthread_cond_timedwait(&patch->cond, &patch->mutex, &ts);
        }
        pthread_mutex_unlock(&patch->mutex);

        pthread_mutex_lock(&patch->patch_lock);
        audio_digital_input_format_check(patch);
        pthread_mutex_unlock(&patch->patch_lock);

        ALOGV("%s(), ringbuffer level read after wait-- %d",
              __func__, get_buffer_read_space(ringbuffer));
        if (get_buffer_read_space(ringbuffer) >= (write_bytes * period_mul)) {
            /* avsync for dev->dev patch*/
            if ((patch->need_do_avsync == true) && (patch->input_signal_stable == true) &&
                    (is_same_patch_src(aml_dev, SRC_ATV) ||
                     is_same_patch_src(aml_dev, SRC_HDMIIN) ||
                     is_same_patch_src(aml_dev, SRC_LINEIN))) {
                if (!is_game_mode(aml_dev, patch)) {
                    clear_ringbuffer_for_avsync(aml_dev, patch);
                    aml_dev_try_avsync(patch);
                    if (patch->skip_frames) {
                        ALOGD("%s(), skip this period data for avsync!", __func__);
                        usleep(5);
                        continue;
                    }
                } else {
                    patch->need_do_avsync = false;
                }
            }
            aml_audio_trace_int("output_thread_read_from_buf", write_bytes * period_mul);
            ret = ring_buffer_read(ringbuffer,
                                   (unsigned char*)patch->out_buf, write_bytes * period_mul);
            if (ret == 0) {
                ALOGW("%s(), ring_buffer read 0 data!", __func__);
            }
            aml_audio_trace_int("output_thread_read_from_buf", 0);

            /* reconfig output in picture mode switch */
            if (patch->input_src == AUDIO_DEVICE_IN_HDMI) {
                stream_check_reconfig_param(stream_out);
            }
            update_tv_source_gain(aml_dev, stream_out);
            update_tv_stream_info(aml_dev, stream_out, patch);

            {//loop write buff data
                int32_t left_bytes = ret;
                ssize_t used_bytes = 0;
                int retry_count = 0;
                char *buff = (char *)patch->out_buf;
                do {
                    used_bytes = out_write_new(stream_out, buff, left_bytes);
                    if (used_bytes > 0) {
                        buff = buff + used_bytes;
                        left_bytes -= used_bytes;
                    } else {
                        retry_count++;
                        if (used_bytes < 0 || retry_count > 10) {
                            AM_LOGW("  used_bytes:%d  retry_count:%d", (int)used_bytes, retry_count);
                            break;
                        }
                    }
                } while (left_bytes > 0);
            }
        } else {
            ALOGV("%s(), no enough data in ring buffer, available data size:%d, need data size:%d", __func__,
                get_buffer_read_space(ringbuffer), (write_bytes * period_mul));
            if (!patch->output_thread_exit && audio_is_linear_pcm(patch->aformat)) {
                usleep( (DEFAULT_PLAYBACK_PERIOD_SIZE) * 1000000 / 4 /
                    stream_config.sample_rate);
            }
        }

        //may be, output_threadloop firstly detect format change
        //then directly clear it without teardown process
        //here, we should confirm it
        pthread_mutex_lock(&patch->mutex);
        if (patch->format_change) {
            if (patch->input_teardown_over && patch->output_teardown_over) {
                patch->format_change = false;
                AM_LOGI("---clear format change flag!");
            }
        } else {
            patch->output_teardown_over = false;
        }
        pthread_mutex_unlock(&patch->mutex);
    }
    pthread_mutex_lock(&aml_dev->lock);
    do_output_standby_l((struct audio_stream *)out);
    pthread_mutex_unlock(&aml_dev->lock);
    if (get_dev_pic_mode(aml_dev) == PQ_GAME && patch->input_src == AUDIO_DEVICE_IN_HDMI)  {
        AM_LOGI("---exit game mode!restore alsa para!");
        set_dev_pic_mode(aml_dev, PQ_STANDARD);
        reconfig_dev_pic_mode_out(aml_dev, true);
        stream_check_reconfig_param(stream_out);
    }
    adev_close_output_stream_new(patch->dev, &out->stream);
    if (patch->out_buf) {
        aml_audio_free(patch->out_buf);
        patch->out_buf = NULL;
    }
    ALOGD("%s: exit", __func__);
    return (void *)0;
}

int create_tv_patch(struct aml_audio_patch **patch,
                        audio_devices_t input,
                        audio_devices_t output __unused)
{
    struct aml_audio_patch *tv_patch;
    int play_buffer_size = DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT;
    pthread_attr_t attr;
    struct sched_param param;
    int ret = 0;
    struct aml_audio_device *aml_dev = aml_adev_get_handle();
    audio_format_t primaryOutFormat = get_primary_out_format(aml_dev);
    struct tv_private_object *tv_obj = get_tv_object(aml_dev);
    struct low_latency_param *game_mode_param = get_game_mode_param(aml_dev);

    ALOGD("%s: enter primaryOutFormat:0x%x", __func__, primaryOutFormat);

    tv_patch = aml_audio_calloc(1, sizeof(struct aml_audio_patch));
    if (!tv_patch) {
        return -ENOMEM;
    }
    *patch = tv_patch;
    //using audio policy config to judge PCM16 or PCM32

    tv_obj->is_gamemode = false;
    tv_obj->gamemode_reconfig_alsa = false;
    tv_patch->dev = (struct audio_hw_device *)aml_dev;
    tv_patch->input_src = input;
    tv_patch->is_dtv_src = false;
    tv_patch->aformat = primaryOutFormat;
    //set_dev_patch(aml_dev, patch);
    aml_dev->foreground_stream_type = FG_STREAM_TYPE_PATCH;
    pthread_mutex_init(&tv_patch->mutex, NULL);
    pthread_mutex_init(&tv_patch->patch_lock, NULL);
    pthread_cond_init(&tv_patch->cond, NULL);
    pthread_mutex_init(&game_mode_param->game_mode_mutex, NULL);

    tv_patch->in_sample_rate = 48000;
    tv_patch->in_chanmask = AUDIO_CHANNEL_IN_STEREO;
    tv_patch->output_src = aml_audio_device_to_mask(aml_dev->cur_out_devices);
    tv_patch->out_sample_rate = 48000;
    tv_patch->out_chanmask = AUDIO_CHANNEL_OUT_STEREO;
    tv_patch->in_format = primaryOutFormat;
    tv_patch->out_format = primaryOutFormat;

    /* when audio patch start, signal is unstable or
     * patch signal is unstable, it need do avsync
     * except the arcin and spdifin input src
     */
    if (tv_patch->input_src != AUDIO_DEVICE_IN_HDMI_ARC && tv_patch->input_src != AUDIO_DEVICE_IN_SPDIF)
        tv_patch->need_do_avsync = true;

    if (tv_patch->out_format == AUDIO_FORMAT_PCM_16_BIT) {
        ALOGE("%s: init audio ringbuffer game %d", __func__, is_game_mode(aml_dev, tv_patch));
        if (!is_game_mode(aml_dev, tv_patch))
            ret = ring_buffer_init(&tv_patch->aml_ringbuffer, 4 * 2 * play_buffer_size * PATCH_PERIOD_COUNT);
        else
            ret = ring_buffer_init(&tv_patch->aml_ringbuffer, 2 * 4 * LOW_LATENCY_PLAYBACK_PERIOD_SIZE);
    } else {
        ret = ring_buffer_init(&tv_patch->aml_ringbuffer, 4 * 4 * play_buffer_size * PATCH_PERIOD_COUNT);
    }

    if (aml_dev->dev2mix_patch) {
        create_tvin_buffer(tv_patch);
    }

    if (ret < 0) {
        ALOGE("%s: init audio ringbuffer failed", __func__);
        goto err_ring_buf;
    }

    if (IS_DIGITAL_IN_HW(tv_patch->input_src)) {
        //TODO add sample rate and channel information
        ret = create_pthread_for_audio_type_parse(&tv_patch->audio_parse_threadID,
                &tv_patch->audio_parse_para, &aml_dev->alsa_mixer, tv_patch->input_src);
        if (ret !=  0) {
            ALOGE("%s: create format parse thread failed", __func__);
            goto err_parse_thread;
        }
    }

    ret = pthread_create(&tv_patch->audio_input_threadID, NULL,
                          &audio_patch_input_threadloop, tv_patch);

    if (ret != 0) {
        ALOGE("%s: Create input thread failed", __func__);
        goto err_in_thread;
    }
    ret = pthread_create(&tv_patch->audio_output_threadID, NULL,
                          &audio_patch_output_threadloop, tv_patch);
    if (ret != 0) {
        ALOGE("%s: Create output thread failed", __func__);
        goto err_out_thread;
    }

    if (aml_dev->useAudioMixer) {
        float src_gain = aml_audio_get_s_gain_by_src(aml_dev, get_dev_patch_src(aml_dev));

        subMixingSetSrcGain(aml_dev, src_gain);
    }

    ALOGD("%s: exit", __func__);

    return 0;

err_out_thread:
    tv_patch->input_thread_exit = 1;
    pthread_join(tv_patch->audio_input_threadID, NULL);
err_in_thread:
    if (IS_DIGITAL_IN_HW(tv_patch->input_src))
        exit_pthread_for_audio_type_parse(tv_patch->audio_parse_threadID,&tv_patch->audio_parse_para);
err_parse_thread:
    ring_buffer_release(&tv_patch->aml_ringbuffer);
err_ring_buf:
    aml_audio_free(tv_patch);
    return ret;
}

int release_tv_patch(struct aml_audio_patch *patch)
{

    ALOGD("%s: enter", __func__);
    struct aml_audio_device *aml_dev = aml_adev_get_handle();
    struct low_latency_param *game_mode_param = get_game_mode_param(aml_dev);
    if (!patch) {
        ALOGD("%s(), no patch to release", __func__);
        goto exit;
    }
    /* Use flag to indicate that it will start to free patch struct.  TBD */
    invalidate_dev_patch(aml_dev);
    if (patch->input_src == AUDIO_DEVICE_IN_HDMI && is_tv_game_mode(aml_dev))
        set_tv_game_mode(aml_dev, false);

    patch->input_thread_exit = 1;
    pthread_join(patch->audio_input_threadID, NULL);
    patch->output_thread_exit = 1;
    pthread_join(patch->audio_output_threadID, NULL);
    if (IS_DIGITAL_IN_HW(patch->input_src))
        exit_pthread_for_audio_type_parse(patch->audio_parse_threadID,&patch->audio_parse_para);
    pthread_mutex_destroy(&patch->patch_lock);
    pthread_mutex_destroy(&game_mode_param->game_mode_mutex);
    ring_buffer_release(&patch->aml_ringbuffer);
    release_tvin_buffer(patch);
    aml_audio_free(patch);
    //set_dev_patch(aml_dev, NULL);
    aml_dev->audio_patch_2_af_stream = true;
    stop_dtv_patch(aml_dev);
    set_tv_dev_patch_src(aml_dev, SRC_INVAL);
    /* when exit audio HAL patch, set src gain to default: media */
    if (aml_dev->useAudioMixer) {
        float src_gain = aml_audio_get_s_gain_by_src(aml_dev, SRC_OTHER);

        subMixingSetSrcGain(aml_dev, src_gain);
    }

exit:
    ALOGD("%s: done", __func__);
    return 0;
}
