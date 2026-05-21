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

#define LOG_TAG "audio_hw_decoder_dtsx"
//#define LOG_NDEBUG 0

#include <unistd.h>
#include <math.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <sys/time.h>
#include <sound/asound.h>
#include <cutils/log.h>
#include <cutils/properties.h>
#include <audio_utils/channels.h>
#include <audio_utils/format.h>

#include "audio_hw.h"
#include "aml_dtsx_dec_api.h"
#include "aml_dts_chmask_table.h"
#include "aml_dump_debug.h"

#define DTSX_LIB_PATH_A     "/odm/lib/libHwAudio_dtsx.so"
#define DTSX_LIB64_PATH_A     "/odm/lib64/libHwAudio_dtsx.so"

#define MAX_DTS_FRAME_LENGTH 32768
#define MAX_DTS_PCM_OUTPUT_LENGTH   (4096 * 8 * 2)  // 4096 samples * 8ch * (16bit/8)
#define MAX_DTS_RAW_OUTPUT_LENGTH   (4096 * 8 * 2)  // 4096 samples for 4xI2S HBR
#define READ_PERIOD_LENGTH 2048 * 4
#define DTS_TYPE_I     0xB
#define DTS_TYPE_II    0xC
#define DTS_TYPE_III   0xD
#define DTS_TYPE_IV    0x11
#define DTS_TYPE_IV_SUB_TYPE_DTS_HD     0x0
#define DTS_TYPE_IV_SUB_TYPE_DTS_UHD    0x8

#define IEC61937_HEADER_LENGTH  8
#define IEC_DTS_HD_APPEND_LENGTH 12
#define IEC61937_PA_OFFSET  0
#define IEC61937_PA_SIZE    2
#define IEC61937_PB_OFFSET  2
#define IEC61937_PB_SIZE    2
#define IEC61937_PC_OFFSET  4
#define IEC61937_PC_SIZE    2
#define IEC61937_PD_OFFSET  6
#define IEC61937_PD_SIZE    2

#define AML_DCA_SW_CORE_16M                         0x7ffe8001
#define AML_DCA_SW_CORE_14M                         0x1fffe800
#define AML_DCA_SW_CORE_24M                         0xfe80007f
#define AML_DCA_SW_CORE_16                          0xfe7f0180
#define AML_DCA_SW_CORE_14                          0xff1f00e8
#define AML_DCA_SW_CORE_24                          0x80fe7f01
#define AML_DCA_SW_SUBSTREAM_M                      0x64582025
#define AML_DCA_SW_SUBSTREAM                        0x58642520
#define AML_DCA_SW_CORE_14_EXT                      0x07f
#define AML_DTSX_SYNCWORD_STANDALONE_METADATA       0x40411bf2
#define AML_DTSX_SYNCWORD_STANDALONE_METADATA_M     0x4140f21b
#define AML_DTSX_SYNCWORD_FTOC_NONSYNC              0x71C442E8
#define AML_DTSX_SYNCWORD_FTOC_NONSYNC_M            0xC471E842
#define AML_DTSX_PROP_DEBUG_FLAG                    "vendor.media.audio.dtsdebug"
#define AML_DTSX_PROP_DUMP_INPUT_RAW                "vendor.media.audio.dtsdump.input.raw"
#define AML_DTSX_PROP_DUMP_DECODE_PCM               "vendor.media.audio.dtsdump.decode.pcm"
#define AML_DTSX_PROP_DUMP_OUTPUT_PCM               "vendor.media.audio.dtsdump.output.pcm"
#define AML_DTSX_PROP_DUMP_OUTPUT_RAW               "vendor.media.audio.dtsdump.output.raw"
#define AML_DTSX_DUMP_FILE_DIR                      "/data/vendor/audiohal/"

#define AML_DTSX_FTOC_SYNC(__cur_syncword) \
(__cur_syncword == AML_DTSX_SYNCWORD_STANDALONE_METADATA || __cur_syncword == AML_DTSX_SYNCWORD_STANDALONE_METADATA_M\
|| __cur_syncword == AML_DTSX_SYNCWORD_FTOC_NONSYNC || __cur_syncword == AML_DTSX_SYNCWORD_FTOC_NONSYNC_M)

#define AML_DTSX_FTOC_SYNC_M(__cur_syncword) \
(__cur_syncword == AML_DTSX_SYNCWORD_STANDALONE_METADATA_M || __cur_syncword == AML_DTSX_SYNCWORD_FTOC_NONSYNC_M)

#define DCA_CHECK_NULL_STR(x)     (NULL == x ? #x : "")
#define DCA_CHECK_STATUS(status, state_code)       (status & state_code)
#define DCA_ADD_STATUS(status, state_code)       (status |= state_code)
#define DCA_CLEAR_STATUS(status, state_code)       (status &= ~state_code)

/** \brief The type of sink device that will receive transcoded bitstream
 * The Codec Vendor specific (DTS Audio) Subtype from SAD (Byte 3).
 */
#define DTS_SINK_SUPPORTS_CA                0          /**< HDMI / SPDIF Sink Device Supports DTS.  Must be supported by any sink */
#define DTS_SINK_SUPPORTS_MA                1          /**< HDMI Sink Device Supports DTS-HD MA */
#define DTS_SINK_SUPPORTS_P1                2          /**< HDMI Sink Device Supports DTS-X Profile 1 */
#define DTS_SINK_SUPPORTS_P2                4          /**< HDMI Sink Device Supports DTS-X Profile 2 */

/** \brief Sink device capability */
#define DTS_SINK_MA_CAPABLE(x)              (( x & DTS_SINK_SUPPORTS_MA ) || ( x & DTS_SINK_SUPPORTS_P1 ) ? 1 : 0)
#define DTS_SINK_P1_CAPABLE(x)              (( x & DTS_SINK_SUPPORTS_P1 ) ? 1 : 0)
#define DTS_SINK_P2_CAPABLE(x)              (( x & DTS_SINK_SUPPORTS_P2 ) ? 1 : 0)

#define DTSX_DRC_CUT_VALUE_MAX              100 // Unit: Percentage
#define DTSX_DRC_CUT_VALUE_MIN              0   // Unit: Percentage
#define DTSX_DRC_BOOST_VALUE_MAX            100 // Unit: Percentage
#define DTSX_DRC_BOOST_VALUE_MIN            0   // Unit: Percentage
#define DTSX_LOUDNESS_TARGET_VALUE_MAX      -10 // Unit: in dB in steps of 1
#define DTSX_LOUDNESS_TARGET_VALUE_MIN      -60 // Unit: in dB in steps of 1

#define DTSX_FADE_IN_FRAMES (4096)  //< Units: frames (85.33ms @48K)

enum
{
    EXITING_STATUS = -1001,
    NO_ENOUGH_DATA = -1002,
};
#define OUTPUT_ALSA_SAMPLERATE (48000)
///< From dtshd_dec_api_common.h. It belongs to the pub header, so it won't change.
enum AML_DTSX_STRMTYPE_MASK
{
    DTSXDECSTRMTYPE_UNKNOWN              = 0x00000000,
    DTSXDECSTRMTYPE_DTS_LEGACY           = 0x00000001,
    DTSXDECSTRMTYPE_DTS_ES_MATRIX        = 0x00000002,
    DTSXDECSTRMTYPE_DTS_ES_DISCRETE      = 0x00000004,
    DTSXDECSTRMTYPE_DTS_9624             = 0x00000008,
    DTSXDECSTRMTYPE_DTS_ES_8CH_DISCRETE  = 0x00000010,
    DTSXDECSTRMTYPE_DTS_HIRES            = 0x00000020,
    DTSXDECSTRMTYPE_DTS_MA               = 0x00000040,
    DTSXDECSTRMTYPE_DTS_LBR              = 0x00000080,
    DTSXDECSTRMTYPE_DTS_LOSSLESS         = 0x00000100,
    DTSXDECSTRMTYPE_DTS_UHD              = 0x00000200,
    DTSXDECSTRMTYPE_DTS_UHD_MA           = 0x00000400,
    DTSXDECSTRMTYPE_DTS_UHD_LOSSLESS     = 0x00000800,
    DTSXDECSTRMTYPE_DTS_UHD_GAME         = 0x00001000,

    ///< amlogic add
    DTSXDECSTRMTYPE_DTS_HEADPHONE        = 0x10000000    ///< for headphoneX, fake streamtype
    ///< amlogic add end
} DTSXDECSTRMTYPE;

enum AML_DTSX_DRC_PROFILE
{
    DTSX2_DEC_DRC_PROFILE_LOW = 0,                            /**< DRC Low profile setting */
    DTSX2_DEC_DRC_PROFILE_MEDIUM = 1,                         /**< DRC Medium profile setting  */
    DTSX2_DEC_DRC_PROFILE_HIGH = 2,                           /**< DRC High profile setting */
    DTSX2_DEC_DRC_PROFILE_MAX = 3                             /**< This must always be the last entry on the list. Reserved for internal use only */
} DTSX_DRC_PROFILE_E;

enum AML_DTSX_DRC_DEFAULT_CURVE
{
    DTSX_DEC_DRC_DEFAULT_CURVE_NO_COMPRESSION = 0,            /**< No DRC Default Compression Curve */
    DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_FILM_STANDARD,          /**< DRC Default Compression Curve for Legacy Film Standard */
    DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_FILM_LIGHT,             /**< DRC Default Compression Curve for Legacy Film light */
    DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_MUSIC_STANDARD,         /**< DRC Default Compression Curve for Legacy Music Standard */
    DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_MUSIC_LIGHT,            /**< DRC Default Compression Curve for Legacy Music light */
    DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_SPEECH,                 /**< DRC Default Compression Curve for Legacy speech  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON1,                       /**< DRC Default Compression Curve for DTS:X Profile2 common1  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON2,                       /**< DRC Default Compression Curve for DTS:X Profile2 common2  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON3,                       /**< DRC Default Compression Curve for DTS:X Profile2 common3  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON4,                       /**< DRC Default Compression Curve for DTS:X Profile2 common4  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON5,                       /**< DRC Default Compression Curve for DTS:X Profile2 common5  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON6,                       /**< DRC Default Compression Curve for DTS:X Profile2 common6  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON7,                       /**< DRC Default Compression Curve for DTS:X Profile2 common7  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON8,                       /**< DRC Default Compression Curve for DTS:X Profile2 common8  */
    DTSX_DEC_DRC_DEFAULT_CURVE_COMMON9,                       /**< DRC Default Compression Curve for DTS:X Profile2 common9  */
    DTSX_DEC_DRC_DEFAULT_CURVE_CUSTOM,                        /**< DRC Default Compression Curve for DTS:X Profile2 custom   */
    DTSX_DEC_DRC_DEFAULT_CURVE_PREDEFINED_MAX = DTSX_DEC_DRC_DEFAULT_CURVE_CUSTOM, /**< DRC Default Compression Curve for Pre-defined curve  */
    DTSX_DEC_DRC_DEFAULT_CURVE_MAX
} DTSX_DRC_DEFAULT_CURVE_E;

typedef struct dtsx_debug_s {
    bool debug_flag;
    FILE* fp_input_raw;
    FILE* fp_dec_in_raw;
    FILE* fp_spk_pcm;
    FILE* fp_decode_pcm;
    FILE* fp_hp_pcm;
    FILE* fp_output_raw;
    FILE* fp_output_multich_pcm;
    FILE* fp_24to32_pcm;
} dtsx_debug_t;

static dtsx_debug_t _dtsx_debug = {0};
static dtsx_dec_t *_dtsx_dec = NULL;
static dtsx_config_params_t _dtsx_config_params = {
    .core1_dec_out = 2123,
    .core2_spkr_out = 2,
    .auto_config_out_for_vx = -1,
    .dec_sink_dev_type = 0,
    .pp_sink_dev_type = 0,
    .bPassthrough = 0,
    .limiter_type[DTSX_OUTPUT_SPK] = 0,
    .limiter_type[DTSX_OUTPUT_RAW] = 0,
    .limiter_type[DTSX_OUTPUT_HP] = 1,
    .drc_enable[DTSX_OUTPUT_SPK] = 1,   // PCM data route to speaker and headphone.
    .drc_enable[DTSX_OUTPUT_RAW] = 0,   // Raw data route to spdif/(e)ARC.
    .drc_enable[DTSX_OUTPUT_HP] = 0,    // PCM data route to spdif/(e)ARC.
    .drc_profile[DTSX_OUTPUT_SPK] = DTSX2_DEC_DRC_PROFILE_LOW,
    .drc_profile[DTSX_OUTPUT_RAW] = DTSX2_DEC_DRC_PROFILE_LOW,
    .drc_profile[DTSX_OUTPUT_HP] =  DTSX2_DEC_DRC_PROFILE_LOW,
    .drc_default_curve[DTSX_OUTPUT_SPK] = DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_FILM_LIGHT,
    .drc_default_curve[DTSX_OUTPUT_RAW] = DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_FILM_LIGHT,
    .drc_default_curve[DTSX_OUTPUT_HP] =  DTSX_DEC_DRC_DEFAULT_CURVE_LEGACY_FILM_LIGHT,
    .drc_cut_value[DTSX_OUTPUT_SPK] = 100,
    .drc_cut_value[DTSX_OUTPUT_RAW] = 100,
    .drc_cut_value[DTSX_OUTPUT_HP] = 100,
    .drc_boost_value[DTSX_OUTPUT_SPK] = 100,
    .drc_boost_value[DTSX_OUTPUT_RAW] = 100,
    .drc_boost_value[DTSX_OUTPUT_HP] = 100,
    .loudness_enable[DTSX_OUTPUT_SPK] = 1,  // PCM data route to speaker and headphone.
    .loudness_enable[DTSX_OUTPUT_RAW] = 0,  // Raw data route to spdif/(e)ARC.
    .loudness_enable[DTSX_OUTPUT_HP] = 0,   // PCM data route to spdif/(e)ARC.
    .loudness_target[DTSX_OUTPUT_SPK] = -20,
    .loudness_target[DTSX_OUTPUT_RAW] = -31,
    .loudness_target[DTSX_OUTPUT_HP] = -20,
    .neuralx_up_mix = 0,
    .neox_down_mix = 1,
    .sink_support_multich_pcm = 0,
    .type1_relabel_enable = 1,
#ifndef TV_AUDIO_OUTPUT
    .device_type = 0,
#else
    .device_type = 1,
#endif
    .sbr_channel_masks = AML_DTS_CHANNEL_MASK_2_0,
    .sbr_channel = 2
};
static int _convert_channel_masks_from_android_to_dtsx(int chmasks, int *channel_count);
static int _dtsx_syncword_scan(unsigned char *read_pointer, unsigned int *pTemp0);
static int _dtsx_frame_scan(dtsx_dec_t *dts_dec);
static int _dtsx_pcm_output(dtsx_dec_t *dtsx_dec);
static int _dts_raw_output(dtsx_dec_t *dtsx_dec);
static int _dts_stream_type_mapping(unsigned int stream_type);
static int _dtsx_dualcore_init(dtsx_dec_t *p_dtsx_dec);
static int _get_dtsx_function_symbol(dtsx_dec_t *p_dtsx_dec);
static void _unload_dtsx_function_symbol(dtsx_dec_t *p_dtsx_dec);
static int _dtsx_set_postprocess_dynamic_parameter(dtsx_dec_t *dtsx_dec, char *cmd);
static int _dtsx_auto_config_output_for_vx(dtsx_dec_t *dtsx_dec, int value);
static int _dtsx_spk_drc_enable(dtsx_dec_t *dtsx_dec, int value);
static int _dtsx_transcoder_drc_enable(dtsx_dec_t *dtsx_dec, int value);
static int _dtsx_hp_drc_enable(dtsx_dec_t *dtsx_dec, int value);
static int _dtsx_spk_drc_profile(dtsx_dec_t *dtsx_dec, int profile);
static int _dtsx_transcoder_drc_profile(dtsx_dec_t *dtsx_dec, int profile);
static int _dtsx_hp_drc_profile(dtsx_dec_t *dtsx_dec, int profile);
static int _dtsx_spk_drc_default_curve(dtsx_dec_t *dtsx_dec, int default_curve);
static int _dtsx_transcoder_drc_default_curve(dtsx_dec_t *dtsx_dec, int default_curve);
static int _dtsx_hp_drc_default_curve(dtsx_dec_t *dtsx_dec, int default_curve);
static int _dtsx_spk_drc_cut_value(dtsx_dec_t *dtsx_dec, int cut_value);
static int _dtsx_transcoder_drc_cut_value(dtsx_dec_t *dtsx_dec, int cut_value);
static int _dtsx_hp_drc_cut_value(dtsx_dec_t *dtsx_dec, int cut_value);
static int _dtsx_spk_drc_boost_value(dtsx_dec_t *dtsx_dec, int cut_value);
static int _dtsx_transcoder_drc_boost_value(dtsx_dec_t *dtsx_dec, int cut_value);
static int _dtsx_hp_drc_boost_value(dtsx_dec_t *dtsx_dec, int cut_value);
static int _dtsx_spk_loudness_enable(dtsx_dec_t *dtsx_dec, int value);
static int _dtsx_transcoder_loudness_enable(dtsx_dec_t *dtsx_dec, int value);
static int _dtsx_hp_loudness_enable(dtsx_dec_t *dtsx_dec, int value);
static int _dtsx_spk_loudness_target(dtsx_dec_t *dtsx_dec, int target);
static int _dtsx_transcoder_loudness_target(dtsx_dec_t *dtsx_dec, int target);
static int _dtsx_spk_loudness_target(dtsx_dec_t *dtsx_dec, int target);

#define  ANDROID_CHANNEL_MASKS_MAX_NUM 14
static const unsigned int _android_channel_masks[ANDROID_CHANNEL_MASKS_MAX_NUM] = {
AUDIO_CHANNEL_OUT_FRONT_LEFT,    AUDIO_CHANNEL_OUT_FRONT_RIGHT,
AUDIO_CHANNEL_OUT_FRONT_CENTER,  AUDIO_CHANNEL_OUT_LOW_FREQUENCY,

AUDIO_CHANNEL_OUT_SIDE_LEFT,     AUDIO_CHANNEL_OUT_SIDE_RIGHT,
AUDIO_CHANNEL_OUT_BACK_LEFT,     AUDIO_CHANNEL_OUT_BACK_RIGHT,

AUDIO_CHANNEL_OUT_TOP_FRONT_LEFT,AUDIO_CHANNEL_OUT_TOP_FRONT_RIGHT, //x.x.4
AUDIO_CHANNEL_OUT_TOP_BACK_LEFT, AUDIO_CHANNEL_OUT_TOP_BACK_RIGHT,

AUDIO_CHANNEL_OUT_TOP_SIDE_LEFT, AUDIO_CHANNEL_OUT_TOP_SIDE_RIGHT  //x.x.2
};

static const unsigned int _dtsx_channel_masks_mapping[ANDROID_CHANNEL_MASKS_MAX_NUM] = {
AML_DTS_MASK_SPEAKER_LEFT, /**< Left */
AML_DTS_MASK_SPEAKER_RIGHT, /**< Right */
AML_DTS_MASK_SPEAKER_CENTER, /**< Center */
AML_DTS_MASK_SPEAKER_LFE1, /**< Low Frequency Effects 1 */

AML_DTS_MASK_SPEAKER_Lss, /**< Left Surround on Side */
AML_DTS_MASK_SPEAKER_Rss, /**< Right Surround on Side */
AML_DTS_MASK_SPEAKER_Lsr, /**< Left Surround in Rear */
AML_DTS_MASK_SPEAKER_Rsr, /**< Right Surround in Rear */  //7.1

AML_DTS_MASK_SPEAKER_Lh, /**< Left Height in front */
AML_DTS_MASK_SPEAKER_Rh, /**< Right Height in front */
AML_DTS_MASK_SPEAKER_Lhr, /**< Left Height in Rear */
AML_DTS_MASK_SPEAKER_Rhr, /**< Right Height in Rear */

AML_DTS_MASK_SPEAKER_LS, /**< Left Surround */
AML_DTS_MASK_SPEAKER_RS, /**< Right Surround */  //5.1
};
static int _convert_channel_masks_from_android_to_dtsx(int chmasks, int *channel_count) {
    unsigned int dtsx_channel_masks = 0;
    int num = 0;
    for (int i = 0; i + 1 < ANDROID_CHANNEL_MASKS_MAX_NUM;) {
        if (chmasks & _android_channel_masks[i]) {
            if (i <= 3) {
                dtsx_channel_masks |= _dtsx_channel_masks_mapping[i];
                num++;
            } else {
                if ((_android_channel_masks[i] == AUDIO_CHANNEL_OUT_BACK_LEFT) && !(dtsx_channel_masks & AUDIO_CHANNEL_OUT_SIDE_LEFT)) {  //not exsit Lss/Rss, mapping to Ls/Rs
                    dtsx_channel_masks |= _dtsx_channel_masks_mapping[ANDROID_CHANNEL_MASKS_MAX_NUM - 2];
                    dtsx_channel_masks |= _dtsx_channel_masks_mapping[ANDROID_CHANNEL_MASKS_MAX_NUM - 1];
                } else if (_android_channel_masks[i] == AUDIO_CHANNEL_OUT_TOP_SIDE_LEFT) {//if apk set x.x.2
                    dtsx_channel_masks |= AML_DTS_MASK_SPEAKER_Lh;
                    dtsx_channel_masks |= AML_DTS_MASK_SPEAKER_Rh;
                } else {
                    dtsx_channel_masks |= _dtsx_channel_masks_mapping[i];
                    dtsx_channel_masks |= _dtsx_channel_masks_mapping[i + 1];
                }
                num += 2;
            }
        }
        i = (i <= 3) ? (i + 1) : (i + 2);
    }
    *channel_count = num;
    ALOGI("[%s:%d] channel count = %d, channel masks = 0x%x",__func__,__LINE__, *channel_count, dtsx_channel_masks);
    return dtsx_channel_masks;
}

static void endian16_convert(void *buf, int size)
{
    int i;
    unsigned short *p = (unsigned short *)buf;
    for (i = 0; i < size / 2; i++, p++) {
      *p = ((*p & 0xff) << 8) | ((*p) >> 8);
    }
}

static int _dtsx_iec61937_check_type(unsigned char *buf, int size)
{
    int i = -1;
    uint32_t *tmp_pc;
    uint32_t pc = 0;

    if (size < 8) {
        return i;
    }
    for (i = 0; i < (size - 4); i++) {
        if ((buf[i + 0] == 0x72 && buf[i + 1] == 0xf8 && buf[i + 2] == 0x1f && buf[i + 3] == 0x4e)
            || (buf[i + 0] == 0xf8 && buf[i + 1] == 0x72 && buf[i + 2] == 0x4e && buf[i + 3] == 0x1f)) {
            tmp_pc = (uint32_t*)(buf + i + 4);
            pc = *tmp_pc;
            return (pc & 0x1f);
        }
    }
    return -1;
}

static int _dtsx_syncword_scan(unsigned char *read_pointer, unsigned int *pTemp0)
{
    unsigned int ui32Temp0 = 0;
    unsigned int ui32Temp1 = 0;
    unsigned int ui32Temp2 = 0;

    ui32Temp0  = read_pointer[0];
    ui32Temp0 <<= 8;
    ui32Temp0 |= read_pointer[1];
    ui32Temp0 <<= 8;
    ui32Temp0 |= read_pointer[2];
    ui32Temp0 <<= 8;
    ui32Temp0 |= read_pointer[3];

    ui32Temp1  = read_pointer[4];
    ui32Temp1 <<= 8;
    ui32Temp1 |= read_pointer[5];
    ui32Temp1 <<= 8;
    ui32Temp1 |= read_pointer[6];
    ui32Temp1 <<= 8;
    ui32Temp1 |= read_pointer[7];

    /* 16-bit bit core stream*/
    if (ui32Temp0 == AML_DCA_SW_CORE_16   || ui32Temp0 == AML_DCA_SW_CORE_16M   ||
        ui32Temp0 == AML_DCA_SW_SUBSTREAM || ui32Temp0 ==AML_DCA_SW_SUBSTREAM_M ||
        ui32Temp0 == AML_DTSX_SYNCWORD_STANDALONE_METADATA || ui32Temp0 == AML_DTSX_SYNCWORD_STANDALONE_METADATA_M ||
        ui32Temp0 == AML_DTSX_SYNCWORD_FTOC_NONSYNC || ui32Temp0 == AML_DTSX_SYNCWORD_FTOC_NONSYNC_M)
    {
        *pTemp0 = ui32Temp0;
        return 1;
    } else if (ui32Temp0 == AML_DCA_SW_CORE_14) {
        ui32Temp2 = read_pointer[5];
        ui32Temp2 <<= 8;
        ui32Temp2 |= read_pointer[4];
        ui32Temp2 >>= 4;
        if (ui32Temp2 == AML_DCA_SW_CORE_14_EXT) {
            *pTemp0 = ui32Temp0;
            return 1;
        }
    } else if (ui32Temp0 == AML_DCA_SW_CORE_14M) {
        ui32Temp2 = read_pointer[4];
        ui32Temp2 <<= 8;
        ui32Temp2 |= read_pointer[5];
        ui32Temp2 >>= 4;
        if (ui32Temp2 == AML_DCA_SW_CORE_14_EXT) {
            *pTemp0 = ui32Temp0;
            return 1;
        }
    }

    if ((ui32Temp0 & 0xffffff00) == (AML_DCA_SW_CORE_24 & 0xffffff00) &&
       ((ui32Temp1 >> 16) & 0xFF)== (AML_DCA_SW_CORE_24 & 0xFF)) {
        *pTemp0 = ui32Temp0;
        return 1;
    }

    return 0;
}

static int _dtsx_frame_scan(dtsx_dec_t *dts_dec)
{
    int frame_size = 0;
    int unuse_size = 0;
    unsigned char *read_pointer = NULL;
    struct ring_buffer* input_rbuffer = &dts_dec->input_ring_buf;
    struct dtsx_frame_info* frame_info = &dts_dec->frame_info;

    read_pointer = input_rbuffer->start_addr + frame_info->check_pos;
    if (read_pointer <= input_rbuffer->wr) {
        unuse_size = input_rbuffer->wr - read_pointer;
    } else {
        unuse_size = input_rbuffer->size + input_rbuffer->wr - read_pointer;
    }

    ALOGV("remain :%d, unuse_size:%d, is_dts:%d, is_iec61937:%d",
        dts_dec->remain_size, unuse_size, dts_dec->is_dtscd, dts_dec->is_iec61937);
    if (dts_dec->is_dtscd) {
        frame_size = dts_dec->remain_size;
    } else if (dts_dec->is_iec61937) {
        int drop_size = 0;
        if (!frame_info->syncword || (frame_info->size <= 0)) {
            bool syncword_flag = false;

            //DTS_SYNCWORD_IEC61937 : 0xF8724E1F
            while (!syncword_flag && (unuse_size > IEC61937_HEADER_LENGTH)) {
                if (read_pointer[0] == 0x72 && read_pointer[1] == 0xf8
                    && read_pointer[2] == 0x1f && read_pointer[3] == 0x4e) {
                    syncword_flag = true;
                    frame_info->iec61937_data_type = read_pointer[4] & 0x1f;
                    frame_info->dts_type4_subtype = read_pointer[5] & 0x18; // Pc[11]~Pc[12], according to IEC61937-5.
                } else if (read_pointer[0] == 0xf8 && read_pointer[1] == 0x72
                           && read_pointer[2] == 0x4e && read_pointer[3] == 0x1f) {
                    syncword_flag = true;
                    frame_info->is_little_endian = true;
                    frame_info->iec61937_data_type = read_pointer[5] & 0x1f;
                    frame_info->dts_type4_subtype = read_pointer[4] & 0x18; // Pc[11]~Pc[12], according to IEC61937-5.
                }

                if (syncword_flag) {
                    if ((frame_info->iec61937_data_type == DTS_TYPE_I)
                        || (frame_info->iec61937_data_type == DTS_TYPE_II)
                        || (frame_info->iec61937_data_type == DTS_TYPE_III)
                        || (frame_info->iec61937_data_type == DTS_TYPE_IV)) {
                        frame_info->syncword = 0xF8724E1F;
                    } else {
                        syncword_flag = false;
                    }
                }

                if (!syncword_flag) {
                    read_pointer++;
                    unuse_size--;
                    if (read_pointer > (input_rbuffer->start_addr + input_rbuffer->size)) {
                        read_pointer = input_rbuffer->start_addr;
                    }
                }
            }

            //ALOGD("DTS Sync=%d, little endian=%d, dts type=0x%x\n", syncword_flag, frame_info->is_little_endian, frame_info->iec61937_data_type);
            if (syncword_flag) {
                // point to pd
                read_pointer = read_pointer + IEC61937_PD_OFFSET;
                //ALOGD("read_pointer[0]:0x%x read_pointer[1]:0x%x",read_pointer[0],read_pointer[1]);
                if (frame_info->is_little_endian) {
                    frame_size = (read_pointer[1] | read_pointer[0] << 8);
                } else {
                    frame_size = (read_pointer[0] | read_pointer[1] << 8);
                }

                if (frame_info->iec61937_data_type == DTS_TYPE_I ||
                    frame_info->iec61937_data_type == DTS_TYPE_II ||
                    frame_info->iec61937_data_type == DTS_TYPE_III) {
                    // these DTS type use bits length for PD
                    frame_size = frame_size >> 3;
                    // point to the address after pd
                    read_pointer = read_pointer + IEC61937_PD_SIZE;
                } else if ((frame_info->iec61937_data_type == DTS_TYPE_IV)
                            && (unuse_size > IEC_DTS_HD_APPEND_LENGTH + IEC61937_HEADER_LENGTH)) {
                    read_pointer = read_pointer + IEC61937_PD_SIZE;
                    if (frame_info->dts_type4_subtype == DTS_TYPE_IV_SUB_TYPE_DTS_HD) {
                        /*
                        Structure of the IEC Data Burst for DTS Type 4 within DTS-HD sub type.
                         ———————————————————————————————————————————————————————————————————————————————————————————————————————————————————
                        | Filed name  |Pa |Pb |Pc |Pd |Chunk Index 1|Chunk Index 2|Reserved|Status Register|Chunk ID|Chunk Size| audio data |
                        ————————————————————————————————————————————————————————————————————————————————————————————————————————————————————
                        |Size in bytes| 2 | 2 | 2 | 2 |     1       |      1      |    5   |     1         |    2   |     2    |  Chunk Size|
                         ———————————————————————————————————————————————————————————————————————————————————————————————————————————————————

                         Chunk Index and Chunk ID Values
                         ———————————————————————————————————————————————————————
                        |Chunk Index Value|Chunk ID|    DESCRIPTION             |
                         ———————————————————————————————————————————————————————
                        |       0         | 0x0000 |   No chunk index entry     |
                         ———————————————————————————————————————————————————————
                        |       1         | 0xFEFE |DTS Presentation audio chunk|
                         ———————————————————————————————————————————————————————
                        |       5         | 0xFAFA |   DTS Command chunk        |
                         ———————————————————————————————————————————————————————
                        |all other values |        |       Reserved             |
                         ———————————————————————————————————————————————————————
                         PS:Chunk Size is the audio data size
                        */
                        if (!frame_info->is_little_endian) {
                            if (read_pointer[1] != 0x1) {
                                ALOGV("NON DTS-HD Audio chunk\n");
                                frame_size = 0;
                            } else {
                                if (read_pointer[8] == 0xfe && read_pointer[9] == 0xfe) {
                                    frame_size = (read_pointer[10] | read_pointer[11] << 8);
                                } else {
                                    ALOGE("DTS HD error data\n");
                                    frame_size = 0;
                                }
                            }
                        } else {
                            if (read_pointer[0] != 0x1) {
                                ALOGV("NON DTS-HD Audio chunk\n");
                                frame_size = 0;
                            } else {
                                if (read_pointer[9] == 0xfe && read_pointer[8] == 0xfe) {
                                    frame_size = (read_pointer[11] | read_pointer[10] << 8);
                                } else {
                                    ALOGE("DTS HD error data\n");
                                    frame_size = 0;
                                }
                            }
                        }
                    } else if (frame_info->dts_type4_subtype == DTS_TYPE_IV_SUB_TYPE_DTS_UHD) {
                        /*
                        Structure of the IEC Data Burst for DTS Type 4 within DTS-UHD sub type.
                         ——————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————
                        | Filed name  |Pa |Pb |Pc |Pd |MB_Control_Byte|Chunk Index 1|Chunk Index 2|Reserved|Aux1|Aux2|Status Register|Chunk ID|Chunk Size| audio data |
                        ————————————————————————————————————————————————————————————————————————————————————————————————————————————————————
                        |Size in bytes| 2 | 2 | 2 | 2 |     1        |      1      |    1        |     2  |  1 |  1 |     1         |   2    |     2     | Chunk Size|
                         ————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————————
                        */
                        if (!frame_info->is_little_endian) {
                            if (read_pointer[0] != 0x1 && read_pointer[0] != 0x2) {
                                ALOGV("NON DTS-HD Audio chunk\n");
                                frame_size = 0;
                            } else {
                                if (read_pointer[8] == 0xfe && read_pointer[9] == 0xfe) {
                                    frame_size = (read_pointer[10] | read_pointer[11] << 8);
                                } else {
                                    ALOGE("DTS HD error data\n");
                                    frame_size = 0;
                                }
                            }
                        } else {
                            if (read_pointer[1] != 0x1 && read_pointer[1] != 0x2) {
                                ALOGV("NON DTS-HD Audio chunk\n");
                                frame_size = 0;
                            } else {
                                if (read_pointer[9] == 0xfe && read_pointer[8] == 0xfe) {
                                    frame_size = (read_pointer[11] | read_pointer[10] << 8);
                                } else {
                                    ALOGE("DTS HD error data\n");
                                    frame_size = 0;
                                }
                            }
                        }
                    } else {
                        ALOGE("DTS IEC61937 TYPE_IV sub-type:%d not support yet.", frame_info->dts_type4_subtype);
                        frame_size = 0;
                    }
                    read_pointer = read_pointer + IEC_DTS_HD_APPEND_LENGTH;
                }
            }

            if (read_pointer >= input_rbuffer->rd) {
                drop_size = read_pointer - input_rbuffer->rd;
            } else {
                drop_size = input_rbuffer->size + read_pointer - input_rbuffer->rd;
            }

            if (drop_size > 0) {
                ring_buffer_seek(input_rbuffer, drop_size);
                dts_dec->remain_size -= drop_size;
            }
        } else {
            frame_size = frame_info->size;
        }

        frame_info->check_pos = read_pointer - input_rbuffer->start_addr;
        frame_info->size = frame_size;
        if ((dts_dec->remain_size >= frame_size) && (frame_size > 0)) {
            frame_info->syncword = 0;
            frame_info->check_pos += frame_size;
            if (frame_info->check_pos >= input_rbuffer->size) {
                frame_info->check_pos -= input_rbuffer->size;
            }
        } else {
            frame_size = 0;
        }
    } else {
        unsigned int syncword = 0;
        unsigned int check_size = 0;
        int tmp_syncword_pos = -1;
        int first_sync_word_pos = 0;
        while ((frame_size <= 0) && (unuse_size > IEC61937_HEADER_LENGTH)) {
            if (_dtsx_syncword_scan(read_pointer, &syncword)) {
                tmp_syncword_pos = read_pointer - input_rbuffer->start_addr;
                if (!frame_info->syncword) {
                    frame_info->syncword_pos = tmp_syncword_pos;
                    frame_info->syncword = syncword;
                    first_sync_word_pos = tmp_syncword_pos;
                } else {
                    if ((syncword == frame_info->syncword) ||
                        (AML_DTSX_FTOC_SYNC(syncword) && AML_DTSX_FTOC_SYNC(frame_info->syncword))) {
                        if (tmp_syncword_pos >= frame_info->syncword_pos) {
                            frame_size = tmp_syncword_pos - frame_info->syncword_pos;
                        } else {
                            frame_size = input_rbuffer->size + tmp_syncword_pos - frame_info->syncword_pos;
                        }
                        frame_info->syncword_pos = tmp_syncword_pos;
                        frame_info->syncword = syncword;
                    }
                }

                frame_info->dts_type4_subtype = DTS_TYPE_IV_SUB_TYPE_DTS_HD;
                ALOGV("syncword :0x%x, syncword_pos:%d", frame_info->syncword, frame_info->syncword_pos);
            }

            unuse_size--;
            read_pointer++;
            check_size++;
            if (read_pointer > (input_rbuffer->start_addr + input_rbuffer->size)) {
                read_pointer = input_rbuffer->start_addr;
            }
        }

        frame_info->check_pos = read_pointer - input_rbuffer->start_addr;

        ALOGV("check_pos:%d, syncword_pos:%d, read_pointer:%p, check_size:%d",
            frame_info->check_pos, frame_info->syncword_pos, read_pointer, check_size);

        // no valid frame was found beyond size of MAX_DCA_FRAME_LENGTH, maybe it is dirty data, so drop it
        if ((frame_size <= 0) && (check_size >= (MAX_DTS_FRAME_LENGTH - IEC61937_HEADER_LENGTH))) {
            ring_buffer_seek(input_rbuffer, check_size);
            dts_dec->remain_size -= check_size;
            frame_info->syncword_pos = 0;
            frame_info->syncword = 0;
            frame_size = 0;
            ALOGI("no valid frame, drop %d bytes.", check_size);
        } else if ((frame_size > 0) && (first_sync_word_pos > 0)) {
            // drop the dirty data in the beginning.
            ring_buffer_seek(input_rbuffer, first_sync_word_pos);
            dts_dec->remain_size -= first_sync_word_pos;
            ALOGI("drop %d bytes before found the syncword.", first_sync_word_pos);
        } else if ((frame_size <= 0) && (check_size < (MAX_DTS_FRAME_LENGTH - IEC61937_HEADER_LENGTH))) {
            frame_size = 0;
        }
    }

    if (_dtsx_debug.debug_flag) {
        ALOGD("%s remain size:%d, frame size:%d, is dtscd:%d, is iec61937:%d endian:%d",
            __func__, dts_dec->remain_size, frame_size, dts_dec->is_dtscd, dts_dec->is_iec61937, frame_info->is_little_endian);
    }

    return frame_size;
}

static int _dtsx_pcm_output(dtsx_dec_t *dtsx_dec)
{
    aml_dec_t *aml_dec = (aml_dec_t *)dtsx_dec;
    dec_data_info_t *dec_pcm_data = &aml_dec->dec_pcm_data;
    int nSampleRate = 0;
    int nChannel = 0;
    int nBitWidth = 0;
    uint32_t nChannelMask = 0;
    AML_DTSX_OUTPUT_TYPE cur_dtsx_output_type = DTSX_OUTPUT_SPK;
    if (dtsx_dec->sink_support_multich_pcm && dtsx_dec->core2_pcm_out_info.channel_num != 2)
        cur_dtsx_output_type = DTSX_OUTPUT_HP;

    if (dtsx_dec->dtsxHandle.postprocess_get_out_info2) {
        int rc = dtsx_dec->dtsxHandle.postprocess_get_out_info2(dtsx_dec->p_dtsx_pp_inst, cur_dtsx_output_type, &nSampleRate, &nChannel, &nBitWidth, &nChannelMask);
        if (rc != 0) {
            ALOGE("[%s:%d] postprocess_get_out_info2 fail", __func__, __LINE__);
        } else {
            dtsx_dec->core2_pcm_out_info.sample_rate = nSampleRate;
            dtsx_dec->core2_pcm_out_info.channel_num = nChannel;
            dtsx_dec->core2_pcm_out_info.bytes_per_sample = nBitWidth / 8;
            dtsx_dec->core2_pcm_out_info.channel_mask = nChannelMask;
        }
    } else {
        int rc = dtsx_dec->dtsxHandle.postprocess_get_out_info(dtsx_dec->p_dtsx_pp_inst, cur_dtsx_output_type, &nSampleRate, &nChannel, &nBitWidth);
        if (rc != 0) {
            ALOGE("[%s:%d] postprocess_get_out_info fail", __func__, __LINE__);
        } else {
            dtsx_dec->core2_pcm_out_info.sample_rate = nSampleRate;
            dtsx_dec->core2_pcm_out_info.channel_num = nChannel;
            dtsx_dec->core2_pcm_out_info.bytes_per_sample = nBitWidth / 8;
            /* The legacy API cannot obtain the channel mask, so it is judged based on the channel num simply. */
            if (nChannel == 6)
                dtsx_dec->core2_pcm_out_info.channel_mask = AML_DTS_CHANNEL_MASK_5_1;
            else if (nChannel == 8)
                dtsx_dec->core2_pcm_out_info.channel_mask = AML_DTS_CHANNEL_MASK_7_1;
            else
                dtsx_dec->core2_pcm_out_info.channel_mask = AML_DTS_CHANNEL_MASK_2_0;
        }
    }

    /* VX(VirtualX) uses 2CH as input by default.
     * When the output changes from stereo to multi-ch,
     * VX needs at least one frame of decoded information to configure the number of channel correctly.
     * So mute to the first frame to avoid abnormal sound caused by wrong configuration.
     */
    if (dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type] > dec_pcm_data->buf_size) {
        ALOGI("[%s:%d] realloc dec_pcm_data buffer from (%d) to (%u)", __func__, __LINE__,
            dec_pcm_data->buf_size, dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type]);
        dec_pcm_data->buf = aml_audio_realloc(dec_pcm_data->buf, dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type]);
        if (dec_pcm_data->buf == NULL) {
            ALOGE("[%s:%d] realloc for dec_pcm_data buffer(%u) failed", __func__, __LINE__,
                dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type]);
            return AML_DEC_RETURN_TYPE_FAIL;
        }
        dec_pcm_data->buf_size = dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type];
    }
    memcpy(dec_pcm_data->buf, dtsx_dec->a_dtsx_pp_output[cur_dtsx_output_type], dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type]);

    int read_space = get_buffer_read_space(&dtsx_dec->spdif_ring_buffer);
    if (!dtsx_dec->is_support_multi_ch_speaker && dtsx_dec->device_type == TV && dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP] > 0) {
        if (get_buffer_write_space(&dtsx_dec->spdif_ring_buffer) < dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP] && read_space > 0) {
            ALOGE("spdif ringbuffer has not enough, drop %d bytes, reset size to %d",
                get_buffer_read_space(&dtsx_dec->spdif_ring_buffer),
                CLIP32((int64_t)dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP] + (int64_t)read_space));
            ring_buffer_reset_size(&dtsx_dec->spdif_ring_buffer,
                     CLIP32((int64_t)dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP] + (int64_t)read_space));
        }
        ring_buffer_write(&dtsx_dec->spdif_ring_buffer,
                        dtsx_dec->a_dtsx_pp_output[DTSX_OUTPUT_HP],
                        dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP], 0);
    }


    if (_dtsx_debug.fp_spk_pcm) {
        fwrite(dec_pcm_data->buf, 1, dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type], _dtsx_debug.fp_spk_pcm);
    }

    if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3)
        dec_pcm_data->data_format = AUDIO_FORMAT_PCM_32_BIT;
    else
        dec_pcm_data->data_format = AUDIO_FORMAT_PCM_16_BIT;
    dec_pcm_data->data_ch = nChannel;
    dec_pcm_data->data_sr = nSampleRate;
    dec_pcm_data->data_len = dtsx_dec->a_dtsx_pp_output_size[cur_dtsx_output_type];

    if (_dtsx_debug.debug_flag) {
        ALOGD("pcm_spk_output: length:%d sr:%d ch:%d",
            dec_pcm_data->data_len,
            dec_pcm_data->data_sr,
            dec_pcm_data->data_ch);
    }

    return AML_DEC_RETURN_TYPE_OK;
}

static int _dtsx_spdif_pcm_output(dtsx_dec_t *dtsx_dec)
{
    aml_dec_t *aml_dec = (aml_dec_t *)dtsx_dec;
    dec_data_info_t *spdif_pcm_data = &aml_dec->spdif_pcm_data;

    if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP] > spdif_pcm_data->buf_size) {
        ALOGI("[%s:%d] realloc bus[2] buffer from (%d) to (%u)", __func__, __LINE__,
            spdif_pcm_data->buf_size, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP]);
        spdif_pcm_data->buf = aml_audio_realloc(spdif_pcm_data->buf, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP]);
        if (spdif_pcm_data->buf == NULL) {
            ALOGE("[%s:%d] realloc for bus[2] buffer(%u) failed", __func__, __LINE__,
                dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP]);
            return AML_DEC_RETURN_TYPE_FAIL;
        }
        spdif_pcm_data->buf_size = dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP];
    }
    memcpy(spdif_pcm_data->buf, dtsx_dec->a_dtsx_pp_output[DTSX_OUTPUT_HP], dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP]);

    if (_dtsx_debug.fp_hp_pcm) {
        fwrite(dtsx_dec->a_dtsx_pp_output[DTSX_OUTPUT_HP], 1, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP], _dtsx_debug.fp_hp_pcm);
    }

    if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3)
        spdif_pcm_data->data_format = AUDIO_FORMAT_PCM_32_BIT;
    else
        spdif_pcm_data->data_format = AUDIO_FORMAT_PCM_16_BIT;

    spdif_pcm_data->sub_format = spdif_pcm_data->data_format;
    spdif_pcm_data->data_ch = 2;
    spdif_pcm_data->data_sr = 48000;
    spdif_pcm_data->data_len = dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP];

    if (_dtsx_debug.debug_flag) {
        ALOGD("pcm_spdif_output: length:%d sr:%d ch:%d",
            spdif_pcm_data->data_len,
            spdif_pcm_data->data_sr,
            spdif_pcm_data->data_ch);
    }

    return AML_DEC_RETURN_TYPE_OK;
}

static int _dtsx_multich_pcm_output(dtsx_dec_t *dtsx_dec)
{
    aml_dec_t *aml_dec = (aml_dec_t *)dtsx_dec;
    dec_data_info_t *dec_multich_pcm_data = &aml_dec->dec_multich_pcm_data;
    unsigned int syncword = 0;
    int nSampleRate = 0;
    int nChannel = 0;
    int nBitWidth = 0;
    int rc = dtsx_dec->dtsxHandle.postprocess_get_out_info(dtsx_dec->p_dtsx_pp_inst, DTSX_OUTPUT_SPK, &nSampleRate, &nChannel, &nBitWidth);
    if (rc != 0) {
        ALOGE("[%s:%d] postprocess_get_out_info fail", __func__, __LINE__);
    }
    if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK] > dec_multich_pcm_data->buf_size) {
        ALOGI("[%s:%d] realloc dec_multich_pcm_data buffer from (%d) to (%u)", __func__, __LINE__,
            dec_multich_pcm_data->buf_size, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK]);
        dec_multich_pcm_data->buf = aml_audio_realloc(dec_multich_pcm_data->buf, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK]);
        if (dec_multich_pcm_data->buf == NULL) {
            ALOGE("[%s:%d] realloc for dec_multich_pcm_data buffer(%u) failed", __func__, __LINE__, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK]);
            return AML_DEC_RETURN_TYPE_FAIL;
        }
        dec_multich_pcm_data->buf_size = dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK];
    }

    memcpy(dec_multich_pcm_data->buf, dtsx_dec->a_dtsx_pp_output[DTSX_OUTPUT_SPK], dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK]);
    if (_dtsx_debug.fp_output_multich_pcm) {
        fwrite(dec_multich_pcm_data->buf, 1, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK], _dtsx_debug.fp_output_multich_pcm);
    }

    if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3)
        dec_multich_pcm_data->data_format = AUDIO_FORMAT_PCM_32_BIT;
    else
        dec_multich_pcm_data->data_format = AUDIO_FORMAT_PCM_16_BIT;
    dec_multich_pcm_data->data_ch = nChannel;
    dec_multich_pcm_data->data_sr = nSampleRate;
    dec_multich_pcm_data->data_len = dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK];

    if (_dtsx_debug.debug_flag) {
        ALOGD("multich_pcm_output: length:%d sr:%d ch:%d",
            dec_multich_pcm_data->data_len,
            dec_multich_pcm_data->data_sr,
            dec_multich_pcm_data->data_ch);
    }

    return AML_DEC_RETURN_TYPE_OK;
}

static int _dtsx_raw_output(dtsx_dec_t *dtsx_dec)
{
    aml_dec_t *aml_dec = (aml_dec_t *)dtsx_dec;
    dec_data_info_t *dec_raw_data = &aml_dec->dec_raw_data;
    unsigned int syncword = 0;
    int nSampleRate = 0;
    int nChannel = 0;
    int nBitWidth = 0;
    int dts_iec61937_type = -1;
    int rc = dtsx_dec->dtsxHandle.postprocess_get_out_info(dtsx_dec->p_dtsx_pp_inst, DTSX_OUTPUT_RAW, &nSampleRate, &nChannel, &nBitWidth);
    if (rc != 0) {
        ALOGE("[%s:%d] postprocess_get_out_info fail", __func__, __LINE__);
    }

    if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW] > dec_raw_data->buf_size) {
        ALOGI("[%s:%d] realloc bus[1] buffer from (%d) to (%u)", __func__, __LINE__,
            dec_raw_data->buf_size, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW]);
        dec_raw_data->buf = aml_audio_realloc(dec_raw_data->buf, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW]);
        if (dec_raw_data->buf == NULL) {
            ALOGE("[%s:%d] realloc for bus[1] buffer(%u) failed", __func__, __LINE__, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW]);
            return AML_DEC_RETURN_TYPE_FAIL;
        }
        dec_raw_data->buf_size = dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW];
    }
    memcpy(dec_raw_data->buf, dtsx_dec->a_dtsx_pp_output[DTSX_OUTPUT_RAW], dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW]);
    if (_dtsx_debug.fp_output_raw) {
        fwrite(dec_raw_data->buf, 1, dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW], _dtsx_debug.fp_output_raw);
    }

    dec_raw_data->data_format = AUDIO_FORMAT_IEC61937;

    // TODO: Check the @nSampleRate from postprocess is correct or not.
    nChannel = nChannel > 2 ? 8 : 2;

    /*we check whether the data is iec61937 or dts raw*/
    dec_raw_data->is_dtscd = _dtsx_syncword_scan(dec_raw_data->buf, &syncword);
    dec_raw_data->data_ch = nChannel;
    dec_raw_data->data_sr = nSampleRate;
    dec_raw_data->data_len = dtsx_dec->a_dtsx_pp_output_size[1];

    if (dec_raw_data->is_dtscd) {
        dec_raw_data->sub_format = AUDIO_FORMAT_DTS;
        dts_iec61937_type = DTS_TYPE_I;
    } else {
        /* spdif type，set output format 48K 2ch
         * hdmi mode，type4，1xI2S，set output format 192K 2ch
         * hdmi mode，type4，4xI2S，set output format 192K 8ch
         */
        if (nChannel == 8) {// hbr
            dec_raw_data->sub_format = AUDIO_FORMAT_DTS_HD;
            dts_iec61937_type = DTS_TYPE_IV;
        } else {
            dts_iec61937_type = _dtsx_iec61937_check_type(dec_raw_data->buf, dec_raw_data->buf_size);
            if (dts_iec61937_type == DTS_TYPE_IV) {
                dec_raw_data->sub_format = AUDIO_FORMAT_DTS_HD;
            } else {
                dec_raw_data->sub_format = AUDIO_FORMAT_DTS;
            }
        }
    }

    if (_dtsx_debug.debug_flag) {
        ALOGD("raw_output: length:%d sr:%d ch:%d dtscd:%d sub_format:0x%x iec_type:0x%x",
            dec_raw_data->data_len,
            dec_raw_data->data_sr,
            dec_raw_data->data_ch,
            dec_raw_data->is_dtscd,
            dec_raw_data->sub_format,
            dts_iec61937_type);
    }
    return 0;
}


static void _unload_dtsx_function_symbol(dtsx_dec_t *p_dtsx_dec)
{
    p_dtsx_dec->dtsxHandle.dec_init = NULL;
    p_dtsx_dec->dtsxHandle.dec_process= NULL;
    p_dtsx_dec->dtsxHandle.dec_deinit= NULL;
    p_dtsx_dec->dtsxHandle.dec_getinfo= NULL;
    p_dtsx_dec->dtsxHandle.dec_getparameter = NULL;
    p_dtsx_dec->dtsxHandle.postprocess_init = NULL;
    p_dtsx_dec->dtsxHandle.postprocess_deinit= NULL;
    p_dtsx_dec->dtsxHandle.postprocess_proc= NULL;
    p_dtsx_dec->dtsxHandle.metadata_update= NULL;
    p_dtsx_dec->dtsxHandle.postprocess_get_out_info= NULL;
    p_dtsx_dec->dtsxHandle.postprocess_dynamic_parameter_set= NULL;
    if (p_dtsx_dec->dtsxHandle.dtsxLibHandler != NULL) {
        dlclose(p_dtsx_dec->dtsxHandle.dtsxLibHandler);
        p_dtsx_dec->dtsxHandle.dtsxLibHandler = NULL;
    }
}

static int _get_dtsx_function_symbol(dtsx_dec_t *p_dtsx_dec)
{
    void *_dtsxLibHandler = NULL;
    ALOGI("[%s:%d] in", __func__, __LINE__);
    p_dtsx_dec->dtsxHandle.dtsxLibHandler = dlopen(DTSX_LIB_PATH_A, RTLD_NOW);
    //open 32bit so failed, here try to open the 64bit dtsx so.
    if (p_dtsx_dec->dtsxHandle.dtsxLibHandler == NULL) {
        p_dtsx_dec->dtsxHandle.dtsxLibHandler = dlopen(DTSX_LIB64_PATH_A, RTLD_NOW);
        ALOGI("%s, 64bit lib:%s, _dtsxHandleLibHandler:%p\n", __FUNCTION__, DTSX_LIB64_PATH_A, p_dtsx_dec->dtsxHandle.dtsxLibHandler);
    }
    if (!p_dtsx_dec->dtsxHandle.dtsxLibHandler) {
        ALOGE("%s, failed to open (libHwAudio_dtsx.so), %s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[_dtsxHandleLibHandler]", __FUNCTION__, __LINE__);
    }

    _dtsxLibHandler = p_dtsx_dec->dtsxHandle.dtsxLibHandler;
    p_dtsx_dec->dtsxHandle.dec_init = (int (*)(void **, unsigned int, const char **))dlsym(_dtsxLibHandler, "dtsx_decoder_init");
    if (p_dtsx_dec->dtsxHandle.dec_init == NULL) {
        ALOGE("%s,can't find dts_decoder_init,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_decoder_init:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.dec_process = (int (*)(void *, const unsigned char *, unsigned int, unsigned char **,unsigned int *))dlsym(_dtsxLibHandler, "dtsx_decoder_process");
    if (p_dtsx_dec->dtsxHandle.dec_process == NULL) {
        ALOGE("%s,can't find dts_decoder_process,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_decoder_process:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.dec_deinit = (int (*)(void *))dlsym(_dtsxLibHandler, "dtsx_decoder_deinit");
    if (p_dtsx_dec->dtsxHandle.dec_deinit == NULL) {
        ALOGE("%s,can't find dts_decoder_deinit,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_decoder_deinit:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.dec_getinfo = (int (*)(void *, int, int *, int *, int *))dlsym(_dtsxLibHandler, "dtsx_decoder_get_out_info");
    if (p_dtsx_dec->dtsxHandle.dec_getinfo == NULL) {
        ALOGE("%s,can not find decoder getinfo function,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_decoder_getinfo:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.dec_getparameter = (int (*)(void *, dtsxParameterType_t , void *))dlsym(_dtsxLibHandler, "dtsx_decoder_get_parameter");
    if ( p_dtsx_dec->dtsxHandle.dec_getparameter == NULL)  {
        ALOGE("%s,can not find decoder get parameter function,%s\n", __FUNCTION__, dlerror());
    } else {
        ALOGV("<%s::%d>--[dts_decoder_getparameter:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.postprocess_init = (int (*)(void **, unsigned int, const char **))dlsym(_dtsxLibHandler, "dtsx_postprocess_init");
    if (p_dtsx_dec->dtsxHandle.postprocess_init == NULL) {
        ALOGE("%s,can not find decoder getinfo function,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_postprocess_init:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.postprocess_deinit = (int (*)(void *))dlsym(_dtsxLibHandler, "dtsx_postprocess_deinit");
    if (p_dtsx_dec->dtsxHandle.postprocess_deinit == NULL) {
        ALOGE("%s,can not find decoder getinfo function,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_postprocess_deinit:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.postprocess_proc = (int (*)(void *, const unsigned char *, unsigned int, unsigned char **,unsigned int *))dlsym(_dtsxLibHandler, "dtsx_postprocess_proc");
    if (p_dtsx_dec->dtsxHandle.postprocess_proc == NULL) {
        ALOGE("%s,can not find decoder getinfo function,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_postprocess_proc:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.metadata_update = (int (*)(void *, void *))dlsym(_dtsxLibHandler, "dtsx_metadata_update");
    if (p_dtsx_dec->dtsxHandle.metadata_update == NULL) {
        ALOGE("%s,can not find decoder getinfo function,%s\n", __FUNCTION__, dlerror());
        return -1;
    } else {
        ALOGV("<%s::%d>--[dts_metadata_update:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.postprocess_get_out_info = (int (*)(void *, int, int *, int *, int *))dlsym(_dtsxLibHandler, "dtsx_postprocess_get_out_info");
    if (p_dtsx_dec->dtsxHandle.postprocess_get_out_info == NULL) {
        ALOGE("%s,can not find postprocess getinfo function,%s\n", __FUNCTION__, dlerror());
    } else {
        ALOGV("<%s::%d>--[dts_postprocess_getinfo:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.postprocess_get_out_info2 = (int (*)(void *, int, int *, int *, int *, unsigned int *))dlsym(_dtsxLibHandler, "dtsx_postprocess_get_out_info2");
    if (p_dtsx_dec->dtsxHandle.postprocess_get_out_info2 == NULL) {
        ALOGE("%s,can not find postprocess getinfo2 function,%s\n", __FUNCTION__, dlerror());
    } else {
        ALOGV("<%s::%d>--[dts_postprocess_getinfo2:]", __FUNCTION__, __LINE__);
    }

    p_dtsx_dec->dtsxHandle.postprocess_dynamic_parameter_set = (int (*)(void *, unsigned int, const char **))dlsym(_dtsxLibHandler, "dtsx_postprocess_dynamic_parameter_set");
    if (p_dtsx_dec->dtsxHandle.postprocess_dynamic_parameter_set == NULL) {
        ALOGE("%s,can not find postprocess dynamic_parameter_set function,%s\n", __FUNCTION__, dlerror());
    } else {
        ALOGV("<%s::%d>--[dts_postprocess_dynamic_parameter_set:]", __FUNCTION__, __LINE__);
    }

    ALOGI("[%s:%d] out", __func__, __LINE__);
    return 0;
}

static int _aml_dtsx_dualcore_init(dtsx_dec_t *p_dtsx_dec)
{
    ALOGI("[%s:%d] in", __func__, __LINE__);
    if (!p_dtsx_dec) {
        ALOGE("p_dtsx_dec is NULL");
        goto DTSX_DUALCORE_INIT_FAIL;
    }

    int cmd_count = 0;
    int ret = 0;
    Func_dtsx_decoder_init _dtsx_dec_init = NULL;

    if (_get_dtsx_function_symbol(p_dtsx_dec) < 0) {
        goto DTSX_DUALCORE_INIT_FAIL;
    }

    dtsx_config_params_t *p_config_params = &(p_dtsx_dec->dtsxHandle.config_params);

    /*For stb case,decoder don't enable LnD*/
    if (p_dtsx_dec->device_type == STB) {
        _dtsx_config_params.drc_boost_value[DTSX_OUTPUT_SPK] = 0;
        _dtsx_config_params.drc_cut_value[DTSX_OUTPUT_SPK] = 0;
        _dtsx_config_params.loudness_enable[DTSX_OUTPUT_SPK] = 0;
    }

    /* Prepare the init argv for core1 decoder */
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_core1_max_spkrout=%d", p_config_params->core1_dec_out);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_unalignedsyncword");
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_dec_sinkdevtype=%d", p_config_params->dec_sink_dev_type);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_passthrough_enable=%d", p_config_params->bPassthrough);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_core1_out_bitwidth=%d", p_config_params->core1_out_bitwidth);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_sink_support_multich_pcm=%d", p_config_params->sink_support_multich_pcm);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_type1_relabel_enable=%d", p_config_params->type1_relabel_enable);

    _dtsx_dec_init = p_dtsx_dec->dtsxHandle.dec_init;
    ret = (_dtsx_dec_init)(&p_dtsx_dec->p_dtsx_dec_inst, cmd_count, (const char **)(p_dtsx_dec->init_argv));
    if (ret != 0) {
        ALOGE("_aml_dts_decoder_init fail:%d", ret);
        goto DTSX_DUALCORE_INIT_FAIL;
    }

    /* Prepare the init argv for core2 post processing */
    cmd_count = 0;
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_core2_input_48k=%d", 1);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_pp_sinkdevtype=%d", p_config_params->pp_sink_dev_type);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_core2_spkrout=%d", 2);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_config_output_for_vx=%d", p_config_params->auto_config_out_for_vx);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_core2_out_bitwidth=%d", p_config_params->core2_out_bitwidth);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_core2_output_multich_pcm=%d", p_config_params->sink_support_multich_pcm);

    // hybrid limiting in linked mode (Medium MIPS)
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_limitertype=%d", p_config_params->limiter_type[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_limitertype=%d", p_config_params->limiter_type[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_limitertype=%d", p_config_params->limiter_type[DTSX_OUTPUT_HP]);

    // Range: [-60, -10]
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_loudnesstarget=%d", p_config_params->loudness_target[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_loudnesstarget=%d", p_config_params->loudness_target[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_loudnesstarget=%d", p_config_params->loudness_target[DTSX_OUTPUT_HP]);

    // Loudness enable
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_loudnessenable=%d", p_config_params->loudness_enable[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_loudnessenable=%d", p_config_params->loudness_enable[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_loudnessenable=%d", p_config_params->loudness_enable[DTSX_OUTPUT_HP]);

    // DRC Medium profile setting
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_drcprofile=%d", p_config_params->drc_profile[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcprofile=%d", p_config_params->drc_profile[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_drcprofile=%d", p_config_params->drc_profile[DTSX_OUTPUT_HP]);

    // DRC Default Compression Curve for Legacy Music Light
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_drcdefaultcurve=%d", p_config_params->drc_default_curve[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcdefaultcurve=%d", p_config_params->drc_default_curve[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_drcdefaultcurve=%d", p_config_params->drc_default_curve[DTSX_OUTPUT_HP]);

    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_drccutvalue=%d", p_config_params->drc_cut_value[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drccutvalue=%d", p_config_params->drc_cut_value[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_drccutvalue=%d", p_config_params->drc_cut_value[DTSX_OUTPUT_HP]);

    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_drcboostvalue=%d", p_config_params->drc_boost_value[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcboostvalue=%d", p_config_params->drc_boost_value[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_drcboostvalue=%d", p_config_params->drc_boost_value[DTSX_OUTPUT_HP]);

    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_spk_drcenable=%d", p_config_params->drc_enable[DTSX_OUTPUT_SPK]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcenable=%d", p_config_params->drc_enable[DTSX_OUTPUT_RAW]);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_hp_drcenable=%d", p_config_params->drc_enable[DTSX_OUTPUT_HP]);

    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_neuralxupmixenable=%d", p_config_params->neuralx_up_mix);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_neoxdownmixenable=%d", p_config_params->neox_down_mix);

    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_device_type=%d", p_config_params->device_type);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_sbr_channel_masks=%d", p_config_params->sbr_channel_masks);
    snprintf(p_dtsx_dec->init_argv[cmd_count++], DTSX_PARAM_STRING_LEN, "dtsx_sbr_channel=%d", p_config_params->sbr_channel);

    ret = (p_dtsx_dec->dtsxHandle.postprocess_init)(&p_dtsx_dec->p_dtsx_pp_inst, cmd_count, (const char **)(p_dtsx_dec->init_argv));
    if (ret != 0) {
        ALOGE("_aml_dts_decoder_process fail:%d", ret);
        goto DTSX_DUALCORE_INIT_FAIL;
    }

    ALOGI("[%s:%d] out", __func__, __LINE__);
    return 0;

DTSX_DUALCORE_INIT_FAIL:
    if (p_dtsx_dec && p_dtsx_dec->p_dtsx_dec_inst) {
        (p_dtsx_dec->dtsxHandle.dec_deinit)(p_dtsx_dec->p_dtsx_dec_inst);
    }

    _unload_dtsx_function_symbol(p_dtsx_dec);
    return -1;
}

static int _dtsx_stream_type_mapping(unsigned int stream_type)
{
    int dts_type = TYPE_DTS;
    int temp_stream_type;

    temp_stream_type = stream_type & (~DTSXDECSTRMTYPE_DTS_HEADPHONE);
    switch (temp_stream_type) {
        case DTSXDECSTRMTYPE_UNKNOWN:
        case DTSXDECSTRMTYPE_DTS_LEGACY:
        case DTSXDECSTRMTYPE_DTS_ES_MATRIX:
        case DTSXDECSTRMTYPE_DTS_ES_DISCRETE:
        case DTSXDECSTRMTYPE_DTS_9624:
        case DTSXDECSTRMTYPE_DTS_ES_8CH_DISCRETE:
            dts_type = TYPE_DTS;
            break;
        case DTSXDECSTRMTYPE_DTS_HIRES:
        case DTSXDECSTRMTYPE_DTS_MA:
        case DTSXDECSTRMTYPE_DTS_LBR:
        case DTSXDECSTRMTYPE_DTS_LOSSLESS:
            dts_type = TYPE_DTS_HD;
            break;
        case DTSXDECSTRMTYPE_DTS_UHD:
        case DTSXDECSTRMTYPE_DTS_UHD_MA:
        case DTSXDECSTRMTYPE_DTS_UHD_LOSSLESS:
        case DTSXDECSTRMTYPE_DTS_UHD_GAME:
            dts_type = TYPE_DTSX;
            break;
        default:
            dts_type = TYPE_DTS;
            break;
    }

    return dts_type;
}

int dtsx_decoder_init_patch(aml_dec_t **ppaml_dec, aml_dec_config_t *dec_config)
{
    dtsx_dec_t *dtsx_dec = NULL;
    aml_dec_t  *aml_dec = NULL;
    int cmd_count = 0;
    struct aml_audio_device *adev = NULL;

    ALOGI("%s enter", __func__);
    dtsx_dec = aml_audio_calloc(1, sizeof(dtsx_dec_t));
    if (dtsx_dec == NULL) {
        ALOGE("%s malloc dts_dec failed\n", __func__);
        return -1;
    }

    aml_dec = &dtsx_dec->aml_dec;
    aml_dtsx_config_t *dtsx_config = &dec_config->dtsx_config;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);
    aml_dec->dev = dtsx_config->dev;
    adev = (struct aml_audio_device *)(dtsx_config->dev);
    dtsx_dec_t *p_global_dtsx_setting = &adev->dts_x;
    dtsx_config_params_t *p_global_config_params = &(p_global_dtsx_setting->dtsxHandle.config_params);

    dec_data_info_t *dec_pcm_data = &aml_dec->dec_pcm_data;
    dec_data_info_t *dec_raw_data = &aml_dec->dec_raw_data;
    dec_data_info_t *raw_in_data  = &aml_dec->raw_in_data;
    dec_data_info_t *dec_multich_pcm_data = &aml_dec->dec_multich_pcm_data;
    dec_data_info_t *spdif_pcm_data  = &aml_dec->spdif_pcm_data;

    dtsx_dec->output_bitwidth = dtsx_config->output_bw;
    dtsx_dec->sink_dev_type = dtsx_config->sink_dev_type;
    dtsx_dec->passthroug_enable = dtsx_config->passthroug_enable;
    dtsx_dec->is_dtscd = dtsx_config->is_dtscd;
    dtsx_dec->is_iec61937 = dtsx_config->is_iec61937;
    dtsx_dec->is_hdmi_output = dtsx_config->is_hdmi_output;
    dtsx_dec->device_type = dtsx_config->device_type;
    aml_dec->frame_cnt = 0;
    aml_dec->format = dtsx_config->format;
    dtsx_dec->stream_type = 0;
    dtsx_dec->is_headphone_x = false;
    dtsx_dec->is_t1cc = false;
    dtsx_dec->init_argc = 0;
    dtsx_dec->sink_support_multich_pcm = dtsx_config->sink_support_multich_pcm;
    dtsx_dec->is_support_multi_ch_speaker = dtsx_config->is_support_multi_ch_speaker;
    _dtsx_config_params.loudness_enable[DTSX_OUTPUT_SPK] = adev->dts_x.dtsxHandle.config_params.loudness_enable[DTSX_OUTPUT_SPK];
    _dtsx_config_params.drc_enable[DTSX_OUTPUT_SPK] = adev->dts_x.dtsxHandle.config_params.drc_enable[DTSX_OUTPUT_SPK];
    dtsx_dec->sbr_channel_masks = _convert_channel_masks_from_android_to_dtsx(dtsx_config->sbr_channel_masks, &dtsx_dec->sbr_channel);
    dtsx_dec->init_argv[0] = aml_audio_malloc(DTSX_PARAM_COUNT_MAX * DTSX_PARAM_STRING_LEN);
    if (dtsx_dec->init_argv[0] == NULL) {
        ALOGE("%s malloc argv memory failed!", __func__);
        goto DTSX_INIT_FAIL;
    } else {
        int i = 0;
        memset(dtsx_dec->init_argv[0], 0, DTSX_PARAM_COUNT_MAX * DTSX_PARAM_STRING_LEN);
        for (i = 1; i < DTSX_PARAM_COUNT_MAX; i++) {
            dtsx_dec->init_argv[i] = dtsx_dec->init_argv[0] + (DTSX_PARAM_STRING_LEN * i);
        }
    }

    /*For stb case,decoder don't enable LnD*/
    if (dtsx_dec->device_type == STB) {
        _dtsx_config_params.drc_boost_value[DTSX_OUTPUT_SPK] = 0;
        _dtsx_config_params.drc_cut_value[DTSX_OUTPUT_SPK] = 0;
        _dtsx_config_params.loudness_enable[DTSX_OUTPUT_SPK] = 0;
    }
    ///< Set default parameters.
    memcpy(p_config_params, &_dtsx_config_params, sizeof(dtsx_config_params_t));

    ///< Update config param.
    p_config_params->core1_dec_out = 2123;   // 2123(7.1 8 lanes) is hardcode
    p_config_params->core2_spkr_out = 2; // Default 2ch output.
    p_config_params->dec_sink_dev_type = dtsx_dec->sink_dev_type;
    p_config_params->pp_sink_dev_type = dtsx_dec->sink_dev_type;
    p_config_params->bPassthrough = dtsx_dec->passthroug_enable;
    p_config_params->core1_out_bitwidth = dtsx_dec->output_bitwidth;
    p_config_params->core2_out_bitwidth = dtsx_dec->output_bitwidth;
    p_config_params->sink_support_multich_pcm = dtsx_dec->sink_support_multich_pcm;
    p_config_params->device_type = dtsx_dec->device_type;
    p_config_params->sbr_channel_masks = dtsx_dec->sbr_channel_masks;
    p_config_params->sbr_channel = dtsx_dec->sbr_channel;
    if (p_config_params->device_type == SBR) {
        p_config_params->neuralx_up_mix = true;
    }

    ///< Update global settings.
    if (dtsx_dec->device_type == STB) {
        p_config_params->auto_config_out_for_vx = -1;
    } else {
        p_config_params->auto_config_out_for_vx = p_global_config_params->auto_config_out_for_vx;
    }
    p_config_params->drc_boost_value[DTSX_OUTPUT_SPK] = p_global_config_params->drc_boost_value[DTSX_OUTPUT_SPK];
    p_config_params->drc_cut_value[DTSX_OUTPUT_SPK] = p_global_config_params->drc_cut_value[DTSX_OUTPUT_SPK];

    if (_aml_dtsx_dualcore_init(dtsx_dec) < 0) {
        ALOGE("dtsx init fail");
        goto DTSX_INIT_FAIL;
    }

    dtsx_dec->status |= DTSX_INITED;
    dtsx_dec->remain_size = 0;
    dtsx_dec->half_frame_remain_size = 0;

    dtsx_dec->frame_info.syncword = 0;
    dtsx_dec->frame_info.syncword_pos = 0;
    dtsx_dec->frame_info.check_pos = 0;
    dtsx_dec->frame_info.is_little_endian = false;
    dtsx_dec->frame_info.iec61937_data_type = 0;
    dtsx_dec->frame_info.size = 0;

    dtsx_dec->inbuf_size = MAX_DTS_FRAME_LENGTH;
    dtsx_dec->inbuf = (unsigned char*) aml_audio_malloc(dtsx_dec->inbuf_size);
    dec_pcm_data->buf_size = MAX_DTS_PCM_OUTPUT_LENGTH * 2;
    dec_pcm_data->buf = (unsigned char *)aml_audio_malloc(dec_pcm_data->buf_size);
    dec_raw_data->buf_size = MAX_DTS_RAW_OUTPUT_LENGTH * 2;
    dec_raw_data->buf = (unsigned char *)aml_audio_malloc(dec_raw_data->buf_size);
    spdif_pcm_data->buf_size = MAX_DTS_PCM_OUTPUT_LENGTH * 2;
    spdif_pcm_data->buf = (unsigned char *)aml_audio_malloc(spdif_pcm_data->buf_size);
    dtsx_dec->sample_convert_buf_size = dec_pcm_data->buf_size;
    dtsx_dec->sample_convert_buf = (unsigned char *)aml_audio_malloc(dtsx_dec->sample_convert_buf_size);
    if (!dec_pcm_data->buf || !dec_raw_data->buf || !dtsx_dec->inbuf || !spdif_pcm_data->buf) {
        ALOGE("%s malloc memory failed!", __func__);
        goto DTSX_INIT_FAIL;
    }
    memset(dec_pcm_data->buf, 0, dec_pcm_data->buf_size);
    memset(dtsx_dec->sample_convert_buf, 0, dtsx_dec->sample_convert_buf_size);
    memset(dec_raw_data->buf , 0, dec_raw_data->buf_size);
    memset(spdif_pcm_data->buf, 0, spdif_pcm_data->buf_size);
    memset(dtsx_dec->inbuf, 0, dtsx_dec->inbuf_size);
    memset(raw_in_data, 0, sizeof(dec_data_info_t));  ///< no use in DTSX
    memset(dec_multich_pcm_data, 0, sizeof(dec_data_info_t));
    if (dtsx_dec->sink_support_multich_pcm) {
        dec_multich_pcm_data->buf_size = MAX_DTS_RAW_OUTPUT_LENGTH * 2;
        dec_multich_pcm_data->buf = (unsigned char *)aml_audio_malloc(dec_multich_pcm_data->buf_size);
        if (!dec_multich_pcm_data->buf) {
            ALOGE("%s malloc memory failed!", __func__);
            goto DTSX_INIT_FAIL;
        }
        memset(dec_multich_pcm_data->buf , 0, dec_multich_pcm_data->buf_size);
    }

    if (ring_buffer_init(&dtsx_dec->input_ring_buf, MAX_DTS_FRAME_LENGTH * 2)) {
        ALOGE("%s init input ring buffer failed!", __func__);
        goto DTSX_INIT_FAIL;
    }

    if (ring_buffer_init(&dtsx_dec->spdif_ring_buffer, dec_pcm_data->buf_size)) {
        ALOGE("%s init spdif ring buffer failed!", __func__);
        goto DTSX_INIT_FAIL;
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_DECODER) || property_get_bool(AML_DTSX_PROP_DUMP_INPUT_RAW, 0)) {
        char name[64] = {0};
        snprintf(name, 64, "%sdtsx_input_raw.dts", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_input_raw = fopen(name, "ab+");
        if (!_dtsx_debug.fp_input_raw) {
            ALOGW("[Error] Can't write to %s", name);
        }

        memset(name, 0x00, sizeof(name));
        snprintf(name, 64, "%sdtsx_dec_in_raw.dts", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_dec_in_raw = fopen(name, "ab+");
        if (!_dtsx_debug.fp_dec_in_raw) {
            ALOGW("[Error] Can't write to %s", name);
        }
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_DECODER) || property_get_bool(AML_DTSX_PROP_DUMP_DECODE_PCM, 0)) {
        char name[64] = {0};
        snprintf(name, 64, "%sdtsx_decode_pcm.pcm", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_decode_pcm = fopen(name, "a+");
        if (!_dtsx_debug.fp_decode_pcm) {
            ALOGW("[Error] Can't write to %s", name);
        }
    }

    if (p_config_params->core1_out_bitwidth == 24 && (get_debug_value(AML_DUMP_AUDIOHAL_DECODER) || property_get_bool(AML_DTSX_PROP_DUMP_DECODE_PCM, 0))) {
        char name[64] = {0};
        snprintf(name, 64, "%sdtsx_decode_24_to_32_pcm.pcm", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_24to32_pcm = fopen(name, "a+");
        if (!_dtsx_debug.fp_24to32_pcm) {
            ALOGW("[Error] Can't write to %s", name);
        }
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_DECODER) || property_get_bool(AML_DTSX_PROP_DUMP_OUTPUT_RAW, 0)) {
        char name[64] = {0};
        snprintf(name, 64, "%sdtsx_output_raw.dts", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_output_raw = fopen(name, "ab+");
        if (!_dtsx_debug.fp_output_raw) {
            ALOGW("[Error] Can't write to %s", name);
        }
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_DECODER) || property_get_bool(AML_DTSX_PROP_DUMP_OUTPUT_PCM, 0)) {
        char name[64] = {0};
        snprintf(name, 64, "%sdtsx_spkr_out.pcm", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_spk_pcm = fopen(name, "ab+");
        if (!_dtsx_debug.fp_spk_pcm) {
            ALOGW("[Error] Can't write to %s", name);
        }
        memset(name, 0, 64);
        snprintf(name, 64, "%sdtsx_spdif_out.pcm", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_hp_pcm = fopen(name, "ab+");
        if (!_dtsx_debug.fp_hp_pcm) {
            ALOGW("[Error] Can't write to %s", name);
        }
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_DECODER) || property_get_bool(AML_DTSX_PROP_DUMP_OUTPUT_PCM, 0)) {
        char name[64] = {0};
        snprintf(name, 64, "%sdtsx_output_multich.pcm", AML_DTSX_DUMP_FILE_DIR);
        _dtsx_debug.fp_output_multich_pcm = fopen(name, "ab+");
        if (!_dtsx_debug.fp_output_multich_pcm) {
            ALOGW("[Error] Can't write to %s", name);
        }
    }

    if (adev->debug_flag || property_get_bool(AML_DTSX_PROP_DEBUG_FLAG, 0)) {
        ALOGD("enable dtsx debug log");
        _dtsx_debug.debug_flag = true;
    } else {
        ALOGD("disable dtsx debug log");
        _dtsx_debug.debug_flag = false;
    }
    *ppaml_dec = aml_dec;
    adev->dts_x.p_dtsx_dec_inst = dtsx_dec->p_dtsx_dec_inst;
    adev->dts_x.p_dtsx_pp_inst = dtsx_dec->p_dtsx_pp_inst;
    dtsx_dec->dtsx_fade_in_processed_frames = 0;
    memcpy(&adev->dts_x.dtsxHandle, &dtsx_dec->dtsxHandle, sizeof(dtsx_decoder_func_t));
    DCA_ADD_STATUS(adev->dts_x.status, DCA_INITED);

    ALOGI("%s success", __func__);
    return 0;

DTSX_INIT_FAIL:
    if (dtsx_dec) {
        if (dtsx_dec->init_argv[0]) {
            aml_audio_free(dtsx_dec->init_argv[0]);
            dtsx_dec->init_argv[0] = NULL;
        }
        if (dtsx_dec->inbuf) {
            aml_audio_free(dtsx_dec->inbuf);
            dtsx_dec->inbuf = NULL;
        }
        if (dec_pcm_data->buf) {
            aml_audio_free(dec_pcm_data->buf);
            dec_pcm_data->buf = NULL;
        }
        if (dec_raw_data->buf) {
            aml_audio_free(dec_raw_data->buf);
            dec_raw_data->buf = NULL;
        }
        if (dec_multich_pcm_data->buf) {
            aml_audio_free(dec_multich_pcm_data->buf);
            dec_multich_pcm_data->buf = NULL;
        }
        if (spdif_pcm_data->buf) {
            aml_audio_free(spdif_pcm_data->buf);
            spdif_pcm_data->buf = NULL;
        }
        if (dtsx_dec->sample_convert_buf) {
            aml_audio_free(dtsx_dec->sample_convert_buf);
            dtsx_dec->sample_convert_buf = NULL;
        }
        if (dtsx_dec->p_dtsx_dec_inst && dtsx_dec->dtsxHandle.dec_deinit) {
            (dtsx_dec->dtsxHandle.dec_deinit)(dtsx_dec->p_dtsx_dec_inst);
            dtsx_dec->p_dtsx_dec_inst = NULL;
        }
        if (dtsx_dec->p_dtsx_pp_inst && dtsx_dec->dtsxHandle.postprocess_deinit) {
            (dtsx_dec->dtsxHandle.postprocess_deinit)(dtsx_dec->p_dtsx_pp_inst);
            dtsx_dec->p_dtsx_pp_inst = NULL;
        }
        _unload_dtsx_function_symbol(dtsx_dec);
        ring_buffer_release(&dtsx_dec->input_ring_buf);
        ring_buffer_release(&dtsx_dec->spdif_ring_buffer);
        aml_audio_free(dtsx_dec);
        aml_dec = NULL;
        *ppaml_dec = NULL;
    }
    ALOGE("%s failed", __func__);
    return -1;
}


int dtsx_decoder_release_patch(aml_dec_t *aml_dec)
{
    if (!aml_dec)
        return -1;
    dtsx_dec_t *dtsx_dec = (dtsx_dec_t *)aml_dec;
    struct aml_audio_device *adev = NULL;
    adev = (struct aml_audio_device *)(aml_dec->dev);
    pthread_mutex_lock(&adev->dts_x.dtsx_lock);
    dec_data_info_t *dec_pcm_data = &aml_dec->dec_pcm_data;
    dec_data_info_t *dec_raw_data = &aml_dec->dec_raw_data;
    dec_data_info_t *dec_multich_pcm_data  = &aml_dec->dec_multich_pcm_data;
    dec_data_info_t *spdif_pcm_data = &aml_dec->spdif_pcm_data;

    ALOGI("%s enter", __func__);

    if (dtsx_dec->p_dtsx_dec_inst && dtsx_dec->dtsxHandle.dec_deinit) {
        (dtsx_dec->dtsxHandle.dec_deinit)(dtsx_dec->p_dtsx_dec_inst);
        dtsx_dec->p_dtsx_dec_inst = NULL;
    }
    if (dtsx_dec->p_dtsx_pp_inst && dtsx_dec->dtsxHandle.postprocess_deinit) {
        (dtsx_dec->dtsxHandle.postprocess_deinit)(dtsx_dec->p_dtsx_pp_inst);
        dtsx_dec->p_dtsx_pp_inst = NULL;
    }
    _unload_dtsx_function_symbol(dtsx_dec);

    if (dtsx_dec->init_argv[0]) {
        aml_audio_free(dtsx_dec->init_argv[0]);
        dtsx_dec->init_argv[0] = NULL;
    }
    if (dtsx_dec->inbuf) {
        aml_audio_free(dtsx_dec->inbuf);
        dtsx_dec->inbuf = NULL;
    }
    if (dec_pcm_data->buf) {
        aml_audio_free(dec_pcm_data->buf);
        dec_pcm_data->buf = NULL;
    }
    if (spdif_pcm_data->buf) {
        aml_audio_free(spdif_pcm_data->buf);
        spdif_pcm_data->buf = NULL;
    }
    if (dec_raw_data->buf) {
        aml_audio_free(dec_raw_data->buf);
        dec_raw_data->buf = NULL;
    }
    if (dec_multich_pcm_data->buf) {
        aml_audio_free(dec_multich_pcm_data->buf);
        dec_multich_pcm_data->buf = NULL;
    }
    if (dtsx_dec->resample_handle) {
        aml_audio_resample_close(dtsx_dec->resample_handle);
        dtsx_dec->resample_handle = NULL;
    }
    if (dtsx_dec->sample_convert_buf) {
        aml_audio_free(dtsx_dec->sample_convert_buf);
        dtsx_dec->sample_convert_buf = NULL;
    }
    ring_buffer_release(&dtsx_dec->input_ring_buf);
    ring_buffer_release(&dtsx_dec->spdif_ring_buffer);

    if (_dtsx_debug.fp_input_raw) {
        fclose(_dtsx_debug.fp_input_raw);
        _dtsx_debug.fp_input_raw = NULL;
    }

    if (_dtsx_debug.fp_dec_in_raw) {
        fclose(_dtsx_debug.fp_dec_in_raw);
        _dtsx_debug.fp_dec_in_raw = NULL;
    }

    if (_dtsx_debug.fp_decode_pcm) {
        fclose(_dtsx_debug.fp_decode_pcm);
        _dtsx_debug.fp_decode_pcm = NULL;
    }

    if (_dtsx_debug.fp_output_raw) {
        fclose(_dtsx_debug.fp_output_raw);
        _dtsx_debug.fp_output_raw = NULL;
    }

    if (_dtsx_debug.fp_spk_pcm) {
        fclose(_dtsx_debug.fp_spk_pcm);
        _dtsx_debug.fp_spk_pcm = NULL;
    }

    if (_dtsx_debug.fp_hp_pcm) {
        fclose(_dtsx_debug.fp_hp_pcm);
        _dtsx_debug.fp_hp_pcm = NULL;
    }

    adev = (struct aml_audio_device *)(aml_dec->dev);
    DCA_CLEAR_STATUS(adev->dts_x.status, DCA_INITED | DCA_PROCESS_HALF_FRAME);
    adev->dts_x.p_dtsx_dec_inst = NULL;
    adev->dts_x.p_dtsx_pp_inst = NULL;
    memset(&adev->dts_x.core2_pcm_out_info, 0, sizeof(struct pcm_info));
    adev->dts_x.stream_type = DTSXDECSTRMTYPE_UNKNOWN;
    adev->dts_x.is_headphone_x = 0;
    adev->dts_x.is_t1cc = 0;
    dtsx_dec->dtsx_fade_in_processed_frames = 0;

    ring_buffer_reset(&adev->dts_x.spdif_ring_buffer);
    aml_dec->frame_cnt = 0;

    if (aml_dec->decFunc) {
        aml_audio_free(aml_dec->decFunc);
        aml_dec->decFunc = NULL;
    }
    aml_audio_free(dtsx_dec);
    dtsx_dec = NULL;
    pthread_mutex_unlock(&adev->dts_x.dtsx_lock);
    return 1;
}

static inline void _update_foreground_dtsx_instance(dtsx_dec_t *global_dtsx_inst, dtsx_dec_t *fg_dtsx_inst)
{
    ///< Update only relevant parameters that will be used globally.
    global_dtsx_inst->p_dtsx_dec_inst = fg_dtsx_inst->p_dtsx_dec_inst;
    global_dtsx_inst->p_dtsx_pp_inst = fg_dtsx_inst->p_dtsx_pp_inst;
    global_dtsx_inst->dtsxHandle.dec_getparameter = fg_dtsx_inst->dtsxHandle.dec_getparameter;
    global_dtsx_inst->dtsxHandle.dec_getinfo = fg_dtsx_inst->dtsxHandle.dec_getinfo;
    global_dtsx_inst->dtsxHandle.postprocess_get_out_info = fg_dtsx_inst->dtsxHandle.postprocess_get_out_info;
    global_dtsx_inst->dtsxHandle.postprocess_get_out_info2 = fg_dtsx_inst->dtsxHandle.postprocess_get_out_info2;
    global_dtsx_inst->dtsxHandle.postprocess_dynamic_parameter_set = fg_dtsx_inst->dtsxHandle.postprocess_dynamic_parameter_set;
    DCA_ADD_STATUS(global_dtsx_inst->status, DCA_INITED);
}

/**
 * Applies a linear fade-in effect specifically to the first 100ms of a long audio stream.
 * * @param data: Pointer to the current audio chunk buffer.
 * @param bit_depth: Bits per sample (supports 16 or 32).
 * @param channels: Number of audio channels.
 * @param sample_rate: Audio sample rate (e.g., 44100, 48000).
 * @param current_buffer_frames: Number of frames in the current provided buffer.
 * @param offset_frames: The starting frame position of this buffer relative to the beginning of the 10-second stream.
 */
static void _dtsx_pcm_fade_in_stream(void* data, int bit_depth, int channels, int sample_rate,
                        int current_buffer_frames, int offset_frames) {

    // Calculate the threshold for milliseconds in DTSX_FADE_IN_FRAMES.
    int fade_threshold_frames = DTSX_FADE_IN_FRAMES;

    // If the offset has already passed the 100ms mark, no processing is needed.
    if (offset_frames >= fade_threshold_frames) {
        return;
    }

    // Determine how many frames in the CURRENT buffer fall within the 100ms window.
    int frames_to_process = current_buffer_frames;
    if (offset_frames + current_buffer_frames > fade_threshold_frames) {
        frames_to_process = fade_threshold_frames - offset_frames;
    }

    for (int f = 0; f < frames_to_process; f++) {
        // Calculate the absolute frame index relative to the start of the 10s stream.
        int global_frame_index = offset_frames + f;

        // Calculate gain (0.0 at the very start of the stream, 1.0 at the 100ms mark).
        float gain = (float)global_frame_index / (float)fade_threshold_frames;

        for (int c = 0; c < channels; c++) {
            // Index for interleaved PCM data within the current buffer.
            int index = f * channels + c;

            if (bit_depth == 16) {
                int16_t* p = (int16_t*)data;
                p[index] = (int16_t)(p[index] * gain);
            } else if (bit_depth == 32) {
                int32_t* p = (int32_t*)data;
                p[index] = (int32_t)(p[index] * gain);
            }
        }
    }
}

int dtsx_decoder_process_patch(aml_dec_t *aml_dec, unsigned char *buffer, int bytes)
{
    dtsx_dec_t *dtsx_dec = NULL;
    struct aml_audio_device *adev = NULL;
    struct ring_buffer *input_rbuffer = NULL;
    dec_data_info_t *dec_pcm_data = NULL;
    dec_data_info_t *dec_raw_data = NULL;
    dec_data_info_t *spdif_pcm_data = NULL;
    int frame_size = 0;
    int ret = 0, bits_per_sample = 0;
    unsigned char *dec_pcm_out = NULL;
    uint32_t u32PredictionSize = 0;
    uint32_t core1_frame_count = 0;

    if (!aml_dec || !buffer) {
        ALOGE("[%s:%d] Invalid parameter: %s %s", __func__, __LINE__, DCA_CHECK_NULL_STR(aml_dec), DCA_CHECK_NULL_STR(buffer));
        return AML_DEC_RETURN_TYPE_FAIL;
    }

    dtsx_dec = (dtsx_dec_t *)aml_dec;
    input_rbuffer = &dtsx_dec->input_ring_buf;
    dec_pcm_data = &aml_dec->dec_pcm_data;
    dec_raw_data = &aml_dec->dec_raw_data;
    spdif_pcm_data = &aml_dec->spdif_pcm_data;
    dtsx_dec->outlen_pcm = 0;
    dtsx_dec->stream_type = TYPE_DTS;
    dtsx_dec->is_headphone_x = false;
    dtsx_dec->is_t1cc = false;

    adev = (struct aml_audio_device *)(aml_dec->dev);
    if (!adev) {
        ALOGE("[%s:%d] Invalid parameter %s", __func__, __LINE__, DCA_CHECK_NULL_STR(adev));
        return AML_DEC_RETURN_TYPE_FAIL;
    }

    _update_foreground_dtsx_instance(&adev->dts_x, dtsx_dec);

    if (bytes > 0) {
        if (_dtsx_debug.fp_input_raw) {
            fwrite(buffer, 1, bytes, _dtsx_debug.fp_input_raw);
        }

        if (get_buffer_write_space(input_rbuffer) >= bytes) {
            ring_buffer_write(input_rbuffer, buffer, bytes, 0);
            dtsx_dec->remain_size += bytes;
            if (_dtsx_debug.debug_flag) {
                ALOGD("[%s:%d] remain:%d input data size:%d" , __func__, __LINE__, dtsx_dec->remain_size, bytes);
            }
        } else {
            ALOGE("[%s:%d] ring buffer haven`t enough space, lost data size:%d", __func__, __LINE__, bytes);
            ring_buffer_reset(input_rbuffer);
            dtsx_dec->remain_size = 0;
            return AML_DEC_RETURN_TYPE_FAIL;
        }
    }

    {
        frame_size = _dtsx_frame_scan(dtsx_dec);
        if (frame_size > 0) {
            if (dtsx_dec->is_iec61937 && frame_size % 2) {
                // If framesize is a odd number, (such as 2013(Pd 0x3EE8 >>3 )) and ASPF(a.k.a Audio Sync Word Insertion Flag) is 1.
                // The last byte will be used as a parameter for DSYNC verification and needs to be given to the decoder together.
                // Due to the endian problem, we should convert the last byte manually.
                ring_buffer_read(input_rbuffer, dtsx_dec->inbuf, frame_size + 1);
                dtsx_dec->remain_size -= (frame_size + 1);
                if (!dtsx_dec->frame_info.is_little_endian) {
                    dtsx_dec->inbuf[frame_size - 1] = dtsx_dec->inbuf[frame_size];
                }
            } else {
                ring_buffer_read(input_rbuffer, dtsx_dec->inbuf, frame_size);
                dtsx_dec->remain_size -= frame_size;
            }
            if (!dtsx_dec->frame_info.is_little_endian && (dtsx_dec->is_iec61937 || AML_DTSX_FTOC_SYNC_M(dtsx_dec->frame_info.syncword))) {
                endian16_convert(dtsx_dec->inbuf, frame_size);
            }
        }
    }

    if (frame_size > 0) {
        if (_dtsx_debug.fp_dec_in_raw) {
            fwrite(dtsx_dec->inbuf, 1, frame_size, _dtsx_debug.fp_dec_in_raw);
        }
        ret = (dtsx_dec->dtsxHandle.dec_process)(dtsx_dec->p_dtsx_dec_inst,
                                         dtsx_dec->inbuf,
                                         frame_size,
                                         dtsx_dec->a_dtsx_pp_output,
                                         &dtsx_dec->outlen_pcm);
        if ((ret != 0) || (dtsx_dec->outlen_pcm == 0)) {
            ALOGW("[%s:%d] dtsx decode fail:%d, outlen_pcm:%d", __func__, __LINE__, ret, dtsx_dec->outlen_pcm);
            return AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN;
        }

        ret = (dtsx_dec->dtsxHandle.dec_getinfo)(dtsx_dec->p_dtsx_dec_inst, 0,
                                         &dtsx_dec->core1_pcm_out_info.sample_rate,
                                         &dtsx_dec->core1_pcm_out_info.channel_num,
                                         &bits_per_sample);
        if (ret != 0
            || dtsx_dec->core1_pcm_out_info.sample_rate <= 0
            || dtsx_dec->core1_pcm_out_info.channel_num <= 0
            || bits_per_sample <= 0) {
            ALOGW("[%s:%d] dtsx decode fail:%d sr:%d ch:%d bw:%d", __func__, __LINE__,
                ret, dtsx_dec->core1_pcm_out_info.sample_rate, dtsx_dec->core1_pcm_out_info.channel_num, bits_per_sample);
            return AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN;
        }

        dtsx_dec->core1_pcm_out_info.bytes_per_sample = bits_per_sample / 8;
        if (_dtsx_debug.debug_flag) {
            ALOGD("[%s:%d] Core1 pcm(len:%d, sr:%d, ch:%d)", __func__, __LINE__,
            dtsx_dec->outlen_pcm, dtsx_dec->core1_pcm_out_info.sample_rate, dtsx_dec->core1_pcm_out_info.channel_num);
        }

        ret = (dtsx_dec->dtsxHandle.metadata_update)(dtsx_dec->p_dtsx_dec_inst, dtsx_dec->p_dtsx_pp_inst);
        if (ret != 0) {
            ALOGW("[%s:%d] dtsx metadata update fail:%d", __func__, __LINE__, ret);
        }

        u32PredictionSize = dtsx_dec->outlen_pcm;
        if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3) {
            u32PredictionSize = dtsx_dec->outlen_pcm / audio_bytes_per_sample(AUDIO_FORMAT_PCM_24_BIT_PACKED) * \
                            audio_bytes_per_sample(AUDIO_FORMAT_PCM_32_BIT);
        }
        if (u32PredictionSize > dec_pcm_data->buf_size) {
            ALOGI("[%s:%d] realloc decode buffer from (%d) to (%u)", __func__, __LINE__, dec_pcm_data->buf_size, u32PredictionSize);
            dec_pcm_data->buf = aml_audio_realloc(dec_pcm_data->buf, u32PredictionSize);
            if (dec_pcm_data->buf == NULL) {
                ALOGE("[%s:%d] realloc for decode buffer(%u) failed", __func__, __LINE__, u32PredictionSize);
                return AML_DEC_RETURN_TYPE_FAIL;
            }
            dec_pcm_data->buf_size = u32PredictionSize;

            if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3) {
                dtsx_dec->sample_convert_buf = aml_audio_realloc(dtsx_dec->sample_convert_buf, u32PredictionSize);
                if (dtsx_dec->sample_convert_buf == NULL) {
                    ALOGE("[%s:%d] realloc for decode buffer(%u) failed", __func__, __LINE__, u32PredictionSize);
                    return AML_DEC_RETURN_TYPE_FAIL;
                }
                dtsx_dec->sample_convert_buf_size = u32PredictionSize;
            }
        }

        memcpy(dec_pcm_data->buf, dtsx_dec->a_dtsx_pp_output[DTSX_OUTPUT_SPK], dtsx_dec->outlen_pcm);

        /*24 convert to 32*/
        if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3) {  // 24bit pcm packed.
            uint32_t src_frame_size = audio_bytes_per_sample(AUDIO_FORMAT_PCM_24_BIT_PACKED) * \
                                dtsx_dec->core1_pcm_out_info.channel_num;
            core1_frame_count  = dtsx_dec->outlen_pcm / src_frame_size;

            memcpy(dtsx_dec->sample_convert_buf, dec_pcm_data->buf, dtsx_dec->outlen_pcm);
            memcpy_by_audio_format(dec_pcm_data->buf, AUDIO_FORMAT_PCM_32_BIT,
                (const void *)dtsx_dec->sample_convert_buf, AUDIO_FORMAT_PCM_24_BIT_PACKED,
                core1_frame_count  * dtsx_dec->core1_pcm_out_info.channel_num);

            dtsx_dec->outlen_pcm = core1_frame_count  * audio_bytes_per_sample(AUDIO_FORMAT_PCM_32_BIT) * \
                                dtsx_dec->core1_pcm_out_info.channel_num;
            dec_pcm_data->data_format = AUDIO_FORMAT_PCM_32_BIT;
        } else {
            dec_pcm_data->data_format = AUDIO_FORMAT_PCM_16_BIT;
        }

        /*dump 32bit data*/
        if (_dtsx_debug.fp_24to32_pcm) {
            fwrite(dec_pcm_data->buf, 1, dtsx_dec->outlen_pcm, _dtsx_debug.fp_24to32_pcm);
        }

        void *dec_data = (void *)dec_pcm_data->buf;
        int core1_pcm_len = dtsx_dec->outlen_pcm;

        if (core1_pcm_len > 0 && dtsx_dec->core1_pcm_out_info.sample_rate != 48000) {
            audio_resample_config_t cfg = {
                        .aformat = dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3 ? AUDIO_FORMAT_PCM_32_BIT : AUDIO_FORMAT_PCM_16_BIT,
                        .channels = dtsx_dec->core1_pcm_out_info.channel_num,
                        .input_sr = dtsx_dec->core1_pcm_out_info.sample_rate,
                        .output_sr = OUTPUT_ALSA_SAMPLERATE,
                    };
            ret = aml_audio_resample_process_ex(&dtsx_dec->resample_handle, &cfg, dec_pcm_data->buf, dtsx_dec->outlen_pcm);
            if (ret != 0) {
                ALOGE("aml_audio_resample_process_ex failed");
            } else {
                dec_data = dtsx_dec->resample_handle->resample_buffer;
                core1_pcm_len = dtsx_dec->resample_handle->resample_size;
                core1_frame_count = core1_pcm_len / (audio_bytes_per_sample(cfg.aformat) * cfg.channels);
            }
        }

        // TODO: We should mix UI_Sound/TTS in @dtsx_dec->a_dtsx_pp_output[DTSX_OUTPUT_SPK].
        // IMPORTANT: We must mix UI_Sound/TTS before Virtual:X.

        ///< Do dtsx core1 fade-in.
        if (dtsx_dec->dtsx_fade_in_processed_frames < DTSX_FADE_IN_FRAMES) {
            if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3) {
                _dtsx_pcm_fade_in_stream(dec_data, 32, dtsx_dec->core1_pcm_out_info.channel_num, 48000, core1_frame_count, dtsx_dec->dtsx_fade_in_processed_frames);
                dtsx_dec->dtsx_fade_in_processed_frames += core1_frame_count;
            } else {
                _dtsx_pcm_fade_in_stream(dec_data, 16, dtsx_dec->core1_pcm_out_info.channel_num, 48000, core1_frame_count, dtsx_dec->dtsx_fade_in_processed_frames);
                dtsx_dec->dtsx_fade_in_processed_frames += core1_frame_count;
            }
            ALOGI("dtsx core1 fade in frames:%u", dtsx_dec->dtsx_fade_in_processed_frames);
        }

        /*32 convert to 24*/
        if (dtsx_dec->core1_pcm_out_info.bytes_per_sample == 3) {
            if (core1_pcm_len > dtsx_dec->sample_convert_buf_size) {
                ALOGI("[%s:%d] realloc sample_convert_buf from (%d) to (%d)", __func__, __LINE__, dtsx_dec->sample_convert_buf_size, core1_pcm_len);
                dtsx_dec->sample_convert_buf = aml_audio_realloc(dtsx_dec->sample_convert_buf, core1_pcm_len);
                if (dtsx_dec->sample_convert_buf == NULL) {
                    ALOGE("[%s:%d] realloc for sample_convert_buf(%u) failed", __func__, __LINE__, core1_pcm_len);
                    return AML_DEC_RETURN_TYPE_FAIL;
                }
                dtsx_dec->sample_convert_buf_size = core1_pcm_len;
            }
            uint32_t src_frame_size = audio_bytes_per_sample(AUDIO_FORMAT_PCM_32_BIT) * \
                        dtsx_dec->core1_pcm_out_info.channel_num;
            uint32_t frame_count = core1_pcm_len / src_frame_size;
            memcpy(dtsx_dec->sample_convert_buf, dec_data, core1_pcm_len);
            memcpy_by_audio_format(dec_data, AUDIO_FORMAT_PCM_24_BIT_PACKED,
                    (const void *)dtsx_dec->sample_convert_buf, AUDIO_FORMAT_PCM_32_BIT,
                    frame_count * dtsx_dec->core1_pcm_out_info.channel_num);

            core1_pcm_len = frame_count * audio_bytes_per_sample(AUDIO_FORMAT_PCM_24_BIT_PACKED) * \
                                dtsx_dec->core1_pcm_out_info.channel_num;
        }

        if (_dtsx_debug.fp_decode_pcm) {
            fwrite(dec_data, 1, core1_pcm_len, _dtsx_debug.fp_decode_pcm);
        }

        ret = (dtsx_dec->dtsxHandle.postprocess_proc)(dtsx_dec->p_dtsx_pp_inst,
                                          dec_data, core1_pcm_len,
                                          dtsx_dec->a_dtsx_pp_output, dtsx_dec->a_dtsx_pp_output_size);
        if (ret != 0) {
            ALOGE("[%s:%d] dtsx post process fail:%d", __func__, __LINE__, ret);
            return AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN;
        }
        if (_dtsx_debug.debug_flag) {
            ALOGD("[%s:%d] Bus0:(%d) Bus1:(%d) Bus2:(%d)", __func__, __LINE__,
                dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK],
                dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW],
                dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP]);
        }

        if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK] > 0) {
            _dtsx_pcm_output(dtsx_dec);
        }
        if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_HP] > 0) {
            _dtsx_spdif_pcm_output(dtsx_dec);
        }

        ret = (dtsx_dec->dtsxHandle.postprocess_get_out_info)(dtsx_dec->p_dtsx_pp_inst, DTSX_OUTPUT_SPK,
                                         &dtsx_dec->core2_pcm_out_info.sample_rate,
                                         &dtsx_dec->core2_pcm_out_info.channel_num,
                                         &bits_per_sample);
        if (ret != 0) {
            ALOGE("[%s:%d] postprocess_get_out_info fail:%d", __func__, __LINE__, ret);
            return AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN;
        }
        if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK] > 0 && dtsx_dec->sink_support_multich_pcm && dtsx_dec->core2_pcm_out_info.channel_num != 2) {
            _dtsx_multich_pcm_output(dtsx_dec);
        }
        if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW] > 0) {
            _dtsx_raw_output(dtsx_dec);
        }

        if ((dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK] > 0) || (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_RAW] > 0)) {
            ///< get dts stream type, display audio info banner.
            if (!dtsx_dec->dtsxHandle.dec_getparameter) {
                dtsx_dec->stream_type = -1;
                dtsx_dec->is_headphone_x = false;
                dtsx_dec->is_t1cc = false;
            } else {
                dtsx_stream_info_t stream_info;
                memset(&stream_info, 0, sizeof(stream_info));
                int ret = (*dtsx_dec->dtsxHandle.dec_getparameter)(dtsx_dec->p_dtsx_dec_inst, DTSX_BITSTREAM_INFO, &stream_info);
                if (!ret) {
                    dtsx_dec->stream_type = _dtsx_stream_type_mapping(stream_info.stream_type);
                    dtsx_dec->is_headphone_x = !!(stream_info.stream_type & DTSXDECSTRMTYPE_DTS_HEADPHONE);
                    dtsx_dec->is_t1cc = !!(stream_info.is_type1CC_flag_present);
                } else {
                    dtsx_dec->stream_type = -1;
                    dtsx_dec->is_headphone_x = false;
                    dtsx_dec->is_t1cc = false;
                }
                if (_dtsx_debug.debug_flag) {
                    ALOGD("[%s:%d] stream_type:(%d)(0x%x) is_headphone_x:(%d) is_t1cc:(%d)", __func__, __LINE__,
                        dtsx_dec->stream_type, stream_info.stream_type, dtsx_dec->is_headphone_x, dtsx_dec->is_t1cc);
                }
            }

            adev->dts_x.stream_type = dtsx_dec->stream_type;
            adev->dts_x.is_headphone_x = dtsx_dec->is_headphone_x;
            adev->dts_x.is_t1cc = dtsx_dec->is_t1cc;
            adev->dts_x.core2_pcm_out_info.bytes_per_sample = dtsx_dec->core2_pcm_out_info.bytes_per_sample;
            adev->dts_x.core2_pcm_out_info.sample_rate = dtsx_dec->core2_pcm_out_info.sample_rate;
            adev->dts_x.core2_pcm_out_info.channel_num = dtsx_dec->core2_pcm_out_info.channel_num;
            adev->dts_x.core2_pcm_out_info.channel_mask = dtsx_dec->core2_pcm_out_info.channel_mask;
        }

        if (dtsx_dec->a_dtsx_pp_output_size[DTSX_OUTPUT_SPK] > 0) {
            /* Cache a lot of data, needs to be decoded multiple times. */
            aml_dec->frame_cnt++;
            return AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN;
        } else {
            return AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN;
        }
    } else if (frame_size == 0) {
        return AML_DEC_RETURN_TYPE_CACHE_DATA;
    } else {
        return AML_DEC_RETURN_TYPE_FAIL;
    }
}

uint32_t dtsx_get_out_chmask_internal(dtsx_dec_t *dtsx_dec)
{
    return dtsx_dec->core2_pcm_out_info.channel_mask;
}

int dtsx_get_out_ch_internal(dtsx_dec_t *dtsx_dec)
{
    return dtsx_dec->core2_pcm_out_info.channel_num;
}

int dtsx_set_out_ch_internal(dtsx_dec_t *dtsx_dec, int ch_num)
{
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);
    if (!dtsx_dec->dtsxHandle.postprocess_dynamic_parameter_set || !dtsx_dec->p_dtsx_pp_inst) {
        ///< static param, will take effect after decoder_init.
        p_config_params->auto_config_out_for_vx = ch_num;
        ALOGI("%s: DTSX Channel Output Mode = %d", __FUNCTION__, ch_num);
        return 0;
    }

    return _dtsx_auto_config_output_for_vx(dtsx_dec, ch_num);
}

void dtsx_reset_config_params(void)
{
    int i = 0;
    //if (_dtsx_dec && _dtsx_dec->init_argv) {
    if (_dtsx_dec) {
        for (i = 0; i < DTSX_PARAM_COUNT_MAX; i++) {
            if (_dtsx_dec->init_argv[i]) {
                memset(_dtsx_dec->init_argv[i], 0, DTSX_PARAM_STRING_LEN);
            }
        }
        _dtsx_dec->init_argc = 0;
    }
    ALOGI("[%s:%d] DTSX reset config params success", __func__, __LINE__);
    return ;
}

static int _dtsx_set_postprocess_dynamic_parameter(dtsx_dec_t *dtsx_dec, char *cmd)
{
    int ret = -1;
    char *init_argv[1] = {NULL};

    if (dtsx_dec && cmd) {
        init_argv[0] = cmd;
        pthread_mutex_lock(&dtsx_dec->dtsx_lock);
        if (dtsx_dec->p_dtsx_pp_inst && dtsx_dec->dtsxHandle.postprocess_dynamic_parameter_set) {
            ret = (dtsx_dec->dtsxHandle.postprocess_dynamic_parameter_set)(dtsx_dec->p_dtsx_pp_inst, 1, (const char **)init_argv);
            if (ret != 0) {
                ALOGW("[%s:%d] DTSX dynamic set parameter failed", __func__, __LINE__);
            }
        }
        pthread_mutex_unlock(&dtsx_dec->dtsx_lock);
    } else {
        ALOGE("[%s:%d] DTSX is uninitialized, cmd:%s", __func__, __LINE__, cmd);
    }

    return ret;
}

static int _dtsx_auto_config_output_for_vx(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);
    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_config_output_for_vx=%d", value);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX auto config output for vx  failed", __func__, __LINE__);
    } else {
        ALOGI("[%s:%d] DTSX auto config output for vx success", __func__, __LINE__);
        p_config_params->auto_config_out_for_vx = value;
    }

    return ret;
}

static int _dtsx_spk_drc_enable(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    bool enable = !!value;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_spk_drcenable=%d", enable);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_enable[DTSX_OUTPUT_SPK] = enable;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX spk drc %sable failed", __func__, __LINE__, enable ? "en" : "dis");
    } else {
        ALOGI("[%s:%d] DTSX spk drc %sable success", __func__, __LINE__, enable ? "en" : "dis");
    }

    return ret;
}

static int _dtsx_transcoder_drc_enable(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    bool enable = !!value;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcenable=%d", enable);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_enable[DTSX_OUTPUT_RAW] = enable;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX transcoder drc %sable failed", __func__, __LINE__, enable ? "en" : "dis");
    } else {
        ALOGI("[%s:%d] DTSX transcoder drc %sable success", __func__, __LINE__, enable ? "en" : "dis");
    }

    return ret;
}

static int _dtsx_hp_drc_enable(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    bool enable = !!value;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_hp_drcenable=%d", enable);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_enable[DTSX_OUTPUT_HP] = enable;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX hp drc %sable failed", __func__, __LINE__, enable ? "en" : "dis");
    } else {
        ALOGI("[%s:%d] DTSX hp drc %sable success", __func__, __LINE__, enable ? "en" : "dis");
    }
    return ret;
}

static int _dtsx_spk_drc_profile(dtsx_dec_t *dtsx_dec, int profile)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (profile < DTSX2_DEC_DRC_PROFILE_LOW || profile >= DTSX2_DEC_DRC_PROFILE_MAX) {
        ALOGW("[%s:%d] DTSX set spk drc profile:%d failed", __func__, __LINE__, profile);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_spk_drcprofile=%d", profile);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_profile[DTSX_OUTPUT_SPK] = profile;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set spk drc profile:%d failed", __func__, __LINE__, profile);
    } else {
        ALOGI("[%s:%d] DTSX set spk drc profile:%d success", __func__, __LINE__, profile);
    }
    return ret;
}

static int _dtsx_transcoder_drc_profile(dtsx_dec_t *dtsx_dec, int profile)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (profile < DTSX2_DEC_DRC_PROFILE_LOW || profile >= DTSX2_DEC_DRC_PROFILE_MAX) {
        ALOGW("[%s:%d] DTSX set transcoder drc profile:%d failed", __func__, __LINE__, profile);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcprofile=%d", profile);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_profile[DTSX_OUTPUT_RAW] = profile;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set transcoder drc profile:%d failed", __func__, __LINE__, profile);
    } else {
        ALOGI("[%s:%d] DTSX set transcoder drc profile:%d success", __func__, __LINE__, profile);
    }
    return ret;
}

static int _dtsx_hp_drc_profile(dtsx_dec_t *dtsx_dec, int profile)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (profile < DTSX2_DEC_DRC_PROFILE_LOW || profile >= DTSX2_DEC_DRC_PROFILE_MAX) {
        ALOGW("[%s:%d] DTSX set hp drc profile:%d failed", __func__, __LINE__, profile);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_hp_drcprofile=%d", profile);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_profile[DTSX_OUTPUT_HP] = profile;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set hp drc profile:%d failed", __func__, __LINE__, profile);
    } else {
        ALOGI("[%s:%d] DTSX set hp drc profile:%d success", __func__, __LINE__, profile);
    }
    return ret;
}

static int _dtsx_spk_drc_default_curve(dtsx_dec_t *dtsx_dec, int default_curve)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (default_curve < DTSX_DEC_DRC_DEFAULT_CURVE_NO_COMPRESSION ||
        default_curve >= DTSX_DEC_DRC_DEFAULT_CURVE_MAX) {
        ALOGW("[%s:%d] DTSX set spk drc default curve:%d failed", __func__, __LINE__, default_curve);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_spk_drcdefaultcurve=%d", default_curve);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_default_curve[DTSX_OUTPUT_SPK] = default_curve;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set spk drc default curve:%d failed", __func__, __LINE__, default_curve);
    } else {
        ALOGI("[%s:%d] DTSX set spk drc default curve:%d success", __func__, __LINE__, default_curve);
    }
    return ret;
}

static int _dtsx_transcoder_drc_default_curve(dtsx_dec_t *dtsx_dec, int default_curve)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (default_curve < DTSX_DEC_DRC_DEFAULT_CURVE_NO_COMPRESSION ||
        default_curve >= DTSX_DEC_DRC_DEFAULT_CURVE_MAX) {
        ALOGW("[%s:%d] DTSX set transcoder drc default curve:%d failed", __func__, __LINE__, default_curve);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcdefaultcurve=%d", default_curve);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_default_curve[DTSX_OUTPUT_RAW] = default_curve;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set transcoder drc default curve:%d failed", __func__, __LINE__, default_curve);
    } else {
        ALOGI("[%s:%d] DTSX set transcoder drc default curve:%d success", __func__, __LINE__, default_curve);
    }
    return ret;
}

static int _dtsx_hp_drc_default_curve(dtsx_dec_t *dtsx_dec, int default_curve)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (default_curve < DTSX_DEC_DRC_DEFAULT_CURVE_NO_COMPRESSION ||
        default_curve >= DTSX_DEC_DRC_DEFAULT_CURVE_MAX) {
        ALOGW("[%s:%d] DTSX set hp drc default curve:%d failed", __func__, __LINE__, default_curve);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_hp_drcdefaultcurve=%d", default_curve);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_default_curve[DTSX_OUTPUT_HP] = default_curve;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set hp drc default curve:%d failed", __func__, __LINE__, default_curve);
    } else {
        ALOGI("[%s:%d] DTSX set hp drc default curve:%d success", __func__, __LINE__, default_curve);
    }
    return ret;
}

static int _dtsx_spk_drc_cut_value(dtsx_dec_t *dtsx_dec, int cut_value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (cut_value < DTSX_DRC_CUT_VALUE_MIN || cut_value > DTSX_DRC_CUT_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set spk drc cut value:%d failed", __func__, __LINE__, cut_value);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_spk_drccutvalue=%d", cut_value);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_cut_value[DTSX_OUTPUT_SPK] = cut_value;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX spk drc cut value:%d failed", __func__, __LINE__, cut_value);
    } else {
        ALOGI("[%s:%d] DTSX spk drc cut value:%d success", __func__, __LINE__, cut_value);
    }
    return ret;
}

static int _dtsx_transcoder_drc_cut_value(dtsx_dec_t *dtsx_dec, int cut_value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (cut_value < DTSX_DRC_CUT_VALUE_MIN || cut_value > DTSX_DRC_CUT_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set transcoder drc cut value:%d failed", __func__, __LINE__, cut_value);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drccutvalue=%d", cut_value);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_cut_value[DTSX_OUTPUT_RAW] = cut_value;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set transcoder drc cut value:%d failed", __func__, __LINE__, cut_value);
    } else {
        ALOGI("[%s:%d] DTSX set transcoder drc cut value:%d success", __func__, __LINE__, cut_value);
    }
    return ret;
}

static int _dtsx_hp_drc_cut_value(dtsx_dec_t *dtsx_dec, int cut_value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (DTSX_DRC_CUT_VALUE_MIN < 0 || cut_value > DTSX_DRC_CUT_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set hp drc cut value:%d failed", __func__, __LINE__, cut_value);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_hp_drccutvalue=%d", cut_value);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_cut_value[DTSX_OUTPUT_HP] = cut_value;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set hp drc cut value:%d failed", __func__, __LINE__, cut_value);
    } else {
        ALOGI("[%s:%d] DTSX set hp drc cut value:%d success", __func__, __LINE__, cut_value);
    }
    return ret;
}

static int _dtsx_spk_drc_boost_value(dtsx_dec_t *dtsx_dec, int boost_value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (boost_value < DTSX_DRC_BOOST_VALUE_MIN || boost_value > DTSX_DRC_BOOST_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set spk drc boost value:%d failed", __func__, __LINE__, boost_value);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_spk_drcboostvalue=%d", boost_value);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_boost_value[DTSX_OUTPUT_SPK] = boost_value;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set spk drc boost value:%d failed", __func__, __LINE__, boost_value);
    } else {
        ALOGI("[%s:%d] DTSX set spk drc boost value:%d success", __func__, __LINE__, boost_value);
    }
    return ret;
}

static int _dtsx_transcoder_drc_boost_value(dtsx_dec_t *dtsx_dec, int boost_value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (boost_value < DTSX_DRC_BOOST_VALUE_MIN || boost_value > DTSX_DRC_BOOST_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set transcoder drc boost value:%d failed", __func__, __LINE__, boost_value);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_transcoder_drcboostvalue=%d", boost_value);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_boost_value[DTSX_OUTPUT_RAW] = boost_value;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set transcoder drc boost value:%d failed", __func__, __LINE__, boost_value);
    } else {
        ALOGI("[%s:%d] DTSX set transcoder drc boost value:%d success", __func__, __LINE__, boost_value);
    }
    return ret;
}

static int _dtsx_hp_drc_boost_value(dtsx_dec_t *dtsx_dec, int boost_value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (boost_value < DTSX_DRC_BOOST_VALUE_MIN || boost_value > DTSX_DRC_BOOST_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set hp drc boost value:%d failed", __func__, __LINE__, boost_value);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_hp_drcboostvalue=%d", boost_value);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->drc_boost_value[DTSX_OUTPUT_HP] = boost_value;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set hp drc boost value:%d failed", __func__, __LINE__, boost_value);
    } else {
        ALOGI("[%s:%d] DTSX set hp drc boost value:%d success", __func__, __LINE__, boost_value);
    }
    return ret;
}

static int _dtsx_spk_loudness_enable(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    bool enable = !!value;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_spk_loudnessenable=%d", enable);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->loudness_enable[DTSX_OUTPUT_SPK] = enable;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX spk loudness %sable failed", __func__, __LINE__, enable ? "en" : "dis");
    } else {
        ALOGI("[%s:%d] DTSX spk loudness %sable success", __func__, __LINE__, enable ? "en" : "dis");
    }
    return ret;
}

static int _dtsx_transcoder_loudness_enable(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    bool enable = !!value;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_transcoder_loudnessenable=%d", enable);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->loudness_enable[DTSX_OUTPUT_RAW] = enable;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX transcoder loudness %sable failed", __func__, __LINE__, enable ? "en" : "dis");
    }else {
        ALOGI("[%s:%d] DTSX transcoder loudness %sable success", __func__, __LINE__, enable ? "en" : "dis");
    }
    return ret;
}

static int _dtsx_hp_loudness_enable(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    bool enable = !!value;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_hp_loudnessenable=%d", enable);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->loudness_enable[DTSX_OUTPUT_HP] = enable;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX hp loudness %sable failed", __func__, __LINE__, enable ? "en" : "dis");
    } else {
        ALOGI("[%s:%d] DTSX hp loudness %sable success", __func__, __LINE__, enable ? "en" : "dis");
    }
    return ret;
}

static int _dtsx_spk_loudness_target(dtsx_dec_t *dtsx_dec, int target)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (target < DTSX_LOUDNESS_TARGET_VALUE_MIN || target > DTSX_LOUDNESS_TARGET_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set spk loudness target (%d) failed", __func__, __LINE__, target);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_spk_loudnesstarget=%d", target);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->loudness_target[DTSX_OUTPUT_SPK] = target;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set spk loudness target (%d) failed", __func__, __LINE__, target);
    } else {
        ALOGI("[%s:%d] DTSX set spk loudness target (%d) success", __func__, __LINE__, target);
    }
    return ret;
}

static int _dtsx_transcoder_loudness_target(dtsx_dec_t *dtsx_dec, int target)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (target < DTSX_LOUDNESS_TARGET_VALUE_MIN || target > DTSX_LOUDNESS_TARGET_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set transcoder loudness target (%d) failed", __func__, __LINE__, target);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_transcoder_loudnesstarget=%d", target);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->loudness_target[DTSX_OUTPUT_RAW] = target;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set transcoder loudness target (%d) failed", __func__, __LINE__, target);
    } else {
        ALOGI("[%s:%d] DTSX set transcoder loudness target (%d) success", __func__, __LINE__, target);
    }
    return ret;
}

static int _dtsx_hp_loudness_target(dtsx_dec_t *dtsx_dec, int target)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (target < DTSX_LOUDNESS_TARGET_VALUE_MIN || target > DTSX_LOUDNESS_TARGET_VALUE_MAX) {
        ALOGW("[%s:%d] DTSX set hp loudness target (%d) failed", __func__, __LINE__, target);
        return ret;
    }

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_hp_loudnesstarget=%d", target);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    p_config_params->loudness_target[DTSX_OUTPUT_HP] = target;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX set hp loudness target (%d) failed", __func__, __LINE__, target);
    } else {
        ALOGI("[%s:%d] DTSX set hp loudness target (%d) success", __func__, __LINE__, target);
    }
    return ret;
}

int aml_dtsx_get_runtime_params(dtsx_dec_t *dtsx_dec, const char *keys, char *keys_values)
{
    int ret = 0;
    int temp_value = 0;
    dtsx_config_params_t *p_config_params = &(dtsx_dec->dtsxHandle.config_params);

    if (strstr(keys, "dtsx_spk_drc")) {
        if (p_config_params->drc_cut_value[DTSX_OUTPUT_SPK] == 0 && p_config_params->drc_boost_value[DTSX_OUTPUT_SPK] == 0) {
            temp_value = 0;
        } else {
            temp_value = 1;
        }
        sprintf(keys_values, "dtsx_spk_drc=%d", temp_value);
    } else {
        ret = -1;
        ALOGE("[%s:%d] DTSX unsupport get runtime params:%s", __func__, __LINE__, keys);
    }

    return ret;
}

static int _dtsx_type1_relabel_enable(dtsx_dec_t *dtsx_dec, int value)
{
    int ret = -1;
    char cmd[DTSX_PARAM_STRING_LEN] = {0};
    bool enable = !!value;

    if (dtsx_dec && DCA_CHECK_STATUS(dtsx_dec->status, DCA_INITED)) {
        snprintf(cmd, DTSX_PARAM_STRING_LEN, "dtsx_type1_relabel_enable=%d", enable);
        ret = _dtsx_set_postprocess_dynamic_parameter(dtsx_dec, cmd);
    }
    _dtsx_config_params.type1_relabel_enable = enable;

    if (ret != 0) {
        ALOGW("[%s:%d] DTSX type1 relabel %sable failed", __func__, __LINE__, enable ? "en" : "dis");
    } else {
        ALOGI("[%s:%d] DTSX type1 relabel %sable success", __func__, __LINE__, enable ? "en" : "dis");
    }

    return ret;
}

int aml_dtsx_update_runtime_params(dtsx_dec_t *dtsx_dec, struct str_parms *parms)
{
    int ret = -1;
    int val = 0;

    ret = str_parms_get_int(parms, "dtsx_spk_drc", &val);
    if (ret >= 0 ) {
        if (val == 1) {
            /* DTSX DRC on/off does not support dynamic settings, so the effect of dynamic switching is achieved by setting boost and cut. */
            _dtsx_spk_drc_cut_value(dtsx_dec, 100);
            _dtsx_spk_drc_boost_value(dtsx_dec, 100);
        } else {
            _dtsx_spk_drc_cut_value(dtsx_dec, 0);
            _dtsx_spk_drc_boost_value(dtsx_dec, 0);
        }
        ALOGI("[%s:%d] dtsx_spk_drc:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_transcoder_drc", &val);
    if (ret >= 0 ) {
        if (val == 1) {
            _dtsx_transcoder_drc_enable(dtsx_dec, true);
        } else {
            _dtsx_transcoder_drc_enable(dtsx_dec, false);
        }
        ALOGI("[%s:%d] dtsx_transcoder_drc:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_hp_drc", &val);
    if (ret >= 0 ) {
        if (val == 1) {
            _dtsx_hp_drc_enable(dtsx_dec, true);
        } else {
            _dtsx_hp_drc_enable(dtsx_dec, false);
        }
        ALOGI("[%s:%d] dts_hp_drc:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_spk_drc_profile", &val);
    if (ret >= 0 ) {
        _dtsx_spk_drc_profile(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_spk_drc_profile:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_transcoder_drc_profile", &val);
    if (ret >= 0 ) {
        _dtsx_transcoder_drc_profile(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_transcoder_drc_profile:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_hp_drc_profile", &val);
    if (ret >= 0 ) {
        _dtsx_hp_drc_profile(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_hp_drc_profile:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_spk_drc_curve", &val);
    if (ret >= 0 ) {
        _dtsx_spk_drc_default_curve(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_spk_drc_default_curve:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_transcoder_drc_curve", &val);
    if (ret >= 0 ) {
        _dtsx_transcoder_drc_default_curve(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_transcoder_drc_default_curve:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_hp_drc_curve", &val);
    if (ret >= 0 ) {
        _dtsx_hp_drc_default_curve(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_hp_drc_default_curve:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_spk_drc_cut", &val);
    if (ret >= 0 ) {
        _dtsx_spk_drc_cut_value(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_spk_drc_cut_value:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_transcoder_drc_cut", &val);
    if (ret >= 0 ) {
        _dtsx_transcoder_drc_cut_value(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_transcoder_drc_cut_value:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_hp_drc_cut", &val);
    if (ret >= 0 ) {
        _dtsx_hp_drc_cut_value(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_hp_drc_cut_value:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_spk_drc_boost", &val);
    if (ret >= 0 ) {
        _dtsx_spk_drc_boost_value(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_spk_drc_boost_value:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_transcoder_drc_boost", &val);
    if (ret >= 0 ) {
        _dtsx_transcoder_drc_boost_value(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_transcoder_drc_boost_value:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_hp_drc_boost", &val);
    if (ret >= 0 ) {
        _dtsx_hp_drc_boost_value(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_hp_drc_boost_value:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_spk_loudness", &val);
    if (ret >= 0 ) {
        if (val == 1) {
            _dtsx_spk_loudness_enable(dtsx_dec, true);
        } else {
            _dtsx_spk_loudness_enable(dtsx_dec, false);
        }
        ALOGI("[%s:%d] dtsx_spk_loudness:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_transcoder_loudness", &val);
    if (ret >= 0 ) {
        if (val == 1) {
            _dtsx_transcoder_loudness_enable(dtsx_dec, true);
        } else {
            _dtsx_transcoder_loudness_enable(dtsx_dec, false);
        }
        ALOGI("[%s:%d] dtsx_transcoder_loudness:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_hp_loudness", &val);
    if (ret >= 0 ) {
        if (val == 1) {
            _dtsx_hp_loudness_enable(dtsx_dec, true);
        } else {
            _dtsx_hp_loudness_enable(dtsx_dec, false);
        }
        ALOGI("[%s:%d] dts_hp_loudness:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_spk_loudness_target", &val);
    if (ret >= 0 ) {
        _dtsx_spk_loudness_target(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_spk_loudness_target:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_transcoder_loudness_target", &val);
    if (ret >= 0 ) {
        _dtsx_transcoder_loudness_target(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_transcoder_loudness_target:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_hp_loudness_target", &val);
    if (ret >= 0 ) {
        _dtsx_hp_loudness_target(dtsx_dec, val);
        ALOGI("[%s:%d] dtsx_hp_loudness_target:%d", __func__, __LINE__, val);
        return ret;
    }

    ret = str_parms_get_int(parms, "dtsx_type1_relabel_enable", &val);
    if (ret >= 0 ) {
        if (val == 1) {
            _dtsx_type1_relabel_enable(dtsx_dec, true);
        }
        else {
            _dtsx_type1_relabel_enable(dtsx_dec, false);
        }
        ALOGI("[%s:%d] dtsx_type1_relabel_enable:%d", __func__, __LINE__, val);
        return ret;
    }

    return ret;
}

int dtsx_decoder_flush(aml_dec_t *aml_dec) {
    if (aml_dec == NULL) {
        ALOGE("%s aml_dec NULL", __func__);
        return -1;
    }
    dtsx_dec_t *dtsx_dec = (dtsx_dec_t *)aml_dec;
    ring_buffer_reset(&dtsx_dec->input_ring_buf);
    dtsx_dec->remain_size = 0;
    dtsx_dec->frame_info.syncword = 0;
    dtsx_dec->frame_info.syncword_pos = 0;
    dtsx_dec->frame_info.check_pos = 0;
    dtsx_dec->frame_info.is_little_endian = false;
    dtsx_dec->frame_info.iec61937_data_type = 0;
    dtsx_dec->frame_info.size = 0;
    dtsx_dec->dtsx_fade_in_processed_frames = 0;
    ALOGI("%s finish", __func__);
    return 0;
}

aml_dec_func_t *get_dtsx_dec_func_handle(void)
{
    aml_dec_func_t *amlDcvFunc = NULL;

    amlDcvFunc = (struct aml_dec_func *)aml_audio_calloc(1, sizeof(struct aml_dec_func));
    if (amlDcvFunc) {
        amlDcvFunc->f_init       = dtsx_decoder_init_patch;
        amlDcvFunc->f_release    = dtsx_decoder_release_patch;
        amlDcvFunc->f_process    = dtsx_decoder_process_patch;
        amlDcvFunc->f_config     = NULL;
        amlDcvFunc->f_info       = NULL;
        amlDcvFunc->f_flush      = dtsx_decoder_flush;
    } else {
        AM_LOGE(" calloc amlDcvFunc:%p failed", amlDcvFunc);
        amlDcvFunc = NULL;
    }

    return amlDcvFunc;
}
