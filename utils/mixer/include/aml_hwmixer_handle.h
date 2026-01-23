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

#ifndef __AML_HWMIXER_HANDLE_H__
#define __AML_HWMIXER_HANDLE_H__

#include <stdint.h>
#include <pthread.h>
#include <sys/types.h>
#include <system/audio.h>
#include <tinyalsa/asoundlib.h>
#include <audio_data_process.h>
#include "aml_audio_resample_manager.h"
#include "aml_alsa_mixer.h"

/* static definition if support device switch or not */
#define PROP_HWMIXER_SWITCH_ENABLE     "persist.vendor.audio.hwmixer.switch.enable"

/* main stream status: dynamic set by main stream and get by sub stream */
#define PROP_HWMIXER_MAIN_READY        "persist.vendor.audio.hwmixer.main.ready"

/* sub stream status: dynamic get by main stream and set by sub stream */
#define PROP_HWMIXER_SUB_STOP          "persist.vendor.audio.hwmixer.sub.stop"

/* hwmixer config type */
typedef enum AML_HWMIXER_CONFIG_TYPE {
    AML_HWMIXER_CFG_TYPE_NONE       = -1,
    AML_HWMIXER_CFG_TYPE_SRC_VOLUME = 0,
    AML_HWMIXER_CFG_TYPE_MAX
}aml_hwmixer_cfg_type_t;

/* mmap type when open hwmixer  */
typedef enum AML_HWMIXER_MMAP_TYPE {
    AML_HWMIXER_MMAP_NONE    = 0, //default no mmap
    AML_HWMIXER_MMAP         = 1, //mmap with irq
    AML_HWMIXER_MMAP_NOIRQ   = 2, //mmap without irq
    AML_HWMIXER_MMAP_TYPE_MAX
} aml_hwmixer_mmap_type_t;

/* hwmixer param */
struct aml_hwmixer_param {
    struct audioCfg orig_cfg;
    struct pcm *pcm_handle;
    struct pcm_config mixer_pcm_config;
    aml_hwmixer_mmap_type_t mmap_type;
};

/* hwmixer handle struct for outside user */
struct aml_hwmixer_handle {
    pthread_mutex_t lock;
    struct aml_hwmixer_param param;
    audio_resample_config_t resample_config;
    aml_audio_resample_t *resample_handle;
    void *conversion_buffer;
    size_t conversion_buffer_size;
    struct aml_mixer_handle alsa_mixer;
    float src_volume;
    struct pcm_config *user_pcm_cfg;
};

/* pcm operation for hwmxier */
int aml_hwmixer_pcm_open(struct aml_hwmixer_handle *mixer);
int aml_hwmixer_pcm_mmap_begin(struct aml_hwmixer_handle *mixer, void **pcm_areas,
                               unsigned int *pcm_offset, unsigned int *frames);
int aml_hwmixer_pcm_mmap_commit(struct aml_hwmixer_handle *mixer, unsigned int frames);
int aml_hwmixer_pcm_mmap_get_hw_ptr(struct aml_hwmixer_handle *mixer,
                                    unsigned int *hw_offset,
                                    struct timespec *tstamp);
int aml_hwmixer_pcm_get_poll_fd(struct aml_hwmixer_handle *mixer);
int aml_hwmixer_pcm_get_buffer_size(struct aml_hwmixer_handle *mixer);
int aml_hwmixer_pcm_frames_to_bytes(struct aml_hwmixer_handle *mixer, unsigned int frames);

int aml_hwmixer_pcm_write(struct aml_hwmixer_handle *mixer, void* buffer, unsigned int size);
int aml_hwmixer_pcm_start(struct aml_hwmixer_handle *mixer);
int aml_hwmixer_pcm_stop(struct aml_hwmixer_handle *mixer);
int aml_hwmixer_pcm_close(struct aml_hwmixer_handle *mixer);

/* source volume in hwmixer handle */
float aml_hwmixer_get_src_volume();
void aml_hwmixer_set_src_volume(struct aml_hwmixer_handle *mixer, float volume);
/* sink volume only updated by hwmixer manager */
float aml_hwmixer_get_sink_volume();
void aml_hwmixer_set_sink_volume(float volume);

/* query if hwmixer sound device exists or not */
bool aml_hwmixer_query_exist();

/* query if hwmixer available
   1.hwmixer sound device exists or not
   2.hwmixer reserverd for 3rd in audio jason */
bool aml_hwmixer_is_avail();

/* get data size of cached in dma buffer */
int aml_hwmixer_get_avail_frames(struct aml_hwmixer_handle *mixer);

/* init hwmixer handle with original sub data config */
int aml_hwmixer_handle_init(struct aml_hwmixer_handle *mixer, struct audioCfg *data_cfg, struct pcm_config *user_pcm_cfg);

/* hwmixer sub data process and write */
int aml_hwmixer_handle_write(struct aml_hwmixer_handle *mixer, void *buffer, unsigned int bytes);

/* config hwmixer */
int aml_hwmixer_handle_config(struct aml_hwmixer_handle *mixer, aml_hwmixer_cfg_type_t cfg_type, void *value);

/* reset hwmixer handle */
int aml_hwmixer_handle_reset(struct aml_hwmixer_handle *mixer);

/* deinit hwmixer handle */
int aml_hwmixer_handle_deinit(struct aml_hwmixer_handle *mixer);

#endif /* __AML_HWMIXER_HANDLE_H__ */
