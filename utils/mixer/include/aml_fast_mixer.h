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

#ifndef __AML_FAST_MIXER_H__
#define __AML_FAST_MIXER_H__

#include <stdint.h>
#include <pthread.h>
#include <sys/types.h>
#include <system/audio.h>
#include <tinyalsa/asoundlib.h>
#include <audio_data_process.h>
#include "aml_audio_resample_manager.h"
#include "aml_alsa_mixer.h"
#include "aml_hwmixer_handle.h"


#define FAST_MIXER_INPORT_DESC_MAX_LEN    36
#define FAST_MIXER_NAME_MAX_LEN           16

typedef enum AML_FAST_MIX_TYPE {
    AML_FAST_MIX_TYPE_SW = 0,
    AML_FAST_MIX_TYPE_HW,
    AML_FAST_MIX_TYPE_HW_NOIRQ,

    AML_FAST_MIX_TYPE_MAX,
} aml_fast_mix_type_t;

typedef enum AML_FAST_MIXER_PCM {
    AML_FAST_MIXER_PCM_STEREO = 0,
    AML_FAST_MIXER_PCM_EFFECT,
    AML_FAST_MIXER_PCM_MULTI_CH,
    AML_FAST_MIXER_PCM_ENCODE,

    AML_FAST_MIXER_PCM_MAX,
} aml_fast_mixer_pcm_t;


typedef enum AML_FAST_MIXER_CONFIG_TYPE {
    AML_FAST_MIXER_CFG_TYPE_DROP = 0,

    AML_FAST_MIXER_CFG_TYPE_MAX
} aml_fast_mixer_cfg_type_t;


typedef enum AML_FAST_MIXER_MSG {
    AML_FAST_MIXER_MSG_PAUSE, // when fade out function enable, the time between pause and stop/flush msg should >= 12ms
    AML_FAST_MIXER_MSG_RESUME,
    AML_FAST_MIXER_MSG_FLUSH,
    AML_FAST_MIXER_MSG_STOP,
    AML_FAST_MIXER_MSG_STANDBY,

    AML_FAST_MIXER_MSG_CNT_MAX,
} aml_fast_mixer_msg_t;

typedef struct aml_fast_mixer_inport_param {
    struct audioCfg config;
    struct pcm_config hw_mixer_config;
    aml_fast_mix_type_t mixer_type;
    bool estimate_buffer_level;
    bool disable_fading;
    bool encoder_exclusive;
    int start_threshold_frame;
    int buffer_frame_count;
    int (*read_callback)(void *callback_data, bool drop_enable, void* buffer, int bytes);
    void *callback_data;
    char desc_info[FAST_MIXER_INPORT_DESC_MAX_LEN];
} aml_fast_mixer_inport_param_st;

/* pcm func type for hwmixer */
typedef enum AML_FAST_MIXER_PCM_FUNC {
    // just return without config data
    AML_FAST_MIXER_PCM_GET_POLL_FD = 0,
    AML_FAST_MIXER_PCM_GET_BUFFER_SIZE,

    // with config data
    AML_FAST_MIXER_PCM_MMAP_BEGIN,
    AML_FAST_MIXER_PCM_MMAP_COMMIT,
    AML_FAST_MIXER_PCM_MMAP_GET_HW_PTR,
    AML_FAST_MIXER_PCM_FRAMES_TO_BYTES,

    AML_FAST_MIXER_PCM_FUNC_MAX
} aml_fast_mixer_pcm_func_t;

/* pcm data for hwmixer */
typedef struct aml_fast_mixer_pcm_data {
    void *pcm_areas;
    unsigned int pcm_offset;
    unsigned int frames;
    struct timespec tstamp;
} aml_fast_mixer_pcm_data_st;


/* alloc new fast mixer */
void* aml_fast_mixer_new(const char *name, bool data_is_planar);

/* release fast mixer */
void aml_fast_mixer_free(void *fast_mixer);

/* add input port to mixer */
int aml_fast_mixer_inport_add(void *fast_mixer, const aml_fast_mixer_inport_param_st *param);

/* remove input port from mixer */
int aml_fast_mixer_inport_remove(void *fast_mixer, int port_id);

/* set input port message */
void aml_fast_mixer_inport_send_message(void *fast_mixer, int port_id, aml_fast_mixer_msg_t msg);

/* get input port position and timespec */
int aml_fast_mixer_inport_get_position(void *fast_mixer, int port_id, uint64_t *frames, struct timespec *timestamp);

/* get pcm info when use_hw_mixer */
int aml_fast_mixer_inport_get_pcm_info(void *fast_mixer, int port_id,
                                       struct pcm *pcm, struct pcm_config *pcm_cfg);

/* pcm operation for hwmixer or other alsa card */
int aml_fast_mixer_inport_pcm_func(void *fast_mixer, int port_id,
                                  aml_fast_mixer_pcm_func_t pcm_func,
                                  aml_fast_mixer_pcm_data_st *pcm_data);

/* get input port avail frames */
int aml_fast_mixer_inport_avail_frames(void *fast_mixer, int port_id);

/* get input port writable bytes */
int aml_fast_mixer_inport_write_space(void *fast_mixer, int port_id);

/* input port data write */
int aml_fast_mixer_inport_write(void *fast_mixer, int port_id, const void *buffer, int bytes);

/* input port data and state flush */
int aml_fast_mixer_inport_flush(void *fast_mixer, int port_id);

/* all input port data and state flush */
int aml_fast_mixer_all_inports_flush(void *fast_mixer);

/* main stream(interleaved pcm) mix with input ports */
int aml_fast_mixer_mixing(void *fast_mixer, void *buffer, int bytes,
            const struct audioCfg *mix_config, const aml_fast_mixer_pcm_t pcm_type);

/* main stream(planar pcm) mix with input ports, design for ms12_expand_mixer_callback */
int aml_fast_mixer_planar_mix(void *fast_mixer, void **ppdata, int frames, int ch_num,
            int sample_rate, audio_format_t format, bool unlimited_float, const aml_fast_mixer_pcm_t pcm_type);

/* fast mixer config */
int aml_fast_mixer_config(void *fast_mixer, aml_fast_mixer_cfg_type_t cfg_type, void* value);

void aml_fast_mixer_inport_set_mute(void *fast_mixer, int port_id, bool mute);

void aml_fast_mixer_inport_set_volume(void *fast_mixer, int port_id, float volume);

/* fast mixer output is stable */
bool aml_fast_mixer_output_is_stable(void *fast_mixer);

/* input port data pre read */
int aml_fast_mixer_inports_read(void *fast_mixer, int request_frame);

/* input port data invalid after data used */
int aml_fast_mixer_inports_invalid(void *fast_mixer);

/* check if there is an active input port ? */
bool aml_fast_mixer_inports_active(void *fast_mixer);

/* get input port data used status */
bool aml_fast_mixer_get_data_used(const void *fast_mixer);

/* set input port data used status */
void aml_fast_mixer_set_data_used(void *fast_mixer, bool used);

/* enable or disable limiter functionality */
void aml_fast_mixer_enable_limiter(void *fast_mixer, bool enable);

#endif /* __AML_FAST_MIXER_H__ */
