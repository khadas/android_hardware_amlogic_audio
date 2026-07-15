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

#ifndef _AML_DEC_API_H_
#define _AML_DEC_API_H_

#include <hardware/audio.h>
#include <system/audio.h>
#include "aml_ringbuffer.h"
#include "aml_volume_utils.h"
#include "aml_malloc_debug.h"
#include "aml_dump_debug.h"

#define ACODEC_FMT_NULL -1
#define ACODEC_FMT_MPEG 0
#define ACODEC_FMT_PCM_S16LE 1
#define ACODEC_FMT_AAC 2
#define ACODEC_FMT_AC3 3
#define ACODEC_FMT_ALAW 4
#define ACODEC_FMT_MULAW 5
#define ACODEC_FMT_DTS 6
#define ACODEC_FMT_PCM_S16BE 7
#define ACODEC_FMT_FLAC 8
#define ACODEC_FMT_COOK 9
#define ACODEC_FMT_PCM_U8 10
#define ACODEC_FMT_ADPCM 11
#define ACODEC_FMT_AMR 12
#define ACODEC_FMT_RAAC 13
#define ACODEC_FMT_WMA 14
#define ACODEC_FMT_WMAPRO 15
#define ACODEC_FMT_PCM_BLURAY 16
#define ACODEC_FMT_ALAC 17
#define ACODEC_FMT_VORBIS 18
#define ACODEC_FMT_AAC_LATM 19
#define ACODEC_FMT_APE 20
#define ACODEC_FMT_EAC3 21
#define ACODEC_FMT_WIFIDISPLAY 22
#define ACODEC_FMT_DRA 23
#define ACODEC_FMT_TRUEHD 25
#define ACODEC_FMT_MPEG1                                                       \
  26 // AFORMAT_MPEG-->mp3,AFORMAT_MPEG1-->mp1,AFROMAT_MPEG2-->mp2
#define ACODEC_FMT_MPEG2 27
#define ACODEC_FMT_WMAVOI 28
#define ACODEC_FMT_AC4    29
#define ACODEC_FMT_HEAAC_V1  35
#define ACODEC_FMT_HEAAC_V2  36
#define ACODEC_FMT_MHAS    38   /*MPEGH format define*/

#define DDP_DECODER_CACHE 32 * 90 /* ddp decoder cache es data one frame 32ms */

typedef enum {
    AML_DEC_CONFIG_AD_DECODER_ENABLE,
    AML_DEC_CONFIG_MIXING_ENABLE,
    AML_DEC_CONFIG_AD_VOL,
    AML_DEC_CONFIG_MIXER_LEVEL, //runtime param
    AML_DEC_CONFIG_OUTPUT_CHANNEL,  //runtime/static param
    AML_DEC_CONFIG_FADE,
    AML_DEC_CONFIG_PAN,
    AML_DEC_CONFIG_PLACEMENT,
    AML_DEC_CONFIG_OUTPUT_BITWIDTH
} aml_dec_config_type_t;

enum Output_format {
    FMT_16BIT = 1,
    FMT_24BIT,
    FMT_32BIT,
    FMT_FLOAT,
    FMT_DOUBLE
};

typedef enum {
    AML_DEC_REMAIN_SIZE, //runtime param
    AML_DEC_STREAM_INFO,
    AML_DEC_OUTPUT_INFO,
} aml_dec_info_type_t;

typedef enum {
    //dca decoder only output pcm data for all kinds of types input data(dd/ddp).
    AML_DEC_CONTROL_DECODING            = 0,
    /*
    * if ddp input, dcv output pcm data and convert dd data.
    * if dd input, dcv output pcm data and spdif dd (bypass dd) data.
    * this convert control is default config in AudioHal dcv decoder.
    */
    AML_DEC_CONTROL_CONVERT             = 1,
    /*
    * dcv decoder not open covert feature. Output pcm and spdif data.
    * if ddp input, dcv output pcm data and spidf ddp data.
    * if dd input, dcv output pcm data and spdif dd data.
    */
    AML_DEC_CONTROL_RAW                 = 2,
} aml_dec_control_type_t;

typedef enum {
    AML_DEC_RETURN_TYPE_FAIL            = -1,
    AML_DEC_RETURN_TYPE_OK              = 0,
    AML_DEC_RETURN_TYPE_CACHE_DATA      = -2,    /* Not enough decoded data. */
    AML_DEC_RETURN_TYPE_NEED_DEC_AGAIN  = -3,    /* Cache a lot of data, needs to be decoded multiple times. */
} aml_dec_return_type_t;

typedef enum aml_ad_placement {
    PLACEMENT_NORMAL = 0,
    PLACEMENT_RIGHT = 1,
    PLACEMENT_LEFT = 2,
} aml_ad_placement_t;

typedef struct aml_dec_stream_info {
    int stream_format; /** the format in stream*/
    int stream_sr;    /** the sample rate in stream*/
    int stream_ch;    /** the original channels in stream*/
    int output_bLFE;
    int stream_bitrate;
    unsigned int stream_error_num; // decode error frames
    unsigned int stream_drop_num; // drop frames
    unsigned int stream_decode_num; //decode success frames
    unsigned int dual_mono_supported;

} aml_dec_stream_info_t;

typedef struct aml_dec_output_info {
    int output_sr;
    int output_ch;
    int output_bitwidth;

} aml_dec_output_info_t;

typedef struct dec_data_info {
    audio_format_t data_format;
    audio_format_t sub_format;
    unsigned char *buf;
    int buf_size;
    int data_len;
    int data_ch;
    int data_sr;
    bool is_dtscd;
    int data_offset;
} dec_data_info_t;

typedef struct aml_dec {
    audio_format_t format;
    dec_data_info_t dec_pcm_data;
    dec_data_info_t ad_dec_pcm_data;
    dec_data_info_t dec_raw_data;
    dec_data_info_t raw_in_data;
    dec_data_info_t dec_multich_pcm_data;
    dec_data_info_t spdif_pcm_data;
    char *ad_data;
    int ad_size;

    int status;
    int frame_cnt;
    int fragment_left_size;
    void *dev;

    int64_t first_in_frame_pts;
    int64_t last_synced_frame_pts;
    int out_synced_frame_count;
    bool debug_synced_frame_pts_flag;
    int dts_decode_enable;
    int dts_lib_type;   // #eDTSLibType_t
    int output_format;
    void* sample_convert_buf;
    size_t convert_buf_size;
    void *decFunc;
    int dolby_drc_mode;
    int dolby_lib_type;
    int is_support_multi_ch_pcm;
    int stream_frame_size;
    uint32_t mpegh_dur_samples;
} aml_dec_t;

typedef struct aml_dcv_config {
    audio_format_t format;
    aml_dec_control_type_t digital_raw;
    bool is_iec61937;
    int decoding_mode;
    int nIsEc3;
    int is_pcmout_32bits;
} aml_dcv_config_t;

typedef struct aml_dca_config {
    audio_format_t format;
    aml_dec_control_type_t digital_raw;
    bool is_dtscd;
    bool is_iec61937;
    int output_ch;
    int output_bw;
    void *dev;
} aml_dca_config_t;

typedef struct aml_dtsx_config {
    audio_format_t format;
    aml_dec_control_type_t digital_raw;
    int sink_dev_type;
    int passthroug_enable;
    int is_hdmi_output;
    bool is_dtscd;
    bool is_iec61937;
    int output_ch;
    int output_bw;
    int device_type;
    void *dev;
    bool sink_support_multich_pcm;
    int sbr_channel_masks;
    bool is_exist_ms12;
} aml_dtsx_config_t;

typedef struct aml_pcm_config {
    audio_format_t pcm_format;
    int samplerate;
    int input_channel;
    int lpcm_channel;
    int max_out_channels;
    int width;
    unsigned int lpcm_header;
    int output_channel;
} aml_pcm_config_t;


typedef struct aml_faad_config {
    audio_format_t aac_format;
    int samplerate;
    int channel;
} aml_faad_config_t;

typedef struct aml_dra_config {
    audio_format_t dra_format;
    int samplerate;
    int channel;
} aml_dra_config_t;

typedef struct aml_mad_config {
    audio_format_t mpeg_format;
    int samplerate;
    int channel;
} aml_mad_config_t;

typedef struct aml_iec_config {
    audio_format_t format;
    bool is_iec61937;
    bool is_dtshd;
    int samplerate;
    int channel;
} aml_iec_config_t;

typedef struct aml_mpegh_config {
    audio_format_t format;
    int samplerate;
    int channel;
    bool mpegh_raw_output_switch;//Switch of iec61937 encoder
} aml_mpegh_config_t;

typedef struct aml_iamf_config {
    audio_format_t format;
    int samplerate;
    int channel;
} aml_iamf_config_t;

typedef struct aml_dec_config {
    /*config for decoder init*/
    aml_dcv_config_t dcv_config;
    aml_dca_config_t dca_config;
    aml_dtsx_config_t dtsx_config;
    aml_mad_config_t mad_config;
    aml_faad_config_t faad_config;
    aml_dra_config_t dra_config;
    aml_iec_config_t iec_config;
    aml_mpegh_config_t mpegh_config;
    aml_pcm_config_t pcm_config;
    aml_iamf_config_t iamf_config;

    /*config for runtime*/
    char *ad_data;
    int ad_size;
    bool ad_decoder_supported;
    bool ad_mixing_enable;
    int advol_level;
    int  mixer_level;   /* AML_DEC_CONFIG_MIXER_LEVEL */
    unsigned char ad_fade;
    unsigned char ad_pan;
	int media_presentation_id;
	int media_first_lang;
    int media_second_lang;
	unsigned char ad_placement;
    int dts_decode_enable;
    int dts_lib_type;   // #eDTSLibType_t
    int dolby_lib_type;
    int output_format;
    bool is_support_multi_ch_pcm;
} aml_dec_config_t;


typedef union aml_dec_info {
    int remain_size;                         /* AML_DEC_REMAIN_SIZE */
    aml_dec_stream_info_t dec_info;          /* AML_DEC_STREAM_INFO*/
    aml_dec_output_info_t dec_output_info;   /* AML_DEC_OUTPUT_INFO */
} aml_dec_info_t;

typedef struct _audio_info {
    int bitrate;
    int samplerate;
    int channels;
    int file_profile;
    unsigned int error_num; // decode error frames
    unsigned int drop_num; // drop frames
    unsigned int decode_num; //decode success frames
    unsigned int dual_mono_supported;
} AudioInfo;

typedef int (*F_Init)(aml_dec_t **ppaml_dec, aml_dec_config_t * dec_config);
typedef int (*F_Release)(aml_dec_t *aml_dec);
typedef int (*F_Process)(aml_dec_t *aml_dec, unsigned char* buffer, int bytes);
typedef int (*F_Config)(aml_dec_t *aml_dec, aml_dec_config_type_t config_type, aml_dec_config_t * dec_config);
typedef int (*F_Info)(aml_dec_t *aml_dec, aml_dec_info_type_t info_type, aml_dec_info_t * dec_info);
typedef int (*F_Flush)(aml_dec_t *aml_dec);


typedef struct aml_dec_func {
    F_Init                  f_init;
    F_Release               f_release;
    F_Process               f_process;
    F_Config                f_config;
    F_Info                  f_info;
    F_Flush                 f_flush;
} aml_dec_func_t;

int aml_decoder_init(aml_dec_t **aml_dec, audio_format_t format, aml_dec_config_t * dec_config);
int aml_decoder_release(aml_dec_t *aml_dec);
int aml_decoder_flush(aml_dec_t *aml_dec);
int aml_decoder_info(aml_dec_t *aml_dec, aml_dec_info_type_t info_type, aml_dec_info_t * dec_info);
int aml_decoder_process(aml_dec_t *aml_dec, unsigned char*buffer, int bytes, int * used_bytes);
int aml_decoder_set_config(aml_dec_t *aml_dec, aml_dec_config_type_t config_type, aml_dec_config_t * dec_config);
void aml_decoder_calc_coefficient(unsigned char ad_fade,float * mix_coefficient,float * ad_coefficient);
void get_audio_decoder_info (aml_dec_info_t dec_info, aml_dec_t *aml_dec);
int aml_decoder_get_info(aml_dec_t *aml_dec, aml_dec_info_type_t info_type, aml_dec_info_t * dec_info);

void aml_decoder_memcpy_by_audio_format(audio_format_t output_format, dec_data_info_t * dec_pcm_data);

#endif
