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

#ifndef __AML_EFFECT_PARAM_H__
#define __AML_EFFECT_PARAM_H__

/*
 * Common parameter type for all AmLogic post-processing effects.
 * Note: Each post-processing effect should not redefine the same functionality parameters,
 *       otherwise compatibility issues may occur.
 */
typedef enum {
    PARAM_POST_EFFECT_BASE = 0x10000,
    PARAM_POST_EFFECT_IN_CHANNEL_NUM,
    PARAM_POST_EFFECT_IN_CHANNEL_MASK,
    PARAM_POST_EFFECT_OUT_CHANNEL_NUM,
    PARAM_POST_EFFECT_OUT_CHANNEL_MASK,
    PARAM_POST_EFFECT_FADE_STATE,
    PARAM_POST_EFFECT_ENABLE,
} aml_post_effect_param_type;

typedef enum {
    PARAM_FADE_STATE_BASE = 0,
    PARAM_FADE_STATE_IN,
    PARAM_FADE_STATE_OUT,
}aml_fade_state_type;

const static char FadeStatusstr[3][10] = {"FadeNone", "FadeIn", "FadeOut"};
#endif