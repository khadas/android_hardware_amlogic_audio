/*
 * Copyright (C) 2025 Amlogic Corporation.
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

#define LOG_TAG "aml_audio_iamf_dec"
#define LOG_NDEBUG 0
//adb shell setprop log.tag.aml_audio_iamf_dec V
#include <inttypes.h>
#include <stdint.h>
#include <dlfcn.h>
#include "aml_dec_api.h"
#include "aml_malloc_debug.h"


#define IAMF_LIB_PATH "/vendor/lib/libiamf-ahal.so" //Linux Platform so is in /usr/lib/
#define IAMF_LIB_PATH1 "/vendor/lib64/libiamf-ahal.so"
#define IAMF_BLOCK_SIZE (960 * 6 * 2 * 16)

/**********START*********copy from aml_decoder.c @iamf lib ***********************/
#define SOUND_SYSTEM_BINAURAL 0xf
/*typedef enum IAMF_SoundSystem {
  SOUND_SYSTEM_INVALID = -1,
  SOUND_SYSTEM_A,        // 0+2+0, 0
  SOUND_SYSTEM_B,        // 0+5+0, 1
  SOUND_SYSTEM_C,        // 2+5+0, 1
  SOUND_SYSTEM_D,        // 4+5+0, 1
  SOUND_SYSTEM_E,        // 4+5+1, 1
  SOUND_SYSTEM_F,        // 3+7+0, 2
  SOUND_SYSTEM_G,        // 4+9+0, 1
  SOUND_SYSTEM_H,        // 9+10+3, 2
  SOUND_SYSTEM_I,        // 0+7+0, 1
  SOUND_SYSTEM_J,        // 4+7+0, 1
  SOUND_SYSTEM_EXT_712,  // 2+7+0, 1
  SOUND_SYSTEM_EXT_312,  // 2+3+0, 1
  SOUND_SYSTEM_MONO,     // 0+1+0, 0
  SOUND_SYSTEM_EXT_916,  // 6+9+0, 1
  SOUND_SYSTEM_END
} IAMF_SoundSystem;*/


//Error codes.
enum {
  AML_IAMF_OK = 0,
  AML_IAMF_ERR_BAD_ARG = -1,
  AML_IAMF_ERR_BUFFER_TOO_SMALL = -2,
  AML_IAMF_ERR_INTERNAL = -3,
  AML_IAMF_ERR_INVALID_PACKET = -4,
  AML_IAMF_ERR_INVALID_STATE = -5,
  AML_IAMF_ERR_UNIMPLEMENTED = -6,
  AML_IAMF_ERR_ALLOC_FAIL = -7,
};

typedef struct _aml_iamf_sound_system {
    int sound_system; //0xf for Binaural
    int channel_count;
} aml_iamf_sound_system;

typedef struct _aml_iamf_pts {
    int64_t pts; //0xf for Binaural
    uint32_t time_base;
}aml_iamf_pts;

typedef struct _aml_iamf_configure {
    const uint8_t *data;
    uint32_t size;
    uint32_t rsize;
} aml_iamf_configure;

typedef struct _aml_iamf_streaminfo {
  uint32_t max_frame_size;
} aml_iamf_streaminfo;

typedef enum _aml_iamf_config_type {
    IAMF_PEAK_LIMITER_GET_THRESHOLD = 0,
    IAMF_GET_CHANNEL_COUNT,
    IAMF_GET_STREAM_INFO,
    IAMF_PEAK_LIMITER_SET_THRESHOLD,
    IAMF_PEAK_LIMITER_ENABLE,
    IAMF_SET_NORMALIZATION_LOUNDNESS,
    IAMF_SET_BIT_DEPTH,
    IAMF_SET_SAMPLE_RATE,
    IAMF_SET_SOUND_SYSTEM,
    IAMF_SET_PTS,
    IAMF_SET_MIX_PRESENTATION_ID,
    IAMF_DECODER_CONFIGURE,
} iamf_config_type;
/************END*********copy from aml_decoder.c @iamf lib ************************/


typedef struct _iamf_operations {
    void * (*init)(void);
    int (*decode)(void *, const uint8_t *, int32_t, uint32_t *, void *);
    int (*release)(void *);
    int (*config)(void *, int, void *);
}iamf_operations;

typedef struct _aml_iamf_dec {
    aml_dec_t  aml_dec;
    aml_iamf_config_t config;
    void * handle;
    iamf_operations iamf_op;
    int decoder_state;
    unsigned int limiter_enable;
    float limiter_threshold;
    float loudness;
    uint32_t bit_depth;
    uint32_t out_rate;
    aml_iamf_pts start_pts;
    aml_iamf_sound_system sound_system;
    uint64_t mix_presentation_id;
    aml_iamf_streaminfo iamf_info;
    aml_dec_stream_info_t stream_info;
    void *pdecoder;
    unsigned long total_raw_size;
    unsigned long total_pcm_size;
    unsigned long total_time;
    uint64_t remain_data_pts; //unit 90k;
    int remain_size;
    unsigned char input_data[IAMF_BLOCK_SIZE];
}aml_iamf_dec;

static int unload_iamf_decoder_lib(aml_iamf_dec *dec)
{
    iamf_operations *iamf_op = &dec->iamf_op;
    if (iamf_op != NULL ) {
        iamf_op->init = NULL;
        iamf_op->decode = NULL;
        iamf_op->release = NULL;
        iamf_op->config = NULL;
    }

    if (dec->pdecoder!= NULL) {
        dlclose(dec->pdecoder);
        dec->pdecoder = NULL;
    }
    return 0;
}

static int load_iamf_decoder_lib(aml_iamf_dec *dec)
{
    iamf_operations *iamf_op = &dec->iamf_op;

    AM_LOGI("--IN---");
    dec->pdecoder = dlopen(IAMF_LIB_PATH, RTLD_NOW);
    if (!dec->pdecoder) {
        AM_LOGE("cant find decoder lib, %s", dlerror());
        dec->pdecoder = dlopen(IAMF_LIB_PATH1, RTLD_NOW);
        if (!dec->pdecoder) {
            AM_LOGE("cant find decoder lib, %s",dlerror());
            return -1;
        }
    }

    iamf_op->init = (void * (*) (void)) dlsym(dec->pdecoder, "audio_dec_init");
    if (iamf_op->init == NULL) {
        AM_LOGE("cant find decoder lib, %s", dlerror());
        return -1;
    }

    iamf_op->decode = (int (*)(void *, const uint8_t *, int32_t, uint32_t *, void *))
                          dlsym(dec->pdecoder, "audio_dec_decode");
    if (iamf_op->decode  == NULL) {
        AM_LOGE("cant find decoder lib, %s", dlerror());
        return -1 ;
    }

    iamf_op->release = (int (*)(void *)) dlsym(dec->pdecoder, "audio_dec_release");
    if (iamf_op->release== NULL) {
        AM_LOGE("cant find decoder lib, %s", dlerror());
        return -1;
    }

    iamf_op->config = (int (*)(void *, int, void *)) dlsym(dec->pdecoder, "audio_dec_config");
    if (iamf_op->config == NULL) {
        AM_LOGE("cant find decoder lib, %s", dlerror());
        return -1;
    }
    AM_LOGI("--OUT---");
    return 0;
}

static int iamf_decoder_config_internal(aml_iamf_dec *dec, iamf_config_type type, void * config)
{
    return dec->iamf_op.config(dec->handle, type, (void *)config);
}

static int iamf_decoder_init(aml_dec_t **ppaml_dec, aml_dec_config_t * dec_config)
{
    aml_iamf_dec * iamf_dec;
    aml_dec_t  *aml_dec = NULL;
    aml_iamf_config_t *config = NULL;
    dec_data_info_t *dec_data = NULL;

    if (dec_config == NULL || ppaml_dec == NULL) {
        AM_LOGE("config or dec is NULL!");
        return -1;
    }

    config = &dec_config->iamf_config;

    iamf_dec = aml_audio_calloc(1, sizeof(aml_iamf_dec));
    if (iamf_dec == NULL) {
        AM_LOGE("malloc failed!");
        return -1;
    }

    aml_dec = &iamf_dec->aml_dec;
    memcpy(&iamf_dec->config, config, sizeof(aml_iamf_config_t));
    AM_LOGI("format=%#x samplerate =%d ch=%d", config->format, config->samplerate, config->channel);

    if (load_iamf_decoder_lib(iamf_dec) != 0) {
        AM_LOGE("iamf decoder load lib failed!");
        goto exit;
    }

    iamf_dec->handle = iamf_dec->iamf_op.init();
    if (iamf_dec->handle == NULL) {
        AM_LOGE("iamf decoder init failed !");
        goto exit;
    }

    iamf_dec->limiter_enable = 1;
    iamf_decoder_config_internal(iamf_dec, IAMF_PEAK_LIMITER_GET_THRESHOLD, (void *) &iamf_dec->limiter_threshold);
    AM_LOGI("The default threshold of limiter: %f db", iamf_dec->limiter_threshold);
    iamf_dec->loudness = 0.0f;
    iamf_dec->bit_depth = 16;
    iamf_dec->mix_presentation_id = UINT64_MAX;
    iamf_decoder_config_internal(iamf_dec, IAMF_SET_BIT_DEPTH, (void *) &iamf_dec->bit_depth);
    iamf_dec->out_rate = 48000;
    iamf_dec->sound_system.sound_system = 0; //SOUND_SYSTEM_A
    iamf_decoder_config_internal(iamf_dec, IAMF_SET_SOUND_SYSTEM, (void *) &iamf_dec->sound_system);
    iamf_decoder_config_internal(iamf_dec, IAMF_GET_CHANNEL_COUNT, (void *) &iamf_dec->sound_system);
    const char *letter[] = {"A",       "B",       "C",    "D",      "E",
                            "F",       "G",       "H",    "I",      "J",
                            "EXT 712", "EXT 312", "MONO", "EXT 916"};

    AM_LOGI("Sound system %s has %d channels", letter[iamf_dec->sound_system.sound_system], iamf_dec->sound_system.channel_count);

    iamf_dec->decoder_state = 0;
    *ppaml_dec = (aml_dec_t *) iamf_dec;

    return 0;

exit:
    if (iamf_dec) {
        unload_iamf_decoder_lib(iamf_dec);
        aml_audio_free(iamf_dec);
    }
    *ppaml_dec = NULL;
    AM_LOGE("failed!");
    return -1;
}

static int iamf_decoder_release(aml_dec_t * aml_dec)
{
    dec_data_info_t *dec_pcm_data = NULL;
    dec_data_info_t *ad_dec_pcm_data = NULL;
    aml_iamf_dec *iamf_dec = (aml_iamf_dec *)aml_dec;
    iamf_operations *iamf_op = &iamf_dec->iamf_op;
    if (aml_dec != NULL) {
        dec_pcm_data = &aml_dec->dec_pcm_data;
        if (dec_pcm_data->buf) {
            aml_audio_free(dec_pcm_data->buf);
        }
        iamf_op->release((void *)iamf_dec->handle);
        unload_iamf_decoder_lib(iamf_dec);
        aml_audio_free(aml_dec);
    }
    AM_LOGI("%s success", __func__);
    return 0;
}

static int iamf_decoder_process(aml_dec_t * aml_dec, unsigned char* buffer, int bytes)
{
    aml_iamf_dec *iamf_dec = NULL;
    AudioInfo pAudioInfo;

    // const char * buffer = NULL;
    int ret = 0;
    int used_size = 0;
    int remain_size_mark = 0;
    if (aml_dec == NULL) {
        AM_LOGE("aml_dec is NULL!");
        return -1;
    }

    // input_size = abuffer->size;
    // buffer = abuffer->buffer;

    iamf_dec = (aml_iamf_dec *)aml_dec;
    iamf_operations *iamf_op = &iamf_dec->iamf_op;
    dec_data_info_t * dec_pcm_data = &aml_dec->dec_pcm_data;
    memset(&pAudioInfo, 0, sizeof(pAudioInfo));
    dec_pcm_data->data_len = 0;
    remain_size_mark = iamf_dec->remain_size;
    AM_LOGV("--in-- remain_size %d bytes %d", iamf_dec->remain_size, bytes);
    if (bytes > 0) {
        if (iamf_dec->remain_size + bytes > IAMF_BLOCK_SIZE) {
            AM_LOGE("drop data %d!!!", bytes + iamf_dec->remain_size);
            iamf_dec->remain_size = 0;
            return bytes;
        }
        memcpy(iamf_dec->input_data + iamf_dec->remain_size, buffer, bytes);
        iamf_dec->remain_size += bytes;
    }

    if (iamf_dec->decoder_state <= 0) {
        if (!iamf_dec->decoder_state) {
            iamf_dec->start_pts.pts = 0;
            iamf_dec->start_pts.time_base = 90000;
            iamf_decoder_config_internal(iamf_dec, IAMF_SET_PTS, (void *) &iamf_dec->start_pts);
        }
        aml_iamf_configure config;
        config.data = iamf_dec->input_data;
        config.size = iamf_dec->remain_size;
        config.rsize = 0;
        ret = iamf_decoder_config_internal(iamf_dec, IAMF_DECODER_CONFIGURE, (void *) &config);
        AM_LOGI("ret %d, rsize %d", ret, config.rsize);
        if (AML_IAMF_OK == ret) {
            iamf_dec->decoder_state = 1;
            iamf_decoder_config_internal(iamf_dec, IAMF_GET_STREAM_INFO, (void *) &iamf_dec->iamf_info);
            AM_LOGI("configure done!, max_frame_size %d", iamf_dec->iamf_info.max_frame_size);
            if (!dec_pcm_data->buf) {
                dec_pcm_data->buf_size = iamf_dec->bit_depth / 8 * iamf_dec->iamf_info.max_frame_size * iamf_dec->sound_system.channel_count;
                dec_pcm_data->buf = (void *)aml_audio_malloc(dec_pcm_data->buf_size);
                dec_pcm_data->data_ch = iamf_dec->sound_system.channel_count;
                dec_pcm_data->data_sr = iamf_dec->out_rate;
                dec_pcm_data->data_format = AUDIO_FORMAT_PCM_16_BIT;
                if (!dec_pcm_data->buf) {
                    AM_LOGE("malloc size (%d) fail!", dec_pcm_data->buf_size);
                    return bytes;
                }
            }
        } else if (ret != AML_IAMF_ERR_BUFFER_TOO_SMALL) {
            AM_LOGE("errno: %d, fail to configure decoder", ret);
            return bytes;
        } else if (!config.rsize) {
            AM_LOGE("errno: %d, buffer is too small", ret);
            return bytes;
        } else {
            AM_LOGE("errno: %d ", ret);
        }
        used_size += config.rsize;
        iamf_dec->remain_size -= config.rsize;
        if (iamf_dec->remain_size > 0) {
            memmove(iamf_dec->input_data, iamf_dec->input_data + config.rsize, iamf_dec->remain_size);
        }
    }

    AM_LOGV("remain_size %d bytes %d, used_size %d", iamf_dec->remain_size, bytes, used_size);

    if (iamf_dec->decoder_state > 0 && iamf_dec->remain_size > 0) {
        uint32_t rsize = 0;
        int decode_used = 0;
        while (1) {
            rsize = 0;
            ret = iamf_dec->iamf_op.decode(iamf_dec->handle, iamf_dec->input_data + decode_used,
                iamf_dec->remain_size - decode_used, &rsize, dec_pcm_data->buf);

            AM_LOGV("read packet size %d, out samples %d", rsize, ret);
            decode_used += rsize;
            if (ret > 0) {
                dec_pcm_data->data_len =  (iamf_dec->bit_depth / 8) * ret * dec_pcm_data->data_ch;
                // dec_pcm_data->pts = iamf_dec->remain_data_pts;
                break;
            }

            if (ret == AML_IAMF_ERR_INVALID_STATE) {
                iamf_dec->decoder_state = ret;
                AM_LOGE("state change to invalid, need reconfigure!");
            }

            if (ret < 0 || decode_used >= iamf_dec->remain_size || !rsize) {
              break;
            }
        }
        used_size += decode_used;
        iamf_dec->remain_size -= decode_used;
        if (!decode_used) {
            memmove(iamf_dec->input_data, iamf_dec->input_data + decode_used, iamf_dec->remain_size);
            used_size += iamf_dec->remain_size;
        } else {
            iamf_dec->remain_size = 0;
        }
    } else if (used_size) {
        // IAMF_DECODER_CONFIGURE consumes some data, but return AML_IAMF_ERR_BUFFER_TOO_SMALL
        iamf_dec->remain_size = 0;
    }

    if (used_size > remain_size_mark) {
        used_size -= remain_size_mark;
    }

    iamf_dec->total_raw_size += used_size;
    iamf_dec->total_pcm_size += dec_pcm_data->data_len;

    if (dec_pcm_data->data_len && get_debug_value(AML_DUMP_AUDIOHAL_DECODER)) {
        char file_name[128] = { 0 };
        snprintf(file_name, 128, "/data/vendor/audiohal/%p.iamf_output.pcm", iamf_dec);
        aml_dump_audio_bitstreams(file_name, dec_pcm_data->buf, dec_pcm_data->data_len);
    }

    AM_LOGV("--out-- dec %p, pcm len %d, buffer len %d, used_size %d.",
        iamf_dec, dec_pcm_data->data_len, dec_pcm_data->buf_size, used_size);
    return used_size;
}

static int iamf_decoder_getinfo(aml_dec_t *aml_dec, aml_dec_info_type_t info_type, aml_dec_info_t * dec_info)
{
    int ret = -1;
    aml_iamf_dec *dec= (aml_iamf_dec *)aml_dec;

    switch (info_type) {
    case AML_DEC_REMAIN_SIZE:
        //dec_info->remain_size = ddp_dec->remain_size;
        return 0;
    case AML_DEC_STREAM_INFO:
        memset(&dec_info->dec_info, 0x00, sizeof(aml_dec_stream_info_t));
        memcpy(&dec_info->dec_info, &dec->stream_info, sizeof(aml_dec_stream_info_t));
        return 0;
    default:
        break;
    }
    return ret;
}

int iamf_decoder_config(aml_dec_t * aml_dec, aml_dec_config_type_t config_type, aml_dec_config_t * dec_config)
{
    int ret = -1;
    aml_iamf_dec *dec= (aml_iamf_dec *)aml_dec;

    if (dec == NULL ) {
        return ret;
    }

    return 0;
}

static int iamf_decoder_flush(aml_dec_t * aml_dec)
{
    aml_iamf_dec *iamf_dec= (aml_iamf_dec *)aml_dec;
    dec_data_info_t * dec_pcm_data = NULL;
    if (iamf_dec != NULL) {
        iamf_dec->remain_size =0;
        dec_pcm_data = &aml_dec->dec_pcm_data;
        dec_pcm_data->data_len = 0;
    }
    ALOGI("%s success", __func__);
    return 0;
}

aml_dec_func_t *get_iamf_dec_func_handle(void)
{
    aml_dec_func_t *amlDcvFunc = NULL;

    amlDcvFunc = (struct aml_dec_func *)aml_audio_calloc(1, sizeof(struct aml_dec_func));
    if (amlDcvFunc) {
        amlDcvFunc->f_init       = iamf_decoder_init;
        amlDcvFunc->f_release    = iamf_decoder_release;
        amlDcvFunc->f_process    = iamf_decoder_process;
        amlDcvFunc->f_config     = iamf_decoder_config;
        amlDcvFunc->f_info       = iamf_decoder_getinfo;
        amlDcvFunc->f_flush      = iamf_decoder_flush;
    } else {
        AM_LOGE(" calloc amlDcvFunc:%p failed", amlDcvFunc);
        amlDcvFunc = NULL;
    }

    return amlDcvFunc;
}

aml_dec_func_t aml_iamf_func = {
    .f_init                 = iamf_decoder_init,
    .f_release              = iamf_decoder_release,
    .f_process              = iamf_decoder_process,
    .f_config               = iamf_decoder_config,
    .f_info                 = iamf_decoder_getinfo,
    .f_flush                = iamf_decoder_flush,
};