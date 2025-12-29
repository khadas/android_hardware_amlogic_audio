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

#ifndef _AML_AUDIO_LIMITER_H_
#define _AML_AUDIO_LIMITER_H_

#include <audio_data_process.h>

/*
 * mixer will attenuate data first, then limiter boost back after process.
 * If source data precision is low, then the final data precision is awful.
*/
void* aml_audio_limiter_new(audio_format_t data_format);

void aml_audio_limiter_free(void *limiter);

/*
 * limiter       : limiter handle
 * peak_level    : full scale of 1.0f, range : 0.0 ~ 1.0f
 * attack_time   : response to peak level time; currently not used it, avoid small amount sample overflow peak level.
 * release_time  : come back the normal gain time, after sample under the peak level.
 * proc_frames   : process frames counter, range : 64, 128, 256, 384
*/
int aml_audio_limiter_set(void *limiter,
    float peak_level, int response_time __unused,
    int release_time, int proc_frames);

/*
 * limiter       : limiter handle
 * dst_buf       : limiter output data buffer
 * dst_format    : limiter output data format
 * src_buf       : limiter input data buffer
 * src_format    : limiter input data format
 * channels      : limiter input data channel number
 * frame_num     : limiter input data frame number
*/
int aml_audio_limiter_process(void *limiter,
    void *dst_buf, const audio_format_t dst_format,
    const void *src_buf, const audio_format_t src_format,
    const int channels, const int frame_num);

/*
 * limiter       : limiter handle
 * p_src_buf     : limiter input data planar buffer
 * p_dst_buf     : limiter output data planar buffer
 * dst_format    : limiter output data format
*/
int aml_audio_limiter_planar_process(void *limiter,
    aml_planar_buf_st *p_src_buf, aml_planar_buf_st *p_dst_buf, audio_format_t dst_format);

int aml_audio_limiter_enable(void *limiter, bool enable);

// return value unit : frame
int aml_audio_limiter_get_delay(void *limiter);

// flush limiter internal delay buffer
int aml_audio_limiter_flush(void *limiter);

#endif /* _AML_AUDIO_LIMITER_H_ */
