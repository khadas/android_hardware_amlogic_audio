/*
* Copyright (C) 2023 Amlogic Corporation.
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

#ifndef AAI_IVA_SCENE_HCS_COMMON_H
#define AAI_IVA_SCENE_HCS_COMMON_H

#define ASC_LABEL_INVALID (-100) // invalid label as other

typedef struct scene_context_struct_t *scene_context_handle_t;

enum AAI_IVA_SCENE_CLASS
{
    AAI_IVA_SCENE_SPORTS = 0,
    AAI_IVA_SCENE_NEWS = 1,
    AAI_IVA_SCENE_TV_MOVIES = 2,
    AAI_IVA_SCENE_MUSIC_CLASSICAL = 3,
    AAI_IVA_SCENE_MUSIC_POP = 4,
    AAI_IVA_SCENE_MUSIC_ROCK = 5,
    AAI_IVA_SCENE_MUSIC_FOLK = 6,
    AAI_IVA_SCENE_MUSIC_JAZZ = 7,
    AAI_IVA_SCENE_MUSIC_HIPHOP = 8,
    AAI_IVA_SCENE_MUSIC_METAL = 9,
    AAI_IVA_SCENE_INVALID = -100,
};

/**
 * 1. audio scene parameter struct
 */
typedef struct
{
    int post_used_size; // size used by the postprocessing; range:[2,100], default:6
    int post_hop_size;  // interval size for the postprocessing; range:[1,100], default:6
    int class_mode;     // a. mode=0, 10 classes; b. mode=1, 4 classes; default:0

    /*
     * Note: The following are the fixed parameters of the associated model,
     * only allowed for input call initialization and not allowed for return.
     */

    /*
     * If '\0', the default path will be used.
     */
    char model_path[256];
} aai_iva_scene_param_t;

/**
 * 2. audio scene input struct
 */
typedef struct
{
    short *samples;  // input PCM samples buffer
    int num_samples; // number of input PCM samples
} aai_iva_scene_input_t;

/**
 * 3. audio scene output struct
 */
typedef struct
{
    int inference_enable; // 1: inference a time: 0: not inference
    int instant_label;    // instant label: 0~10 (note: current num of classification)
    float instant_score;  // instant score

    int gradual_label;   // gradual label
    float gradual_score; // gradual score
} aai_iva_scene_output_t;

/**
 * 4. audio scene handle struct
 */
typedef struct
{
    scene_context_handle_t ctx_hdl; // audio scene context handle
} aai_iva_scene_struct_t, *aai_iva_scene_handle_t;

#endif
