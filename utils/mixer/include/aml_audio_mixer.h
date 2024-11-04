/*
 * Copyright (C) 2024 Amlogic Corporation.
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

#ifndef __AML_AUDIO_MIXER_H__
#define __AML_AUDIO_MIXER_H__

#include <stdint.h>
#include <pthread.h>
#include <sys/types.h>
#include <system/audio.h>
#include <tinyalsa/asoundlib.h>
#include <audio_data_process.h>
#include "aml_audio_resample_manager.h"
#include "aml_alsa_mixer.h"

typedef enum AML_MIXER_TYPE {
    AML_MIXER_TYPE_NONE = -1,
    AML_MIXER_TYPE_SW = 0,
    AML_MIXER_TYPE_HW,
    AML_MIXER_TYPE_MAX
} aml_mixer_type_t;

typedef enum AML_MIXER_CONFIG_TYPE {
    AML_MIXER_CFG_TYPE_NONE = -1,
    AML_MIXER_CFG_TYPE_VOLUME_SET = 0,
    AML_MIXER_CFG_TYPE_MAX
}aml_mixer_cfg_type_t;

struct aml_mixer_data {
    struct audioCfg orig_cfg;
    struct pcm *mixer_handle;
    struct pcm_config mixer_pcm_config;
};

struct aml_audio_mixer {
    pthread_mutex_t lock;
    aml_mixer_type_t mixer_type;
    struct aml_mixer_data main_data;
    struct aml_mixer_data sub_data;
    audio_resample_config_t resample_config;
    aml_audio_resample_t *resample_handle;
    void *conversion_buffer;
    size_t conversion_buffer_size;
    struct aml_mixer_handle alsa_mixer;
};

/* init mixer */
int aml_audio_mixer_init(struct aml_audio_mixer *mixer);

/* deinit mixer */
int aml_audio_mixer_deinit(struct aml_audio_mixer *mixer);

/* sub stream write */
int aml_audio_mixer_write(struct aml_audio_mixer *mixer, void *buffer, unsigned int bytes);

/* main stream mix with sub stream */
int aml_audio_mixer_mixing(struct aml_audio_mixer *mixer, void *buffer, unsigned int bytes);

/* config for mixer */
int aml_audio_mixer_config(struct aml_audio_mixer *mixer, aml_mixer_cfg_type_t cfg_type, void* value);

/* reset mixer */
int aml_audio_mixer_reset(struct aml_audio_mixer *mixer);

#endif /* __AML_AUDIO_MIXER_H__ */
