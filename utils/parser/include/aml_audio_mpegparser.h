/*
 * Copyright (C) 2022 Amlogic Corporation.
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

#ifndef _AML_AUDIO_MPEGPARSER_H_
#define _AML_AUDIO_MPEGPARSER_H_

struct mpeg_parser_info {
    uint32_t frame_size;
    uint32_t frame_dur;         /* duration: ms */
    uint32_t error_protection;
    uint32_t layer;
    uint32_t sample_rate;
    uint32_t sample_rate_index; /* between 0 and 8 */
    uint32_t bit_rate;
    uint32_t nb_channels;
    uint32_t mode;
    uint32_t mode_ext;
    uint32_t lsf;
};

int aml_mpeg_parser_open(void **pparser_handle);
int aml_mpeg_parser_close(void *parser_handle);
int aml_mpeg_parser_reset(void *parser_handle);
int aml_mpeg_parser_process(void *parser_handle, void *in_buffer, int32_t numBytes, int32_t *used_size, const void **output_buf, int32_t *out_size, struct mpeg_parser_info * mpeg_info);

#endif /*_AML_AUDIO_MPEGPARSER_H_*/

