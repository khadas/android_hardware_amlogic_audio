/*
 * Copyright (C) 2023 The Android Open Source Project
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



#define LOG_TAG "audio_hw_hal_output"
//#define LOG_NDEBUG 0

#include <inttypes.h>
#include <stdlib.h>
#include <cutils/log.h>
#include <system/audio.h>
#include <hardware/audio.h>
#include <tinyalsa/asoundlib.h>
#include <audio_utils/channels.h>
#include <aml_android_utils.h>
#include <audio_utils/primitives.h>
#include <audio_utils/format.h>

#include "aml_audio_output.h"
#include "alsa_manager.h"
#include "aml_dump_debug.h"
#include "alsa_device_parser.h"
#include "audio_hw_utils.h"
#include "dolby_lib_api.h"
#include "aml_audio_report.h"
#include "aml_audio_sysfs.h"
#include "audio_bt_hal.h"
#include "audio_bt_sco.h"
#include "aml_malloc_debug.h"
#include "spdif_encoder_api.h"
#include "aml_audio_ms12_sync.h"
#include "audio_hwsync_wrap.h"
#include "aml_audio_nonms12_render.h"
#include "aml_audio_spdifout.h"
#include "audio_hw_ms12.h"
#include "audio_hw_ms12_common.h"
#include "audio_hw_resource_mgr.h"
#include "aml_stream_manager.h"
#include "aml_audio_device_manager.h"
#include "aml_audio_peq.h"
#include <cutils/properties.h>
#include "channel_map.h"
#include "device_proxy/alsa_proxy_manager.h"
#include "device_proxy/channel_layout.h"
#include "aml_volume_ease.h"
#include "audio_hw_ms12_expand_app.h"
#include "aml_audio_profile.h"

static int bt_or_usb_sound_output(struct audio_stream_out *stream,
                                const void *buffer, /* pcm buffer address */
                                size_t bytes, /* pcm buffer length, unit is bytes */
                                int bytes_per_sample, /* pcm's bytes per sample  */
                                size_t buffer_need_size /*a2dp or usb output bytes*/
                                )
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    audio_devices_t bt_device = aml_audio_device_get_one_bt_device(adev->cur_out_devices);
    bool include_usb = aml_audio_device_contains_out_usb(adev->cur_out_devices);
    int ret = 0;

    if (bt_device == AUDIO_DEVICE_NONE && !include_usb) {
        return 0;
    }
    //suppose it is the stereo-16bits-PCM
    audio_config_base_t in_data_config = {48000, AUDIO_CHANNEL_OUT_STEREO, AUDIO_FORMAT_PCM_16_BIT};

    {
        bool dap_processing = is_audio_postprocessing_add_dolbyms12_dap(adev) && adev->ms12.dolby_ms12_enable;
        //ALOGD("%s line %d dap_processing %d\n",__func__, __LINE__, dap_processing);
        if (dap_processing) {
            //re-alloc the audioeffect_tmp_buffer
            ret = aml_audio_check_and_realloc((void **)&adev->audioeffect_tmp_buffer, &adev->audioeffect_tmp_buffer_size, buffer_need_size);
            R_CHECK_RET(ret, "alloc audioeffect_tmp_buffer size:%zu fail", buffer_need_size);
            //reset the audioeffect_tmp_buffer
            memset(adev->audioeffect_tmp_buffer, 0, adev->audioeffect_tmp_buffer_size);
            //copy the stereo data(spdif_ring_buffer) to target buffer(audioeffect_tmp_buffer)
            if (adev->ms12.spdif_ring_buffer.size && get_buffer_read_space(&adev->ms12.spdif_ring_buffer) >= (int)buffer_need_size) {
                ring_buffer_read(&adev->ms12.spdif_ring_buffer, (unsigned char*)adev->audioeffect_tmp_buffer, buffer_need_size);
            }
        }
        else {
            //re-alloc the audioeffect_tmp_buffer
            buffer_need_size = bytes;
            ret = aml_audio_check_and_realloc((void **)&adev->audioeffect_tmp_buffer, &adev->audioeffect_tmp_buffer_size, buffer_need_size);
            R_CHECK_RET(ret, "alloc audioeffect_tmp_buffer size:%zu fail", buffer_need_size);
            //reset the audioeffect_tmp_buffer
            memset(adev->audioeffect_tmp_buffer, 0, adev->audioeffect_tmp_buffer_size);
            //copy the stereo data(buffer) to target buffer(audioeffect_tmp_buffer)
            memcpy(adev->audioeffect_tmp_buffer, buffer, bytes);
        }

        /*volume process*/
        float volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
        if (adev->enable_soundbar_mode) {
            if (include_usb) {
                volume *= adev->sink_gain[OUTPORT_USB_HEADSET];
            } else {
                if (audio_is_a2dp_out_device(bt_device)) {
                    volume *= adev->sink_gain[OUTPORT_A2DP];
                }
                // TODO: ble audio/aid volume
            }
        }
        bytes_per_sample;
        //ALOGV("%s bytes_per_sample %d audio_bytes_per_sample(AUDIO_FORMAT_PCM_16_BIT) %d\n",__func__, bytes_per_sample, audio_bytes_per_sample(AUDIO_FORMAT_PCM_16_BIT));
        apply_volume(volume, adev->audioeffect_tmp_buffer, sizeof(uint16_t), buffer_need_size);
        if (include_usb) {
            usb_check_write(adev, adev->audioeffect_tmp_buffer, buffer_need_size, &in_data_config);
        } else {
            if (bt_device != AUDIO_DEVICE_NONE) {
                bool b_write_bt = true;
                /*if ms12 is standby, don't need send data to a2dp*/
                if (eDolbyMS12Lib == adev->dolby_lib_type && adev->ms12.ms12_scheduler_state != MS12_SCHEDULER_RUNNING
                    && aml_audio_device_contains_out_le_audio(adev->cur_out_devices)) {
                    b_write_bt = false;
                }
                if (b_write_bt) {
                    aml_bluetooth_audio_write(bt_device, &in_data_config, adev->audioeffect_tmp_buffer, buffer_need_size);
                }
            }
        }
    }

    return 0;
}

static ssize_t processing_multich_pcm(struct audio_stream_out *stream,
                                const void *buffer,
                                size_t in_bytes,
                                audio_data_info_t * in_data_info,
                                void **output_buffer,
                                size_t *output_buffer_bytes,
                                audio_data_info_t * out_data_info)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct audio_board_config *bd_config = &adev->board_config;

    /* TODO  support 24/32 bit sample */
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
    int alsa_ch = bd_config->default_alsa_ch;

    int enable_dump = get_debug_value(AML_DUMP_AUDIOHAL_TV);

    if (adev->debug_flag) {
        ALOGD("%s,size %zu,format %#x,ch %d\n", __func__, in_bytes, input_format, nchannels);
    }

    if (in_data_info->audio_format != AUDIO_FORMAT_PCM_16_BIT && in_data_info->audio_format != AUDIO_FORMAT_PCM_32_BIT) {
        AM_LOGE("unsupported input format: %#x", in_data_info->audio_format);
        return -EINVAL;
    }

    /* TODO: USB BT should add 32bit->16bit if 32bit input */
    /*USB or BT speaker, the default format is stereo/16bits PCM */
    if (is_SBR(adev))
        bt_or_usb_sound_output(stream, buffer, in_bytes, in_bytes_per_sample, buffer_need_size);

    /* nchannels 16/32 bit PCM, and there is no effect applied after MS12 processing */
    {
        if (enable_dump) {
            aml_dump_audio_bitstreams("/data/vendor/audiohal/ms12_out_spk.pcm", buffer, in_bytes);
        }

        ret = aml_audio_check_and_realloc((void **)&adev->out_32_buf, &adev->out_32_buf_size, out_bytes);
        R_CHECK_RET(ret, "alloc out_32_buf size:%zu fail", out_bytes);

        /* apply volume for spk/hp, SPDIF/HDMI keep the max volume */
        float gain_speaker = 1.0;

        if (adev->is_tv_tuning_mode) {
            gain_speaker = adev->sink_gain[OUTPORT_SPEAKER];
        }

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
            aml_dump_audio_bitstreams("/data/vendor/audiohal/ms12_out_spk-volume-32bit.pcm", adev->out_32_buf, out_bytes);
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
            aml_dump_audio_bitstreams("/data/vendor/audiohal/ms12_out_8_spk.pcm", adev->tmp_buffer_8ch, frames * 4 * alsa_ch);
        }
    }

    return 0;
}

//If not for testing/debug purposes, this function needs to be implemented according to PCM16 process flow
static inline ssize_t stream_pcm32_process_for_tv(struct audio_stream_out *stream,
                                int auge_chip,
                                const void *buffer,
                                size_t bytes,
                                audio_format_t format) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    //struct aml_audio_patch *patch = adev->audio_patch;
    struct audio_board_config *bd_config = &adev->board_config;
    int alsa_ch = (bd_config->default_alsa_ch == 2) ? 8 : bd_config->default_alsa_ch;
    if (adev->board_config.config_alsa_output_ch > 0) {
        alsa_ch = adev->board_config.config_alsa_output_ch;
    }
    aml_audio_out_dev_type_e num_dev = alsa_ch / 2;
    int32_t *processing_buffer = NULL;
    size_t frames = bytes / audio_bytes_per_sample(format) / 2/*channels*/;
    size_t samples = bytes / audio_bytes_per_sample(format);
    size_t out_frames = bytes / 2 / 4/*2ch PCM32*/;
    size_t buffer_need_size = bytes + EFFECT_PROCESS_BLOCK_SIZE;
    bool need_ease = false;
    enum OUT_PORT output_port = OUTPORT_SPEAKER;

    if (alsa_ch != 8) {
        ALOGE("%s(): alsa_ch: %d TV process only support 8 channel.", __func__, alsa_ch);
        return bytes;
    }
    if (format == AUDIO_FORMAT_PCM_16_BIT) {
        buffer_need_size *= 2;
    }

    int ret = aml_audio_check_and_realloc((void **)&adev->out_32_buf, &adev->out_32_buf_size, buffer_need_size);
    R_CHECK_RET(ret, "alloc out_32_buf size:%zu fail", bytes);
    processing_buffer = adev->out_32_buf;

    /* 2 ch 16 bit --> x ch 32 bit mapping, need x*size of input buffer size */
    ret = aml_audio_check_and_realloc((void **)&adev->tmp_buffer_8ch, &adev->tmp_buffer_8ch_size,
            alsa_ch * buffer_need_size);
    R_CHECK_RET(ret, "alloc tmp_buffer_8ch size:%zu fail", alsa_ch * bytes);

    bool dap_processing = is_audio_postprocessing_add_dolbyms12_dap(adev) && adev->ms12.dolby_ms12_enable;
    if (dap_processing) {
        ret = aml_audio_check_and_realloc((void **)&adev->audioeffect_tmp_buffer, &adev->audioeffect_tmp_buffer_size, buffer_need_size);
        R_CHECK_RET(ret, "alloc audioeffect_tmp_buffer size:%zu fail", buffer_need_size);
        memset(adev->audioeffect_tmp_buffer, 0, adev->audioeffect_tmp_buffer_size);

        if (adev->ms12.spdif_ring_buffer.size && get_buffer_read_space(&adev->ms12.spdif_ring_buffer) >= (int)bytes) {
            ring_buffer_read(&adev->ms12.spdif_ring_buffer, (unsigned char*)adev->audioeffect_tmp_buffer, bytes);
        }
    }

    for (int dev = AML_AUDIO_OUT_DEV_TYPE_SPEAKER; dev < num_dev; dev++) {
        float volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
        memcpy(processing_buffer, buffer, bytes);

        /* all source should apply source gain, spk: spk volume + effect */
        if (dev == AML_AUDIO_OUT_DEV_TYPE_SPEAKER) {
            /* special add external gain for media->speaker */
            if (!is_same_patch_src(adev, SRC_DTV) &&
                !is_same_patch_src(adev, SRC_ATV) &&
                !is_same_patch_src(adev, SRC_LINEIN) &&
                !is_same_patch_src(adev, SRC_HDMIIN)) {
                volume *= adev->eq_data.p_gain.media2spk_extra_gain;
            }
            volume *= adev->eq_data.p_gain.speaker * adev->sink_gain[OUTPORT_SPEAKER];
            /* for ms12 lib, and audio volume control in ms12, bypass all volume apply */
            if (eDolbyMS12Lib == adev->dolby_lib_type && aml_out->ms12_vol_ctrl) {
                volume = 1.0;
            }
            output_port = OUTPORT_SPEAKER;
            need_ease = false;
            AmlEffectBufferInfo sourceBufferInfo = ASSIGN_AML_EFFECT_BUFFER_INFO_CHANNEL(2, AUDIO_CHANNEL_OUT_STEREO, frames);
            AmlEffectBufferInfo outBufferInfo;
            size_t ret_frames = aml_audio_post_process(&adev->native_postprocess, processing_buffer, frames, volume, OUTPORT_SPEAKER,  &sourceBufferInfo, &outBufferInfo);
        } else if (dev == AML_AUDIO_OUT_DEV_TYPE_SPDIF) {
            volume *= adev->eq_data.p_gain.spdif_arc;
            need_ease = false;
        } else if (dev == AML_AUDIO_OUT_DEV_TYPE_HEADPHONE) {
            volume *= adev->eq_data.p_gain.headphone * adev->sink_gain[OUTPORT_HEADPHONE];
            need_ease = true;
            output_port = OUTPORT_HEADPHONE;
        } else if (dev == AML_AUDIO_OUT_DEV_TYPE_OTHER) {
            /* todo: apply speaker volume for hdmitx of BDS */
            volume *= adev->sink_gain[OUTPORT_SPEAKER];
            need_ease = false;
        }

        if (dap_processing && dev != AML_AUDIO_OUT_DEV_TYPE_SPEAKER) {
            //TODO: module owner do process by primaryOutputFormat
            //memcpy(adev->out_16_buf, (unsigned char*)adev->audioeffect_tmp_buffer, bytes);
            memcpy_by_audio_format(processing_buffer, AUDIO_FORMAT_PCM_32_BIT, (unsigned char*)adev->audioeffect_tmp_buffer, AUDIO_FORMAT_PCM_32_BIT, samples);
        }

        if (is_dts_format(aml_out->hal_internal_format) && adev->dts_x.status &&
                dev == AML_AUDIO_OUT_DEV_TYPE_SPDIF &&
                adev->dts_lib_type == eDTSXLib) {
            dtsx_dec_t *p_dtsx = (dtsx_dec_t *)(aml_out->aml_dec);
            if (p_dtsx && get_buffer_read_space(&p_dtsx->spdif_ring_buffer) >= (int)bytes) {
                ring_buffer_read(&p_dtsx->spdif_ring_buffer,
                (unsigned char*)processing_buffer, bytes);
            }
        }

#ifdef ADD_AUDIO_DELAY_INTERFACE
        if (dev != AML_AUDIO_OUT_DEV_TYPE_OTHER) {
            aml_audio_delay_process(out_dev_convert_to_delay_type(dev), processing_buffer, bytes,
                format, MM_FULL_POWER_SAMPLING_RATE, 2);
        }
#endif
        if (is_bootvideo_running()) {
            volume = BOOT_VIDEO_FIXED_VOLUME;
        }

        if (need_ease) {
            struct audio_data_info dataInfo = {
              .audio_format = format,
              .channels = 2,
              .sample_rate = 48000,
            };
            volume_ease_process(&adev->native_postprocess, dev, processing_buffer, bytes, volume, &dataInfo);
            if (format != AUDIO_FORMAT_PCM_32_BIT) {
                apply_volume_2ch_by_format(1.0, processing_buffer, samples, format, AUDIO_FORMAT_PCM_32_BIT);
            }
        } else {
            //Speaker volume processing has already been applied in aml_audio_post_process
            if (output_port != OUTPORT_SPEAKER ||  is_bootvideo_running()) {
                apply_volume_2ch_by_format(volume, processing_buffer, samples, format, AUDIO_FORMAT_PCM_32_BIT);
            }
        }

        //vol dependent peq should be processed after volume apply
        if (dev == AML_AUDIO_OUT_DEV_TYPE_SPEAKER)
            audio_peq_process(&adev->native_postprocess, processing_buffer, out_frames, format);

        for (int j = 0; j < out_frames; j++) {
            adev->tmp_buffer_8ch[alsa_ch * j + 2 * alsa_out_ch_mask[auge_chip][dev]]      = adev->out_32_buf[2 * j];
            adev->tmp_buffer_8ch[alsa_ch * j + 2 * alsa_out_ch_mask[auge_chip][dev] + 1]  = adev->out_32_buf[2 * j + 1];
        }
    }

    return bytes;
}


static ssize_t audio_hal_data_processing(struct audio_stream_out *stream,
                                const void *buffer,
                                size_t bytes,
                                audio_data_info_t * in_data_info,
                                void **output_buffer,
                                size_t *output_buffer_bytes,
                                audio_data_info_t * out_data_info)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    /* The code logic isn't used now. Comment them first and will optimize it in future. */
    size_t out_frames = 0;
    size_t buffer_need_size = bytes + EFFECT_PROCESS_BLOCK_SIZE;
    int ch = audio_channel_count_from_out_mask(in_data_info->channel_mask);
    int bytes_per_sample = audio_bytes_per_sample(in_data_info->audio_format);
    int source_frame_size = (ch * bytes_per_sample);
    int source_frames = bytes / source_frame_size;
    audio_format_t output_format = in_data_info->audio_format;
    bool is_dts = is_dts_format(aml_out->hal_internal_format);
    adev->native_postprocess.effect_ctrl.is_dts = is_dts;
    audio_devices_t bt_device = aml_audio_device_get_one_bt_device(adev->cur_out_devices);
    bool include_usb = aml_audio_device_contains_out_usb(adev->cur_out_devices);
    bool b_write_bt = true;

    size_t i, j;
    int ret;
    uint32_t latency_frames = 0;
    uint64_t total_frame = 0;
    int auge_chip = alsa_device_is_auge();
    bool usecase_speaker = in_data_info->target_audio_device_out & AUDIO_DEVICE_OUT_SPEAKER;
    bool usecase_headphone = in_data_info->target_audio_device_out & AUDIO_DEVICE_OUT_WIRED_HEADPHONE;
    bool usecase_multi_ch = (adev->board_config.is_multi_channel_spk && usecase_speaker) ||
            ch > 2 || (is_PureOTT_active(adev) && !adev->board_config.sbr_spk_ott_hbr_same_tdm);

    if (ch == 0 || bytes_per_sample == 0) {
        ALOGE("%s invalid ch =%d bytes_per_sample=%d", __func__, ch, bytes_per_sample);
        return 0;
    }

    //ALOGD("+%s() ch:%d", __func__, ch);

    out_data_info->target_audio_device_out = in_data_info->target_audio_device_out;
    /*if it is multi channel, we need to use below channel map process*/
    if (usecase_multi_ch) {
        const void *processingBuffer = buffer;
        int processingBytes = bytes;
        if (is_TV(adev) || (adev->enable_soundbar_mode && is_SBR(adev))) {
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
                memcpy(adev->out_32_buf, buffer, bytes);
            } else {
                AM_LOGD("Unsupport PCM format:0x%x", in_data_info->audio_format);
            }
            //dumpAmlEffectBufferInfo(&sourceBufferInfo,"+audio_hal_data_processing");
            float gain_speaker = 1.0;
            gain_speaker *= aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
            gain_speaker *= adev->eq_data.p_gain.speaker * adev->sink_gain[OUTPORT_SPEAKER];
            /* for ms12 lib, and audio volume control in ms12, bypass all volume apply */
            if (eDolbyMS12Lib == adev->dolby_lib_type && aml_out->ms12_vol_ctrl) {
                gain_speaker = 1.0;
            }
            AML_AUDIO_PROFILE_START(aml_audio_post_process);
            ret = aml_audio_post_process(&adev->native_postprocess, adev->out_32_buf, source_frames, gain_speaker, OUTPORT_SPEAKER, &sourceBufferInfo, &outBufferInfo);
            AML_AUDIO_PROFILE_STOP(aml_audio_post_process);

            processingBuffer = adev->out_32_buf;
            processingBytes = outBufferInfo.frameSize * outBufferInfo.frameCount;

            in_data_info->channel_mask = outBufferInfo.channelMask;
            //ALOGD("%s: effec_out_channelMask:%d dataInfoChannelMask:%x", __func__, outBufferInfo.channels, in_data_info->channel_mask);
            //dumpAmlEffectBufferInfo(&outBufferInfo,"-audio_hal_data_processing");
            //in_data_info....
            //...
        }

        processing_multich_pcm(stream, processingBuffer, processingBytes, in_data_info, output_buffer, output_buffer_bytes, out_data_info);
        return 0;
    }


    out_frames = bytes / (ch * bytes_per_sample);
    /* raw data need packet to IEC61937 format by spdif encoder */
    if (output_format == AUDIO_FORMAT_IEC61937) {
        //ALOGI("IEC61937 Format");
        *output_buffer = (void *) buffer;
        *output_buffer_bytes = bytes;
        out_data_info->audio_format = AUDIO_FORMAT_IEC61937;
        out_data_info->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    } else if ((output_format == AUDIO_FORMAT_AC3) || (output_format == AUDIO_FORMAT_E_AC3)) {
        //ALOGI("%s, aml_out->hal_format %x , is_iec61937_format = %d, \n", __func__,
        //      aml_out->hal_format,is_iec61937_format(stream));
        if ((is_iec61937_format(stream) == true) ||
            (adev->dolby_lib_type == eDolbyDcvLib)) {
            *output_buffer = (void *) buffer;
            *output_buffer_bytes = bytes;
            /* Need mute when play DTV, HDMI output. */
            if (adev->sink_gain[OUTPORT_HDMI] < FLOAT_ZERO &&
                aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_HDMI) && is_dev_patch_running(adev)) {
                memset(*output_buffer, 0, bytes);
            }
        } else {
            if (aml_out->spdifenc_init == false) {
                ALOGI("%s, aml_spdif_encoder_open, output_format %#x\n", __func__, output_format);
                ret = aml_spdif_encoder_open(&aml_out->spdifenc_handle, output_format);
                if (ret) {
                    ALOGE("%s() aml_spdif_encoder_open failed", __func__);
                    return ret;
                }
                aml_out->spdifenc_init = true;
                aml_out->spdif_enc_init_frame_write_sum = aml_out->frame_write_sum;
                adev->spdif_encoder_init_flag = true;
            }
            aml_spdif_encoder_process(aml_out->spdifenc_handle, buffer, bytes, output_buffer, output_buffer_bytes);
        }
        out_data_info->audio_format = AUDIO_FORMAT_IEC61937;
        out_data_info->sub_format   = output_format;
        out_data_info->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    } else if (output_format == AUDIO_FORMAT_DTS) {
        *output_buffer = (void *) buffer;
        *output_buffer_bytes = bytes;
        out_data_info->audio_format = AUDIO_FORMAT_IEC61937;
        out_data_info->sub_format   = output_format;
        out_data_info->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    } else if (output_format == AUDIO_FORMAT_PCM_32_BIT) {
        size_t out_frames = bytes / audio_bytes_per_sample(output_format) / 2 /*channels*/;
        size_t samples = bytes / audio_bytes_per_sample(output_format);

        ret = aml_audio_check_and_realloc((void **)&adev->out_16_buf, &adev->out_16_buf_size, buffer_need_size);
        R_CHECK_RET(ret, "alloc out_16_buf size:%zu fail", bytes);

        audio_config_base_t in_data_config = {48000, AUDIO_CHANNEL_OUT_STEREO, AUDIO_FORMAT_PCM_16_BIT};
        if (aml_audio_device_contains_out_sco(adev->cur_out_devices)) {
            memcpy_by_audio_format(adev->out_16_buf, AUDIO_FORMAT_PCM_16_BIT, buffer, output_format, samples);
            write_to_sco(adev, &in_data_config, adev->out_16_buf, samples * sizeof(int16_t));
        } else if (bt_device != AUDIO_DEVICE_NONE || include_usb) {
            float volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
            if (!is_TABLET(adev)) {
                if (include_usb) {
                    volume *= adev->sink_gain[OUTPORT_USB_HEADSET];
                } else {
                    if (audio_is_a2dp_out_device(bt_device)) {
                        volume *= adev->sink_gain[OUTPORT_A2DP];
                    }
                    // TODO: ble audio/aid volume
                }
            }
            if (include_usb) {
                memcpy_by_audio_format(adev->out_16_buf, AUDIO_FORMAT_PCM_16_BIT, buffer, output_format, samples);
                apply_volume(volume, adev->out_16_buf, sizeof(uint16_t), samples * sizeof(int16_t));
                usb_check_write(adev, adev->out_16_buf, samples * sizeof(int16_t), &in_data_config);
            } else {
                memcpy(adev->out_16_buf, buffer, bytes);
                apply_volume(volume, adev->out_16_buf, sizeof(uint32_t), samples * sizeof(int32_t));
                in_data_config.format = AUDIO_FORMAT_PCM_32_BIT;
                /*if ms12 is standby, don't need send data to a2dp*/
                if (eDolbyMS12Lib == adev->dolby_lib_type && adev->ms12.ms12_scheduler_state != MS12_SCHEDULER_RUNNING
                    && aml_audio_device_contains_out_le_audio(adev->cur_out_devices)) {
                    b_write_bt = false;
                }
                if (b_write_bt) {
                    aml_bluetooth_audio_write(bt_device, &in_data_config, adev->out_16_buf, samples * sizeof(int32_t));
                }
            }
        }
        if (aml_out->is_tv_platform == 1 && !usecase_headphone) {
            stream_pcm32_process_for_tv(stream, auge_chip, buffer, bytes, output_format);
            *output_buffer = adev->tmp_buffer_8ch;
            *output_buffer_bytes = FRAMESIZE_32BIT_8ch * out_frames;
            out_data_info->audio_format = AUDIO_FORMAT_PCM_32_BIT;
            out_data_info->channel_mask = AUDIO_CHANNEL_OUT_7POINT1;
        } else {
            *output_buffer = (void *) buffer;
            float volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
            if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_HDMI)) {
                volume *= adev->sink_gain[OUTPORT_HDMI];
            } else if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_WIRED_HEADPHONE)) {
                volume *= adev->sink_gain[OUTPORT_HEADPHONE];
            } else {
                volume *= adev->sink_gain[OUTPORT_SPEAKER];
            }
            /*for muti channel case, the spdif/headphone volume will be controlled in sink_device_volume_config*/
            if (!is_TABLET(adev) && !adev->board_config.is_multi_channel_spk) {
                apply_volume(volume, *output_buffer, sizeof(uint32_t), samples * sizeof(int32_t));
            }
            *output_buffer_bytes = bytes;
            out_data_info->audio_format = AUDIO_FORMAT_PCM_32_BIT;
            out_data_info->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
        }
    } else {
        ret = aml_audio_check_and_realloc((void **)&adev->out_16_buf, &adev->out_16_buf_size, buffer_need_size);
        R_CHECK_RET(ret, "alloc out_16_buf size:%zu fail", bytes);

        audio_config_base_t in_data_config = {48000, AUDIO_CHANNEL_OUT_STEREO, AUDIO_FORMAT_PCM_16_BIT};
        if (aml_audio_device_contains_out_sco(adev->cur_out_devices)) {
            memcpy(adev->out_16_buf, buffer, bytes);
            write_to_sco(adev, &in_data_config, buffer, bytes);
        } else if (bt_device != AUDIO_DEVICE_NONE || include_usb) {
            memcpy(adev->out_16_buf, buffer, bytes);
            float volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
            if (!is_TABLET(adev)) {
                if (include_usb) {
                    volume *= adev->sink_gain[OUTPORT_USB_HEADSET];
                } else {
                    if (audio_is_a2dp_out_device(bt_device)) {
                        volume *= adev->sink_gain[OUTPORT_A2DP];
                    }
                    // TODO: ble audio/aid volume
                }
            }
            apply_volume(volume, adev->out_16_buf, sizeof(uint16_t), bytes);
            if (include_usb) {
                usb_check_write(adev, adev->out_16_buf, bytes, &in_data_config);
            } else {
                /*if ms12 is standby, don't need send data to a2dp*/
                if (eDolbyMS12Lib == adev->dolby_lib_type && adev->ms12.ms12_scheduler_state != MS12_SCHEDULER_RUNNING
                    && aml_audio_device_contains_out_le_audio(adev->cur_out_devices)) {
                    b_write_bt = false;
                }
                if (b_write_bt) {
                    aml_bluetooth_audio_write(bt_device, &in_data_config, adev->out_16_buf, bytes);
                }
            }
        }
        if (aml_out->is_tv_platform == 1) {
            struct audio_board_config *bd_config = &adev->board_config;
            int alsa_ch = (bd_config->default_alsa_ch == 2) ? 8 : bd_config->default_alsa_ch;
            aml_audio_out_dev_type_e num_dev = alsa_ch / 2;

            ret = aml_audio_check_and_realloc((void **)&adev->out_32_buf, &adev->out_32_buf_size, 2 * buffer_need_size);
            R_CHECK_RET(ret, "alloc out_32_buf size:%zu fail", 2 * bytes);

            /* 2 ch 16 bit --> x ch 32 bit mapping, need x*size of input buffer size */
            ret = aml_audio_check_and_realloc((void **)&adev->tmp_buffer_8ch, &adev->tmp_buffer_8ch_size,
                    alsa_ch * buffer_need_size);
            R_CHECK_RET(ret, "alloc tmp_buffer_8ch size:%zu fail", alsa_ch * bytes);

            bool dap_processing = is_audio_postprocessing_add_dolbyms12_dap(adev) && adev->ms12.dolby_ms12_enable;
            if (dap_processing) {
                ret = aml_audio_check_and_realloc((void **)&adev->audioeffect_tmp_buffer, &adev->audioeffect_tmp_buffer_size, buffer_need_size);
                R_CHECK_RET(ret, "alloc audioeffect_tmp_buffer size:%zu fail", buffer_need_size);
                memset(adev->audioeffect_tmp_buffer, 0, adev->audioeffect_tmp_buffer_size);

                if (adev->ms12.spdif_ring_buffer.size && get_buffer_read_space(&adev->ms12.spdif_ring_buffer) >= (int)bytes) {
                    ring_buffer_read(&adev->ms12.spdif_ring_buffer, (unsigned char*)adev->audioeffect_tmp_buffer, bytes);
                }
            }

            for (int dev = AML_AUDIO_OUT_DEV_TYPE_SPEAKER; dev < num_dev; dev++) {
                float volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
                memcpy(adev->out_16_buf, buffer, bytes);

                /* apply volume for SPK/HP/SPDIF/HDMItx, HMDITX for BDS platform */
                /* all source should apply source gain, spk: spk volume + effect */
                if (dev == AML_AUDIO_OUT_DEV_TYPE_SPEAKER) {
                    /* special add external gain for media->speaker */
                    if (!is_same_patch_src(adev, SRC_DTV) &&
                        !is_same_patch_src(adev, SRC_ATV) &&
                        !is_same_patch_src(adev, SRC_LINEIN) &&
                        !is_same_patch_src(adev, SRC_HDMIIN)) {
                        volume *= adev->eq_data.p_gain.media2spk_extra_gain;
                    }
                    volume *= adev->eq_data.p_gain.speaker * adev->sink_gain[OUTPORT_SPEAKER];

                    /* for ms12 lib, and audio volume control in ms12, bypass all volume apply */
                    if (eDolbyMS12Lib == adev->dolby_lib_type && aml_out->ms12_vol_ctrl) {
                        volume = 1.0;
                    }
                    memcpy_to_i32_from_i16((int32_t *)adev->out_32_buf, adev->out_16_buf, out_frames * 2/*channels*/);

                    AmlEffectBufferInfo sourceBufferInfo = ASSIGN_AML_EFFECT_BUFFER_INFO_CHANNEL(2, AUDIO_CHANNEL_OUT_STEREO, out_frames);
                    AmlEffectBufferInfo outBufferInfo;
                    out_frames = aml_audio_post_process(&adev->native_postprocess, adev->out_32_buf, out_frames, volume, OUTPORT_SPEAKER, &sourceBufferInfo, &outBufferInfo);

                    memcpy_to_i16_from_i32(adev->out_16_buf, (int32_t *)adev->out_32_buf, out_frames * 2/*channels*/);
                    bytes = out_frames * 4;
                    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                        aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_spk.pcm", adev->out_16_buf, bytes);
                    }
                } else if (dev == AML_AUDIO_OUT_DEV_TYPE_SPDIF) {
                    volume *= adev->eq_data.p_gain.spdif_arc;
                } else if (dev == AML_AUDIO_OUT_DEV_TYPE_HEADPHONE) {
                    volume *= adev->eq_data.p_gain.headphone * adev->sink_gain[OUTPORT_HEADPHONE];
                    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                        aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_headphone.pcm", adev->out_16_buf, bytes);
                    }
                } else if (dev == AML_AUDIO_OUT_DEV_TYPE_OTHER) {
                    /* todo: apply speaker volume for hdmitx of BDS */
                    volume *= adev->sink_gain[OUTPORT_SPEAKER];
                }

                if (dap_processing && dev != AML_AUDIO_OUT_DEV_TYPE_SPEAKER) {
                    memcpy(adev->out_16_buf, (unsigned char*)adev->audioeffect_tmp_buffer, bytes);
                }

                if (is_dts_format(aml_out->hal_internal_format) && adev->dts_x.status &&
                        dev == AML_AUDIO_OUT_DEV_TYPE_SPDIF &&
                        adev->dts_lib_type == eDTSXLib) {
                    dtsx_dec_t *p_dtsx = (dtsx_dec_t *)(aml_out->aml_dec);
                    if (p_dtsx && get_buffer_read_space(&p_dtsx->spdif_ring_buffer) >= (int)bytes) {
                        ring_buffer_read(&p_dtsx->spdif_ring_buffer,
                        (unsigned char*)adev->out_16_buf, bytes);
                    }
                }
#ifdef ADD_AUDIO_DELAY_INTERFACE
                if (dev != AML_AUDIO_OUT_DEV_TYPE_OTHER) {
                    aml_audio_delay_process(out_dev_convert_to_delay_type(dev), adev->out_16_buf, bytes,
                            AUDIO_FORMAT_PCM_16_BIT, MM_FULL_POWER_SAMPLING_RATE, 2);
                }
#endif
                if (is_bootvideo_running()) {
                    volume = BOOT_VIDEO_FIXED_VOLUME;
                }
                /*coverity[missing_lock]*/
                if (dev != AML_AUDIO_OUT_DEV_TYPE_SPEAKER || is_bootvideo_running()) {
                    apply_volume_16to32(volume, adev->out_16_buf, adev->out_32_buf, bytes);
                }

                for (j = 0; j < out_frames; j++) {
                    adev->tmp_buffer_8ch[alsa_ch * j + 2 * alsa_out_ch_mask[auge_chip][dev]]      = adev->out_32_buf[2 * j];
                    adev->tmp_buffer_8ch[alsa_ch * j + 2 * alsa_out_ch_mask[auge_chip][dev] + 1]  = adev->out_32_buf[2 * j + 1];
                }
            }
            *output_buffer = adev->tmp_buffer_8ch;
            *output_buffer_bytes = alsa_ch * bytes;
            out_data_info->audio_format = AUDIO_FORMAT_PCM_32_BIT;
            out_data_info->channel_mask = audio_channel_out_mask_from_count(alsa_ch);
            if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_volumed_processed.pcm", *output_buffer, *output_buffer_bytes);
            }
        } else {
            *output_buffer = (void *) buffer;
            float volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
            if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_HDMI)) {
                volume *= adev->sink_gain[OUTPORT_HDMI];
            } else {
                volume *= adev->sink_gain[OUTPORT_SPEAKER];
            }
            if (!is_TABLET(adev)) {
                apply_volume(volume, *output_buffer, sizeof(uint16_t), bytes);
            }
            *output_buffer_bytes = bytes;
            out_data_info->audio_format = AUDIO_FORMAT_PCM_16_BIT;
            out_data_info->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
        }
    }
    /* The code logic isn't used now. Comment them first and will optimize it in future. */
    if (adev->dev2mix_patch && !is_bootvideo_running()) {
        aml_data_write_for_dev_to_mix(stream, buffer, bytes);
        if (aml_out->is_tv_platform == 1) {
           memset(adev->tmp_buffer_8ch, 0, (*output_buffer_bytes));
        }
    }
    //AM_LOGI("-stream:%p bytes:%d hal_format:%x",aml_out, bytes, aml_out->hal_format);
    return 0;
}

ssize_t usb_check_write(struct aml_audio_device *adev, const void *buffer, size_t bytes, audio_config_base_t*cfg)
{
    AM_LOGV("tag=usb adev=%p rate=%d ch=0x%x format=%x address=%p/'%s'",
            adev, cfg->sample_rate, cfg->channel_mask, cfg->format,
            adev->address, adev->address);
    pthread_mutex_lock(&adev->usb_lock);
    if (adev->usb == NULL || usb_profile_changed(adev->usb, cfg)) {
        struct pcm_config pcm_config = {
            .rate = cfg->sample_rate,
            .channels = audio_channel_count_from_out_mask(cfg->channel_mask),
            .format = aml_pcm_format_from_audio_format(cfg->format),
            .period_count = 4,
            .period_size = 1536,
            .silence_size = LONG_MAX,
        };
        if (adev->usb) {
            AM_LOGI("usb output profile changed, reopen card.");
            usb_out_close(adev->usb);
            adev->usb = NULL;
        }
        adev->usb = usb_out_open(&pcm_config, adev->address);
    }
    ssize_t ret = 0;
    if (adev->usb) { // may fail
        ret = usb_out_write(adev->usb, buffer, bytes);
    } else {
        char strBuf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
        AM_LOGE("cur_out_devices=%s, fail to write usb", aml_audio_device_to_string(adev->cur_out_devices, strBuf));
    }
    pthread_mutex_unlock(&adev->usb_lock);
    return ret;
}

static ssize_t hw_write (struct audio_stream_out *stream
                  , const void *buffer
                  , size_t bytes
                  , audio_data_info_t * data_info)
{
    AM_LOGV ("+%s() buffer %p bytes %zu", __func__, buffer, bytes);
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    audio_devices_t bt_device = aml_audio_device_get_one_bt_device(adev->cur_out_devices);
    bool include_usb = aml_audio_device_contains_out_usb(adev->cur_out_devices);
    const uint16_t *tmp_buffer = buffer;
    int16_t *effect_tmp_buf = NULL;
    int ch = audio_channel_count_from_out_mask(data_info->channel_mask);
    int bytes_per_sample = audio_bytes_per_sample(data_info->audio_format);
    audio_format_t output_format = data_info->audio_format;
    if (output_format == AUDIO_FORMAT_IEC61937 && data_info->sub_format != AUDIO_FORMAT_DEFAULT) {
        output_format = data_info->sub_format;
    }

    int out_frames = 0;
    ssize_t ret = 0;
    int i;
    uint32_t latency_frames = 0;
    uint64_t total_frame = 0;
    uint64_t write_frames = 0;
    uint64_t  sys_total_cost = 0;
    uint64_t  stream_total_cost = 0;
    uint64_t  deep_buf_total_cost = 0;
    int  adjust_ms = 0;
    int  alsa_port = -1;
    int  alsa_delay_frame = 0;

    if (ch == 0 || bytes_per_sample == 0) {
        ALOGE("%s invalid ch =%d bytes_per_sample=%d", __func__, ch, bytes_per_sample);
        return -1;
    }

    out_frames = bytes / (ch * bytes_per_sample);
    adev->debug_flag = aml_audio_get_debug_flag();
    if (adev->debug_flag) {
        ALOGI("+%s() buffer %p bytes %zu, format %#x out %p hw_sync_mode %d, ch num %d\n",
            __func__, buffer, bytes, output_format, aml_out, aml_out->hw_sync_mode, ch);
    }

    pthread_mutex_lock(&adev->alsa_pcm_lock);
    aml_out->alsa_output_format = output_format;
    if (aml_out->stream_status != STREAM_HW_WRITING || aml_out->pcm == NULL) {
        ALOGI("%s, aml_out %p alsa open output_format %#x\n", __func__, aml_out, output_format);
        if (adev->useAudioMixer) {
            if (/*adev->audio_patching &&*/
                output_format != AUDIO_FORMAT_PCM_16_BIT &&
                output_format != AUDIO_FORMAT_PCM) {
                // TODO: mbox+dvb and bypass case
                ret = aml_alsa_output_open(stream);
                if (ret) {
                    ALOGE("%s() open failed", __func__);
                }
            } else {
                aml_out->pcm = getSubMixingPCMdev(adev->mixerData);
                if (aml_out->pcm == NULL) {
                    ALOGE("%s() get pcm handle failed", __func__);
                }
                if (adev->raw_to_pcm_flag && aml_out->pcm) {
                    int stop_now = true;

                    if (aml_audio_device_contains_out_arc(adev->cur_out_devices) &&
                        aml_audio_earctx_get_type(adev) == ATTEND_TYPE_DISCONNECT)
                        stop_now = false;

                    if (stop_now) {
                        ALOGI("disable raw_to_pcm_flag --");
                        pcm_stop(aml_out->pcm);
                        adev->raw_to_pcm_flag = false;
                        adev->hdmi_connect_triggered = false;
                    }
                }
            }
        } else {
            {
                ret = aml_alsa_output_open(stream);
                if (ret) {
                    ALOGE("%s() open failed", __func__);
                }
            }
        }
        if (ret == 0)
            aml_out->stream_status = STREAM_HW_WRITING;
    }

    if (eDolbyMS12Lib == adev->dolby_lib_type && !is_bypass_dolbyms12(stream)) {
       // remove old ms12 hwsync code into ms12_sync_callback
    } else {
        if (aml_out->hw_sync_mode && aml_out->is_insert_zero_data) {
            adjust_ms = aml_out->insert_zero_data_ms;
        }
    }
    if (aml_out->pcm ||
        bt_device != AUDIO_DEVICE_NONE || include_usb) {
#ifdef ADD_AUDIO_DELAY_INTERFACE
        int aml_audio_delay_type = -1;
        //The type of delay set by the upper-level API is AML_DELAY_OUTPORT_SPDIF_PCM
        if (is_STB(adev) && adev->sink_format == AUDIO_FORMAT_PCM_16_BIT && aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_HDMI)) {
            aml_audio_delay_type = AML_DELAY_OUTPORT_SPDIF_PCM;
        } else {
            aml_audio_delay_type = AML_DELAY_OUTPORT_ALL;
        }
        ret = aml_audio_delay_process(aml_audio_delay_type, (void *) tmp_buffer, bytes,
                output_format, MM_FULL_POWER_SAMPLING_RATE, ch);
        if (ret < 0) {
            //ALOGW("aml_audio_delay_process skip, ret:%#x", ret);
        }
#endif
        if (get_debug_value(AML_DEBUG_AUDIOHAL_AVSYNC_SAMPLER)) {
            alsa_delay_frame = aml_alsa_output_get_delayframe((struct audio_stream_out *)aml_out);
        }

        if (adjust_ms) {
            int adjust_bytes = 0;
            if ((output_format == AUDIO_FORMAT_E_AC3) || (output_format == AUDIO_FORMAT_AC3)) {
                int i = 0;
                int bAtmos = 0;
                int insert_frame = adjust_ms/32;
                int raw_size = 0;
                if (insert_frame > 0) {
                    char *raw_buf = NULL;
                    char *temp_buf = NULL;
                    /*atmos lock or input is ddp atmos*/
                    if (adev->atoms_lock_flag || adev->ms12.focus_is_dolby_atmos) {
                        bAtmos = 1;
                    }
                    raw_buf = aml_audio_get_muteframe(output_format, &raw_size, bAtmos);
                    ALOGI("insert atmos=%d raw frame size=%d times=%d", bAtmos, raw_size, insert_frame);
                    if (raw_buf && (raw_size > 0)) {
                        temp_buf = aml_audio_malloc(raw_size);
                        if (!temp_buf) {
                            ALOGE("%s malloc failed", __func__);
                            pthread_mutex_unlock(&adev->alsa_pcm_lock);
                            return -1;
                        }
                        for (i = 0; i < insert_frame; i++) {
                            memcpy(temp_buf, raw_buf, raw_size);
                            /*coverity[sleep]*/
                            ret = aml_alsa_output_write(stream, (void*)temp_buf, raw_size);
                            if (ret < 0) {
                                ALOGE("%s alsa write fail when insert", __func__);
                                break;
                            }
                        }
                        aml_audio_free(temp_buf);
                    }
                }
            } else {
                memset((void*)buffer, 0, bytes);
                if (is_TV(adev)) {
                    adjust_bytes = 48 * 32 * abs(adjust_ms);    //8ch 32 bit.
                } else {
                    adjust_bytes = 48 * 4 * abs(adjust_ms); // 2ch 16bit
                }
                adjust_bytes &= ~255;
                ALOGI("%s hwsync audio need %s %d ms,adjust bytes %d",
                      __func__, adjust_ms > 0 ? "insert" : "skip", abs(adjust_ms), adjust_bytes);
                if (adjust_ms > 0) {
                    char *buf = aml_audio_malloc(1024);
                    int write_size = 0;
                    if (!buf) {
                        ALOGE("%s malloc failed", __func__);
                        pthread_mutex_unlock(&adev->alsa_pcm_lock);
                        return -1;
                    }
                    memset(buf, 0, 1024);
                    while (adjust_bytes > 0) {
                        write_size = adjust_bytes > 1024 ? 1024 : adjust_bytes;
                        ret = aml_alsa_output_write(stream, (void*)buf, write_size);
                        if (ret < 0) {
                            ALOGE("%s alsa write fail when insert", __func__);
                            break;
                        }
                        adjust_bytes -= write_size;
                    }
                    aml_audio_free(buf);
                } else {
                    //do nothing.
                    /*
                    if (bytes > (size_t)adjust_bytes)
                        bytes -= adjust_bytes;
                    else
                        bytes = 0;
                    */
                }
            }
        }
        ret = aml_alsa_output_write(stream, (void *) buffer, bytes); // HDMI output HERE
        //ALOGE("!!aml_alsa_output_write"); ///zzz
        if (ret < 0) {
            ALOGE("ALSA out write fail");
            aml_out->frame_write_sum += out_frames;
        } else {
            if (!continuous_mode(adev)) {
                if ((output_format == AUDIO_FORMAT_AC3) ||
                    (output_format == AUDIO_FORMAT_E_AC3) ||
                    (output_format == AUDIO_FORMAT_MAT) ||
                    (output_format == AUDIO_FORMAT_DTS)) {
                    if (is_iec61937_format(stream) == true) {
                        //continuous_audio_mode = 0, when mixing-off and 7.1ch
                        //FIXME out_frames 4 or 16 when DD+ output???
                        aml_out->frame_write_sum += out_frames;

                    } else {
                        int sample_per_bytes = (output_format == AUDIO_FORMAT_MAT) ? 64 :
                                                (output_format == AUDIO_FORMAT_E_AC3) ? 16 : 4;

                        if (eDolbyDcvLib == adev->dolby_lib_type && aml_out->hal_format == AUDIO_FORMAT_IEC61937) {
                            aml_out->frame_write_sum = aml_out->input_bytes_size / audio_stream_out_frame_size(stream);
                            //aml_out->frame_write_sum += out_frames;
                        } else {
                            aml_out->frame_write_sum += bytes / sample_per_bytes; //old code
                            //aml_out->frame_write_sum = spdif_encoder_ad_get_total() / sample_per_bytes + aml_out->spdif_enc_init_frame_write_sum; //8.1
                        }
                    }
                } else {
                    aml_out->frame_write_sum += out_frames;
                    total_frame =  aml_out->frame_write_sum;
                }
            }
        }
    } else {
        usleep(5000);
    }
    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        latency_frames = aml_audio_out_get_ms12_latency_frames(stream);
    } else {
        latency_frames = out_get_latency_frames(stream);
    }

    pthread_mutex_unlock(&adev->alsa_pcm_lock);

#ifndef AUDIO_HAL_DISABLE_MS12
    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        /*it is the main alsa write function we need notify that to all sub-stream */
        adev->ms12.latency_frame = latency_frames;
    }
#endif
    /*
    */
    if (!continuous_mode(adev)) {
        if (aml_out->hal_internal_format == AUDIO_FORMAT_PCM_16_BIT ||
            aml_out->hal_internal_format == AUDIO_FORMAT_PCM_32_BIT) {
            write_frames = aml_out->input_bytes_size / aml_out->hal_frame_size;
            //total_frame = write_frames;
        } else {
            if (eDolbyMS12Lib != adev->dolby_lib_type) {
                total_frame = aml_out->frame_write_sum + aml_out->frame_skip_sum;
            } else {
                total_frame = aml_out->frame_write_sum + aml_out->frame_skip_sum + aml_out->frame_offset;
            }
        }
    } else {
        if (eDolbyMS12Lib == adev->dolby_lib_type) {
            if (!audio_is_linear_pcm(aml_out->hal_internal_format)) {
                /*use the pcm which is generated by udc, to get the total frame by nbytes/nbytes_per_sample
                 *Please be careful about the aml_out->continuous_audio_offset;*/

                total_frame = dolby_ms12_get_main_pcm_generated(stream);
                write_frames =  aml_out->total_ddp_frame_nblks * 256;/*256samples in one block*/
                if (adev->debug_flag) {
                    ALOGI("%s,total_frame %"PRIu64" write_frames %"PRIu64" total frame block nums %"PRIu64"",
                        __func__, total_frame, write_frames, aml_out->total_ddp_frame_nblks);
                }
            }
            /*case 3:pcm_hwsync*/
            else if (aml_out->hw_sync_mode) {
                total_frame = dolby_ms12_get_main_pcm_generated(stream);
            }
            /*case 1:pcm_direct+pcm_normal*/
            else {
                /*system volume calculation is done inside aux write thread*/
                total_frame = dolby_ms12_get_main_pcm_generated(stream);
                //write_frames = (aml_out->input_bytes_size - dolby_ms12_get_system_buffer_avail(NULL)) / 4;
                //total_frame = write_frames;
            }
        }

    }

    /*we should also to calculate the alsa latency*/
    {
        // currently only pcm hwsync stream will use frame_write_sum_updated
        bool frame_write_sum_updated = true;
        struct aml_stream_out *pcm_hwsync_out = NULL;

        pcm_hwsync_out = adev->active_outputs[STREAM_PCM_HWSYNC];
        if (pcm_hwsync_out && !pcm_hwsync_out->is_closing && pcm_hwsync_out->total_write_size) {
            frame_write_sum_updated = pcm_hwsync_out->frame_write_sum_updated;
        }

        /* SWPL-88828
         * If out_get_presentation_position() and hw_write()
         * are called by different threads, frames_written_hw
         * and timestamp may not be updated synchronously. This can cause jitter.
         */
        pthread_mutex_lock(&aml_out->apts_update_lock);
        clock_gettime (CLOCK_MONOTONIC, &aml_out->timestamp);
        aml_out->lasttimestamp.tv_sec = aml_out->timestamp.tv_sec;
        aml_out->lasttimestamp.tv_nsec = aml_out->timestamp.tv_nsec;
        if (total_frame >= latency_frames) {
            if (frame_write_sum_updated || adev->ms12.main_input_insert_zero) {
                /*coverity[use]*/
                aml_out->last_frames_position = total_frame;
            } else {
                aml_out->last_frames_position = total_frame - latency_frames;
            }
            ALOGV("%s  frame_write_sum_updated:%d, total_frame:%" PRIu64 ", latency_frames:%u", __func__, frame_write_sum_updated, total_frame, latency_frames);
        } else {
            aml_out->last_frames_position = 0;
        }
        aml_out->position_update = 1;
        pthread_mutex_unlock(&aml_out->apts_update_lock);
        //ALOGI("position =%lld time sec = %ld, nanosec = %ld", aml_out->last_frames_position, aml_out->lasttimestamp.tv_sec , aml_out->lasttimestamp.tv_nsec);
    }

#ifndef AUDIO_HAL_DISABLE_MS12
    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        /* check sys audio position */
        struct timespec temp_timestamp;
        void *expand_mixer = adev->ms12_expand_sys_mixer;
        int mixer_port_id = adev->sys_audio_stream_mixer_port_id;

        if (expand_mixer && mixer_port_id >= 0) {
            ms12_expand_sys_mix_inport_get_position(expand_mixer, mixer_port_id, &sys_total_cost, &temp_timestamp);
        } else {
            sys_total_cost = dolby_ms12_get_consumed_sys_audio();
        }

        if (adev->ms12.last_sys_audio_cost_pos != sys_total_cost) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            adev->ms12.sys_audio_timestamp.tv_sec = ts.tv_sec;
            adev->ms12.sys_audio_timestamp.tv_nsec = ts.tv_nsec;
            /*FIXME. 2ch 16 bit audio */
            stream_total_cost = adev->ms12.sys_audio_base_pos + adev->ms12.sys_audio_skip + sys_total_cost;
            if (stream_total_cost > latency_frames) {
                adev->ms12.sys_audio_frame_pos = stream_total_cost - latency_frames;
            } else {
                adev->ms12.sys_audio_frame_pos = 0;
            }
            adev->ms12.sys_data_write2alsa_status = true;
            /*if it is pcm output, we need update its timestamp here*/
            if (audio_is_linear_pcm(adev->sink_format)) {
                ms12_update_system_current_write_timestamp(stream);
            }
        }

        /* check deep buffer audio position */
        deep_buf_total_cost = dolby_ms12_get_consumed_deep_buffer_audio();
        if (deep_buf_total_cost < adev->ms12.last_deep_buf_stream_frames) {
            ALOGE("%s invalid last_deep_buf_stream_frames %" PRIu64 " reset to %" PRIu64 "", __func__,
                adev->ms12.last_deep_buf_stream_frames, deep_buf_total_cost);
            adev->ms12.last_deep_buf_stream_frames = deep_buf_total_cost;
        }
        deep_buf_total_cost -= adev->ms12.last_deep_buf_stream_frames;

        if (adev->ms12.last_deep_buf_audio_cost_pos != deep_buf_total_cost) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            adev->ms12.deep_buf_audio_timestamp.tv_sec = ts.tv_sec;
            adev->ms12.deep_buf_audio_timestamp.tv_nsec = ts.tv_nsec;
            /*FIXME. 2ch 16 bit audio */
            stream_total_cost = adev->ms12.deep_buf_audio_base_pos + adev->ms12.deep_buf_audio_skip + deep_buf_total_cost;
            if (stream_total_cost > latency_frames) {
                adev->ms12.deep_buf_audio_frame_pos = stream_total_cost - latency_frames;
            } else {
                adev->ms12.deep_buf_audio_frame_pos = 0;
            }
            adev->ms12.deep_buf_write2alsa_status = true;
        }

        if (adev->debug_flag) {
            ALOGI("%s  ms12.last_frames_position:%" PRIu64 ",last_ms12_pcm_out_position:%" PRIu64 "; sys audio pos %"PRIu64" ms ,sys_total_cost %"PRIu64",base pos %"PRIu64",latency %d \n", __func__,
                  adev->ms12.last_frames_position, adev->ms12.last_ms12_pcm_out_position,
                  adev->ms12.sys_audio_frame_pos/48,sys_total_cost,adev->ms12.sys_audio_base_pos,latency_frames);
            if (deep_buf_total_cost != (uint64_t)-1) {
                ALOGI("%s  deep buf audio pos %"PRIu64" ms ,deep_buf_total_cost %"PRIu64",base pos %"PRIu64",latency %d \n", __func__,
                    adev->ms12.deep_buf_audio_frame_pos/48, deep_buf_total_cost, adev->ms12.deep_buf_audio_base_pos, latency_frames);
            }
        }
        adev->ms12.last_sys_audio_cost_pos = sys_total_cost;
        adev->ms12.last_deep_buf_audio_cost_pos = deep_buf_total_cost;
    }
#endif
    if (adev->debug_flag) {
        AM_LOGI("io %d: out:%p pcm handle %p format input:%s output:%s 61937: %d",
              aml_out->io_handle, stream, aml_out->pcm, audioFormat2Str(aml_out->hal_internal_format),
              audioFormat2Str(output_format), is_iec61937_format(stream));
        if ((aml_out->hal_internal_format == AUDIO_FORMAT_AC3) || (aml_out->hal_internal_format == AUDIO_FORMAT_E_AC3)) {
            ALOGI("%s() total_frame %"PRIu64" latency_frames %d last_frames_position %"PRIu64" total write %"PRIu64" total writes frames %"PRIu64" diff latency %"PRIu64" ms\n",
                  __FUNCTION__, total_frame, latency_frames, aml_out->last_frames_position, aml_out->input_bytes_size, write_frames, (write_frames - total_frame) / 48);
        } else {
            ALOGI("%s() total_frame %"PRIu64" latency_frames %d last_frames_position %"PRIu64" total write %"PRIu64" total writes frames %"PRIu64" diff latency %"PRIu64" ms\n",
                  __FUNCTION__, total_frame, latency_frames, aml_out->last_frames_position, aml_out->input_bytes_size, write_frames, (write_frames - aml_out->last_frames_position) / 48);
        }
    }

    if (get_debug_value(AML_DEBUG_AUDIOHAL_DETECT_ZERO_DATA)) {
        int max_diff_ms = 48;
        int64_t curr_time_ms = aml_gettime()/1000;
        int64_t diff_time_ms = curr_time_ms - aml_out->trace_last_write_time_ms;

        if (eDolbyMS12Lib == adev->dolby_lib_type) {
            max_diff_ms = adev->ms12.alsa_limit_frame / 48;
            max_diff_ms *= 1.2;
        }
        if (aml_out->trace_last_write_time_ms > 0 && (diff_time_ms >= max_diff_ms)) {
            aml_audio_trace_int("hw_write_gap", diff_time_ms);
            ALOGI("%s : atrace name(value) : %s %" PRId64 "", __func__, "hw_write_gap", diff_time_ms);
            property_set(AML_TRACE_STREAM_ZERO_PROP, "1");
        }
        aml_out->trace_last_write_time_ms = curr_time_ms;
    }

    if (get_debug_value(AML_DEBUG_AUDIOHAL_AVSYNC_SAMPLER)) {
        int channels_num = audio_channel_count_from_out_mask(data_info->channel_mask);
        audio_format_t format = data_info->audio_format;
        int threshold_16bit = 400;

        aml_out->sampler_info.alsa_delay_ms = alsa_delay_frame / 48;
        aml_avsync_sampler_out_parse_tone(aml_out, buffer, out_frames, channels_num, format, threshold_16bit);
    }

    return ret;
}

int sink_device_volume_config(struct aml_audio_device *adev, audio_data_info_t *out_data_info)
{
    bool fixed_digital_volume = adev->board_config.fixed_digital_output_volume;
    float src_volume = aml_audio_get_s_gain_by_src(adev, get_dev_patch_src(adev));
    float hp_vol = 0.0, spdif_vol = 0.0;

    if (aml_audio_device_contains_out_headphone(adev->cur_out_devices)) {
        hp_vol = src_volume * adev->eq_data.p_gain.headphone * adev->sink_gain[OUTPORT_HEADPHONE];
    }

    spdif_vol = src_volume * adev->eq_data.p_gain.spdif_arc;
    if (!fixed_digital_volume) {
        spdif_vol *= adev->sink_gain[OUTPORT_SPDIF];
    }

    out_data_info->hp_volume = hp_vol;
    out_data_info->spdif_volume = spdif_vol;
    AM_LOGV("fixed_digital_volume:%d hp_vol:%f spdif_vol:%f fixed_digital_volume=%d", fixed_digital_volume, hp_vol, spdif_vol, fixed_digital_volume);

    return 0;
}

ssize_t aml_audio_pcm_output(struct audio_stream_out *stream,
                                const void *buffer,
                                size_t bytes,
                                audio_data_info_t * data_info) {
    ssize_t ret = 0;
    void *output_buffer = NULL;
    size_t output_buffer_bytes = 0;
    audio_data_info_t out_data_info = { 0 };
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;

#ifdef SUPPORT_KARAOKE
    /* set config to usb mic karaoke */
    struct kara_manager *kara = &adev->usb_audio.karaoke;
    if (karaoke_get_on(kara) && !karaoke_get_start(kara)) {
        karaoke_get_audioCfg_from_data_info(&kara->mixout_config, data_info);
    }
    /* compare new audio_data_info with old audioCfg in karaoke */
    if (karaoke_get_on(kara) && karaoke_get_start(kara)) {
        if (!karaoke_compare_data_info(&kara->mixout_config, data_info)) {
            karaoke_close(kara);// close karaoke to restart
        }
    }
    /*do mix usb mic karaoke */
    karaoke_check_mix_output(kara, (void *)buffer, bytes);

    /* set config to linein mic karaoke */
    struct kara_manager *linein_kara = &adev->linein_karaoke;
    if (karaoke_get_on(linein_kara) && !karaoke_get_start(linein_kara)) {
        karaoke_get_audioCfg_from_data_info(&linein_kara->mixout_config, data_info);
        /*fix usb mic noise issue when linein mic work after usb*/
        if (karaoke_get_start(kara))
            karaoke_close(kara);
    }
    /* compare new audio_data_info with old audioCfg in karaoke */
    if (karaoke_get_on(linein_kara) && karaoke_get_start(linein_kara)) {
        if (!karaoke_compare_data_info(&linein_kara->mixout_config, data_info)) {
            karaoke_close(linein_kara);// close karaoke to restart
        }
    }
    /*do mix linein mic karaoke*/
    karaoke_check_mix_output(linein_kara, (void *)buffer, bytes);
#endif

    /* MS12 write extra pcm data for headphone/bt/usb/arc, here to drop data if don't support multi ch spk */
    if (data_info->target_audio_device_out & AUDIO_DEVICE_OUT_WIRED_HEADPHONE) {
        if (adev->board_config.is_multi_channel_spk) {
            /* bt_sco/usb/bt a2dp */
            audio_hal_data_processing((struct audio_stream_out *)stream, buffer, bytes, data_info,
                 &output_buffer, &output_buffer_bytes, &out_data_info);

            /* headphone + spdif/arc pcm output */
            /* free alsa card if bt_sco exists */
            if (aml_audio_device_contains_out_sco(adev->cur_out_devices)) {
                alsa_proxy_close(&out_data_info); // only free once internal
                return ret;
            }
            /* same as raw to pcm flag to restart HW same source */
            if (adev->proxy_restart_flag) {
                ret = alsa_proxy_stop(&out_data_info);
                if (ret == 0)
                    adev->proxy_restart_flag = false;
            }
            sink_device_volume_config(adev, &out_data_info);
            alsa_proxy_write(output_buffer, output_buffer_bytes, &out_data_info);
        }
    } else if (audio_hal_data_processing((struct audio_stream_out *)stream, buffer, bytes, data_info, &output_buffer, &output_buffer_bytes, &out_data_info) == 0) {
        ret = hw_write(stream, output_buffer, output_buffer_bytes, &out_data_info);
    }

    return ret;
}

ssize_t aml_audio_close_pcm_output(struct audio_stream_out *stream)
{
    ssize_t ret = 0;
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = NULL;

    if (aml_out) {
        adev = aml_out->dev;

        if (adev->board_config.is_multi_channel_spk) {
            audio_data_info_t info;

            info.target_audio_device_out = AUDIO_DEVICE_OUT_WIRED_HEADPHONE;
            alsa_proxy_close(&info);
        }
        pthread_mutex_lock(&adev->alsa_pcm_lock);
        if (aml_out->stream_status == STREAM_HW_WRITING) {
            aml_alsa_output_close(stream);
            aml_out->stream_status = STREAM_STANDBY;
        }
        pthread_mutex_unlock(&adev->alsa_pcm_lock);
    }
    return ret;
}
