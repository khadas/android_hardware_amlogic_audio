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


#define LOG_TAG "audio_hw_input_tvutils"
//#define LOG_NDEBUG 0

/*
 *This table shows the meaning of bytes 1 to 3 of the Short Audio Descriptor.
 *|-----------------------------------------------------------------------------------------|
 *|            |                                  Bits                                      |
 *|    Byte    |----------------------------------------------------------------------------|
 *|    #       |   7     |    6   |    5   |    4   |    3   |    2    |    1    |    0     |
 *|-----------------------------------------------------------------------------------------|
 *|     1      | F17 = 0 |         Audio format code         |Maximum number of channels – 1|
 *|-----------------------------------------------------------------------------------------|
 *|     2      | F27 = 0 | 192kHz |176.4kHz| 96kHz  | 88.2kHz|   48kHz | 44.1kHz |  32kHz   |
 *|-----------------------------------------------------------------------------------------|
 *|     3      |                       Audio format code–dependent value                    |
 *|-----------------------------------------------------------------------------------------|
 */

/*
 * The audio format code values (bits [6:3] of byte 1) for Dolby technologies are:
 * 0x2 = Dolby Digital
 * 0xA = Dolby Digital Plus
 * 0xC = Dolby TrueHD and Dolby MAT
 */
#define SAD_SIZE 3 /* SAD only has 3bytes */
#define DOLBY_DIGITAL               0x2
#define DOLBY_DIGITAL_PLUS          0xA
#define DOLBY_TRUEHD_AND_DOLBY_MAT  0xC
#define AUDIO_FORMAT_CODE_BYTE1_BIT3 3

#include <errno.h>
#include <cutils/log.h>
#include <pthread.h>

#include "audio_hw.h"
#include "audio_hw_utils.h"
#include "hdmirx_utils.h"
#include "aml_alsa_mixer.h"
#include "aml_audio_stream.h"
#include "dolby_lib_api.h"
#include <aml_android_utils.h>
#include <earc_utils.h>
#include "audio_hw_resource_mgr.h"

#define MAX_EDID_LICENSE_TYPE 8
#define EDID_TABLE_SIZE1 3
#define EDID_TABLE_SIZE2 2
#define THE_THIRD_BYTE_OF_MAT 8

char sad_str_default[5][5] = {
     {2, 0, 0, 0, 0},
     {7, 0, 0, 0, 0},
     {10, 0, 0, 0, 0},
     {11, 0, 0, 0, 0},
     {12, 0, 0, 0, 0},
};

static char edid_info_default[MAX_EDID_LICENSE_TYPE][9] = {
{0x15, 0x07, 0x50, 0x57, 0x06, 0x00, 0x67, 0x04, 0x00},  //ms12 config X
{0x15, 0x07, 0x50, 0x57, 0x06, 0x00, 0x67, 0x04, 0x00},  //ms12 config Y
{0x15, 0x07, 0x50, 0x57, 0x06, 0x01, 0x67, 0x04, 0x03},  //ms12 config Z
{0x15, 0x07, 0x50, 0x57, 0x06, 0x00},  //DDP license
{0x3e, 0x1e, 0xc0, 0x5f, 0x7e, 0x01},  //DTS M6
{0x3e, 0x1e, 0xc0, 0x5f, 0x7e, 0x07},  //DTSX
{0x7B, 0x04, 0x58},  //MPEGH
{0x09, 0x7f, 0x07},  //PCM
};

/* The size of edid info for different license. The type sequence for the corresponding number below is*/
/* ms12 config X, ms12 config Y, ms12 config Z, DDP license, DTS M6, DTSX, MPEGH and PCM. */
static int edid_info_size_of_license[MAX_EDID_LICENSE_TYPE] = {9, 9, 9, 6, 6, 6, 3, 3};

struct audio_format_code_list {
    AML_HDMI_FORMAT_E  id;
    char audio_format_code_name[32];
};

static const struct audio_format_code_list gAudioFormatList[] = {
    {AML_HDMI_FORMAT_RESERVED1, "AML_HDMI_FORMAT_RESERVED1"},
    {AML_HDMI_FORMAT_LPCM, "AUDIO_FORMAT_LPCM"},
    {AML_HDMI_FORMAT_AC3, "AUDIO_FORMAT_AC3"},
    {AML_HDMI_FORMAT_MPEG1, "AUDIO_FORMAT_MPEG1"},
    {AML_HDMI_FORMAT_MP3, "AUDIO_FORMAT_MP3"},
    {AML_HDMI_FORMAT_MPEG2MC, "AUDIO_FORMAT_MPEG2MC"},
    {AML_HDMI_FORMAT_AAC, "AUDIO_FORMAT_AAC"},
    {AML_HDMI_FORMAT_DTS, "AUDIO_FORMAT_DTS"},
    {AML_HDMI_FORMAT_ATRAC, "AUDIO_FORMAT_ATRAC"},
    {AML_HDMI_FORMAT_OBA, "AUDIO_FORMAT_OBA"},
    {AML_HDMI_FORMAT_DDP, "AUDIO_FORMAT_DDP"},
    {AML_HDMI_FORMAT_DTSHD, "AUDIO_FORMAT_DTSHD"},
    {AML_HDMI_FORMAT_MAT, "AUDIO_FORMAT_MAT"},
    {AML_HDMI_FORMAT_DST, "AUDIO_FORMAT_DST"},
    {AML_HDMI_FORMAT_WMAPRO, "AUDIO_FORMAT_WMAPRO"},
    {AML_HDMI_FORMAT_MPEGH, "AUDIO_FORMAT_MPEGH"},
    {AML_HDMI_FORMAT_RESERVED2, "AUDIO_FORMAT_RESERVED2"},
};

static const char *get_audio_format_code_name_by_id(int fmt_id)
{
    int i;
    int cnt_mixer = sizeof(gAudioFormatList) / sizeof(struct audio_format_code_list);

    for (i = 0; i < cnt_mixer; i++) {
        if (gAudioFormatList[i].id == fmt_id) {
            return gAudioFormatList[i].audio_format_code_name;
        }
    }

    return NULL;
}

struct hdmi_capability_manager *get_hdmi_capability_manager(struct aml_audio_device *adev);

static bool is_arc_status_update(struct aml_audio_device *adev)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    return mgr->need_to_update_arc_status;
}

static void set_arc_status_update(struct aml_audio_device *adev, bool enable)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    mgr->need_to_update_arc_status = enable;
}

void set_arc_hdmi_updated(struct aml_audio_device *adev, bool enable)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    mgr->arc_hdmi_updated = enable;
}

bool is_arc_hdmi_updated(struct aml_audio_device *adev)
{
   struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
   return mgr->arc_hdmi_updated;
}

const char *get_default_edid_str(struct aml_audio_device *adev)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    return mgr->default_EDID_array;
}

/*
* function: read edid from hdmirx and update it to default string
*/
static int read_default_edid_from_hdmirx(struct audio_hw_device *dev, int request_len)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    char EDID_audio_array[EDID_ARRAY_MAX_LEN] = {0};
    int n = 0;
    int ret = 0;
    int edid_dbg = get_debug_value(AML_DEBUG_AUDIOHAL_EDID);

    ret = aml_mixer_ctrl_get_array(&adev->alsa_mixer, AML_MIXER_ID_HDMIIN_AUDIO_EDID,
        EDID_audio_array, EDID_ARRAY_MAX_LEN);

    ALOGV("%s line %d mixer %s ret %d\n", __func__, __LINE__, "HDMIIN AUDIO EDID", ret);

    if (ret == 0) {
        /* got the SAD_array with first TLV_HEADER_SIZE all zero */
        memmove(EDID_audio_array, EDID_audio_array + TLV_HEADER_SIZE, EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE);
    }

    if (edid_dbg) {
        for (n = 0; n < EDID_ARRAY_MAX_LEN; n++) {
            ALOGI("%s line %d EDID_cur_array(%d) [%#x]\n",  __func__, __LINE__, n, EDID_audio_array[n]);
        }
    }

    char *dest_str = mgr->default_EDID_array;
    if (request_len >= EDID_ARRAY_MAX_LEN)
        memcpy(dest_str, EDID_audio_array, EDID_ARRAY_MAX_LEN);
    else {
        ALOGE("%s line %d request_len %d is less than %d, some info may lost!\n",
            __func__, __LINE__, request_len, EDID_ARRAY_MAX_LEN);
        memcpy(dest_str, EDID_audio_array, request_len);
    }
    return 0;
}

/*
 * restore default edid to hdmirx
 */
static void write_default_edid_to_hdmirx(struct audio_hw_device *dev, int length)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    struct aml_arc_hdmi_desc *hdmi_desc = &mgr->hdmi_descs;
    int edid_dbg = get_debug_value(AML_DEBUG_AUDIOHAL_EDID);
    char *edid_string = NULL;


    if (is_load_edid_in_audio_hal(adev)) {
        int edid_length = mgr->license_based_edid_length;
        int suitable_edid_len;
        edid_string = mgr->license_based_EDID_array;
        length = edid_length;
        suitable_edid_len = (edid_length <= (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE)) ? (edid_length) : (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE);
        aml_mixer_ctrl_set_array(&adev->alsa_mixer, AML_MIXER_ID_HDMIIN_AUDIO_EDID,
                edid_string, (suitable_edid_len + TLV_HEADER_SIZE));
    } else {
        edid_string = mgr->default_EDID_array;
        aml_mixer_ctrl_set_array(&adev->alsa_mixer, AML_MIXER_ID_HDMIIN_AUDIO_EDID,
                edid_string, TLV_HEADER_SIZE);
    }

    if (edid_dbg) {
        for (int n = 0; n < length + TLV_HEADER_SIZE ; n++) {
            ALOGI("%s line %d SAD_array(%d) [%#x]\n", __func__, __LINE__, n, edid_string[n]);
        }
    }

    hdmi_desc->default_edid = true;
}

/*
 * Function: restore re-construct edid to hdmirx
 * Description:
 *  update AVR ARC capability to edid
 */
static void write_new_edid_to_hdmirx(struct audio_hw_device *dev, void *edid_array, int edid_length)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    struct aml_arc_hdmi_desc *hdmi_desc = &mgr->hdmi_descs;
    int edid_dbg = get_debug_value(AML_DEBUG_AUDIOHAL_EDID);

    int suitable_edid_len = edid_length;
    ALOGD("%s() edid_length %d will %s\n", __func__, edid_length ,"");

    char *EDID_audio_array = edid_array;

    if (edid_dbg) {
        for (int n = 0; n < edid_length + TLV_HEADER_SIZE ; n++) {
            ALOGI("%s line %d SAD_array(%d) [%#x]\n", __func__, __LINE__, n, EDID_audio_array[n]);
        }
    }

    suitable_edid_len = (edid_length <= (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE)) ? (edid_length) : (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE);
    aml_mixer_ctrl_set_array(&adev->alsa_mixer, AML_MIXER_ID_HDMIIN_AUDIO_EDID,
            edid_array, (suitable_edid_len + TLV_HEADER_SIZE));

    hdmi_desc->default_edid = false;
}

/*
 *|-----------------------------------------------------------------------------------------------------------|
 *|            |              Bits [1:0] of Dolby Digital Plus Short Audio Descriptor byte 3                  |
 *|   Meaning  |----------------------------------------------------------------------------------------------|
 *|            |                Bit1                           |                      Bit0                    |
 *|-----------------------------------------------------------------------------------------------------------|
 *|            | Dolby Atmos decoding and rendering of joint   | Dolby Atmos decoding and rendering of joint  |
 *| If bit = 0 | object coding content from Dolby Digital Plus | object coding content is not supported.      |
 *|            | acmod 28 is not supported.                    |                                              |
 *|-----------------------------------------------------------------------------------------------------------|
 *|            | Dolby Atmos decoding and rendering of joint   | Dolby Atmos decoding and rendering of joint  |
 *| If bit = 1 | object coding content from Dolby Digital Plus | object coding content is supported.          |
 *|            | acmod 28 is supported.                        |                                              |
 *|-----------------------------------------------------------------------------------------------------------|
 */
static int update_dolby_atmos_decoding_and_rendering_cap_for_ddp_sad(
    void *array
    , int count
    , bool is_acmod_28_supported
    , bool is_joc_supported)
{
    char *ddp_sad = NULL;
    int ret = -1;
    if (!array || (count < SAD_SIZE)) {
        ALOGE("%s line %d array %p count %d\n", __func__, __LINE__, array, count);
        return -1;
    }

    ddp_sad = (char *)array;

    /* mask Atmos bit from AVR to hdmirx edid */
    /* bytes3 bit1: bit_for_acmod_28; bytes3 bit0: bit_for_joc */
    if (DOLBY_DIGITAL_PLUS == ((ddp_sad[0] >> AUDIO_FORMAT_CODE_BYTE1_BIT3)&0xF)) {
        int value = (is_acmod_28_supported << 1) | is_joc_supported;

        ddp_sad[2] &= 0xFC;
        ddp_sad[2] |= value;

        ret = 0;
    } else {
        ret = -1;
    }

    ALOGV("%s line %d ddp sad [%#x %#x %#x]\n", __func__, __LINE__, ddp_sad[0], ddp_sad[1], ddp_sad[2]);
    return ret;
}

/*
 *--------------------------------------------------------------------------------------------
 *|            |     Bits [1:0] of Dolby MAT and Dolby TrueHD Short Audio Descriptor byte 3  |
 *|    Meaning |-----------------------------------------------------------------------------|
 *|            |                Bit1                  |              Bit0                    |
 *|------------------------------------------------------------------------------------------|
 *|If bit = 0  |EMDF hash calculation required by     |Only Dolby TrueHD decoding is         |
 *|            |the Dolby MAT decoder for PCM input.  |supported.                            |
 *|------------------------------------------------------------------------------------------|
 *|If bit = 1  |EMDF hash calculation not required    |Dolby Atmos decoding and rendering of |
 *|            |by theDolby MAT decoder for PCM input.|Dolby TrueHD and PCM are supported.   |
 *--------------------------------------------------------------------------------------------
 *Note: If bit 0 of byte 3 is set to 0, then bits 1 through 7 of byte 3 are also set to 0.
 */
static int update_dolby_MAT_decoding_cap_for_dolby_MAT_and_dolby_TRUEHD_sad(
    struct aml_audio_device *adev
    , void *array
    , int count
    , bool is_mat_pcm_supported
    , bool is_truehd_supported)
{
    char *mat_sad = NULL;
    int ret = -1;
    if (!array || (count < SAD_SIZE)) {
        ALOGE("%s line %d array %p count %d\n", __func__, __LINE__, array, count);
        return -1;
    }

    mat_sad = (char *)array;

    /* mask Atmos bit from AVR to hdmirx edid*/
    /* bytes3 bit1: bit_for_mat_pcm; bytes3 bit0: bit_for_truehd */
    if (DOLBY_TRUEHD_AND_DOLBY_MAT == ((mat_sad[0] >> AUDIO_FORMAT_CODE_BYTE1_BIT3)&0xF)) {
        int value = (is_mat_pcm_supported << 1) | is_truehd_supported;

        mat_sad[2] &= 0xFC;
        mat_sad[2] |= value;

        /* For ms12 library with version 2.8, it should set the third byte of sad information with value zero. */
        if (adev->dev_ms12_version == eDolbyMS12_V282 &&
            !is_mat_pcm_supported && !is_truehd_supported)
            mat_sad[2] &= 0x00;

        ret = 0;
    } else {
        ret = -1;
    }

    ALOGV("%s line %d mat sad [%#x %#x %#x]\n", __func__, __LINE__, mat_sad[0], mat_sad[1], mat_sad[2]);
    return ret;
}

static void update_DTS_decoding_cap_for_dts_and_dtshd_sad(char *target_EDID_array, char *EDID_cur_array, int *target_edid_len)
{
    /* Keep the default DTS edid when update to AVR under bypass mode. */
    char AudioFormatCodes = 0;
    int available_edid_len = 0;
    char dts_sad[3] = {0};
    char dtshd_sad[3] = {0};
    ///< Get default dts and dts-hd sad.
    for (int n = 0; n < (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE) / SAD_SIZE; n++) {
        AudioFormatCodes = (EDID_cur_array[SAD_SIZE * n] >> AUDIO_FORMAT_CODE_BYTE1_BIT3) & 0xF;
        if (AudioFormatCodes == AML_HDMI_FORMAT_DTS) {
            dts_sad[0] = EDID_cur_array[SAD_SIZE * n];
            dts_sad[1] = EDID_cur_array[SAD_SIZE * n + 1];
            dts_sad[2] = EDID_cur_array[SAD_SIZE * n + 2];
            continue;
        }
        if (AudioFormatCodes == AML_HDMI_FORMAT_DTSHD) {
            dtshd_sad[0] = EDID_cur_array[SAD_SIZE * n];
            dtshd_sad[1] = EDID_cur_array[SAD_SIZE * n + 1];
            /* it may have 2 short audio descriptors for DTSHD */
            dtshd_sad[2] |= EDID_cur_array[SAD_SIZE * n + 2];
            continue;
        }
        if (dts_sad[0] && dtshd_sad[0])
            break;
    }

    if (*target_edid_len > (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE)) {
        AM_LOGE("The sad info size is wrong. Sad size %d", *target_edid_len);
        return;
    }

    memcpy(EDID_cur_array, target_EDID_array, *target_edid_len + TLV_HEADER_SIZE);
    ///< Use the TV's dts/dts-hd edid to replace the part in the AVR.
    for (int n = 0; n < *target_edid_len / SAD_SIZE; n++) {
        AudioFormatCodes = (EDID_cur_array[TLV_HEADER_SIZE + SAD_SIZE * n] >> AUDIO_FORMAT_CODE_BYTE1_BIT3) & 0xF;
        if (AudioFormatCodes == AML_HDMI_FORMAT_DTS && dts_sad[0] != 0) {
            EDID_cur_array[TLV_HEADER_SIZE + SAD_SIZE * n]      = dts_sad[0];
            EDID_cur_array[TLV_HEADER_SIZE + SAD_SIZE * n + 1]  = dts_sad[1];
            EDID_cur_array[TLV_HEADER_SIZE + SAD_SIZE * n + 2]  = dts_sad[2];
            AM_LOGI("update to default dts_sad[%x %x %x]", dts_sad[0], dts_sad[1], dts_sad[2]);
            dts_sad[0] = dts_sad[1] = dts_sad[2] = 0;
            continue;
        }
        if (AudioFormatCodes == AML_HDMI_FORMAT_DTSHD && dtshd_sad[0] != 0) {
            EDID_cur_array[TLV_HEADER_SIZE + SAD_SIZE * n]      = dtshd_sad[0];
            EDID_cur_array[TLV_HEADER_SIZE + SAD_SIZE * n + 1]  = dtshd_sad[1];
            EDID_cur_array[TLV_HEADER_SIZE + SAD_SIZE * n + 2]  = dtshd_sad[2];
            AM_LOGI("update to default dtshd_sad[%x %x %x]", dtshd_sad[0], dtshd_sad[1], dtshd_sad[2]);
            dtshd_sad[0] = dtshd_sad[1] = dtshd_sad[2] = 0;
            continue;
        }
    }

    ///< If there is no DTS/DTS-HD edid in the AVR, append the TV's DTS/DTS-HD edid.
    available_edid_len = *target_edid_len;
    if (dts_sad[0] != 0) {
        memcpy(EDID_cur_array + available_edid_len + TLV_HEADER_SIZE, dts_sad, SAD_SIZE);
        available_edid_len += SAD_SIZE;
        AM_LOGI("Append dts sad to AVR edid and prepare to update to hdmirx.");
    }
    if (dtshd_sad[0] != 0) {
        memcpy(EDID_cur_array + available_edid_len + TLV_HEADER_SIZE, dtshd_sad, SAD_SIZE);
        available_edid_len += SAD_SIZE;
        AM_LOGI("Append dtshd sad to AVR edid and prepare to update to hdmirx.");
    }

    unsigned int *ptr = (unsigned int *)EDID_cur_array;
    ptr[0] = 0;
    ptr[1] = available_edid_len;

    *target_edid_len = available_edid_len;
}

static void send_arc_format_info(struct audio_hw_device *dev, uint8_t *descriptor, int length)
{
    struct aml_audio_device *adev = (struct aml_audio_device *) dev;
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);
    int i;

    for (int i = 0; i + 2 < length; i += 3) {
        int sad_buffer[5] = {0};
        char temp_sad_str[128] = {0};
        // find a descriptor for each SUPPORT_CODECS
        // CEA-861-D Table 34, 35, 36
        sad_buffer[0] = (descriptor[i] & 0x78) >> 3;
        sad_buffer[1] = 1; // supported
        sad_buffer[2] = descriptor[i] & 0x7; // Max Channels - 1
        sad_buffer[3] = descriptor[i + 1] & 0x7F; // Support Sample Rate
        sad_buffer[4] = descriptor[i + 2] & 0xFF; // Max bit rate / 8kHz

        snprintf(temp_sad_str, 128, "[%d, %d, %d, %d, %d]", sad_buffer[0],
           sad_buffer[1], sad_buffer[2], sad_buffer[3], sad_buffer[4]);
        AM_LOGD("set arc format: %s", temp_sad_str);
        set_arc_format(dev, temp_sad_str, AUDIO_HAL_CHAR_MAX_LEN);
    }

    update_edid_after_edited_audio_sad(dev);
    update_sink_format_after_hotplug(adev);
}

static void clear_arc_format_info(struct audio_hw_device *dev)
{
    struct aml_audio_device *adev = (struct aml_audio_device *) dev;
    int i;

    for (int i = 0; i < sizeof(sad_str_default)/sizeof(sad_str_default[0]); i++) {
        int sad_buffer[5] = {0};
        char temp_sad_str[128] = {0};
        for (int j = 0; j < 5; j++) {
            sad_buffer[j] = sad_str_default[i][j];
        }
        snprintf(temp_sad_str, 128, "[%d, %d, %d, %d, %d]", sad_buffer[0],
                sad_buffer[1], sad_buffer[2], sad_buffer[3], sad_buffer[4]);
        AM_LOGD("set arc format: %s", temp_sad_str);
        set_arc_format(dev, temp_sad_str, AUDIO_HAL_CHAR_MAX_LEN);
    }

    update_sink_format_after_hotplug(adev);
}

bool is_same_edid_str(const char *str_a, const char *str_b)
{
    return (strcmp(str_a, str_b) == 0 ? true : false);
}

/********************* APIs open for other module ******************************/

struct aml_arc_hdmi_desc *get_arc_hdmi_cap(struct aml_audio_device *adev)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    return &mgr->hdmi_descs;
}


void clear_arc_cached_edid(struct aml_audio_device *adev)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    memset(mgr->last_arc_hdmi_array, 0, EDID_ARRAY_MAX_LEN);
}

void update_arc_cached_edid(struct aml_audio_device *adev, const char *str)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    memcpy(mgr->last_arc_hdmi_array, str, EDID_ARRAY_MAX_LEN);
}

const char *get_arc_cached_edid(struct aml_audio_device *adev)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    return mgr->last_arc_hdmi_array;
}

/* here is the array spec, about two cases */
/* 1st case: [0, 1] 0: length of all the SAD, here is zero, 1, avr port*/
/* 2nd case: [9, 0, 21, 7, 80, 62, 31, 192, 87, 6, 3] */
/*            9: length of all the SAD, [21, 7, 80][62, 31, -64][87, 6, 3] */
/*               0, avr port                          */
/*                  [21, 7, 80][62, 31, -64][87, 6, 3]*/
int set_arc_hdmi(struct audio_hw_device *dev, char *value, size_t len)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);
    char *pt = NULL, *tmp = NULL;
    int i = 0;
    int edid_dbg = get_debug_value(AML_DEBUG_AUDIOHAL_EDID);

    unsigned int *ptr = (unsigned int *)(&hdmi_desc->target_EDID_array[0]);
    if (strlen (value) > len) {
        ALOGE ("value array overflow!");
        return -EINVAL;
    }

    if (edid_dbg)
        ALOGI("%s line %d value %s\n", __func__, __LINE__, value);

    /* There is no dolby lib in system, don't update EDID */
    if (adev->dolby_lib_type == eDolbyNull) {
        return 0;
    }

    /*if the latest set_arc_hdmi string is same as the last, do not update the EDID*/
    /*if not, we need to update the EDID and copy the string to last_arc_hdmi_array*/
    if (is_same_edid_str(value, get_arc_cached_edid(adev))) {
        set_arc_status_update(adev, false);
        return 0;
    } else {
        set_arc_status_update(adev, true);
        update_arc_cached_edid(adev, value);
    }

    memset(hdmi_desc->target_EDID_array, 0, EDID_ARRAY_MAX_LEN);

    pt = strtok_r (value, "[], ", &tmp);
    while (pt != NULL) {

        if (i == 0) //index 0 means avr cec length
            hdmi_desc->EDID_length = atoi (pt);
        else if (i == 1) //index 1 means avr port
            hdmi_desc->avr_port = atoi (pt);
        else
            hdmi_desc->target_EDID_array[TLV_HEADER_SIZE + i - 2] = atoi (pt);

        pt = strtok_r (NULL, "[], ", &tmp);
        i++;
    }

    ptr[0] = 0;
    ptr[1] = (unsigned int)hdmi_desc->EDID_length;

    if (hdmi_desc->EDID_length == 0) {
        clear_arc_format_info(dev);
        ALOGI("ARC is disconnect!, Reset to default EDID.");
        set_arc_hdmi_updated(adev, false);
        write_default_edid_to_hdmirx(dev, hdmi_desc->EDID_length);
    } else {
        read_default_edid_from_hdmirx(dev, EDID_ARRAY_MAX_LEN);

        /* if dts decoder doesn't support, don't update dts edid */
        if (!adev->dts_decode_enable) {
            int edid_length = hdmi_desc->EDID_length;
            for (i = 0; i < edid_length/3; ) {
                char AudioFormatCodes = (hdmi_desc->target_EDID_array[TLV_HEADER_SIZE + 3*i] >> 3) & 0xF;
                /* mask EDID of dts and dtshd */
                if (AudioFormatCodes == AML_HDMI_FORMAT_DTS || AudioFormatCodes == AML_HDMI_FORMAT_DTSHD) {
                    char *pr = &hdmi_desc->target_EDID_array[TLV_HEADER_SIZE + 3*i];
                    memmove(pr, (pr + 3), (edid_length - 3*i - 3));
                    edid_length -= 3;
                } else {
                    i++;
                }
            }
            hdmi_desc->EDID_length = edid_length;
            ptr[1] = (unsigned int)hdmi_desc->EDID_length;
        }

        ALOGI("ARC is connected, EDID_length = [%d], ARC HDMI AVR port = [%d]",
            hdmi_desc->EDID_length, hdmi_desc->avr_port);
        if (edid_dbg) {
            for (i = 0; i < hdmi_desc->EDID_length/3; i++) {
                ALOGI ("EDID SAD in hex [%x, %x, %x]",
                hdmi_desc->target_EDID_array[TLV_HEADER_SIZE + 3*i],
                hdmi_desc->target_EDID_array[TLV_HEADER_SIZE + 3*i + 1],
                hdmi_desc->target_EDID_array[TLV_HEADER_SIZE + 3*i + 2]);
            }
        }

        send_arc_format_info(dev, (uint8_t *)hdmi_desc->target_EDID_array + TLV_HEADER_SIZE, hdmi_desc->EDID_length);
    }

    return 0;
}

int update_edid_after_edited_audio_sad(struct audio_hw_device *dev)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);
    int output_device = aml_audio_earctx_get_type(adev);
    struct audio_board_config *config = &adev->board_config;

    ALOGD("digital_audio_mode = %d; output device type = %d; ddp atmos:%d; mat atmos:%d;",
            adev->digital_audio_mode, output_device, hdmi_desc->ddp_fmt.atmos_supported, hdmi_desc->mat_fmt.atmos_supported);

    /*
     * if there is no ddp/ms12 lib, don't update edid.
     * if output device is arc/earc disconnect, don't update edid
     */
    if (adev->dolby_lib_type == eDolbyNull || output_device == ATTEND_TYPE_DISCONNECT) {
        return 0;
    }

    /* if can't get arc/earc type from driver, it only supports arc output. */
    if (output_device == ATTEND_TYPE_NONE) {
        output_device = ATTEND_TYPE_ARC;
    }

    if (AML_DIGITAL_AUDIO_MODE_BYPASS == adev->digital_audio_mode) {
        /* get the default EDID audio array */
        char EDID_cur_array[EDID_ARRAY_MAX_LEN] = {0};
        const char *default_edid_str = get_default_edid_str(adev);
        memcpy(EDID_cur_array, default_edid_str, EDID_ARRAY_MAX_LEN);
        int available_edid_len = hdmi_desc->EDID_length;

        update_DTS_decoding_cap_for_dts_and_dtshd_sad(hdmi_desc->target_EDID_array, EDID_cur_array, &available_edid_len);

        if (is_load_edid_in_audio_hal(adev)) {
            if (hdmi_desc->EDID_length > 0) {
                memmove((EDID_cur_array + TLV_HEADER_SIZE + SAD_SIZE), (EDID_cur_array + TLV_HEADER_SIZE), available_edid_len);
                if (adev->board_config.load_edid_from_json_file) {
                    memcpy((EDID_cur_array + TLV_HEADER_SIZE), &config->edid_array[EDID_PCM][0], config->edid_length[EDID_PCM]);
                    available_edid_len += config->edid_length[EDID_PCM];
                } else {
                    memcpy((EDID_cur_array + TLV_HEADER_SIZE), &edid_info_default[EDID_PCM][0], edid_info_size_of_license[EDID_PCM]);
                    available_edid_len += edid_info_size_of_license[EDID_PCM];
                }

                /* update the AVR's EDID */
                write_new_edid_to_hdmirx(dev, (void *)&EDID_cur_array[0], available_edid_len);
            } else {
                write_default_edid_to_hdmirx(dev, hdmi_desc->EDID_length);
            }
        } else {
            /* update the AVR's EDID */
            write_new_edid_to_hdmirx(dev, (void *)&EDID_cur_array[0], available_edid_len);
        }
        AM_LOGI("Bypass mode!, update AVR EDID(Except DTS edid).");
    } else if (AML_DIGITAL_AUDIO_MODE_AUTO == adev->digital_audio_mode) {
        /* get the default EDID audio array */
        char EDID_cur_array[EDID_ARRAY_MAX_LEN] = {0};
        int available_edid_len = 0;
        const char *default_edid_str = get_default_edid_str(adev);
        memcpy(EDID_cur_array, default_edid_str, EDID_ARRAY_MAX_LEN);

        /* edit the current EDID audio array to add DDP-SAD(byte3-bit0~1) and MAT-SAD(byte3-bit0~1) */
        /* loop is less than 12 as the (EDID_cur_array + TLV_HEADER_SIZE - SAD_SIZE) is 33 */
        for (int n = 0; n < EDID_ARRAY_MAX_LEN / SAD_SIZE - 1; n++) {
            if (output_device == ATTEND_TYPE_ARC || output_device == ATTEND_TYPE_EARC) {
                update_dolby_atmos_decoding_and_rendering_cap_for_ddp_sad(
                    (void *)(EDID_cur_array  + SAD_SIZE*n)
                    , (EDID_ARRAY_MAX_LEN - SAD_SIZE * n)
                    , 0 , hdmi_desc->ddp_fmt.atmos_supported);

                /* MAT dependent value is chanegd with ddp atmos flag: case 1948,1954 */
                if (output_device == ATTEND_TYPE_ARC)
                    update_dolby_MAT_decoding_cap_for_dolby_MAT_and_dolby_TRUEHD_sad(
                          adev
                        , (void *)(EDID_cur_array  + SAD_SIZE*n)
                        , (EDID_ARRAY_MAX_LEN - SAD_SIZE * n)
                        , hdmi_desc->ddp_fmt.atmos_supported
                        , hdmi_desc->ddp_fmt.atmos_supported);
                else
                    /* MAT dependent value is chanegd with ddp atmos flag: case 1952, 1958 */
                    update_dolby_MAT_decoding_cap_for_dolby_MAT_and_dolby_TRUEHD_sad(
                          adev
                        , (void *)(EDID_cur_array  + SAD_SIZE*n)
                        , (EDID_ARRAY_MAX_LEN - SAD_SIZE * n)
                        , hdmi_desc->mat_fmt.atmos_supported
                        , hdmi_desc->mat_fmt.atmos_supported);
            }
            /* From the SAD table, one invalid SAD is like this [0, 0, 0], here filter the valid SAD */
            if (EDID_cur_array[SAD_SIZE*n]) {
                available_edid_len += SAD_SIZE;
            }
        }

        if (is_load_edid_in_audio_hal(adev)) {
            /* Add head size space */
            memmove((EDID_cur_array + TLV_HEADER_SIZE) , EDID_cur_array, available_edid_len);
        } else {
            /* Skip PCM SAD */
            memmove((EDID_cur_array + TLV_HEADER_SIZE - SAD_SIZE) , EDID_cur_array, available_edid_len);
            available_edid_len -= SAD_SIZE;
        }
        /* DDP TB35 case:passthrough_edid_not_duplicate_mat_pcm */
        /* when DDP Library inside, EDID should ignore MAT after DUT is connected to eARC.*/
        if (adev->dolby_lib_type_last == eDolbyDcvLib) {
            int edid_length = available_edid_len;
            for (int i = 0; i < available_edid_len / SAD_SIZE; ) {
                char AudioFormatCodes = (EDID_cur_array[TLV_HEADER_SIZE + 3*i] >> 3) & 0xF;
                if (AudioFormatCodes == AML_HDMI_FORMAT_MAT) {
                    char *pr = &EDID_cur_array[TLV_HEADER_SIZE + 3*i];
                    memmove(pr, (pr + 3), (edid_length - 3*i - 3));
                    edid_length -= 3;
                    ALOGW("%s line %d will remove MAT codec %d\n", __func__, __LINE__, AudioFormatCodes);
                    break;
                } else {
                    i++;
                }
            }
            available_edid_len = edid_length;
        }

        unsigned int *ptr = (unsigned int *)EDID_cur_array;
        ptr[0] = 0;
        ptr[1] = available_edid_len;

        for (int cnt = 0; cnt < EDID_ARRAY_MAX_LEN; cnt++) {
            ALOGV("%s line %d EDID_cur_array(%d) [%#x]\n",  __func__, __LINE__, cnt, EDID_cur_array[cnt]);
        }

        /* update the EDID after editing*/
        write_new_edid_to_hdmirx(dev, (void *)EDID_cur_array, available_edid_len);
    } else if (hdmi_desc->default_edid == false) {
        /* Reset the audio default EDID */
        write_default_edid_to_hdmirx(dev, hdmi_desc->EDID_length);
    }
    return 0;
}

int set_arc_format(struct audio_hw_device *dev, char *value, size_t len)
{
    struct aml_audio_device *adev = (struct aml_audio_device *) dev;
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);
    struct format_desc *fmt_desc = NULL;
    char *pt = NULL, *tmp = NULL;
    int i = 0, val = 0;
    AML_HDMI_FORMAT_E format = AML_HDMI_FORMAT_LPCM;

    if (strlen (value) > len) {
        ALOGW("[%s:%d] value array len:%zu overflow!", __func__, __LINE__, strlen(value));
        return -EINVAL;
    }

    /*
     * ex: adev_set_parameters with (const char *kvpairs = "set_ARC_format=[10, 1, 7, 6, 3]")
     * after the progress: str_parms_get_str with (const char *key = "set_ARC_format")
     * get the (char *value = [10, 1, 7, 6, 3])
     * it means [AML_HDMI_FORMAT_DDP, is_support(1), max_channels(7+1), sample_rate_mask(6), atmos_supported(0x3&0x1)]
     * so, here to analysis the Audio EDID from CEC.
     */
    pt = strtok_r (value, "[], ", &tmp);
    while (pt != NULL) {
        val = atoi (pt);
        switch (i) {
        /* the first step, strtok_r got the "[", found the value of fmt_desc->fmt */
        case 0:
            format = val;
            if (val == AML_HDMI_FORMAT_AC3) {
                fmt_desc = &hdmi_desc->dd_fmt;
            } else if (val == AML_HDMI_FORMAT_DDP) {
                fmt_desc = &hdmi_desc->ddp_fmt;
            } else if (val == AML_HDMI_FORMAT_MAT) {
                fmt_desc = &hdmi_desc->mat_fmt;
                /*if arc format is changed or ARC switch to EARC, we need update it, then new output can be configured*/
                if (is_arc_status_update(adev)) {
                    set_arc_status_update(adev, false);
                    set_arc_hdmi_updated(adev, true);
                }
            } else if (val == AML_HDMI_FORMAT_LPCM) {
                fmt_desc = &hdmi_desc->pcm_fmt;
            } else if (val == AML_HDMI_FORMAT_DTS) {
                fmt_desc = &hdmi_desc->dts_fmt;
            } else if (val == AML_HDMI_FORMAT_DTSHD) {
                fmt_desc = &hdmi_desc->dtshd_fmt;
            } else if (val == AML_HDMI_FORMAT_MPEGH) {
                fmt_desc = &hdmi_desc->mpegh_fmt;
            } else {
                ALOGW("[%s:%d] unsupport fmt:%d", __func__, __LINE__, val);
                return -EINVAL;
            }
            fmt_desc->fmt = val;
            break;
        /* the second step, strtok_r got the ",", found the value of fmt_desc->is_support */
        case 1:
            fmt_desc->is_support = val;
            break;
        /* the three step, strtok_r got the ",", found the value of fmt_desc->max_channels */
        case 2:
            fmt_desc->max_channels = val + 1;
            break;
        /* the four step, strtok_r got the ",", found the value of fmt_desc->sample_rate_mask */
        case 3:
            fmt_desc->sample_rate_mask = val;
            break;
        /* the five step, strtok_r got the ",", found the value of fmt_desc->atmos_supported */
        case 4:
            if (format == AML_HDMI_FORMAT_AC3) {
                /* byte 3, bit 0 is atmos bit*/
                fmt_desc->atmos_supported = false;
                /* AC3 Bytes 3 means the "Maximum bit rate divided by 8000 (8 kHz)" */
                fmt_desc->max_bit_rate = val * 80;
            } else if (format == AML_HDMI_FORMAT_DDP) {
                /* byte 3, bit 0 is atmos bit*/
                fmt_desc->atmos_supported = (val & 0x1) > 0 ? true : false;
            } else if (format == AML_HDMI_FORMAT_MAT && fmt_desc->is_support == true) {
                /* byte 3, bit 0 is profile bit, if profile 1 MAT, don't output MAT PCM*/
                fmt_desc->atmos_supported = (val & 0b11111) > 0 ? true : false;
                if (fmt_desc->atmos_supported == false) {
                    //fmt_desc->is_support = false;
                    fmt_desc->mat_truehd_only = true;
                } else {
                    fmt_desc->mat_truehd_only = false;
                }
            } else if (format == AML_HDMI_FORMAT_DTS && fmt_desc->is_support == true) {
                fmt_desc->dts_vsdb_byte3 = val;
            } else if (format == AML_HDMI_FORMAT_DTSHD && fmt_desc->is_support == true) {
                /*
                 * For some devices(AVR/Soundbar) using older versions of DTSX, it will send two
                 * identical DTS-HD SADs with the difference being vsdb.
                 * We only use SADs with maximum support capabilities. Refer to #format_desc.dts_vsdb_byte3.
                 */
                fmt_desc->dts_vsdb_byte3 = val > fmt_desc->dts_vsdb_byte3 ? val : fmt_desc->dts_vsdb_byte3;
            } else {
                //TODO, how to update the other SAD.
                ALOGW("[%s:%d] this SAD fmt is %s, mark it as TODO.\n",
                    __func__, __LINE__, get_audio_format_code_name_by_id(format));
            }
            break;
        default:
            break;
        }

        pt = strtok_r (NULL, "[], ", &tmp);
        i++;
    }
    memcpy(&mgr->hdmi_arc_capability_desc, hdmi_desc, sizeof(struct aml_arc_hdmi_desc));
    if (fmt_desc) {
        ALOGI("----[%s] support:%d, ch:%d, sample_mask:%#x, bit_rate:%d, atmos:%d, dts_vsdb:%d",
            hdmiFormat2Str(fmt_desc->fmt),fmt_desc->is_support, fmt_desc->max_channels,
            fmt_desc->sample_rate_mask, fmt_desc->max_bit_rate, fmt_desc->atmos_supported, fmt_desc->dts_vsdb_byte3);
    }

    return 0;
}


#if ANDROID_PLATFORM_SDK_VERSION > 32
void read_hdmi_arc_info(struct audio_hw_device *dev,
    const struct audio_extra_audio_descriptor *audio_descriptors, uint32_t size, bool connected) {
    uint8_t descriptor[AUDIO_PORT_MAX_EXTRA_AUDIO_DESCRIPTORS * EXTRA_AUDIO_DESCRIPTOR_SIZE] = {0};
    uint8_t edid_buf[AUDIO_PORT_MAX_EXTRA_AUDIO_DESCRIPTORS * EXTRA_AUDIO_DESCRIPTOR_SIZE + 2] = {0};
    uint8_t length = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    struct aml_arc_hdmi_desc *hdmi_desc = get_arc_hdmi_cap(adev);

    int edid_dbg = get_debug_value(AML_DEBUG_AUDIOHAL_EDID);

    if (size > 0) {
        for (int i = 0; i < size; i++) {
            if (edid_dbg) {
                AM_LOGD("audio_descriptors[%d].descriptor:%s descriptor_length %d",
                    i,audio_descriptors[i].descriptor, audio_descriptors[i].descriptor_length);
            }
            /* it isn't Short Audio Descriptors */
            if (audio_descriptors[i].descriptor_length != 3) {
                /* Dolby Audio and Dolby Atmos
                 * over HDMI Specification,
                 * the Dolby VSADB for sink devices.
                 * The audio_hw_profile.c file
                 * has the detail description.
                 */
                if (audio_descriptors[i].descriptor_length == 7 &&
                    (audio_descriptors[i].descriptor[0] & 0xe0) >> 5 == 0x7 &&
                    audio_descriptors[i].descriptor[1] == 0x11 &&
                    audio_descriptors[i].descriptor[2] == 0x46 &&
                    audio_descriptors[i].descriptor[3] == 0xD0 &&
                    audio_descriptors[i].descriptor[4] == 0x00 &&
                    audio_descriptors[i].descriptor[6] == 0x01)
                        hdmi_desc->mat_fmt.MAT_PCM_48kHz_only = true;
                continue;
            }
            /* skip 3 bytes which is for pcm format */
            if (((audio_descriptors[i].descriptor[0] >> 3) & 0xf) == 0x1)
                continue;
            for (int j = 0; j < audio_descriptors[i].descriptor_length; j++) {
                if (length >= EXTRA_AUDIO_DESCRIPTOR_SIZE * AUDIO_PORT_MAX_EXTRA_AUDIO_DESCRIPTORS) {
                    AM_LOGE("sad descriptor_length too large: 0x%x", length);
                    return;
                }
                descriptor[length++] = audio_descriptors[i].descriptor[j];
            }
        }
    } else {
        AM_LOGW("audio_descriptor special AVR pcm only. length:%d", size);
    }

    // 1. set the arc hdmi info.
    char edid_str_buf[1024] = {0};

    int spec_length = 0;

    if (connected) {
        //clear last sad, as tcl may send twice connect and sad msg.
        clear_arc_format_info(dev);
        edid_buf[0] = length;
        spec_length = length + 2;
    } else { //use default EDID
        edid_buf[0] = 0;
        length = 2;
        spec_length = length;
    }
    edid_buf[1] = aml_getprop_int("persist.vendor.sys.arc_port");
    AM_LOGD("%s arc_port:%d", __func__, edid_buf[1]);

    if ((size == 0) && connected) {
        edid_buf[0] = 1;
        length = 2;
    }
    if (edid_dbg) {
        AM_LOGD("length %d spec_length %d", length, spec_length);
        for (int n = 0; n < length; n++) {
            ALOGI("descriptor[%d]:%x", n, descriptor[n]);
        }
    }

    memcpy(edid_buf + 2, &descriptor[0], length);
    strcat(edid_str_buf, "[");

    for (int i = 0; i < spec_length; i++) {
        char temp_str[5] = {0};
        snprintf(temp_str, 5, "%d", edid_buf[i]);
        strcat(edid_str_buf, temp_str);
        if (edid_dbg) {
            AM_LOGD("set arc hdmi loop %d edid_str_buf:%s", i, edid_str_buf);
        }
        if (i + 1 < spec_length) {
            strcat(edid_str_buf, ", ");
        }
        if (edid_dbg) {
            AM_LOGD("set arc hdmi edid_str_buf:%s", edid_str_buf);
        }
    }
    strcat(edid_str_buf, "]");
    AM_LOGD("set arc hdmi edid_str_buf:%s", edid_str_buf);
    set_arc_hdmi(dev, edid_str_buf, 1024);

    // 2. read the arc format info.

    if (connected) {
       if (size == 0) {
            int sad_buffer[5] = {0};
            char temp_sad_str[128] = {0};
            // find a descriptor for each SUPPORT_CODECS
            // CEA-861-D Table 34, 35, 36
            sad_buffer[0] = 1;
            sad_buffer[1] = 1; // supported
            sad_buffer[2] = 0x1; // Max Channels - 1
            sad_buffer[3] = 0x6; // Default Sample Rate
            sad_buffer[4] = 0x1; // Max bit rate / 8kHz

            snprintf(temp_sad_str, 128, "[%d, %d, %d, %d, %d]", sad_buffer[0],
                sad_buffer[1], sad_buffer[2], sad_buffer[3], sad_buffer[4]);
            AM_LOGD("set pcm only arc format: %s", temp_sad_str);
            set_arc_format(dev, temp_sad_str, AUDIO_HAL_CHAR_MAX_LEN);
        } else {
            send_arc_format_info(dev, descriptor, length);
        }
    } else {// clear all sads
        clear_arc_format_info(dev);
    }
}
#endif


struct hdmi_capability_manager *get_hdmi_capability_manager(struct aml_audio_device *adev)
{
    if (adev->hdmi_cap_mgr == NULL) {
        struct hdmi_capability_manager *mgr = aml_audio_calloc(1, sizeof(struct hdmi_capability_manager));
        adev->hdmi_cap_mgr = mgr;
    }
    return adev->hdmi_cap_mgr;
}

int init_hdmi_capability_manager(struct aml_audio_device *adev)
{
    int ret = 0;
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    if (!mgr) {
        ALOGE("%s() Error, hdmi_capability_manager = NULL, return!", __func__);
        return -EINVAL;
    }

    pthread_mutex_init(&mgr->lock, NULL);
    ALOGI("%s() OK", __func__);
    return ret;
}

void destroy_hdmi_capability_manager(struct aml_audio_device *adev)
{
    if (!adev->hdmi_cap_mgr) {
        return;
    }

    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    pthread_mutex_destroy(&mgr->lock);
    free(mgr);
    adev->hdmi_cap_mgr = NULL;
    ALOGI("%s() done!", __func__);
}

void update_edid_information(struct aml_audio_device *adev)
{
    struct hdmi_capability_manager *mgr = get_hdmi_capability_manager(adev);
    char *edid_string = mgr->license_based_EDID_array;
    char edid_array[EDID_ARRAY_MAX_LEN] = {0};
    char *sad = NULL;
    char *edid_array_ptr[MAX_EDID_LICENSE_TYPE] = {NULL};
    int size_array[MAX_EDID_LICENSE_TYPE];
    sad = (char *)edid_array;
    int i = 0, j = 0, edid_length = 0, suitable_edid_len;
    struct audio_board_config *config = &adev->board_config;

    if (!is_load_edid_in_audio_hal(adev)) {
        write_default_edid_to_hdmirx(&adev->hw_device, 0);
        ALOGI("%s Do not load edid from audio hal", __FUNCTION__);
        return;
    }

    memset(size_array, 0, MAX_EDID_LICENSE_TYPE);
    if (adev->board_config.load_edid_from_json_file) {
        for (j = 0; j < MAX_EDID_LICENSE_TYPE; j++) {
             edid_array_ptr[j] = &config->edid_array[j][0];
             size_array[j] = config->edid_length[j];
        }
    } else {
        for (j = 0; j < MAX_EDID_LICENSE_TYPE; j++) {
             edid_array_ptr[j] = &edid_info_default[j][0];
             size_array[j] = edid_info_size_of_license[j];
        }
    }

    /* According to the specification, the third byte of MAT type should be value "0x07"*/
    /* if the version number of IDK is 2.8 for ms12 library. */
    if (adev->dev_ms12_version == eDolbyMS12_V282) {
        char *edid_ptr = edid_array_ptr[EDID_MS12_CONFIG_Z];
        edid_ptr[THE_THIRD_BYTE_OF_MAT] = 0x07;
    }

    memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_PCM], size_array[EDID_PCM]);
    i += size_array[EDID_PCM];

    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        if (adev->board_config.dolby_ms12_audio_config == MS12_CONFIG_Y) {
            memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_MS12_CONFIG_Y], size_array[EDID_MS12_CONFIG_Y]);
            i += size_array[EDID_MS12_CONFIG_Y];
        } else if (adev->board_config.dolby_ms12_audio_config == MS12_CONFIG_X) {
            memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_MS12_CONFIG_X], size_array[EDID_MS12_CONFIG_X]);
            i += size_array[EDID_MS12_CONFIG_X];
        } else if (adev->board_config.dolby_ms12_audio_config == MS12_CONFIG_Z) {
            memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_MS12_CONFIG_Z], size_array[EDID_MS12_CONFIG_Z]);
            i += size_array[EDID_MS12_CONFIG_Z];
        }
    } else if ((eDolbyDcvLib == adev->dolby_lib_type) && (adev->dolby_decode_enable == 1)) {
            memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_DDP_LICENSE], size_array[EDID_DDP_LICENSE]);
            i += size_array[EDID_DDP_LICENSE];
    }

    if (adev->dts_decode_enable == 1) {
        if (adev->dts_lib_type == eDTSXLib) {
            memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_DTSX], size_array[EDID_DTSX]);
            i += size_array[EDID_DTSX];
        } else if (adev->dts_lib_type == eDTSHDLib) {
            memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_DTS_M6], size_array[EDID_DTS_M6]);
            i += size_array[EDID_DTS_M6];
        }
    }

    if (adev->mpegh_decode_enable == 1) {
        memcpy(&sad[TLV_HEADER_SIZE + i], edid_array_ptr[EDID_MPEGH], size_array[EDID_MPEGH]);
        i += size_array[EDID_MPEGH];
    }

    edid_length = i;

    memcpy(edid_string, edid_array, edid_length + TLV_HEADER_SIZE);
    mgr->license_based_edid_length = edid_length;

    for (int n = 0; n < edid_length + TLV_HEADER_SIZE ; n++) {
        ALOGI("%s line %d SAD_array(%d) [%#x]\n", __func__, __LINE__, n, edid_array[n]);
    }

    suitable_edid_len = (edid_length <= (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE)) ? (edid_length) : (EDID_ARRAY_MAX_LEN - TLV_HEADER_SIZE);
    aml_mixer_ctrl_set_array(&adev->alsa_mixer, AML_MIXER_ID_HDMIIN_AUDIO_EDID,
            edid_array, (suitable_edid_len + TLV_HEADER_SIZE));

}

