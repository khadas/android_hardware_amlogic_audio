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

#define LOG_TAG "audio_hw_decoder_api"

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
#include <cutils/log.h>

#include "aml_dec_api.h"
#include "aml_ddp_dec_api.h"
#include "aml_dtshd_dec_api.h"
#include "aml_dtsx_dec_api.h"
#include "aml_pcm_dec_api.h"
#include "aml_mpeg_dec_api.h"
#include "aml_iec_passthrough_api.h"
#include "aml_aac_dec_api.h"
#include "aml_dra_dec_api.h"
#include "aml_mpegh_dec_api.h"
#include "aml_iamf_dec_api.h"
#include "aml_dump_debug.h"
#include "aml_audio_report.h"
#include "aml_audio_sysfs.h"
#include <audio_utils/channels.h>
#include <audio_utils/format.h>


#define AML_DEC_FRAGMENT_FRAMES     (1024)
#define AML_DEC_MAX_FRAMES          (AML_DEC_FRAGMENT_FRAMES * 2)
#define OUTPUT_ALSA_SAMPLERATE      (48000)

typedef enum eDTSLibType {
    eDTSNull  = 0,
    eDTSHDLib = 1,
    eDTSXLib  = 2,
} eDTSLibType_t;

static inline bool is_dts_format(audio_format_t format) {
    switch (format) {
    case AUDIO_FORMAT_DTS:
    case AUDIO_FORMAT_DTS_HD:
    case AUDIO_FORMAT_DTS_UHD_P2:
    ///< audio_format_t does not include dts_express. So we get the format(dts_express especially) from the decoder.
    // case AUDIO_FORMAT_DTS_EXPRESS:
        return true;
    default:
        return false;
    }
}

static aml_dec_func_t *get_dynamic_decoder_function(aml_dec_t *aml_dec, audio_format_t format, int dts_lib_type)
{
    aml_dec_func_t *pFunc = NULL;
    if (aml_dec && aml_dec->decFunc) {
        return aml_dec->decFunc;
    }

    switch ((uint32_t)format) {
    case AUDIO_FORMAT_AC3:
    case AUDIO_FORMAT_E_AC3: {
        pFunc = get_ddp_dec_func_handle();
        return pFunc;
    }
    case AUDIO_FORMAT_DOLBY_TRUEHD:
    case AUDIO_FORMAT_MAT:
        pFunc = get_iec_dec_func_handle();
        return pFunc;
    case AUDIO_FORMAT_DTS: {
        if (dts_lib_type == eDTSXLib) {
            pFunc = get_dtsx_dec_func_handle();
            return pFunc;
        }
        else {
            pFunc = get_dca_dec_func_handle();
            return pFunc;
        }
    }
    case AUDIO_FORMAT_DTS_HD: {
        if (dts_lib_type == eDTSXLib) {
            pFunc = get_dtsx_dec_func_handle();
            return pFunc;
        }
        else if (dts_lib_type == eDTSHDLib) {
           pFunc = get_dca_dec_func_handle();
           return pFunc;
        }
        else {
            pFunc = get_iec_dec_func_handle();
            return pFunc;
        }
    }
    case AUDIO_FORMAT_DTS_UHD_P2: {
        if (dts_lib_type == eDTSXLib) {
            pFunc = get_dtsx_dec_func_handle();
            return pFunc;
        } else
            return NULL;
    }
    case AUDIO_FORMAT_PCM_16_BIT:
    case AUDIO_FORMAT_PCM_FLOAT:
    case AUDIO_FORMAT_PCM_32_BIT:
    case AUDIO_FORMAT_PCM_8_BIT:
    case AUDIO_FORMAT_PCM_8_24_BIT: {
        pFunc = get_pcm_dec_func_handle();
        return pFunc;
    }
    case AUDIO_FORMAT_MP3:
    case AUDIO_FORMAT_MP2: {
        pFunc = get_mad_dec_func_handle();
        return pFunc;
    }
    case AUDIO_FORMAT_AAC:
    case AUDIO_FORMAT_AAC_LATM:
    case AUDIO_FORMAT_HE_AAC_V2: {
        pFunc = get_faad_dec_func_handle();
        return pFunc;
    }
    case AUDIO_FORMAT_MPEGH:
    case AUDIO_FORMAT_MPEGH_BL_L3:
    case AUDIO_FORMAT_MPEGH_BL_L4:
    case AUDIO_FORMAT_MPEGH_LC_L3:
    case AUDIO_FORMAT_MPEGH_LC_L4: {
        pFunc = get_mpegh_dec_func_handle();
        return pFunc;
    }
    case AUDIO_FORMAT_IEC61937: {
        pFunc = get_iec_dec_func_handle();
        return pFunc;
    }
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
    case AUDIO_FORMAT_IAMF_BASE_ENHANCED_FLAC:{
        pFunc = get_iamf_dec_func_handle();
        return pFunc;
    }
    default:
        if (format == AUDIO_FORMAT_DRA) {
            pFunc = get_dra_dec_func_handle();
            return pFunc;
        }
        ALOGE("[%s:%d] doesn't support decoder format:%#x", __func__, __LINE__, format);
        return NULL;
    }

    return NULL;
}

int aml_decoder_get_output_format(audio_format_t output_format)
{
    int pcm_output_format;
    switch (output_format) {
        case AUDIO_FORMAT_PCM_16_BIT:
            pcm_output_format = FMT_16BIT;
            break;
        case AUDIO_FORMAT_PCM_32_BIT:
            pcm_output_format = FMT_32BIT;
            break;
        case AUDIO_FORMAT_PCM_FLOAT:
            pcm_output_format = FMT_FLOAT;
            break;
        default:
            pcm_output_format = FMT_16BIT;
            break;
    }
    return pcm_output_format;
}

int aml_decoder_init(aml_dec_t **ppaml_dec, audio_format_t format, aml_dec_config_t * dec_config)
{
    int ret = -1;
    aml_dec_func_t *dec_fun = NULL;

    if (dec_config == NULL) {
        ALOGE("%s dec_config is NULL", __func__);
        return -1;
    }

    dec_fun = get_dynamic_decoder_function(NULL, format, dec_config->dts_lib_type);
    aml_dec_t *aml_dec_handle = NULL;
    if (dec_fun == NULL) {
        ALOGE("%s got dec_fun as NULL!\n", __func__);
        return -1;
    }

    ALOGD("[%s:%d] dec_fun->f_init=%p, format:%#x", __func__, __LINE__, dec_fun->f_init, format);
    if (dec_fun->f_init) {
        ret = dec_fun->f_init(ppaml_dec, dec_config);
        if (ret < 0) {
            return -1;
        }
    } else {
        return -1;
    }

    if (*ppaml_dec == NULL) {
        ALOGE("%s *ppaml_dec is NULL", __func__);
        goto ERROR;
    }

    aml_dec_handle = *ppaml_dec;
    aml_dec_handle->frame_cnt = 0;
    aml_dec_handle->format = format;
    aml_dec_handle->fragment_left_size = 0;
    dec_config->ad_fade = 0;
    dec_config->ad_pan = 0;
    aml_dec_handle->dts_decode_enable = dec_config->dts_decode_enable;
    aml_dec_handle->dts_lib_type = dec_config->dts_lib_type;
    aml_dec_handle->ad_data = NULL;
    aml_dec_handle->ad_size = 0;
    aml_dec_handle->convert_buf_size = 0;
    aml_dec_handle->sample_convert_buf = NULL;
    aml_dec_handle->decFunc = dec_fun;
    aml_dec_handle->output_format = aml_decoder_get_output_format(dec_config->output_format);
    aml_dec_handle->dolby_lib_type = dec_config->dolby_lib_type;
    aml_dec_handle->is_support_multi_ch_pcm = dec_config->is_support_multi_ch_pcm;
    if (get_debug_value(AML_DEBUG_AUDIOHAL_SYNCPTS)) {
        aml_dec_handle->debug_synced_frame_pts_flag = true;
    } else {
        aml_dec_handle->debug_synced_frame_pts_flag = false;
    }

    return ret;
ERROR:
    if (dec_fun->f_release) {
        dec_fun->f_release(*ppaml_dec);
    }
    return -1;

}

int aml_decoder_release(aml_dec_t *aml_dec)
{
    int ret = -1;
    aml_dec_func_t *dec_fun = NULL;
    if (aml_dec == NULL) {
        ALOGE("%s aml_dec is NULL\n", __func__);
        return -1;
    }
    if (aml_dec->sample_convert_buf) {
        aml_audio_free(aml_dec->sample_convert_buf);
        aml_dec->sample_convert_buf = NULL;
        aml_dec->convert_buf_size = 0;
    }

    dec_fun = get_dynamic_decoder_function(aml_dec, aml_dec->format, aml_dec->dts_lib_type);
    if (dec_fun == NULL) {
        return -1;
    }

    if (dec_fun->f_release) {
        dec_fun->f_release(aml_dec);
    } else {
        return -1;
    }

    return ret;
}

int aml_decoder_flush(aml_dec_t *aml_dec)
{
    int ret = -1;
    aml_dec_func_t *dec_fun = NULL;
    if (aml_dec == NULL) {
        ALOGE("%s aml_dec is NULL\n", __func__);
        return -1;
    }

    dec_fun = get_dynamic_decoder_function(aml_dec, aml_dec->format, aml_dec->dts_lib_type);
    if (dec_fun == NULL) {
        return -1;
    }

    if (dec_fun->f_flush) {
        dec_fun->f_flush(aml_dec);
    } else {
        return -1;
    }

    return ret;


}

int aml_decoder_set_config(aml_dec_t *aml_dec, aml_dec_config_type_t config_type, aml_dec_config_t * dec_config)
{
    int ret = -1;
    aml_dec_func_t *dec_fun = NULL;
    if (aml_dec == NULL) {
        ALOGE("%s aml_dec is NULL\n", __func__);
        return -1;
    }
    dec_fun = get_dynamic_decoder_function(aml_dec, aml_dec->format, aml_dec->dts_lib_type);
    if (dec_fun == NULL) {
        return -1;
    }

    if (dec_fun->f_config) {
        ret = dec_fun->f_config(aml_dec, config_type, dec_config);
    }

    return ret;
}

int aml_decoder_get_info(aml_dec_t *aml_dec, aml_dec_info_type_t info_type, aml_dec_info_t * dec_info)
{
    int ret = -1;
    aml_dec_func_t *dec_fun = NULL;
    if (aml_dec == NULL) {
        ALOGE("%s aml_dec is NULL\n", __func__);
        return -1;
    }
    dec_fun = get_dynamic_decoder_function(aml_dec, aml_dec->format, aml_dec->dts_lib_type);
    if (dec_fun == NULL) {
        return -1;
    }

    if (dec_fun->f_info) {
        ret = dec_fun->f_info(aml_dec, info_type, dec_info);
    }

    return ret;
}

void get_audio_decoder_info (aml_dec_info_t dec_info, aml_dec_t *aml_dec) {

    char sysfs_buf[MAX_BUFF_LEN] = {0};
    memset(sysfs_buf, 0x00, MAX_BUFF_LEN);
    aml_decoder_get_info(aml_dec, AML_DEC_STREAM_INFO, &dec_info);
    sprintf(sysfs_buf, "bitrate %d", dec_info.dec_info.stream_bitrate);
    sysfs_set_sysfs_str(REPORT_DECODED_INFO, sysfs_buf);
    memset(sysfs_buf, 0x00, MAX_BUFF_LEN);
    sprintf(sysfs_buf, "ch_num %d", dec_info.dec_info.stream_ch);
    sysfs_set_sysfs_str(REPORT_DECODED_INFO, sysfs_buf);
    memset(sysfs_buf, 0x00, MAX_BUFF_LEN);
    sprintf(sysfs_buf, "samplerate %d", dec_info.dec_info.stream_sr);
    sysfs_set_sysfs_str(REPORT_DECODED_INFO, sysfs_buf);
    memset(sysfs_buf, 0x00, MAX_BUFF_LEN);
    sprintf(sysfs_buf, "decoded_frames %d", dec_info.dec_info.stream_decode_num);
    sysfs_set_sysfs_str(REPORT_DECODED_INFO, sysfs_buf);
    memset(sysfs_buf, 0x00, MAX_BUFF_LEN);
    sprintf(sysfs_buf, "decoded_err %d", dec_info.dec_info.stream_error_num);
    sysfs_set_sysfs_str(REPORT_DECODED_INFO, sysfs_buf);
    memset(sysfs_buf, 0x00, MAX_BUFF_LEN);
    sprintf(sysfs_buf, "decoded_drop %d", dec_info.dec_info.stream_drop_num);
    sysfs_set_sysfs_str(REPORT_DECODED_INFO, sysfs_buf);
    memset(sysfs_buf, 0x00, MAX_BUFF_LEN);
    UpdateDecodeInfo_ChannelConfiguration(sysfs_buf,dec_info.dec_info.stream_ch);
}
int aml_decoder_process(aml_dec_t *aml_dec, unsigned char*buffer, int bytes, int *used_bytes)
{
    int ret = -1;
    aml_dec_func_t *dec_fun = NULL;
    size_t pcm_frames = 0, bytes_per_pcm_frame = 0;
    size_t spdif_pcm_frames = 0, bytes_per_spdif_pcm_frame = 0;
    size_t raw_frames = 0, bytes_per_raw_frame = 0;
    size_t multich_pcm_frames = 0, bytes_per_multich_pcm_frame = 0;
    size_t fragment_frames = 0;
    int is_dtsx_spdif_pcm_fragment_out = 0;
    dec_data_info_t * dec_pcm_data = &aml_dec->dec_pcm_data;
    dec_data_info_t * dec_raw_data = &aml_dec->dec_raw_data;
    dec_data_info_t * raw_in_data  = &aml_dec->raw_in_data;
    dec_data_info_t * dec_multich_pcm_data  = &aml_dec->dec_multich_pcm_data;
    dec_data_info_t * spdif_pcm_data  = &aml_dec->spdif_pcm_data;
    size_t pcm_sr_mul = dec_pcm_data->data_sr / OUTPUT_ALSA_SAMPLERATE;
    size_t raw_sr_mul = dec_raw_data->data_sr / OUTPUT_ALSA_SAMPLERATE;
    size_t multich_pcm_sr_mul = dec_multich_pcm_data->data_sr / OUTPUT_ALSA_SAMPLERATE;
    size_t spdif_pcm_sr_mul = spdif_pcm_data->data_sr / OUTPUT_ALSA_SAMPLERATE;

    if (is_dts_format(aml_dec->format) && aml_dec->dts_lib_type == eDTSXLib) {
        is_dtsx_spdif_pcm_fragment_out = 1;
    }

    *used_bytes = 0;
    if (aml_dec == NULL) {
        ALOGE("[%s:%d] aml_dec is null", __func__, __LINE__);
        return -1;
    }

    dec_fun = get_dynamic_decoder_function(aml_dec, aml_dec->format, aml_dec->dts_lib_type);
    if (dec_fun == NULL) {
        ALOGW("[%s:%d] get_dynamic_decoder_function format:%#x is null", __func__, __LINE__, aml_dec->format);
        return -1;
    }
    /*if we have fragment size output*/
    if (aml_dec->fragment_left_size > 0) {
        AM_LOGV("fragment_left_size=%d", aml_dec->fragment_left_size);

        bytes_per_pcm_frame = audio_bytes_per_sample(dec_pcm_data->data_format) * dec_pcm_data->data_ch;
        bytes_per_raw_frame = audio_bytes_per_sample(AUDIO_FORMAT_PCM_16_BIT) * dec_raw_data->data_ch;
        if (dec_multich_pcm_data->buf) {
            bytes_per_multich_pcm_frame = audio_bytes_per_sample(dec_multich_pcm_data->data_format) * dec_multich_pcm_data->data_ch;
        }
        if (is_dtsx_spdif_pcm_fragment_out) {
            bytes_per_spdif_pcm_frame = audio_bytes_per_sample(spdif_pcm_data->data_format) * spdif_pcm_data->data_ch;
        }
        fragment_frames = AML_DEC_FRAGMENT_FRAMES;

        memmove(dec_pcm_data->buf,
            (unsigned char *)dec_pcm_data->buf + fragment_frames * bytes_per_pcm_frame * pcm_sr_mul,
            aml_dec->fragment_left_size * bytes_per_pcm_frame);
        memmove(dec_raw_data->buf,
                (unsigned char *)dec_raw_data->buf + fragment_frames * bytes_per_raw_frame * raw_sr_mul,
                aml_dec->fragment_left_size * bytes_per_raw_frame * raw_sr_mul);

        if (dec_multich_pcm_data->buf) {
            memmove(dec_multich_pcm_data->buf,
                    (unsigned char *)dec_multich_pcm_data->buf + fragment_frames * bytes_per_multich_pcm_frame * multich_pcm_sr_mul,
                    aml_dec->fragment_left_size * bytes_per_multich_pcm_frame * multich_pcm_sr_mul);
        }
        if (is_dtsx_spdif_pcm_fragment_out) {
            memmove(spdif_pcm_data->buf,
                (unsigned char *)spdif_pcm_data->buf + fragment_frames * bytes_per_spdif_pcm_frame * spdif_pcm_sr_mul,
                aml_dec->fragment_left_size * bytes_per_spdif_pcm_frame * spdif_pcm_sr_mul);
        }

        if (aml_dec->fragment_left_size >= fragment_frames) {
            dec_pcm_data->data_len = fragment_frames * bytes_per_pcm_frame * pcm_sr_mul;
            dec_raw_data->data_len = fragment_frames * bytes_per_raw_frame * raw_sr_mul;
            if (dec_multich_pcm_data->buf) {
                dec_multich_pcm_data->data_len = fragment_frames * bytes_per_multich_pcm_frame * multich_pcm_sr_mul;
            }
            if (is_dtsx_spdif_pcm_fragment_out) {
                spdif_pcm_data->data_len = fragment_frames * bytes_per_spdif_pcm_frame * spdif_pcm_sr_mul;
            }
            aml_dec->fragment_left_size -= fragment_frames * pcm_sr_mul;
        } else {
            dec_pcm_data->data_len = aml_dec->fragment_left_size * bytes_per_pcm_frame;
            dec_raw_data->data_len = aml_dec->fragment_left_size * bytes_per_raw_frame * raw_sr_mul;
            if (dec_multich_pcm_data->buf) {
                dec_multich_pcm_data->data_len = aml_dec->fragment_left_size * bytes_per_multich_pcm_frame * multich_pcm_sr_mul;
            }
            if (is_dtsx_spdif_pcm_fragment_out) {
                spdif_pcm_data->data_len = aml_dec->fragment_left_size * bytes_per_spdif_pcm_frame * spdif_pcm_sr_mul;
            }
            aml_dec->fragment_left_size = 0;
        }
        *used_bytes = 0;
        return 0;
    }

    dec_pcm_data->data_len = 0;
    dec_raw_data->data_len = 0;
    dec_multich_pcm_data->data_len = 0;
    raw_in_data->data_len = 0;
    spdif_pcm_data->data_len = 0;

    if (dec_fun->f_process) {
        ret = dec_fun->f_process(aml_dec, buffer, bytes);
    } else {
        ALOGE("[%s:%d] f_process is null", __func__, __LINE__);
        return -1;
    }

    if (get_audio_info_enable(DUMP_AUDIO_INFO_DECODE)) {
        aml_dec_info_t dec_info = {0};
        get_audio_decoder_info(dec_info, aml_dec);
    }
    /*Before decoding the first frame, the sample rate is 0 and the coefficients need to be recalculated*/
    if (pcm_sr_mul == 0 || raw_sr_mul == 0) {
        pcm_sr_mul = dec_pcm_data->data_sr / OUTPUT_ALSA_SAMPLERATE;
        raw_sr_mul = dec_raw_data->data_sr / OUTPUT_ALSA_SAMPLERATE;
        multich_pcm_sr_mul = dec_multich_pcm_data->data_sr / OUTPUT_ALSA_SAMPLERATE;
        spdif_pcm_sr_mul = spdif_pcm_data->data_sr / OUTPUT_ALSA_SAMPLERATE;
    }

    bytes_per_pcm_frame = audio_bytes_per_sample(dec_pcm_data->data_format) * dec_pcm_data->data_ch;
    pcm_frames = dec_pcm_data->data_len / bytes_per_pcm_frame;
    bytes_per_raw_frame = audio_bytes_per_sample(AUDIO_FORMAT_PCM_16_BIT) * dec_raw_data->data_ch;
    raw_frames = dec_raw_data->data_len / bytes_per_raw_frame;

    if (dec_multich_pcm_data->buf) {
        bytes_per_multich_pcm_frame = audio_bytes_per_sample(dec_multich_pcm_data->data_format) * dec_multich_pcm_data->data_ch;
        multich_pcm_frames = dec_multich_pcm_data->data_len / bytes_per_multich_pcm_frame;
    }
    if (is_dtsx_spdif_pcm_fragment_out) {
        bytes_per_spdif_pcm_frame = audio_bytes_per_sample(spdif_pcm_data->data_format) * spdif_pcm_data->data_ch;
        spdif_pcm_frames = spdif_pcm_data->data_len / bytes_per_spdif_pcm_frame;
    }
    AM_LOGV("pcm_frames:%zu pcm_len:%d raw_frames:%zu raw_len:%d multich_frames:%zu, multich_pcm_len:%d, spdif_pcm_frames:%zu spdif_pcm_len:%d",
        pcm_frames, dec_pcm_data->data_len, raw_frames, dec_raw_data->data_len, multich_pcm_frames , dec_multich_pcm_data->data_len, spdif_pcm_frames, spdif_pcm_data->data_len);

    /*one decoded frame length is too big, we need separate it*/
    if ((pcm_frames >= AML_DEC_MAX_FRAMES) &&
        (dec_raw_data->data_format == AUDIO_FORMAT_IEC61937) &&
        (pcm_frames * dec_raw_data->data_sr == raw_frames * dec_pcm_data->data_sr)) {
        fragment_frames = AML_DEC_FRAGMENT_FRAMES;
        aml_dec->fragment_left_size = pcm_frames - fragment_frames * pcm_sr_mul;
        dec_pcm_data->data_len = fragment_frames * bytes_per_pcm_frame * pcm_sr_mul;
        dec_raw_data->data_len = fragment_frames * bytes_per_raw_frame * raw_sr_mul;
        if (dec_multich_pcm_data->buf) {
            dec_multich_pcm_data->data_len = fragment_frames * bytes_per_multich_pcm_frame * multich_pcm_sr_mul;
        }
        if (is_dtsx_spdif_pcm_fragment_out) {
            spdif_pcm_data->data_len = fragment_frames * bytes_per_spdif_pcm_frame * spdif_pcm_sr_mul;
        }
    }

    if (ret >= 0 ) {
      *used_bytes = ret;
       return AML_DEC_RETURN_TYPE_OK;
    } else {
       *used_bytes = bytes;
       return ret;
    }

}

void aml_decoder_calc_coefficient(unsigned char ad_fade,float * mix_coefficient,float * ad_coefficient)
{
            #define MAIN_MIXER_VAL (0.8709635900f)
            #define AD_MIXER_VAL (0.4897788194f)
            float mixing_coefficient = MAIN_MIXER_VAL;
            float ad_mixing_coefficient = AD_MIXER_VAL;
            if (ad_fade == 0)
            {
                //mixing_coefficient = 1.0f;
                //ad_mixing_coefficient = 1.0f;
            }
            else if (ad_fade == 0xFF)
            {
                mixing_coefficient = 0.0f;
                ad_mixing_coefficient = 0.0f;
            }
            else if ((ad_fade > 0) && (ad_fade < 0xff))
            {
                mixing_coefficient = (1.0f-(float)(ad_fade)/256)*MAIN_MIXER_VAL;
                ad_mixing_coefficient = (1.0f-(float)(ad_fade)/256)*AD_MIXER_VAL;
            }
            *mix_coefficient = mixing_coefficient;
            *ad_coefficient = ad_mixing_coefficient;
}

void  aml_decoder_memcpy_by_audio_format(audio_format_t output_format, dec_data_info_t * dec_pcm_data) {

    if (dec_pcm_data->data_len <= 0) {
        ALOGV("invalid data size %d", dec_pcm_data->data_len);
        return;
    }
    if (output_format == AUDIO_FORMAT_PCM_16_BIT) {
        //do nothing
    } else if (output_format == AUDIO_FORMAT_PCM_32_BIT) {
          int samples = dec_pcm_data->data_len / audio_bytes_per_sample(AUDIO_FORMAT_PCM_16_BIT);
          int data_size = samples * audio_bytes_per_sample(output_format);
          if (dec_pcm_data->buf_size < data_size) {
              dec_pcm_data->buf =  aml_audio_realloc(dec_pcm_data->buf, data_size);
              if (!dec_pcm_data->buf) {
                  ALOGE("dec_pcm_data->buf malloc failed size %d", data_size);
                  return;
              }
          }
          //system/media/audio_utils/primitives.c
          /*
          void memcpy_to_i32_from_i16(int32_t *dst, const int16_t *src, size_t count)
         {
             dst += count;
             src += count;
             for (; count > 0; --count) {
                 *--dst = (int32_t)*--src << 16;
             }
          }
          */
          memcpy_by_audio_format(dec_pcm_data->buf, output_format,
             (const void *)dec_pcm_data->buf, AUDIO_FORMAT_PCM_16_BIT,
             samples);
          dec_pcm_data->data_len = data_size;
    }
}

