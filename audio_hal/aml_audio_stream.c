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

#define LOG_TAG "audio_hw_hal_stream"
//#define LOG_NDEBUG 0
#include <inttypes.h>
#include <cutils/log.h>
#include <tinyalsa/asoundlib.h>
#include <cutils/properties.h>
#include <audio_utils/channels.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <audio_utils/Metadata.h>

#include "aml_alsa_mixer.h"
#include "aml_audio_stream.h"
#include "dolby_lib_api.h"
#include "audio_hw_utils.h"
#include "audio_hw_profile.h"
#include "alsa_manager.h"
#include "alsa_device_parser.h"
#include "tv_patch_avsync.h"
#include "aml_android_utils.h"
#include "alsa_config_parameters.h"
#include "audio_hw_ms12.h"
#include "amlAudioMixer.h"
#include "audio_hw_ms12_common.h"
#include "audio_hw_resource_mgr.h"
#include "aml_audio_ms12_sync.h"
#include "aml_audio_device_manager.h"
#include "aml_mmap_audio.h"
#include "hdmirx_utils.h"

#ifdef MS12_V24_ENABLE
#include "audio_hw_ms12_v2.h"
#endif
#define DOLBY_AC4_FMT_UPDATE_THRESHOLD  (40)
#define FMT_UPDATE_THRESHOLD_MAX    (100)
#define DOLBY_FMT_UPDATE_THRESHOLD  (5)
#define DTS_FMT_UPDATE_THRESHOLD    (1)

/*
 * DAP Speaker Virtualizer
 * -dap_surround_virtualizer    * <2 int> Virtualizer Parameter
 *                                         - virtualizer_mode (0,1,2, def: 1)
 *                                            0:OFF
 *                                            1:ON
 *                                            2:AUTO
 *                                         - surround_boost (0...96, def: 96)
 */
#define MS12_DAP_SPEAKER_VIRTUALIZER_OFF  (0)//Disable Speaker Virtualizer(Disable Dolby Atmos Virtualization).
#define MS12_DAP_SPEAKER_VIRTUALIZER_ON   (1)//Enable Speaker Virtualizer.
#define MS12_DAP_SPEAKER_VIRTUALIZER_AUTO (2)//Enable Dolby Atmos Virtualization.

#define HDMI_HDR_STATUS_NODE        "/sys/class/amhdmitx/amhdmitx0/hdmi_hdr_status"
#define SINK_DV_KEYWORD             "DolbyVision"

#define JITTER_PRINT_THRESHOLD (100) // milliseconds
#define INFO_TIME_PRINT_THRESHOLD (100) // milliseconds

// All front channels: FL / FR / FC / FLC / FRC
#define AUDIO_CHANNEL_OUT_FRONT_ALL \
    (AUDIO_CHANNEL_OUT_FRONT_LEFT | \
     AUDIO_CHANNEL_OUT_FRONT_RIGHT | \
     AUDIO_CHANNEL_OUT_FRONT_CENTER | \
     AUDIO_CHANNEL_OUT_FRONT_LEFT_OF_CENTER | \
     AUDIO_CHANNEL_OUT_FRONT_RIGHT_OF_CENTER)

// All surround/rear channels: SL / SR / BL / BR / SDL / SDR
#define AUDIO_CHANNEL_OUT_REAR_ALL \
    (AUDIO_CHANNEL_OUT_BACK_LEFT | \
     AUDIO_CHANNEL_OUT_BACK_RIGHT | \
     AUDIO_CHANNEL_OUT_SIDE_LEFT | \
     AUDIO_CHANNEL_OUT_SIDE_RIGHT)

// Calculate the number of original front channels: front_ch_num_raw
#define get_front_ch_num_raw(mask)  __builtin_popcount(mask & AUDIO_CHANNEL_OUT_FRONT_ALL)

// Calculate the number of original rear channels: rear_ch_num_raw
#define get_rear_ch_num_raw(mask)   __builtin_popcount(mask & AUDIO_CHANNEL_OUT_REAR_ALL)
#define lfe_is_effect_raw(mask)  !!((mask) & AUDIO_CHANNEL_OUT_LOW_FREQUENCY)


#define AML_NPCM_DETECT_FRAME_COUNT   3

typedef struct aml_npcm_detect_info_s {
    int frame_size[AML_NPCM_DETECT_FRAME_COUNT];
    uint64_t frame_size_count;
} aml_npcm_detect_info_t;


static audio_format_t ms12_max_support_output_format() {
#ifndef MS12_V24_ENABLE
    return AUDIO_FORMAT_E_AC3;
#else
    return AUDIO_FORMAT_MAT;
#endif
}

int get_file_size(char *name)
{
    struct stat statbuf;
    int ret;

    ret = stat(name, &statbuf);
    if (ret != 0)
        return -1;

    return statbuf.st_size;
}

/*
 *@brief get sink capability
 */
static audio_format_t get_sink_capability (struct aml_audio_device *adev)
{
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);

    bool dd_is_support = hdmi_desc->dd_fmt.is_support;
    bool ddp_is_support = hdmi_desc->ddp_fmt.is_support;
    bool mat_is_support = hdmi_desc->mat_fmt.is_support;
    bool mat_truehd_only = hdmi_desc->mat_fmt.mat_truehd_only;

    audio_format_t sink_capability = AUDIO_FORMAT_PCM_16_BIT;

    //STB case
    //TV + STB case (BDS)
    //TODO HDMITX+ARC mixed connected case
    //need check active port ???
    if (!is_TV(adev))
    {
        char *cap = NULL;
        /*we should get the real audio cap, so we need it report the correct truehd info*/
        cap = (char *) get_hdmi_sink_cap_new (AUDIO_PARAMETER_STREAM_SUP_FORMATS,0, hdmi_desc, true);

        dd_is_support = hdmi_desc->dd_fmt.is_support;
        ddp_is_support = hdmi_desc->ddp_fmt.is_support;
        mat_is_support = hdmi_desc->mat_fmt.is_support;
        mat_truehd_only = hdmi_desc->mat_fmt.mat_truehd_only;

        if (cap) {
            /*
             * Dolby MAT 2.0/2.1 has low latency vs Dolby MAT 1.0(TRUEHD inside)
             * Dolby MS12 prefers to output MAT2.0/2.1.
             */
            if (mat_is_support) {
                sink_capability = AUDIO_FORMAT_MAT;
            } else if (mat_truehd_only) {
                sink_capability = AUDIO_FORMAT_DOLBY_TRUEHD;
            }
            /*
             * DDP vs DDP
             * Dolby MS12 prefers to output DDP.
             */
            else if (ddp_is_support) {
                sink_capability = AUDIO_FORMAT_E_AC3;
            }
            /*
             * DD vs PCM
             * Dolby MS12 prefers to output DD.
             */
            else if (dd_is_support) {
                sink_capability = AUDIO_FORMAT_AC3;
            }
            ALOGI ("%s mbox+dvb case sink_capability =  %#x\n", __FUNCTION__, sink_capability);
            aml_audio_free(cap);
            cap = NULL;
        }

    } else {
        if (mat_is_support || hdmi_desc->mat_fmt.MAT_PCM_48kHz_only) {
            sink_capability = AUDIO_FORMAT_MAT;
            mat_is_support = true;
            hdmi_desc->mat_fmt.is_support = true;
            if (hdmi_desc->mat_fmt.mat_truehd_only) {
                sink_capability = AUDIO_FORMAT_DOLBY_TRUEHD;
            }
        } else if (ddp_is_support) {
            sink_capability = AUDIO_FORMAT_E_AC3;
        } else if (dd_is_support) {
            sink_capability = AUDIO_FORMAT_AC3;
        }

        ALOGI ("%s mat_is_support:%d, mat_truehd_only:%d dd support:%d ddp support:%#x\n", __FUNCTION__, mat_is_support, mat_truehd_only, dd_is_support, ddp_is_support);
    }

    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        bool b_force_ddp = adev->ms12_force_ddp_out;
        ALOGI("force ddp out =%d", b_force_ddp);
        if (b_force_ddp) {
            if (ddp_is_support) {
                sink_capability = AUDIO_FORMAT_E_AC3;
            } else if (dd_is_support) {
                sink_capability = AUDIO_FORMAT_AC3;
            }
        }
    }

    return sink_capability;
}

static audio_format_t get_sink_dts_capability (struct aml_audio_device *adev)
{
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);
    if (adev->auto_test_debug_flag) {
        audio_format_t configed_sink_capability = AUDIO_FORMAT_PCM_16_BIT;
        if (AUDIO_FORMAT_PCM_16_BIT == adev->sink_configured_dts_capability) {
            hdmi_desc->dts_fmt.is_support = false;
            hdmi_desc->dtshd_fmt.is_support = false;
        } else if (AUDIO_FORMAT_DTS == adev->sink_configured_dts_capability) {
            hdmi_desc->dts_fmt.is_support = true;
            hdmi_desc->dtshd_fmt.is_support = false;
        } else if (AUDIO_FORMAT_DTS_HD == adev->sink_configured_dts_capability) {
            hdmi_desc->dts_fmt.is_support = true;
            hdmi_desc->dtshd_fmt.is_support = true;
        } else {
            AM_LOGV("Using max capability of sink device.");
        }
        if (!is_TV(adev)) {
            if (hdmi_desc->dtshd_fmt.is_support) {
                configed_sink_capability = AUDIO_FORMAT_DTS_HD;
            } else if (hdmi_desc->dts_fmt.is_support) {
                configed_sink_capability = AUDIO_FORMAT_DTS;
            }
            AM_LOGI("STB configed_sink_capability: %#x)", configed_sink_capability);
            return configed_sink_capability;
        }
    }

    bool dts_is_support = hdmi_desc->dts_fmt.is_support;
    bool dtshd_is_support = hdmi_desc->dtshd_fmt.is_support;

    audio_format_t sink_capability = AUDIO_FORMAT_PCM_16_BIT;

    //STB case
    if (!is_TV(adev))
    {
        char *cap = NULL;
        cap = (char *) get_hdmi_sink_cap_new (AUDIO_PARAMETER_STREAM_SUP_FORMATS,0,hdmi_desc, true);
        if (cap) {
            if (hdmi_desc->dtshd_fmt.is_support) {
                sink_capability = AUDIO_FORMAT_DTS_HD;
            } else if (hdmi_desc->dts_fmt.is_support) {
                sink_capability = AUDIO_FORMAT_DTS;
            }
            AM_LOGI("mbox+dvb case sink_capability: %s(%#x)", audioFormat2Str(sink_capability), sink_capability);
            aml_audio_free(cap);
            cap = NULL;
        }
    } else {
        if (dtshd_is_support) {
            sink_capability = AUDIO_FORMAT_DTS_HD;
        } else if (dts_is_support) {
            sink_capability = AUDIO_FORMAT_DTS;
        }
        ALOGI ("%s dts support %d dtshd support %d\n", __FUNCTION__, dts_is_support, dtshd_is_support);
    }
    return sink_capability;
}


static audio_format_t get_sink_mpegh_capability (struct aml_audio_device *adev)
{
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);

    bool mpegh_is_support = hdmi_desc->mpegh_fmt.is_support;

    audio_format_t sink_capability = AUDIO_FORMAT_PCM_16_BIT;

    //STB case
    if (!is_TV(adev))
    {
        char *cap = NULL;
        cap = (char *) get_hdmi_sink_cap_new (AUDIO_PARAMETER_STREAM_SUP_FORMATS, 0, hdmi_desc, true);
        if (cap) {
            if (hdmi_desc->mpegh_fmt.is_support) {
                sink_capability = (audio_format_t)AUDIO_FORMAT_MPEGH;
            }
            AM_LOGI("mbox+dvb case sink_capability: %s(%#x)", audioFormat2Str(sink_capability), sink_capability);
            aml_audio_free(cap);
            cap = NULL;
        }
    } else {
        if (mpegh_is_support) {
            sink_capability = (audio_format_t)AUDIO_FORMAT_MPEGH;
        }
        ALOGI ("%s mpegh support %d\n", __FUNCTION__, mpegh_is_support);
    }
    return sink_capability;
}

static void get_sink_pcm_capability(struct aml_audio_device *adev)
{
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);
    char *cap = NULL;
    hdmi_desc->pcm_fmt.sample_rate_mask = 0;

    cap = (char *) get_hdmi_sink_cap_new (AUDIO_PARAMETER_STREAM_SUP_SAMPLING_RATES, AUDIO_FORMAT_PCM_16_BIT,hdmi_desc, true);
    if (cap) {
        /*
         * bit:    6     5     4    3    2    1    0
         * rate: 192  176.4   96  88.2  48  44.1   32
         */
        if (strstr(cap, "32000") != NULL)
            hdmi_desc->pcm_fmt.sample_rate_mask |= (1<<0);
        if (strstr(cap, "44100") != NULL)
            hdmi_desc->pcm_fmt.sample_rate_mask |= (1<<1);
        if (strstr(cap, "48000") != NULL)
            hdmi_desc->pcm_fmt.sample_rate_mask |= (1<<2);
        if (strstr(cap, "88200") != NULL)
            hdmi_desc->pcm_fmt.sample_rate_mask |= (1<<3);
        if (strstr(cap, "96000") != NULL)
            hdmi_desc->pcm_fmt.sample_rate_mask |= (1<<4);
        if (strstr(cap, "176400") != NULL)
            hdmi_desc->pcm_fmt.sample_rate_mask |= (1<<5);
        if (strstr(cap, "192000") != NULL)
            hdmi_desc->pcm_fmt.sample_rate_mask |= (1<<6);

        aml_audio_free(cap);
        cap = NULL;
    }

    ALOGI("pcm_fmt support sample_rate_mask:0x%x", hdmi_desc->pcm_fmt.sample_rate_mask);
}

static unsigned int get_sink_format_max_channels(struct aml_audio_device *adev, audio_format_t sink_format) {
    unsigned int max_channels = 2;
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);

    switch (sink_format) {
    case AUDIO_FORMAT_PCM_16_BIT:
        max_channels = hdmi_desc->pcm_fmt.max_channels;
        break;
    case AUDIO_FORMAT_AC3:
        max_channels = hdmi_desc->dd_fmt.max_channels;
        break;
    case AUDIO_FORMAT_E_AC3:
        max_channels = hdmi_desc->ddp_fmt.max_channels;
        break;
    case AUDIO_FORMAT_DTS:
        max_channels = hdmi_desc->dts_fmt.max_channels;
        break;
    case AUDIO_FORMAT_DTS_HD:
        max_channels = hdmi_desc->dtshd_fmt.max_channels;
        break;
    case AUDIO_FORMAT_MAT:
        max_channels = hdmi_desc->mat_fmt.max_channels;
        break;
    default:
        max_channels = 2;
        break;
    }
    if (max_channels == 0) {
        max_channels = 2;
    }
    return max_channels;
}

static bool get_sink_dv_capability()
{
    char buffer[128];
    FILE *fp = NULL;
    bool dv_enable = false;

    memset(buffer, 0, sizeof(buffer));
    fp = fopen(HDMI_HDR_STATUS_NODE, "r");
    if (fp) {
        int read_count = fread((char *)buffer, 1, sizeof(buffer)-1, fp);
        if (ferror(fp)) {
            ALOGE("%s : fread has IO wrong", __func__);
       }
        fclose(fp);
    }
    ALOGI("%s : %s = %s", __func__, HDMI_HDR_STATUS_NODE, buffer);

    if (strstr(buffer, SINK_DV_KEYWORD) != NULL) {
        dv_enable = true;
    }

    ALOGI("%s : dv enable %d", __func__, dv_enable);
    return dv_enable;
}

bool is_sink_support_dolby_passthrough(audio_format_t sink_capability)
{
    return sink_capability == AUDIO_FORMAT_MAT ||
        sink_capability == AUDIO_FORMAT_E_AC3 ||
        sink_capability == AUDIO_FORMAT_AC3;
}

/*
 *1. source format includes these formats:
 *        AUDIO_FORMAT_PCM_16_BIT = 0x1u
 *        AUDIO_FORMAT_AC3 =    0x09000000u
 *        AUDIO_FORMAT_E_AC3 =  0x0A000000u
 *        AUDIO_FORMAT_DTS =    0x0B000000u
 *        AUDIO_FORMAT_DTS_HD = 0x0C000000u
 *        AUDIO_FORMAT_AC4 =    0x22000000u
 *        AUDIO_FORMAT_MAT =    0x24000000u
 *
 *2. if the source format can output directly as PCM format or as IEC61937 format,
 *   btw, AUDIO_FORMAT_PCM_16_BIT < AUDIO_FORMAT_AC3 < AUDIO_FORMAT_MAT is true.
 *   we can use the min(a, b) to get an suitable output format.
 *3. if source format is AUDIO_FORMAT_AC4, we can not use the min(a,b) to get the
 *   suitable format but use the sink device max capability format.
 */
static audio_format_t get_suitable_output_format(struct aml_stream_out *out,
        audio_format_t source_format, audio_format_t sink_format)
{
    audio_format_t output_format;
    if (IS_EXTERNAL_DECODER_SUPPORT_FORMAT(source_format)) {
        output_format = MIN(source_format, sink_format);
        /*
         * if source: AUDIO_FORMAT_DOLBY_TRUEHD and sink: AUDIO_FORMAT_MAT
         * use the AUDIO_FORMAT_MAT as output format(from IEC 61937-1).
         */
        output_format = (output_format != AUDIO_FORMAT_DOLBY_TRUEHD) ? output_format: AUDIO_FORMAT_MAT;
    } else {
        output_format = sink_format;
    }
    if ((out->hal_rate == 32000 || out->hal_rate == 128000) && output_format == AUDIO_FORMAT_E_AC3) {
        output_format = AUDIO_FORMAT_AC3;
    }
    return output_format;
}

/*
 * When turn on the Automatic function to play the dolby audio in low speed,the TV might
 * can't decode.So if the play mode was Automatic and the output speed was in not equal
 * 1.0f, set the ret_format to AUDIO_FORMAT_PCM_16_BIT to send the PCM data to spdif.
 */
static audio_format_t reconfig_optical_audio_format(struct aml_stream_out *aml_out,
        audio_format_t org_optical_format)
{
    if (aml_out == NULL || eDolbyMS12Lib == aml_out->dev->dolby_lib_type)
            return org_optical_format;
    audio_format_t ret_format = org_optical_format;
    struct aml_audio_device *aml_dev = aml_out->dev;

    if (aml_out->output_speed != 1.0f && aml_out->output_speed != 0.0f) {
        ALOGI("change to micro speed need reconfig optical audio format to PCM");
        ret_format = AUDIO_FORMAT_PCM_16_BIT;
    }

    return ret_format;
}

/*
 *@brief get sink format by logic min(source format / digital format / sink capability)
 * For Speaker/Headphone output, sink format keep PCM-16bits
 * For optical output, min(dd, source format, digital format)
 * For HDMI_ARC output
 *      1.digital format is PCM, sink format is PCM-16bits
 *      2.digital format is dd, sink format is min (source format,  AUDIO_FORMAT_AC3)
 *      3.digital format is auto, sink format is min (source format, digital format)
 */
void get_sink_format(struct audio_stream_out *stream)
{
   if (stream == NULL) {
        ALOGE("stream NULL");
        return;
    }
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    adev->sink_format_updating = true;
    /*set default value for sink_audio_format/optical_audio_format*/
    audio_format_t sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
    audio_format_t optical_audio_format = AUDIO_FORMAT_PCM_16_BIT;
    get_sink_pcm_capability(adev);
    audio_format_t sink_capability = get_sink_capability(adev);
    adev->sink_device_capability = sink_capability;
    if (adev->auto_test_debug_flag) {
        sink_capability = MIN(sink_capability , adev->sink_configured_dolby_capability);
    }
    audio_format_t sink_mpegh_capability = get_sink_mpegh_capability(adev);
    audio_format_t sink_dts_capability = get_sink_dts_capability(adev);
    audio_format_t source_format = aml_out->hal_internal_format;
    bool b_reset_encoder = 0;


    adev->bDVEnable = get_sink_dv_capability();

    // After all sink capability updated
    adev->sink_format_updating = false;

    char str1Buf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
    char str2Buf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
    AM_LOGI("out:%p out devices:%s cur_out_devices:%s format:%s(%#x) digital_mode(%s) sink cap:%s(%#x)", aml_out,
          aml_audio_device_to_string(adev->out_device, str1Buf), aml_audio_device_to_string(adev->cur_out_devices, str2Buf),
          audioFormat2Str(aml_out->hal_internal_format), aml_out->hal_internal_format,
          digitalAudioModeType2Str(adev->digital_audio_mode), audioFormat2Str(sink_capability), sink_capability);


    if (aml_audio_device_get_one_bt_device(adev->cur_out_devices) != AUDIO_DEVICE_NONE ||
        aml_audio_device_contains_out_usb(adev->cur_out_devices)) {
        ALOGD("get_sink_format: a2dp and usb set to pcm");
        adev->sink_format = AUDIO_FORMAT_PCM_16_BIT;
        adev->sink_capability = AUDIO_FORMAT_PCM_16_BIT;
        adev->optical_format = AUDIO_FORMAT_PCM_16_BIT;
        aml_out->dual_output_flag = false;
        adev->sink_max_channels = 2;
        return;
    }

    if (adev->is_netflix && adev->aaudio_low_latency) {
        unsigned int max_channels = get_sink_format_max_channels(adev, AUDIO_FORMAT_PCM_16_BIT);

        ALOGD("get_sink_format: netflix aaudio_low_latency set to pcm");
        adev->sink_format = AUDIO_FORMAT_PCM_16_BIT;
        adev->sink_capability = AUDIO_FORMAT_PCM_16_BIT;
        adev->optical_format = AUDIO_FORMAT_PCM_16_BIT;

#ifndef AUDIO_HAL_DISABLE_MS12
        if (eDolbyMS12Lib == adev->dolby_lib_type) {
            if (adev->ms12.dolby_ms12_enable) {
                // LLP not request dap
                set_ms12_full_dap_disable(&adev->ms12, MS12_FULL_DAP_MUTE);
            }
            adev->native_postprocess.effect_ctrl.is_low_latency_mode = true;
            ALOGI("%s : stream %p, pic_mode %d (PQ_GAME %d), effect_ctrl.is_low_latency_mode true",
                __func__, stream, get_dev_pic_mode(adev), PQ_GAME);

            audiohal_send_msg_2_ms12(&adev->ms12, MS12_MESG_TYPE_RESET_MS12_ENCODER);
            set_ms12_alsa_limit_frame(&adev->ms12, MS12_ALSA_LOW_LIMIT_FRAME);
        }
#endif

        // For multi aaudio stream : always output mc pcm if sink device support.
        adev->sink_max_channels = max_channels;
        return;
    }

    /*when device is HDMI_ARC*/

    if ((source_format != AUDIO_FORMAT_PCM_16_BIT) && \
        (source_format != AUDIO_FORMAT_AC3) && \
        (source_format != AUDIO_FORMAT_E_AC3) && \
        (source_format != AUDIO_FORMAT_MAT) && \
        (source_format != AUDIO_FORMAT_AC4) && \
        (source_format != AUDIO_FORMAT_DTS) &&
        (source_format != AUDIO_FORMAT_DTS_HD) && \
        (source_format != AUDIO_FORMAT_DTS_UHD_P2) && \
        (source_format != AUDIO_FORMAT_DOLBY_TRUEHD) && \
        (source_format != AUDIO_FORMAT_MPEGH_BL_L3) && \
        (source_format != AUDIO_FORMAT_MPEGH_BL_L4) && \
        (source_format != AUDIO_FORMAT_MPEGH_LC_L3) && \
        (source_format != AUDIO_FORMAT_MPEGH_LC_L4) && \
        (source_format != AUDIO_FORMAT_MPEGH)) {
        /*unsupport format [dts-hd/true-hd]*/
        ALOGI("%s() source format %#x change to %#x", __FUNCTION__, source_format, AUDIO_FORMAT_PCM_16_BIT);
        source_format = AUDIO_FORMAT_PCM_16_BIT;
    }
    adev->sink_capability = sink_capability;

    // "adev->digital_audio_mode" is the UI selection item.
    // "adev->active_outport" was set when HDMI ARC cable plug in/off
    // condition 1: ARC port, single output.
    // condition 2: for STB case with dolby-ms12 libs
    // condition 3: T7 BDS with HDMITX case
    if (aml_audio_device_contains_out_arc(adev->cur_out_devices) || !is_TV(adev)) {
        struct audio_board_config *bd_config = &adev->board_config;
        ALOGI("%s() HDMI ARC or mbox + dvb case", __FUNCTION__);
        switch (adev->digital_audio_mode) {
        case AML_DIGITAL_AUDIO_MODE_PCM:
            /* Audio PCM Mode, Device Output Format is PCM */
            sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            optical_audio_format = sink_audio_format;
            break;
        case AML_DIGITAL_AUDIO_MODE_DD:
            if (dts_stream_active(adev)) {
                sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            } else {
                sink_audio_format = get_suitable_output_format(aml_out, AUDIO_FORMAT_AC3, sink_capability);
            }
            optical_audio_format = sink_audio_format;
            break;
        case AML_DIGITAL_AUDIO_MODE_AUTO:
            if (is_dts_format(source_format)) {
                sink_audio_format = MIN(source_format, sink_dts_capability);
            } else if (is_mpegh_format(source_format)) {
                sink_audio_format = sink_mpegh_capability;
            } else {
                sink_audio_format = get_suitable_output_format(aml_out, source_format, sink_capability);
            }
            /*
             * Audio AUTO Mode, MS12 Output case listed as PCM / PCM-DD/ PCM-DD-DDP / PCM-MAT
             * when sink-device supports up to DD,  MS12 prefers to DD-out.
             * when sink-device supports up to DDP, MS12 prefers to DDP-out.
             * when sink-device support DD+DDP+MAT, MS12 prefers to MAT-out.
             */
            if (eDolbyMS12Lib == adev->dolby_lib_type && !is_dts_format(source_format) && !is_mpegh_format(source_format)) {
                sink_audio_format = MIN(ms12_max_support_output_format(), sink_capability);
            }
            optical_audio_format = sink_audio_format;

            /*if the sink device only support pcm, we check whether we can output dd or dts to spdif,
             *For arc case, we can't support pcm and dd dual output, so we limit it to non arc case
             */
            if (bd_config->spdif_independent && (!aml_audio_device_contains_out_arc(adev->cur_out_devices)) && adev->dual_spdif_support && !is_mpegh_format(source_format)) {
                if (sink_audio_format == AUDIO_FORMAT_PCM_16_BIT) {
                    if (is_dts_format(source_format)) {
                        optical_audio_format = MIN(source_format, AUDIO_FORMAT_DTS);
                    } else {
                        if (eDolbyMS12Lib == adev->dolby_lib_type) {
                            optical_audio_format = AUDIO_FORMAT_AC3;
                        } else {
                            optical_audio_format = MIN(source_format, AUDIO_FORMAT_AC3);
                        }
                    }
                }
            }
            optical_audio_format = reconfig_optical_audio_format(aml_out, optical_audio_format);
            break;
        case AML_DIGITAL_AUDIO_MODE_BYPASS:
            /*
             * Audio Passthrough(Bypass) mode.*/
            /* 1. Dolby format*/
            /*   A. when MS12 v2 inside */
            /*      if E-ARC/HDMI Sink-device supported DD/DDP/MAT wi Dolby Atmos logo, DD/DDP(_JOC)/MAT2.x can do passthrough-process.*/
            /*      if E-ARC/HDMI Sink-device supported DD/DDP wi Dolby Audio logo, DD/DDP can do passthrough-process.*/
            /*      if ARC Sink-device supported DD/DDP w/i Dolby Atmos logo, DD/DDP(_JOC) can do passthrough-process.
             *      if ARC Sink-device supported DD/DDP w/i Dolby Audio logo, DD/DDP can do passthrough-process.
             *      if Sink-device supported DD/DDP/MAT1.0(MAT wi Dolby TrueHD), DD/DDP(_JOC)/Local TrueHD can do passthrough-process.*/
            /*      if Sink-device only supported PCM, No-dolby can do passthrough-process.
             *   B. when MS12-v1 or DDP inside:
             *      if Sink-device supported DD/DDP/MAT wi Dolby Atmos logo, DD/DDP(_JOC) can do passthrough-process.
             *      if Sink-device supported DD/DDP w/i Dolby Audio logo, DD/DDP(_JOC) can do passthrough-process.*/
            /*      if Sink-device only supported PCM, No-dolby can do passthrough-process.*/
            /* 2. DTS format:*/
            /*      if Sink-device supported, DTS/DTS_HD/DTS_UHD_P2 can do passthrough-process.*/
            /* 3. MPEG-H format:
             *      fixme
             * 4. Other format:
             *      such as MP2/MP3/AAC/..., device should output PCM to sink-device.
             */
            if (is_dts_format(source_format)) {
                sink_audio_format = MIN(source_format, sink_dts_capability);
            } else if (is_mpegh_format(source_format)) {
                sink_audio_format = sink_mpegh_capability;
            } else {
                sink_audio_format = get_suitable_output_format(aml_out, source_format, sink_capability);
            }
            optical_audio_format = sink_audio_format;
            /*if the sink device only support pcm, we check whether we can output dd or dts to spdif*/
            if (bd_config->spdif_independent && (!aml_audio_device_contains_out_arc(adev->cur_out_devices)) && adev->dual_spdif_support && !is_mpegh_format(source_format)) {
                if (sink_audio_format == AUDIO_FORMAT_PCM_16_BIT) {
                    if (is_dts_format(source_format)) {
                        optical_audio_format = MIN(source_format, AUDIO_FORMAT_DTS);
                    } else {
                        optical_audio_format = MIN(source_format, AUDIO_FORMAT_AC3);
                    }
                }
            }

            break;
        default:
            sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            optical_audio_format = sink_audio_format;
            break;
        }
        if (adev->enable_soundbar_mode) {
            sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            optical_audio_format = sink_audio_format;
            ALOGI("%s() enable_soundbar_mode %d sink_audio_format %#x optical_audio_format %#x",
                __FUNCTION__, adev->enable_soundbar_mode, sink_audio_format, optical_audio_format);
        }
    }
    /*when device is SPEAKER/HEADPHONE*/
    else {
        ALOGI("%s() SPEAKER/HEADPHONE case", __FUNCTION__);
        switch (adev->digital_audio_mode) {
        case AML_DIGITAL_AUDIO_MODE_PCM:
            sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            optical_audio_format = sink_audio_format;
            break;
        case AML_DIGITAL_AUDIO_MODE_DD:
            sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            optical_audio_format = AUDIO_FORMAT_AC3;
            if (dts_stream_active(adev)) {
                optical_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            }
            break;
        case AML_DIGITAL_AUDIO_MODE_AUTO:
            sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            optical_audio_format = (source_format != AUDIO_FORMAT_DTS && source_format != AUDIO_FORMAT_DTS_HD)
                                   ? MIN(source_format, AUDIO_FORMAT_AC3)
                                   : AUDIO_FORMAT_DTS;

            if (eDolbyMS12Lib == adev->dolby_lib_type && !is_dts_format(source_format)) {
                optical_audio_format = AUDIO_FORMAT_AC3;
            }

            optical_audio_format = reconfig_optical_audio_format(aml_out, optical_audio_format);
            break;
        case AML_DIGITAL_AUDIO_MODE_BYPASS:
           sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
           if (is_dts_format(source_format)) {
               optical_audio_format = MIN(source_format, AUDIO_FORMAT_DTS);
           } else {
               optical_audio_format = MIN(source_format, AUDIO_FORMAT_AC3);
           }
           break;
        default:
            sink_audio_format = AUDIO_FORMAT_PCM_16_BIT;
            optical_audio_format = sink_audio_format;
            break;
        }
    }
    if (adev->sink_format != sink_audio_format ||
        adev->optical_format != optical_audio_format) {
        adev->sink_format_changed = true;
        aml_out->sink_format_changed = true;
        if (eDolbyMS12Lib == adev->dolby_lib_type) {
            b_reset_encoder = 1;
        }
    }
    adev->sink_format = sink_audio_format;
    adev->optical_format = optical_audio_format;
    adev->sink_max_channels = get_sink_format_max_channels(adev, adev->sink_format);
    aml_out->last_optical_format = adev->optical_format;
    aml_out->last_sink_format = adev->sink_format;

    /* set the dual output format flag */
    if (adev->sink_format != adev->optical_format) {
        aml_out->dual_output_flag = true;
    } else {
        aml_out->dual_output_flag = false;
    }
    /*sink format/optical format is changed*/
    if (b_reset_encoder) {
        audiohal_send_msg_2_ms12(&adev->ms12, MS12_MESG_TYPE_RESET_MS12_ENCODER);
    }
    AM_LOGI("sink_format:%s(%#x) max channel:%d optical_format:%s(%#x) dual_output %d",
           audioFormat2Str(adev->sink_format), adev->sink_format, adev->sink_max_channels,
           audioFormat2Str(adev->optical_format), adev->optical_format, aml_out->dual_output_flag);
    return ;
}





bool is_dual_output_stream(struct audio_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    if (aml_out == NULL)
        return 0;

    return aml_out->dual_output_flag;
}






const char *write_func_strs[MIXER_WRITE_FUNC_MAX] = {
    "OUT_WRITE_NEW",
    "MIXER_AUX_BUFFER_WRITE_SM",
    "MIXER_MAIN_BUFFER_WRITE_SM",
    "MIXER_MMAP_BUFFER_WRITE_SM",
    "MIXER_AUX_BUFFER_WRITE",
    "MIXER_MAIN_BUFFER_WRITE",
    "MIXER_APP_BUFFER_WRITE",
    "PROCESS_BUFFER_WRITE,"
};

const char *write_func_to_str(enum stream_write_func func)
{
    return write_func_strs[func];
}

/*this should match with stream_status_t in audio_hw.h*/
const char *stream_status_2_string[STREAM_STATUS_MAX] = {
    "_STANDBY",
    "_HW_WRITING",
    "_MIXING",
    "_PAUSED"
};

void aml_stream_out_info_print(struct aml_stream_out *aml_out, uint64_t *frames, struct timespec *timestamp)
{
    struct aml_audio_device *adev = aml_out->dev;
    struct timespec *cur_timestamp = timestamp;

    uint64_t cur_info_time_in_ms = ((uint64_t)cur_timestamp->tv_sec * 1000 + (uint64_t)cur_timestamp->tv_nsec / 1000000);
    uint64_t last_info_timestamp_in_ms = ((uint64_t)aml_out->last_info_timestamp.tv_sec * 1000 + (uint64_t)aml_out->last_info_timestamp.tv_nsec / 1000000);

    int64_t time_gap = cur_info_time_in_ms - last_info_timestamp_in_ms;
    int64_t position_gap = (*frames - aml_out->last_frame_reported) / (aml_out->hal_rate / 1000);

    /* Print the audio stream out log if one of below conditions is true.
     *
     * 1. Print per 5 seconds.
     * 2. Time gap between last and current output system time exceeds threshold.
     * 3. The absolute value of jitter is over the threshold.
     * 4. Debug flag is enabled.
     */
    if (llabs(aml_out->jitter_ms) > JITTER_PRINT_THRESHOLD
        || cur_info_time_in_ms - aml_out->last_periodic_print_time_in_ms > 5000
        || adev->debug_flag > 1) {
        char *stream_type = audio_is_linear_pcm(aml_out->hal_format) ? "pcm" : "raw";
        char *sync_mode = aml_out->hw_sync_mode ? "tunnel" : "non tunnel";
        char *jitter_case = aml_out->jitter_ms >= 0 ?
            "Position gap is ahead of system time gap by" : "Position gap is behind system time gap by";

        ALOGI("%s: out:%p, stream_type:%s, sync_mode:%s, input_size:%"PRIu64" bytes\n"
                "%s: last_time:%"PRIu64" ms (sec:%ld, nsec:%ld), last_position:%"PRIu64" ms (%"PRIu64"), "
                "cur_time:%"PRIu64" ms (sec:%ld, nsec:%ld), cur_position:%"PRIu64" ms (%"PRIu64")\n"
                "%s: time_gap:%"PRId64" ms (thr:%d ms), position_gap:%"PRId64" ms, delay:%d ms, jitter: %s %"PRId64" ms (thr:%d ms)",
            __func__, aml_out, stream_type, sync_mode, aml_out->input_bytes_size,
            __func__, last_info_timestamp_in_ms, aml_out->last_info_timestamp.tv_sec,
            aml_out->last_info_timestamp.tv_nsec, aml_out->last_frame_reported / (aml_out->hal_rate / 1000), aml_out->last_frame_reported,
            cur_info_time_in_ms, cur_timestamp->tv_sec, cur_timestamp->tv_nsec, *frames / (aml_out->hal_rate / 1000), *frames,
            __func__, time_gap, INFO_TIME_PRINT_THRESHOLD, position_gap,
            aml_out->audio_delay / (aml_out->hal_rate / 1000), jitter_case, (int64_t)llabs(aml_out->jitter_ms), JITTER_PRINT_THRESHOLD);

        if (cur_info_time_in_ms - aml_out->last_periodic_print_time_in_ms > 5000) {
            aml_out->last_periodic_print_time_in_ms = cur_info_time_in_ms;
        }
    }

    aml_out->last_info_timestamp.tv_sec = cur_timestamp->tv_sec;
    aml_out->last_info_timestamp.tv_nsec = cur_timestamp->tv_nsec;

    return;
}


void aml_stream_out_dump(struct aml_stream_out *aml_out, int fd)
{
    if (aml_out) {
        dprintf(fd, "\t\t-usecase: %s\n", streamType2Str(aml_out->streamType));
        char strBuf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
        dprintf(fd, "\t\t-out device: %s\n", aml_audio_device_to_string(aml_out->out_device, strBuf));
        dprintf(fd, "\t\t-is tv source stream: %s\n", aml_out->is_tv_src_stream?"true":"false");
        dprintf(fd, "\t\t-stream status:%d %s\n", aml_out->stream_status, stream_status_2_string[aml_out->stream_status]);
        dprintf(fd, "\t\t-standby: %s\n", aml_out->standby?"true":"false");
        dprintf(fd, "\t\t-volume: %f\n", aml_out->volume_l);
        dprintf(fd, "\t\t-mute: %d\n", aml_out->is_decoder_muted);

        uint64_t frames;
        struct timespec timestamp;
        aml_out->stream.get_presentation_position((const struct audio_stream_out *)aml_out, &frames, &timestamp);
        dprintf(fd, "\t\t-presentation_position:%" PRIu64 "    | sec:%ld  nsec:%ld\n", frames, timestamp.tv_sec, timestamp.tv_nsec);
    }
}

void aml_adev_stream_out_dump(struct aml_audio_device *aml_dev, int fd) {
    dprintf(fd, "\n-------------[AML_HAL] aml TV out stream -------------------------\n");
    dprintf(fd, "[AML_HAL]    streamCount: %#x\n", aml_dev->streamCount);
    dprintf(fd, "[AML_HAL]    stream outs:\n");
    for (int i = 0; i < STREAM_TYPE_MAX ; i++) {
        struct aml_stream_out *aml_out = aml_dev->active_outputs[i];
        if (aml_out && aml_out->is_tv_src_stream) {
            dprintf(fd, "\tout: %d, pointer: %p\n", i, aml_out);
            aml_stream_out_dump(aml_out, fd);
        }
    }
}

int aml_dev_dump_latency(struct aml_audio_device *aml_dev, int fd)
{
    struct aml_stream_in *in = aml_dev->active_input;
    struct aml_audio_patch *patch = get_dev_patch(aml_dev);

    dprintf(fd, "\n-------------[AML_HAL] audio patch Latency-----------------------\n");

    if (patch && patch->patch_src != SRC_DTV) {
        aml_dev_sample_audio_path_latency(aml_dev, patch, NULL);
        dprintf(fd, "[AML_HAL]      audio patch latency         : %6d ms\n", patch->audio_latency.ringbuffer_latency);
        dprintf(fd, "[AML_HAL]      audio spk tuning latency    : %6d ms\n", patch->audio_latency.user_tune_latency);
        dprintf(fd, "[AML_HAL]      audio submixer buffer latency  : %6d ms\n", patch->audio_latency.smringbuffer_latency);
        dprintf(fd, "[AML_HAL]      MS12 buffer latency         : %6d ms\n", patch->audio_latency.ms12_latency);
        dprintf(fd, "[AML_HAL]      alsa out hw i2s latency     : %6d ms\n", patch->audio_latency.alsa_i2s_out_latency);
        dprintf(fd, "[AML_HAL]      alsa out hw spdif latency   : %6d ms\n", patch->audio_latency.alsa_spdif_out_latency);
        dprintf(fd, "[AML_HAL]      out path total latency      : %6d ms\n", patch->audio_latency.out_path_latency);
        dprintf(fd, "[AML_HAL]      alsa in hw latency          : %6d ms\n\n", patch->audio_latency.alsa_in_latency);
        dprintf(fd, "[AML_HAL]      audio total latency         : %6d ms\n", patch->audio_latency.total_latency);

        int v_ltcy = aml_dev_sample_video_path_latency(patch);
        int max_v_ltcy = aml_mixer_ctrl_get_int(&aml_dev->alsa_mixer, AML_MIXER_ID_TVIN_VIDEO_MAX_DELAY);
        int min_v_ltcy = aml_mixer_ctrl_get_int(&aml_dev->alsa_mixer, AML_MIXER_ID_TVIN_VIDEO_MIN_DELAY);
        int av_diff =patch->audio_latency.total_latency - v_ltcy;
        dprintf(fd, "[AML_HAL]      video path total latency    : %6d ms\n", v_ltcy);
        dprintf(fd, "[AML_HAL]      Audio - Video               : %6d ms\n", av_diff);
        dprintf(fd, "[AML_HAL]      video path min latency      : %6d ms\n", min_v_ltcy);
        dprintf(fd, "[AML_HAL]      video path max latency      : %6d ms\n", max_v_ltcy);

        picture_mode_t mode = get_dev_pic_mode(aml_dev);
        dprintf(fd, "[AML_HAL]      Device picture mode         :  %s \n", mode == PQ_GAME ? "Game Mode":"Standard Mode");
    }
    return 0;
}

void aml_alsa_device_status_dump(struct aml_audio_device* aml_dev, int fd)
{
    dprintf(fd, "\n-------------[AML_HAL]  ALSA devices status ---------------------\n");
    bool stream_using = false;
    /* StreamOut using alsa devices list */
    for (int i = 0; i < ALSA_DEVICE_CNT; i++) {
        pthread_mutex_lock(&aml_dev->lock);
        pthread_mutex_lock(&aml_dev->alsa_pcm_lock);
        struct pcm *pcm_1 = aml_dev->pcm_handle[i];
        void *alsa_handle = aml_dev->alsa_handle[i];
        if (!pcm_1 && !alsa_handle) {
            pthread_mutex_unlock(&aml_dev->alsa_pcm_lock);
            pthread_mutex_unlock(&aml_dev->lock);
            continue;
        }

        if (!stream_using) {
            dprintf(fd, "  [AML_HAL] StreamOut using PCM list:\n");
            stream_using = true;
        }

        if (pcm_1) {
            aml_alsa_pcm_info_dump(pcm_1, fd);
        }

        if (alsa_handle) {
            struct pcm* pcm_2 = (struct pcm*) get_internal_pcm(alsa_handle);
            aml_alsa_pcm_info_dump(pcm_2, fd);
        }
        pthread_mutex_unlock(&aml_dev->alsa_pcm_lock);
        pthread_mutex_unlock(&aml_dev->lock);
    }
    if (!stream_using) {
        dprintf(fd, "  [AML_HAL] StreamOut using PCM list: None!\n");
    }

    /* Mixer outport using alsa devices list */
    dprintf(fd, "  [AML_HAL] mixer using PCM list:\n");
    mixer_using_alsa_device_dump(fd, aml_dev);

    /* StreamIn using alsa devices list */
    pthread_mutex_lock(&aml_dev->lock);
    stream_using = false;
    if (aml_dev->active_input) {
        struct pcm *pcm = aml_dev->active_input->pcm;
        if (pcm) {
            stream_using = true;
            dprintf(fd, "  [AML_HAL] StreamIn using PCM list:\n");
            aml_alsa_pcm_info_dump(pcm, fd);
        }
    }
    if (!stream_using) {
       dprintf(fd, "  [AML_HAL] StreamIn using PCM list: None!\n");
    }
    pthread_mutex_unlock(&aml_dev->lock);
}

void aml_decoder_info_dump(struct aml_audio_device *adev, int fd)
{
    dprintf(fd, "\n-------------[AML_HAL] licence decoder --------------------------\n");
    dprintf(fd, "[AML_HAL]    dolby_lib: %d\n", adev->dolby_lib_type);
    dprintf(fd, "[AML_HAL]    build ms12 version: %d (0:NULL, 2:MS12_DEV_VERSION_V242, 3:MS12_DEV_VERSION_V282)\n", adev->dev_ms12_version);
    dprintf(fd, "[AML_HAL]    dts_lib: %d\n", adev->dts_lib_type);
    dprintf(fd, "[AML_HAL]    MS12 library size:\n");
    dprintf(fd, "             \t-V2 Encrypted: %d\n", get_file_size("/oem/lib/ms12/libdolbyms12.so"));
    dprintf(fd, "             \t-V2 Decrypted: %d\n", get_file_size("/odm/lib/ms12/libdolbyms12.so"));
    dprintf(fd, "             \t-V1 Encrypted: %d\n", get_file_size("/oem/lib/libdolbyms12.so"));
    dprintf(fd, "             \t-V1 Decrypted: %d\n", get_file_size("/odm/lib/libdolbyms12.so"));
    dprintf(fd, "[AML_HAL]    DDP library size:\n");
    dprintf(fd, "             \t-lib32: %d\n", get_file_size("/odm/lib/libHwAudio_dcvdec.so"));
    dprintf(fd, "             \t-lib64: %d\n", get_file_size("/odm/lib64/libHwAudio_dcvdec.so"));
    dprintf(fd, "[AML_HAL]    DTS library size:\n");
    dprintf(fd, "             \t-lib32: %d\n", get_file_size("/odm/lib/libHwAudio_dtshd.so"));
    dprintf(fd, "             \t-lib64: %d\n", get_file_size("/odm/lib64/libHwAudio_dtshd.so"));
}

int aml_dev_dump_edid_info(struct aml_audio_device *aml_dev, int fd)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(aml_dev);
    char *edid_string = mgr->license_based_EDID_array;
    char EDID_audio_array[EDID_ARRAY_MAX_LEN] = {0};
    int ret = -1;

    memcpy(EDID_audio_array, edid_string, EDID_ARRAY_MAX_LEN);

    dprintf(fd, "\n-------------[AML_HAL] hdmirx edid info-----------------------\n");
    dprintf(fd, "\n Default edid array : ");

    for (int i = 0; i < (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE); i++) {
        dprintf(fd, "%02x  ", EDID_audio_array[i + TLV_HEADER_SIZE]);
    }
    dprintf(fd, "\n");

    memset(EDID_audio_array, 0, EDID_ARRAY_MAX_LEN);
    ret = aml_mixer_ctrl_get_array(&aml_dev->alsa_mixer, AML_MIXER_ID_HDMIIN_AUDIO_EDID,
        EDID_audio_array, EDID_ARRAY_MAX_LEN);

    dprintf(fd, "\n Current edid array : ");

    for (int i = 0; i < (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE); i++) {
        dprintf(fd, "%02x  ", EDID_audio_array[i + TLV_HEADER_SIZE]);
    }
    dprintf(fd, "\n");

    return 0;
}

static void print_enum(struct mixer_ctl *ctl, int fd)
{
    unsigned int num_enums;
    unsigned int i;
    unsigned int value;
    const char *string;

    num_enums = mixer_ctl_get_num_enums(ctl);
    value = mixer_ctl_get_value(ctl, 0);

    for (i = 0; i < num_enums; i++) {
        string = mixer_ctl_get_enum_string(ctl, i);
        dprintf(fd, "%s%s, ", value == i ? "> " : "", string);
    }
}

static void print_control_values(struct mixer_ctl *control, int fd)
{
    enum mixer_ctl_type type;
    unsigned int num_values;
    unsigned int i;
    int min, max;
    int ret;
    char *buf = NULL;

    type = mixer_ctl_get_type(control);
    num_values = mixer_ctl_get_num_values(control);

    if ((type == MIXER_CTL_TYPE_BYTE) && (num_values > 0)) {
        buf = calloc(1, num_values);
        if (buf == NULL) {
            ALOGE("Failed to alloc mem for bytes %u", num_values);
            return;
        }

        ret = mixer_ctl_get_array(control, buf, num_values);
        if (ret < 0) {
            ALOGE("Failed to mixer_ctl_get_array");
            free(buf);
            return;
        }
    }

    for (i = 0; i < num_values; i++) {
        switch (type)
        {
        case MIXER_CTL_TYPE_INT:
            dprintf(fd,"%d", mixer_ctl_get_value(control, i));
            break;
        case MIXER_CTL_TYPE_BOOL:
            dprintf(fd,"%s", mixer_ctl_get_value(control, i) ? "On" : "Off");
            break;
        case MIXER_CTL_TYPE_ENUM:
            print_enum(control, fd);
            break;
        case MIXER_CTL_TYPE_BYTE:
            dprintf(fd,"%02hhx", buf[i]);
            break;
        default:
            dprintf(fd,"unknown");
            break;
        };
        if ((i + 1) < num_values) {
           dprintf(fd, ", ");
        }
    }

    if (type == MIXER_CTL_TYPE_INT) {
        min = mixer_ctl_get_range_min(control);
        max = mixer_ctl_get_range_max(control);
        dprintf(fd, " (range %d->%d)", min, max);
    }

    free(buf);
}

void aml_alsa_mixer_status_dump(struct aml_audio_device *adev, int fd)
{
    dprintf(fd, "\n-------------[AML_HAL] ALSA mixer status ------------------------\n");

    struct mixer_ctl *ctl;
    const char *name, *type;
    unsigned int num_ctls, num_values;
    unsigned int i;
    struct aml_mixer_handle *aml_mixer = &adev->alsa_mixer;

    if (!aml_mixer->pMixer) {
        ALOGW("%s() Warning! mixer = NULL!, return!", __func__);
        return;
    }

    num_ctls = mixer_get_num_ctls(aml_mixer->pMixer);

    dprintf(fd,"Number of controls: %u\n", num_ctls);

    dprintf(fd,"ctl\ttype\tnum\t%-40svalue\n", "name");

    for (i = 0; i < num_ctls; i++) {
        ctl = mixer_get_ctl(aml_mixer->pMixer, i);  //ask one mixer_ctrl

        name = mixer_ctl_get_name(ctl);
        type = mixer_ctl_get_type_string(ctl);
        num_values = mixer_ctl_get_num_values(ctl);
        dprintf(fd, "%u\t%s\t%u\t%-40s", i, type, num_values, name);

        pthread_mutex_lock(&aml_mixer->lock);
        print_control_values(ctl, fd);
        pthread_mutex_unlock(&aml_mixer->lock);
        dprintf(fd, "\n");
    }
}


bool is_use_spdifb(struct aml_stream_out *out) {
    struct aml_audio_device *adev = out->dev;
    /*this patch is for DCV DDP noise.
    **DCV have two kinds of mode, DCV decoder and passthrough.
    **the dolby_decode_enable is 0 when DCV passthrough.
    **so here should remove the dolby_decode_enable judgment.
    */
    if (eDolbyDcvLib == adev->dolby_lib_type /*&& adev->dolby_decode_enable*/ &&
        (out->hal_format == AUDIO_FORMAT_E_AC3 || out->hal_internal_format == AUDIO_FORMAT_E_AC3 ||
        (out->need_convert && out->hal_internal_format == AUDIO_FORMAT_AC3))) {
        /*dual spdif we need convert
          or non dual spdif, we need check audio setting and optical format*/
        if (adev->dual_spdif_support) {
            out->dual_spdif = true;
        }
        if (out->dual_spdif && ((adev->digital_audio_mode == AML_DIGITAL_AUDIO_MODE_AUTO) &&
            adev->sink_format == AUDIO_FORMAT_E_AC3) &&
            out->hal_rate != 32000) {
            return true;
        }
    }

    return false;
}

bool is_dolby_ms12_support_compression_format(audio_format_t format)
{

#ifdef MS12_V24_ENABLE
    if (format == AUDIO_FORMAT_HE_AAC_V1 ||
        format == AUDIO_FORMAT_HE_AAC_V2 ||
        format == AUDIO_FORMAT_AAC ||
        format == AUDIO_FORMAT_AAC_LATM)  {
        if (property_get_bool("ro.vendor.audio.use.ms12heaac", true)) {
            return true;
        }
    }
#endif

    return (format == AUDIO_FORMAT_AC3 ||
            format == AUDIO_FORMAT_E_AC3 ||
            format == AUDIO_FORMAT_E_AC3_JOC ||
            format == AUDIO_FORMAT_DOLBY_TRUEHD ||
            format == AUDIO_FORMAT_AC4 ||
            format == AUDIO_FORMAT_MAT);
}

bool is_dolby_ddp_support_compression_format(audio_format_t format)
{
    return (format == AUDIO_FORMAT_AC3 ||
            format == AUDIO_FORMAT_E_AC3 ||
            format == AUDIO_FORMAT_E_AC3_JOC);
}

bool is_direct_stream_and_pcm_format(struct aml_stream_out *out)
{
    return audio_is_linear_pcm(out->hal_internal_format) && (out->flags & AUDIO_OUTPUT_FLAG_DIRECT);
}

bool is_mmap_stream_and_pcm_format(struct aml_stream_out *out)
{
    return audio_is_linear_pcm(out->hal_internal_format) && (out->flags & AUDIO_OUTPUT_FLAG_MMAP_NOIRQ);
}

void get_audio_indicator(struct aml_audio_device *dev, char *temp_buf) {
    struct aml_audio_device *adev = (struct aml_audio_device *) dev;

    if (adev->audio_hal_info.update_type == TYPE_PCM)
        sprintf (temp_buf, "audioindicator=");
    else if (adev->audio_hal_info.update_type == TYPE_DTS_EXPRESS)
        sprintf (temp_buf, "audioindicator=DTS EXPRESS");
    else if (adev->audio_hal_info.update_type == TYPE_AC3)
        sprintf (temp_buf, "audioindicator=Dolby AC3");
    else if (adev->audio_hal_info.update_type == TYPE_EAC3)
        sprintf (temp_buf, "audioindicator=Dolby EAC3");
    else if (adev->audio_hal_info.update_type == TYPE_AC4)
        sprintf (temp_buf, "audioindicator=Dolby AC4");
    else if (adev->audio_hal_info.update_type == TYPE_MAT)
        sprintf (temp_buf, "audioindicator=Dolby MAT");
    else if (adev->audio_hal_info.update_type == TYPE_TRUE_HD)
        sprintf (temp_buf, "audioindicator=Dolby THD");
    else if (adev->audio_hal_info.update_type == TYPE_DDP_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby EAC3,Dolby Atmos");
    else if (adev->audio_hal_info.update_type == TYPE_TRUE_HD_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby THD,Dolby Atmos");
    else if (adev->audio_hal_info.update_type == TYPE_MAT_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby MAT,Dolby Atmos");
    else if (adev->audio_hal_info.update_type == TYPE_AC4_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby AC4,Dolby Atmos");
    else if (adev->audio_hal_info.update_type == TYPE_DTS)
        sprintf (temp_buf, "audioindicator=DTS");
    else if (adev->audio_hal_info.update_type == TYPE_DTS_HD_MA)
        sprintf (temp_buf, "audioindicator=DTS HD");
    else if (adev->audio_hal_info.update_type == TYPE_DDP_ATMOS_PROMPT_ON_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby EAC3");
    else if (adev->audio_hal_info.update_type == TYPE_TRUE_HD_ATMOS_PROMPT_ON_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby THD");
    else if (adev->audio_hal_info.update_type == TYPE_MAT_ATMOS_PROMPT_ON_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby MAT");
    else if (adev->audio_hal_info.update_type == TYPE_AC4_ATMOS_PROMPT_ON_ATMOS)
        sprintf (temp_buf, "audioindicator=Dolby AC4");
    else if (adev->audio_hal_info.update_type == TYPE_HEAAC)
        sprintf (temp_buf, "audioindicator=HEAAC");
    else if (adev->audio_hal_info.update_type == TYPE_AAC)
        sprintf (temp_buf, "audioindicator=AAC");

    if (!adev->is_chip_support_dlb) {
        //TXHD2 case, only add ddp-passthrough lib inside the chip
        sprintf (temp_buf, "-CHIP NOT SUPPORTED DOLBY");
    }
    if (!adev->is_chip_support_dts) {
        //only add dts-passthrough lib inside the chip
        sprintf (temp_buf, "-CHIP NOT SUPPORTED DTS");
    }

    ALOGI("%s(), [%s]", __func__, temp_buf);
}

static int update_audio_hal_info(struct aml_audio_device *adev, audio_format_t format, int atmos_flag)
{
    struct dolby_ms12_desc *ms12 = &(adev->ms12);
    int update_type = get_codec_type(format);
    int update_threshold = DOLBY_FMT_UPDATE_THRESHOLD;
    int cur_aml_dap_surround_virtualizer = 0;
#ifndef AUDIO_HAL_DISABLE_MS12
    cur_aml_dap_surround_virtualizer = dolby_ms12_get_dap_surround_virtualizer();
#endif
    bool is_headphone_x = 0;
    bool is_dtsx_t1cc = 0;
    bool is_dolby_atmos_off = 0;
    struct aml_stream_out * stream = NULL;

    if (is_dolby_ms12_support_compression_format(format)) {
        update_threshold = DOLBY_FMT_UPDATE_THRESHOLD;
        if (format == AUDIO_FORMAT_AC4) {
            for (int i = 0 ; i < STREAM_TYPE_MAX; i++) {
                stream = adev->active_outputs[i];
                if (stream && stream->is_ms12_main_decoder && (!is_tv_stream_out(stream)))
                    update_threshold = DOLBY_AC4_FMT_UPDATE_THRESHOLD;
            }
        }
    } else if (is_dts_format(format)) {
        update_threshold = DTS_FMT_UPDATE_THRESHOLD;
    }

    /* avoid the value out-of-bounds */
    if (adev->audio_hal_info.update_cnt < FMT_UPDATE_THRESHOLD_MAX) {
        adev->audio_hal_info.update_cnt++;
    }

    /* Check whether the update_type is stable or not as bellow. */
    bool is_virt_updated_off_vs_on_auto = (!!adev->audio_hal_info.aml_dap_surround_virtualizer != !!cur_aml_dap_surround_virtualizer);
    bool is_virt_updated_for_aml_atmos = (atmos_flag && is_virt_updated_off_vs_on_auto);

    if ((format != adev->audio_hal_info.format) ||
        (atmos_flag != adev->audio_hal_info.is_dolby_atmos) ||
        is_virt_updated_for_aml_atmos) {
        adev->audio_hal_info.update_cnt = 0;
    }

    /* @audio_format_t does not include dts_express.
     * So we get the format(dts_express especially) from the decoder(@dts_hd.stream_type).
     * @dts_hd.stream_type is updated after decoding at least one frame.
     */
    if (is_dts_format(format)) {
        if (adev->dts_lib_type == eDTSXLib) {
            if (adev->dts_x.stream_type <= 0 /*TYPE_PCM*/) {
                adev->audio_hal_info.update_cnt = 0;
            }
            update_type = adev->dts_x.stream_type;
        } else {
            if (adev->dts_hd.stream_type <= 0 /*TYPE_PCM*/) {
                adev->audio_hal_info.update_cnt = 0;
            }
            update_type = adev->dts_hd.stream_type;
        }

        if (update_type != adev->audio_hal_info.update_type) {
            adev->audio_hal_info.update_cnt = 0;
        }
    }

    if (get_ms12_config_level(adev) != MS12_CONFIG_Z) {
        is_dolby_atmos_off = 1;
    } else {
        is_dolby_atmos_off = (MS12_DAP_SPEAKER_VIRTUALIZER_OFF == cur_aml_dap_surround_virtualizer);
    }

    if (atmos_flag == 1) {
        if (format == AUDIO_FORMAT_E_AC3)
            update_type = (is_dolby_atmos_off) ? TYPE_DDP_ATMOS_PROMPT_ON_ATMOS : TYPE_DDP_ATMOS;
        else if (format == AUDIO_FORMAT_DOLBY_TRUEHD)
            update_type = (is_dolby_atmos_off) ? TYPE_TRUE_HD_ATMOS_PROMPT_ON_ATMOS : TYPE_TRUE_HD_ATMOS;
        else if (format == AUDIO_FORMAT_MAT)
            update_type = (is_dolby_atmos_off) ? TYPE_MAT_ATMOS_PROMPT_ON_ATMOS : TYPE_MAT_ATMOS;
        else if (format == AUDIO_FORMAT_AC4)
            update_type = (is_dolby_atmos_off) ? TYPE_AC4_ATMOS_PROMPT_ON_ATMOS : TYPE_AC4_ATMOS;
    }

    ALOGV("%s() update_cnt %d format %#x vs hal_internal_format %#x  atmos_flag %d vs is_dolby_atmos %d update_type %d\n",
        __FUNCTION__, adev->audio_hal_info.update_cnt, format, adev->audio_hal_info.format,
        atmos_flag, adev->audio_hal_info.is_dolby_atmos, update_type);

    if ((atmos_flag == 1) && (is_dolby_atmos_off == 0)) {
        adev->atmos_indicator_status = true;
    } else {
        adev->atmos_indicator_status = false;
    }

    adev->audio_hal_info.format = format;
    adev->audio_hal_info.is_dolby_atmos = atmos_flag;
    adev->audio_hal_info.update_type = update_type;
    adev->audio_hal_info.aml_dap_surround_virtualizer = cur_aml_dap_surround_virtualizer;

    if (adev->audio_hal_info.update_cnt == update_threshold) {
        if (adev->dts_lib_type == eDTSXLib) {
            is_headphone_x = adev->dts_x.is_headphone_x;
            is_dtsx_t1cc = adev->dts_x.is_t1cc;
        } else {
            is_headphone_x = adev->dts_hd.is_headphone_x;
            is_dtsx_t1cc = 0;
        }

        if (is_dts_format(format) && is_headphone_x) {
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AUDIO_HAL_FORMAT, TYPE_DTS_HP);
        }
        aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AUDIO_HAL_FORMAT, update_type);
        ALOGI("%s() audio hal format change to %x, atmos flag = %d, is_dolby_atmos = %d, dts_hp_x = %d, dtsx_t1cc = %d, update_type = %d is_dolby_atmos_off = %d virtual_bass_enable %d\n",
            __FUNCTION__, adev->audio_hal_info.format, adev->audio_hal_info.is_dolby_atmos, adev->ms12.focus_is_dolby_atmos,
            is_headphone_x, is_dtsx_t1cc, adev->audio_hal_info.update_type, is_dolby_atmos_off, get_ms12_dap_virtual_bass_enable());

        char str1Buf[AML_MAX_AUDIO_DEVICE_STR_COUNT] = {};
        ALOGI("%s() cur_out_devices %s, dap_bypass_enable = %d, is_ms12_tuning_dat = %d, dolby_ms12_enable = %d, output_config = %#x\n",
            __FUNCTION__, aml_audio_device_to_string(adev->cur_out_devices, str1Buf), adev->ms12.dap_bypass_enable,
            adev->is_ms12_tuning_dat, ms12->dolby_ms12_enable, ms12->output_config);

        /* This dolby audio infor is required by the info bar. */
        /* if (eDolbyMS12Lib == adev->dolby_lib_type && adev->enable_soundbar_mode && ((update_type >= TYPE_AC3) && (update_type <=TYPE_MAT))) {
            ALOGD("%s() MS12 inside, enable_soundbar_mode %d, update_type = %d, DONOT popup the Dolby Audio in Config Z device!\n",
                __FUNCTION__, adev->enable_soundbar_mode, update_type);
            return 0;
        }*/

        if (!adev->is_chip_support_dlb && is_dolby_ms12_support_compression_format(format)) {
            ALOGI("%s() is_chip_support_dlb %d  dolby support format %#x ", __func__, adev->is_chip_support_dlb, format);
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AUDIO_HAL_FORMAT, TYPE_NOT_SUPPORT);
            return 0;
        }

        if (!adev->is_chip_support_dts && is_dts_format(format)) {
            ALOGI("%s() is_chip_support_dts %d  dts support format %#x ", __func__, adev->is_chip_support_dts, format);
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AUDIO_HAL_FORMAT, TYPE_NOT_SUPPORT);
            return 0;
        }

        aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AUDIO_HAL_FORMAT, update_type);
    }

    return 0;
}

void update_audio_format(struct aml_audio_device *adev, audio_format_t format)
{
    if (adev->surround_format_set_time_ms > 0) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        int64_t current_time_ms = ts.tv_sec * 1000 + ts.tv_nsec / 1000000;

        if (current_time_ms >= adev->surround_format_set_time_ms &&
           (current_time_ms - adev->surround_format_set_time_ms) <= 3000) {
            return;
        } else {
            ALOGI("update_audio_format: set surround_format_set_time_ms 0 ");
            adev->surround_format_set_time_ms = 0;
        }
    }

    int atmos_flag = 0;
    int update_type = TYPE_PCM;
    bool is_dolby_active = dolby_stream_active(adev);
    bool is_dolby_format = is_dolby_ms12_support_compression_format(format);
    bool is_dts_active = dts_stream_active(adev);
    bool is_dolby_atmos = 0;

    if (adev->ms12.focus_is_dolby_atmos) {
        is_dolby_atmos = 1;
    }
    /*
     *for dolby & pcm case or dolby case
     *to update the dolby stream's format
     */
    if (is_dolby_active && is_dolby_format) {
        if (eDolbyMS12Lib == adev->dolby_lib_type) {
            atmos_flag = is_dolby_atmos;
        }

#ifdef MS12_V24_ENABLE
        /* when ms12 is config x or y, or DAP is not in audio postprocessing, there is no ATMOS Experience */
        if ((get_ms12_config_level(adev) != MS12_CONFIG_Z) || (is_audio_postprocessing_add_dolbyms12_dap(adev) == 0)) {
            atmos_flag = 0;
        }
#else
        atmos_flag = 0; /* Todo: MS12 V1, how to indicate the Dolby ATMOS? */
#endif

        update_audio_hal_info(adev, format, atmos_flag);
    }
    /*
     *to update the audio format for other cases
     *DTS-format / DTS format & Mixer-PCM
     *only Mixer-PCM
     */
    else if (!is_dolby_active && !is_dolby_format) {

        /* if there is DTS/DTS alive, only update DTS/DTS-HD */
        if (is_dts_active) {
            if (is_dts_format(format)) {
                update_audio_hal_info(adev, format, false);
            }
            /*else case is PCM format, will ignore that PCM*/
        }

        /* there is none-dolby or none-dts alive, then update PCM format*/
        if (!is_dts_active) {
            update_audio_hal_info(adev, format, false);
        }
    }
    /*
     * **Dolby stream is active, and get the Mixer-PCM case steam format,
     * **we should ignore this Mixer-PCM update request.
     * else if (is_dolby_active && !is_dolby_format) {
     * }
     * **If Dolby steam is not active, the available format is LPCM or DTS
     * **The following case do not exit at all **
     //else //(!is_dolby_active && is_dolby_format) {
     * }
     */
}

int update_sink_format_after_hotplug(struct aml_audio_device *adev)
{
    struct audio_stream_out *stream = NULL;
    /* raw stream is at high priority */
    if (adev->active_outputs[STREAM_RAW_DIRECT]) {
        stream = (struct audio_stream_out *)adev->active_outputs[STREAM_RAW_DIRECT];
    }
    else if (adev->active_outputs[STREAM_RAW_HWSYNC]) {
        stream = (struct audio_stream_out *)adev->active_outputs[STREAM_RAW_HWSYNC];
    }
    /* pcm direct/hwsync stream is at medium priority */
    else if (adev->active_outputs[STREAM_PCM_HWSYNC]) {
        stream = (struct audio_stream_out *)adev->active_outputs[STREAM_PCM_HWSYNC];
    }
    else if (adev->active_outputs[STREAM_PCM_DIRECT]) {
        stream = (struct audio_stream_out *)adev->active_outputs[STREAM_PCM_DIRECT];
    }
    /* pcm stream from mixer is at lower priority */
    else if (adev->active_outputs[STREAM_PCM_NORMAL]){
        stream = (struct audio_stream_out *)adev->active_outputs[STREAM_PCM_NORMAL];
    } else if (adev->active_outputs[STREAM_PCM_MMAP]){
        stream = (struct audio_stream_out *)adev->active_outputs[STREAM_PCM_MMAP];
    }


    if (stream) {
        ALOGD("%s() active stream %p\n", __FUNCTION__, stream);
        get_sink_format(stream);
    }
    else {
        if (adev->ms12_out && continuous_mode(adev)) {
            ALOGD("%s() active stream is ms12_out %p\n", __FUNCTION__, adev->ms12_out);
            get_sink_format((struct audio_stream_out *)adev->ms12_out);
        }
        else {
            ALOGD("%s() active stream %p ms12_out %p\n", __FUNCTION__, stream, adev->ms12_out);
        }
    }
    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        audiohal_send_msg_2_ms12(&adev->ms12, MS12_MESG_TYPE_RESET_MS12_ENCODER);
    }

    return 0;
}

bool is_dtv_stream_out(struct audio_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    aml_audio_buffer_info_t *pBuffer = (aml_audio_buffer_info_t *)aml_out->audio_buffer;
    aml_audio_buffer_t *audioBuffer = NULL;
    if (pBuffer) {
        audioBuffer = pBuffer->inBuffer;
    }
    if (audioBuffer) {
        return aml_out->is_dtv_src_stream && audioBuffer->isDtv;
    }
    return false;
}

bool is_tv_stream_out(struct aml_stream_out *aml_out)
{
   bool is_tv_source = aml_out->is_tv_src_stream || aml_out->is_dtv_src_stream;
   return is_tv_source;
}

int set_stream_out_mute(struct aml_stream_out *aml_out, bool mute_flag)
{
    struct aml_audio_device *adev = aml_out->dev;
    ALOGI("%s mute %d",__FUNCTION__, mute_flag);
    if (aml_out->inputPortID == -1) {
        ALOGI("inputPort has not been inited");
        return -1;
    }
    return mixer_set_inport_mute(adev->mixerData, aml_out->inputPortID, mute_flag);
}

uint32_t tv_in_write(struct audio_stream_out *stream, struct aml_audio_patch *patch, const void* buffer, size_t bytes)
{
    R_CHECK_POINTER_LEGAL(bytes, stream, "");
    R_CHECK_POINTER_LEGAL(bytes, buffer, "");
    struct aml_stream_out *out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = out->dev;

    R_CHECK_POINTER_LEGAL(bytes, patch, "");
    if (bytes == 0 || patch->tvin_buffer_inited != 1) {
        return bytes;
    }

    uint32_t bytes_written = 0;
    uint32_t wr_size = bytes;
    uint32_t full_count = 0;
    while (bytes_written < bytes) {
        uint32_t sent = ring_buffer_write(&patch->tvin_ringbuffer, (uint8_t *)buffer + bytes_written, bytes - bytes_written, UNCOVER_WRITE);
        AM_LOGV("need_write:%zu, actual sent:%d, bytes:%zu", (bytes - bytes_written), sent, bytes);
        bytes_written += sent;
        if (bytes_written == bytes) {
            if (adev->debug_flag) {
                AM_LOGD("write finished, bytes:%zu, timeout:%d ms", bytes, 5 * full_count);
            }
            return bytes;
        }
        full_count++;
        if (full_count >= 20) {
            AM_LOGW("write data timeout 100ms, need write:%zu, bytes_written:%d, reset buffer", bytes, bytes_written);
            ring_buffer_reset(&patch->tvin_ringbuffer);
            return bytes_written;
        }
        usleep(5000);
    }
    return bytes;
}

void aml_data_write_for_dev_to_mix(struct audio_stream_out *stream, const void* buffer, size_t bytes)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_audio_patch *patch = NULL;
    bool use_patch_lock = false;

    /* The flag "is_ms12_stream" indicates that the stream is created and driven by ms12 continuous thread. */
    /* This stream is not real Android stream. It is one dummy stream. If it is dummy stream, it will use*/
    /* mutex lock to avoid dereference null pointer of variable "patch" for both ms12 continuous thread and TV */
    /* output thread.*/
    if (aml_out->is_ms12_stream) {
        use_patch_lock = true;
    } else {
    /* If it is real Android stream, it will dereference pointer base on corresponding TV stream.*/
        if (is_tv_stream_out(aml_out)) {
            use_patch_lock = false;
            if (aml_out->is_tv_src_stream)
                patch = aml_out->tv_param.patch;
            else if (aml_out->is_dtv_src_stream)
                patch = get_dev_patch(adev);
        } else {
            return;
        }
    }

    if (is_release_dev2mix_patch(adev)) {
        memset((char *)buffer, 0, bytes);
        return;
    }

    acquire_dev_patch_lock_l(adev, use_patch_lock);
    if (use_patch_lock)
        patch = get_dev_patch(adev);
    if (!patch) {
        release_dev_patch_lock_l(adev, use_patch_lock);
        return;
    }

    if (patch && (patch->need_do_avsync == true) && (patch->input_signal_stable == false) &&
        (aml_audio_device_get_one_bt_device(adev->out_device) != AUDIO_DEVICE_NONE ||
        aml_audio_device_contains_out_usb(adev->out_device)) &&
        ((adev->in_device & AUDIO_DEVICE_IN_HDMI) || (adev->in_device & AUDIO_DEVICE_IN_LINE))) {
    } else {
        tv_in_write(stream, patch, buffer, bytes);
        memset((char *)buffer, 0, bytes);
    }
    release_dev_patch_lock_l(adev, use_patch_lock);
}

uint32_t tv_in_read(struct audio_stream_in *stream, void* buffer, size_t bytes)
{
    R_CHECK_POINTER_LEGAL(bytes, stream, "");
    R_CHECK_POINTER_LEGAL(bytes, buffer, "");
    struct aml_stream_in *in = (struct aml_stream_in *)stream;
    struct aml_audio_device *adev = in->dev;
    struct aml_audio_patch *patch = get_dev_patch(adev);
    R_CHECK_POINTER_LEGAL(bytes, patch, "");
    if (bytes == 0 || patch->tvin_buffer_inited != 1) {
        memset(buffer, 0, bytes);
        return bytes;
    }

    uint32_t read_bytes = 0;
    uint32_t nodata_count = 0;
    while (read_bytes < bytes) {
        uint32_t ret = ring_buffer_read(&patch->tvin_ringbuffer, (uint8_t *)buffer + read_bytes, bytes - read_bytes);
        AM_LOGV("need_write:%zu, actual sent:%d, bytes:%zu", (bytes - read_bytes), ret, bytes);
        read_bytes += ret;
        if (read_bytes == bytes) {
            if (adev->debug_flag) {
                int available = get_buffer_read_space(&patch->tvin_ringbuffer);
                AM_LOGD("read finished, bytes:%zu, timeout:%d ms, available:%d", bytes, 5 * nodata_count, available);
            }
            return bytes;
        }
        nodata_count++;
        if (nodata_count >= 20) {
            AM_LOGW("read data timeout 100ms, need:%zu, read_bytes:%d", bytes, read_bytes);
            memset(buffer, 0, bytes);
            return bytes;
        }
        usleep(5000);
    }
    return bytes;
}

int aml_deinit_audio_buffer(struct aml_stream_out *out)
{
    if (out && out->audio_buffer) {
        aml_audio_buffer_info_t *pBuffer = out->audio_buffer;
        int index = -1;
        for (index = 0; index < AUDIO_BUFFER_MAX; ++index) {
            if (pBuffer->outBuffer[index]) {
                aml_audio_free(pBuffer->outBuffer[index]);
                pBuffer->outBuffer[index] = NULL;
            }
        }
        if (out->parsedDataBuf) {
            aml_audio_free(out->parsedDataBuf);
            out->parsedDataBuf = NULL;
        }
        if (pBuffer->parsedBuffer) {
            aml_audio_free(pBuffer->parsedBuffer);
            pBuffer->parsedBuffer = NULL;
        }
        if (pBuffer->inBuffer) {
            aml_audio_free(pBuffer->inBuffer);
            pBuffer->inBuffer = NULL;
        }
        aml_audio_free(out->audio_buffer);
        out->audio_buffer = NULL;
    }
    return 0;
}

int aml_init_audio_buffer(struct aml_stream_out *out)
{
    int ret = 0;

    out->audio_buffer = aml_audio_calloc(1, sizeof(aml_audio_buffer_info_t));
    if (out->audio_buffer == NULL) {
        AM_LOGE("alloc audio_buffer failed, errno:%d %s\n", errno, strerror(errno));
        ret = -1;
        goto alloc_err;
    } else {
        aml_audio_buffer_info_t *pBuffer = (struct aml_audio_buffer_info *)out->audio_buffer;
        pBuffer->inBuffer = (struct aml_audio_buffer *)aml_audio_calloc(1, sizeof(aml_audio_buffer_t));
        if (pBuffer->inBuffer == NULL) {
            AM_LOGE("alloc pBuffer->inBuffer failed, errno:%d %s\n", errno, strerror(errno));
            ret = -1;
            goto alloc_err;
        }
        pBuffer->parsedBuffer = (struct aml_audio_buffer *)aml_audio_calloc(1, sizeof(aml_audio_buffer_t));
        if (pBuffer->parsedBuffer == NULL) {
            AM_LOGE("alloc pBuffer->parsedBuffer failed, errno:%d %s\n", errno, strerror(errno));
            ret = -1;
            goto alloc_err;
        } else {
            out->parsedDataBuf = aml_audio_calloc(1, AUDIO_BUFFER_DATA_SIZE);
            if (out->parsedDataBuf == NULL) {
                AM_LOGE("alloc out->parsedDataBuf failed, errno:%d %s\n", errno, strerror(errno));
                ret = -1;
                goto alloc_err;
            }
        }
        int index = -1;
        for (index = 0; index < AUDIO_BUFFER_MAX; ++index) {
            pBuffer->outBuffer[index] = (struct aml_audio_buffer *)aml_audio_calloc(1, sizeof(aml_audio_buffer_t));
            if (pBuffer->outBuffer[index] == NULL) {
                AM_LOGE("alloc pBuffer->outBuffer failed, errno:%d %s\n", errno, strerror(errno));
                ret = -1;
                goto alloc_err;
            }
        }
    }

    return ret;
alloc_err:
    aml_deinit_audio_buffer(out);
    return ret;
}

int aml_audio_earctx_get_type(struct aml_audio_device *adev)
{
    int attend_type = 0;

    attend_type = aml_mixer_ctrl_get_int(&adev->alsa_mixer, AML_MIXER_ID_EARC_TX_ATTENDED_TYPE);
    return attend_type;
}

int aml_audio_earcrx_get_type(struct aml_audio_device *adev)
{
    int attend_type = 0;

    attend_type = aml_mixer_ctrl_get_int(&adev->alsa_mixer, AML_MIXER_ID_EARC_RX_ATTENDED_TYPE);
    return attend_type;
}

int aml_audio_earc_get_latency(struct aml_audio_device *adev)
{
    int latency = 0;

    latency = aml_mixer_ctrl_get_int(&adev->alsa_mixer, AML_MIXER_ID_EARC_TX_LATENCY);
    return latency;
}

#define AML_DETECT_VALUE 1500
void tv_do_ease(struct aml_stream_out *out, void *write_buf, size_t write_bytes)
{

    if (!out) {
        ALOGI("stream is NULL");
        return;
    }

    struct aml_audio_device *aml_dev = out->dev;
    bool is_ms12_case = (eDolbyMS12Lib == aml_dev->dolby_lib_type);
    int do_ease_type = aml_get_ease_type();

    switch (do_ease_type) {
        case DO_FADE_AT_ALSA:
            if (out->ease_config.ease_mode == EaseIn) {
                 AM_LOGI("start ease in do_ease_type %d", do_ease_type);
                 set_output_device_mute(aml_dev, AUDIO_DEVICE_OUT_SPEAKER, false, true);
            } else if (out->ease_config.ease_mode == EaseOut) {
                 AM_LOGI("start ease out do_ease_type %d", do_ease_type);
                 set_output_device_mute(aml_dev, AUDIO_DEVICE_OUT_SPEAKER, true, true/*use fade*/);
            }
            out->ease_config.ease_mode = Invalid;
            break;
        case DO_FADE_AT_HAL:
            if (is_ms12_case &&
                is_dolby_ms12_support_compression_format(out->hal_internal_format)) {
                ALOGV("dolby raw data, no need check ");
            } else {
                int ret = aml_audio_data_detect((int16_t *)write_buf, write_bytes , AML_DETECT_VALUE);
                if (ret == true)  {
                    return;
                }
            }
            if (is_ms12_case) {
                //Experiments on the effects of "fade" and "ease" have been conducted locally.
                //For scenarios such as exiting, switching sources, or channel changing, although the fade effect can be observed in the data
                //when using decoder mute (volume process), pop noise occurs because the data stored in the mix codec buffer is relatively large
                //(at least 100ms or more) and gets flushed before being fully output. Therefore, the continuous_mute interface is only used to
                //perform fade in a timely manner before mixing. However, the current fade duration is only 15ms, which is insufficient for fade-in.
                //As a result, the existing logic for ease will continue to be used for now
                if (out->ease_config.ease_mode == EaseOut) {
                    set_ms12_decoder_continuous_mute(&out->stream, true);
                    //set_ms12_decoder_mute(&, true, out->ease_config.duration_ms);
                } else if (out->ease_config.ease_mode == EaseIn) {
                    set_ms12_decoder_mute(&out->stream, false, out->ease_config.duration_ms);
                    set_ms12_decoder_continuous_mute(&out->stream, false);
                }
            } else {
                if (out->ease_config.ease_mode == EaseOut) {
                    AM_LOGI("start ease out do_ease_type %d", do_ease_type);
                    start_ease_out(out->audio_stream_ease, is_TV(aml_dev), out->ease_config.duration_ms);
                } else if (out->ease_config.ease_mode == EaseIn) {
                    AM_LOGI("start ease in do_ease_type %d", do_ease_type);
                    start_ease_in(out->audio_stream_ease, is_TV(aml_dev), out->ease_config.duration_ms);
                }
                aml_audio_ease_process(out->audio_stream_ease, write_buf, write_bytes, false);
            }
            out->ease_config.ease_mode = Invalid;
            break;
        default:
            AM_LOGW("invalid do_ease_type %d", do_ease_type);
    }

}

void tv_set_ease(struct aml_stream_out *out, int ease_mode, int duration_ms)
{
   if (!out) {
        ALOGE("out stream NULL ,return");
        return;
    }
    struct aml_audio_device *aml_dev = out->dev;
    bool need_do_fade = false;
    bool is_ms12_case = (eDolbyMS12Lib == aml_dev->dolby_lib_type);
    int do_ease_type = aml_get_ease_type();

    switch (do_ease_type) {
        case DO_FADE_AT_ALSA:
            if (ease_mode == EaseOut) {
                out->ease_config.ease_mode = EaseOut;
            } else if (ease_mode == EaseIn){
                out->ease_config.ease_mode = EaseIn;
            }
            break;
        case DO_FADE_AT_HAL:
            if (ease_mode == EaseOut) {
                if (is_ms12_case) {
                    need_do_fade = !out->is_decoder_muted;
                } else {
                    if (aml_dev->audio_ease) {
                        float vol_now = aml_audio_ease_get_current_volume(out->audio_stream_ease);
                        need_do_fade = (vol_now != 0.0f);
                    }
                }
                if (!need_do_fade) {
                    ALOGI("%s()skip fade out", __func__);
                    out->ease_config.ease_mode = Invalid;
                    break;
                } else {
                    out->ease_config.ease_mode = EaseOut;
                    out->ease_config.duration_ms = duration_ms;
                    AM_LOGI(" out->ease_config.duration_ms:%d ms", out->ease_config.duration_ms);
                }
            } else if (ease_mode == EaseIn) {
                if (is_ms12_case) {
                    /* check if decode is muted or not, if muted, do fade in.
                     */
                    need_do_fade = out->is_decoder_muted;
                    if (!need_do_fade && out->is_tv_src_stream) {
                        need_do_fade = true;
                        AM_LOGI("%s() force fade in for tv src", __func__);
                    }
                } else {
                    if (aml_dev->audio_ease) {
                        float vol_now = aml_audio_ease_get_current_volume(out->audio_stream_ease);
                        ALOGI("%s vol_now %f ",__FUNCTION__, vol_now);
                        /*now pause and resume alsa trigger the easing function, the vol_now may > 0*/
                        need_do_fade = (vol_now != 1.0f || out->ease_config.ease_mode != Invalid);
                    }
                }
                if (!need_do_fade) {
                   out->ease_config.ease_mode = Invalid;
                   ALOGI("%s()skip fade in", __func__);
                } else {
                    out->ease_config.ease_mode = EaseIn;
                    out->ease_config.duration_ms = duration_ms;
                    AM_LOGI(" out->ease_config.duration_ms:%d ms", out->ease_config.duration_ms);
                }
            }
            break;
        default:
        ALOGW("invalid do_ease_type %d", do_ease_type);
    }

}

static int aml_audio_ease_get_duration(struct aml_stream_out *out, int ease_mode)
{
    struct aml_audio_device *aml_dev = out->dev;
    bool is_ms12_case = (eDolbyMS12Lib == aml_dev->dolby_lib_type);
    int duration_ms = 16;//default duration

    if (out->is_dtv_src_stream) {
        if (ease_mode == EaseOut) {
            if (is_TV(aml_dev)) {
                if (is_ms12_case) {
                    duration_ms = property_get_int32("vendor.media.audio.dtv.fadeout.us", MS12_AUDIO_FADEOUT_TV_DURATION_US) / 1000;
                } else {
                    duration_ms = property_get_int32("vendor.media.audio.dtv.fadeout.us", AUDIO_FADEOUT_TV_DURATION_US) / 1000;
                }
            } else {
                duration_ms = property_get_int32("vendor.media.audio.dtv.fadeout.us", AUDIO_FADEOUT_STB_DURATION_US) / 1000;
            }
        } else {
             if (is_TV(aml_dev)) {
                if (is_ms12_case) {
                    duration_ms = property_get_int32("vendor.media.audio.dtv.fadein.us", MS12_AUDIO_FADEIN_TV_DURATION_US) / 1000;
                } else {
                    duration_ms = property_get_int32("vendor.media.audio.dtv.fadein.us", NON_MS12_AUDIO_FADEIN_TV_DURATION_US) / 1000;
                }
            } else {
                duration_ms = property_get_int32("vendor.media.audio.dtv.fadein.us", AUDIO_FADEIN_STB_DURATION_US) / 1000;
            }
        }
    }else if (out->is_tv_src_stream) {
        if (ease_mode == EaseOut) {
            duration_ms = property_get_int32("vendor.media.audio.tvsrc.fadeout.ms", AUDIO_FADEIN_TV_DURATION_MS);
        } else {
            duration_ms = property_get_int32("vendor.media.audio.tvsrc.fadein.ms", AUDIO_FADEIN_TV_DURATION_MS);
        }
        if (duration_ms < 32) {
            duration_ms = 32;   /* It should be at least 32ms. */
        }
    }
    return duration_ms;
}

static void aml_audio_ease_sleep(int ease_mode, int duration_ms)
{
    int do_ease_type = aml_get_ease_type();

    if (ease_mode == EaseOut) {
        if (do_ease_type == DO_FADE_AT_HAL) {
            duration_ms += 20; //pending 20ms for dtv case to compensate  one frame decoding output

            //1)dtv cmd thread call this ease api, so it need sleep to keep stream thread for ease out done.
            //2)MM and Hdmi call this api in stream thread, no need the sleep.
            //Or it causes ms12 continuous underrun so that ease not work.
            aml_audio_sleep((duration_ms + 10)* 1000);
        } else if (do_ease_type == DO_FADE_AT_ALSA) {
            aml_audio_sleep(15 * 1000);
        }
    }
    return ;
}

void aml_audio_set_ease(struct aml_stream_out *out, int ease_mode, bool is_async)
{
    int duration_ms = 0;

    if (!out) {
        ALOGI("stream is NULL");
        return;
    }

    duration_ms = aml_audio_ease_get_duration(out, ease_mode);
    if (is_async) {
        tv_set_ease(out, ease_mode, duration_ms);
        if (ease_mode == EaseOut) {
            //sleep to keep easeout finished
            aml_audio_ease_sleep(ease_mode, duration_ms);
        }
    } else {
        tv_set_ease(out, ease_mode, duration_ms);
    }
}

int set_device_control(struct audio_hw_device *dev, struct str_parms *parms)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = -1, val = 0;

    ret = str_parms_get_int(parms, "hp_mute", &val);
    if (ret >= 0) {
        int dac_value[2] = {251, 251};
        if (val > 0) {
            int mute[2] = {0,0};
            aml_mixer_ctrl_set_array(&adev->alsa_mixer, AML_MIXER_ID_DAC_PLAYBACK_VOLUME, &mute, 2);
            ALOGI("set hp mute,set dac to 0");
        } else {
            dac_value[0] = dac_value[1] = adev->dac_value;
            aml_mixer_ctrl_set_array(&adev->alsa_mixer, AML_MIXER_ID_DAC_PLAYBACK_VOLUME, &dac_value, 2);
            ALOGI("set hp unmute,set dac to dac_value[0]:%d,dac_value[1]:%d",dac_value[0], dac_value[1]);
        }
        goto exit;
    }
    ret = str_parms_get_int(parms, "set_hp_vol", &val);
    if (ret >= 0) {
        adev->sink_gain[OUTPORT_HEADPHONE] = DbToAmpl(val / 100.0);
        ALOGI("set set_hp_vol = %f", adev->sink_gain[OUTPORT_HEADPHONE]);
        goto exit;
    }
    ret = str_parms_get_int(parms, "set_bt_vol", &val);
    if (ret >= 0) {
        adev->sink_gain[OUTPORT_A2DP] = DbToAmpl(val / 100.0);
        ALOGI("set set_bt_vol = %f", adev->sink_gain[OUTPORT_A2DP]);
        adev->a2dp_vol = adev->sink_gain[OUTPORT_A2DP];
        goto exit;
    }
    ret = str_parms_get_int(parms, "a2dp_mute", &val);
    if (ret >= 0) {
        if (val > 0) {
            adev->sink_gain[OUTPORT_A2DP] = 0.0;
            ALOGI("set a2dp mute,a2dp gain is %f", adev->sink_gain[OUTPORT_A2DP]);
        } else {
            adev->sink_gain[OUTPORT_A2DP] = adev->a2dp_vol;
            ALOGI("set a2dp unmute,resume a2dp gain:%f",adev->sink_gain[OUTPORT_A2DP]);
        }
        goto exit;
    }
exit:
    return ret;
}


/*
 *@brief handle audio info change mask
 * OUTPUT_LATENCY_CHANGE   = 0x0001
 * SAMPLE_RATE_CHANGE      = 0x0010
 * CHANNEL_MASK_CHANGE     = 0x0100
 * FORMAT_CHANGE           = 0x1000
 */

static void handle_audio_info_change_mask (struct aml_stream_out *aml_out, audio_metadata_t *metadata) {
    int digitCount = sizeof(aml_out->audio_info_change_mask) * 8;
    struct aml_audio_device *adev = aml_out->dev;
    int front_ch_num,rear_ch_num,front_ch_num_raw,rear_ch_num_num,rear_ch_num_num_raw;
    bool Lfe_is_effect,lfe_is_effect_raw;
    bool audio_signal_status = true;
    bool audoi_signal_is_progressive = true;
    bool audio_signal_unknown_data = true;
    audio_channel_mask_t front_ch_map;
    int ch = audio_channel_count_from_out_mask(aml_out->hal_channel_mask);
    bool usecase_speaker = aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_SPEAKER);
    bool usecase_multi_ch = (adev->board_config.is_multi_channel_spk && usecase_speaker) ||
            ch > 2 || (is_PureOTT_active(adev) && !adev->board_config.sbr_spk_ott_hbr_same_tdm);
    for (int i = digitCount - 1; i >= 0; i--) {
        int digit = (aml_out->audio_info_change_mask >> (i)) & 0x1;
        if (digit == 0)
            continue;
        int case_mask;
        case_mask = i/4;
        switch (case_mask) {
            /*handle OUTPUT_LATENCY_CHANGE*/
            case 0: {
                audio_metadata_put(metadata, KEY_DTV_LATENCY,(int32_t)(aml_out->report_latency));
                break;
            }
            /*handle SAMPLE_RATE_CHANGE*/
            case 1:{
                audio_metadata_put(metadata, KEY_SAMPLE_RATE,(int32_t)(aml_out->hal_rate));
                break;
            }
            /*CHANNEL_MASK_CHANGE*/
            case 2:{
                 audio_metadata_put(metadata, KEY_CHANNEL_MASK,(int32_t)(aml_out->hal_channel_mask << 2));
                 break;
            }
            /*handle FORMAT_CHANGE*/
            case 3:{
                front_ch_num_raw = get_front_ch_num_raw(aml_out->hal_channel_mask);
                rear_ch_num_num_raw = get_rear_ch_num_raw(aml_out->hal_channel_mask);
                lfe_is_effect_raw = lfe_is_effect_raw(aml_out->hal_channel_mask);
                if (usecase_multi_ch) {
                    front_ch_num = front_ch_num_raw;
                    rear_ch_num_num = rear_ch_num_num_raw;
                    Lfe_is_effect = true;
                    front_ch_map = ((aml_out->hal_channel_mask) & AUDIO_CHANNEL_OUT_FRONT_ALL);
                } else {
                    front_ch_num = 2;
                    rear_ch_num_num = 0;
                    front_ch_map = AUDIO_CHANNEL_OUT_FRONT_LEFT | AUDIO_CHANNEL_OUT_FRONT_RIGHT;
                    Lfe_is_effect =false;
                }
                audio_metadata_put(metadata, KEY_AUDIO_ENCODING,(int32_t)(audioFormat2EncodingFormat(aml_out->hal_format)));
                audio_metadata_put(metadata, KEY_AUDIO_HAS_ATMOS,(int32_t)(adev->audio_hal_info.is_dolby_atmos));
                audio_metadata_put(metadata, KEY_AUDIO_FRONT_CH_NUM_MAP,(int32_t)(front_ch_map << 2));
                audio_metadata_put(metadata, KEY_AUDIO_FRONT_CH_NUM,(int32_t)(front_ch_num));
                audio_metadata_put(metadata, KEY_AUDIO_REAR_CH_NUM,(int32_t)(rear_ch_num_num));
                audio_metadata_put(metadata, KEY_AUDIO_IS_LOW_FREQ_EFFECT,(int32_t)(Lfe_is_effect));
                audio_metadata_put(metadata, KEY_AUDIO_SIGNAL_STATUS,(int32_t)(audio_signal_status));
                audio_metadata_put(metadata, KEY_AUDIO_SIGNAL_IS_PROGRESSIVE,(int32_t)(audoi_signal_is_progressive));
                audio_metadata_put(metadata, KEY_AUDIO_SIGNAL_UNKNOWN_DATA,(int32_t)(audio_signal_unknown_data));
                audio_metadata_put(metadata, KEY_AUDIO_FRONT_CH_NUM_RAW,(int32_t)(front_ch_num_raw));
                audio_metadata_put(metadata, KEY_AUDIO_REAR_CH_NUM_RAW,(int32_t)(rear_ch_num_num_raw));
                audio_metadata_put(metadata, KEY_AUDIO_IS_LOW_FREQ_EFFECT_RAW,(int32_t)(lfe_is_effect_raw));
                break;
            }

            default:
                break;
        }
    }

}
void out_stream_send_codec_event(struct audio_stream_out *stream, const char *caller)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    if (aml_out->stream_event_callback && aml_out->stream_cookie) {
        if (adev->debug_flag > 1) {
            ALOGI("caller:%s, out:%p, stream_cookie:%p dtv_audio_latency: %d", caller, aml_out, aml_out->stream_cookie,aml_out->latency_frames);
        }
        audio_metadata_t *metadata = audio_metadata_create();
        handle_audio_info_change_mask(aml_out,metadata);
        uint8_t *bs = NULL;
        ssize_t length = byte_string_from_audio_metadata(metadata, &bs);
        aml_out->stream_event_callback(STREAM_EVENT_CBK_TYPE_CODEC_FORMAT_CHANGED, (void*)bs, aml_out->stream_cookie);
        free(bs);
        audio_metadata_destroy(metadata);
        aml_out->audio_info_change_mask = 0;
    }
}

void aml_stream_clear_speed_aux_info(struct aml_stream_out *aml_out)
{
    aml_stream_speed_info_t *speed_info = NULL;
    aml_audio_speed_apts_gap_ease_t *gap_ease = NULL;
    if (aml_out == NULL) {
        return;
    }
    speed_info = &aml_out->speed_info;
    gap_ease = &speed_info->apts_gap_ease;

    aml_audio_speed_clear_start_ts(&speed_info->start_ts);
    aml_audio_speed_reset_apts_gap(&speed_info->sync_apts_gap, AML_AUDIO_SPEED_DETECT_GAP_TIME_MS);
    gap_ease->speed = speed_info->speed;
    gap_ease->target_frames = 0;
    gap_ease->current_frames = 0;
    gap_ease->start = false;
}

ssize_t mixer_aux_buffer_write_wrap(struct audio_stream_out *stream, void *abuffer)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    aml_audio_buffer_t *audioBuffer = (aml_audio_buffer_t *)abuffer;
    void *buffer = audioBuffer->pData;
    const size_t bytes = audioBuffer->size;
    int rbuffer_size = aml_out->input_start_threshold * aml_out->hal_frame_size;
    int in_frames = bytes / aml_out->hal_frame_size;

    if (aml_out->standby && (aml_out->input_cache_frames + in_frames < aml_out->input_start_threshold)) {
        if (aml_out->input_cache_rbuffer == NULL) {
            aml_out->input_cache_rbuffer = (struct ring_buffer *)aml_audio_calloc(1, sizeof(struct ring_buffer));
            if (aml_out->input_cache_rbuffer != NULL) {
                if (ring_buffer_init(aml_out->input_cache_rbuffer, rbuffer_size) != 0) {
                    aml_audio_free(aml_out->input_cache_rbuffer);
                    aml_out->input_cache_rbuffer = NULL;
                    ALOGE("%s : ring_buffer_init fail !", __func__);
                }
            }
        }
        if (aml_out->input_cache_rbuffer != NULL) {
            ring_buffer_write(aml_out->input_cache_rbuffer, buffer, bytes, UNCOVER_WRITE);
            aml_out->input_cache_frames += in_frames;
            ALOGI("%s in_frames %d, input_cache_frames %d", __func__, in_frames, aml_out->input_cache_frames);
            //aml_audio_sleep(in_frames/2 * 1000 / 48);
            return bytes;
        }
    }

    if (aml_out->input_cache_frames > 0) {
        int cache_bytes  = aml_out->input_cache_frames * aml_out->hal_frame_size;
        int temp_bufsize = cache_bytes + bytes;
        void *temp_buffer = aml_audio_calloc(1, temp_bufsize);
        aml_audio_buffer_t abuffer_temp;

        if (temp_buffer != NULL) {
            ring_buffer_read(aml_out->input_cache_rbuffer, temp_buffer, cache_bytes);
            memcpy((uint8_t *)temp_buffer + cache_bytes, buffer, bytes);

            memset(&abuffer_temp, 0, sizeof(abuffer_temp));
            abuffer_temp.pData = temp_buffer;
            abuffer_temp.size = temp_bufsize;
            mixer_aux_buffer_write(stream, &abuffer_temp);
            aml_audio_free(temp_buffer);
            temp_buffer = NULL;
        }
        aml_out->input_cache_frames = 0;
    } else {
        return mixer_aux_buffer_write(stream, abuffer);
    }
    return bytes;
}

bool aml_stream_wait_callback_finish(struct aml_audio_device *adev, struct aml_stream_out *out)
{
    int wait_cnt = 20;
    if (adev == NULL || out == NULL) {
        return false;
    }

    while (wait_cnt > 0) {
        pthread_mutex_lock(&adev->stream_release_lock);
        if (out->is_callback_pending == false && out->sampler_info.is_active == false) {
            pthread_mutex_unlock(&adev->stream_release_lock);
            break;
        }
        pthread_mutex_unlock(&adev->stream_release_lock);
        aml_audio_sleep(10*1000);
        ALOGE("%s wait callback ...", __func__);
        wait_cnt--;
    }

    if (wait_cnt <= 0) {
        ALOGE("%s wait callback finish fail !", __func__);
        return false;
    }
    return true;
}

void aml_stream_delete_timer(struct aml_audio_device *adev, struct aml_stream_out *out)
{
    int ret = 0;
    int wait_cnt = 20;
    if (adev == NULL || out == NULL) {
        return;
    }

    if (out->is_callback_pending) {
        aml_stream_wait_callback_finish(adev, out);
    }
    if (out->streamType == STREAM_PCM_HWSYNC) {
        if (out->timer_id <= AML_TIMER_ID_NUM && out->timer_id != AML_TIMER_ID_INVALID) {
            ret = aml_audio_timer_delete(out->timer_id);
            if (ret >= 0) {
                out->timer_id = AML_TIMER_ID_INVALID;
            }
            AM_LOGI(" timer_id %d %s", out->timer_id, ret >= 0 ? "ok" : "fail !");
        }

        if (out->timer_id2 <= AML_TIMER_ID_NUM && out->timer_id2 != AML_TIMER_ID_INVALID) {
            ret = aml_audio_timer_delete(out->timer_id2);
            if (ret >= 0) {
                out->timer_id2 = AML_TIMER_ID_INVALID;
            }
            AM_LOGI(" timer_id2 %d %s", out->timer_id2, ret >= 0 ? "ok" : "fail !");
        }
    }
}

/* get active primary output stream */
static struct aml_stream_out *get_active_primary_stream_out(struct aml_audio_device *adev)
{
    int i = 0;
    struct aml_stream_out *out = NULL;
    pthread_mutex_lock(&adev->lock);
    for (i = 0; i < STREAM_TYPE_MAX; i++) {
        out = adev->active_outputs[i];
        if (out && (out->flags & AUDIO_OUTPUT_FLAG_PRIMARY)) {
            goto exit;
        }
    }
    out = NULL; // do not find active primary stream
exit:
    pthread_mutex_unlock(&adev->lock);
    return out;
}

/* restore ms12 output for cases like global mic */
void aml_stream_restore_ms12_output(struct aml_audio_device *adev)
{
    if (!adev) {
        return;
    }
    /* config_output only when dolby type = eDolbyMS12Lib and dolby_ms12_enable = false */
    if (eDolbyMS12Lib == adev->dolby_lib_type && !adev->ms12.dolby_ms12_enable) {
        struct aml_stream_out *primary_stream = get_active_primary_stream_out(adev);
        if (primary_stream) {
            config_output((struct audio_stream_out *)primary_stream, true);
        } else {
            AM_LOGE("no active primary out stream to config output");
        }
    }
}

static audio_format_t in_get_format(const struct audio_stream *stream)
{
    struct aml_stream_in *in = (struct aml_stream_in *)stream;

    ALOGV("%s(%p) in->hal_format=%d", __FUNCTION__, in, in->hal_format);
    return in->hal_format;
}

int adjust_ch_realloc(struct aml_stream_in *in, int channel_count, void** read_buf, size_t* read_bytes)
{
    size_t num_read_buff_bytes = in->config.channels * (*read_bytes) / channel_count;

    if (in->adjust_ch_size < num_read_buff_bytes) {
        in->adjust_ch_buf = aml_audio_realloc(in->adjust_ch_buf, num_read_buff_bytes);
        if (!in->adjust_ch_buf) {
            AM_LOGE("malloc fail");
            return -ENOMEM;
        }
        in->adjust_ch_size = num_read_buff_bytes;
    }
    *read_buf = in->adjust_ch_buf;
    *read_bytes = num_read_buff_bytes;
    return 0;
}

void adjust_ch_process(struct aml_stream_in *in, int channel_count, void* read_buf, void* out_buf, size_t read_bytes)
{
    if (get_debug_value(AML_DUMP_AUDIOHAL_IN)) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/alsa_read_adjust_ch.raw",
            read_buf, read_bytes);
    }
    audio_format_t audio_format = in_get_format(&(in->stream.common));
    unsigned sample_size_in_bytes = audio_bytes_per_sample(audio_format);

    adjust_channels(read_buf, in->config.channels,
                    out_buf, channel_count,
                    sample_size_in_bytes, read_bytes);
}


// For Netflix  :  VOL-INTER-AUDIO-PROFILE-UIAUDIO-HEAAC-AL1
static inline float get_netflix_pcm_attenuation(void)
{
    return DbToAmpl(-7);
}

static void do_netflix_pcm_attenuation(struct aml_stream_out *out, void* buffer, int bytes)
{
    float pcm_attenuation = get_netflix_pcm_attenuation();
    if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
        AM_LOGI("stream %p, type %d, pcm_attenuation %f", out, out->streamType, pcm_attenuation);
    }

    if (out->hal_internal_format == AUDIO_FORMAT_PCM_16_BIT) {
        apply_volume(pcm_attenuation, (void *)buffer, 2, bytes);
    } else if (out->hal_internal_format == AUDIO_FORMAT_PCM_32_BIT) {
        apply_volume(pcm_attenuation, (void *)buffer, 4, bytes);
    } else {
        ALOGE("%s not support pcm_attenuation format %d", __func__, out->hal_internal_format);
    }
}

void netflix_stream_apply_attenuation(struct aml_stream_out *out, void* buffer, int bytes)
{
    float pcm_attenuation = 1.0f;
    float last_pcm_attenuation = out->last_pcm_attenuation;
    struct aml_audio_device *adev = out->dev;

    if (!audio_is_linear_pcm(out->hal_format)
        || !audio_is_linear_pcm(out->hal_internal_format)
        || adev->ms12.dolby_ms12_enable) {
        ALOGV("%s return", __func__);
        return;
    }

    if (out->streamType == STREAM_PCM_NORMAL) {
        if (adev->is_netflix) {
            pcm_attenuation = get_netflix_pcm_attenuation();
        } else {
            pcm_attenuation = 1.0f;
        }
        if (out->audiomixer_standby) {
            last_pcm_attenuation = pcm_attenuation;
        }

        if (is_float_equal(last_pcm_attenuation, pcm_attenuation)) {
            if (!is_float_equal(pcm_attenuation, 1.0f)) {
                do_netflix_pcm_attenuation(out, (void *)buffer, bytes);
            }
        } else {
            int i = 0;
            int sample_size = 2;
            const int FIXED_CHANNELS = 2;
            float last_volume[FIXED_CHANNELS];
            float curr_volume[FIXED_CHANNELS];

            for (i = 0; i < FIXED_CHANNELS; i++) {
                last_volume[i] = last_pcm_attenuation;
                curr_volume[i] = pcm_attenuation;
            }
            if (out->hal_internal_format == AUDIO_FORMAT_PCM_32_BIT) {
                sample_size = 4;
            }

            if (get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG)) {
                AM_LOGI("last %f, current %f", last_pcm_attenuation, pcm_attenuation);
            }
            apply_volume_fade(last_volume, curr_volume, (void *)buffer, sample_size, FIXED_CHANNELS, bytes);
        }
        out->last_pcm_attenuation = pcm_attenuation;
        return;
    }

    // For direct or offload pcm streams, only netflix source apply pcm attenuation
    if (out->is_netflix_src_stream) {
        do_netflix_pcm_attenuation(out, (void *)buffer, bytes);
    }
    return;
}

static inline uint64_t convert_monotime2us(const struct timespec *ptimespec)
{
    return ((uint64_t)ptimespec->tv_sec * 1000000ULL + (uint64_t)ptimespec->tv_nsec / 1000ULL);
}


void aml_stream_update_write_time(struct aml_stream_out *aml_out, uint64_t start_time_us, const char *func_name)
{
    int ret = -1;
    int sleep_time_us = 0;
    int cost_time_us = 0;
    uint64_t curr_time_us = 0;
    uint64_t last_timestamp_us = 0;
    int decoded_frame = 0;
    int codecbuf_delay = 0;
    int inport_delay = 0;
    bool is_eac3 = (audio_get_main_format(aml_out->hal_format) == AUDIO_FORMAT_E_AC3);

    int min_sleep_time_us = 1200; // sleep a while, make sure the next audio position will be advanced.
    struct aml_audio_device *adev = NULL;
    struct dolby_ms12_desc *ms12 = NULL;
    int debug_value = get_debug_value(AML_DEBUG_AUDIOHAL_VOLUME_SHAPER);

    if (aml_out == NULL || aml_out->dev == NULL || func_name == NULL) {
        ALOGE("%s invalid param, aml_out %p, adev %p, func_name %p", __func__, aml_out, aml_out->dev, func_name);
        return;
    }
    if (!aml_out->is_netflix_src_stream) {
        ALOGV("%s : only netflix stream enable", __func__);
        return;
    }

    adev = aml_out->dev;
    ms12 = &(adev->ms12);
    curr_time_us = aml_audio_get_systime();
    if (curr_time_us < start_time_us) {
        cost_time_us = 0;
    } else {
        cost_time_us = curr_time_us - start_time_us;
        if (cost_time_us < 0) {
            cost_time_us = 0;
        }
    }
    last_timestamp_us = convert_monotime2us(&aml_out->last_timestamp_reported);
    decoded_frame = aml_out->last_dec_out_frame - aml_out->last_dec_out_frame_prev;

    if (aml_out->last_dec_generate_frame >= 1536    // Experience value
        && aml_out->last_dec_generate_frame <= 3072 // Experience value
        && is_eac3
        && aml_out->last_dec_out_frame > 100 *48) { // playback is stable , Experience value
        min_sleep_time_us = 7200;  // default value

        if (eDolbyMS12Lib == adev->dolby_lib_type) {
#ifndef AUDIO_HAL_DISABLE_MS12
            int parameter_type = MS12_CODEC_PARAMETER_CODEC_BUFFER_FRAME;
            ret = aml_ms12_decoder_getparameter(ms12, aml_out->ms12_dec_handle, parameter_type, &codecbuf_delay, sizeof(int));
            if (ret == 0) {
                if (codecbuf_delay >= 72 * 48) {        // 72 ms , Experience value
                    min_sleep_time_us = 13200;
                } else if (codecbuf_delay >= 56 * 48) { // 56 ms , Experience value
                    if (adev->nrdp_validation < 12) {
                        min_sleep_time_us = 13200;
                    } else {
                        min_sleep_time_us = 8200;
                    }
                } else if (codecbuf_delay >= 40 * 48) { // 40 ms , Experience value
                    if (adev->nrdp_validation < 12) {
                        min_sleep_time_us = 8200;
                    } else {
                        min_sleep_time_us = 5200;
                    }
                } else if (codecbuf_delay >= 24 * 48) { // 24 ms , Experience value
                    min_sleep_time_us = 3200;
                } else {
                    ALOGW("%s codec buffer(%d) is too low, don't sleep", __func__, codecbuf_delay);
                    min_sleep_time_us = 0;
                }
            }
#endif
        } else {
            if (adev->mixerData && (aml_out->inputPortID >= 0)) {
                ret = 0;
                inport_delay = mixer_get_inport_latency_frames(adev->mixerData, aml_out->inputPortID);
            }
            if (ret == 0) {
                if (inport_delay >= 48 * 48) {        // 48 ms , Experience value
                    min_sleep_time_us = 12200;
                } else if (inport_delay >= 40 * 48) { // 40 ms , Experience value
                    min_sleep_time_us = 8200;
                }else if (inport_delay >= 32 * 48) {  // 32 ms , Experience value
                    min_sleep_time_us = 5200;
                } else if (inport_delay >= 16 * 48) { // 16 ms , Experience value
                    min_sleep_time_us = 2200;
                } else  {
                    ALOGW("%s inport buffer(%d) is too low, don't sleep", __func__, inport_delay);
                    min_sleep_time_us = 0;
                }
            }
        }
    }
    aml_out->last_dec_generate_frame = decoded_frame;

    if (cost_time_us < min_sleep_time_us) {
        sleep_time_us = min_sleep_time_us - cost_time_us;
        if (sleep_time_us > 0) {
            aml_audio_sleep(sleep_time_us);
            cost_time_us = min_sleep_time_us;
        }
    }

    if (debug_value) {
        ALOGD("%s cost %d ms, timestamp(time diff %"PRIu64" ms, frame %"PRIu64"), min_sleep_time_us %d, decoded frame %d, %s_frame_size %d (joc %d, delay %d)", \
            func_name, cost_time_us/1000, (curr_time_us - last_timestamp_us)/1000, aml_out->last_frame_reported, \
            min_sleep_time_us, decoded_frame, (is_eac3 ? "ddp" : "pcm") ,
            aml_stream_get_npcm_frame_size(aml_out), aml_out->hal_format == AUDIO_FORMAT_E_AC3_JOC,
            eDolbyMS12Lib == adev->dolby_lib_type ? codecbuf_delay : inport_delay);
    }
    aml_volume_shaper_update_write_time(&aml_out->volume_shaper, cost_time_us/1000);
}

void aml_stream_add_npcm_frame_size(struct aml_stream_out *aml_out, int frame_size)
{
    int index = 0;
    aml_npcm_detect_info_t *p_detect_info = NULL;

    if (aml_out == NULL || frame_size <= 0) {
        AM_LOGE("invalid aml_out %p, frame_size %d", aml_out, frame_size);
        return;
    }

    if (aml_out->npcm_detect_info == NULL) {
        aml_out->npcm_detect_info = aml_audio_calloc(1, sizeof(aml_npcm_detect_info_t));
        if (aml_out->npcm_detect_info == NULL) {
            AM_LOGE("calloc %zu bytes fail", sizeof(aml_npcm_detect_info_t));
            return;
        }
    }
    p_detect_info = (aml_npcm_detect_info_t *)aml_out->npcm_detect_info;

    index = (p_detect_info->frame_size_count % AML_NPCM_DETECT_FRAME_COUNT);
    p_detect_info->frame_size[index] = frame_size;
    p_detect_info->frame_size_count++;
}

int aml_stream_get_npcm_frame_size(struct aml_stream_out *aml_out)
{
    int index = 0;
    int max_frame_size = 0;
    aml_npcm_detect_info_t *p_detect_info = NULL;

    if (aml_out == NULL) {
        AM_LOGE("invalid aml_out %p", aml_out);
        return 0;
    }
    if (aml_out->npcm_detect_info == NULL) {
        AM_LOGV("stream %p, npcm_detect_info is NULL", aml_out);
        return 0;
    }
    p_detect_info = (aml_npcm_detect_info_t *)aml_out->npcm_detect_info;
    if (p_detect_info->frame_size_count < AML_NPCM_DETECT_FRAME_COUNT) {
        AM_LOGD("stream %p, frame_size_count %"PRIu64" not enough", aml_out, p_detect_info->frame_size_count);
        return 0;
    }

    for (index = 0; index < AML_NPCM_DETECT_FRAME_COUNT; index++) {
        if (p_detect_info->frame_size[index] > max_frame_size) {
            max_frame_size = p_detect_info->frame_size[index];
        }
    }
    return max_frame_size;
}

int aml_stream_netflix_get_write_bytes(struct aml_stream_out *aml_out, int data_bytes)
{
    int ret_bytes = data_bytes;
    int last_frame_size = 0;
    int calcu_frame_size = 0;

    if (aml_out == NULL || data_bytes <= 0) {
        AM_LOGE("invalid aml_out %p, data_bytes %d", aml_out, data_bytes);
        return 0;
    }
    if (!aml_out->is_netflix_src_stream
        || aml_out->dev == NULL
        || (audio_get_main_format(aml_out->hal_format) != AUDIO_FORMAT_E_AC3)) {
        return ret_bytes;
    }

    last_frame_size = aml_stream_get_npcm_frame_size(aml_out);
    if (last_frame_size == 0) {
        if (aml_out->hal_format == AUDIO_FORMAT_E_AC3_JOC) {
             calcu_frame_size = 1792;
        } else {
            calcu_frame_size = 768;
        }
    } else {
        calcu_frame_size = ALIGN(last_frame_size * 2 / 3, 16);
    }
    if (calcu_frame_size > 0 && calcu_frame_size < 256) {
        // maybe something error, limit calcu_frame_size >= 256 to avoid cpu busy spinning.
        calcu_frame_size = 256;
    }

    if (calcu_frame_size > 0 && data_bytes > calcu_frame_size) {
        ret_bytes = calcu_frame_size;
    }

    return ret_bytes;
}
