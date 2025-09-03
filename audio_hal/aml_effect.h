/*
 * Copyright (C) 2019 Amlogic Corporation.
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
#ifndef _AUDIO_EFFECT_H_
#define _AUDIO_EFFECT_H_

#include "audio_hw_utils.h"
#include "alsa_device_parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <endian.h>
#include <aml_android_utils.h>

#ifdef __cplusplus
extern "C" {
#endif
extern int aml_audio_effects_manager_set_parameters(struct aml_audio_device *adev, const char *parms);
extern int aml_audio_effects_manager_get_parameters(struct aml_audio_device *adev, const char *parms, char *output_buf, uint32_t output_max_len);
extern int aml_audio_effects_manager_init();
extern int aml_audio_effects_manager_deinit();
extern int aml_audio_effects_manager_on_fm_stream_open(struct aml_audio_device *adev);
extern int aml_audio_effects_manager_on_primary_stream_close(struct aml_audio_device *adev);
extern int aml_get_model_name();
#ifdef __cplusplus
}
#endif

#endif /* _AUDIO_EFFECT_H_ */
