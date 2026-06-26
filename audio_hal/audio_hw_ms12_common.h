/*
 * Copyright (C) 2021 Amlogic Corporation.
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

#ifndef _AUDIO_HW_MS12_COMMON_H_
#define _AUDIO_HW_MS12_COMMON_H_

#include <tinyalsa/asoundlib.h>
#include <system/audio.h>
#include <stdbool.h>
#include <aml_audio_ms12.h>
#include <cutils/list.h>

#include "aml_audio_types_fwd.h"


#define DISABLE_CONTINUOUS_OUTPUT "persist.vendor.audio.continuous.disable"

#define DOLBY_DRC_LINE_MODE 0
#define DOLBY_DRC_RF_MODE   1

/*
 *@brief define enum for MS12 message type
 */
typedef enum ms12_mesg_type {
    MS12_MESG_TYPE_NONE = 0,
    MS12_MESG_TYPE_FLUSH,
    MS12_MESG_TYPE_PAUSE,
    MS12_MESG_TYPE_RESUME,
    MS12_MESG_TYPE_SET_MAIN_DUMMY,
    MS12_MESG_TYPE_UPDATE_RUNTIME_PARAMS,
    MS12_MESG_TYPE_RESET_MS12_ENCODER,
    MS12_MESG_TYPE_EXIT_THREAD,
    MS12_MESG_TYPE_SCHEDULER_STATE,
    MS12_MESG_TYPE_MAX,
}ms12_mesg_type_t;

/*
 *@brief define enum for MS12 pipeline type
 */
typedef enum {
    AML_MS12_PIPELINE_NONE,
    AML_MS12_PIPELINE_MAIN1,
    AML_MS12_PIPELINE_MAIN2,
    AML_MS12_PIPELINE_UI_AUDIO,
    AML_MS12_PIPELINE_SYSTEM_SOUND,
    AML_MS12_PIPELINE_APPLICATION_AUDIO,

    AML_MS12_PIPELINE_MAX = 0xF

} AML_MS12_PIPELENE_TYPE;


/*
 *@brief define ms12 message struct.
 */
struct ms12_mesg_desc {
    struct listnode list;
    ms12_mesg_type_t mesg_type;
    /* define a Zero Length Array to extend for audio data in the future. */
    //char data[0];
};

/*
 *@brief send scheduler state to ms12
 */
int aml_audiohal_sch_state_2_ms12(struct dolby_ms12_desc *ms12, int sch_state);
/*
 *@brief set dolby ms12 scheduler state
 */
int aml_set_ms12_scheduler_state(struct dolby_ms12_desc *ms12);
/*
 *@brief check whether the mesg list is empty
 */
bool ms12_msg_list_is_empty(struct dolby_ms12_desc *ms12);

/*
 *@brief check whether the mesg list is empty
 */

bool ms12_msg_list_is_empty(struct dolby_ms12_desc *ms12);

/*
 *@brief Receive message from audiohal to ms12.
 */
int audiohal_send_msg_2_ms12(struct dolby_ms12_desc *ms12, ms12_mesg_type_t mesg_type);
/*
 *@brief ms12 message thread create and destroy function.
 */
int ms12_mesg_thread_create(struct dolby_ms12_desc *ms12);
int ms12_mesg_thread_destroy(struct dolby_ms12_desc *ms12);

int aml_send_ms12_scheduler_state_2_ms12(void);
void ms12_timer_callback_handler(union sigval sigv);

bool is_ad_data_available(int digital_audio_mode);
unsigned int aml_get_ms12_pipeline_delay(AML_MS12_PIPELENE_TYPE pipeline_type);
void set_continuous_audio_mode(struct aml_audio_device *adev, int enable, int is_suspend);

/*
 * MS12 -full_dap_disable values:
 *  0: DAP enabled, callback goes to dap_pcm_output
 *  1: DAP muted (zeros on dap_pcm_output), used by ARC/game/LLP force-disable
 *  2: DAP bypassed, callback goes to dap_raw_pcm_output (for VX / OFF / AUTO+DTS)
 */
#define MS12_FULL_DAP_ENABLE  0
#define MS12_FULL_DAP_MUTE    1
#define MS12_FULL_DAP_RAW     2

/* @brief set ms12 full dap disable as full_dap_disable [0/1/2] */
void set_ms12_full_dap_disable(struct dolby_ms12_desc *ms12, int full_dap_disable);

/*
 * @brief update MS12 DAP route by effect_mode (and DTS activity for AUTO).
 * EFFECT_MODE_DAP  -> full_dap_disable 0 (dap_pcm_output)
 * EFFECT_MODE_VX   -> full_dap_disable 2 (dap_raw_pcm_output)
 * EFFECT_MODE_OFF  -> full_dap_disable 2 (dap_raw_pcm_output)
 * EFFECT_MODE_AUTO -> Dolby: 0, DTS: 2
 * Force-disable scenarios (ARC / game / LLP / PureOTT) are left untouched.
 *
 * NOTE: Do NOT call from ms12_output / any MS12 lib callback.
 * It may call dolby_ms12_update_runtime_params() and risk deadlock/reentrancy.
 */
void update_ms12_dap_route_by_effect(struct aml_audio_device *adev);

/* @brief set ms12 multi_channel enable [0/1] */
void set_ms12_mc_enable(struct dolby_ms12_desc *ms12, int mc_enable);

/*
 *@brief get the mat decoder delay
 */
int get_ms12_mat_dec_delay(void);

/*
 *@brief on non-TV device, dtv to set ms12 volume
 */
float dtv_get_ms12_volume_on_non_TV_device(struct aml_stream_out *aml_out);


void set_ms12_ext_pcm_acmod_lfe(struct dolby_ms12_desc *ms12, audio_channel_mask_t channel_mask);

void set_ms12_sys_pcm_acmod_lfe(struct dolby_ms12_desc *ms12, audio_channel_mask_t channel_mask);

void set_ms12_app_pcm_acmod_lfe(struct dolby_ms12_desc *ms12, audio_channel_mask_t channel_mask);
void set_ms12_app_start_threshold(struct dolby_ms12_desc *ms12, int frame_num);

/*update drc/cut/boost for stereo pcm output*/
void set_ms12_drc_boost_value_for_2ch_downmixed_output(struct dolby_ms12_desc *ms12, int boost);

void set_ms12_drc_cut_value_for_2ch_downmixed_output(struct dolby_ms12_desc *ms12, int cut);

void set_ms12_drc_mode_for_2ch_downmixed_output(struct dolby_ms12_desc *ms12, bool drc_mode);

/*update drc/cut/boost for dap or multi-pcm output*/
void set_ms12_drc_boost_value(struct dolby_ms12_desc *ms12, int boost);

void set_ms12_drc_cut_value(struct dolby_ms12_desc *ms12, int cut);

void set_ms12_drc_mode_for_multichannel_and_dap_output(struct dolby_ms12_desc *ms12, bool drc_mode);

void set_ms12_drc_parameters_for_2ch_downmix_output(struct dolby_ms12_desc *aml_ms12, int drc_mode, int drc_cut, int drc_boost);
void set_ms12_drc_parameters_for_multi_and_dap_output(struct dolby_ms12_desc *aml_ms12, int drc_mode, int drc_cut, int drc_boost);
void dynamic_get_dolby_ms12_drc_parameters(struct audio_stream_out *stream, struct dolby_ms12_desc *ms12, audio_format_t format);
void set_ms12_drc_params_for_stereo_and_dap_multi_pcm_output(
    struct audio_stream_out *stream
    , struct dolby_ms12_desc *ms12
    , audio_format_t format);

int get_ms12_syss_mixgain_target(void);

int get_ms12_out_tv_target(void);

void pcm_data_do_pre_attenuation(const void *buffer
    , size_t bytes
    , bool dolby_ms12_enable
    , bool is_valid_patch
    , bool is_drc_rf_mode
    , int syss_target
    , audio_format_t format
    , bool unlimited_float
    );

/*
 *@brief get the next system sound write timestamp
 */
int ms12_get_system_next_write_timestamp(const struct audio_stream_out *stream, int64_t *timestamp);
/*
 *@brief update the current system sound write timestamp
 */
int ms12_update_system_current_write_timestamp(const struct audio_stream_out *stream);

void set_ms12_dap_tuning_dat(struct dolby_ms12_desc *ms12, char *dat_path);

void convert_channel_mask_2_tuning_data_file(struct aml_audio_device *adev);

void ms12_set_encoder_volume(struct aml_audio_device *adev, float volume);


#endif //end of _AUDIO_HW_MS12_COMMON_H_
