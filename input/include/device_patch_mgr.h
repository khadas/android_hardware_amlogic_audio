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

#ifndef AML_DEVICE_PATCH_MGR_H_
#define AML_DEVICE_PATCH_MGR_H_

#include <system/audio.h>
#include <sys/types.h>
#include <cutils/str_parms.h>
#include <hardware/audio.h>

#include "../../audio_hal/aml_audio_types_fwd.h"
#include "device_patch.h"
#ifdef ENABLE_DVB_PATCH
#include "dtv_private_object.h"
#endif

#define PATCH_UNIQUE_ID_START_VALUE    1000

struct aml_audio_patch;
struct patch_manager;
struct component_noise_gate;
struct component_picture_mode;
struct dtv_private_object;
struct tv_private_object;
typedef int aml_audio_patch_handle_t;
typedef enum tv_source_input_e {
    SOURCE_INVALID = -1,
    SOURCE_TV = 100,
    SOURCE_AV1,
    SOURCE_AV2,
    SOURCE_YPBPR1,
    SOURCE_YPBPR2,
    SOURCE_HDMI1,
    SOURCE_HDMI2,
    SOURCE_HDMI3,
    SOURCE_HDMI4,
    SOURCE_VGA,
    SOURCE_MPEG,
    SOURCE_DTV,
    SOURCE_SVIDEO,
    SOURCE_IPTV,
    SOURCE_DUMMY,
    SOURCE_SPDIF,
    SOURCE_ADTV,
    SOURCE_AUX,
    SOURCE_ARC,
    SOURCE_DTVKIT,
    SOURCE_MAX,
    SOURCE_DTVKIT_PIP = SOURCE_DTVKIT + 100,
} tv_source_input_t;

//get components defined in patch manager
struct component_noise_gate *get_noise_gate_instance(struct aml_audio_device *adev);
struct component_picture_mode *get_pic_mode_instance(struct aml_audio_device *adev);
struct dtv_private_object *get_dtv_object();
struct tv_private_object *get_tv_object(struct aml_audio_device *adev);

bool is_dev_patch_exist(struct aml_audio_device *adev);

bool is_dtv_patch_exist(struct aml_audio_device *adev);

struct aml_audio_patch *get_dev_patch(struct aml_audio_device *adev);

void set_dev_patch(struct aml_audio_device *adev, struct aml_audio_patch *audio_patch);

bool is_dev_patch_running(struct aml_audio_device *adev);

void set_dev_patch_running(struct aml_audio_device *adev, bool enable);

void set_dev_patch_src(struct aml_audio_device *adev, enum patch_src_assort patch_src);
void set_tv_dev_patch_src(struct aml_audio_device *adev, enum patch_src_assort patch_src);
int get_dev_patch_src(struct aml_audio_device *adev);

bool is_same_patch_src(struct aml_audio_device *adev, enum patch_src_assort patch_src);

bool is_dev_patch_valid(struct aml_audio_device *adev);

/*
  Function: set patch_mgr::valid flag = false
  Description:
    audio_patch used in mult-thread ENV, other thread can't use patch
    when release patch happen.
*/
void invalidate_dev_patch(struct aml_audio_device *adev);

/*
  Function: set patch_mgr::valid flag = false
  Description:
    audio_patch used in mult-thread ENV, other thread can use patch
    when create patch done.
*/
void validate_dev_patch(struct aml_audio_device *adev);

void start_dtv_patch(struct aml_audio_device *adev);

void stop_dtv_patch(struct aml_audio_device *adev);

void acquire_dev_patch_lock(struct aml_audio_device *adev);

void release_dev_patch_lock(struct aml_audio_device *adev);

enum patch_src_assort get_patch_source(struct aml_audio_device *adev, audio_devices_t src_device, int route_type __unused);
struct listnode *get_patch_list_from_mgr( struct aml_audio_device *aml_dev);

void audio_patch_list_dump(struct patch_manager *patch_manager, int fd);


int set_tv_source_switch_parameters(struct audio_hw_device *dev, struct str_parms *parms);

/*
  Function: create a device to device audio patch
  Patch graph:
    input device -> patch -> output device
  Parameters:
   - patch_source: where is the input HW signal from
   - input: input device type (android)
   - output: input device type (android)
   - type: patch type
*/
int patch_mgr_create_patch(struct aml_audio_device *adev,
                           unsigned int num_sources,
                           const struct audio_port_config *sources,
                           unsigned int num_sinks,
                           const struct audio_port_config *sinks,
                           audio_patch_handle_t *handle);

// Function: destroy a device to device audio patch
int patch_mgr_release_patch(struct aml_audio_device *adev, aml_audio_patch_handle_t handle __unused);

// Function: get patch_manager instance
struct patch_manager *get_patch_manager(struct aml_audio_device *adev);

//// Function: get patch instance by patch handle
struct audio_patch_set *get_patch_set_by_handle(struct patch_manager *patch_mgr,aml_audio_patch_handle_t handle);

// Function: create & init atch manager at adev_open
int init_patch_manager(struct aml_audio_device *adev);

// Function: release all resource hold by patch manager
void destroy_patch_manager(struct aml_audio_device *adev);
void release_atv_audio_patch(struct aml_audio_device *aml_dev);

void patch_mgr_check_sink_and_routing_by_stream(struct aml_audio_device *adev, struct aml_stream_out *out);
void set_tv_source_mute(struct aml_audio_device *adev, int mute);
void set_tv_source_gain(struct aml_audio_device *adev, float source_gain);
void update_tv_source_gain(struct aml_audio_device *adev, struct audio_stream_out *stream);
void set_tv_mute_flag(struct aml_audio_device *adev, int mute);
int get_tv_mute_flag(struct aml_audio_device *adev);
void set_source_gain_by_device_address(float gain, const char *address);
void set_tv_game_mode(struct aml_audio_device *adev, bool enable);
bool is_tv_game_mode(struct aml_audio_device *adev);
void set_game_mode_param(struct aml_audio_device *adev, struct aml_audio_patch *patch, bool is_all_param);
struct low_latency_param *get_game_mode_param(struct aml_audio_device *adev);
void do_patch_source_routing(struct patch_manager *patch_mgr, audio_devices_t input_device);
void update_game_mode_stream_info(struct aml_audio_device *adev, struct aml_audio_patch *patch);
bool is_load_edid_in_audio_hal(struct aml_audio_device *adev);
void acquire_dev_patch_lock_l(struct aml_audio_device *adev, bool use_patch_lock);
void release_dev_patch_lock_l(struct aml_audio_device *adev, bool use_patch_lock);
void set_release_dev2mix_patch(struct aml_audio_device *adev, bool flag);
bool is_release_dev2mix_patch(struct aml_audio_device *adev);
#endif
