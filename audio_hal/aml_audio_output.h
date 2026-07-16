/*
 * Copyright (C) 2023 The Android Open Source Project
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


#ifndef _AUDIO_OUTPUT_API_H_
#define _AUDIO_OUTPUT_API_H_

#include <cutils/str_parms.h>

#include "aml_audio_stream.h"

ssize_t aml_audio_pcm_output(struct audio_stream_out *stream,
                                const void *buffer,
                                size_t bytes,
                                audio_data_info_t * data_info);

//move to here for building issue, and this function define should be put here.
ssize_t usb_check_write(struct aml_audio_device *adev, const void *buffer, size_t bytes, audio_config_base_t*cfg);

ssize_t aml_audio_close_pcm_output(struct audio_stream_out *stream);

int sink_device_volume_config(struct aml_audio_device *adev, audio_data_info_t *out_data_info);
#endif
