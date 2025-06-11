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

#define LOG_TAG "audio_hw_utils_parserdts"
// #define LOG_NDEBUG 0


#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <cutils/log.h>
#include <aml_dump_debug.h>

#include "aml_audio_dtsparser.h"
#include "aml_malloc_debug.h"
#include "aml_ringbuffer.h"


#define MAX_DTS_FRAME_LENGTH    (32768)
#define IEC61937_HEADER_LENGTH  (8)
#define DTS_SYNCWORD_LENGTH     (4)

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

#define AML_DTSX_FTOC_SYNC(__cur_syncword) \
(__cur_syncword == AML_DTSX_SYNCWORD_STANDALONE_METADATA || __cur_syncword == AML_DTSX_SYNCWORD_STANDALONE_METADATA_M\
|| __cur_syncword == AML_DTSX_SYNCWORD_FTOC_NONSYNC || __cur_syncword == AML_DTSX_SYNCWORD_FTOC_NONSYNC_M)

#define AML_DTSX_FTOC_SYNC_M(__cur_syncword) \
(__cur_syncword == AML_DTSX_SYNCWORD_STANDALONE_METADATA_M || __cur_syncword == AML_DTSX_SYNCWORD_FTOC_NONSYNC_M)

struct aml_dts_parser {
    unsigned char * buf;
    int32_t remain_size;
    int32_t data_size;
    int32_t buf_size;
    unsigned char * frame_buf;
    bool is_sub_parser;
    bool is_hwsyncflag;
};

static int dtsx_syncword_scan(unsigned char *read_pointer, unsigned int *pTemp0)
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

static int dtsx_frame_scan(void *parser_handle)
{
    struct aml_dts_parser *phandle = (struct aml_dts_parser *)parser_handle;
    int frame_size = 0;
    int unuse_size = 0;
    unsigned char *read_pointer = NULL;
    read_pointer = phandle->buf;
    unsigned char *buf = (unsigned char *)phandle->buf;
    unuse_size = phandle->remain_size;

    ALOGV("%s remain :%d, unuse_size:%d", __func__, phandle->remain_size, unuse_size);
    {
        unsigned int syncword = 0;
        unsigned int check_size = 0;
        int tmp_syncword_pos = -1;
        int first_sync_word_pos = 0;
        unsigned int first_sync_word = 0;
        while ((frame_size <= 0) && (unuse_size >= DTS_SYNCWORD_LENGTH)) {
            if (dtsx_syncword_scan(read_pointer, &syncword)) {
                tmp_syncword_pos = read_pointer - buf;
                if (!first_sync_word) {
                    first_sync_word_pos = tmp_syncword_pos;
                    first_sync_word = syncword;
                    ALOGV("%s first syncword :0x%x, syncword_pos:%d", __func__, syncword, tmp_syncword_pos);
                } else {
                    if ((syncword == first_sync_word) ||
                        (AML_DTSX_FTOC_SYNC(syncword) && AML_DTSX_FTOC_SYNC(first_sync_word))) {
                        if (tmp_syncword_pos >= first_sync_word_pos) {
                            frame_size = tmp_syncword_pos - first_sync_word_pos;
                        }
                    }
                }
                ALOGV("%s second syncword :0x%x, syncword_pos:%d", __func__,syncword, tmp_syncword_pos);
            }

            unuse_size--;
            read_pointer++;
            check_size++;
        }

        ALOGV("%s syncword_pos:%d, read_pointer:%p, check_size:%d", __func__,
            tmp_syncword_pos, read_pointer, check_size);

        if (frame_size <= 0) {//only one syncword or non syncword，we need store the data
            phandle->data_size = phandle->remain_size;
            ALOGI("%s: not found the syncword, store those data:%d", __func__, phandle->data_size);
        } else {
            phandle->remain_size -= first_sync_word_pos;
        }
    }
    ALOGV("%s remain size:%d, frame size:%d", __func__, phandle->remain_size, frame_size);

    return frame_size;
}


int aml_dts_parser_open(void **pparser_handle, void *pParserConfig)
{
    struct aml_dts_parser *aml_parser_handle = NULL;
    parser_config_t *pConfig = (parser_config_t *)pParserConfig;
    //struct aml_stream_out *aml_out = (struct aml_stream_out *) pConfig->pAmlStream;
    aml_parser_handle = (struct aml_dts_parser *)aml_audio_calloc(1, sizeof(struct aml_dts_parser));
    if (aml_parser_handle == NULL) {
        AM_LOGE("%s handle error", __func__);
        goto error;
    }

    aml_parser_handle->buf  = aml_audio_calloc(1, MAX_DTS_FRAME_LENGTH);
    aml_parser_handle->buf_size = MAX_DTS_FRAME_LENGTH;
    if (aml_parser_handle->buf == NULL) {
        AM_LOGE("%s frame buffer error", __func__);
        aml_audio_free(aml_parser_handle);
        aml_parser_handle = NULL;
        goto error;
    }
    aml_parser_handle->frame_buf  = aml_audio_calloc(1, MAX_DTS_FRAME_LENGTH);
    if (aml_parser_handle->frame_buf == NULL) {
        AM_LOGE("%s frame buffer error", __func__);
        aml_audio_free(aml_parser_handle);
        aml_parser_handle = NULL;
        goto error;
    }
    aml_parser_handle->remain_size = 0;
    if (pConfig) {
        aml_parser_handle->is_sub_parser = pConfig->isSubParser;
        aml_parser_handle ->is_hwsyncflag = pConfig->isHwsyncFlag;
    }
    *pparser_handle = aml_parser_handle;
    AM_LOGI("%s exit =%p, is_hwsyncflag = %d", __func__, aml_parser_handle, aml_parser_handle ->is_hwsyncflag);
    return 0;

error:
    if (aml_parser_handle) {
        if (aml_parser_handle->buf) {
            aml_audio_free(aml_parser_handle->buf);
            aml_parser_handle->buf = NULL;
        }
        if (aml_parser_handle->frame_buf) {
            aml_audio_free(aml_parser_handle->frame_buf);
            aml_parser_handle->frame_buf = NULL;
        }
        aml_audio_free(aml_parser_handle);
        aml_parser_handle = NULL;
        *pparser_handle = NULL;
    }
    AM_LOGE("%s error", __func__);
    return -1;
}
int aml_dts_parser_close(void *parser_handle)
{
    struct aml_dts_parser *aml_parser_handle = (struct aml_dts_parser *)parser_handle;

    if (aml_parser_handle) {
        if (aml_parser_handle->buf) {
            aml_audio_free(aml_parser_handle->buf);
            aml_parser_handle->buf = NULL;
        }
        if (aml_parser_handle->frame_buf) {
            aml_audio_free(aml_parser_handle->frame_buf);
            aml_parser_handle->frame_buf = NULL;
        }
        aml_audio_free(aml_parser_handle);
        aml_parser_handle = NULL;
    }
    AM_LOGI("%s exit", __func__);
    return 0;
}

int aml_dts_parser_reset(void *parser_handle)
{
    struct aml_dts_parser *aml_parser_handle = (struct aml_dts_parser *)parser_handle;

    if (aml_parser_handle) {
        aml_parser_handle->remain_size = 0;
    }
    AM_LOGI("%s exit", __func__);
    return 0;
}

int aml_dts_parser_flush(void *parser_handle)
{
    struct aml_dts_parser *aml_parser_handle = (struct aml_dts_parser *)parser_handle;

    //use reset to complete flush action.
    aml_dts_parser_reset(parser_handle);
    ALOGI("%s exit", __func__);
    return 0;
}

int aml_dts_parser_process(void *parser_handle, const void *in_buffer, int32_t numBytes, int32_t *used_size, void **output_buf, int32_t *out_size, struct dts_parser_info *dts_info)
{
    struct aml_dts_parser *aml_parser_handle = (struct aml_dts_parser *)parser_handle;
    if (aml_parser_handle->is_hwsyncflag) {
         if (numBytes > aml_parser_handle->buf_size) {
            aml_parser_handle->buf = aml_audio_realloc(aml_parser_handle->buf, numBytes);
            if (aml_parser_handle->buf == NULL) {
                AM_LOGE("%s realloc buf failed =%d", __func__, numBytes);
                goto error;
            }
        }
        *output_buf = aml_parser_handle->buf;
        memcpy(*output_buf, in_buffer, numBytes);
        *out_size = numBytes;
        *used_size = numBytes;
        return 0;
    }

    int frame_size = 0;
    uint8_t * buffer = (uint8_t *)in_buffer;
    uint8_t * parser_buf = NULL;
    uint8_t * frame_buf = (uint8_t *)aml_parser_handle->frame_buf;

    if (numBytes > 0) {
        if (aml_parser_handle->data_size + numBytes > aml_parser_handle->buf_size) {
            aml_parser_handle->buf = aml_audio_realloc(aml_parser_handle->buf, aml_parser_handle->data_size + numBytes);
            aml_parser_handle->buf_size = aml_parser_handle->data_size + numBytes;
        }
        parser_buf = (uint8_t *)aml_parser_handle->buf;
        memcpy(parser_buf + aml_parser_handle->data_size, buffer, numBytes);
        aml_parser_handle->remain_size = aml_parser_handle->data_size + numBytes;
    }

    ALOGV("[%s:%d] remain:%d input data size:%d" , __func__, __LINE__, aml_parser_handle->remain_size, numBytes);

    frame_size = dtsx_frame_scan(aml_parser_handle);
    if (frame_size > 0) {
        memcpy(frame_buf, parser_buf + (numBytes + aml_parser_handle->data_size - aml_parser_handle->remain_size), frame_size);
        if (aml_parser_handle->data_size == 0) {
            *used_size = (numBytes - aml_parser_handle->remain_size) + frame_size;
            aml_parser_handle->data_size = 0;
        } else {
            if (frame_size > aml_parser_handle->data_size) {
                *used_size = frame_size - aml_parser_handle->data_size;
                aml_parser_handle->data_size = 0;
            } else {//data_size:7ffe8001---7ffe80
                *used_size = 0;
                aml_parser_handle->data_size -= frame_size;
            }
        }
        *out_size = frame_size;
        *output_buf = (void *)frame_buf;
    } else {
        ALOGE("%s %d dtsx_frame_scan fail, data_size = %d",__func__, __LINE__, aml_parser_handle->data_size);
        goto error;
    }

    return 0;
error:
    *output_buf = NULL;
    *out_size   = 0;
    *used_size = numBytes;
    return 0;

}

int dts_parsing_data_process(void *phandle, const void *inABuffer, void *outABuffer, void *parser_callback)
{
    aml_audio_buffer_t *audioBuffer = (aml_audio_buffer_t *)inABuffer;
    const void *inBuffer = audioBuffer->pData;
    size_t inBytes = audioBuffer->size;
    aml_audio_buffer_t *outAudioBuffer = (aml_audio_buffer_t *)outABuffer;
    int retValue = 0;
    struct dts_parser_info dts_info = { 0 };
    void *outBuffer = NULL;
    int32_t outBytes = 0;
    int32_t leftBytes = inBytes;
    int32_t usedBytes = 0, totalUsedBytes = 0;
    int32_t inSize = (int32_t)inBytes;
    char *inBuf = (char *)inBuffer;
    struct aml_dts_parser *pParserHanle = (struct aml_dts_parser *)phandle;
    bool is_sub_parser = pParserHanle->is_sub_parser;

    do {
        aml_dts_parser_process(phandle, inBuf, inSize, &usedBytes, &outBuffer, &outBytes, &dts_info);
        totalUsedBytes += usedBytes;
        if (leftBytes >= usedBytes) {
            leftBytes -= usedBytes;
            inSize = leftBytes;
        }
        inBuf = inBuf + usedBytes;

        if (parser_callback && outBuffer && outBytes > 0) {
            aml_parser_data_callback_t *pCallback = (aml_parser_data_callback_t *)parser_callback;
            Func_Write_CallBack __callback = pCallback->callback;
            outAudioBuffer->pData = outBuffer;
            outAudioBuffer->size = outBytes;
            outAudioBuffer->apts = audioBuffer->apts;
            memcpy(&outAudioBuffer->bufFormat, &audioBuffer->bufFormat, sizeof(buffer_data_format_t));

            retValue = (*__callback)(pCallback->common.pAmlParser, outAudioBuffer, phandle);
        }
        AM_LOGV(" is_sub_parser:%d, phandle:%p inBuf:%p inSize(leftBytes):%d %d,  used_bytes:%d totalUsedBytes:%d outBuffer:%p out_frame_size:%d  dts_info.frame_size:%d",
            is_sub_parser, phandle, inBuf, inSize, leftBytes, usedBytes, totalUsedBytes, outBuffer, outBytes, dts_info.frame_size);

        /*if it is sub parser, shouldn't break directly.
         *one hwsync packet maybe contains multi data frames,
         *so it should loop parse all frames.
         */
        if (!is_sub_parser) {
            retValue = usedBytes;
            break;
        }
    } while (inSize > 0);

    return retValue;
}

aml_parser_func_t *get_dts_parser_func_handle(void)
{
    aml_parser_func_t *amlParserFunc = NULL;

    amlParserFunc = (struct aml_parser_func *)aml_audio_calloc(1, sizeof(struct aml_parser_func));
    if (amlParserFunc) {
        amlParserFunc->f_init       = aml_dts_parser_open;
        amlParserFunc->f_deinit     = aml_dts_parser_close;
        amlParserFunc->f_process    = dts_parsing_data_process;
        amlParserFunc->f_reset      = aml_dts_parser_reset;
        amlParserFunc->f_flush      = aml_dts_parser_flush;
    } else {
        AM_LOGE(" calloc amlParserFunc:%p failed", amlParserFunc);
        amlParserFunc = NULL;
    }

    return amlParserFunc;
}

