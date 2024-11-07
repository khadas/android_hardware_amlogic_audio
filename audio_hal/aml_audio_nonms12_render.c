/*
 * Copyright (C) 2021 Amlogic Corporation.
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

#define LOG_TAG "audio_hw_hal_render"
//#define LOG_NDEBUG 0

#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <cutils/log.h>
#include <aml_volume_utils.h>
#include <aml_android_utils.h>
#include <inttypes.h>

#include "audio_hw.h"
#include "audio_hw_utils.h"
#ifdef ENABLE_DVB_PATCH
#include "dtv_patch_utils.h"
#endif
#include "aml_dec_api.h"
#include "aml_ddp_dec_api.h"
#include "aml_audio_spdifout.h"
#include "alsa_config_parameters.h"
#include "aml_data_utils.h"
#include "aml_audio_ms12_sync.h"
#include "aml_audio_output.h"
#include "dolby_lib_api.h"
#include "dtv_private_object.h"
#include <cutils/properties.h>
#include <fcntl.h>
#include "audio_hw_resource_mgr.h"
#include "dtv_patch_hal_avsync.h"
#include "audio_hw_ms12.h"
#include "aml_stream_manager.h"
#include "audio_data_process.h"

extern unsigned long decoder_apts_lookup(unsigned int offset);
extern int32_t PtsServ_ioctl(int32_t PServerDevId, int32_t PServerCmd, uint64_t param);
static void aml_audio_stream_volume_process(struct audio_stream_out *stream, void *buf, int sample_size, int channels, int bytes) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *aml_dev = aml_out->dev;
    float volume[8],last_volume[8];
    volume[0]   = aml_out->volume_l;
    volume[1]   = aml_out->volume_r;

    /*
    for non tv, system sound vol control at audioflinger, so dtv sound vol
    control need to do before mixing.
    */
    if (!is_TV(aml_dev)) {
        float port_gain = 1.0;
        if ((aml_dev->cur_out_devices & AUDIO_DEVICE_OUT_HDMI) != 0) {
            if (is_dev_patch_running(aml_dev)) {
               port_gain = aml_dev->sink_gain[OUTPORT_HDMI];
            }
        } else if (is_include_a2dp_out_port(aml_dev->cur_out_devices)) {
            if (is_dev_patch_running(aml_dev))
               port_gain = aml_dev->sink_gain[OUTPORT_A2DP];
        } else if (is_include_usb_out_port(aml_dev->cur_out_devices)) {
            if (is_dev_patch_running(aml_dev)) {
               port_gain = aml_dev->sink_gain[OUTPORT_USB_HEADSET];
            }
        } else  if ((aml_dev->cur_out_devices & AUDIO_DEVICE_OUT_SPEAKER) != 0) {
            port_gain = aml_dev->sink_gain[OUTPORT_SPEAKER];
        }
        if (aml_dev->debug_flag > 100) {
            ALOGI("[%s:%d] gain:%f, out_device:%#x, cur_out_devices:%#x", __func__, __LINE__,
                port_gain, aml_out->out_device, aml_dev->cur_out_devices);
        }
        volume[0] *= port_gain;
        volume[1] *= port_gain;
    }
    /* If there is a dev->mix patch, the volume is handled in the in_read func. */
    if (aml_dev->dev2mix_patch) {
        volume[0] = volume[1] = 1.0;
    }
    /*
    Indeed,all the input source main need to be applied before the mixer
    need hdmi/av.. source gain here also.now only DTV available.
    */
    if (is_same_patch_src(aml_dev, SRC_DTV)) {
        volume[0] *= get_dtv_volume(aml_dev);
        volume[1] *= get_dtv_volume(aml_dev);
    }
    last_volume[0] = aml_out->last_volume_l;
    last_volume[1] = aml_out->last_volume_r;
    /*
    android only support max stereo stream volume configuration,we have to reuse left volume as
    C/LFE/Ls/Rs/Lrs/Rrs volume
    */
    if (channels > 2) {
        for (int ch = 2; ch < channels; ch ++) {
            last_volume[ch] = last_volume[0];
            volume[ch] = volume[0];
        }
    }
    apply_volume_fade(last_volume, volume, buf, sample_size, channels, bytes);
    aml_out->last_volume_l = volume[0];
    aml_out->last_volume_r = volume[1];
    return;
}

static inline bool check_sink_pcm_sr_cap(struct aml_audio_device *adev, int sample_rate)
{
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);

    switch (sample_rate) {
        case 32000: return !!(hdmi_desc->pcm_fmt.sample_rate_mask & (1<<0));
        case 44100: return !!(hdmi_desc->pcm_fmt.sample_rate_mask & (1<<1));
        case 48000: return !!(hdmi_desc->pcm_fmt.sample_rate_mask & (1<<2));
        case 88200: return !!(hdmi_desc->pcm_fmt.sample_rate_mask & (1<<3));
        case 96000: return !!(hdmi_desc->pcm_fmt.sample_rate_mask & (1<<4));
        case 176400: return !!(hdmi_desc->pcm_fmt.sample_rate_mask & (1<<5));
        case 192000: return !!(hdmi_desc->pcm_fmt.sample_rate_mask & (1<<6));
        default: return false;
    }

    return false;
}

ssize_t aml_audio_spdif_output(struct audio_stream_out *stream, void **spdifout_handle, dec_data_info_t * data_info)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *aml_dev = aml_out->dev;
    int ret = 0;

    if (data_info->data_len <= 0) {
        return -1;
    }

    if (is_same_patch_src(aml_dev, SRC_DTV) && is_dev_patch_exist(aml_dev) && get_dev_patch(aml_dev)->need_drop_size > 0) {
        if (aml_dev->debug_flag > 1)
            ALOGI("%s, av sync drop data,need_drop_size=%d\n",
                __FUNCTION__, get_dev_patch(aml_dev)->need_drop_size);
        return ret;
    }

    //current stream not write spdif alsa, if there had active raw stream.
    ret = aml_check_spdif_write_policy(aml_out);
    if (ret != AML_WRITE_POLICY_APPROVAL) {
        AM_LOGV(" aml_out:%p  format:0x%x  writePolicy:%d", aml_out, aml_out->hal_internal_format, ret);
        return ret;
    }

    if (*spdifout_handle == NULL) {
        spdif_config_t spdif_config = { 0 };
        spdif_config.audio_format = data_info->data_format;
        spdif_config.channel_mask = AUDIO_CHANNEL_OUT_STEREO;
        spdif_config.mute = aml_out->offload_mute;
        spdif_config.data_ch = data_info->data_ch;
        if (spdif_config.data_ch == 0) {
            spdif_config.data_ch = 2;
        }
        if (spdif_config.audio_format == AUDIO_FORMAT_IEC61937) {
            spdif_config.sub_format = data_info->sub_format;
            if ((spdif_config.sub_format == AUDIO_FORMAT_MPEGH || spdif_config.sub_format == AUDIO_FORMAT_DTS_HD
                || spdif_config.sub_format == AUDIO_FORMAT_MAT || spdif_config.sub_format == AUDIO_FORMAT_DOLBY_TRUEHD)
                && spdif_config.data_ch == 8) {
                spdif_config.channel_mask = AUDIO_CHANNEL_OUT_7POINT1;
            }
            if (spdif_config.sub_format == AUDIO_FORMAT_IEC61937) {
                spdif_config.channel_mask = audio_channel_out_mask_from_count(data_info->data_ch);
            }
        } else if (audio_is_linear_pcm(spdif_config.audio_format)) {
            if (data_info->data_ch == 6) {
                spdif_config.channel_mask = AUDIO_CHANNEL_OUT_5POINT1;
            } else if (data_info->data_ch == 8) {
                spdif_config.channel_mask = AUDIO_CHANNEL_OUT_7POINT1;
            }
        }
        spdif_config.is_dtscd = data_info->is_dtscd;
        spdif_config.rate = data_info->data_sr;
        ret = aml_audio_spdifout_open(spdifout_handle, &spdif_config);
        if (ret != 0) {
            return -1;
        }
        ALOGI("%s, aml_out->offload_mute=%d, spdifout_handle:%p, spdifout2_handle:%p\n",
                __FUNCTION__, aml_out->offload_mute, aml_out->spdifout_handle, aml_out->spdifout2_handle);
        if (true == aml_out->offload_mute && aml_out->spdifout_handle) {
            aml_audio_spdifout_mute(aml_out->spdifout_handle, aml_out->offload_mute);
        }
    }

    ALOGV("[%s:%d] format =0x%x length =%d", __func__, __LINE__, data_info->data_format, data_info->data_len);
    ret = aml_audio_spdifout_process(*spdifout_handle, data_info->buf, data_info->data_len);
    if (ret == AML_SPDIFOUT_PROCESS_ALSA_IS_NULL) {
        ALOGW("%s: close spdifout %p, then auto reopen it next call", __func__,*spdifout_handle);
        aml_audio_spdifout_close(*spdifout_handle);
        *spdifout_handle = NULL;
    }

    return ret;
}

int aml_audio_nonms12_render(struct audio_stream_out *stream, void *abuffer)
{
    aml_audio_buffer_t *inBuffer = (aml_audio_buffer_t *)abuffer;
    const void *buffer = inBuffer->pData;
    size_t bytes = inBuffer->size;

    int decoder_ret = -1,ret = -1;
    int dec_used_size = 0;
    int left_bytes = 0;
    int used_size = 0;
    bool  try_again = false;
    int alsa_latency = 0;
    int decoder_latency = 0;
    int decoder_remain_cache = 0;
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_audio_patch *patch = get_dev_patch(adev);
    struct aml_native_postprocess *VX_postprocess = &adev->native_postprocess;
    struct aml_mixer_handle *mixer_handle = &(adev->alsa_mixer);
    audio_type_parse_t *audio_type_status = NULL;

    int return_bytes = bytes;
    int out_frames = 0;
    void *input_buffer = (void *)buffer;
    audio_data_info_t data_info = { 0 };
    int duration = 0;
    bool speed_enabled = false;
    bool dts_pcm_direct_output = false;
    int decoder_remain_size = 0;
    int ret_size;
#ifdef ENABLE_DVB_PATCH
    dtvsync_process_res process_result = DTVSYNC_AUDIO_OUTPUT;
    bool dtv_stream_flag = patch && is_same_patch_src(adev, SRC_DTV) && aml_out->is_tv_src_stream;
    bool do_sync_flag = patch && dtv_stream_flag && patch->skip_amadec_flag;
#endif
    aml_audio_buffer_info_t *pBuffer = aml_out->audio_buffer;
    aml_audio_buffer_t *outPcmBuffer = pBuffer->outBuffer[AUDIO_BUFFER_OUT_PCM];
    aml_audio_buffer_t *outRawBuffer = pBuffer->outBuffer[AUDIO_BUFFER_OUT_RAW];
    aml_audio_buffer_t *outConvertRawBuffer = pBuffer->outBuffer[AUDIO_BUFFER_OUT_CONVERT_RAW];
    buffer_data_format_t pcmDataFormat = {0};
    bool useAudioMixer = false;

    if (aml_out->aml_dec == NULL) {
        config_output(stream, true);
    }

    aml_dec_t *aml_dec = aml_out->aml_dec;

    if (patch != NULL) {
        audio_type_status = (audio_type_parse_t *)patch->audio_parse_para;
    }

    if (aml_dec) {
#ifdef ENABLE_DVB_PATCH
        if (dtv_stream_flag  && patch->decoder_offset == 0) {
            if (patch->cur_package) {
                if (!is_dtv_multi_demux(adev) && adev->singleDmxNonTunnelMode) {
                    aml_dec->in_frame_pts = decoder_apts_lookup((unsigned int)patch->decoder_offset);
                }
                else
                    aml_dec->first_in_frame_pts = patch->cur_package->pts;
            } else {
                ALOGW("patch->cur_package NULL ");
            }
            aml_dec->last_synced_frame_pts = -1;
            aml_dec->out_synced_frame_count = 0;
            ALOGV("first_in_frame_pts %" PRId64 " ms" , aml_dec->first_in_frame_pts / 90);
        }
        if (do_sync_flag) {
            get_dtv_checkin_pts(stream, &aml_dec->in_frame_pts, aml_dec->out_frame_pts, &aml_dec->out_frames);
        }
#endif
        if (is_dolby_ddp_support_compression_format(aml_out->hal_internal_format)) {
            struct dolby_ddp_dec *ddp_dec = (struct dolby_ddp_dec *)aml_dec;
            decoder_remain_size = ddp_dec->remain_size;
        }

        dec_data_info_t * dec_pcm_data = &aml_dec->dec_pcm_data;
        dec_data_info_t * dec_raw_data = &aml_dec->dec_raw_data;
        dec_data_info_t * raw_in_data  = &aml_dec->raw_in_data;
        aml_dec->output_format = choose_dtv_pcm_output_format(get_primary_out_format(adev));
        aml_dec->dolby_lib_type = adev->dolby_lib_type;
        left_bytes = bytes;

        do {
            ALOGV("%s() in raw len=%d", __func__, left_bytes);
            used_size = 0;
            pthread_mutex_lock(&aml_out->dec_MutexLock);
            decoder_ret = aml_decoder_process(aml_dec, (unsigned char *)buffer + dec_used_size, left_bytes, &used_size);
            pthread_mutex_unlock(&aml_out->dec_MutexLock);

            /*if (adev && is_same_patch_src(adev,SRC_DTV) && is_dev_patch_running(adev) && is_dolby_ddp_support_compression_format(aml_out->hal_internal_format)) {
                struct dolby_ddp_dec *ddp_dec = (struct dolby_ddp_dec *)aml_dec;
                patch->in_read_frame_size = ddp_dec->curFrmSize;
            }*/  //TBD

            if (decoder_ret == AML_DEC_RETURN_TYPE_CACHE_DATA) {
                ALOGV("[%s:%d] cache the data to decode", __func__, __LINE__);
                break;
            } else if (decoder_ret < 0) {
                ALOGV("[%s:%d] aml_decoder_process error, ret:%d", __func__, __LINE__, decoder_ret);
            }
            if (get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT)) {
                if (dec_pcm_data->data_len)
                check_audio_level("dec pcm", dec_pcm_data->buf, dec_pcm_data->data_len);
            }

            pcmDataFormat.channelCount = dec_pcm_data->data_ch;
            pcmDataFormat.channelMask = audio_channel_out_mask_from_count(dec_pcm_data->data_ch);
            pcmDataFormat.format = dec_pcm_data->data_format;
            pcmDataFormat.sampleRate = dec_pcm_data->data_sr;
            left_bytes -= used_size;
            dec_used_size += used_size;
            ALOGV("used_size %d total used size %d %s() left_bytes =%d pcm len =%d raw len=%d",
                used_size, dec_used_size, __func__, left_bytes, dec_pcm_data->data_len, dec_raw_data->data_len);

            if (aml_out->optical_format != adev->optical_format ||
                adev->sink_format_changed) {
                ALOGI("optical format change from 0x%x --> 0x%x", aml_out->optical_format, adev->optical_format);
                aml_out->optical_format = adev->optical_format;
                adev->sink_format_changed = false;
                if (aml_out->spdifout_handle != NULL) {
                    aml_audio_spdifout_close(aml_out->spdifout_handle);
                    aml_out->spdifout_handle = NULL;
                }
                if (aml_out->spdifout2_handle != NULL) {
                    aml_audio_spdifout_close(aml_out->spdifout2_handle);
                    aml_out->spdifout2_handle = NULL;
                }

            }

            // write pcm data
            if (dec_pcm_data->data_ch != aml_out->hal_ch) {
                ALOGI("[%s:%d] open stream channel != decoder config channel dec_pcm_data->data_ch %d aml_out->hal_ch=%d",__FUNCTION__,__LINE__,dec_pcm_data->data_ch,aml_out->hal_ch);
                aml_out->hal_ch = dec_pcm_data->data_ch;
                aml_out->hal_channel_mask = audio_channel_out_mask_from_count(aml_out->hal_ch);
            }
            if (dec_pcm_data->data_len > 0) {
                // aml_dump_audio_bitstreams("/data/vendor/audiohal/dec_data.raw", dec_pcm_data->buf, dec_pcm_data->data_len);
                aml_dec->out_frame_pts = aml_dec->in_frame_pts + (90 * aml_dec->out_frames /(dec_pcm_data->data_sr / 1000));
                if (dec_pcm_data->data_ch != 0)
                    aml_dec->out_frames += dec_pcm_data->data_len / (int)(audio_bytes_per_sample(get_primary_out_format(adev)) * dec_pcm_data->data_ch);
                if (get_debug_value(AML_DEBUG_AUDIOHAL_AUT)) {
                    ALOGI("pes_pts: %" PRIx64 ", frame_pts: %" PRIx64 ", pcm[len:%d, dur:%dms, total_dur:%dms].",\
                        aml_dec->in_frame_pts, aml_dec->out_frame_pts, dec_pcm_data->data_len,\
                        dec_pcm_data->data_len * 1000 / ((int)audio_bytes_per_sample(get_primary_out_format(adev)) * dec_pcm_data->data_ch * dec_pcm_data->data_sr),\
                        aml_dec->out_frames /(dec_pcm_data->data_sr / 1000));
                }
                if (is_dolby_ddp_support_compression_format(aml_out->hal_internal_format)) {
                    decoder_remain_cache = (decoder_remain_size > raw_in_data->data_len / 2) ? DDP_DECODER_CACHE : 0;
                    decoder_latency = DDP_DECODER_CACHE + decoder_remain_cache;
                }
#ifdef ENABLE_DVB_PATCH
                if (do_sync_flag && aml_dec->debug_synced_frame_pts_flag) {
                    int pre_zero_samples = 0;
                    bool is_beep_frame = check_beep_frame(dec_pcm_data->buf, dec_pcm_data->data_len, &pre_zero_samples);
                    if (is_beep_frame)  {
                        int timems = (aml_dec->out_frame_pts - aml_out->aml_dec->first_in_frame_pts - decoder_latency) / 90;
                        if ( aml_dec->last_synced_frame_pts != -1 && aml_dec->out_frame_pts - aml_dec->last_synced_frame_pts <= 90 * 80) {
                            ALOGV("same beep frame ");
                        } else {
                           aml_dec->out_synced_frame_count++;
                           int actual_synced_frame_ms = timems + pre_zero_samples / (2 * (dec_pcm_data->data_sr / 1000));
                           ALOGI("count %d out_frame_pts %" PRId64 " ms decoder out synced frame at %d ms pre_zero_samples %d actual_synced_frame %d ms",
                               aml_dec->out_synced_frame_count, aml_dec->out_frame_pts / 90, timems, pre_zero_samples, actual_synced_frame_ms);
                           aml_dec->last_synced_frame_pts = aml_dec->out_frame_pts;
                        }
                    }
                }
                if ( dtv_stream_flag &&
                    (is_dtv_start_mute(adev) || adev->tv_mute)) {
                    memset(dec_pcm_data->buf, 0, dec_pcm_data->data_len);
                }
#endif
                //TODO: using decoder output buffer format as next processing format
                //Now, it's wrong so add some handle here
                audio_format_t output_format;
                if (audio_is_linear_pcm(aml_out->hal_internal_format)) {
                    output_format = aml_out->hal_internal_format;
                } else if (dec_pcm_data->data_format == AUDIO_FORMAT_PCM_32_BIT) {
                    output_format = AUDIO_FORMAT_PCM_32_BIT;
                } else {
                    output_format = AUDIO_FORMAT_PCM_16_BIT;
                }
                void  *dec_data = (void *)dec_pcm_data->buf;
                int pcm_len = dec_pcm_data->data_len;

                if (patch) {
                    if (patch->sample_rate != dec_pcm_data->data_sr) {
                        adev->sink_format_changed = true;
                    }
                    patch->sample_rate = dec_pcm_data->data_sr;
                }

                /* For dts certification:
                 * DTS 88.2K/96K pcm direct output case.
                 * If the PCM after decoding is 88.2k/96k, then direct output.
                 * Need to check whether HDMI sink supports 88.2k/96k or not.*/
                if (adev->digital_audio_mode == AML_DIGITAL_AUDIO_MODE_PCM
                    && is_dts_format(aml_out->hal_internal_format)
                    && dec_pcm_data->data_sr > 48000
                    && check_sink_pcm_sr_cap(adev, dec_pcm_data->data_sr)) {

                    dts_pcm_direct_output = true;
                }

                int input_sr = dec_pcm_data->data_sr;
                int output_sr = OUTPUT_ALSA_SAMPLERATE;
                if (!is_dts_format(aml_out->hal_internal_format))
                    output_sr = nego_sample_rate(input_sr, dec_pcm_data->data_format,
                                                 adev->cur_out_devices);
                if (input_sr != output_sr) {
                    audio_resample_config_t cfg = {
                        .aformat = output_format,
                        .channels = dec_pcm_data->data_ch,
                        .input_sr = input_sr,
                        .output_sr = output_sr,
                    };
                    ret = aml_audio_resample_process_ex(&aml_out->resample_handle, &cfg, dec_data, pcm_len);
                    if (ret != 0) {
                        AM_LOGE("aml_audio_resample_process_ex fail ret=%d", ret);
                    } else {
                        dec_data = aml_out->resample_handle->resample_buffer;
                        pcm_len = aml_out->resample_handle->resample_size;
                    }
                }
                aml_out->config.rate = output_sr;
                if (!is_TV(adev)) {
                    aml_out->config.channels = dec_pcm_data->data_ch;
                }
                pcmDataFormat.sampleRate = output_sr;

                /*process the stream volume before mix*/
                aml_audio_stream_volume_process(stream, dec_data, audio_bytes_per_sample(output_format), dec_pcm_data->data_ch, pcm_len);

                if ((adev->effect_ctrl.effect_mode == EFFECT_MODE_DAP) || (adev->effect_ctrl.effect_mode == EFFECT_MODE_OFF)) {
                   //Do nothing
                } else {
                    if (dec_pcm_data->data_ch == 6 || dec_pcm_data->data_ch == 8) {
                        //the output_format follow dts decoder output format
                        ret = audio_VX_post_process(VX_postprocess, (int16_t *)dec_data, pcm_len, output_format);
                        if (ret > 0) {
                            pcm_len = ret; /* VX will downmix 6ch/8ch to 2ch, pcm size will be changed */
                            dec_pcm_data->data_ch = 2;
                            pcmDataFormat.channelCount = 2;
                            pcmDataFormat.channelMask = audio_channel_out_mask_from_count(pcmDataFormat.channelCount);
                        } else {
                            if (is_TV(adev)) {
                                AM_LOGW("DTS setting and VX setting may mismatch. ret:%d ch:%d len:%d, force reset to 2ch",
                                    ret, dec_pcm_data->data_ch, dec_pcm_data->data_len);
                                pcm_len = pcm_len / dec_pcm_data->data_ch * 2;
                                dec_pcm_data->data_ch = 2;
                                pcmDataFormat.channelCount = 2;
                                pcmDataFormat.channelMask = audio_channel_out_mask_from_count(pcmDataFormat.channelCount);
                            }
                        }
                    }
                }
#ifdef ENABLE_DVB_PATCH
                if (do_sync_flag) {
                    if (dec_pcm_data->data_ch != 0)
                        duration =  (pcm_len * 1000) / (2 * dec_pcm_data->data_ch * aml_out->config.rate);

                    if (patch->skip_amadec_flag && patch->dtvsync) {
                        alsa_latency = 90 *(out_get_alsa_latency_frames(stream)  * 1000) / aml_out->config.rate;
                        /* in aml_audio_dtv_get_nonms12_latency, it use 50(supposed tuning 50 ms)*48Khz as default, will return 50*48 */
                        int ddp_tuning_latency = 90 * aml_audio_dtv_get_nonms12_latency(stream) / 48;
                        int force_setting_delay = 0;
                        if (is_arc_connected(adev)) {
                            force_setting_delay = 90 * aml_getprop_int(PROPERTY_LOCAL_PASSTHROUGH_LATENCY);
                        }

                        patch->dtvsync->cur_outapts = aml_dec->out_frame_pts - decoder_latency - alsa_latency + ddp_tuning_latency + force_setting_delay;
                        if (get_debug_value(AML_DEBUG_AUDIOHAL_AUT)) {
                            ALOGI("frame_pts:%" PRIx64 ", output_pts:%" PRIx64 ", latency:%" PRId64 " ms ",\
                                aml_dec->out_frame_pts, patch->dtvsync->cur_outapts,
                                (aml_dec->out_frame_pts - patch->dtvsync->cur_outapts) / 90);
                            ALOGI("alsa_latency %d ms decoder_latency %d ms ddp_tuning_latency %d ms force_setting_delay %d ms ",
                                alsa_latency / 90,decoder_latency /90, ddp_tuning_latency /90,  force_setting_delay/90);
                        }
                    }
                    //sync process here
                    if (aml_out->dtvsync_enable && patch->dtvsync) {
                        if (patch->output_thread_exit) {
                            break;
                        }

                        if (aml_out->alsa_status_changed) {
                            ALOGI("aml_out->alsa_running_status %d", aml_out->alsa_running_status);
                            aml_dtvsync_setParameter(patch->dtvsync, MEDIASYNC_KEY_ALSAREADY, &aml_out->alsa_running_status);
                            aml_out->alsa_status_changed = false;
                        }
                        update_dtv_audio_patch_format_info(aml_out);
                        process_result = aml_dtvsync_nonms12_process(stream, duration, &speed_enabled);
                        if (process_result == DTVSYNC_AUDIO_DROP)
                            continue;
                    }
                    if (fabs(aml_out->output_speed - 1.0f) > 1e-6) {
                        ret = aml_audio_speed_process_wrapper(&aml_out->speed_handle, dec_data,
                                                pcm_len, aml_out->output_speed,
                                                OUTPUT_ALSA_SAMPLERATE, dec_pcm_data->data_ch);
                        if (ret != 0) {
                            ALOGE("aml_audio_speed_process_wrapper failed");
                        } else {

                            ALOGV("data_len=%d, speed_size=%zu\n", pcm_len, aml_out->speed_handle->speed_size);
                            dec_data = aml_out->speed_handle->speed_buffer;
                            pcm_len = aml_out->speed_handle->speed_size;
                        }
                    }
                }
#endif
                if (get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT)) {
                    check_audio_level("render pcm", dec_data, pcm_len);
                }

                if (is_same_patch_src(adev, SRC_HDMIIN)  ||
                    is_same_patch_src(adev, SRC_SPDIFIN) ||
                    is_same_patch_src(adev, SRC_LINEIN)  ||
                    is_same_patch_src(adev, SRC_ATV)     ||
                    is_same_patch_src(adev, SRC_DTV)     ||
                    is_same_patch_src(adev, SRC_ARCIN)) {

                    if (patch && patch->need_do_avsync) {
                         memset(dec_data, 0, pcm_len);
                    } else {
                        tv_do_ease_in(stream, dec_data, pcm_len);
                    }

                    /* if audio channel status changes to "NONAUDIO", software parser doesn't detect audio format change, mute audio */
                    if (is_same_patch_src(adev, SRC_HDMIIN) && audio_type_status != NULL &&
                            audio_type_status->soft_parser && patch && patch->IEC61937_format == false &&
                            aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_HDMIIN_NONAUDIO) == 1) {
                        memset(dec_data, 0, pcm_len);
                    }

                    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                        aml_dump_audio_bitstreams("/data/vendor/audiohal/tv_non12_before_mixer.raw",
                            dec_data, pcm_len);
                    }
                }

                if (adev->effect_ctrl.effect_mode == EFFECT_MODE_OFF) {
                    if (is_TV(adev) && dec_pcm_data->data_ch > 2) {
                        AM_LOGW("DTS/Dolby PCM output setting may not correct. ret:%d ch:%d len:%d, force reset to 2ch",
                                ret, dec_pcm_data->data_ch, dec_pcm_data->data_len);
                        pcm_len = pcm_len / dec_pcm_data->data_ch * 2;
                        dec_pcm_data->data_ch = 2;
                        pcmDataFormat.channelCount = 2;
                        pcmDataFormat.channelMask = audio_channel_out_mask_from_count(pcmDataFormat.channelCount);
                    }
                }  else if (adev->effect_ctrl.effect_mode == EFFECT_MODE_DAP && eDolbyMS12Lib == adev->dolby_lib_type_last) {
                    if (dec_pcm_data->data_ch == 2) {
                        /* amlogic simple dap(stereo pcm input) init and process */
                        int pp_ret = 0;
                        if (!adev->ms12.dap_only_enable) {
                            pp_ret = aml_dap_open(aml_out, AUDIO_FORMAT_PCM_16_BIT, AUDIO_CHANNEL_OUT_STEREO, OUTPUT_ALSA_SAMPLERATE);
                            if (pp_ret) {
                                ALOGE("%s line %d pp_ret error %d lxs debug!\n", __func__, __LINE__, pp_ret);
                            }
                        }
                        else {
                            size_t n_dap_used_bytes = 0;
                            pp_ret = aml_dap_process(stream, (char*)dec_data, pcm_len, &n_dap_used_bytes);
                            if (pp_ret) {
                                ALOGI("%s line %d pp_ret %d lxs debug!\n", __func__, __LINE__, pp_ret);
                            }
                        }
                    } else {
                        if (is_TV(adev)) {
                            AM_LOGW("DTS pcm output setting through DAP may mismatch. ret:%d ch:%d len:%d, force reset to 2ch for TV",
                                    ret, dec_pcm_data->data_ch, dec_pcm_data->data_len);
                            pcm_len = pcm_len / dec_pcm_data->data_ch * 2;
                            dec_pcm_data->data_ch = 2;
                            pcmDataFormat.channelCount = 2;
                            pcmDataFormat.channelMask = audio_channel_out_mask_from_count(pcmDataFormat.channelCount);
                        }
                    }
                } else {
                    if (adev->ms12.dap_only_enable)
                        aml_dap_close(&(adev->ms12));
                }

                //wrap this out pcm Buffer
                {
                    outPcmBuffer->pData = dec_data;
                    outPcmBuffer->size = pcm_len;
                    outPcmBuffer->apts = inBuffer->apts;
                    outPcmBuffer->isAptsValid = inBuffer->isAptsValid;
                    outPcmBuffer->bufFormat.channelCount = pcmDataFormat.channelCount;
                    outPcmBuffer->bufFormat.channelMask = pcmDataFormat.channelMask;
                    outPcmBuffer->bufFormat.format = pcmDataFormat.format;
                    outPcmBuffer->bufFormat.sampleRate = pcmDataFormat.sampleRate;
                    //AM_LOGI("aml_out:%p aml_out->inputPortID:%d channelCount:%d format:0x%x sampleRate:%d",
                    //    aml_out, aml_out->inputPortID, outPcmBuffer->bufFormat.channelCount, outPcmBuffer->bufFormat.format, outPcmBuffer->bufFormat.sampleRate);
                }
                if (aml_out->inputPortID == -1) {//need to init input port when stream first run here.
                    aml_out->audioCfg.channel_mask = outPcmBuffer->bufFormat.channelMask;//aml_out->hal_channel_mask;
                    aml_out->audioCfg.sample_rate = outPcmBuffer->bufFormat.sampleRate;
                    aml_out->audioCfg.format = outPcmBuffer->bufFormat.format;
                    //init input port
                    if (adev->useAudioMixer) {
                        init_mixer_input_port(adev->mixerData, &aml_out->audioCfg, aml_out->flags,
                            on_notify_cbk, aml_out, on_input_avail_cbk, aml_out, NULL, NULL, 1.0);
#ifdef ENABLE_DVB_PATCH
                        if (do_sync_flag) {
                            int start_threshold = 3 * MIXER_FRAME_COUNT * audio_bytes_per_sample(output_format) * pcmDataFormat.channelCount;//24ms
                            mixer_set_inport_start_threshold(adev->mixerData, aml_out->inputPortID, start_threshold );
                        }
#endif
                        AM_LOGI("direct port:%s", mixerInputType2Str(get_input_port_type(&aml_out->audioCfg, aml_out->flags)));
                    }
                    if (!adev->useAudioMixer && is_dts_format(aml_out->hal_internal_format) && eDolbyMS12Lib != adev->dolby_lib_type_last) {
                        adev->useAudioMixer = true;
                        ret = initHalSubMixing(MIXER_LPCM, adev, is_TV(adev));
                        adev->raw_to_pcm_flag = false;
                        init_mixer_input_port(adev->mixerData, &aml_out->audioCfg, aml_out->flags,
                            on_notify_cbk, aml_out, on_input_avail_cbk, aml_out, NULL, NULL, 1.0);
                        AM_LOGI("direct port:%s", mixerInputType2Str(get_input_port_type(&aml_out->audioCfg, aml_out->flags)));
                    }
                }

                if (adev->ms12.dap_only_enable) {
                    ;//do nothing here.
                }
                else {
                    /* For MS12 lib with DTS output, no submixer exists */
                    if (eDolbyMS12Lib == adev->dolby_lib_type_last) {
                        if (outPcmBuffer) {
                            //AM_LOGI("pData:%p size:%zu apts:%"PRIu64" ms", buffer, bytes, apts/90);
                            if (aml_out->hw_sync_mode && aml_out->hwsync && aml_out->hwsync->mediasync)
                                aml_do_hwsync_action(stream, (void *)outPcmBuffer);
                        }
                        struct aml_hw_mixer_buffer in_buf;
                        in_buf.data = dec_data;
                        in_buf.bytes = pcm_len;
                        in_buf.format = output_format;
                        struct aml_hw_mixer_buffer out_buf;
                        out_buf.data = NULL;
                        out_buf.bytes = 0;
                        //using primary output format as hw mixer output format
                        out_buf.format = get_primary_out_format(adev);
                        aml_hw_mixer_mixing_by_format(&adev->hw_mixer, &in_buf, &out_buf);
                        if (out_buf.bytes > 0) {
                            data_info.audio_format = out_buf.format;
                            data_info.channel_mask = audio_channel_out_mask_from_count(dec_pcm_data->data_ch);
                            ret = aml_audio_pcm_output((struct audio_stream_out *)aml_out, out_buf.data, out_buf.bytes, &data_info);
                        }
                    } else if (adev->useAudioMixer) {
                        if (get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT)) {
                            check_audio_level("after process", dec_data, pcm_len);
                        }
                        aml_out->hwsync_header_stripped = true;
                        useAudioMixer = true;
                        if (adev->dev2mix_patch) {
                            if (patch && (patch->need_do_avsync == true) && (patch->input_signal_stable == false) &&
                                ((adev->out_device & AUDIO_DEVICE_OUT_ALL_A2DP) || (adev->out_device & AUDIO_DEVICE_OUT_ALL_USB)) &&
                                ((adev->in_device & AUDIO_DEVICE_IN_HDMI) || (adev->in_device & AUDIO_DEVICE_IN_LINE))){
                            } else {
                                tv_in_write(stream, dec_data, pcm_len);
                                memset((char *)dec_data, 0, pcm_len);
                            }
                        }
#ifdef ENABLE_DVB_PATCH
                        if (is_same_patch_src(adev, SRC_DTV)) {
                            if (patch && !get_dev_patch(adev)->skip_amadec_flag) {
                                call_dtv_avsync_callback(stream,pcm_len);
                                if (get_dev_patch(adev)->need_drop_size > 0) {
                                    ret_size = drop_dtv_pcm(stream, dec_data, pcm_len);
                                    if (ret_size >= pcm_len)
                                        return pcm_len;
                                    else
                                        ret = out_write_pcm_to_AudioMixer(stream, (unsigned char*)dec_data + ret_size, pcm_len - ret_size, NULL);
                                } else
                                    ret = out_write_pcm_to_AudioMixer(stream, dec_data, pcm_len, NULL);
                            } else
                                ret = out_write_pcm_to_AudioMixer(stream, dec_data, pcm_len, NULL);

                            if (ret < 0) {
                                AM_LOGI(" written to audioMxier error:%d", ret);
                                break;
                            }
                        } else
#endif
                       {

                            //config audioCfg with decoder output format of AudioBuffer
                            aml_out->audioCfg.format = outPcmBuffer->bufFormat.format;
                            aml_out->audioCfg.channel_mask = outPcmBuffer->bufFormat.channelMask;
                            aml_out->audioCfg.sample_rate = outPcmBuffer->bufFormat.sampleRate;
                            ret = out_write_pcm_to_AudioMixer(stream, dec_data, pcm_len, outPcmBuffer);
                            if (ret < 0) {//-22 is INVALID
                                AM_LOGI(" written to audioMxier error:%d", ret);
                                break;
                            }
                        }
                    } else { /*no submix */
                        //AM_LOGI("aml_hw_mixer -> hw_mix -> audio_output");
                        struct aml_hw_mixer_buffer in_buf;
                        in_buf.data = dec_data;
                        in_buf.bytes = pcm_len;
                        in_buf.format = output_format;
                        struct aml_hw_mixer_buffer out_buf;
                        out_buf.format = get_primary_out_format(adev);
                        aml_hw_mixer_mixing_by_format(&adev->hw_mixer, &in_buf, &out_buf);
                        if (out_buf.bytes > 0) {
                            data_info.audio_format = out_buf.format;
                            data_info.channel_mask = audio_channel_out_mask_from_count(dec_pcm_data->data_ch);
                            ret = aml_audio_pcm_output((struct audio_stream_out *)aml_out, out_buf.data, out_buf.bytes, &data_info);
                        }
                    }
                }
            }

            // write raw data
            /*for pcm case, we check whether it has multi channel pcm or 96k/88.2k pcm
            **multi channel pcm, no go through here, as multi ch pcm send to audioMixer with out_write_pcm_to_AudioMixer.
            **And AudioMixer has mc output/spdifout to handle this case.
            */
            /*if (!dts_pcm_direct_output && !speed_enabled && audio_is_linear_pcm(aml_dec->format) && raw_in_data->data_ch > 2) {
                aml_audio_stream_volume_process(stream, raw_in_data->buf, sizeof(int16_t), raw_in_data->data_ch, raw_in_data->data_len);
                aml_audio_spdif_output(stream, &aml_out->spdifout_handle, raw_in_data);
            } else */if (dts_pcm_direct_output && !speed_enabled) {
                aml_audio_stream_volume_process(stream, dec_pcm_data->buf, sizeof(int16_t), dec_pcm_data->data_ch, dec_pcm_data->data_len);
                aml_audio_spdif_output(stream, &aml_out->spdifout_handle, dec_pcm_data);
            }

            //wrap this out Raw Buffer
            {
                outRawBuffer->pData = raw_in_data->buf;
                outRawBuffer->size = raw_in_data->data_len;
                outRawBuffer->apts = inBuffer->apts;
                outRawBuffer->isAptsValid = inBuffer->isAptsValid;
                outRawBuffer->bufFormat.channelCount = raw_in_data->data_ch;
                outRawBuffer->bufFormat.channelMask = audio_channel_out_mask_from_count(raw_in_data->data_ch);
                outRawBuffer->bufFormat.format = raw_in_data->data_format;
                outRawBuffer->bufFormat.sampleRate = raw_in_data->data_sr;
            }
            if (!dts_pcm_direct_output && !speed_enabled && aml_out->optical_format != AUDIO_FORMAT_PCM_16_BIT) {
                if (aml_dec->format == AUDIO_FORMAT_E_AC3 || aml_dec->format == AUDIO_FORMAT_AC3) {
                    if (adev->dual_spdif_support) {
                        /*output raw ddp to hdmi*/
                        if (aml_dec->format == AUDIO_FORMAT_E_AC3 && aml_out->optical_format == AUDIO_FORMAT_E_AC3) {
                            if (raw_in_data->data_len)
                                aml_audio_spdif_output(stream, &aml_out->spdifout_handle, raw_in_data);
                        }

                        /*output dd data to spdif*/
                        if (dec_raw_data->data_len > 0)
                            aml_audio_spdif_output(stream, &aml_out->spdifout2_handle, dec_raw_data);
                    } else {
                        if (aml_dec->format == AUDIO_FORMAT_E_AC3 && aml_out->optical_format == AUDIO_FORMAT_AC3) {
                            /* DDP transcode to DD data for spdif or DD support only output */
                            if (dec_raw_data->data_len)
                                aml_audio_spdif_output(stream, &aml_out->spdifout_handle, dec_raw_data);
                        } else {
                            if (raw_in_data->data_len)
                                aml_audio_spdif_output(stream, &aml_out->spdifout_handle, raw_in_data);
                        }
                    }
                } else if (dec_raw_data->data_format == AUDIO_FORMAT_IEC61937 &&
                    (dec_raw_data->sub_format == AUDIO_FORMAT_MAT || dec_raw_data->sub_format == AUDIO_FORMAT_DOLBY_TRUEHD)) {
                    bool support_mat = adev->sink_format == AUDIO_FORMAT_MAT;
                    bool support_truehd = (adev->sink_format == AUDIO_FORMAT_MAT) || (adev->sink_format == AUDIO_FORMAT_DOLBY_TRUEHD);
                    /*only output mat/truehd when sink device supporting*/
                    if (dec_raw_data->sub_format == AUDIO_FORMAT_MAT && support_mat) {
                        aml_audio_spdif_output(stream, &aml_out->spdifout_handle, dec_raw_data);
                    } else if ((dec_raw_data->sub_format == AUDIO_FORMAT_DOLBY_TRUEHD) && support_truehd) {
                        aml_audio_spdif_output(stream, &aml_out->spdifout_handle, dec_raw_data);
                    }
                } else {
                    aml_audio_spdif_output(stream, &aml_out->spdifout_handle, dec_raw_data);
                }
            } else if (is_dts_format(aml_out->hal_internal_format) && (dec_raw_data->data_format == AUDIO_FORMAT_PCM_16_BIT ||
                        dec_raw_data->data_format ==AUDIO_FORMAT_PCM_32_BIT)) {
                aml_audio_stream_volume_process(stream, dec_raw_data->buf, audio_bytes_per_sample(dec_raw_data->data_format), dec_raw_data->data_ch, dec_raw_data->data_len);
                aml_audio_spdif_output(stream, &aml_out->spdifout_handle, dec_raw_data);
            } else if (aml_out->hal_format == AUDIO_FORMAT_IEC61937 && !aml_out->is_tv_src_stream) {
                aml_audio_spdif_output(stream, &aml_out->spdifout_handle, dec_raw_data);
            }
            if (useAudioMixer) {
                audio_mixer_post_sleep(aml_out);

            }

            /*special case  for dts , dts decoder need to follow aml_dec_api.h */
            if (is_dts_format(aml_out->hal_internal_format) && decoder_ret == AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN ) {
                try_again = true;
            }

            /* DTS update audio format to display audio info banner.*/
            if (is_dts_format(aml_out->hal_internal_format))
                update_audio_format(adev, aml_out->hal_internal_format);

        } while ((left_bytes > 0) || aml_dec->fragment_left_size || try_again);
    }

#ifdef ENABLE_DVB_PATCH
    if (dtv_stream_flag) {
         aml_demux_audiopara_t *demux_info = (aml_demux_audiopara_t *)patch->demux_info;
         if (!demux_info->dual_decoder_support) {
             /*we have separated the input data, then we need use input size to calculate pts*/
             if (is_aac_format(patch->aformat)) {
                patch->decoder_offset += bytes;
             } else {
                patch->decoder_offset += patch->cur_package->size;
             }
         } else {
             if (patch->aformat == AUDIO_FORMAT_HE_AAC_V1 ||
                 patch->aformat == AUDIO_FORMAT_AAC_LATM ||
                 patch->aformat == AUDIO_FORMAT_AAC ||
                 patch->aformat == AUDIO_FORMAT_MP3 ||
                 patch->aformat == AUDIO_FORMAT_MP2) {
                 patch->decoder_offset += patch->cur_package->size;
             } else {
                 patch->decoder_offset += patch->cur_package->split_frame_size;
             }
        }
     }
#endif
    return return_bytes;
}

bool aml_decoder_output_compatible(struct audio_stream_out *stream, audio_format_t sink_format __unused, audio_format_t optical_format) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    bool is_compatible = true;

    if (aml_out->hal_internal_format != aml_out->aml_dec->format) {
        ALOGI("[%s:%d] not compatible. dec format:%#x -> cur format:%#x", __func__, __LINE__,
            aml_out->aml_dec->format, aml_out->hal_internal_format);
        return false;
    }

    if ((aml_out->aml_dec->format == AUDIO_FORMAT_AC3)
        || (aml_out->aml_dec->format == AUDIO_FORMAT_E_AC3)) {
        aml_dcv_config_t* dcv_config = &aml_out->dec_config.dcv_config;
        if (((optical_format == AUDIO_FORMAT_PCM_16_BIT) && (dcv_config->digital_raw > AML_DEC_CONTROL_DECODING))
            || ((optical_format == AUDIO_FORMAT_E_AC3) && (dcv_config->digital_raw != AML_DEC_CONTROL_RAW))
            || (optical_format == AUDIO_FORMAT_AC3 && dcv_config->decoding_mode != DDP_DECODE_MODE_SINGLE)) {
                is_compatible = false;
        }
    } else if (is_dts_format(aml_out->aml_dec->format)) {
        if (adev->dts_lib_type == eDTSXLib) {
            /* DTSX currently only supports one IEC61937 raw outputs.
             * According to the edid, @audio_format_t in Android audio only defines the difference between AUDIO_FORMAT_DTS
             * and AUDIO_FORMAT_DTS_HD, while DTS-HD EDID vsdb has four situations(0x0/0x1/0x3/0x7 see input\include\hdmirx_utils.h).
             * To simplify the process, the decoder is reinitialized every time.
             * */
            return false;
        } else {
            aml_dca_config_t* dca_config = &aml_out->dec_config.dca_config;
            if ((optical_format == AUDIO_FORMAT_PCM_16_BIT) && (dca_config->digital_raw > AML_DEC_CONTROL_DECODING)) {
                is_compatible = false;
            }
        }
    }

    return is_compatible;
}

int dca_get_out_ch_internal(void)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)aml_adev_get_handle();

    if (!adev)
        return -1;

    if (adev->dts_lib_type == eDTSXLib) {
        return dtsx_get_out_ch_internal(&adev->dts_x);
    } else {
        return dtshd_get_out_ch_internal();
    }
}

uint32_t dca_get_out_chmask_internal(void)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)aml_adev_get_handle();

    if (!adev)
        return -1;

    if (adev->dts_lib_type == eDTSXLib) {
        return dtsx_get_out_chmask_internal(&adev->dts_x);
    } else {
        return dtshd_get_out_chmask_internal();
    }
}

int dca_set_out_ch_internal(int ch_num)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)aml_adev_get_handle();

    if (!adev)
        return -1;

    if (adev->dts_lib_type == eDTSXLib) {
        return dtsx_set_out_ch_internal(&adev->dts_x, ch_num);
    } else {
        return dtshd_set_out_ch_internal(ch_num);
    }
}

static void ddp_decoder_config_prepare(struct audio_stream_out *stream, aml_dcv_config_t * ddp_config)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_arc_hdmi_desc *p_hdmi_descs = get_arc_hdmi_cap(adev);
    struct aml_audio_patch *patch = get_dev_patch(adev);

    adev->dcvlib_bypass_enable = 0;
    ddp_config->digital_raw = AML_DEC_CONTROL_CONVERT;
    ddp_config->decoding_mode = DDP_DECODE_MODE_SINGLE;

#ifdef ENABLE_DVB_PATCH
    aml_demux_audiopara_t *demux_info = NULL;
    if (patch ) {
        demux_info = (aml_demux_audiopara_t *)patch->demux_info;
    }

    if (demux_info && demux_info->dual_decoder_support) {
        ddp_config->decoding_mode = DDP_DECODE_MODE_AD_DUAL;
    } else if (aml_out->ad_substream_supported) {
        ddp_config->decoding_mode = DDP_DECODE_MODE_AD_SUBSTREAM;
    } else {
        ddp_config->decoding_mode = DDP_DECODE_MODE_SINGLE;
    }
#endif
    /*passthrough  raw output  priority level higher than ad output*/
    if (adev->sink_format != AUDIO_FORMAT_PCM_16_BIT &&  adev->sink_format != AUDIO_FORMAT_PCM_32_BIT) {
        ddp_config->decoding_mode = DDP_DECODE_MODE_SINGLE;
    }

    if (aml_out->hal_internal_format == AUDIO_FORMAT_E_AC3) {
        ddp_config->nIsEc3 = 1;
    } else if (aml_out->hal_internal_format == AUDIO_FORMAT_AC3) {
        ddp_config->nIsEc3 = 0;
    }
    /*check if the input format is contained with 61937 format*/
    if (aml_out->hal_format == AUDIO_FORMAT_IEC61937
        || (aml_out->is_tv_src_stream && !is_same_patch_src(adev, SRC_DTV))) {
        ddp_config->is_iec61937 = true;
    } else {
        ddp_config->is_iec61937 = false;
    }
    //aml parser use the individual iec/spdif parser,
    //so ddp decoder can't setup this flag.
    if (aml_out->aml_parser) {
        ddp_config->is_iec61937 = false;
    }

    ddp_config->is_pcmout_32bits = ((get_primary_out_format(adev) == AUDIO_FORMAT_PCM_32_BIT) && adev->dolby_decode_enable);

    ALOGI("%s digital_raw:%d, dual_output_flag:%d, is_61937:%d, IsEc3:%d decoding_mode %d is_pcmout_32bits %d"
        , __func__, ddp_config->digital_raw, aml_out->dual_output_flag, ddp_config->is_iec61937
        , ddp_config->nIsEc3, ddp_config->decoding_mode, ddp_config->is_pcmout_32bits);
    return;
}

static void dts_decoder_config_prepare(struct audio_stream_out *stream, aml_dec_config_t *dec_config)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_arc_hdmi_desc *p_hdmi_descs = get_arc_hdmi_cap(adev);
    int output_bitwidth = 16;

    adev->dtslib_bypass_enable = 0;

    if ( (adev->cur_out_devices == OUTPORT_HEADPHONE) || (adev->cur_out_devices == OUTPORT_A2DP) ||
         (adev->cur_out_devices == OUTPORT_HDMI_ARC) || (adev->effect_ctrl.effect_mode == EFFECT_MODE_DAP) ||
         (adev->effect_ctrl.effect_mode == EFFECT_MODE_OFF) || (adev->native_postprocess.vx_force_stereo == 1)) {
        dca_set_out_ch_internal(2);
        ALOGD("%s(): set 2 ch because of effect_mode", __func__);
    } else {
        if (adev->native_postprocess.libvx_running) {
            dca_set_out_ch_internal(0);
            ALOGD("%s(): set auto ch", __func__);
        } else {
            dca_set_out_ch_internal(2);
            ALOGD("%s(): set 2 ch because of virtualx not running", __func__);
        }
    }

    if (get_primary_out_format(adev) == AUDIO_FORMAT_PCM_32_BIT && adev->dts_decode_enable) {
        output_bitwidth = 24;   // DTS-HD M6 and DTS:X just support 16/24 bit pcm output.
    } else {
        output_bitwidth = 16;
    }

    if (adev->dts_lib_type == eDTSXLib) {
        aml_dtsx_config_t *dtsx_config = &dec_config->dtsx_config;
        dtsx_config->digital_raw = AML_DEC_CONTROL_CONVERT;
        dtsx_config->is_dtscd = aml_out->is_dtscd;
        if ((aml_out->hal_format == AUDIO_FORMAT_IEC61937 || aml_out->is_tv_src_stream) && !dtsx_config->is_dtscd) {
            dtsx_config->is_iec61937 = true;
        } else {
            dtsx_config->is_iec61937 = false;
        }
        //aml parser use the individual iec/spdif parser,
        //so dts decoder can't setup this flag.
        if (aml_out->aml_parser) {
            dtsx_config->is_iec61937 = false;
        }
        dtsx_config->dev = (void *)adev;

        if (adev->digital_audio_mode == AML_DIGITAL_AUDIO_MODE_BYPASS) {
            dtsx_config->passthroug_enable = 1;
        } else {
            dtsx_config->passthroug_enable = 0;
        }

        if ((adev->cur_out_devices & AUDIO_DEVICE_OUT_HDMI_ARC) != 0 || (adev->cur_out_devices & AUDIO_DEVICE_OUT_HDMI) != 0) {
            dtsx_config->is_hdmi_output = 1;
        } else {
            dtsx_config->is_hdmi_output = 0;
        }

        if (p_hdmi_descs->dtshd_fmt.is_support) {
            dtsx_config->sink_dev_type = p_hdmi_descs->dtshd_fmt.dts_vsdb_byte3;
        } else {
            dtsx_config->sink_dev_type = 0; //CA(0),MA(1),P1(2),P2(4)
        }

        dtsx_config->output_bw = output_bitwidth;

        if (is_STB(adev)) {
            dtsx_config->device_type = STB;
            if (p_hdmi_descs->pcm_fmt.max_channels == 8 && adev->digital_audio_mode == AML_DIGITAL_AUDIO_MODE_PCM) {
                ALOGI("%s sink support multi-ch pcm, and dtsx decoder bus0 output multi-ch pcm when stream channel != 2", __func__);
                dtsx_config->sink_support_multich_pcm = true;
            }
        }
        else
            dtsx_config->device_type = TV;

        ALOGI("[%s:%d] digital_raw:%d, dual_output_flag:%d, is_iec61937:%d, is_dtscd:%d, passthroug:%d, is_hdmi_output:%d, sink_dev_type:%d output_bw:%d sink_support_multich_pcm %d",
            __func__, __LINE__,
            dtsx_config->digital_raw, aml_out->dual_output_flag, dtsx_config->is_iec61937,
            dtsx_config->is_dtscd, dtsx_config->passthroug_enable, dtsx_config->is_hdmi_output,
            dtsx_config->sink_dev_type, dtsx_config->output_bw, dtsx_config->sink_support_multich_pcm);
    } else if (adev->dts_lib_type == eDTSHDLib) {
        aml_dca_config_t * dts_config = &dec_config->dca_config;
        dts_config->digital_raw = AML_DEC_CONTROL_CONVERT;
        dts_config->is_dtscd = aml_out->is_dtscd;
        if ((aml_out->hal_format == AUDIO_FORMAT_IEC61937 || aml_out->is_tv_src_stream) && !dts_config->is_dtscd) {
            dts_config->is_iec61937 = true;
        } else {
            dts_config->is_iec61937 = false;
        }
        //aml parser use the individual iec/spdif parser,
        //so dts decoder can't setup this flag.
        if (aml_out->aml_parser) {
            dts_config->is_iec61937 = false;
        }

        dts_config->output_bw = output_bitwidth;

        dts_config->dev = (void *)adev;
        ALOGI("%s digital_raw:%d, dual_output_flag:%d, is_iec61937:%d, is_dtscd:%d output_bw:%d"
            , __func__, dts_config->digital_raw, aml_out->dual_output_flag, dts_config->is_iec61937, dts_config->is_dtscd, dts_config->output_bw);
    } else {
        ALOGE("[%s:%d] Without any dts library", __func__, __LINE__);
    }

    return;
}

static void mad_decoder_config_prepare(struct audio_stream_out *stream, aml_mad_config_t * mad_config){
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    mad_config->channel    = aml_out->hal_ch;
    mad_config->samplerate = aml_out->hal_rate;
    mad_config->mpeg_format = aml_out->hal_format;
    return;
}

static void faad_decoder_config_prepare(struct audio_stream_out *stream, aml_faad_config_t * faad_config){
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;

    faad_config->channel    = aml_out->hal_ch;
    faad_config->samplerate = aml_out->hal_rate;
    faad_config->aac_format = aml_out->hal_format;

    return;
}

static void iec_decoder_config_prepare(struct audio_stream_out *stream, aml_iec_config_t * iec_config){
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;

    if (aml_out->hal_format == AUDIO_FORMAT_IEC61937) {
        iec_config->is_iec61937 = true;
    } else {
        iec_config->is_iec61937 = false;
    }
    if (aml_out->hal_internal_format == AUDIO_FORMAT_DTS_HD) {
        iec_config->is_dtshd = true;
    }
    iec_config->channel = aml_out->hal_ch;
    iec_config->samplerate = aml_out->hal_rate;
    iec_config->format = aml_out->hal_internal_format;

    return;
}

static void mpegh_decoder_config_prepare(struct audio_stream_out *stream, aml_mpegh_config_t * mpegh_config){
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;

    if (aml_out->hal_format == AUDIO_FORMAT_IEC61937) {
        mpegh_config->is_iec61937 = true;
    } else {
        mpegh_config->is_iec61937 = false;
    }
    mpegh_config->channel = aml_out->hal_ch;
    mpegh_config->samplerate = aml_out->hal_rate;
    mpegh_config->format = aml_out->hal_internal_format;

    return;
}

static void pcm_decoder_config_prepare(struct audio_stream_out *stream, aml_pcm_config_t * pcm_config)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_arc_hdmi_desc * hdmi_descs = get_arc_hdmi_cap(adev);

    pcm_config->input_channel = aml_out->hal_ch;
    pcm_config->samplerate = aml_out->hal_rate;
    pcm_config->pcm_format = aml_out->hal_format;
    pcm_config->max_out_channels = hdmi_descs->pcm_fmt.max_channels;
    if (ATTEND_TYPE_EARC  == aml_audio_earctx_get_type(adev)) {
        pcm_config->max_out_channels = 8;
    }
    ALOGV("%s  max_out_channels:%d,  hdmi_descs max_channels:%d",
        __func__, pcm_config->max_out_channels, hdmi_descs->pcm_fmt.max_channels);

    return;
}

int aml_decoder_config_prepare(struct audio_stream_out *stream, audio_format_t format, aml_dec_config_t * dec_config)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_audio_patch *patch = get_dev_patch(adev);
    struct audio_board_config *bd_config = &adev->board_config;

#ifdef ENABLE_DVB_PATCH
    aml_demux_audiopara_t *demux_info = NULL;
    if (patch ) {
        demux_info = (aml_demux_audiopara_t *)patch->demux_info;
    }

    if (demux_info) {
        dec_config->ad_decoder_supported = demux_info->dual_decoder_support;
        dec_config->ad_mixing_enable = demux_info->associate_audio_mixing_enable;
        dec_config->mixer_level = demux_info->mixing_level;
        dec_config->advol_level = demux_info->advol_level;
        ALOGI("mixer_level %d adev->associate_audio_mixing_enable %d demux_info->advol_level %d",
            demux_info->mixing_level, demux_info->associate_audio_mixing_enable, demux_info->advol_level);
    }
#endif

    dec_config->dts_decode_enable = adev->dts_decode_enable;
    dec_config->dts_lib_type = adev->dts_lib_type;

    switch ((uint32_t)format) {
    case AUDIO_FORMAT_AC3:
    case AUDIO_FORMAT_E_AC3: {
        ddp_decoder_config_prepare(stream, &dec_config->dcv_config);
        break;
    }
    /*coverity[unterminated_case]*/
    case AUDIO_FORMAT_DTS: {
        if (bd_config->DTS_output_ch)
            dca_set_out_ch_internal(bd_config->DTS_output_ch);

        dts_decoder_config_prepare(stream, dec_config);
    }
    case AUDIO_FORMAT_DTS_HD:
    case AUDIO_FORMAT_DTS_UHD_P2: {
        if (adev->dts_decode_enable && bd_config->DTS_output_ch)
            dca_set_out_ch_internal(bd_config->DTS_output_ch);

        if (adev->dts_lib_type != eDTSNull) {
            dts_decoder_config_prepare(stream, dec_config);
        } else {
            iec_decoder_config_prepare(stream, &dec_config->iec_config);
        }
        break;
    }
    case AUDIO_FORMAT_PCM_16_BIT:
    case AUDIO_FORMAT_PCM_32_BIT:
    case AUDIO_FORMAT_PCM_8_BIT:
    case AUDIO_FORMAT_PCM_8_24_BIT: {
        pcm_decoder_config_prepare(stream, &dec_config->pcm_config);
        break;
    }
    case AUDIO_FORMAT_MP3:
    case AUDIO_FORMAT_MP2: {
        mad_decoder_config_prepare(stream, &dec_config->mad_config);
        break;
    }
    case AUDIO_FORMAT_AAC:
    case AUDIO_FORMAT_AAC_LATM: {
        faad_decoder_config_prepare(stream, &dec_config->faad_config);
        break;
    }
    case AUDIO_FORMAT_DOLBY_TRUEHD:
    case AUDIO_FORMAT_MAT: {
        iec_decoder_config_prepare(stream, &dec_config->iec_config);
        break;
    }
    case AUDIO_FORMAT_MPEGH:
    case AUDIO_FORMAT_MPEGH_BL_L3:
    case AUDIO_FORMAT_MPEGH_BL_L4:
    case AUDIO_FORMAT_MPEGH_LC_L3:
    case AUDIO_FORMAT_MPEGH_LC_L4: {
        mpegh_decoder_config_prepare(stream, &dec_config->mpegh_config);
        break;
    }
    case AUDIO_FORMAT_IEC61937: {
        iec_decoder_config_prepare(stream, &dec_config->iec_config);
        break;
    }
    default:
        break;

    }

    return 0;
}


