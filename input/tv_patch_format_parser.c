/*
 * Copyright (C) 2017 Amlogic, Inc. All rights reserved.
 *
 * This source code is subject to the terms and conditions defined in the
 * file 'LICENSE' which is part of this source code package.
 *
 * Alternatively, this software may be distributed under the terms of BSD
 * license.
 *
 */

#define LOG_TAG "audio_hw_input_tv"
//#define LOG_NDEBUG 0

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <cutils/log.h>

#include "aml_audio_spdifdec.h"
#include "aml_audio_stream.h"
#include "tv_patch_format_parser.h"
#include "aml_dump_debug.h"
#include "ac3_parser_utils.h"
#include "aml_alsa_mixer.h"
#include "audio_hw_utils.h"
#include "alsa_device_parser.h"
#include "tv_patch_ctrl.h"
#include "channel_map.h"


#define AML_DCA_SW_CORE_16M             0x7ffe8001  ///< dts-cd 16bit 1024 framesize
#define AML_DCA_SW_CORE_14M             0x1fffe800  ///< dts-cd 14bit 1024 or 512 framesize
#define AML_DCA_SW_CORE_16              0xfe7f0180  ///< dts-cd 16bit 1024 framesize
#define AML_DCA_SW_CORE_14              0xff1f00e8  ///< dts-cd 14bit 1024 or 512 framesize
#define DTSCD_FRAMESIZE1                2048    // Bytes
#define DTSCD_FRAMESIZE2                4096    // Bytes

/*Find the position of 61937 sync word in the buffer*/
static int seek_61937_sync_word(char *buffer, int size)
{
    int i = -1;
    if (size < 4) {
        return i;
    }

    //DoDumpData(buffer, size, CC_DUMP_SRC_TYPE_INPUT_PARSE);

    for (i = 0; i < (size - 3); i++) {
        //ALOGV("%s() 61937 sync word %x %x %x %x\n", __FUNCTION__, buffer[i + 0], buffer[i + 1], buffer[i + 2], buffer[i + 3]);
        if (buffer[i + 0] == 0x72 && buffer[i + 1] == 0xf8 && buffer[i + 2] == 0x1f && buffer[i + 3] == 0x4e) {
            return i;
        }
        if (buffer[i + 0] == 0xf8 && buffer[i + 1] == 0x72 && buffer[i + 2] == 0x4e && buffer[i + 3] == 0x1f) {
            return i;
        }
    }
    return -1;
}

/*DTSCD format is a special dts format without 61937 header*/
static int seek_dts_cd_sync_word(unsigned char *buffer, int size)
{
    int i = 0;
    unsigned int u32Temp = 0;

    if (size < 4) {
        return -1;
    }

    for (i = 0; i < (size - 3); i++) {
        u32Temp = 0;

        u32Temp  = buffer[i + 0];
        u32Temp <<= 8;
        u32Temp |= buffer[i + 1];
        u32Temp <<= 8;
        u32Temp |= buffer[i + 2];
        u32Temp <<= 8;
        u32Temp |= buffer[i + 3];

        /* 16-bit core stream*/
        if ( u32Temp == AML_DCA_SW_CORE_16M || u32Temp == AML_DCA_SW_CORE_14M
            || u32Temp == AML_DCA_SW_CORE_16 || u32Temp == AML_DCA_SW_CORE_14) {

            return i;
        }
    }
    return -1;
}

static audio_channel_mask_t get_dolby_channel_mask(const unsigned char *frameBuf
        , int length)
{
    int scan_frame_offset = 0;
    int scan_frame_size = 0;
    int scan_channel_num = 0;
    int scan_numblks = 0;
    int scan_timeslice_61937 = 0;
    int scan_framevalid_flag = 0;
    int ret = 0;
    int total_channel_num  = 0;

    if ((frameBuf == NULL) || (length <= 0)) {
        ret = -1;
    } else {
        ret = aml_ac3_parser_frame_header(frameBuf, length, &scan_frame_offset, &scan_frame_size
                                       , &scan_channel_num, &scan_numblks, &scan_timeslice_61937, &scan_framevalid_flag);
        ALOGV("%s A:scan_channel_num %d scan_numblks %d scan_timeslice_61937 %d\n",
              __FUNCTION__, scan_channel_num, scan_numblks, scan_timeslice_61937);
    }

    if (ret) {
        return AUDIO_CHANNEL_OUT_STEREO;
    } else {
        total_channel_num += scan_channel_num;
        if (length - scan_frame_offset - scan_frame_size > 0) {
            ret = aml_ac3_parser_frame_header(frameBuf + scan_frame_offset + scan_frame_size
                                           , length - scan_frame_offset - scan_frame_size, &scan_frame_offset, &scan_frame_size
                                           , &scan_channel_num, &scan_numblks, &scan_timeslice_61937, &scan_framevalid_flag);
            ALOGV("%s B:scan_channel_num %d scan_numblks %d scan_timeslice_61937 %d\n",
                  __FUNCTION__, scan_channel_num, scan_numblks, scan_timeslice_61937);
            if ((ret == 0) && (scan_timeslice_61937 == 3)) {
                /*dolby frame contain that DEPENDENT frame, that means 7.1ch*/
                total_channel_num = 8;
            }
        }
        return audio_channel_out_mask_from_count(total_channel_num);
    }
}

int eArcIn_get_bit_depth_detection(struct aml_mixer_handle *mixer_handle)
{
    return aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_EARCRX_AUDIO_BIT_DEPTH);
}

int eArcIn_coding_type_detection(struct aml_mixer_handle *mixer_handle)
{
    return aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_EARCRX_AUDIO_CODING_TYPE);
}

bool eArcIn_get_cs_mute(struct aml_mixer_handle *mixer_handle)
{
    return !!aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_EARCRX_CS_MUTE);
}

bool is_earc_layoutb(enum earc_audio_type type)
{
    bool layoutb = false;

    switch (type) {
    case EARC_AC3_LAYOUT_B:
    case EARC_EAC3_LAYOUT_B:
    case EARC_MLP_LAYOUT_B:
    case EARC_DTS_LAYOUT_B:
    case EARC_DTS_HD_LAYOUT_B:
        layoutb = true;
        break;
    default:
        break;
    }

    return layoutb;
}

int earc_coding_type_to_codec(enum earc_audio_type type)
{
    int audio_codec = 0;

    switch (type) {
        case EARC_AC3:
        case EARC_AC3_LAYOUT_B:
            audio_codec = AC3;
            break;
        case EARC_EAC3:
        case EARC_EAC3_LAYOUT_B:
            audio_codec = EAC3;
            break;
        case EARC_MLP:
        case EARC_MLP_LAYOUT_B:
            audio_codec = MAT;
            break;
        case EARC_DTS:
        case EARC_DTS_LAYOUT_B:
            audio_codec = DTS;
            break;
        case EARC_DTS_HD:
        case EARC_DTS_HD_LAYOUT_B:
            audio_codec = DTSHD;
            break;
        case EARC_PAUSE:
            //audio_code = PAUSE;
            //break;
        // TODO: test found that switching format get pause type, ignore it
        case EARC_UNDEFINED:
            audio_codec = NOT_READY;
            break;
        case EARC_MULTICH_8CH_LPCM:
            audio_codec = MULTICH_LPCM;
            break;
        case EARC_DTS_HD_MA:
            audio_codec = DTSHD_MA;
            break;
        default:
            audio_codec = LPCM;
            break;
        /* TODO -Add multi-channel LPCM support */
    }

    return audio_codec;
}

int pcm_coding_type_to_channels(enum earc_audio_type type)
{
    int channels = 2;

    switch (type) {
    case EARC_MULTICH_8CH_LPCM:
        channels = 8;
        break;
    case EARC_MULTICH_16CH_LPCM:
        channels = 16;
        break;
    case EARC_MULTICH_32CH_LPCM:
        channels = 32;
        break;
    case EARC_STEREO_LPCM:
    case EARC_MULTICH_2CH_LPCM:
    default:
        channels = 2;
        break;
    }

    return channels;
}

static int hdmiin_audio_format_detection(struct aml_mixer_handle *mixer_handle)
{
    int type = 0;

    if (alsa_device_is_auge())
        type = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_HDMIIN_AUDIO_TYPE);
    else
        type = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_SPDIFIN_AUDIO_TYPE);

    if (type >= LPCM && type <= PAUSE) {
        return type;
    } else {
        return LPCM;
    }
}

static int audio_pcpd_monitor_enable(struct aml_mixer_handle *mixer_handle, int enable)
{
    aml_mixer_ctrl_set_int(mixer_handle, AML_MIXER_ID_AUDIO_PCPD_MONITOR_ENABLE, enable);
    return 0;
}

static int audio_pcpd_monitor_format_detection(struct aml_mixer_handle *mixer_handle)
{
    int type = 0;

    type = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_AUDIO_PCPD_MONITOR_DATA_TYPE);

    if (type >= LPCM && type <= PAUSE) {
        return type;
    } else {
        return LPCM;
    }
}

static int spdifin_audio_format_detection(struct aml_mixer_handle *mixer_handle)
{
    int type = 0;

    type = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_SPDIFIN_AUDIO_TYPE);

    if (type >= LPCM && type <= PAUSE) {
        return type;
    } else {
        return NOT_READY;
    }
}

/*
 * Extracts the relevant bits of the specified length from the string based on the offset address
 */
static size_t extract_bits(const char* buffer, size_t extract_bits_offset, size_t extract_bits_len) {
    int i = 0;
    size_t ret = 0;
    char mask = 0xFF;
    int offset_divisor = (int)extract_bits_offset / 8;
    int offset_remainder = (int)extract_bits_offset % 8;
    int len_divisor = 0;
    int len_remainder = 0;
    if (buffer == NULL) {
        ALOGE("%s, illegal param buffer, it is null", __FUNCTION__);
        return 0;
    }
    //ALOGD("%s, extract_bits_offset = %d, extract_bits_len = %d, offset_divisor = %d, offset_remainder = %d",
    //    __FUNCTION__, extract_bits_offset, extract_bits_len, offset_divisor, offset_remainder);
    char *temp_pointer = (char *)buffer;
    temp_pointer += offset_divisor;
    if (8 - offset_remainder >= (int)extract_bits_len) {
        ret = (temp_pointer[0] & (mask >> offset_remainder)) >> (8 - offset_remainder - (int)extract_bits_len);
        //ALOGD("%s, ret = %#x", __FUNCTION__, ret);
        return ret;
    }
    len_divisor = (extract_bits_len - (8 - offset_remainder)) / 8;
    len_remainder = (extract_bits_len - (8 - offset_remainder)) % 8;
    //ALOGD("%s, len_divisor = %d, len_remainder = %d", __FUNCTION__,  len_divisor, len_remainder);
    for (i = (len_divisor + 1); i >= 0; i--) {
        if (i == (len_divisor + 1)) {
            ret |= (temp_pointer[i] >> (8 - len_remainder));
        } else if (i == 0) {
            ret |= ((temp_pointer[i] & (mask >> offset_remainder)) << ((len_divisor - i) * 8 + len_remainder));
        } else {
            ret |= (temp_pointer[i] << ((len_divisor - i) * 8 + len_remainder));
        }
    }
    //ALOGD("%s, ret = %#x", __FUNCTION__, ret);
    return ret;
}

int get_dts_stream_channels(const char *buffer, size_t buffer_size) {
    int i = 0;
    int count = 0;
    int pos_iec_header = 0;
    bool little_end = false;
    size_t frame_header_len = 8;
    char *temp_buffer = NULL;
    char temp_ch;
    int channels = 0;
    int lfe = 0;
    size_t amode = 0;
    size_t lfe_value = 0;
    size_t bytes = 0;

    pos_iec_header = seek_61937_sync_word((char *)buffer, (int)buffer_size);
    if (pos_iec_header < 0) {
        return -1;
    }

    bytes = buffer_size - (size_t)pos_iec_header;
    if (buffer_size > 6) {
        //case of DTS type IV, have 12 bytes of IEC_DTS_HD_APPEND
        if (((buffer[pos_iec_header + 4] & 0x1f) == IEC61937_DTSHD)
            || ((buffer[pos_iec_header + 5] & 0x1f) == IEC61937_DTSHD)) {
            frame_header_len += 12;
        }
    }

    //IEC Header + 15 Byte Bitstream Header(120 bits)
    if (bytes < (frame_header_len + 15)) {
        ALOGE("%s, illegal param bytes(%zu)", __FUNCTION__, bytes);
        return -1;
    }
    temp_buffer = (char *)aml_audio_malloc(sizeof(char) * bytes);
    if (temp_buffer == NULL) {
        ALOGE("%s, malloc error", __FUNCTION__);
        return -1;
    }
    memset(temp_buffer, '\0', sizeof(char) * bytes);
    memcpy(temp_buffer, buffer + pos_iec_header, bytes);

    if (temp_buffer[0] == 0xf8 && temp_buffer[1] == 0x72 && temp_buffer[2] == 0x4e && temp_buffer[3] == 0x1f) {
        little_end = true;
    }
    //ALOGD("%s, little_end = %d", __FUNCTION__, little_end);
    if (!little_end) {
        if ((bytes - frame_header_len) % 2 == 0) {
            count = bytes - frame_header_len;
        } else {
            count = bytes - frame_header_len - 1;
        }

        //DTS frame header maybe 11 bytes, and align 2 bytes
        /*coverity[dead_error_line]*/
        count = (count > 12) ? 12 : count;
        for (i = 0; i < count; i+=2) {
            temp_ch = temp_buffer[frame_header_len + i];
            temp_buffer[frame_header_len + i] = temp_buffer[frame_header_len + i + 1];
            temp_buffer[frame_header_len + i + 1] = temp_ch;
        }
    }

    if (!((temp_buffer[frame_header_len + 0] == 0x7F
            && temp_buffer[frame_header_len + 1] == 0xFE
            && temp_buffer[frame_header_len + 2] == 0x80
            && temp_buffer[frame_header_len + 3] == 0x01))) {
        ALOGE("%s, illegal synchronization", __FUNCTION__);
        goto exit;
    } else {
        //ALOGI("%s, right synchronization", __FUNCTION__);
    }
    amode = extract_bits((const char*)(temp_buffer + frame_header_len), 60, 6);
    if (amode == 0x0) {
        channels = 1;
    } else if ((amode == 0x1) || (amode == 0x2) || (amode == 0x3) || (amode == 0x4)) {
        channels = 2;
    } else if ((amode == 0x5) || (amode == 0x6)) {
        channels = 3;
    } else if ((amode == 0x7) || (amode == 0x8)) {
        channels = 4;
    } else if (amode == 0x9) {
        channels = 5;
    } else if ((amode == 0xa) || (amode == 0xb) || (amode == 0xc)) {
        channels = 6;
    } else if (amode == 0xd) {
        channels = 7;
    } else if ((amode == 0xe) || (amode == 0xf)) {
        channels = 8;
    } else {
        ALOGE("%s, amode user defined", __FUNCTION__);
        goto exit;
    }
    lfe_value = extract_bits((const char*)(temp_buffer + frame_header_len), 85, 2);
    if (lfe_value == 0x0) {
        lfe = 0;
    } else if ((lfe_value == 1) || (lfe_value == 2)) {
        lfe = 1;
    } else {
        ALOGE("%s, invalid lfe value", __FUNCTION__);
        goto exit;
    }

    aml_audio_free(temp_buffer);
    //ALOGD("%s, channels = %d, lfe = %d", __FUNCTION__, channels, lfe);
    return (channels + lfe);

exit:
    if (temp_buffer != NULL) {
        aml_audio_free(temp_buffer);
        temp_buffer = NULL;
    }
    return -1;
}

int audio_type_parse(audio_type_parse_t *status, void *buffer, size_t bytes, int *package_size,
        audio_channel_mask_t *cur_ch_mask)
{
    int pos_sync_word = -1, pos_dtscd_sync_word = -1;
    char *temp_buffer = (char*)buffer;
    enum audio_type AudioType = LPCM;
    uint32_t *tmp_pc = NULL;
    uint32_t pc = 0;
    uint32_t tmp = 0;
    static unsigned int _dts_cd_sync_count = 0;
    static unsigned int _dtscd_checked_bytes = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)aml_adev_get_handle();

    //DoDumpData(temp_buffer, bytes, CC_DUMP_SRC_TYPE_INPUT_PARSE);
    pos_sync_word = seek_61937_sync_word((char*)temp_buffer, bytes);
    if (pos_sync_word >= 0) {
        tmp_pc = (uint32_t*)(temp_buffer + pos_sync_word + 4);
        pc = *tmp_pc;
        *cur_ch_mask = AUDIO_CHANNEL_OUT_STEREO;
        /*Value of 0-4bit is data type*/
        switch (pc & 0x1f) {
        case IEC61937_NULL:
            AudioType = MUTE;
            // not defined, suggestion is 4096 samples must have one
            *package_size = 4096 * 4;
            break;
        case IEC61937_AC3:
            AudioType = AC3;
            /* *cur_ch_mask = get_dolby_channel_mask((const unsigned char *)(temp_buffer + pos_sync_word + 8),
                    (bytes - pos_sync_word - 8));
            ALOGV("%d channel mask %#x", __LINE__, *cur_ch_mask);*/
            *package_size = AC3_PERIOD_SIZE;
            break;
        case IEC61937_EAC3:
            AudioType = EAC3;
            /* *cur_ch_mask = get_dolby_channel_mask((const unsigned char *)(temp_buffer + pos_sync_word + 8),
                    (bytes - pos_sync_word - 8));
            ALOGV("%d channel mask %#x", __LINE__, *cur_ch_mask);*/
            *package_size = EAC3_PERIOD_SIZE;
            break;
        case IEC61937_DTS1:
            AudioType = DTS;
            *package_size = DTS_TYPE_I_PERIOD_SIZE;
            break;
        case IEC61937_DTS2:
            AudioType = DTS;
            *package_size = DTS_TYPE_II_PERIOD_SIZE;
            break;
        case IEC61937_DTS3:
            AudioType = DTS;
            *package_size = DTS_TYPE_III_PERIOD_SIZE;
            break;
        case IEC61937_DTSHD:
            /*Value of 8-10bit is framesize*/
            tmp = (pc & 0x7ff) >> 8;
            AudioType = DTSHD;
            /*refer to IEC 61937-5 pdf, table 6*/
            *package_size = DTS_TYPE_IV_PERIOD_SIZE << tmp ;
            break;
        case IEC61937_MAT:
            AudioType = MAT;
            *package_size = MAT_PERIOD_SIZE;
            break;
        case IEC61937_PAUSE:
            AudioType = PAUSE;
            // Not defined, set it as 4096*4
            *package_size = 4096 * 4;
            break;
        case IEC61937_MPEGH:
            /* The operation mode of an IEC 61937 transmission is specified by the Pc word of the
             * header. The bits 0 – 6 specify the payload type and operation mode.
             *      - Bits 0 – 4 of Pc set to decimal 25 and bits 5 – 6 of Pc set to decimal 0 specify
             *          MPEG-H 3D Audio and
             *      - bits 0 – 4 of Pc set to decimal 25 and bits 5 – 6 of Pc set to decimal 1 specify
             *          MPEG-H 3D Audio high bitrate (HBR). In case of MPEG-H 3D Audio HBR bits
             *          11 – 12 of Pc specify the multiple (2, 4, 8 or 16) of the data rate compared to
             *          non-HBR mode.
             */
            AudioType = MPEGH;
            *package_size = 1024 * 4;
            if ((pc>>5)&0x3) {//is HBR
                tmp = (pc>>11)&0x3;
                *package_size = *package_size << (tmp+1);
                AM_LOGV("is_HBR(%d) multiple(%d) *package_size(%d)", (pc>>5)&0x3, 1 << (tmp+1), *package_size);
            }
            break;
        default:
            AudioType = LPCM;
            break;
        }
        _dts_cd_sync_count = 0;
        _dtscd_checked_bytes = 0;
        ALOGV("%s() data format: %d, *package_size %d, input size %zu\n",
              __FUNCTION__, AudioType, *package_size, bytes);
    } else {
        pos_dtscd_sync_word = seek_dts_cd_sync_word((unsigned char*)temp_buffer, bytes);
        if (pos_dtscd_sync_word >= 0) {
            do {
                ///< Check it was found the first time
                if (_dts_cd_sync_count < 1) {
                    _dtscd_checked_bytes += (bytes - pos_dtscd_sync_word);
                    _dts_cd_sync_count++;
                    break;
                }

                ///< Check if the framesize of dtscd is aligned.
                _dtscd_checked_bytes += pos_dtscd_sync_word;
                if (_dtscd_checked_bytes == DTSCD_FRAMESIZE1 || _dtscd_checked_bytes == DTSCD_FRAMESIZE2) {
                    AudioType = DTSCD;
                    *package_size = 4096 * 2;
                    ALOGV("%s() %d data format: %d *package_size %d\n", __FUNCTION__, __LINE__, AudioType, *package_size);
                    return AudioType;
                } else {
                    _dtscd_checked_bytes = 0;   // Invalid dtscd framesize, clear
                    _dts_cd_sync_count = 0;
                }

            } while (0);

        } else {
            if (_dts_cd_sync_count > 0) { // Incoming dtscd frames may be truncated, need to accumulate.
                _dtscd_checked_bytes += bytes;
                if (_dtscd_checked_bytes > DTSCD_FRAMESIZE2) {
                    _dtscd_checked_bytes = 0;   // Invalid dtscd framesize, clear
                    _dts_cd_sync_count = 0;
                }
            }
        }

        if (status) {
            int value = aml_mixer_ctrl_get_int(status->mixer_handle, AML_MIXER_ID_HDMIIN_NONAUDIO);
            int stable = aml_mixer_ctrl_get_int (status->mixer_handle, AML_MIXER_ID_HDMI_IN_AUDIO_STABLE);
            if (stable && (value == 1) && (status->audio_samplerate == status->pre_audio_samplerate)) {
                AudioType = status->audio_type;
            }
            status->pre_audio_samplerate = status->audio_samplerate;
        }
    }
    return AudioType;
}

void audio_pcpd_format_detect(audio_type_parse_t *status)
{
    audio_type_parse_t *audio_type_status = status;
    int cur_type = LPCM;

    if (!audio_type_status) {
        return;
    }

    if (audio_type_status->pcpd_monitor_flag) {
        cur_type = audio_pcpd_monitor_format_detection(audio_type_status->mixer_handle);
        if (cur_type != LPCM) {
            audio_type_status->cur_audio_type = cur_type;

            if (audio_type_status->audio_type == LPCM && audio_type_status->cur_audio_type != LPCM) {
                ALOGI("%s() PcPd Monitor raw data found: type(%d)\n", __FUNCTION__, audio_type_status->cur_audio_type);
                enable_HW_resample(audio_type_status->mixer_handle, HW_RESAMPLE_DISABLE);
            }

            if (audio_type_status->audio_type != audio_type_status->cur_audio_type) {
                audio_type_status->fmt_change = true;
            }

            audio_type_status->audio_type = audio_type_status->cur_audio_type;
        }
    }
}

int audio_raw_data_parse(audio_type_parse_t *status, void *buffer, size_t bytes)
{

    audio_type_parse_t *audio_type_status = status;

    audio_type_status->cur_audio_type = audio_type_parse(audio_type_status, buffer, bytes, &(audio_type_status->package_size),
                                                &(audio_type_status->out_ch_mask));
    if (audio_type_status->audio_type == audio_type_status->cur_audio_type) {
        audio_type_status->read_bytes = 0;
        return audio_type_status->audio_type;
    }
    if (audio_type_status->audio_type != LPCM && audio_type_status->cur_audio_type == LPCM) {
        /* check 2 period size of IEC61937 burst data to find syncword*/
        if (audio_type_status->read_bytes > (audio_type_status->package_size * 2)) {
            audio_type_status->audio_type = audio_type_status->cur_audio_type;
            audio_type_status->read_bytes = 0;
            ALOGI("Change from raw data to pcm\n");
        }
        audio_type_status->read_bytes += bytes;
    } else {
        /* if find 61937 syncword or raw audio type changed,
        immediately update audio type*/
        audio_type_status->audio_type = audio_type_status->cur_audio_type;
        audio_type_status->read_bytes = 0;
        AM_LOGI("Raw data type(%d)\n", audio_type_status->audio_type);
    }
    return audio_type_status->audio_type;
}

static int get_config_by_params(struct pcm_config *config_in, bool normal_pcm)
{
    if (normal_pcm) {
        config_in->channels = 2;
    } else {
        /* HBR I2S 8 channel */
        config_in->channels = 8;
    }

    config_in->rate = 48000;
    config_in->format = PCM_FORMAT_S16_LE;
    config_in->period_size = PARSER_DEFAULT_PERIOD_SIZE;
    config_in->period_count = 16;

    return 0;
}

static int audio_type_parse_init(audio_type_parse_t *status)
{
    audio_type_parse_t *audio_type_status = status;
    struct aml_mixer_handle *mixer_handle = audio_type_status->mixer_handle;
    struct pcm_config *config_in = &(audio_type_status->config_in);
    struct pcm *in;
    int ret, bytes;
    int port = 0;

    if (audio_type_status->input_dev == AUDIO_DEVICE_IN_HDMI &&
            get_hdmiin_audio_mode(mixer_handle) == HDMIIN_MODE_I2S) {
        port = PORT_I2S4PARSER;
        audio_type_status->soft_parser = 1;
    } else {
        port = PORT_I2S;
    }
    audio_type_status->card = (unsigned int)alsa_device_get_card_index();
    audio_type_status->device = (unsigned int)alsa_device_update_pcm_index(port, CAPTURE);
    audio_type_status->flags = PCM_IN;

    get_config_by_params(&audio_type_status->config_in, 1);
    bytes = config_in->period_size * config_in->channels * 2;
    audio_type_status->period_bytes = bytes;

    /*malloc max audio type size, save last 3 byte*/
    audio_type_status->parse_buffer = (char*) aml_audio_malloc(sizeof(char) * (bytes + 16));
    if (NULL == audio_type_status->parse_buffer) {
        ALOGE("%s, no memory\n", __FUNCTION__);
        return -1;
    }

    if (audio_type_status->soft_parser) {
        in = pcm_open(audio_type_status->card, audio_type_status->device,
                      PCM_IN | PCM_NONBLOCK | PCM_MMAP, &audio_type_status->config_in);
        if (!pcm_is_ready(in)) {
            ALOGE("open device failed: %s\n", pcm_get_error(in));
            pcm_close(in);
            ret = -ENXIO;
            goto error;
        }
        audio_type_status->in = in;
    }
    enable_HW_resample(mixer_handle, HW_RESAMPLE_48K);

    ALOGD("init parser success: (%d), (%d), (%p)",
          audio_type_status->card, audio_type_status->device, audio_type_status->in);
    return 0;
error:
    aml_audio_free(audio_type_status->parse_buffer);
    return -1;
}

static int audio_type_parse_release(audio_type_parse_t *status)
{
    audio_type_parse_t *audio_type_status = status;

    if (audio_type_status->soft_parser && audio_type_status->in) {
        pcm_close(audio_type_status->in);
        audio_type_status->in = NULL;
    }
    aml_audio_free(audio_type_status->parse_buffer);

    return 0;
}

static int audio_transfer_samplerate (int hw_sr)
{
    int samplerate;
    switch (hw_sr) {
    case HW_32K:
        samplerate = 32000;
        break;
    case HW_44K:
        samplerate = 44100;
        break;
    case HW_48K:
        samplerate = 48000;
        break;
    case HW_88K:
        samplerate = 88000;
        break;
    case HW_96K:
        samplerate = 96000;
        break;
    case HW_176K:
        samplerate = 176000;
        break;
    case HW_192K:
        samplerate = 192000;
        break;
    default:
        samplerate = 48000;
        break;
    }
    return samplerate;
}

static int update_audio_type(audio_type_parse_t *status, int update_bytes, int sr)
{
    audio_type_parse_t *audio_type_status = status;
    struct aml_mixer_handle *mixer_handle = audio_type_status->mixer_handle;
    struct pcm_config *config_in = &(audio_type_status->config_in);

    if (audio_type_status->audio_type == audio_type_status->cur_audio_type) {
        audio_type_status->read_bytes = 0;
        return 0;
    }
    if (audio_type_status->audio_type != LPCM && audio_type_status->cur_audio_type == LPCM) {
        /* check 2 period size of IEC61937 burst data to find syncword*/
        if (audio_type_status->read_bytes > (audio_type_status->package_size * 2)) {
            audio_type_status->audio_type = audio_type_status->cur_audio_type;
            audio_type_status->read_bytes = 0;
            AM_LOGI("package_size:%d no IEC61937 header found, PCM data!", audio_type_status->package_size);
            enable_HW_resample(mixer_handle, sr);
            AM_LOGD("Reset hdmiin/spdifin audio resample sr to %d\n", sr);
        }
        audio_type_status->read_bytes += update_bytes;
    } else {
        /* if find 61937 syncword or raw audio type changed,
        immediately update audio type*/
        audio_type_status->audio_type = audio_type_status->cur_audio_type;
        audio_type_status->read_bytes = 0;
        AM_LOGI("Raw data found: type(%d)\n", audio_type_status->audio_type);
        enable_HW_resample(mixer_handle, HW_RESAMPLE_DISABLE);
        AM_LOGD("Reset hdmiin/spdifin audio resample disable\n");
    }
    return 0;
}

static int reconfig_pcm_by_packet_type(audio_type_parse_t *audio_type_status,
            hdmiin_audio_packet_t cur_audio_packet)
{
    hdmiin_audio_packet_t last_packet_type = audio_type_status->hdmi_packet;
    bool reopen = false;

    if (cur_audio_packet == AUDIO_PACKET_HBR &&
        (last_packet_type == AUDIO_PACKET_AUDS || last_packet_type == AUDIO_PACKET_NONE)) {
        get_config_by_params(&audio_type_status->config_in, 0);
        reopen = true;
    } else if (cur_audio_packet == AUDIO_PACKET_AUDS && last_packet_type == AUDIO_PACKET_HBR) {
        get_config_by_params(&audio_type_status->config_in, 1);
        reopen = true;
    }

    if (reopen) {
        struct pcm *in = NULL;

        if (audio_type_status->in) {
            pcm_close(audio_type_status->in);
            audio_type_status->in = NULL;
        }

        ALOGI("%s(), reopen channels %d", __func__, audio_type_status->config_in.channels);
        in = pcm_open(audio_type_status->card, audio_type_status->device,
                      PCM_IN | PCM_NONBLOCK | PCM_MMAP, &audio_type_status->config_in);
        if (!pcm_is_ready(in)) {
            ALOGE("open device failed: %s\n", pcm_get_error(in));
            pcm_close(in);
            return -EINVAL;
        }
        ALOGI("---HDMI Format Switch [audio_packet pre:%d->cur:%d]", audio_type_status->hdmi_packet, cur_audio_packet);
        audio_type_status->in = in;
        audio_type_status->hdmi_packet = cur_audio_packet;
    }

    return 0;
}

static void update_earc_type_parser_status(audio_type_parse_t *type_parser, enum audio_type type)
{
    bool mute = eArcIn_get_cs_mute(type_parser->mixer_handle);
    /* if mute, only set flag as muting is done by driver;
     * if unmute, after type is reliable then start unmuting flow.
     */
    if (mute) {
        type_parser->earc_mute = mute;
    } else if (type_parser->earc_mute && type != NOT_READY) {
        type_parser->fmt_change = true;
        type_parser->earc_mute = mute;
        AM_LOGI("earc unmute reset\n");
    }

    if (!is_earcrx_stable(type_parser->mixer_handle))
        type_parser->fmt_change = true;

    if (type != NOT_READY)
        type_parser->cur_audio_type = type;
    if (type_parser->audio_type != type_parser->cur_audio_type) {
        type_parser->fmt_change = true;
        AM_LOGI("format_change: type %d->%d", type_parser->audio_type, type_parser->cur_audio_type);
    }
}

static int resample_source_transfer_device_in(eMixerAudioResampleSource src)
{
    audio_devices_t dev;

    switch (src) {
    case RESAMPLE_FROM_FRHDMIRX:
    case RESAMPLE_FROM_TDMIN_B:
        dev = AUDIO_DEVICE_IN_HDMI;
        break;
    case RESAMPLE_FROM_EARCRX_DMAC:
        dev = AUDIO_DEVICE_IN_HDMI_ARC;
        break;
    case RESAMPLE_FROM_SPDIFIN:
        dev = AUDIO_DEVICE_IN_SPDIF;
        break;
    default:
        dev = AUDIO_DEVICE_IN_HDMI;
        break;
    }

    return dev;
}

static int check_anti_drift_function(audio_type_parse_t *type_parser)
{
    int ret = 0;

    if (type_parser->input_dev == AUDIO_DEVICE_IN_HDMI_ARC) {
        enum locker_input_type locker_type = aml_mixer_ctrl_get_int(type_parser->mixer_handle, AML_MIXER_ID_EARC_RX_ATTENDED_TYPE);

        if (!is_clk_synchronizer_input_type_valid(locker_type)) {
            AM_LOGE("INVALID locker input type %d", locker_type);
            ret = -EINVAL;
            goto err;
        }

        if (type_parser->locker_type != locker_type) {
            type_parser->locker_type = locker_type;
            if (type_parser->clk_sync) {
                audio_clk_synchronizer_release(type_parser->clk_sync);
                type_parser->clk_sync = NULL;
            }
        }

        /* check to init clk synchronization */
        if (type_parser->clk_sync == NULL && type_parser->locker_type == LOCKER_INPUT_ARC) {
            type_parser->clk_sync = audio_clk_synchronizer_init_start(type_parser->mixer_handle, locker_type);
        }

        if (type_parser->clk_sync == NULL)
            goto exit;

        if (type_parser->locker_reset) {
            audio_clk_synchronizer_reset(type_parser->clk_sync);
            type_parser->locker_reset = false;
        }

        /* LPCM type will be synchronized by HW resampler */
        if (type_parser->audio_type != LPCM) {
            audio_clk_synchronizer_processing(type_parser->clk_sync);
        }
    }
    return 0;

err:
    if (type_parser->clk_sync) {
        audio_clk_synchronizer_release(type_parser->clk_sync);
        type_parser->clk_sync = NULL;
    }
exit:
    return ret;
}

static int audio_check_and_update_hw_resample(audio_type_parse_t *audio_parser,
                    int hw_resample_samplerate,  bool is_pcm_signal)
{
    bool is_changed = false;
    int new_hw_resample_samplerate = -1;

    //signal format changed, to update hw resample
    if (is_pcm_signal != audio_parser->is_pcm_signal) {
        is_changed = true;
        if (is_pcm_signal) {
            new_hw_resample_samplerate = hw_resample_samplerate;
        } else {
            new_hw_resample_samplerate = HW_RESAMPLE_DISABLE;
        }
        audio_parser->is_pcm_signal = is_pcm_signal;
        goto update_hw_resample;
    }

    //only pcm signal, sample rate changed to update hw resample
    if (is_pcm_signal && hw_resample_samplerate != audio_parser->hw_resample_samplerate) {
        is_changed = true;
        new_hw_resample_samplerate = hw_resample_samplerate;
    }

update_hw_resample:
    if (is_changed) {
        enable_HW_resample(audio_parser->mixer_handle, new_hw_resample_samplerate);

        AM_LOGI("Reset hdmiin/spdifin audio hw resample sr from %d to %d, is_pcm_signal:%d audio_type:%d\n",
                audio_parser->hw_resample_samplerate, new_hw_resample_samplerate, is_pcm_signal, audio_parser->audio_type);
        audio_parser->hw_resample_samplerate = new_hw_resample_samplerate;
    }
    return 0;
}

#define WAIT_COUNT_MAX 10
static void* audio_type_parse_threadloop(void *data)
{
    audio_type_parse_t *audio_type_status = (audio_type_parse_t *)data;
    int bytes, ret = -1;
    int cur_samplerate = HW_RESAMPLE_DISABLE;
    int last_samplerate = HW_RESAMPLE_DISABLE, last_cur_samplerate = HW_RESAMPLE_DISABLE;
    hdmiin_audio_packet_t cur_audio_packet = AUDIO_PACKET_NONE;
    int read_bytes = 0, read_back, nodata_count;
    int type = LPCM, bit_depth = -1;
    eMixerAudioResampleSource resamplesource;
    unsigned int read_frames = 0;
    int cur_data_type = -1;
    bool is_pcm_signal = false;
    int cur_ch_count = -1;
    int channel_allocation = -1;

    /* check whether pcpd monitor module is enable */
    int chip_with_pcpd_monitor = aml_mixer_ctrl_get_int(audio_type_status->mixer_handle, AML_MIXER_ID_AUDIO_PCPD_MONITOR_ENABLE);
    if (chip_with_pcpd_monitor >= 0) {
        audio_pcpd_monitor_enable(audio_type_status->mixer_handle, 1);
        audio_type_status->pcpd_monitor_flag = true;
    } else {
        audio_type_status->pcpd_monitor_flag = false;
    }

    ret = audio_type_parse_init(audio_type_status);
    if (ret < 0) {
        ALOGE("fail to init parser\n");
        return ((void *) 0);
    }

    prctl(PR_SET_NAME, (unsigned long)"audio_type_parse");

    audio_type_status->fmt_change = false;
    bytes = audio_type_status->period_bytes;

    ALOGV("Start thread loop for android audio data parse! data = %p, bytes = %d, in = %p\n",
          data, bytes, audio_type_status->in);

    if (audio_type_status->input_dev == AUDIO_DEVICE_IN_HDMI) {
        eMixerAudioResampleSource resample_src = RESAMPLE_FROM_FRHDMIRX;
        if (get_hdmiin_audio_mode(audio_type_status->mixer_handle) == HDMIIN_MODE_I2S) {
            resample_src = RESAMPLE_FROM_TDMIN_B;
        }
        cur_samplerate = set_resample_source(audio_type_status->mixer_handle, resample_src);
    } else if (audio_type_status->input_dev == AUDIO_DEVICE_IN_HDMI_ARC) {
        cur_samplerate = set_resample_source(audio_type_status->mixer_handle, RESAMPLE_FROM_EARCRX_DMAC);
        audio_type_status->earcrx_hw_resample = is_earcrx_support_hw_multi_ch_resample(audio_type_status->mixer_handle);
    } else if (audio_type_status->input_dev == AUDIO_DEVICE_IN_SPDIF) {
        cur_samplerate = set_resample_source(audio_type_status->mixer_handle, RESAMPLE_FROM_SPDIFIN);
    }

    while (audio_type_status->running_flag) {
        bool bypass_hw_resample = false;
        check_anti_drift_function(audio_type_status);
        switch (audio_type_status->input_dev) {
        case AUDIO_DEVICE_IN_HDMI:
            cur_audio_packet = get_hdmiin_audio_packet(audio_type_status->mixer_handle);
            cur_samplerate = get_hdmiin_samplerate(audio_type_status->mixer_handle);
            audio_type_status->audio_samplerate = audio_transfer_samplerate(cur_samplerate);
            cur_data_type = aml_mixer_ctrl_get_int(audio_type_status->mixer_handle, AML_MIXER_ID_HDMIIN_NONAUDIO);
            is_pcm_signal = (audio_type_status->audio_type == LPCM && cur_data_type == DATA_PCM);
            cur_ch_count = get_hdmiin_channel(audio_type_status->mixer_handle);
            channel_allocation = get_hdmiin_channel_allocation(audio_type_status->mixer_handle);
            if (is_pcm_signal && (audio_type_status->chann_allocation != channel_allocation && channel_allocation >= 0)) {
                AM_LOGI(" hdmiin channel allocation change from %d to %d", audio_type_status->chann_allocation, channel_allocation);
                audio_type_status->chann_allocation = channel_allocation;

                if (cur_ch_count != audio_type_status->in_channel_count || cur_ch_count > 2) {
                    audio_type_status->in_ch_mask = ca_to_android_channel_in_mask(channel_allocation);
                    audio_type_status->out_ch_mask = ca_to_android_channel_out_mask(channel_allocation);
                } else {
                    audio_type_status->in_ch_mask = AUDIO_CHANNEL_IN_STEREO;
                    audio_type_status->out_ch_mask = AUDIO_CHANNEL_OUT_STEREO;
                }

                audio_type_status->in_channel_count = cur_ch_count;
                audio_type_status->fmt_change = true;
                AM_LOGI(" audio_type_status->audio_type:%d cur_data_type:%d audio_samplerate:%d in_ch_mask:0x%x out_ch_mask:0x%x channel_count:%d  channel_allocation:%d (Hex:0x%x)",
                    audio_type_status->audio_type, cur_data_type, audio_type_status->audio_samplerate, audio_type_status->in_ch_mask,  audio_type_status->out_ch_mask, cur_ch_count, channel_allocation, channel_allocation);
            } else if (channel_allocation < 0) {
                audio_type_status->in_ch_mask = AUDIO_CHANNEL_IN_STEREO;
                audio_type_status->out_ch_mask = AUDIO_CHANNEL_OUT_STEREO;
                audio_type_status->in_channel_count = 2;
                audio_type_status->chann_allocation = channel_allocation;
            }
            break;
        case AUDIO_DEVICE_IN_HDMI_ARC:
            cur_samplerate = get_eArcIn_samplerate(audio_type_status->mixer_handle);
            audio_type_status->audio_samplerate = audio_transfer_samplerate(cur_samplerate);
            type = earc_coding_type_to_codec(eArcIn_coding_type_detection(audio_type_status->mixer_handle));
            bit_depth = eArcIn_get_bit_depth_detection(audio_type_status->mixer_handle);
            // bypass multi-pcm HW resample, as some earcrx do not support
            if (type == MULTICH_LPCM && !audio_type_status->earcrx_hw_resample)
                bypass_hw_resample = true;

            if (type == MULTICH_LPCM) {
                channel_allocation = get_arcin_ca(audio_type_status->mixer_handle);
                if (audio_type_status->chann_allocation != channel_allocation) {
                    AM_LOGI("earc ca change from %d to %d", audio_type_status->chann_allocation, channel_allocation);
                    audio_type_status->chann_allocation = channel_allocation;
                    audio_type_status->in_ch_mask = ca_to_android_channel_in_mask(channel_allocation);
                    audio_type_status->out_ch_mask = ca_to_android_channel_out_mask(channel_allocation);
                    audio_type_status->fmt_change = true;
                }
            }
            //valid value of bit depth are 16/20/24.
            if (bit_depth > 0 && audio_type_status->audio_bit_depth != bit_depth) {
                AM_LOGI("audio_bit_depth change from %d to %d", audio_type_status->audio_bit_depth, bit_depth);
                audio_type_status->audio_bit_depth = bit_depth;
            }
            // Disable HW resampler by raw data flag if chip doesn't support multi-ch resampler.
            if (bypass_hw_resample)
                is_pcm_signal = false;
            else
                is_pcm_signal = (audio_type_status->audio_type == LPCM) || (audio_type_status->audio_type == MULTICH_LPCM);
            break;
        case AUDIO_DEVICE_IN_SPDIF:
            cur_samplerate = get_spdifin_samplerate(audio_type_status->mixer_handle);
            is_pcm_signal = audio_type_status->audio_type == LPCM;
            break;
        default:
            AM_LOGW(" invalid input_dev:0x%x", audio_type_status->input_dev);
            break;
        };

        AM_LOGV(" input_dev:0x%x cur_samplerate:%d, type:%d, bit_depth:%d",
            audio_type_status->input_dev, audio_type_status->audio_samplerate, type, bit_depth);

        if (cur_samplerate == -1) {
            //some source device(DVD) not send data continuously, for example switch signal or home/idle page.
            AM_LOGV("get samplerate is %d from mixer control, change to 48k. ", cur_samplerate);
            cur_samplerate = HW_RESAMPLE_48K;
            audio_type_status->audio_samplerate = audio_transfer_samplerate(cur_samplerate);
        }

        /* check hdmiin audio input sr and reset hw resample
         * if type is NOT_READY, it is only for earc rx, and
         * it shows that stream is unstable, don't update sample rate.
         */
        if (cur_samplerate != last_cur_samplerate && cur_samplerate != HW_RESAMPLE_DISABLE &&
                !bypass_hw_resample) {
            if (type != NOT_READY) {
                last_cur_samplerate = cur_samplerate;
                if (audio_type_status->clk_sync) {
                    audio_clk_synchronizer_set_input_samplerate(audio_type_status->clk_sync, audio_type_status->audio_samplerate);
                    AM_LOGI("update clk sync locker input samplerate: %d", audio_type_status->audio_samplerate);
                }
            }
        }

        audio_check_and_update_hw_resample(audio_type_status, cur_samplerate, is_pcm_signal);

        if (audio_type_status->soft_parser && audio_type_status->in) {
            if (cur_audio_packet != AUDIO_PACKET_NONE &&
                    audio_type_status->hdmi_packet != cur_audio_packet) {
                reconfig_pcm_by_packet_type(audio_type_status, cur_audio_packet);
            }

            //sw audio format detection.
            if (cur_samplerate == HW_RESAMPLE_192K) {
                read_bytes = bytes * 4;
                if (read_bytes > audio_type_status->period_bytes) {
                    audio_type_status->parse_buffer = aml_audio_realloc(audio_type_status->parse_buffer, read_bytes + 16);
                    audio_type_status->period_bytes = read_bytes;
                }
            } else {
                read_bytes = bytes;
            }
            /* non-blocking read prevent 10s stuck when switching TV sources */
            nodata_count = 0;
            read_back = 0;
            while (read_back < read_bytes && audio_type_status->running_flag) {
                read_frames = pcm_bytes_to_frames(audio_type_status->in, read_bytes - read_back);
                ret = pcm_readi(audio_type_status->in,
                        audio_type_status->parse_buffer + read_back + 3, read_frames);
                if (ret >= 0) {
                    nodata_count = 0;
                    if (read_back + ret > audio_type_status->period_bytes) {
                        AM_LOGW("overflow buffer read_cnt:%d ret:%d period_bytes:%d need:%d", read_back, ret, audio_type_status->period_bytes, read_bytes);
                        read_back = audio_type_status->period_bytes;
                    } else {
                        read_back += pcm_frames_to_bytes(audio_type_status->in, ret);
                    }
                } else if (errno != EAGAIN) {
                    ALOGD("%s:%d, pcm_read fail, ret:%#x, error info:%s",
                        __func__, __LINE__, ret, strerror(errno));
                    memset(audio_type_status->parse_buffer + 3, 0, read_bytes);
                    break;
                } else {
                    if (nodata_count >= WAIT_COUNT_MAX) {
                        nodata_count = 0;
                        //AM_LOGW("aml_alsa_input_read immediate return");
                        memset(audio_type_status->parse_buffer + 3, 0, bytes);
                        break;
                    }
                    nodata_count++;
                    usleep((read_bytes - read_back) * 1000 / 4 / 48 / 2);
                }
            }

            if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                aml_dump_audio_bitstreams("/data/vendor/audiohal/tv_parser.raw", audio_type_status->parse_buffer + 3, read_bytes);
            }

            if (audio_type_status->pcpd_monitor_flag) {
               audio_type_status->cur_audio_type = audio_pcpd_monitor_format_detection(audio_type_status->mixer_handle);
               if (audio_type_status->audio_type == LPCM && audio_type_status->cur_audio_type != LPCM) {
                   ALOGI("%s() PcPd Monitor raw data found: type(%d)\n", __FUNCTION__, audio_type_status->cur_audio_type);
                   enable_HW_resample(audio_type_status->mixer_handle, HW_RESAMPLE_DISABLE);
               }

               if (audio_type_status->cur_audio_type >= AC3 && audio_type_status->cur_audio_type <= MAT) {
                   int pos_sync_word = -1;

                   if (audio_type_status->audio_type != audio_type_status->cur_audio_type) {
                       audio_type_status->fmt_change = true;
                       audio_type_status->audio_type = audio_type_status->cur_audio_type;
                   }
                   if (audio_type_status->fmt_change == true) {
                       pos_sync_word = seek_61937_sync_word(audio_type_status->parse_buffer, read_bytes);
                       if (pos_sync_word >= 0) {
                           audio_type_parse(audio_type_status, audio_type_status->parse_buffer,
                                               read_bytes, &(audio_type_status->package_size),
                                               &(audio_type_status->out_ch_mask));
                       }
                   }
               } else if (audio_type_status->cur_audio_type == LPCM) {
                   if (ret >= 0) {
                       audio_type_status->cur_audio_type = audio_type_parse(audio_type_status, audio_type_status->parse_buffer,
                                                           read_bytes, &(audio_type_status->package_size),
                                                           &(audio_type_status->out_ch_mask));
                       //ALOGD("cur_audio_type=%d\n", audio_type_status->cur_audio_type);
                       memcpy(audio_type_status->parse_buffer, audio_type_status->parse_buffer + read_bytes, 3);
                       update_audio_type(audio_type_status, read_bytes, cur_samplerate);
                   } else {
                       audio_type_status->cur_audio_type = LPCM;
                       audio_type_status->audio_type = audio_type_status->cur_audio_type;
                       usleep(10 * 1000);
                   }
               } else {
                   audio_type_status->read_bytes = 0;
                   audio_type_status->audio_type = audio_type_status->cur_audio_type;
               }
            } else {
               if (ret >= 0) {
                   audio_type_status->cur_audio_type = audio_type_parse(audio_type_status, audio_type_status->parse_buffer,
                                                    read_bytes, &(audio_type_status->package_size),
                                                    &(audio_type_status->out_ch_mask));
                   //ALOGD("cur_audio_type=%d\n", audio_type_status->cur_audio_type);
                   memcpy(audio_type_status->parse_buffer, audio_type_status->parse_buffer + read_bytes, 3);
                   update_audio_type(audio_type_status, read_bytes, cur_samplerate);
               } else {
                   audio_type_status->cur_audio_type = LPCM;
                   audio_type_status->audio_type = audio_type_status->cur_audio_type;
                   usleep(10 * 1000);
               }
            }
        } else {
            // get audio format from hw.
            if (audio_type_status->input_dev == AUDIO_DEVICE_IN_HDMI) {
                audio_type_status->cur_audio_type = hdmiin_audio_format_detection(audio_type_status->mixer_handle);
            } else if (audio_type_status->input_dev == AUDIO_DEVICE_IN_SPDIF) {
                type = spdifin_audio_format_detection(audio_type_status->mixer_handle);
                if (type != NOT_READY)
                    audio_type_status->cur_audio_type = type;
            } else if (audio_type_status->input_dev == AUDIO_DEVICE_IN_HDMI_ARC) {
                update_earc_type_parser_status(audio_type_status, type);
            }

            if (!is_linear_pcm_type(audio_type_status->audio_type) && is_linear_pcm_type(audio_type_status->cur_audio_type)) {
                if (!bypass_hw_resample)
                    enable_HW_resample(audio_type_status->mixer_handle, cur_samplerate);
                audio_type_status->fmt_change = true;
                AM_LOGI("RAW->PCM, format_change: type %d->%d", audio_type_status->audio_type, audio_type_status->cur_audio_type);
            } else if (is_linear_pcm_type(audio_type_status->audio_type) && !is_linear_pcm_type(audio_type_status->cur_audio_type)) {
                enable_HW_resample(audio_type_status->mixer_handle, HW_RESAMPLE_DISABLE);
                audio_type_status->fmt_change = true;
                AM_LOGI("PCM->RAW, format_change: type %d->%d", audio_type_status->audio_type, audio_type_status->cur_audio_type);
            }

            audio_type_status->audio_type = audio_type_status->cur_audio_type;
            if (audio_type_status->hdmi_packet != cur_audio_packet) {
                audio_type_status->hdmi_packet = cur_audio_packet;
            }

            usleep(10 * 1000);
            //ALOGE("fail to read bytes = %d\n", bytes);
        }
    }

    resamplesource = get_resample_source(audio_type_status->mixer_handle);
    /* if the source which get from tinymix is not same with
     * thread loop itself, can't disable resample.
     */
    if (resample_source_transfer_device_in(resamplesource) == audio_type_status->input_dev)
        enable_HW_resample(audio_type_status->mixer_handle, HW_RESAMPLE_DISABLE);
    audio_type_parse_release(audio_type_status);

    if (audio_type_status->clk_sync) {
        audio_clk_synchronizer_release(audio_type_status->clk_sync);
        audio_type_status->clk_sync = NULL;
    }
    ALOGI("Exit thread loop for audio type parse!\n");
    return ((void *) 0);
}

int audio_parse_get_audio_samplerate(audio_type_parse_t *status)
{
    if (!status) {
        ALOGE("NULL pointer of audio_type_parse_t, return default samplerate:48000\n");
        return 48000;
    }
    return status->audio_samplerate;
}

int create_pthread_for_audio_type_parse(
                     pthread_t *audio_type_parse_ThreadID,
                     void **status,
                     struct aml_mixer_handle *mixer,
                     audio_devices_t input_dev)
 {
    pthread_attr_t attr;
    struct sched_param param;
    audio_type_parse_t *audio_type_status = NULL;
    int ret;

    if (*status) {
        ALOGE("Aml TV audio format check is exist!");
        return -1;
    }

    audio_type_status = (audio_type_parse_t*) aml_audio_malloc(sizeof(audio_type_parse_t));
    if (NULL == audio_type_status) {
        ALOGE("%s, no memory\n", __FUNCTION__);
        return -1;
    }

    memset(audio_type_status, 0, sizeof(audio_type_parse_t));
    audio_type_status->running_flag = 1;
    audio_type_status->audio_type = LPCM;
    audio_type_status->audio_bit_depth = 16;//default bit depth
    audio_type_status->in_ch_mask = AUDIO_CHANNEL_IN_STEREO;
    audio_type_status->out_ch_mask = AUDIO_CHANNEL_OUT_STEREO;
    audio_type_status->mixer_handle = mixer;
    audio_type_status->input_dev = input_dev;
    audio_type_status->chann_allocation = -1;//invalid value

    pthread_attr_init(&attr);
    pthread_attr_setschedpolicy(&attr, SCHED_RR);
    param.sched_priority = 50;//sched_get_priority_max(SCHED_RR);
    pthread_attr_setschedparam(&attr, &param);
    ret = pthread_create(audio_type_parse_ThreadID, &attr,
                         &audio_type_parse_threadloop, audio_type_status);
    pthread_attr_destroy(&attr);
    if (ret != 0) {
        ALOGE("%s, Create thread fail!\n", __FUNCTION__);
        aml_audio_free(audio_type_status);
        return -1;
    }

    ALOGI("Creat thread ID: %lu! audio_type_status: %p\n", *audio_type_parse_ThreadID, audio_type_status);
    *status = audio_type_status;
    return 0;
}

void exit_pthread_for_audio_type_parse(
    pthread_t audio_type_parse_ThreadID,
    void **status)
{
    audio_type_parse_t *audio_type_status = (audio_type_parse_t *)(*status);
    audio_type_status->running_flag = 0;
    pthread_join(audio_type_parse_ThreadID, NULL);
    aml_audio_free(audio_type_status);
    *status = NULL;
    ALOGI("Exit parse thread,thread ID: %ld!\n", audio_type_parse_ThreadID);
    return;
}

/*
 *@brief convert the audio type to android audio format
 */
audio_format_t audio_type_convert_to_android_audio_format_t(int codec_type)
{
    switch (codec_type) {
    case AC3:
        return AUDIO_FORMAT_AC3;
    case EAC3:
        return AUDIO_FORMAT_E_AC3;
    case MAT:
        return AUDIO_FORMAT_MAT;
    case DTS:
    case DTSCD:
        return AUDIO_FORMAT_DTS;
    case DTSHD:
    case DTSHD_MA:
        return AUDIO_FORMAT_DTS_HD;
    case TRUEHD:
        return AUDIO_FORMAT_DOLBY_TRUEHD;
    case LPCM:
        return AUDIO_FORMAT_PCM_16_BIT;
    case MPEGH:
        return (audio_format_t)AUDIO_FORMAT_MPEGH;
    case MULTICH_LPCM:
        return AUDIO_FORMAT_PCM_16_BIT;
    default:
        AM_LOGW("invalid codec_type:%d, return PCM.", codec_type);
        return AUDIO_FORMAT_PCM_16_BIT;
    }
}

/*
 *@brief convert android audio format to the audio type
 */
int android_audio_format_t_convert_to_audio_type(audio_format_t format)
{
    switch (format) {
    case AUDIO_FORMAT_AC3:
        return AC3;
    case AUDIO_FORMAT_E_AC3:
        return EAC3;
    case AUDIO_FORMAT_MAT:
        return MAT;
    case AUDIO_FORMAT_DTS:
        return  DTS;//DTSCD;
    case AUDIO_FORMAT_DTS_HD:
        return DTSHD;
    case AUDIO_FORMAT_DOLBY_TRUEHD:
        return TRUEHD;
    case AUDIO_FORMAT_PCM:
        return LPCM;
    case AUDIO_FORMAT_DTS_HD_MA:
        return DTSHD_MA;
    default:
        return LPCM;
    }
}

char* audio_type_convert_to_string(int s32AudioType)
{
    switch (s32AudioType) {
    case AC3:
        return "AC3";
    case EAC3:
        return "EAC3";
    case DTS:
        return "DTS";
    case DTSCD:
        return "DTSCD";
    case DTSHD:
        return "DTSHD";
    case TRUEHD:
        return "TRUEHD";
    case LPCM:
        return "LPCM";
    case MAT:
        return "MAT";
    default:
        return "UNKNOWN";
    }
}

int audio_parse_get_audio_type_direct(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return -1;
    }
    return status->audio_type;
}

audio_format_t audio_parse_get_audio_type(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return AUDIO_FORMAT_INVALID;
    }
    return audio_type_convert_to_android_audio_format_t(status->audio_type);
}

audio_channel_mask_t audio_parse_get_audio_out_channel_mask(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return AUDIO_CHANNEL_OUT_STEREO;
    }
    return status->out_ch_mask;
}

audio_channel_mask_t audio_parse_get_audio_in_channel_mask(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return AUDIO_CHANNEL_IN_STEREO;
    }
    return status->in_ch_mask;
}

int audio_parse_get_audio_in_channel_count(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return 2;//default is stereo
    }
    return status->in_channel_count;
}

int audio_parse_get_audio_channel_allocation(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return -1;
    }
    return status->chann_allocation;
}

hdmiin_audio_packet_t audio_parse_get_audio_packet_type(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return AUDIO_PACKET_AUDS;
    }
    return status->hdmi_packet;
}

void audio_fmt_check(audio_type_parse_t *status, void *buffer, size_t bytes)
{

    audio_type_parse_t *audio_type_status = status;

    audio_type_status->cur_audio_type = hdmiin_audio_format_detection(audio_type_status->mixer_handle);
    if (audio_type_status->audio_type == LPCM && audio_type_status->cur_audio_type != LPCM) {
        ALOGI("audio_fmt_check Raw data found: type(%d)\n", audio_type_status->cur_audio_type);
        enable_HW_resample(audio_type_status->mixer_handle, HW_RESAMPLE_DISABLE);
        memset(buffer, 0, bytes);
        audio_type_status->audio_type = audio_type_status->cur_audio_type;
    }
}

int audio_parse_get_audio_bit_depth(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return -1;
    }
    return (status->audio_bit_depth);
}

bool is_audio_parse_fmt_change(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return false;
    }
    return status->fmt_change;
}

int clear_audio_parse_fmt_change(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return -1;
    }

    status->fmt_change = false;
    return 0;
}

int audio_parser_clk_synchronizer_reset(audio_type_parse_t *status)
{
    if (!status) {
        ALOGV("%s, NULL pointer\n", __FUNCTION__);
        return -1;
    }

    status->locker_reset = true;

    return 0;
}
