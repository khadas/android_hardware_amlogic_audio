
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

#ifndef _AML_AUDIO_PEQ_H_
#define _AML_AUDIO_PEQ_H_

#include "audio_post_process.h"

/*
 *@brief audio_post_process
 * source_format:
 *      input effect chain data format, support PCM16, PCM32
 */
size_t audio_peq_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format);
int init_vendor_process_dynamic_PEQ(struct aml_native_postprocess *native_postprocess);
void release_vendor_process_dynamic_PEQ(struct aml_native_postprocess *native_postprocess);
void set_volume_dependent_PEQ(struct aml_native_postprocess *native_postprocess, int volume_index);

#endif /* _AML_AUDIO_PEQ_H_ */
