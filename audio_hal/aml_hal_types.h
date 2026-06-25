/*
 * Copyright (C) 2026 Amlogic Corporation.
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

#ifndef AML_HAL_TYPES_H_
#define AML_HAL_TYPES_H_

typedef enum stream_type {
    STREAM_PCM_NORMAL       = 0,
    STREAM_PCM_DIRECT       = 1,
    STREAM_PCM_HWSYNC       = 2,
    STREAM_RAW_DIRECT       = 3,
    STREAM_RAW_HWSYNC       = 4,
    STREAM_PCM_PATCH        = 5,
    STREAM_RAW_PATCH        = 6,
    STREAM_PCM_MMAP         = 7,
    STREAM_PCM_DEEP_BUF     = 8,
    STREAM_DTV_TUNER        = 9,
    STREAM_ATV_TUNER        = 10,
    STREAM_TYPE_MAX         = 11,
} stream_type_t;

typedef enum alsa_device {
    I2S_DEVICE = 0,
    DIGITAL_DEVICE,
    TDM_DEVICE,
    EARC_DEVICE,
    DIGITAL_DEVICE2,
    ALSA_DEVICE_CNT
} alsa_device_t;

typedef enum audio_stream_status {
    STREAM_STANDBY  = 0,
    STREAM_HW_WRITING,
    STREAM_MIXING,
    STREAM_PAUSED,
    STREAM_STATUS_MAX
} stream_status_t;

typedef enum aml_stream_status {
    AML_STREAM_STANDBY = 0,
    AML_STREAM_START,
    AML_STREAM_WRITE,
    AML_STREAM_PAUSE,
    AML_STREAM_RESUME,
    AML_STREAM_STOP,
    AML_STREAM_DRAIN,
    AML_STREAM_FLUSH,
} aml_stream_status_t;

typedef enum fg_stream_type {
    FG_STREAM_TYPE_NONE = -1,
    FG_STREAM_TYPE_AUDIOFLINGER,
    FG_STREAM_TYPE_PATCH,
    FG_STREAM_TYPE_MAX
} fg_stream_type_t;

typedef enum {
    AML_DIGITAL_AUDIO_MODE_PCM                = 0,
    AML_DIGITAL_AUDIO_MODE_DD                 = 4,
    AML_DIGITAL_AUDIO_MODE_AUTO               = 5,
    AML_DIGITAL_AUDIO_MODE_BYPASS             = 6,
    AML_DIGITAL_AUDIO_MODE_MANUAL             = 7,
} AML_DIGITAL_AUDIO_MODE_E;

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

#endif /* AML_HAL_TYPES_H_ */
