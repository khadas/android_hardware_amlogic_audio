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


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <cutils/log.h>
#include <audio_utils/format.h>
#include <audio_utils/primitives.h>

#include "audio_eq_drc_parser.h"
#include "aml_audio_peq.h"
#include "aml_peq.h"

size_t audio_peq_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format) {
    audio_buffer_t in_buf;
    int frames = in_frames;

    if (format != AUDIO_FORMAT_PCM_16_BIT && format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGE("%s() Not support format:%x return!",__func__, format);
        return frames;
    }

    if (native_postprocess->dynamic_PEQ && native_postprocess->dynamic_PEQ_handle &&
        native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable &&
        native_postprocess->src_format == AUDIO_FORMAT_PCM_32_BIT &&
        native_postprocess->proc_format == AUDIO_FORMAT_PCM_32_BIT) {
        /* now only support 32bit, stereo processing */
        aml_peq_processing(native_postprocess->dynamic_PEQ_handle, (int32_t*)in_buffer, in_frames*sizeof(int32_t)*2);
    }

    return frames;
}

int init_vendor_process_dynamic_PEQ(struct aml_native_postprocess *native_postprocess)
{
    if (!native_postprocess || !native_postprocess->dynamic_PEQ) {
        ALOGW("%s() Warning, native_postprocess or dynamic_PEQ is NULL!", __func__);
        return -EINVAL;
    }

    if (native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable) {
        unsigned int PEQ_band = (unsigned int)native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_band;

        /* now always for stereo, 48K speaker */
        native_postprocess->dynamic_PEQ_handle = aml_peq_init(PEQ_band, 2, 48000);
        if (!native_postprocess->dynamic_PEQ_handle)
            return -EINVAL;

        /* set default peq parameters of section 0 */
        native_postprocess->volume_section_index = 0;
        for (int i = 0; i < PEQ_band; i++) {
            unsigned int fc = (unsigned int)native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].freq;
            float Gain = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].gain;
            float Q = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].Q;
            int filter_type = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].filter_type;
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 0);
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 1);
        }

        aml_peq_enable(native_postprocess->dynamic_PEQ_handle, true);
        ALOGD("%s() dynamic_PEQ is init and enable!", __func__);
    }

    return 0;
}

void release_vendor_process_dynamic_PEQ(struct aml_native_postprocess *native_postprocess)
{
    if (!native_postprocess || !native_postprocess->dynamic_PEQ)
        return;

    if (native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable)
        aml_peq_release(native_postprocess->dynamic_PEQ_handle);

    return;
}

void set_volume_dependent_PEQ(struct aml_native_postprocess *native_postprocess, int volume_index) {
    if (!native_postprocess || !native_postprocess->dynamic_PEQ || !native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable)
        return;

    int aml_volume_section_num = native_postprocess->dynamic_PEQ->aml_volume_section_num;
    int i = 0, current_vlume_section = 0;
    for (i = 0; i < aml_volume_section_num; i++) {
        int min_volume_index = native_postprocess->dynamic_PEQ->section_volume[i].section_min_volume_index;
        int max_volume_index = native_postprocess->dynamic_PEQ->section_volume[i].section_max_volume_index;
        if (volume_index >= min_volume_index && volume_index <= max_volume_index) {
            current_vlume_section = i;
            break;
        }
    }
    if (native_postprocess->volume_section_index != current_vlume_section) {
        unsigned int PEQ_band = (unsigned int)native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_band;
        native_postprocess->volume_section_index = current_vlume_section;
        ALOGD("%s() reconfig volume dependent PEQ, volume_index = %d, section_index = %d!", __func__, volume_index, current_vlume_section);
        for (i = 0; i < PEQ_band; i++) {
            unsigned int fc = (unsigned int)native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].freq;
            float Gain = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].gain;
            float Q = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].Q;
            int filter_type = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].filter_type;
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 0);
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 1);
        }
    }

    return;
}
