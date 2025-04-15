/*
 * Copyright (C) 2020 Amlogic Corporation.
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
#define LOG_TAG "audio_mpeg_parser"

#include <stdlib.h>
#include <string.h>
#include <cutils/log.h>
#include "aml_audio_mpegparser.h"
#include "aml_audio_bitsparser.h"
#include "aml_malloc_debug.h"
#ifndef AM_LOGE
#define AM_LOGE(fmt, ...)  ALOGE("[%s:%d] " fmt, __func__, __LINE__, ## __VA_ARGS__)
#endif
#ifndef AM_LOGI
#define AM_LOGI(fmt, ...)  ALOGI("[%s:%d] " fmt, __func__,__LINE__, ##__VA_ARGS__)
#endif

#define MAX_MPEG_FRAME_LENGTH    (8064)
#define DEFAULT_MEPG_FRAME_SIZE  (0)
#define MPEG_FRAME_HEADER_SIZE   (4)      /* bytes */
#define MPEG_SYNCWORD            (0x7FF)  /* 11 bits */

#define FF_ARRAY_ELEMS(a)        (sizeof(a) / sizeof((a)[0]))

static const uint16_t freq_tab[3] = { 44100, 48000, 32000 };

static const uint16_t bitrate_tab[2][3][15] = {
    { {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 },
      {0, 32, 48, 56,  64,  80,  96, 112, 128, 160, 192, 224, 256, 320, 384 },
      {0, 32, 40, 48,  56,  64,  80,  96, 112, 128, 160, 192, 224, 256, 320 } },
    { {0, 32, 48, 56,  64,  80,  96, 112, 128, 144, 160, 176, 192, 224, 256},
      {0,  8, 16, 24,  32,  40,  48,  56,  64,  80,  96, 112, 128, 144, 160},
      {0,  8, 16, 24,  32,  40,  48,  56,  64,  80,  96, 112, 128, 144, 160}
    }
};

enum MPEG_VERSION {
    MPEG_2_5,
    MPEG_UNDEFINED,
    MPEG_2,
    MPEG_1,
};

enum MPEG_MODE {
    STEREO,
    JOINT_STEREO,
    DUAL_CHANNEL,
    MONO_CHANNEL,
};

enum PARSER_STATE {
    PARSER_SYNCING,
    PARSER_SYNCED,
    PARSER_LACK_DATA,
};

struct aml_mpeg_parser {
    void * buf;
    void * reserved_buf;
    int32_t incomplete_flag;
    int32_t buf_size;
    int32_t output_size;
    int32_t buf_remain;
    uint32_t status;
    int32_t framesize;
    struct audio_bit_parser bit_parser;
    struct mpeg_parser_info reserved_info;
};

static int seek_mpeg_sync_word(char *buffer, int size)
{
    int i = -1;
    uint16_t syncword = 0;

    if (size < 2) {
        return -1;
    }

    for (i = 0; i < (size - 1); i++) {
        syncword = ((uint16_t)buffer[i + 0]<<8) + ((uint16_t)buffer[i + 1]);
        if ((syncword >> 5) == MPEG_SYNCWORD) {
            ALOGV("%s line %d return %d", __func__, __LINE__, i);
            return i;
        }
    }

    return -1;
}

static int parser_mpeg_frame_header(struct audio_bit_parser *bit_parser, const unsigned char *frameBuf, int length, struct mpeg_parser_info *mpeg_info)
{
    uint32_t frame_size     = 0;
    uint32_t frame_dur      = 0;
    uint32_t sync_word      = 0;
    uint32_t version_bits   = 0;
    uint32_t layer_bits     = 0;
    uint32_t crc_enable     = false;
    uint32_t bitrate_index  = 0;
    uint32_t sample_rate_index = 0;
    uint32_t padding        = 0;
    uint32_t reserved       = 0;
    uint32_t mode_index     = 0;
    uint32_t mode_ext_index = 0;
    uint32_t copyright      = 0;
    uint32_t original       = 0;
    uint32_t emphasis       = 0;

    enum MPEG_VERSION version = 1;
    int      is_mpeg_2_or_2_5 = 0;
    int      is_mpeg_2_5      = 0;

    if (length < MPEG_FRAME_HEADER_SIZE) {
        AM_LOGE("The data length does not meet requirements.");
        return -1;
    }

    aml_audio_bitparser_init(bit_parser, frameBuf, length);

    sync_word = aml_audio_bitparser_getBits(bit_parser, 11);
    if (sync_word != MPEG_SYNCWORD) {
        AM_LOGE("mpeg syncword 0x%x is wrong.", sync_word);
        return -1;
    }

    version_bits = aml_audio_bitparser_getBits(bit_parser, 2);
    if (version_bits <= 3 && version_bits >= 0) {
        version = version_bits;
        if (MPEG_2 == version || MPEG_2_5 == version) {
            is_mpeg_2_or_2_5 = 1;
        } else {
            is_mpeg_2_or_2_5 = 0;
        }
    } else {
        AM_LOGE("mpeg version bits parser fail.");
        return -1;
    }

    layer_bits = aml_audio_bitparser_getBits(bit_parser, 2);
    if (layer_bits <= 3 && layer_bits >= 0) {
        mpeg_info->layer = 4 - layer_bits;  /* 00-undefined; 01-Layer3; 10-Layer2; 11-Layer1; */
    } else {
        AM_LOGE("mpeg layer bits parser fail.");
        return -1;
    }

    crc_enable = aml_audio_bitparser_getBits(bit_parser, 1);

    bitrate_index = aml_audio_bitparser_getBits(bit_parser, 4);
    if (bitrate_index != 0  && mpeg_info->layer <= 3 && bitrate_index < 15) {
        /* hard code: 4-layer-1
         * layer:     Layer3 -> 1, Layer2 -> 2, Layer3 -> 1;
         * 4-layer:   Layer1 -> 1, Layer2 -> 2, Layer3 -> 3;
         * 4-layer-1: Layer1 -> 0, Layer2 -> 1, Layer3 -> 2;
        */
        mpeg_info->bit_rate = bitrate_tab[is_mpeg_2_or_2_5][mpeg_info->layer-1][bitrate_index];
        mpeg_info->bit_rate *= 1000;
    } else {
        AM_LOGE("bit rate parser fail. is_mpeg_2_or_2_5 %d, layer %d, bitrate_index %d", is_mpeg_2_or_2_5, mpeg_info->layer, bitrate_index);
        return -1;
    }

    sample_rate_index = aml_audio_bitparser_getBits(bit_parser, 2);
    if (sample_rate_index >= FF_ARRAY_ELEMS(freq_tab)) {
        sample_rate_index = 0;
    }
    mpeg_info->sample_rate = freq_tab[sample_rate_index] >> (is_mpeg_2_or_2_5 + is_mpeg_2_5);

    padding = aml_audio_bitparser_getBits(bit_parser, 1);
    frame_size = mpeg_info->bit_rate / 1000;
    switch (mpeg_info->layer) {
    case 1:
        frame_size = (frame_size * 12000) / mpeg_info->sample_rate;
        frame_size = (frame_size + padding) * 4;
        frame_dur  = 384000 / mpeg_info->sample_rate;
        break;
    case 2:
        frame_size = (frame_size * 144000) / mpeg_info->sample_rate;
        frame_size += padding;
        frame_dur  = 1152000 / mpeg_info->sample_rate;
        break;
    default:
    case 3:
        frame_size = (frame_size * 144000) / (mpeg_info->sample_rate << is_mpeg_2_or_2_5);
        frame_size += padding;
        frame_dur  = 1152000 / (mpeg_info->sample_rate << is_mpeg_2_or_2_5);
        break;
    }
    mpeg_info->frame_size = frame_size;
    mpeg_info->frame_dur  = frame_dur;

    reserved = aml_audio_bitparser_getBits(bit_parser, 1);

    mode_index = aml_audio_bitparser_getBits(bit_parser, 2);
    switch (mode_index) {
    case STEREO:
        mpeg_info->mode = STEREO;
        mpeg_info->nb_channels = 2;
        break;
    }
    mode_ext_index = aml_audio_bitparser_getBits(bit_parser, 2);
    copyright = aml_audio_bitparser_getBits(bit_parser, 1);
    original = aml_audio_bitparser_getBits(bit_parser, 1);
    emphasis = aml_audio_bitparser_getBits(bit_parser, 2);

    return 0;
}

int aml_mpeg_parser_open(void **parser_handle)
{
    struct aml_mpeg_parser *phandle = NULL;
    phandle = (struct aml_mpeg_parser *)aml_audio_calloc(1, sizeof(struct aml_mpeg_parser));
    if (NULL == phandle) {
        AM_LOGE("handle error!");
        goto error;
    }

    phandle->buf_size = MAX_MPEG_FRAME_LENGTH;
    phandle->buf      = (unsigned char *)aml_audio_calloc(1, MAX_MPEG_FRAME_LENGTH);
    if (NULL == phandle->buf) {
        AM_LOGE("handle error!");
        aml_audio_free(phandle);
        phandle = NULL;
        goto error;
    }

    phandle->output_size = 0;
    phandle->reserved_buf = (unsigned char *)aml_audio_calloc(1, MAX_MPEG_FRAME_LENGTH);
    if (NULL == phandle->reserved_buf) {
        AM_LOGE("handle error!");
        aml_audio_free(phandle->buf);
        aml_audio_free(phandle);
        phandle = NULL;
        goto error;
    }

    phandle->status     = PARSER_SYNCING;
    phandle->buf_remain = 0;
    phandle->framesize  = 0;
    phandle->output_size = DEFAULT_MEPG_FRAME_SIZE;
    phandle->incomplete_flag = 0;

    *parser_handle = phandle;
    AM_LOGI("exit = %p", phandle);

    return 0;
error:
    *parser_handle = NULL;
    AM_LOGE("error!");
    return -1;
}

int aml_mpeg_parser_close(void *parser_handle)
{
    struct aml_mpeg_parser *phandle = (struct aml_mpeg_parser *)parser_handle;

    if (phandle) {
        if (phandle->buf) {
            aml_audio_free(phandle->buf);
        }
        if (phandle->reserved_buf) {
            aml_audio_free(phandle->reserved_buf);
        }
        aml_audio_free(phandle);
    }

    AM_LOGI("closed!");
    return 0;
}

int aml_mpeg_parser_reset(void *parser_handle)
{
    struct aml_mpeg_parser *phandle = (struct aml_mpeg_parser *)parser_handle;

    if (NULL == phandle) {
        AM_LOGE("parser_handle is NULL!");
        return -1;
    }

    phandle->status     = PARSER_SYNCING;
    phandle->buf_remain = 0;
    phandle->framesize  = 0;

    AM_LOGI("exit.");
    return 0;
}


static int aml_mpeg_parser_process_internal(void *parser_handle, const void *in_buffer, int32_t numBytes,
                                            int32_t *used_size, const void **output_buf, int32_t *out_size,
                                            struct mpeg_parser_info * mpeg_info)

{
    struct aml_mpeg_parser *phandle = (struct aml_mpeg_parser *)parser_handle;
    uint8_t *buffer          = (uint8_t *)in_buffer;
    uint8_t *parser_buf      = NULL;
    size_t remain            = 0;
    int32_t sync_word_offset = -1;
    int32_t buf_left         = 0;
    int32_t buf_offset       = 0;
    int32_t need_size        = 0;
    int32_t ret              = 0;
    int32_t data_valid       = 0;
    int32_t new_buf_size     = 0;
    int32_t loop_cnt         = 0;
    int32_t frame_size       = 0;
    int32_t frame_offset     = 0;

    parser_buf = phandle->buf;
    buf_left   = numBytes;
    memset(mpeg_info, 0, sizeof(struct mpeg_parser_info));

    if (!phandle->incomplete_flag) {
        memcpy(phandle->reserved_buf, parser_buf, phandle->output_size);
    }

    /* we need at least MPEG_FRAME_HEADER_SIZE bytes*/
    if (phandle->buf_remain < MPEG_FRAME_HEADER_SIZE) {
        need_size = MPEG_FRAME_HEADER_SIZE - phandle->buf_remain;
        /*input data is not enough, just copy to internal buf*/
        if (buf_left < need_size) {
            memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, buf_left);
            phandle->buf_remain += buf_left;
            goto error;
        }
        /*make sure the remain buf has MPEG_FRAME_HEADER_SIZE bytes*/
        memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, need_size);
        phandle->buf_remain += need_size;
        buf_offset += need_size;
        buf_left = numBytes - buf_offset;
    }

    if (PARSER_SYNCING == phandle->status) {
        sync_word_offset = -1;
        while (sync_word_offset < 0) {
            /*sync the header, we have at least period bytes*/
            if (phandle->buf_remain < MPEG_FRAME_HEADER_SIZE) {
                AM_LOGE("we should not get here");
                phandle->buf_remain = 0;
                goto error;
            }
            sync_word_offset = seek_mpeg_sync_word((char *)parser_buf, phandle->buf_remain);
            /* if we dont't find the header in period bytes, move the last 1 byte to header */
            if (sync_word_offset < 0) {
                memset(phandle->reserved_buf, 0, phandle->output_size);
                phandle->output_size = 0;
                memmove(parser_buf, parser_buf + phandle->buf_remain - 1, 1);
                phandle->buf_remain = 1;
                need_size = MPEG_FRAME_HEADER_SIZE - phandle->buf_remain;
                /*input data is not enough, just copy to internal buf*/
                if (buf_left < need_size) {
                    memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, buf_left);
                    phandle->buf_remain += buf_left;
                    /*don't find the header, and there is no enough data*/
                    goto error;
                }
                /*make the buf has MPEG_FRAME_HEADER_SIZE bytes*/
                memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, need_size);
                phandle->buf_remain += need_size;
                buf_offset += need_size;
                buf_left = numBytes - buf_offset;
            }
            loop_cnt ++;
        }
        /*got here means we find the sync word*/
        phandle->status = PARSER_SYNCED;

        data_valid = phandle->buf_remain - sync_word_offset;
        /*move the header to the beginning of buf*/
        if (sync_word_offset != 0) {
            memmove(parser_buf, parser_buf + sync_word_offset, data_valid);
        }
        phandle->buf_remain = data_valid;

        need_size = MPEG_FRAME_HEADER_SIZE - data_valid;
        /*get some bytes to make sure it is at least MPEG_FRAME_HEADER_SIZE bytes*/
        if (need_size > 0) {
            /*check if input has enough data*/
            if (buf_left < need_size) {
                memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, buf_left);
                phandle->buf_remain += buf_left;
                goto error;
            }
            /*make sure the remain buf has MPEG_FRAME_HEADER_SIZE bytes*/
            memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, need_size);
            phandle->buf_remain += need_size;
            buf_offset += need_size;
            buf_left = numBytes - buf_offset;
        }
    }

    /*double check here*/
    sync_word_offset = seek_mpeg_sync_word((char *)parser_buf, phandle->buf_remain);
    if (sync_word_offset != 0) {
        AM_LOGE("we can't get here remain=%d, resync mpeg header", phandle->buf_remain);
        phandle->buf_remain = 0;
        phandle->status     = PARSER_SYNCING;
        memset(phandle->reserved_buf, 0, phandle->output_size);
        phandle->output_size = 0;
        goto error;
    }
    /* we got here means we find the mpeg header and
     * it is at the beginning of parser buf and
     * it has at least MPEG_HEADER_SIZE bytes, we can parse it
     */
    ret = parser_mpeg_frame_header(&phandle->bit_parser, parser_buf, phandle->buf_remain, mpeg_info);

     /*check whether the input data has a complete mpeg frame*/
    if (ret != 0 || 0 == mpeg_info->frame_size) {
        AM_LOGE("wrong frame size %d", mpeg_info->frame_size);
        phandle->buf_remain = 0;
        phandle->status     = PARSER_SYNCING;
        memset(phandle->reserved_buf, 0, phandle->output_size);
        phandle->output_size = 0;
        goto error;
    }
    frame_size = mpeg_info->frame_size;
    /*we have a complete payload*/
    if ((phandle->buf_remain + buf_left) >= frame_size) {
        phandle->incomplete_flag = 0;
        need_size = frame_size - phandle->buf_remain;
        if (need_size >= 0) {
            new_buf_size = phandle->buf_remain + need_size;
            if (new_buf_size > phandle->buf_size) {
                void *new_buf = aml_audio_realloc(phandle->buf, new_buf_size);
                if (NULL == new_buf) {
                    AM_LOGE("realloc buffer failed, new buffer size %d.", new_buf_size);
                    phandle->buf_remain = 0;
                    phandle->status     = PARSER_SYNCING;
                    goto error;
                }
                phandle->buf      = new_buf;
                phandle->buf_size = new_buf_size;
                parser_buf        = phandle->buf;
                AM_LOGI("realloc buf = %d", new_buf_size);
            }
            memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, need_size);
            buf_offset += need_size;
            buf_left   =  numBytes - buf_offset;

            *output_buf  = (void *)(phandle->reserved_buf);
            *out_size    = phandle->output_size;
            *used_size   = buf_offset;
            phandle->output_size = frame_size;
            ALOGV("OK framesize =%d used size=%d loop_cnt=%d *out_size=%d", frame_size, buf_offset, loop_cnt, *out_size);
            /*one frame has complete, need find next one*/
            phandle->buf_remain = 0;
            phandle->status     = PARSER_SYNCING;
        } else {
            /*internal buf has more data than framesize, we only need part of it*/
            *output_buf = (void*)(phandle->reserved_buf);
            *out_size   = phandle->output_size;
            phandle->output_size = frame_size;
            /*move need_size bytes back to original buf*/
            *used_size  = buf_offset + need_size;
            ALOGV("wrap frame size=%d used size=%d back size =%d loop_cnt=%d", frame_size, buf_offset, need_size, loop_cnt);
            if (*used_size <= 0) {
                AM_LOGE("%s wrong used size =%d", __func__, *used_size);
                phandle->buf_remain = 0;
                phandle->status = PARSER_SYNCING;
                goto error;
            }
            /*one frame has complete, need find next one*/
            phandle->buf_remain = 0;
            phandle->status = PARSER_SYNCING;
        }
    } else {
        /*check whether the input buf size is big enough*/

        new_buf_size = phandle->buf_remain + buf_left;

        if (new_buf_size > phandle->buf_size) {
            void *new_buf = aml_audio_realloc(phandle->buf, new_buf_size);
            if (NULL == new_buf) {
                AM_LOGE("realloc buffer failed, new buffer size %d.", new_buf_size);
                phandle->buf_remain = 0;
                phandle->status     = PARSER_SYNCING;
                goto error;
            }
            phandle->buf      = new_buf;
            phandle->buf_size = new_buf_size;
            parser_buf        = phandle->buf;
            AM_LOGI("realloc buf = %d", new_buf_size);
        }
        memcpy(parser_buf + phandle->buf_remain, buffer + buf_offset, buf_left);
        phandle->buf_remain += buf_left;
        phandle->status      = PARSER_LACK_DATA;
        goto error;
    }

    return 0;
error:
    *output_buf = NULL;
    *out_size   = 0;
    *used_size  = numBytes;
    phandle->incomplete_flag = 1;
    return 0;
}

int aml_mpeg_parser_process(void *parser_handle, void *in_buffer, int32_t numBytes, int32_t *used_size, const void **output_buf, int32_t *out_size, struct mpeg_parser_info * mpeg_info)
{
    struct aml_mpeg_parser *phandle = (struct aml_mpeg_parser *)parser_handle;
    struct mpeg_parser_info parser_mepg_info = phandle->reserved_info;
    int32_t internal_used_size = 0;
    *used_size = 0;
    int ret = -1;
    char *data_buffer = (char *)in_buffer;

    if (NULL == phandle || NULL == mpeg_info) {
        AM_LOGE("phandle or mpeg_info is NULL!, phandle: %p, mpeg_info: %p", phandle, mpeg_info);
        goto error;
    }

    do {
        *mpeg_info = parser_mepg_info;
        ret = aml_mpeg_parser_process_internal(phandle, (void *)data_buffer, numBytes, &internal_used_size, output_buf, out_size, &phandle->reserved_info);

        data_buffer += internal_used_size;
        numBytes -= internal_used_size;
        *used_size += internal_used_size;
        parser_mepg_info = phandle->reserved_info;
    } while ((0 == *out_size) && (0 == phandle->incomplete_flag) && (numBytes >= 0));

    return ret;

error:
    *output_buf = NULL;
    *out_size   = 0;
    *used_size  = numBytes;
    return 0;
}
