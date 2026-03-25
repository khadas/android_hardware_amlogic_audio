/*
 * Copyright (C) 2012 The Android Open Source Project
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

#ifndef AML_EFFECT_UTILS_H_
#define AML_EFFECT_UTILS_H_

#ifdef __cplusplus
extern "C" {
#endif

struct aq_default_setting_t {
    int sound_mode_default;
    int avl_enable;
    int avl_volume_level_default;
    int avl_limiter_post_gain;
    int digital_format_default;
    int speaker_delay_default;
    int dmx_mode_default;
    int dialog_mode_default;
    int media_volume_default;
    int system_volume_default;
    int basic_processing_default;
    int dual_effect_mode_default;
};

int get_model_name(char *model_name, int size);

int get_model_file(char *model_file, int size, const char *model_name);

int get_ini_value_from_model_file(char *ini_value, int size, const char *tag);

int parse_default_effect_setting(struct aq_default_setting_t *pdata);

#ifdef __cplusplus
}
#endif
#endif