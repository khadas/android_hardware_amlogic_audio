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

#ifndef _AUDIO_POST_PROCESS_H_
#define _AUDIO_POST_PROCESS_H_

#include <hardware/audio_effect.h>
#include "../../default/include/amleffect/AmlEffectCallback.h"

#include "aml_effect_base.h"
#include "aml_effect_fade_in_out.h"  // Include for audio_msg_type_t, audio_msg, and audio_msg_queue_t
#include <sys/queue.h>
#include <pthread.h>
#include <stdint.h>

#define MAX_POSTPROCESSORS 9

/*now audio_post_process  support 2ch 16bit data
*vx process 256 as a block(256 *  4 bytes)
* 32bit multich  case need to do
*/
#define EFFECT_PROCESS_BLOCK_SIZE (256 *  8)

struct aml_post_effect_ctrl {
    int dap_enable;
    int vx_enable;
    bool vx_switch;
    enum audio_effect_mode effect_mode;
    bool is_dts;
    bool is_low_latency_mode;
};

struct aml_post_effect_info {
    effect_handle_t itfe;
    //port_handle for device effect
    audio_port_handle_t port;

    //bool effect_is_repeat_create;
    int index;
    int inChNum;
    int outChNum;
    int inChMask;
    int outChMask;
    enum aml_effect_owner_type owner;
    //insert sequence descriptor
    const struct effect_insert_seq_desc *idesc;
};

/* message types and structures are now defined in aml_effect_fade_in_out.h */

typedef void (*AmlStreamProcessCallback)(void* userData, void* buffer, size_t bytes);

struct aml_native_postprocess {
    int num_postprocessors;
    void* post_effects[MAX_POSTPROCESSORS];
    void *mVirtualxEffect;
    void *mHpeqEffect;
    /* native effect chain input data format from audio hal */
    //Todo: read from aml_audio_config.json
    uint32_t speaker_layout_chmask;
    uint32_t speaker_layout_channels;
    //Dual effect mode control
    struct aml_post_effect_ctrl effect_ctrl;
    /*
      Using effect impl library to check whether libvx exists and is running.
       1) VirtualX effect license library exist
       2) APP has create and enable this effect.
       Path: (/vendor/lib/soundfx/libvx.so)
    */
    bool libvx_running;
    bool vx_force_stereo;
    /* extern latency caused by ai_vocal_isolate, unit: ms */
    int external_audio_latency;

    audio_format_t src_format;
    audio_format_t proc_format;

    //if any effect is do process() should hold dev->effects_lock
    pthread_mutex_t lock;

    //native private process handle: AI AQ
    void *ai_handle;
    bool aiaq_switch;
    //native private process handle: audio enhancment
    void *audio_enhancment_handle;
    //native private process handle: dynamic PEQ
    struct audio_dynamic_PEQ_s *dynamic_PEQ;
    void *dynamic_PEQ_handle;
    int volume_section_index;

    /* AIDL effect stream callback */
    void *amlStreamOut;
    AmlEffectCallbacks *callbacks;

    /* music gain from framework, vocal_isolate will use this gain to restore original volume */
    int music_gain;
    void *adev;
    /* effect fade out/in */
    void *fade_in_out;
    /* message queue and thread for fade in/out and other delayed operations */
    pthread_mutex_t msg_lock;
    pthread_cond_t msg_cond;
    pthread_t msg_thread;
    bool msg_thread_running;
    audio_msg_queue_t msg_queue;  // TAILQ head
    //bypass post process if un-routing speaker
    bool bypass_post_process;
};

/*
* AIDL stream out process callback register
*/
void set_post_process_callback(struct aml_native_postprocess *native_postprocess, void *owner, AmlEffectCallbacks *callbacks);
size_t aidl_audio_post_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format);
int aidl_vx_ext_process(struct aml_native_postprocess *native_postprocess, void *buffer, size_t bytes, audio_format_t format);
/*
 * both aidl and hal effect
 */
size_t audio_post_process_all(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format);
/*
 *@brief audio_post_process
 * native_postprocess:
 *     effect process handles
 * in_buffer:
 *     input data
 * in_frames:
 *    input data frames
 * return
 *    output data frames
 *
 */
int aml_audio_post_process(struct aml_native_postprocess *native_postprocess,
                            void *in_buffer,
                            size_t frame_count,
                            float volume,
                            int dev,
                            struct aml_effect_buffer_info *sourceBufferInfo,
                            struct aml_effect_buffer_info *outBufferInfo);

size_t audio_post_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format);

int audio_VX_post_process(struct aml_native_postprocess *native_postprocess,
                          void *in_buffer,
                          size_t frame_count,
                          struct aml_effect_buffer_info  *sourceBufferInfo,
                          struct aml_effect_buffer_info  *outBufferInfo);
int aml_add_audio_effect(struct aml_native_postprocess *native_postprocess, effect_handle_t effect, audio_port_handle_t port_handle __unused);
int aml_remove_audio_effect(struct aml_native_postprocess *native_postprocess, effect_handle_t effect, audio_port_handle_t port_handle __unused);

int set_effect_output_config(struct aml_native_postprocess *native_postprocess, struct aml_effect_output_config* effectOutConfig);

struct aml_effect_output_config  get_effect_output_config(struct aml_native_postprocess *native_postprocess);

//native_postprocess context init & release
bool is_vendor_support_libvx(struct aml_native_postprocess *native_postprocess);

/*
 * @brief Combine Check_VX_lib and "Dts_Virtualx_Audio_Config" defined in the JSON
 * to determine if the platform supports Virtualx.
*/
bool Check_VX_lib(void);

void set_aq_speaker_layout(struct aml_native_postprocess *native_postprocess, uint32_t speaker_layout_chmask);

void destroy_vendor_post_process(struct aml_native_postprocess *native_postprocess);

int init_vendor_post_process(struct aml_native_postprocess *native_postprocess, audio_format_t src_format);

/* message queue APIs */
int aml_audio_trigger_fade(struct aml_native_postprocess *native_postprocess, audio_msg_type_t type,
                        int duration_ms);

void set_post_process_bypass(struct aml_native_postprocess *native_postprocess, bool bypassed);

#endif
