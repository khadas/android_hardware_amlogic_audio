/*
 * Copyright (C) 2021 The Android Open Source Project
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

#define LOG_TAG "audio_hw_hal_spdifout"
//#define LOG_NDEBUG 0

#include <stdlib.h>
#include <cutils/log.h>
#include <system/audio.h>
#include <hardware/audio.h>
#include <tinyalsa/asoundlib.h>
#include <audio_utils/channels.h>

#include "audio_hw.h"
#include "alsa_device_parser.h"
#include "aml_audio_spdifout.h"
#include "spdif_encoder_api.h"
#include "audio_hw_utils.h"
#include "alsa_manager.h"
#include "dolby_lib_api.h"
#include "aml_config_data.h"
#include "audio_hw_resource_mgr.h"
#include "dtv_private_object.h"
#include "aml_audio_device_manager.h"

typedef struct spdifout_handle {
    int device_id; /*used for refer aml_dev->alsa_handle*/
    int spdif_port;
    audio_format_t audio_format;
    bool need_spdif_enc;
    bool spdif_enc_init;
    void *spdif_enc_handle;
    bool b_mute;
    int  out_data_ch;        // it is used for alsa channel
    int  in_data_ch;         //save the input data channel
    audio_channel_mask_t channel_mask;
    bool spdif_mute;
    uint32_t sample_rate;
    bool need_extend_channel;
    size_t buf_size;
    void * temp_buf;
    bool restore_hdmitx_selection;
    uint32_t consumed_sample_num;//sample num
    uint32_t consumed_duration;//ms
} spdifout_handle_t;


static int select_digital_device(struct spdifout_handle *phandle, aml_audio_flag_t output_flag) {
    int device_id = DIGITAL_DEVICE;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    /*
     *  DIGITAL_DEVICE  --> spdif_a(spdif)
     *  DIGITAL_DEVICE2 --> spdif_b,
     *  TV and STB has different hardware config for spdif/spdif_b
     *
     */

    ALOGI("%s  dual_spdif_support:%d  output_flag:%d", __func__, aml_dev->dual_spdif_support, output_flag);
    if (!is_TV(aml_dev)) {
        struct audio_board_config *bd_config = &aml_dev->board_config;
        if (aml_dev->dual_spdif_support) {
            if (phandle->audio_format == AUDIO_FORMAT_AC3 ||
                phandle->audio_format == AUDIO_FORMAT_DTS) {
                /*if it is dd/dts, we use spdif_a, then it can output to spdif/hdmi at the same time*/
                device_id = DIGITAL_DEVICE;
            } else {
                /*for ddp/dts-hd, we need use spdif_b, then select hdmi to spdif_b, then spdif can output dd*/
                device_id = DIGITAL_DEVICE2;
                /* for MAT/dts-hd ma, if json config that mat output by i2s, then we should select tdm */
                if (bd_config->hdmitx_hbr_src >= AML_TDM_A_TO_HDMITX &&
                    (phandle->audio_format == AUDIO_FORMAT_MAT ||
                    (phandle->audio_format == AUDIO_FORMAT_DTS_HD && (phandle->in_data_ch == 8))))
                    device_id = TDM_DEVICE;
            }
        } else {
            device_id = DIGITAL_DEVICE;
            /* for MAT/DTS-HD MA, if json config that mat output by i2s, then we should select tdm */
            if (bd_config->hdmitx_hbr_src >= AML_TDM_A_TO_HDMITX &&
                (phandle->audio_format == AUDIO_FORMAT_MAT ||
                (phandle->audio_format == AUDIO_FORMAT_DTS_HD && (phandle->in_data_ch == 8)))) {
                device_id = TDM_DEVICE;
            }
        }
        if (audio_is_linear_pcm(phandle->audio_format)) {
            if (phandle->channel_mask == AUDIO_CHANNEL_OUT_5POINT1 || phandle->channel_mask == AUDIO_CHANNEL_OUT_7POINT1)
                device_id = TDM_DEVICE; /* TDM_DEVICE <-> i2s to hdmi only support multi-channel */
            else
                device_id = DIGITAL_DEVICE;
        }
    } else {
        if (aml_dev->dual_spdif_support) {
            int device_index = alsa_device_update_pcm_index(PORT_EARC, PLAYBACK);
            ALOGI("%s  device_index:%d, audio_format:0x%x, in_data_ch:%d sink_format:0x%x", __func__, device_index, phandle->audio_format, phandle->in_data_ch, aml_dev->sink_format);
            if (device_index != -1) {
                /*use arc/earc device to transfer multich pcm/dd/dts/ddp/hbr data,
                 *when soc have arc/earc ip and audio driver have arc/earc device.
                 */
                if (phandle->audio_format == AUDIO_FORMAT_E_AC3 ||
                    phandle->audio_format == AUDIO_FORMAT_MAT ||
                    phandle->audio_format == AUDIO_FORMAT_DTS_HD ||
                    ((phandle->audio_format == AUDIO_FORMAT_DTS || phandle->audio_format == AUDIO_FORMAT_AC3) &&
                     (output_flag == AML_AUDIO_FLAG_DIGITAL_RAW_TO_EARC)) ||
                    (audio_is_linear_pcm(phandle->audio_format) &&
                        (phandle->in_data_ch == 8 || phandle->in_data_ch == 6 || phandle->in_data_ch == 2) &&
                        (output_flag == AML_AUDIO_FLAG_PCM_TO_EARC))) {
                    device_id = EARC_DEVICE;
                } else {
                    /*dual output, dd data use spdifa for optical*/
                    device_id = DIGITAL_DEVICE;
                }
            } else {
                /*TV:T5/T5D/T6D(Soc don't have arc ip, and use spdif to connect arc pad.)
                 *spdifa support arc/spdif, spdifb only support optical/spdif
                 *
                 *TV:TXHD2
                 *spdifb connect to arc, spdifa connect optical port.
                 *
                 *TV:others chip(Soc include arc ip)
                 *spdifa connect to optical, arc ip/device connect to arc port.
                 */
                bool is_txhd2 = check_chip_name("txhd2", 5, &aml_dev->alsa_mixer);
                if (phandle->audio_format == AUDIO_FORMAT_E_AC3) {
                    device_id = DIGITAL_DEVICE;
                    if (is_txhd2) {
                        /*txhd2 ddp use spdifb for arc*/
                        device_id = DIGITAL_DEVICE2;
                    }
                } else if (phandle->audio_format == AUDIO_FORMAT_AC3) {
                    if (aml_dev->sink_format == AUDIO_FORMAT_E_AC3) {
                        /*it has dual output, then dd use spdif_b for spdif only*/
                        device_id = DIGITAL_DEVICE2;
                        if (is_txhd2) {
                            /*txhd2 dd use spdifa for optical*/
                            device_id = DIGITAL_DEVICE;
                        }
                    } else {
                        /*it doesn't have dual output, then dd use spdif_a for arc/spdif*/
                        if (output_flag == AML_AUDIO_FLAG_DIGITAL_RAW_TO_SPDIF2) {
                            device_id = DIGITAL_DEVICE2;
                        } else {
                            device_id = DIGITAL_DEVICE;
                        }
                    }
                    AM_LOGI("%s  device_id:%d, device_index:%d", __func__, device_id, device_index);
                } else {
                    if (output_flag == AML_AUDIO_FLAG_PCM_TO_SPDIF2) {
                        device_id = DIGITAL_DEVICE2;
                    } else {
                        if (output_flag == AML_AUDIO_FLAG_DIGITAL_RAW_TO_SPDIF2) {
                            device_id = DIGITAL_DEVICE2;
                        } else {
                            device_id = DIGITAL_DEVICE;
                        }
                    }
                    AM_LOGI("%s  device_id:%d, output_flag:%d", __func__, device_id, output_flag);
                }
            }

        } else {
            device_id = DIGITAL_DEVICE;
            int device_index = alsa_device_update_pcm_index(PORT_EARC, PLAYBACK);
            if (device_index != -1) {
                /* TV which supports earc prefers it as output device */
                if (phandle->audio_format == AUDIO_FORMAT_E_AC3 ||
                    phandle->audio_format == AUDIO_FORMAT_MAT ||
                    (audio_is_linear_pcm(phandle->audio_format) && (phandle->in_data_ch == 8 || phandle->in_data_ch == 6)) ||
                    (phandle->audio_format == AUDIO_FORMAT_DTS_HD && (phandle->in_data_ch == 8))) {
                    device_id = EARC_DEVICE;
                }
            }
            ALOGI("%s  device_id:%d, device_index:%d", __func__, device_id, device_index);
        }
    }
    ALOGI("%s return device_id:%d, audio_format:0x%x\n", __func__, device_id, phandle->audio_format);
    return device_id;
}

static eMixerEARC_Channel_Allocation convert_chmask_to_ca(int channel_mask) {
    eMixerEARC_Channel_Allocation earc_ca = AML_EARC_CHANNEL_REFER_TO_CHANNEL_INDEX;
    switch (channel_mask) {
        case AUDIO_CHANNEL_OUT_MONO: {
            earc_ca = AML_EARC_CHANNEL_FL_FR_FC;
            break;
        }
        case AUDIO_CHANNEL_OUT_STEREO: {
            earc_ca = AML_EARC_CHANNEL_FL_FR;
            break;
        }
        case AUDIO_CHANNEL_OUT_2POINT1: {
            earc_ca = AML_EARC_CHANNEL_FL_FR_LFE1;
            break;
        }
        case AUDIO_CHANNEL_OUT_TRI: {
            earc_ca = AML_EARC_CHANNEL_FL_FR_FC;
            break;
        }
        case AUDIO_CHANNEL_OUT_3POINT1: {
            earc_ca = AML_EARC_CHANNEL_FL_FR_LFE1_FC;
            break;
        }
        case AUDIO_CHANNEL_OUT_5POINT1: {
            earc_ca = AML_EARC_CHANNEL_FL_FR_LFE1_FC_LS_RS;
            break;
        }
        case AUDIO_CHANNEL_OUT_7POINT1: {
            earc_ca = AML_EARC_CHANNEL_FL_FR_LFE1_FC_LS_RS_RLC_RRC;
            break;
        }
        default:
            ALOGE("%s unsupport channel mask = 0x%x", __func__, channel_mask);
            break;
    }
    return earc_ca;
}


int aml_audio_get_spdif_port(eMixerSpdif_Format spdif_format)
{
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int pcm_index = -1;
    int spdif_port = PORT_SPDIF;

    /*
     * there are 3 cases:
       1. Soc doesn't support dual spdif, and its spdif port name is PORT_SPDIF
       2. Soc supports dual spdif, but it doesn't have spdif interface
       3. Soc supports dual spdif, and it has spdif interface
          spdif_a can be connected to spdif & hdmi, its name is PORT_SPDIF
          spdif_b only can be connected to hdmi, its name is PORT_SPDIFB
     */
    if (aml_dev->dual_spdif_support) {
        /*it means we have spdif_a & spdif_b & spdif out interface*/
        if ((spdif_format == AML_DOLBY_DIGITAL) ||
            (spdif_format == AML_DTS)) {
            /*these data can be transfer to spdif*/
            spdif_port = PORT_SPDIF;
        } else {
            spdif_port = PORT_SPDIFB;
        }
    } else {
        /*we try to get the right spdif pcm alsa port*/
        pcm_index = alsa_device_update_pcm_index(PORT_SPDIF, PLAYBACK);
        if (pcm_index != -1) {
            /*we have spdif*/
            spdif_port = PORT_SPDIF;
        } else {
            spdif_port = -1;
        }
    }
    return spdif_port;
}


int aml_audio_get_spdifa_port(void)
{
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int pcm_index = -1;
    int spdif_port = PORT_SPDIF;

    pcm_index = alsa_device_update_pcm_index(PORT_SPDIF, PLAYBACK);
    if (pcm_index != -1) {
        /*we have spdif*/
        spdif_port = PORT_SPDIF;
    } else {
        spdif_port = -1;
    }

    return spdif_port;
}

void aml_audio_set_spdif_format(int spdif_port, eMixerSpdif_Format aml_spdif_format, struct aml_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *aml_dev = aml_out->dev;
    int spdif_format_ctr_id = AML_MIXER_ID_SPDIF_FORMAT;
    int spdif_to_hdmi_select = AML_SPDIF_A_TO_HDMITX;
    if ((spdif_port != PORT_SPDIF) && (spdif_port != PORT_SPDIFB) && spdif_port != PORT_I2S2HDMI) {
        return;
    }

    /* i2s2hdmi multi-ch use spdifa fmt too */
    if (spdif_port == PORT_SPDIF) {
        spdif_format_ctr_id = AML_MIXER_ID_SPDIF_FORMAT;
        if (aml_spdif_format == AML_DOLBY_DIGITAL_PLUS) {
            set_output_device_mute(aml_dev, AUDIO_DEVICE_OUT_SPDIF, true, false/*no fade*/);
        } else {
            if (aml_dev->spdif_enable && (aml_audio_device_contains(aml_dev->cur_out_devices, AUDIO_DEVICE_OUT_SPDIF) ||
                aml_dev->spdif_coexist_other)) {
                set_output_device_mute(aml_dev, AUDIO_DEVICE_OUT_SPDIF, false, false/*no fade*/);
            }
        }
    } else if (spdif_port == PORT_SPDIFB) {
        spdif_format_ctr_id = AML_MIXER_ID_SPDIF_B_FORMAT;
        if (aml_dev->spdif_enable && (aml_audio_device_contains(aml_dev->cur_out_devices, AUDIO_DEVICE_OUT_SPDIF) ||
            aml_dev->spdif_coexist_other)) {
            set_output_device_mute(aml_dev, AUDIO_DEVICE_OUT_SPDIF, false, false/*no fade*/);
        }
    } else if (spdif_port == PORT_I2S2HDMI) {
        spdif_format_ctr_id = AML_MIXER_ID_I2S2HDMI_FORMAT;
    }

    aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, spdif_format_ctr_id, aml_spdif_format);

    /*use same source for normal pcm case*/
    if (aml_spdif_format == AML_STEREO_PCM) {
        //aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_AUDIO_SRC_TO_HDMI,  AML_SPDIF_A_TO_HDMITX);
        aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_SPDIF_FORMAT, aml_spdif_format);
        //aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_SPDIF_B_FORMAT, aml_spdif_format);
    } else if (aml_spdif_format == AML_MULTI_CH_LPCM) {
        aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_I2S2HDMI_FORMAT, aml_spdif_format);
    }
    ALOGI("%s tinymix spdif_port:%d, SPDIF_FORMAT:%d", __func__, spdif_port, aml_spdif_format);
    return;
}

void aml_audio_select_src_to_hdmi(enum AML_SRC_TO_HDMITX src_select)
{
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    if (src_select >= AML_INVALID_TO_HDMITX) {
        ALOGE("%s invalid hdmi src =%d", __func__, src_select);
        return;
    }
    AM_LOGI("src =%d", src_select);
    aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_AUDIO_SRC_TO_HDMI,  src_select);

    return;
}

static int spdifout_support_format(audio_format_t audio_format)
{
    switch (audio_format) {
    case AUDIO_FORMAT_AC3:
    case AUDIO_FORMAT_E_AC3:
    case AUDIO_FORMAT_DTS:
    case AUDIO_FORMAT_DTS_HD:
    case AUDIO_FORMAT_DTS_UHD_P2:
    case AUDIO_FORMAT_MAT:
    case AUDIO_FORMAT_DOLBY_TRUEHD:
    case AUDIO_FORMAT_IEC61937:
    case AUDIO_FORMAT_PCM_16_BIT:
    case AUDIO_FORMAT_PCM_32_BIT:
        return true;
    default:
        return false;
    }
}

int aml_audio_spdifout_open(void **pphandle, spdif_config_t *spdif_config)
{
    int ret = -1;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    void *alsa_handle = NULL;
    struct spdifout_handle *phandle = NULL;
    int device_id = 0;
    int aml_spdif_format = AML_STEREO_PCM;
    audio_format_t audio_format = AUDIO_FORMAT_PCM_16_BIT;
    int aml_arc_format = AML_AUDIO_CODING_TYPE_STEREO_LPCM;
    bool is_hbr_audio = false;
    aml_audio_flag_t output_flag = AML_AUDIO_FLAG_DEFAULT;

    if (spdif_config == NULL) {
        ALOGE("%s spdif_config is NULL", __func__);
        return -1;
    }

    if (!spdifout_support_format(spdif_config->audio_format)) {
        ALOGE("%s format not support =0x%x", __FUNCTION__, spdif_config->audio_format);
        return -1;
    }

    phandle = (struct spdifout_handle *) aml_audio_calloc(1, sizeof(struct spdifout_handle));
    if (phandle == NULL) {
        ALOGE("%s malloc failed\n", __FUNCTION__);
        goto error;
    }

    if (spdif_config->audio_format == AUDIO_FORMAT_IEC61937) {
        phandle->need_spdif_enc = 0;
        audio_format = spdif_config->sub_format;
    } else if (audio_is_linear_pcm(spdif_config->audio_format)) {
        phandle->need_spdif_enc = 0;
        audio_format = spdif_config->audio_format;
    } else {
        phandle->need_spdif_enc = 1;
        audio_format = spdif_config->audio_format;
    }
    phandle->audio_format = audio_format;
    phandle->channel_mask = spdif_config->channel_mask;
    phandle->b_mute = spdif_config->mute;
    phandle->out_data_ch = spdif_config->data_ch;
    phandle->in_data_ch  = spdif_config->data_ch;
    output_flag = spdif_config->output_flag;

    phandle->consumed_sample_num = 0;
    phandle->consumed_duration = 0;

    if (!phandle->spdif_enc_init && phandle->need_spdif_enc) {
        ret = aml_spdif_encoder_open(&phandle->spdif_enc_handle, phandle->audio_format);
        if (ret) {
            ALOGE("%s() aml_spdif_encoder_open failed", __func__);
            goto error;
        }
        phandle->spdif_enc_init = true;
    }

    device_id = select_digital_device(phandle, output_flag);

    // ms12 mc pcm output : out_data is 8ch, while the valid channel mask maybe 5.1ch
    if (audio_is_linear_pcm(spdif_config->audio_format) && (EARC_DEVICE != device_id)) {
        if (audio_channel_count_from_out_mask(phandle->channel_mask) != phandle->out_data_ch) {
            int last_device_id = device_id;
            audio_channel_mask_t out_channel_mask = audio_channel_out_mask_from_count(phandle->out_data_ch);

            AM_LOGI("data_ch %d, change channel_mask 0x%x to 0x%x", phandle->out_data_ch, \
                phandle->channel_mask, out_channel_mask);
            phandle->channel_mask = out_channel_mask;
            spdif_config->channel_mask = out_channel_mask;

            device_id = select_digital_device(phandle, output_flag);
            if (device_id != last_device_id) {
                AM_LOGI("device_id change from %d to %d", last_device_id, device_id);
            }
        }
    }
    alsa_handle = aml_dev->alsa_handle[device_id];

    if (!alsa_handle) {
        struct audio_board_config *bd_config = &aml_dev->board_config;
        aml_stream_config_t stream_config;
        aml_device_config_t device_config;
        memset(&stream_config, 0, sizeof(aml_stream_config_t));
        memset(&device_config, 0, sizeof(aml_device_config_t));

        aml_spdif_format = halformat_convert_to_spdif(audio_format, spdif_config->channel_mask);
        aml_arc_format   = halformat_convert_to_arcformat(audio_format, spdif_config->channel_mask);

        if (aml_spdif_format == AML_TRUE_HD
            || aml_spdif_format == AML_DTS_HD_MA
            || aml_arc_format == AML_AUDIO_CODING_TYPE_MLP
            || aml_arc_format == AML_DTS_HD_MA) {
            is_hbr_audio = true;
        }

        /*config stream info*/
        stream_config.config.channel_mask = spdif_config->channel_mask;
        if (is_hbr_audio && !(bd_config->hdmitx_hbr_src >= AML_TDM_A_TO_HDMITX))
            stream_config.config.channel_mask = AUDIO_CHANNEL_OUT_STEREO;

        /*earc only supports 8 channel multi channel, if the channel is not 2 and 8, we need convert it to 8 channel*/
        if (EARC_DEVICE == device_id) {
            if (spdif_config->data_ch == 2 || spdif_config->data_ch == 8) {
                stream_config.config.channel_mask = audio_channel_out_mask_from_count(spdif_config->data_ch);
            } else if (spdif_config->data_ch > 2 && spdif_config->data_ch < 8) {
                stream_config.config.channel_mask = audio_channel_out_mask_from_count(8);
                phandle->out_data_ch = 8;
                phandle->need_extend_channel = true;
            } else {
                ALOGE("%s EARC not support channel %d", __func__, spdif_config->data_ch);
                goto error;
            }
        }

        stream_config.config.sample_rate  = spdif_config->rate;
        stream_config.config.format       = AUDIO_FORMAT_IEC61937;
        stream_config.config.offload_info.format = audio_format;

        device_config.device_port = alsa_device_get_port_index(device_id);
        device_config.alsa_pcm_index = -1;
        phandle->spdif_port       = device_config.device_port;
        phandle->sample_rate      = spdif_config->rate;
        ALOGI("%s   device_id:%d  device_config.device_port:%d", __func__, device_id, device_config.device_port);

        /*for dts cd , we can't set the format as dts, we should set it as pcm*/
        if (aml_spdif_format == AML_DTS && spdif_config->is_dtscd) {
            aml_spdif_format = AML_STEREO_PCM;
        }
        ALOGI("%s channel =0x%x spdif format =0x%x spdif_port=0x%x", __func__, spdif_config->channel_mask, aml_spdif_format, phandle->spdif_port);
        /*set spdif format*/
        if (phandle->spdif_port == PORT_SPDIF) {
            aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_SPDIF_FORMAT, aml_spdif_format);
            ALOGI("%s set spdif format 0x%x", __func__, aml_spdif_format);
        } else if (phandle->spdif_port == PORT_I2S2HDMI) {
            enum AML_SRC_TO_HDMITX hdmitx_src = AML_TDM_B_TO_HDMITX;
            struct audio_board_config *bd_config = &aml_dev->board_config;

            aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_I2S2HDMI_FORMAT, aml_spdif_format);
            if ((aml_spdif_format == AML_TRUE_HD || aml_spdif_format == AML_DTS_HD_MA)
                && bd_config->hdmitx_hbr_src >= AML_TDM_A_TO_HDMITX) {
                hdmitx_src = bd_config->hdmitx_hbr_src;
                device_config.alsa_pcm_index = hdmitx_src - AML_TDM_A_TO_HDMITX;
            } else if (aml_spdif_format == AML_MULTI_CH_LPCM && bd_config->hdmitx_multi_ch_src >= AML_TDM_A_TO_HDMITX) {
                hdmitx_src = bd_config->hdmitx_multi_ch_src;
                device_config.alsa_pcm_index = hdmitx_src - AML_TDM_A_TO_HDMITX;
            } else
                AM_LOGW("invalid format %d for I2S to HDMITX", aml_spdif_format);
            aml_audio_select_src_to_hdmi(hdmitx_src);
            phandle->restore_hdmitx_selection = 1;
            ALOGI("%s set i2s:%d to hdmi format 0x%x", __func__,
                hdmitx_src - AML_TDM_A_TO_HDMITX, aml_spdif_format);
        } else if (phandle->spdif_port == PORT_SPDIFB) {
            aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_SPDIF_B_FORMAT, aml_spdif_format);
            aml_audio_select_src_to_hdmi(AML_SPDIF_B_TO_HDMITX);
            phandle->restore_hdmitx_selection = 1;
            ALOGI("%s set spdif_b format 0x%x", __func__, aml_spdif_format);
        } else if (phandle->spdif_port == PORT_EARC) {

            if (aml_arc_format == AML_AUDIO_CODING_TYPE_DTS && spdif_config->is_dtscd) {
                aml_arc_format = AML_AUDIO_CODING_TYPE_STEREO_LPCM;
            } else {
                /*earc pcm audio type depends on the alsa output channel  */
                aml_arc_format   = halformat_convert_to_arcformat(audio_format, stream_config.config.channel_mask);
            }
            aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_EARC_TX_AUDIO_TYPE, aml_arc_format);
            if (aml_arc_format == AML_AUDIO_CODING_TYPE_MULTICH_8CH_LPCM) {
                eMixerEARC_Channel_Allocation earc_ca = convert_chmask_to_ca(spdif_config->channel_mask);
                ALOGI("%s earc channel mask =0x%x earc_ca =0x%x", __func__, spdif_config->channel_mask, earc_ca);
                aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_EARC_TX_CA, earc_ca);
            } else {
                /* clean channel allocation info */
                aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_EARC_TX_CA, 0);
            }

            ALOGI("%s set EARC/ARC format 0x%x", __func__, aml_arc_format);
        } else {
            ALOGI("%s not set spdif format", __func__);
        }

        if (phandle->spdif_port == PORT_SPDIF &&
            !aml_dev->dual_spdif_support &&
            spdif_config->audio_format == AUDIO_FORMAT_E_AC3) {
            /*we don't have dual spdif output and spdif output is ddp, we need mute spdif*/
            set_output_device_mute(aml_dev, AUDIO_DEVICE_OUT_SPDIF, true, false/*no fade*/);
            phandle->spdif_mute = true;
        }

        if (phandle->spdif_port == PORT_SPDIF) {
            /*we have different output for hdmi and spdif, we choose tdm b to hdmi*/
            ALOGI("optical =0x%x sink =0x%x", aml_dev->optical_format, aml_dev->sink_format);
            if (aml_dev->optical_format != aml_dev->sink_format && aml_dev->sink_format == AUDIO_FORMAT_PCM_16_BIT) {
                if (bd_config->spdif_independent) {
                    aml_audio_select_src_to_hdmi(bd_config->hdmitx_src);
                    //add is_SBR logic for SBR's OTT mode.
                    if (is_STB(aml_dev) || is_SBR(aml_dev)) {
                        phandle->restore_hdmitx_selection = true;
                    } else {
                        //BDS no need spdif data in HDMItx.
                        phandle->restore_hdmitx_selection = false;
                    }
                }
                if ((eDolbyMS12Lib == aml_dev->dolby_lib_type) || (eDolbyMS12Lib == aml_dev->dolby_lib_type_last && is_dts_format(audio_format))) {
                    aml_dev->raw_to_pcm_flag = true;
                } else {
                    subMixingOutputRestart(aml_dev);
                }
                aml_dev->proxy_restart_flag = true;
            }
        }
        /*open output alsa*/
        ret = aml_alsa_output_open_new(&alsa_handle, &stream_config, &device_config);

        if (ret != 0) {
            goto error;
        }

        aml_dev->alsa_handle[device_id] = alsa_handle;
        ALOGI("dev alsa handle device id=%d alsa_handle=%p", device_id, alsa_handle);
    }

    phandle->device_id = device_id;
    *pphandle = (void *)phandle;

    ALOGI("%s success ret=%d spdifout_handle:%p format =0x%x", __func__, ret, phandle, audio_format);
    return ret;

error:
    if (phandle) {
        if (phandle->spdif_enc_handle) {
            aml_spdif_encoder_close(phandle->spdif_enc_handle);
        }
        if (phandle->spdif_port == PORT_SPDIF) {
            aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_SPDIF_FORMAT, AML_STEREO_PCM);
        } else if (phandle->spdif_port == PORT_SPDIFB) {
            aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_SPDIF_B_FORMAT, AML_STEREO_PCM);
            aml_audio_select_src_to_hdmi(AML_SPDIF_A_TO_HDMITX);
        }
        aml_audio_free(phandle);
    }
    *pphandle = NULL;
    return -1;
}

int aml_audio_spdifout_process(void *phandle, void *buffer, size_t byte)
{
    int ret = -1;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    void * output_buffer = NULL;
    size_t output_buffer_bytes = 0;
    int device_id = -1;
    bool b_mute = false;
    int return_size = 0;

    void *alsa_handle = NULL;
    if (phandle == NULL) {
        return -1;
    }
    spdifout_phandle->consumed_sample_num = 0;
    spdifout_phandle->consumed_duration = 0;

    device_id = spdifout_phandle->device_id;
    if (device_id < 0 || device_id >= ALSA_DEVICE_CNT) {
        ALOGE("[%s:%d] invalid device_id:%d", __func__, __LINE__, device_id);
        return -1;
    }

    if (spdifout_phandle->need_spdif_enc) {
        ret = aml_spdif_encoder_process(spdifout_phandle->spdif_enc_handle, buffer, byte, &output_buffer, &output_buffer_bytes);
        if (ret != 0) {
            ALOGE("%s: spdif encoder process error", __func__);
            return ret;
        }
    } else {
        output_buffer = buffer;
        output_buffer_bytes = byte;
    }

#if 0
    {
        output_info_t output_info = { 0 };
        aml_alsa_output_getinfo(alsa_handle, OUTPUT_INFO_DELAYFRAME, &output_info);
        ALOGI("delay frame =%d\n", output_info.delay_frame);

    }
#endif

#ifdef ADD_AUDIO_DELAY_INTERFACE

    ALOGV("spdif/arc raw delay: format=0x%x, sample rate=%d", spdifout_phandle->audio_format, spdifout_phandle->sample_rate);
    if (spdifout_phandle->audio_format == AUDIO_FORMAT_AC3) {
        aml_audio_delay_process(AML_DELAY_OUTPORT_SPDIF_RAW,
                (void *) output_buffer, output_buffer_bytes, spdifout_phandle->audio_format, spdifout_phandle->sample_rate, 2);
    } else if (spdifout_phandle->audio_format == AUDIO_FORMAT_E_AC3) {
        aml_audio_delay_process(AML_DELAY_OUTPORT_SPDIF_B_RAW,
                (void *) output_buffer, output_buffer_bytes, spdifout_phandle->audio_format, spdifout_phandle->sample_rate * 4, 2);
    } else if (spdifout_phandle->audio_format == AUDIO_FORMAT_MAT) {
        aml_audio_delay_process(AML_DELAY_OUTPORT_SPDIF_B_RAW,
                (void *) output_buffer, output_buffer_bytes, spdifout_phandle->audio_format, spdifout_phandle->sample_rate, 8);
    } else if (audio_is_linear_pcm(spdifout_phandle->audio_format)) {
        aml_audio_delay_process(AML_DELAY_OUTPORT_SPDIF,
                (void *) output_buffer, output_buffer_bytes, spdifout_phandle->audio_format, spdifout_phandle->sample_rate, spdifout_phandle->in_data_ch);
    } else {
        ALOGV("Only support spdif/hdmi/arc DD/DDP/MAT/PCM raw delay, format=0x%x", spdifout_phandle->audio_format);
    }

#endif

    if (spdifout_phandle->audio_format == AUDIO_FORMAT_AC3) {
        spdifout_phandle->consumed_sample_num = output_buffer_bytes / 4;
    } else if (spdifout_phandle->audio_format == AUDIO_FORMAT_E_AC3) {
        spdifout_phandle->consumed_sample_num = output_buffer_bytes / 16;
    } else if (spdifout_phandle->audio_format == AUDIO_FORMAT_MAT) {
        spdifout_phandle->consumed_sample_num = output_buffer_bytes / 64;
    } else {
        //Todo, dts/dtshd/mult-ch-PCM
        ALOGV("unsupport format 0x%x", spdifout_phandle->audio_format);
    }

    if (spdifout_phandle->sample_rate != 0) {
        spdifout_phandle->consumed_duration = spdifout_phandle->consumed_sample_num * 1000 / spdifout_phandle->sample_rate;
    }
    else {
        spdifout_phandle->consumed_duration = spdifout_phandle->consumed_sample_num * 1000 / DEFAULT_OUT_SAMPLING_RATE;
    }

    ALOGV("%s line %d format 0x%x sample_rate %d consumed sample num %d duration %d(ms)",
        __func__, __LINE__, spdifout_phandle->audio_format, spdifout_phandle->sample_rate,
        spdifout_phandle->consumed_sample_num, spdifout_phandle->consumed_duration);


    if (is_dev_patch_exist(aml_dev)) {
        if (aml_dev->sink_gain[aml_audio_device_get_single_device(aml_dev->cur_out_devices)] < FLOAT_ZERO && is_STB(aml_dev)) {
            b_mute = true;
        }
    }
    // Mute spdif output is required after bt connection.
    if (aml_audio_device_contains_out_a2dp(aml_dev->cur_out_devices)) {
        b_mute = true;
    }

    if (aml_dev->debug_flag) {
        ALOGI("size =%zu format=%x mute =%d %d",
            output_buffer_bytes, spdifout_phandle->audio_format, b_mute, spdifout_phandle->b_mute);
    }

    if (eDolbyDcvLib == aml_dev->dolby_lib_type || AML_DIGITAL_AUDIO_MODE_BYPASS == aml_dev->digital_audio_mode) {
        if (spdifout_phandle->b_mute || b_mute) {
            if (spdifout_phandle->audio_format == AUDIO_FORMAT_AC3) {
                if (output_buffer_bytes == IEC_DD_FRAME_SIZE * 4) {
                    output_buffer = aml_audio_get_muteframe(spdifout_phandle->audio_format, &return_size, 0);
                }
            } else if(spdifout_phandle->audio_format == AUDIO_FORMAT_E_AC3) {
                if (output_buffer_bytes == IEC_DDP_FRAME_SIZE * 4)
                    output_buffer = aml_audio_get_muteframe(spdifout_phandle->audio_format, &return_size, 0);
            } else {
                memset(output_buffer, 0, output_buffer_bytes);
            }
        }
    }

    if (output_buffer_bytes) {
        ALOGV("size %zu audio_format %#x", output_buffer_bytes, spdifout_phandle->audio_format);
        /* Fixme: The SPDIFEncoder encodes TrueHD to IEC61937 format. */
#if 0
        if (spdifout_phandle->audio_format == AUDIO_FORMAT_DOLBY_TRUEHD) {
            aml_dump_audio_bitstreams("/data/vendor/audiohal/truehd.spf", output_buffer, output_buffer_bytes);
        }
#endif
        /*for earc/hdmi multi channel pcm, we need do convert
         *the original order is L R C LFE ***
         *the hdmi audio order is L R LFE C ***
         */
        if ((spdifout_phandle->spdif_port == PORT_EARC || spdifout_phandle->spdif_port == PORT_I2S2HDMI)
            && (spdifout_phandle->out_data_ch == 6 || spdifout_phandle->out_data_ch == 8)
            && (audio_is_linear_pcm(spdifout_phandle->audio_format))) {
            /*if it is not 8 channel, we need swap it*/
            if (spdifout_phandle->need_extend_channel && spdifout_phandle->out_data_ch != 0 && spdifout_phandle->in_data_ch != 0) {
                ret = aml_audio_check_and_realloc(&spdifout_phandle->temp_buf, &spdifout_phandle->buf_size, output_buffer_bytes * spdifout_phandle->out_data_ch / spdifout_phandle->in_data_ch);
                NO_R_CHECK_RET(ret, "alloc spdif temp buff size:%zu fail", byte);
                output_buffer_bytes = adjust_channels((const void*) output_buffer,
                                                      spdifout_phandle->in_data_ch,
                                                      spdifout_phandle->temp_buf,
                                                      spdifout_phandle->out_data_ch,
                                                      audio_bytes_per_sample(spdifout_phandle->audio_format),
                                                      output_buffer_bytes);
                if (output_buffer_bytes == 0) {
                    ALOGE("%s adjust_channels errors", __func__);
                    return -1;
                }
                output_buffer = spdifout_phandle->temp_buf;
            }

            channel_layout_swap_center_lfe(output_buffer, output_buffer_bytes, spdifout_phandle->out_data_ch, spdifout_phandle->audio_format);
        }
        /*
         * Re-fetch alsa_handle under alsa_pcm_lock so close cannot free pcm between
         * check and pcm_write (MS12 vs DTS/nonms12 shared adev->alsa_handle[]).
         */
        pthread_mutex_lock(&aml_dev->alsa_pcm_lock);
        alsa_handle = aml_dev->alsa_handle[device_id];
        if (alsa_handle == NULL) {
            pthread_mutex_unlock(&aml_dev->alsa_pcm_lock);
            ALOGW("%s: alsa_handle null, need to close spdifout %p", __func__, phandle);
            return AML_SPDIFOUT_PROCESS_ALSA_IS_NULL;
        }
        aml_alsa_output_data_handle(alsa_handle, output_buffer, output_buffer_bytes, 0, b_mute || spdifout_phandle->b_mute);
        ret = aml_alsa_output_write_new(alsa_handle, output_buffer, output_buffer_bytes);
        pthread_mutex_unlock(&aml_dev->alsa_pcm_lock);
    }

    return ret;
}

int aml_audio_spdifout_start(void *phandle)
{
    int ret = 0;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;
    ALOGI("%s enter", __func__);
    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__, phandle);
        return -1;
    }
    device_id = spdifout_phandle->device_id;
    if (device_id < 0 || device_id >= ALSA_DEVICE_CNT) {
        ALOGE("[%s:%d] invalid device_id:%d", __func__, __LINE__, device_id);
        return -1;
    }
    alsa_handle = aml_dev->alsa_handle[device_id];

    ret = aml_alsa_output_start_new(alsa_handle);
    return ret;
}

int aml_audio_spdifout_close(void *phandle)
{
    int ret = -1;
    int device_id = -1;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    void *alsa_handle = NULL;
    bool closed_alsa = false;
    if (phandle == NULL) {
        return -1;
    }

    device_id = spdifout_phandle->device_id;
    if (device_id < 0 || device_id >= ALSA_DEVICE_CNT) {
        ALOGE("[%s:%d] invalid device_id:%d", __func__, __LINE__, device_id);
    } else {
        /*
         * Must serialize with aml_audio_spdifout_process write path.
         * Callers must NOT hold alsa_pcm_lock when calling close.
         */
        pthread_mutex_lock(&aml_dev->alsa_pcm_lock);
        alsa_handle = aml_dev->alsa_handle[device_id];

        if (alsa_handle) {
            ALOGI("%s close spdif output bitstream id=%d handle %p, phandle:%p", __func__, device_id, alsa_handle, phandle);
            /*when spdif is closed, we need set raw to pcm flag, other spdif pcm may have problem*/
            aml_alsa_output_close_new(alsa_handle);
            aml_dev->alsa_handle[device_id] = NULL;
            closed_alsa = true;
        }
        pthread_mutex_unlock(&aml_dev->alsa_pcm_lock);
    }

    if (closed_alsa) {
        if (eDolbyMS12Lib == aml_dev->dolby_lib_type_last) {
            aml_dev->raw_to_pcm_flag = true;
        } else {
            subMixingOutputRestart(aml_dev);
        }
        aml_dev->proxy_restart_flag = true;
    }

    /*it is spdif a output*/
    if (spdifout_phandle->spdif_port == PORT_SPDIF) {
        aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_SPDIF_FORMAT, AML_STEREO_PCM);
    } else if (spdifout_phandle->spdif_port == PORT_I2S2HDMI) {
        /*i2s to  hdmitx case */
        aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_I2S2HDMI_FORMAT, AML_STEREO_PCM);
    } else if (spdifout_phandle->spdif_port == PORT_EARC) {
        /* clean channel allocation info */
        aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_EARC_TX_CA, 0);
    }
    if (spdifout_phandle->restore_hdmitx_selection) {
        aml_audio_select_src_to_hdmi(AML_SPDIF_A_TO_HDMITX);
    }

    /*if spdif is muted when open, we need unmute it when close*/
    if (spdifout_phandle->spdif_mute /*&& (aml_dev->cur_out_devices & AUDIO_DEVICE_OUT_SPDIF) != 0*/) {
        set_output_device_mute(aml_dev, AUDIO_DEVICE_OUT_SPDIF, false, false/*no fade*/);
        spdifout_phandle->spdif_mute = false;
    }

    if (aml_dev->useAudioMixer) {
        subMixingOutputRestart(aml_dev);
        ALOGI("%s reset submix", __func__);
    }

    if (spdifout_phandle->temp_buf != NULL) {
        aml_audio_free(spdifout_phandle->temp_buf);
        spdifout_phandle->temp_buf = NULL;
    }

    if (spdifout_phandle) {
        if (spdifout_phandle->spdif_enc_handle) {
            ret = aml_spdif_encoder_close(spdifout_phandle->spdif_enc_handle);
        }
        aml_audio_free(spdifout_phandle);
    }
    return ret;
}

int aml_audio_spdifout_mute(void *phandle, bool b_mute) {
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__,
            phandle);
        return -1;
    }

    spdifout_phandle->b_mute = b_mute;
    return 0;
}

int aml_audio_get_spdifout_mute_status(void *phandle) {
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__,
            phandle);
        return -1;
    }
    return spdifout_phandle->b_mute;
}

int aml_audio_spdifout_reset_hdmitx(void *phandle) {
    int ret = 0;

    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;
    ALOGI("%s enter", __func__);
    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__,
            phandle);
        return -1;
    }
    device_id = spdifout_phandle->device_id;
    alsa_handle = aml_dev->alsa_handle[device_id];
    ret = aml_alsa_output_stop_new(alsa_handle);

    return ret;
}


int aml_audio_spdifout_pause(void *phandle) {
    int ret = 0;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;

    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__, phandle);
        return -1;
    }
    device_id = spdifout_phandle->device_id;
    alsa_handle = aml_dev->alsa_handle[device_id];
    ret = aml_alsa_output_pause_new(alsa_handle);

    return ret;
}

int aml_audio_spdifout_resume(void *phandle) {
    int ret = 0;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;

    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__, phandle);
        return -1;
    }
    device_id = spdifout_phandle->device_id;
    alsa_handle = aml_dev->alsa_handle[device_id];

    ret = aml_alsa_output_resume_new(alsa_handle);

    return ret;
}

int aml_audio_spdifout_stop(void *phandle) {
    int ret = 0;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;
    ALOGI("%s enter", __func__);
    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__, phandle);
        return -1;
    }
    device_id = spdifout_phandle->device_id;
    alsa_handle = aml_dev->alsa_handle[device_id];

    ret = aml_alsa_output_stop_new(alsa_handle);
    if (ret == 0 && spdifout_phandle->spdif_enc_handle) {
        // discard encoder internal data, for alsa buffer data has been dropped.
        // seems it will let avsync result more stable ?
        ALOGI("spdifout_phandle %p, spdif_enc_handle %p", spdifout_phandle, spdifout_phandle->spdif_enc_handle);
        aml_spdif_encoder_reset(spdifout_phandle->spdif_enc_handle);
    }

    return ret;
}

int aml_audio_spdifout_get_delay(void *phandle) {
    int ret = 0;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;
    int delay_ms = 0;
    if (phandle == NULL) {
        return -1;
    }
    device_id = spdifout_phandle->device_id;
    alsa_handle = aml_dev->alsa_handle[device_id];

    ret = aml_alsa_output_getinfo(alsa_handle, OUTPUT_INFO_DELAYFRAME, (alsa_output_info_t *)&delay_ms);
    if (ret < 0) {
        return -1;
    }
    return delay_ms;
}

int aml_audio_spdifout_config_earc_ca(void *phandle, int channel_mask) {
    int ret = 0;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;
    if (phandle == NULL) {
        ALOGE("[%s:%d] invalid param, phandle:%p", __func__, __LINE__, phandle);
        return -1;
    }
    if ((spdifout_phandle->channel_mask != channel_mask)
        && (spdifout_phandle->spdif_port == PORT_EARC)
        && (spdifout_phandle->out_data_ch == 8)) {
        eMixerEARC_Channel_Allocation earc_ca = convert_chmask_to_ca(channel_mask);
        ALOGI("%s earc new channel mask =0x%x earc_ca =0x%x", __func__, channel_mask, earc_ca);
        aml_mixer_ctrl_set_int(&aml_dev->alsa_mixer, AML_MIXER_ID_EARC_TX_CA, earc_ca);
        spdifout_phandle->channel_mask = channel_mask;
    }

    return ret;
}

int aml_audio_spdifout_get_status(void *phandle) {
    int ret = 0;
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    int device_id = -1;
    void *alsa_handle = NULL;
    int alsa_state;
    bool running_status = false;
    if (phandle == NULL) {
        return running_status;
    }
    device_id = spdifout_phandle->device_id;
    alsa_handle = aml_dev->alsa_handle[device_id];

    ret = aml_alsa_output_getinfo(alsa_handle, OUTPUT_INFO_STATUS, (alsa_output_info_t *)&alsa_state);
    if (ret == 0) {
        running_status = (alsa_state == PCM_STATE_RUNNING);
    }
    return running_status;
}

/* only call it just after aml_audio_spdifout_process() which update this consumed_sample_num*/
int get_aml_audio_spdifout_samplenum(void *phandle)
{
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    int ret = -1;
    if (phandle == NULL) {
        ret = -1;
    }
    else {
        ret = spdifout_phandle->consumed_sample_num;
    }

    ALOGV("%s line %d format 0x%x consumed sample num %d", __func__, __LINE__, spdifout_phandle->audio_format, ret);
    return ret;
}

/* only call it just after aml_audio_spdifout_process() which update this consumed_duration*/
int get_aml_audio_spdifout_duration(void *phandle)
{
    struct spdifout_handle *spdifout_phandle = (struct spdifout_handle *)phandle;
    int ret = -1;
    if (phandle == NULL) {
        ret = -1;
    }
    else {
        ret = spdifout_phandle->consumed_duration;
    }

    ALOGV("%s line %d format 0x%x spdif out duration %d", __func__, __LINE__, spdifout_phandle->audio_format, ret);
    return ret;
}


