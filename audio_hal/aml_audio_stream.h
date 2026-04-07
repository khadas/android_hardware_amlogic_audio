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

#ifndef _AML_AUDIO_STREAM_H_
#define _AML_AUDIO_STREAM_H_

#include <system/audio.h>
#include <pthread.h>
#include <cutils/properties.h>

#include "audio_hw_profile.h"
#include "aml_dump_debug.h"
#include "audio_hw.h"

#define AUDIO_FADEOUT_TV_DURATION_US 60 * 1000
#define MS12_AUDIO_FADEOUT_TV_DURATION_US 30 * 1000
#define MS12_AUDIO_FADEIN_TV_DURATION_US  60 * 1000
#define NON_MS12_AUDIO_FADEIN_TV_DURATION_US  32 * 1000
#define AUDIO_FADEOUT_STB_DURATION_US 40 * 1000
#define AUDIO_FADEIN_STB_DURATION_US 40 * 1000


#define KEY_SAMPLE_RATE     "sample-rate"
#define KEY_AUDIO_ENCODING  "audio-encoding"
#define KEY_CHANNEL_MASK    "channel-mask"
#define KEY_DTV_LATENCY    "audio-latency"
#define KEY_AUDIO_HAS_ATMOS "has-atmos"
#define KEY_AUDIO_FRONT_CH_NUM_MAP "front-channel-num-map"
#define KEY_AUDIO_FRONT_CH_NUM  "front-channel-num"
#define KEY_AUDIO_REAR_CH_NUM   "rear-channel-num"
#define KEY_AUDIO_IS_LOW_FREQ_EFFECT "is-low-freq-effect"
#define KEY_AUDIO_SIGNAL_STATUS      "signal-status"
#define KEY_AUDIO_SIGNAL_IS_PROGRESSIVE "signal-is-progressive"
#define KEY_AUDIO_SIGNAL_UNKNOWN_DATA "signal-unknown-data"
#define KEY_AUDIO_FRONT_CH_NUM_RAW    "front-ch-num-raw"
#define KEY_AUDIO_REAR_CH_NUM_RAW     "rear-ch-num-raw"
#define KEY_AUDIO_IS_LOW_FREQ_EFFECT_RAW "is-low-freq-effect-raw"
#define KEY_AUDIO_CH_INFO "channel-info"

enum {
    DO_FADE_AT_HAL,
    DO_FADE_AT_ALSA,
    DO_FADE_AT_MAX
};

#define RAW_USECASE_MASK ((1<<STREAM_RAW_DIRECT) | (1<<STREAM_RAW_HWSYNC) | (1<<STREAM_RAW_PATCH))
/*
 * 1.AUDIO_FORMAT_PCM_16_BIT is suitable for Speaker
 * 2.AUDIO_FORMAT_AC3 / AUDIO_FORMAT_E_AC3 / AUDIO_FORMAT_E_AC3_JOC is suitable for Sink device(up to DDP)
 * 3.AUDIO_FORMAT_MAT(1.0-truehd/2.0-pcm/2.1-pcm-atmos) is suitable for Sink device(up to MAT&depvalue=1/3)
 * 4.AUDIO_FORMAT_DTS / AUDIO_FORMAT_DTS_HD is suitable for Sink device(up to dts/dts-hd)
 */
#define IS_EXTERNAL_DECODER_SUPPORT_FORMAT(format) \
    ((format == AUDIO_FORMAT_PCM_16_BIT) ||\
        (format == AUDIO_FORMAT_AC3) ||\
        ((format & AUDIO_FORMAT_E_AC3) == AUDIO_FORMAT_E_AC3) ||\
        ((format & AUDIO_FORMAT_MAT) == AUDIO_FORMAT_MAT) ||\
        (format == AUDIO_FORMAT_DTS) ||\
        (format == AUDIO_FORMAT_DTS_HD) ||\
        (format == AUDIO_FORMAT_DTS_UHD_P2))

#define IS_DIGITAL_IN_HW(device) ((device) == AUDIO_DEVICE_IN_HDMI ||\
                             (device) == AUDIO_DEVICE_IN_HDMI_ARC ||\
                             (device) == AUDIO_DEVICE_IN_SPDIF)

#define DATA_PCM                         (0)
#define DATA_NON_PCM                     (1)

typedef uint32_t usecase_mask_t;

/*
 *@brief get this value by adev_set_parameters(), command is "digital_audio_mode"
 */
typedef enum {
    AML_DIGITAL_AUDIO_MODE_PCM                = 0,
    AML_DIGITAL_AUDIO_MODE_DD                 = 4,
    AML_DIGITAL_AUDIO_MODE_AUTO               = 5,
    AML_DIGITAL_AUDIO_MODE_BYPASS             = 6,
    AML_DIGITAL_AUDIO_MODE_MANUAL             = 7,
} AML_DIGITAL_AUDIO_MODE_E;

enum stream_write_func {
    OUT_WRITE_NEW = 0,
    MIXER_AUX_BUFFER_WRITE_SM = 1,
    MIXER_MAIN_BUFFER_WRITE_SM = 2,
    MIXER_MMAP_BUFFER_WRITE_SM = 3,
    MIXER_AUX_BUFFER_WRITE = 4,
    MIXER_MAIN_BUFFER_WRITE = 5,
    MIXER_APP_BUFFER_WRITE = 6,
    PROCESS_BUFFER_WRITE = 7,

    MIXER_WRITE_FUNC_MAX
};

enum tunerhal_audio_streamtype    {
    TUNERHAL_UNDEFINED,
    /*
     * Uncompressed Audio
     */
    TUNERHAL_PCM,
    /*
     * MPEG Audio Layer III versions
     */
    TUNERHAL_MP3,
    /*
     * ISO/IEC 11172 Audio
     */
    TUNERHAL_MPEG1,
    /*
     * ISO/IEC 13818-3
     */
    TUNERHAL_MPEG2,
    /*
     * ISO/IEC 23008-3 (MPEG-H Part 3)
     */
    TUNERHAL_MPEGH,
    /*
     * ISO/IEC 14496-3
     */
    TUNERHAL_AAC,
    /*
     * Dolby Digital
     */
    TUNERHAL_AC3,
    /*
     * Dolby Digital Plus
     */
    TUNERHAL_EAC3,
    /*
     * Dolby AC-4
     */
    TUNERHAL_AC4,
    /*
     * Basic DTS
     */
    TUNERHAL_DTS,
    /*
     * High Resolution DTS
     */
    TUNERHAL_DTS_HD,
    /*
     * Windows Media Audio
     */
    TUNERHAL_WMA,
    /*
     * Opus Interactive Audio Codec
     */
    TUNERHAL_OPUS,
    /*
     * VORBIS Interactive Audio Codec
     */
    TUNERHAL_VORBIS,
    /*
     * SJ/T 11368-2006
     */
    TUNERHAL_DRA,
     /*
     * AAC with ADTS (Audio Data Transport Format).
     */
    TUNERHAL_AAC_ADTS,

    /*
     * AAC with ADTS with LATM (Low-overhead MPEG-4 Audio Transport Multiplex).
     */
    TUNERHAL_AAC_LATM,

    /*
     * High-Efficiency AAC (HE-AAC) with ADTS (Audio Data Transport Format).
     */
    TUNERHAL_AAC_HE_ADTS,

    /*
     * High-Efficiency AAC (HE-AAC) with LATM (Low-overhead MPEG-4 Audio Transport Multiplex).
     */
    TUNERHAL_AAC_HE_LATM
};

// keep these values in sync with AudioFormat.java
typedef enum {
    ENCODING_INVALID                      = 0,
    ENCODING_DEFAULT                      = 1,
    ENCODING_PCM_16BIT                    = 2,
    ENCODING_PCM_8BIT                     = 3,
    ENCODING_PCM_FLOAT                    = 4,
    ENCODING_AC3                          = 5,
    ENCODING_E_AC3                        = 6,
    ENCODING_DTS                          = 7,
    ENCODING_DTS_HD                       = 8,
    ENCODING_MP3                          = 9,
    ENCODING_AAC_LC                       = 10,
    ENCODING_AAC_HE_V1                    = 11,
    ENCODING_AAC_HE_V2                    = 12,
    ENCODING_IEC61937                     = 13,
    ENCODING_DOLBY_TRUEHD                 = 14,
    ENCODING_AAC_ELD                      = 15,
    ENCODING_AAC_XHE                      = 16,
    ENCODING_AC4                          = 17,
    ENCODING_E_AC3_JOC                    = 18,
    ENCODING_DOLBY_MAT                    = 19,
    ENCODING_OPUS                         = 20,
    ENCODING_PCM_24BIT_PACKED             = 21,
    ENCODING_PCM_32BIT                    = 22,
    ENCODING_MPEGH_BL_L3                  = 23,
    ENCODING_MPEGH_BL_L4                  = 24,
    ENCODING_MPEGH_LC_L3                  = 25,
    ENCODING_MPEGH_LC_L4                  = 26,
    ENCODING_DTS_UHD_P1                   = 27,
    ENCODING_DRA                          = 28,
    ENCODING_DTS_HD_MA                    = 29,
    ENCODING_DTS_UHD_P2                   = 30,
    ENCODING_DSD                          = 31,
} AUDIO_ENCODING_FORMAT_E;

static inline audio_format_t encodingFormat2AudioFormat(AUDIO_ENCODING_FORMAT_E audioFormat)
{
    switch (audioFormat) {
    case ENCODING_PCM_16BIT:
        return AUDIO_FORMAT_PCM_16_BIT;
    case ENCODING_PCM_8BIT:
        return AUDIO_FORMAT_PCM_8_BIT;
    case ENCODING_PCM_FLOAT:
        return AUDIO_FORMAT_PCM_FLOAT;
    case ENCODING_AC3:
        return AUDIO_FORMAT_AC3;
    case ENCODING_E_AC3:
        return AUDIO_FORMAT_E_AC3;
    case ENCODING_DTS:
        return AUDIO_FORMAT_DTS;
    case ENCODING_DTS_HD:
        return AUDIO_FORMAT_DTS_HD;
    case ENCODING_MP3:
        return AUDIO_FORMAT_MP3;
    case ENCODING_AAC_LC:
        return AUDIO_FORMAT_AAC_LC;
    case ENCODING_AAC_HE_V1:
        return AUDIO_FORMAT_AAC_HE_V1;
    case ENCODING_AAC_HE_V2:
        return AUDIO_FORMAT_AAC_HE_V2;
    case ENCODING_IEC61937:
        return AUDIO_FORMAT_IEC61937;
    case ENCODING_DOLBY_TRUEHD:
        return AUDIO_FORMAT_DOLBY_TRUEHD;
    case ENCODING_AAC_ELD:
        return AUDIO_FORMAT_AAC_ELD;
    case ENCODING_AAC_XHE:
        return AUDIO_FORMAT_AAC_XHE;
    case ENCODING_AC4:
        return AUDIO_FORMAT_AC4;
    case ENCODING_E_AC3_JOC:
        return AUDIO_FORMAT_E_AC3_JOC;
    case ENCODING_DEFAULT:
        return AUDIO_FORMAT_DEFAULT;
    case ENCODING_DOLBY_MAT:
        return AUDIO_FORMAT_MAT;
    case ENCODING_OPUS:
        return AUDIO_FORMAT_OPUS;
    case ENCODING_PCM_24BIT_PACKED:
        return AUDIO_FORMAT_PCM_24_BIT_PACKED;
    case ENCODING_PCM_32BIT:
        return AUDIO_FORMAT_PCM_32_BIT;
    case ENCODING_MPEGH_BL_L3:
        return AUDIO_FORMAT_MPEGH_BL_L3;
    case ENCODING_MPEGH_BL_L4:
        return AUDIO_FORMAT_MPEGH_BL_L4;
    case ENCODING_MPEGH_LC_L3:
        return AUDIO_FORMAT_MPEGH_LC_L3;
    case ENCODING_MPEGH_LC_L4:
        return AUDIO_FORMAT_MPEGH_LC_L4;
    case ENCODING_DTS_UHD_P1:
        return AUDIO_FORMAT_DTS_UHD;
    case ENCODING_DRA:
        return AUDIO_FORMAT_DRA;
    default:
        return AUDIO_FORMAT_INVALID;
    }
}
static inline int audioFormat2EncodingFormat(audio_format_t audioFormat)
{
    switch (audioFormat) {
    case AUDIO_FORMAT_PCM_16_BIT:
        return ENCODING_PCM_16BIT;
    case AUDIO_FORMAT_PCM_8_BIT:
        return ENCODING_PCM_8BIT;
    case AUDIO_FORMAT_PCM_FLOAT:
        return ENCODING_PCM_FLOAT;

    // As of S, these extend integer precision formats now return more specific values
    // than ENCODING_PCM_FLOAT.
    case AUDIO_FORMAT_PCM_24_BIT_PACKED:
        return ENCODING_PCM_24BIT_PACKED;
    case AUDIO_FORMAT_PCM_32_BIT:
        return ENCODING_PCM_32BIT;

    // map this to ENCODING_PCM_FLOAT
    case AUDIO_FORMAT_PCM_8_24_BIT:
        return ENCODING_PCM_FLOAT;

    case AUDIO_FORMAT_AC3:
        return ENCODING_AC3;
    case AUDIO_FORMAT_E_AC3:
        return ENCODING_E_AC3;
    case AUDIO_FORMAT_DTS:
        return ENCODING_DTS;
    case AUDIO_FORMAT_DTS_HD:
        return ENCODING_DTS_HD;
    case AUDIO_FORMAT_MP3:
        return ENCODING_MP3;
    case AUDIO_FORMAT_AAC_LC:
        return ENCODING_AAC_LC;
    case AUDIO_FORMAT_AAC_HE_V1:
        return ENCODING_AAC_HE_V1;
    case AUDIO_FORMAT_AAC_HE_V2:
        return ENCODING_AAC_HE_V2;
    case AUDIO_FORMAT_IEC61937:
        return ENCODING_IEC61937;
    case AUDIO_FORMAT_DOLBY_TRUEHD:
        return ENCODING_DOLBY_TRUEHD;
    case AUDIO_FORMAT_AAC_ELD:
        return ENCODING_AAC_ELD;
    case AUDIO_FORMAT_AAC_XHE:
        return ENCODING_AAC_XHE;
    case AUDIO_FORMAT_AC4:
        return ENCODING_AC4;
    case AUDIO_FORMAT_E_AC3_JOC:
        return ENCODING_E_AC3_JOC;
    case AUDIO_FORMAT_MAT:
    case AUDIO_FORMAT_MAT_1_0:
    case AUDIO_FORMAT_MAT_2_0:
    case AUDIO_FORMAT_MAT_2_1:
        return ENCODING_DOLBY_MAT;
    case AUDIO_FORMAT_OPUS:
        return ENCODING_OPUS;
    case AUDIO_FORMAT_MPEGH_BL_L3:
        return ENCODING_MPEGH_BL_L3;
    case AUDIO_FORMAT_MPEGH_BL_L4:
        return ENCODING_MPEGH_BL_L4;
    case AUDIO_FORMAT_MPEGH_LC_L3:
        return ENCODING_MPEGH_LC_L3;
    case AUDIO_FORMAT_MPEGH_LC_L4:
        return ENCODING_MPEGH_LC_L4;
    case AUDIO_FORMAT_DTS_UHD:
        return ENCODING_DTS_UHD_P1;
    case AUDIO_FORMAT_DRA:
        return ENCODING_DRA;
    case AUDIO_FORMAT_DTS_HD_MA:
        return ENCODING_DTS_HD_MA;
    case AUDIO_FORMAT_DTS_UHD_P2:
        return ENCODING_DTS_UHD_P2;
    case AUDIO_FORMAT_DEFAULT:
        return ENCODING_DEFAULT;
    case AUDIO_FORMAT_DSD:
        return ENCODING_DSD;
    default:
        return ENCODING_INVALID;
    }
}

enum {
    AUDIO_CODING_TYPE_UNDEFINED = 0,
    AUDIO_CODING_TYPE_STEREO_LPCM,
    AUDIO_CODING_TYPE_MULTICH_2CH_LPCM,
    AUDIO_CODING_TYPE_MULTICH_8CH_LPCM,
    AUDIO_CODING_TYPE_MULTICH_16CH_LPCM,
    AUDIO_CODING_TYPE_MULTICH_32CH_LPCM,
    AUDIO_CODING_TYPE_PAUSE = 16
};

enum {
    ATTEND_TYPE_NONE = -1,
    ATTEND_TYPE_DISCONNECT = 0,
    ATTEND_TYPE_ARC = 1,
    ATTEND_TYPE_EARC = 2
};

static inline bool is_main_write_usecase(stream_type_t streamType)
{
    return streamType > 0;
}

static inline bool is_digital_raw_format(audio_format_t format)
{
    switch (format) {
    case AUDIO_FORMAT_AC3:
    case AUDIO_FORMAT_E_AC3:
    case AUDIO_FORMAT_E_AC3_JOC:
    case AUDIO_FORMAT_AC4:
    case AUDIO_FORMAT_MAT:
    case AUDIO_FORMAT_DTS:
    case AUDIO_FORMAT_DTS_HD:
    case AUDIO_FORMAT_DTS_UHD_P2:
    case AUDIO_FORMAT_DOLBY_TRUEHD:
    case AUDIO_FORMAT_IEC61937:
    case AUDIO_FORMAT_MP2:
    case AUDIO_FORMAT_MP3:
    case AUDIO_FORMAT_AAC:
    case AUDIO_FORMAT_HE_AAC_V1:
    case AUDIO_FORMAT_HE_AAC_V2:
    case AUDIO_FORMAT_AAC_HE_V1:
    case AUDIO_FORMAT_AAC_HE_V2:
    case AUDIO_FORMAT_AAC_LATM:
    case AUDIO_FORMAT_IAMF_SIMPLE_OPUS:
    case AUDIO_FORMAT_IAMF_SIMPLE_AAC:
    case AUDIO_FORMAT_IAMF_SIMPLE_PCM:
    case AUDIO_FORMAT_IAMF_SIMPLE_FLAC:
    case AUDIO_FORMAT_IAMF_BASE_OPUS:
    case AUDIO_FORMAT_IAMF_BASE_AAC:
    case AUDIO_FORMAT_IAMF_BASE_PCM:
    case AUDIO_FORMAT_IAMF_BASE_FLAC:
    case AUDIO_FORMAT_IAMF_BASE_ENHANCED_OPUS:
    case AUDIO_FORMAT_IAMF_BASE_ENHANCED_AAC:
    case AUDIO_FORMAT_IAMF_BASE_ENHANCED_PCM:
    case AUDIO_FORMAT_IAMF_BASE_ENHANCED_FLAC:
    case AUDIO_FORMAT_DRA:
    case AUDIO_FORMAT_MPEGH:
    case AUDIO_FORMAT_MPEGH_BL_L3:
    case AUDIO_FORMAT_MPEGH_BL_L4:
    case AUDIO_FORMAT_MPEGH_LC_L3:
    case AUDIO_FORMAT_MPEGH_LC_L4:
        return true;
    default:
        return false;
    }
}

static inline bool is_dolby_format(audio_format_t format) {
    switch (format) {
    case AUDIO_FORMAT_AC3:
    case AUDIO_FORMAT_E_AC3:
    case AUDIO_FORMAT_E_AC3_JOC:
    case AUDIO_FORMAT_AC4:
    case AUDIO_FORMAT_MAT:
    case AUDIO_FORMAT_DOLBY_TRUEHD:
    case AUDIO_FORMAT_AAC:
    case AUDIO_FORMAT_HE_AAC_V1:
    case AUDIO_FORMAT_HE_AAC_V2:
        return true;
    default:
        return false;
    }
}

static inline bool is_mpegh_format(audio_format_t format) {
    switch ((uint32_t)format) {
    case AUDIO_FORMAT_MPEGH:
    case AUDIO_FORMAT_MPEGH_BL_L3:
    case AUDIO_FORMAT_MPEGH_BL_L4:
    case AUDIO_FORMAT_MPEGH_LC_L3:
    case AUDIO_FORMAT_MPEGH_LC_L4:
        return true;
    default:
        return false;
    }
}

inline bool is_aac_format(audio_format_t format) {
    switch (format) {
    case AUDIO_FORMAT_AAC:
    case AUDIO_FORMAT_HE_AAC_V1:
    case AUDIO_FORMAT_HE_AAC_V2:
    case AUDIO_FORMAT_AAC_HE_V1:
    case AUDIO_FORMAT_AAC_HE_V2:
    case AUDIO_FORMAT_AAC_LATM:
        return true;
    default:
        return false;
    }
}

static inline bool is_iec61937_format(struct audio_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    return (aml_out->hal_format == AUDIO_FORMAT_IEC61937);
}

static inline stream_type_t attr_to_streamType(uint32_t devices __unused,
        audio_format_t format, uint32_t flags)
{
    // hwsync case
    if ((flags & AUDIO_OUTPUT_FLAG_HW_AV_SYNC) && (format != AUDIO_FORMAT_IEC61937)
        && !(flags & AUDIO_OUTPUT_FLAG_MMAP_NOIRQ)) {
        if (audio_is_linear_pcm(format)) {
            return STREAM_PCM_HWSYNC;
        } else if (is_digital_raw_format(format)) {
            return STREAM_RAW_HWSYNC;
        } else {
            return STREAM_TYPE_MAX;
        }
    }

    // non hwsync cases
    if (/*devices == AUDIO_DEVICE_OUT_HDMI ||*/
        is_digital_raw_format(format)) {
        return STREAM_RAW_DIRECT;
    } else if ((flags & AUDIO_OUTPUT_FLAG_DIRECT) && audio_is_linear_pcm(format)) {
        if (flags & AUDIO_OUTPUT_FLAG_MMAP_NOIRQ) {
            // AAudio case
            return STREAM_PCM_MMAP;
        } else {
            //multi-channel LPCM or hi-res LPCM
            return STREAM_PCM_DIRECT;
        }
    } else if (flags & AUDIO_OUTPUT_FLAG_DEEP_BUFFER) {
        return STREAM_PCM_DEEP_BUF;
    } else if (flags & AUDIO_OUTPUT_FLAG_MMAP_NOIRQ) {
        return STREAM_PCM_MMAP;
    } else {
        return STREAM_PCM_NORMAL;
    }
}
static inline stream_type_t convert_usecase_mask_to_stream_usecase(usecase_mask_t mask)
{
    int i = 0;
    for (i = 0; i < STREAM_TYPE_MAX; i++) {
        if ((1 << i) & mask) {
            break;
        }
    }
    ALOGI("%s mask %#x i %d", __func__, mask, i);
    if (i >= STREAM_TYPE_MAX) {
        return STREAM_TYPE_MAX;
    } else {
        return (stream_type_t)i;
    }
}

static inline alsa_device_t usecase_to_device(stream_type_t streamType)
{
    switch (streamType) {
    case STREAM_PCM_NORMAL:
    case STREAM_PCM_DIRECT:
    case STREAM_PCM_HWSYNC:
    case STREAM_PCM_PATCH:
        return I2S_DEVICE;
    case STREAM_RAW_PATCH:
    case STREAM_RAW_DIRECT:
    case STREAM_RAW_HWSYNC:
        return DIGITAL_DEVICE;
    default:
        return I2S_DEVICE;
    }
}

struct audio_stream_out;
struct audio_stream_in;

stream_type_t convert_usecase_mask_to_stream_usecase(usecase_mask_t mask);

static inline bool need_hw_mix(usecase_mask_t masks)
{
    return (masks > 1);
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
void get_sink_format(struct audio_stream_out *stream);



//for DTV
bool is_dual_output_stream(struct audio_stream_out *stream);

/* dumpsys media.audio_flinger interfaces */
const char *audio_port_role_to_str(audio_port_role_t role);
const char *audio_port_type_to_str(audio_port_type_t type);
void aml_stream_out_info_print(struct aml_stream_out *aml_out, uint64_t *frames, struct timespec *timestamp);
void aml_stream_out_dump(struct aml_stream_out *aml_out, int fd);
void aml_adev_stream_out_dump(struct aml_audio_device *aml_dev, int fd);
int aml_dev_dump_latency(struct aml_audio_device *aml_dev, int fd);
void aml_alsa_device_status_dump(struct aml_audio_device* aml_dev, int fd);
void aml_decoder_info_dump(struct aml_audio_device *adev, int fd);
void aml_alsa_mixer_status_dump(struct aml_audio_device *adev, int fd);
bool is_use_spdifb(struct aml_stream_out *out);
bool is_dolby_ms12_support_compression_format(audio_format_t format);
bool is_dolby_ddp_support_compression_format(audio_format_t format);
bool is_direct_stream_and_pcm_format(struct aml_stream_out *out);
bool is_mmap_stream_and_pcm_format(struct aml_stream_out *out);
void get_audio_indicator(struct aml_audio_device *dev, char *temp_buf);
void update_audio_format(struct aml_audio_device *adev, audio_format_t format);
bool is_dtv_stream_out(struct audio_stream_out *stream);
bool is_tv_stream_out(struct aml_stream_out *aml_out);

int aml_init_audio_buffer(struct aml_stream_out *out);
int aml_deinit_audio_buffer(struct aml_stream_out *out);

/*
 *@brief update the sink format after HDMI/HDMI-ARC hot plugged
 * return zero if success.
 */
int update_sink_format_after_hotplug(struct aml_audio_device *adev);

uint32_t tv_in_write(struct audio_stream_out *stream, struct aml_audio_patch *patch, const void* buffer, size_t bytes);
uint32_t tv_in_read(struct audio_stream_in *stream, void* buffer, size_t bytes);
void tv_set_ease(struct aml_stream_out *out, int ease_mode, int duration_ms);
void tv_do_ease(struct aml_stream_out *out, void *write_buf, size_t write_bytes);
inline int aml_get_ease_type(void)
{
    return property_get_int32("vendor.audio.fade_mode", DO_FADE_AT_HAL);
}
void aml_audio_set_ease(struct aml_stream_out *out, int ease_mode, bool is_async);

const char *write_func_to_str(enum stream_write_func func);
int aml_audio_earctx_get_type(struct aml_audio_device *adev);
int aml_audio_earcrx_get_type(struct aml_audio_device *adev);
int aml_audio_earc_get_latency(struct aml_audio_device *adev);
int set_device_control(struct audio_hw_device *dev, struct str_parms *parms);
audio_channel_mask_t aml_map_ch_to_mask(int ch);
audio_channel_mask_t aml_map_ca_to_mask(int ca);

void out_stream_send_codec_event(struct audio_stream_out *stream, const char *caller);
void aml_stream_clear_speed_aux_info(struct aml_stream_out *aml_out);

ssize_t mixer_aux_buffer_write_wrap(struct audio_stream_out *stream, void *abuffer);
bool aml_stream_wait_callback_finish(struct aml_audio_device *adev, struct aml_stream_out *out);
void aml_stream_delete_timer(struct aml_audio_device *adev, struct aml_stream_out *out);
int set_stream_out_mute(struct aml_stream_out *aml_out, bool mute_flag);

int adjust_ch_realloc(struct aml_stream_in *in, int channel_count, void** read_buf, size_t* read_bytes);
void adjust_ch_process(struct aml_stream_in *in, int channel_count, void* read_buf, void* out_buf, size_t read_bytes);
void netflix_stream_apply_attenuation(struct aml_stream_out *out, void* buffer, int bytes);

/* restore ms12 output for cases like global mic */
void aml_stream_restore_ms12_output(struct aml_audio_device *adev);
int aml_dev_dump_edid_info(struct aml_audio_device *aml_dev, int fd);
void aml_data_write_for_dev_to_mix(struct audio_stream_out *aml_out, const void* buffer, size_t bytes);
#endif /* _AML_AUDIO_STREAM_H_ */
