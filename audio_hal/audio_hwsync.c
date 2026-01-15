/*
 * Copyright (C) 2010 Amlogic Corporation.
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



#define LOG_TAG "audio_hw_hal_hwsync"
//#define LOG_NDEBUG 0
#include <errno.h>
#include <pthread.h>
#include <sys/time.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <stdint.h>
#include <inttypes.h>
#include <cutils/log.h>
#include <string.h>
#include <sys/utsname.h>
#include <cutils/properties.h>
#include "audio_hw_utils.h"
#include "audio_hwsync.h"
#include "audio_hw.h"
#include "dolby_lib_api.h"
#include "audio_hwsync_wrap.h"
#include "aml_audio_ms12_sync.h"
#include "aml_audio_timer.h"
#include "audio_hw_ms12.h"
#include "audio_hwsync_wrap.h"

static int aml_audio_get_hwsync_flag()
{
    int debug_flag = 0;
    debug_flag = get_debug_value(AML_DEBUG_AUDIOHAL_HW_SYNC);
    return debug_flag;
}

void* aml_audio_hwsync_create()
{
    audio_hwsync_t *p_hwsync = aml_audio_calloc(1, sizeof(audio_hwsync_t));
    if (!p_hwsync) {
        ALOGE("%s,malloc hwsync failed", __func__);
        return p_hwsync;
    } else {
         ALOGI("%s p_hwsync %p \n", __func__, p_hwsync);
    }

    p_hwsync->first_apts_flag = false;
    p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
    p_hwsync->hw_sync_header_cnt = 0;
    p_hwsync->hw_sync_frame_size = 0;
    p_hwsync->bvariable_frame_size = 0;
    p_hwsync->version_num = 0;
    p_hwsync->wait_video_done = false;
    p_hwsync->play_rate = 0.0f;
    p_hwsync->dtv_dec_offset_base = 0;

    memset(p_hwsync->pts_tab, 0, sizeof(apts_tab_t)*HWSYNC_APTS_NUM);
    pthread_mutex_init(&p_hwsync->lock, NULL);
    p_hwsync->payload_offset = 0;

    p_hwsync->sync_status = SYNC_STATUS_INIT;
    clock_gettime(CLOCK_MONOTONIC, &p_hwsync->last_hwsync_timestamp);
    ALOGI("%s done", __func__);
    return p_hwsync;
}

void aml_audio_hwsync_destroy(audio_hwsync_t *p_hwsync)
{
    ALOGI("%s p_hwsync %p \n", __func__, p_hwsync);
    if (p_hwsync == NULL) {
        return;
    }
    pthread_mutex_destroy(&p_hwsync->lock);
    aml_audio_free(p_hwsync);
    ALOGI("%s done", __func__);
    return;
}

void aml_audio_hwsync_flush(audio_hwsync_t *p_hwsync)
{
    ALOGI("%s p_hwsync %p \n", __func__, p_hwsync);
    if (p_hwsync == NULL) {
        return;
    }

    struct aml_stream_out *out = p_hwsync->aout;
    if (out == NULL) {
        return;
    }
    p_hwsync->first_apts_flag = false;
    p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
    p_hwsync->hw_sync_header_cnt = 0;
    p_hwsync->hw_sync_frame_size = 0;
    p_hwsync->bvariable_frame_size = 0;
    p_hwsync->version_num = 0;
    p_hwsync->wait_video_done = false;
    p_hwsync->play_rate = 0.0f;
    p_hwsync->dtv_dec_offset_base = 0;
    p_hwsync->partial_align_bytes = 1;
    p_hwsync->partial_output_enable = false;
    p_hwsync->hw_sync_out_body_offset = 0;
    p_hwsync->hw_sync_out_last_size = 0;
    if (out && out->hwsync_parser_partial_enable) {
        p_hwsync->partial_output_enable = true;
        p_hwsync->partial_align_bytes = out->hwsync_parser_partial_align_bytes;
    }

    memset(p_hwsync->pts_tab, 0, sizeof(apts_tab_t)*HWSYNC_APTS_NUM);
    p_hwsync->payload_offset = 0;

    p_hwsync->sync_status = SYNC_STATUS_INIT;
    clock_gettime(CLOCK_MONOTONIC, &p_hwsync->last_hwsync_timestamp);
    ALOGI("%s done", __func__);
    return;
}

static inline bool aml_hwsync_support_pcm_partial_pts(audio_hwsync_t *p_hwsync)
{
    struct aml_stream_out *out = NULL;

    if (p_hwsync == NULL || !p_hwsync->partial_output_enable) {
        return false;
    }
    out = p_hwsync->aout;
    if (out == NULL) {
        return false;
    }
    return out->streamType == STREAM_PCM_HWSYNC
        && audio_is_linear_pcm(out->hal_internal_format)
        && out->hal_frame_size > 0
        && out->hal_rate > 0;
}

static uint64_t aml_hwsync_calc_pcm_chunk_pts(audio_hwsync_t *p_hwsync, uint32_t byte_offset)
{
    struct aml_stream_out *out = p_hwsync->aout;
    uint32_t frame_size = out->hal_frame_size;
    uint32_t sample_rate = out->hal_rate;
    uint64_t pts_diff_ms = 0;
    uint64_t base_pts = p_hwsync->last_apts_from_header;

    if (frame_size == 0 || sample_rate == 0) {
        return base_pts;
    }
    pts_diff_ms = ((uint64_t)byte_offset * 1000 / frame_size) / sample_rate;
    return base_pts + pts_diff_ms * 90;
}

static bool aml_hwsync_try_partial_output(audio_hwsync_t *p_hwsync, int buff_total_bytes,
        uint64_t *cur_pts, int *outsize, int pts_found)
{
    bool ret = false;
    int div_num = 0;
    int output_bytes = 0;
    int debug_enable = aml_audio_get_hwsync_flag();

    p_hwsync->hw_sync_out_body_offset += p_hwsync->hw_sync_out_last_size;
    output_bytes = buff_total_bytes - p_hwsync->hw_sync_out_body_offset;

    if (p_hwsync->hw_sync_body_cnt == 0) {
        p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
        p_hwsync->hw_sync_header_cnt = 0;
        *outsize = output_bytes;
        /*
        sometimes the audioflinger burst size is smaller than hwsync payload
        we need use the last found pts when got a complete hwsync payload
        */
        if (!pts_found) {
            *cur_pts = p_hwsync->last_apts_from_header;
        }
        if (aml_hwsync_support_pcm_partial_pts(p_hwsync)) {
            *cur_pts = aml_hwsync_calc_pcm_chunk_pts(p_hwsync, p_hwsync->hw_sync_out_body_offset);
        }
        if (debug_enable) {
            ALOGV("we found the frame total body,yeah\n");
        }
        ret = true;
    } else if (p_hwsync->partial_output_enable) {
        if (output_bytes >= p_hwsync->partial_align_bytes) {
            div_num = output_bytes / p_hwsync->partial_align_bytes;
            output_bytes = div_num * p_hwsync->partial_align_bytes;
            *outsize = output_bytes;
            p_hwsync->hw_sync_out_last_size = output_bytes;
            if (aml_hwsync_support_pcm_partial_pts(p_hwsync)) {
                *cur_pts = aml_hwsync_calc_pcm_chunk_pts(p_hwsync, p_hwsync->hw_sync_out_body_offset);
            } else {
                *cur_pts = ULLONG_MAX;
            }
            ret = true;
        }
    }
    //ALOGI("%s output_bytes %d, offset %d, hw_sync_frame_size %d, ret %d", __func__, output_bytes, p_hwsync->hw_sync_out_body_offset, p_hwsync->hw_sync_frame_size, ret);

    return ret;
}


//return bytes cost from input,
int aml_audio_hwsync_find_frame(audio_hwsync_t *p_hwsync,
        const void *in_buffer, size_t in_bytes, uint64_t *cur_pts, int *outsize)
{
    size_t remain = in_bytes;
    uint8_t *p = (uint8_t *)in_buffer;
    uint64_t time_diff = 0;
    int pts_found = 0;
    if (p_hwsync == NULL || in_buffer == NULL) {
        ALOGE("p_hwsync or in_buffer is NULL");
        return 0;
    }

    size_t  v2_hwsync_header = HW_AVSYNC_HEADER_SIZE_V2;
    int debug_enable = aml_audio_get_hwsync_flag();
    mediasync_wrap_set_debug(debug_enable);

    //ALOGI(" --- out_write %d, cache cnt = %d, body = %d, hw_sync_state = %d", out_frames * frame_size, out->body_align_cnt, out->hw_sync_body_cnt, out->hw_sync_state);
    while (remain > 0) {

        if (p_hwsync->hw_sync_state == HW_SYNC_STATE_HEADER) {
            ALOGV("Add to header buffer [%zu], 0x%x", p_hwsync->hw_sync_header_cnt, *p);
            p_hwsync->hw_sync_header[p_hwsync->hw_sync_header_cnt++] = *p++;
            remain--;
            if (p_hwsync->hw_sync_header_cnt == HW_SYNC_VERSION_SIZE ) {
                if (!hwsync_header_valid(&p_hwsync->hw_sync_header[0])) {
                    ALOGV("!!!!!!hwsync header out of sync! Resync.should not happen????");
                    p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                    memmove(p_hwsync->hw_sync_header, p_hwsync->hw_sync_header + 1, HW_SYNC_VERSION_SIZE - 1);
                    p_hwsync->hw_sync_header_cnt--;
                    continue;
                }
                p_hwsync->version_num = p_hwsync->hw_sync_header[3];
                if (p_hwsync->version_num == 1 || p_hwsync->version_num == 2 || p_hwsync->version_num == 3) {
                } else  {
                    ALOGI("invalid hwsync version num %d",p_hwsync->version_num);
                }
            }
            p_hwsync->hw_sync_out_body_offset = 0;
            p_hwsync->hw_sync_out_last_size = 0;

            if ((p_hwsync->version_num  == 1 && p_hwsync->hw_sync_header_cnt == HW_AVSYNC_HEADER_SIZE_V1 ) ||
                (p_hwsync->version_num  == 2 && p_hwsync->hw_sync_header_cnt == v2_hwsync_header ) ||
                (p_hwsync->version_num  == 3 && p_hwsync->hw_sync_header_cnt == HW_AVSYNC_HEADER_SIZE_V3)) {
                uint64_t pts = 0;
                uint64_t pts_us = 0;

                if (p_hwsync->version_num  == 2 && p_hwsync->hw_sync_header_cnt == HW_AVSYNC_HEADER_SIZE_V2) {
                    v2_hwsync_header = hwsync_header_get_offset(&p_hwsync->hw_sync_header[0]);
                    if (v2_hwsync_header > HW_AVSYNC_MAX_HEADER_SIZE) {
                        ALOGE("buffer overwrite, check the header size %zu \n",v2_hwsync_header);
                        break;
                    }
                    if (v2_hwsync_header > p_hwsync->hw_sync_header_cnt) {
                        ALOGV("need skip more sync header, %zu\n",v2_hwsync_header);
                        continue;
                    }
                } else if ((p_hwsync->version_num  == 3 && p_hwsync->hw_sync_header_cnt == HW_AVSYNC_HEADER_SIZE_V3)) {
                    //2 bytes flags
                    //Timestamp present
                    //Metadata present
                    //Payload present
                    //Payload contains access unit start
                    //Error was encountered in demux or transmission. (MPEG2 transport stream has this)
                    bool timestamp_present = false,metadata_present = false, payload_present = false;
                    p_hwsync->header_flags = hwsync_header_get_flags(&p_hwsync->hw_sync_header[0]);
                    timestamp_present = (p_hwsync->header_flags & HW_AVSYNC_FLAG_TIMESTAMP_PRESENT);
                    metadata_present = (p_hwsync->header_flags & HW_AVSYNC_FLAG_METADATA_PRESENT);
                    payload_present = (p_hwsync->header_flags & HW_AVSYNC_FLAG_PAYLOAD_PRESENT);
                    ALOGV("p_hwsync->version_num %d timestamp_present %d metadata_present %d payload_present %d",
                        p_hwsync->version_num, timestamp_present, metadata_present, payload_present);
                }

                if ((in_bytes - remain) > p_hwsync->hw_sync_header_cnt) {
                    ALOGI("got the frame sync header cost %zu", in_bytes - remain);
                }

                p_hwsync->hw_sync_body_cnt = hwsync_header_get_size(&p_hwsync->hw_sync_header[0]);
                if (p_hwsync->version_num  == 3) {
                    ALOGV("p_hwsync->hw_sync_body_cnt %d",p_hwsync->hw_sync_body_cnt);
                    p_hwsync->hw_sync_body_cnt = p_hwsync->hw_sync_body_cnt - HW_AVSYNC_HEADER_SIZE_V3;
                }
                if (p_hwsync->hw_sync_body_cnt > HWSYNC_MAX_BODY_SIZE) {
                    ALOGE("body max size =%d hw_sync_body_cnt =%d", HWSYNC_MAX_BODY_SIZE, p_hwsync->hw_sync_body_cnt);
                    p_hwsync->hw_sync_body_cnt = HWSYNC_MAX_BODY_SIZE;
                }

                if (p_hwsync->hw_sync_frame_size && p_hwsync->hw_sync_body_cnt) {
                    if (p_hwsync->hw_sync_frame_size != p_hwsync->hw_sync_body_cnt) {
                        p_hwsync->bvariable_frame_size = 1;
                        ALOGV("old frame size=%d new=%d", p_hwsync->hw_sync_frame_size, p_hwsync->hw_sync_body_cnt);
                    }
                }

                if (p_hwsync->version_num  == 3)  {
                   if (p_hwsync->header_flags & HW_AVSYNC_FLAG_METADATA_PRESENT) {
                       p_hwsync->hw_sync_state = HW_SYNC_STATE_METADATA_HEADER;
                   } else if (p_hwsync->header_flags & HW_AVSYNC_FLAG_PAYLOAD_PRESENT) {
                       p_hwsync->hw_sync_state = HW_SYNC_STATE_PAYLOAD;
                   } else {
                       ALOGV("no metadata  no payload");
                       p_hwsync->hw_sync_state = HW_SYNC_STATE_PAYLOAD;
                   }
                } else {
                    p_hwsync->hw_sync_state = HW_SYNC_STATE_PAYLOAD;
                }
                p_hwsync->hw_sync_frame_size = p_hwsync->hw_sync_body_cnt;
                p_hwsync->body_align_cnt = 0; //  alisan zz
                p_hwsync->hw_sync_header_cnt = 0; //8.1
                if (p_hwsync->version_num == 3) {
                     if (!(p_hwsync->header_flags & HW_AVSYNC_FLAG_TIMESTAMP_PRESENT)) {
                        ALOGV("version_3 no timestamp_present");
                     } else {
                        pts = hwsync_header_get_pts_v3(&p_hwsync->hw_sync_header[0]);
                     }
                } else {
                     pts = hwsync_header_get_pts(&p_hwsync->hw_sync_header[0]);
                }
                /* do this covert to avoid pts overflow */
                /*convert ns to us*/
                pts_us = pts / 1000;
                /*convert us to 90k*/
                pts = pts_us * 90 / 1000;
                time_diff = get_pts_gap(pts, p_hwsync->last_apts_from_header) / 90;
                p_hwsync->pts_gap = time_diff;
                {
                    struct timespec current_timestamp;
                    clock_gettime(CLOCK_MONOTONIC, &current_timestamp);
                    int64_t time_diff = calc_time_interval_us(&p_hwsync->last_hwsync_timestamp, &current_timestamp);
                    if (time_diff >= (TIME_DIFF_THRESHOLD * USEC_PER_SEC) ||
                        p_hwsync->pts_gap > 100 ||
                        pts <= p_hwsync->last_apts_from_header) {
                        if (debug_enable)
                            ALOGI("[hwsync:%p]tunnel time_diff[%"PRIu64"]us frame_body_size[%d]bytes pts_info[%"PRIu64" - %"PRIu64"]ms pts_gap[%"PRIu64"]ms", p_hwsync, time_diff, p_hwsync->hw_sync_frame_size, pts / 90, p_hwsync->last_apts_from_header / 90, p_hwsync->pts_gap);
                        p_hwsync->last_hwsync_timestamp = current_timestamp;
                    }
                }
                if (debug_enable) {
                    ALOGI("pts 0x%"PRIx64",frame len %u\n", pts, p_hwsync->hw_sync_body_cnt);
                    ALOGI("last pts 0x%"PRIx64",diff %" PRId64 " ms\n", p_hwsync->last_apts_from_header, time_diff);
                }
                if (p_hwsync->hw_sync_frame_size > HWSYNC_MAX_BODY_SIZE) {
                    ALOGE("hwsync frame body %d bigger than pre-defined size %d, need check !!!!!\n",
                                p_hwsync->hw_sync_frame_size,HWSYNC_MAX_BODY_SIZE);
                    p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                    return 0;
                }

                if (time_diff > 32) {
                    ALOGV("pts  time gap %"PRIx64" ms,last %"PRIx64",cur %"PRIx64"\n", time_diff,
                          p_hwsync->last_apts_from_header, pts);
                }
                p_hwsync->last_apts_from_header = pts;
                *cur_pts = pts;
                pts_found = 1;
                //ALOGI("get header body_cnt = %d, pts = %lld", out->hw_sync_body_cnt, pts);

            }
            continue;
        } else if (p_hwsync->hw_sync_state == HW_SYNC_STATE_PAYLOAD) {

            if (p_hwsync->version_num  == 3) {
                if (p_hwsync->header_flags & HW_AVSYNC_FLAG_PAYLOAD_PRESENT) {
                    if (p_hwsync->hw_sync_payload_header_cnt == HW_AVSYNC_PAYLOAD_HEADER_SIZE) {
                         p_hwsync->hw_sync_payload_unit_size = hwsync_payload_get_size(p_hwsync->hw_sync_payload_header);
                         ALOGV("hw_sync_payload_unit_size %d",p_hwsync->hw_sync_payload_unit_size);
                         if (p_hwsync->hw_sync_payload_unit_size == 0) {
                             ALOGV("!!!!!!hwsync header out of sync! Resync.should not happen????");
                             p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                             continue;
                         } else {
                             ALOGI("metadata_total size %d payload_unit_size %d  hw_sync_frame_size %d",
                                 p_hwsync->hw_sync_metadata_total_size,p_hwsync->hw_sync_payload_unit_size,p_hwsync->hw_sync_frame_size);
                             if (p_hwsync->hw_sync_frame_size - HW_AVSYNC_HEADER_SIZE_V3 == (p_hwsync->hw_sync_metadata_total_size + p_hwsync->hw_sync_payload_unit_size)) {
                                 ALOGV("matched and now to read payload data ");
                             } else {
                                 ALOGV("possible not matched,pls check more !!!");
                             }
                         }
                         p_hwsync->hw_sync_encapsulation_mode = hwsync_payload_get_encapsulation_mode(p_hwsync->hw_sync_payload_header);
                         ALOGV("hw_sync_encapsulation_mode %d ",p_hwsync->hw_sync_encapsulation_mode);
                         p_hwsync->hw_sync_payload_unit_cnt = p_hwsync->hw_sync_payload_unit_size - HW_AVSYNC_PAYLOAD_HEADER_SIZE;
                         if (p_hwsync->hw_sync_encapsulation_mode >  AUDIO_ENCAPSULATION_MODE_HANDLE) {
                             ALOGV("!!!!!!hwsync header out of sync! Resync.should not happen????");
                             p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                             continue;
                         } else {
                             int cpy_bytes = (p_hwsync->hw_sync_payload_unit_cnt < remain) ? p_hwsync->hw_sync_payload_unit_cnt : remain;
                             // process m bytes body with an empty fragment for alignment
                             if (cpy_bytes > 0) {
                                 memcpy(p_hwsync->hw_sync_body_buf + p_hwsync->hw_sync_payload_unit_size - HW_AVSYNC_PAYLOAD_HEADER_SIZE - p_hwsync->hw_sync_payload_unit_cnt, p, cpy_bytes);
                                 p += cpy_bytes;
                                 remain -= cpy_bytes;
                                 p_hwsync->hw_sync_payload_unit_cnt -= cpy_bytes;
                                 if (p_hwsync->hw_sync_payload_unit_cnt == 0) {
                                     p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                                     p_hwsync->hw_sync_header_cnt = 0;
                                     *outsize = p_hwsync->hw_sync_payload_unit_size - HW_AVSYNC_PAYLOAD_HEADER_SIZE;
                                     /*
                                     sometimes the audioflinger burst size is smaller than hwsync payload
                                     we need use the last found pts when got a complete hwsync payload
                                     */
                                     if (!pts_found) {
                                         *cur_pts = p_hwsync->last_apts_from_header;
                                     }
                                     if (debug_enable) {
                                         ALOGV("we found the frame total body,yeah\n");
                                     }
                                     break;//continue;
                                 }
                             }
                         }
                    } else {
                         p_hwsync->hw_sync_payload_header[p_hwsync->hw_sync_payload_header_cnt++] = *p++;
                         remain--;
                         continue;
                    }
                } else {
                    int m = (p_hwsync->hw_sync_body_cnt < remain) ? p_hwsync->hw_sync_body_cnt : remain;
                    if (m  > 0) {
                        p += m;
                        remain -= m;
                        p_hwsync->hw_sync_body_cnt -= m;
                        if (p_hwsync->hw_sync_body_cnt == 0) {
                            p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                            p_hwsync->hw_sync_header_cnt = 0;

                            if (debug_enable) {
                                ALOGV("we found the frame total body,yeah\n");
                            }
                            break;//continue;
                        }
                    }
                }
            } else {
                int m = (p_hwsync->hw_sync_body_cnt < remain) ? p_hwsync->hw_sync_body_cnt : remain;
                p_hwsync->aout->hwsync_parsed_frames_sum += m/p_hwsync->aout->hal_frame_size;
                // process m bytes body with an empty fragment for alignment
                if (m  > 0) {
                    int total_bytes = p_hwsync->hw_sync_frame_size - p_hwsync->hw_sync_body_cnt + m;
                    memcpy(p_hwsync->hw_sync_body_buf + p_hwsync->hw_sync_frame_size - p_hwsync->hw_sync_body_cnt, p, m);
                    p += m;
                    remain -= m;
                    p_hwsync->hw_sync_body_cnt -= m;

                    if (p_hwsync->partial_output_enable) {
                        if (aml_hwsync_try_partial_output(p_hwsync, total_bytes, cur_pts, outsize, pts_found)) {
                            break;
                        }
                    } else {
                        if (p_hwsync->hw_sync_body_cnt == 0) {
                            p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                            p_hwsync->hw_sync_header_cnt = 0;
                            *outsize = p_hwsync->hw_sync_frame_size;
                            /*
                            sometimes the audioflinger burst size is smaller than hwsync payload
                            we need use the last found pts when got a complete hwsync payload
                            */
                            if (!pts_found) {
                                *cur_pts = p_hwsync->last_apts_from_header;
                            }
                            if (debug_enable) {
                                ALOGV("we found the frame total body,yeah\n");
                            }
                            break;//continue;
                        }
                    }
                }
            }
        } else if (p_hwsync->hw_sync_state == HW_SYNC_STATE_METADATA_HEADER) {
            if (p_hwsync->hw_sync_metadata_header_cnt == HW_AVSYNC_METADATA_HEADER_SIZE) {
                p_hwsync->hw_sync_metadata_total_size = hwsync_metadata_get_size(p_hwsync->hw_sync_metadata_header);
                if (p_hwsync->hw_sync_metadata_total_size == 0) {
                    ALOGE("HW_SYNC_STATE_METADATA_HEADER  out of sync! Resync.should not happen????");
                    p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                    continue;
                }
                p_hwsync->hw_sync_metadata_units_cnt = hwsync_metadata_get_units_cnt(p_hwsync->hw_sync_metadata_header);
                ALOGI("hw_sync_metadata_total_size %d hw_sync_metadata_units_cnt %d",p_hwsync->hw_sync_metadata_total_size,p_hwsync->hw_sync_metadata_units_cnt);
                if (p_hwsync->hw_sync_metadata_units_cnt == 0) {
                    ALOGE("HW_SYNC_STATE_METADATA_HEADER Resync.should not happen????");
                    p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                    continue;
                } else {
                    p_hwsync->hw_sync_state = HW_SYNC_STATE_METADATA_UNITS;
                    p_hwsync->hw_sync_metadata_size_cnt = p_hwsync->hw_sync_metadata_total_size - HW_AVSYNC_METADATA_HEADER_SIZE;
                    p_hwsync->hw_sync_metadata_header_cnt = 0;
                    continue;
                }
            } else {
                p_hwsync->hw_sync_metadata_header[p_hwsync->hw_sync_metadata_header_cnt++] = *p++;
                remain--;
                continue;
            }

        }else if (p_hwsync->hw_sync_state == HW_SYNC_STATE_METADATA_UNITS) {

            if (p_hwsync->hw_sync_metadata_unit_header_cnt == HW_AVSYNC_METADATA_UNIT_HEADER_SIZE) {
                p_hwsync->hw_sync_metadata_unit_type = hwsync_metadata_get_unit_type(p_hwsync->hw_sync_metadata_unit_header);
                p_hwsync->hw_sync_metadata_unit_size = hwsync_metadata_get_unit_size(p_hwsync->hw_sync_metadata_unit_header);
                p_hwsync->hw_sync_metadata_unit_size_cnt = p_hwsync->hw_sync_metadata_unit_size - HW_AVSYNC_METADATA_UNIT_HEADER_SIZE;
                ALOGI("hw_sync_metadata_unit_type %0x p_hwsync->hw_sync_metadata_unit_size %d",
                    p_hwsync->hw_sync_metadata_unit_type,p_hwsync->hw_sync_metadata_unit_size);
                if (p_hwsync->hw_sync_metadata_unit_type == AUDIO_ENCAPSULATION_METADATA_TYPE_FRAMEWORK_TUNER) {
                    ALOGI("ENCAPSULATION_METADATA_TYPE_FRAMEWORK_TUNER");
                    if (p_hwsync->hw_sync_metadata_unit_size_cnt != HW_AVSYNC_METADATA_UNIT_TUNER_SIZE)  {
                        ALOGE("p_hwsync->hw_sync_metadata_unit_size %d ？？？",p_hwsync->hw_sync_metadata_unit_size_cnt);
                    }
                    if (remain < p_hwsync->hw_sync_metadata_unit_size_cnt) {
                        break;
                    } else {
                        uint8_t *metadata_unit_buf = p;
                        hw_avsync_metadata_unit_info_t *metadata_unit = &p_hwsync->current_metadata_unit;
                        hwsync_metadata_get_unit_info(metadata_unit_buf,metadata_unit);
                        ALOGI("metadata_unit->stream_id %d metadata_unit->flags %d metadata_unit->broadcast_type %d",
                            metadata_unit->stream_id,metadata_unit->flags,metadata_unit->broadcast_type);
                    }
                } else if (p_hwsync->hw_sync_metadata_unit_type == ENCAPSULATION_METADATA_TYPE_AD_PLACEMENT) {

                        ALOGI("ENCAPSULATION_METADATA_TYPE_AD_PLACEMENT");
                        p_hwsync->hw_sync_metadata_placement = hwsync_metadata_get_placement(p);
                        ALOGI(" p_hwsync->hw_sync_metadata_placement %d", p_hwsync->hw_sync_metadata_placement);

                } else if (p_hwsync->hw_sync_metadata_unit_type == AUDIO_ENCAPSULATION_METADATA_TYPE_DVB_AD_DESCRIPTOR) {
                   if (remain > HW_AVSYNC_METADATA_UNIT_DVB_AD_SIZE) {
                        ALOGI("AUDIO_ENCAPSULATION_METADATA_TYPE_DVB_AD_DESCRIPTOR");
                        if (p_hwsync->hw_sync_metadata_unit_size_cnt != HW_AVSYNC_METADATA_UNIT_DVB_AD_SIZE) {
                             ALOGE("p_hwsync->hw_sync_metadata_unit_size_cnt %d ？？？",p_hwsync->hw_sync_metadata_unit_size_cnt);
                        }
                        uint8_t *metadata_ad_info_buf = p;
                        hw_avsync_metadata_dvb_ad_t *metadata_ad = &p_hwsync->metadata_dvb_ad_info;
                        hwsync_metadata_get_ad_info(metadata_ad_info_buf,metadata_ad);
                    } else {
                        break;
                    }

                } else {
                    ALOGE("HW_SYNC_STATE_METADATA_UNITS out of sync! Resync.should not happen????");
                    p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                    continue;
                }
                remain -= p_hwsync->hw_sync_metadata_unit_size_cnt;
                p += p_hwsync->hw_sync_metadata_unit_size_cnt;
                p_hwsync->hw_sync_metadata_units_cnt--;
                p_hwsync->hw_sync_metadata_size_cnt -= (p_hwsync->hw_sync_metadata_unit_size_cnt + HW_AVSYNC_METADATA_UNIT_HEADER_SIZE);
                p_hwsync->hw_sync_metadata_unit_header_cnt = 0;
                ALOGI("hw_sync_metadata_units_cnt %d hw_sync_metadata_size_cnt %d", p_hwsync->hw_sync_metadata_units_cnt, p_hwsync->hw_sync_metadata_size_cnt);
                if (p_hwsync->hw_sync_metadata_units_cnt == 0) {
                    if (p_hwsync->hw_sync_body_cnt ==  p_hwsync->hw_sync_metadata_total_size) {
                        p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                        p_hwsync->hw_sync_body_cnt = 0;
                        ALOGI("remain %zu matched ,continue to header!!!", remain);
                    } else {
                        if (p_hwsync->header_flags & HW_AVSYNC_FLAG_PAYLOAD_PRESENT) {
                            p_hwsync->hw_sync_state = HW_SYNC_STATE_PAYLOAD;
                            ALOGI("metadata_units_cnt and metadata_size_cnt matched ,continue to payload !!!");
                        } else {
                            p_hwsync->hw_sync_state = HW_SYNC_STATE_HEADER;
                            p_hwsync->hw_sync_body_cnt = 0;
                        }
                    }
                    p_hwsync->hw_sync_metadata_unit_header_cnt = 0;
                    break;
                } else {
                    break;
                }
            }  else {
                p_hwsync->hw_sync_metadata_unit_header[p_hwsync->hw_sync_metadata_unit_header_cnt++] = *p++;
                remain--;
            }
        }
    }
    return in_bytes - remain;
}

int aml_audio_hwsync_checkin_apts(audio_hwsync_t *p_hwsync, uint64_t offset, uint64_t apts)
{
    int i = 0;
    int ret = -1;
    if (!p_hwsync) {
        ALOGE("%s null point", __func__);
        return -1;
    }
    struct aml_audio_device *adev = p_hwsync->aout->dev;
    int debug_enable = aml_audio_get_hwsync_flag();
    apts_tab_t *pts_tab = NULL;
    if (debug_enable) {
        ALOGI("++ %s checkin ,offset %" PRIx64 ",apts 0x%" PRIx64 ", sizeof(unsigned):%zu", __func__, offset, apts, sizeof(unsigned));
    }
    pthread_mutex_lock(&p_hwsync->lock);
    pts_tab = p_hwsync->pts_tab;
    for (i = 0; i < HWSYNC_APTS_NUM; i++) {
        if (!pts_tab[i].valid) {
            pts_tab[i].pts = apts;
            pts_tab[i].offset = offset;
            pts_tab[i].valid = 1;
            if (debug_enable) {
                ALOGI("%s checkin done,offset %" PRIx64 ",apts 0x%" PRIx64 "", __func__, offset, apts);
            }
            ret = 0;
            break;
        }
    }
    pthread_mutex_unlock(&p_hwsync->lock);
    return ret;
}

/*
for audio tunnel mode.the apts checkin align is based on
the audio payload size.
normally for Netflix case:
1)dd+ 768 byte per frame
2)LPCM from aac decoder, normally 4096 for LC AAC.8192 for SBR AAC
for the LPCM, the MS12 normally drain 6144 bytes per times which is
the each DD+ decoder output,we need align the size to 4096/8192 align
to checkout the apts.
*/
int aml_audio_hwsync_lookup_apts(audio_hwsync_t *p_hwsync, uint64_t offset, uint64_t *p_apts)
{
    int i = 0;
    uint64_t align  = 0;
    int ret = -1;
    struct aml_audio_device *adev = NULL;
    struct aml_stream_out  *out = NULL;
    int    debug_enable = 0;
    //struct aml_audio_device *adev = p_hwsync->aout->dev;
    //struct audio_stream_out *stream = (struct audio_stream_out *)p_hwsync->aout;
    //int    debug_enable = (adev->debug_flag > 8);
    uint32_t latency_frames = 0;
    uint64_t latency_pts = 0;
    apts_tab_t *pts_tab = NULL;
    uint64_t nearest_pts = 0;
    uint64_t nearest_offset = 0;
    uint64_t min_offset = 0x7fffffffffffffff;
    int match_index = -1;
    audio_format_t hal_internal_format = AUDIO_FORMAT_PCM_16_BIT;

    // add protection to avoid NULL pointer.
    if (!p_hwsync) {
        ALOGE("%s null point", __func__);
        return -1;
    }

    if (p_hwsync->aout == NULL) {
        ALOGE("%s,p_hwsync->aout == NULL", __func__);
        return -1;
    }

    out = p_hwsync->aout;
    adev = p_hwsync->aout->dev;
    if (adev == NULL) {
        ALOGE("%s,adev == NULL", __func__);
        return -1;
    } else {
        debug_enable = aml_audio_get_hwsync_flag();
    }

    hal_internal_format = out->hal_internal_format;

    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        hal_internal_format = ms12_get_audio_hal_format(out->hal_internal_format);
    }

    if (debug_enable) {
        ALOGI("%s offset %" PRIx64 ",first %d", __func__, offset, p_hwsync->first_apts_flag);
    }
    pthread_mutex_lock(&p_hwsync->lock);

    /*the hw_sync_frame_size will be an issue if it is fixed one*/
    //ALOGI("Adaptive steam =%d", p_hwsync->bvariable_frame_size);
    if (!p_hwsync->bvariable_frame_size) {
        if (p_hwsync->hw_sync_frame_size) {
            align = offset - offset % p_hwsync->hw_sync_frame_size;
        } else {
            align = offset;
        }
    } else {
        align = offset;
    }
    pts_tab = p_hwsync->pts_tab;
    for (i = 0; i < HWSYNC_APTS_NUM; i++) {
        if (pts_tab[i].valid) {
            if (pts_tab[i].offset == align) {
                *p_apts = pts_tab[i].pts;
                nearest_offset = pts_tab[i].offset;
                pts_tab[i].valid = 0;
                ret = 0;
                if (debug_enable) {
                    ALOGI("%s first flag %d,pts checkout done,offset %" PRIx64 ",align %" PRIx64 ",pts 0x%" PRIx64 "",
                          __func__, p_hwsync->first_apts_flag, offset, align, *p_apts);
                }
                break;
            } else if (pts_tab[i].offset < align) {
                /*find the nearest one*/
                if ((align - pts_tab[i].offset) < min_offset) {
                    min_offset = align - pts_tab[i].offset;
                    match_index = i;
                    nearest_pts = pts_tab[i].pts;
                    nearest_offset = pts_tab[i].offset;
                }
                pts_tab[i].valid = 0;
            }
        }
    }
    if (i == HWSYNC_APTS_NUM) {
        if (nearest_pts) {
            ret = 0;
            *p_apts = nearest_pts;
            if (debug_enable)
                ALOGI("find nearest pts 0x%" PRIx64 " offset %" PRIx64 " align %" PRIx64 "", *p_apts, nearest_offset, align);
        }
    }
    if ((ret == 0) && audio_is_linear_pcm(hal_internal_format)) {
        int diff = 0;
        int pts_diff = 0;
        uint32_t frame_size = audio_bytes_per_frame(out->hal_ch, hal_internal_format);;
        uint32_t sample_rate  = out->hal_rate;
        diff = (offset >= nearest_offset) ? (offset - nearest_offset) : 0;
        if ((frame_size != 0) && (sample_rate != 0)) {
            pts_diff = (diff * 1000/frame_size)/sample_rate;
        }
        *p_apts +=  pts_diff * 90;
        if (debug_enable) {
            ALOGI("data offset =%" PRIx64 " pts offset =%" PRIx64 " diff =%" PRIx64 " pts=0x%" PRIx64 " pts diff =%d", offset, nearest_offset, offset - nearest_offset, *p_apts, pts_diff);
        }
    }
    pthread_mutex_unlock(&p_hwsync->lock);
    return ret;
}

/*
** parsed_size is counsed data size of inBuffer
** outBuffer is payload data
** outBytes is the payload size, it should be a frame size or 0.
** outPts is the pts of this frame.
** return cost bytes for this parser
*/
int aml_audio_hwsync_data_parser(audio_hwsync_t *pHwsync,
        const void *inBuffer, const size_t inbytes, size_t parsedSize, void **outBuffer, size_t *outBytes, uint64_t *outPts)
{
    //struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_stream_out *aml_out = pHwsync->aout;
    struct aml_audio_device *adev = aml_out->dev;
    size_t total_bytes = inbytes;
    const void *buffer = inBuffer;
    size_t bytes_cost = 0;
    uint64_t apts64 = 0;
    bool amaster_mode = true;
    size_t hwsync_cost_bytes = 0;
    audio_hwsync_t *hw_sync = aml_out->hwsync;
    int ret = -1;
    int debug_enable = aml_audio_get_hwsync_flag();

    bytes_cost = parsedSize;
    /* handle HWSYNC audio data*/
    uint64_t  cur_pts = ULLONG_MAX;//defined in limits.h
    int outsize = 0;

    AM_LOGV("+++ before aml_audio_hwsync_find_frame bytes %zu\n", total_bytes - bytes_cost);
    hwsync_cost_bytes = aml_audio_hwsync_find_frame(aml_out->hwsync, (char *)buffer + bytes_cost, total_bytes - bytes_cost, &cur_pts, &outsize);
    if (cur_pts > ULLONG_MAX) {
        ALOGE("APTS exceed the max 64bit value");
    }
    /*in xts test, the last frame size and pts are both 0, so we assume it is end of stream*/
    if (aml_out->hwsync->last_apts_from_header == 0 && aml_out->hwsync->hw_sync_body_cnt == 0) {
        aml_out->hwsync->end_of_hwsync_frame = true;
    } else {
        aml_out->hwsync->end_of_hwsync_frame = false;
    }
    if (debug_enable) {
        ALOGD("after aml_audio_hwsync_find_frame bytes remain %zu, cost %zu, outsize %d, pts %"PRIx64"\n",
               total_bytes - bytes_cost - hwsync_cost_bytes, hwsync_cost_bytes, outsize, cur_pts);
    }

    //TODO,skip 3 frames after flush, to tmp fix seek pts discontinue issue.need dig more
    // to find out why seek print pts frame is remained after flush.WTF.
    if (aml_out->skip_frame > 0) {
        aml_out->skip_frame--;
        ALOGI ("skip pts@%"PRIx64",cur frame size %d,cost size %zu\n", cur_pts, outsize, hwsync_cost_bytes);
        return hwsync_cost_bytes;
    }

    if (outsize > 0) {
        *outPts = cur_pts;
        *outBuffer = hw_sync->hw_sync_body_buf + hw_sync->hw_sync_out_body_offset;
        *outBytes = outsize;
    } else {
        *outPts = 0;
        *outBuffer = NULL;
        *outBytes = outsize;
    }
    AM_LOGV("---  outsize:%d  outBuffer:%p outBytes:%zu outPts:%"PRIu64" ", outsize, *outBuffer, *outBytes, *outPts);
    return hwsync_cost_bytes;
}

static int aml_hwsync_data_process(void *pHwsync, const void *inABuffer, void *outABuffer, void *parser_callback)
{
    aml_audio_buffer_t *audioBuffer = (aml_audio_buffer_t *)inABuffer;
    const void *inBuffer = audioBuffer->pData;
    size_t inBytes = audioBuffer->size;
    aml_audio_buffer_t *outAudioBuffer = (aml_audio_buffer_t *)outABuffer;
    int ret = 0;
    void *outBuffer = NULL;
    size_t outBytes = 0;
    uint64_t outPts = 0;
    int retValue = 0;
    int consumed_bytes = 0, parsed_size = 0;

    consumed_bytes = aml_audio_hwsync_data_parser(pHwsync, inBuffer, inBytes, parsed_size, &outBuffer, &outBytes, &outPts);
    parsed_size += consumed_bytes;

    AM_LOGV("  inBytes:%zu  parsed_size:%d  consumed_bytes:%d  outBuffer:%p outBytes:%zu outPts:%"PRIu64" ",
        inBytes, parsed_size, consumed_bytes, outBuffer, outBytes, outPts);
    if (parser_callback && outBytes && outBuffer) {
        aml_parser_data_callback_t *pCallback = (aml_parser_data_callback_t *)parser_callback;
        Func_Write_CallBack __callback = pCallback->callback;
        outAudioBuffer->pData = outBuffer;
        outAudioBuffer->size = outBytes;
        outAudioBuffer->apts = outPts;
        outAudioBuffer->isAptsValid = true;
        memcpy(&outAudioBuffer->bufFormat, &audioBuffer->bufFormat, sizeof(buffer_data_format_t));

        retValue = (*__callback)(pCallback->common.pAmlParser, outAudioBuffer, pHwsync);
    }
    ret = parsed_size;

    return ret;
}

static int aml_get_hwsync_parser_instance(void **pphandle, void *pParserConfig __unused)
{
    *pphandle;
    struct aml_stream_out *pAmlStream = (struct aml_stream_out *)*pphandle;
    AM_LOGI("hw_sync:%p", pAmlStream->hwsync);

    *pphandle = (void *)pAmlStream->hwsync;
    return 0;
}

static int aml_hwsync_parser_close(void *phandle)
{
    phandle;
    //aml_audio_hwsync_create();
    return 0;
}

static int aml_hwsync_parser_flush(void *phandle)
{
    phandle;
    AM_LOGI(" phandle:%p ", phandle);
    return 0;
}

aml_parser_func_t *get_hwsync_parser_func_handle(void)
{
    aml_parser_func_t *amlParserFunc = NULL;

    amlParserFunc = (struct aml_parser_func *)aml_audio_calloc(1, sizeof(struct aml_parser_func));
    if (amlParserFunc) {
        amlParserFunc->f_init       = aml_get_hwsync_parser_instance;
        amlParserFunc->f_deinit     = aml_hwsync_parser_close;
        amlParserFunc->f_process    = aml_hwsync_data_process;
        amlParserFunc->f_flush      = aml_hwsync_parser_flush;
    } else {
        AM_LOGE(" calloc amlParserFunc:%p failed", amlParserFunc);
        amlParserFunc = NULL;
    }

    return amlParserFunc;
}

void aml_audio_hwsync_set_partial_output(audio_hwsync_t *p_hwsync, bool enable, int align_bytes)
{
    if (p_hwsync == NULL || align_bytes <= 0) {
        ALOGE("%s invalid : p_hwsync %p, align_bytes %d", __func__, p_hwsync, align_bytes);
        return;
    }
    p_hwsync->partial_output_enable = enable;
    p_hwsync->partial_align_bytes = align_bytes;
    ALOGI("%s enable %d, align_bytes %d", __func__, enable, align_bytes);
}
