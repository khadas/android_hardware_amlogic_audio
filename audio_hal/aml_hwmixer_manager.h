/*
 * Copyright (C) 2025 Amlogic Corporation.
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

#ifndef __AUDIO_HWMIX_MANAGER_H__
#define __AUDIO_HWMIX_MANAGER_H__

#include <pthread.h>
#include <hardware/audio.h>
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>
#include "aml_alsa_mixer.h"

struct hwmixer_manager {
    pthread_mutex_t lock;
    bool device_exist;
    bool switch_enable;
    bool lane_source_switch;
    bool main_ready;
    unsigned int current_device; //aml_audio_out_dev_type_e
};

/* init hwmix manager */
int hwmixer_mgr_init(struct hwmixer_manager *hwmix_mgr);

/* set device enable info */
int hwmixer_mgr_set_device_enable(audio_devices_t device, bool enable);

/*get status of main stream */
bool hwmixer_mgr_get_main_ready();

/*set status of main stream */
int hwmixer_mgr_set_main_ready(bool status);

/* wait sub stream stop */
int hwmixer_mgr_wait_sub_stop();

/* query sub stream stop status */
int hwmixer_mgr_get_sub_stop();

/* do switch output device */
int hwmixer_mgr_switch_outdev();

/* get flag of switch output device */
bool hwmixer_mgr_get_switch_outdev_status();

/* set flag of switch output device */
int hwmixer_mgr_set_switch_outdev_status(bool status);

/* get volume of hwmixer */
int hwmixer_mgr_get_volume();

/* set volume of hwmixer with aml_audio_out_dev_type_e */
int hwmixer_mgr_set_volume_by_dev_type(unsigned int device);

/* sync volume of hwmixer by OUT_PORT */
int hwmixer_mgr_sync_volume_by_port(unsigned int outport);

/* set src volume for stream */
int hwmixer_mgr_set_src_volume(float src_volume);

#endif /*__AUDIO_HWMIX_MANAGER_H__ */
