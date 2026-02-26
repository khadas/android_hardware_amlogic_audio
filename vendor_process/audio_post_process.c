/*
 * hardware/amlogic/audio/audioeffect/audio_post_process.c
 *
 * Copyright (C) 2017 Amlogic, Inc. All rights reserved.
 *
 * This source code is subject to the terms and conditions defined in the
 * file 'LICENSE' which is part of this source code package.
 *
 */


#define LOG_TAG "audio_hw_process_effect_postprocess"
//#define LOG_NDEBUG 0

#include <dlfcn.h>
#include <cutils/log.h>
#include <audio_utils/format.h>
#include <audio_utils/primitives.h>

#include "audio_eq_drc_parser.h"
#include "audio_post_process.h"
#include "aml_dec_api.h"
#include "aml_dtshd_dec_api.h"
#include "aml_dtsx_dec_api.h"
#include "aml_effects_util.h"
#include "aml_audio_nonms12_render.h"
#include "audio_hw_utils.h"
#include "aml_dts_chmask_table.h"
#include "aml_peq.h"

#ifdef DTS_VX_V4_ENABLE
#include "Virtualx_v4.h"
#define VIRTUALX_LICENSE_LIB_PATH "/vendor/lib/soundfx/libvxv4.so"
#else
#include "Virtualx.h"
#define VIRTUALX_LICENSE_LIB_PATH "/vendor/lib/soundfx/libvx.so"
#endif

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

//post-processing effects implemented by AML only support PCM32
#define EFFECT_PROCESSING_FORMAT (AUDIO_FORMAT_PCM_32_BIT)
#define DEBUG_ENABLE_DUMP_EFFECT_INFO 1

enum aml_sub_effect_cmd_of_stream_t {
    SUB_CMD_OF_STREAM_VX_RUNNING = 0x1,
    SUB_CMD_OF_STREAM_VX_CHANNELS = 0x1 << 1,
};

enum aml_aidl_cmd_to_object_t {
    CMD_TO_AIDL_EFFECT = 6,
    CMD_TO_AIDL_STREAM = 7,
};

bool Check_VX_lib(void);
static int do_effect_process(struct aml_native_postprocess *native_postprocess, const effect_handle_t effect, void *in_buffer, size_t in_frames);
static int VirtualX_setparameter(struct aml_native_postprocess *native_postprocess, int target, int param, int ch_num, int cmdCode);

static struct effect_insert_seq_desc Effect_Insert_Seq_List[] = {
    {
        .type = EFFECT_TYPE_VIRTUAL_X,
        .seq = 0, /* insert on the head of Effect chain */
        .name = "VirtualX",
    },
    {
        .type = EFFECT_TYPE_HPEQ,
        .seq = 3,
        .name = "Hpeq",
    },
    {
        .type = EFFECT_TYPE_BALANCE,
        .seq = 6,
        .name = "Balance",
    },
    {
        .type = EFFECT_TYPE_TREBLEBASE,
        .seq = 4,
        .name = "TrebleBass",
    },
    {
        .type = EFFECT_TYPE_DBX,
        .seq = -1,
        .name = "DBX",
    },
    {
        .type = EFFECT_TYPE_DPE,
        .seq = 2,
        .name = "DPE",
    },
    {
        .type = EFFECT_TYPE_MS12_V2_DAP,
        .seq = 1,
        .name = "MS12v2 DAP",
    },
    {
        .type = EFFECT_TYPE_VIRTUAL_SURROUND,
        .seq = 5,
        .name = "Virtualsurround",
    },
};

struct effect_insert_seq_desc *find_effect_insert_desc_by_name(const char* name)
{
    for (int i= 0; i < ARRAY_SIZE(Effect_Insert_Seq_List); i++) {
        if (strncmp(name, Effect_Insert_Seq_List[i].name, strlen(Effect_Insert_Seq_List[i].name)) == 0) {
            return &Effect_Insert_Seq_List[i];
        }
    }
    return NULL;
}

static int check_dts_channel_config(struct aml_native_postprocess *native_postprocess) {
    int cur_channels = dca_get_out_ch_internal();
    if (native_postprocess->vx_force_stereo == 1)
        cur_channels = 2;

    if (cur_channels >= 8) {
        cur_channels = 8;
    } else if (cur_channels >= 6) {
        cur_channels = 6;
    } else {
        cur_channels = 2;
    }

    if (native_postprocess->effect_in_ch != cur_channels) {

        ALOGD("%s, reconfig VX pre_channels = %d, cur_channels = %d, vx_force_stereo = %d",
            __func__, native_postprocess->effect_in_ch,
            cur_channels, native_postprocess->vx_force_stereo);

        VirtualX_reset(native_postprocess);
        VirtualX_Channel_reconfig(native_postprocess, cur_channels);
        native_postprocess->effect_in_ch = cur_channels;
    }

    return 0;
}

static int check_dts_chmask_config(struct aml_native_postprocess *native_postprocess) {
    uint32_t cur_chmask = dca_get_out_chmask_internal();
    if (native_postprocess->vx_force_stereo == 1)
        cur_chmask = AML_DTS_CHANNEL_MASK_2_0;

    if (cur_chmask == 0)
        cur_chmask = AML_DTS_CHANNEL_MASK_2_0;

    if (native_postprocess->effect_in_chmask != cur_chmask) {
        ALOGD("%s, VX_J_1 reconfig VX pre_chmask = 0x%x, cur_chmask = 0x%x, vx_force_stereo = %d",
            __func__, native_postprocess->effect_in_chmask,
            cur_chmask, native_postprocess->vx_force_stereo);

        VirtualX_reset(native_postprocess);
        VirtualX_ChannelMask_reconfig(native_postprocess, cur_chmask);
        native_postprocess->effect_in_chmask = cur_chmask;
        native_postprocess->effect_in_ch = popcount(cur_chmask);

        //callback AmlStream virtualx working on multi-channel processing
        // int ret = VirtualX_setparameter(native_postprocess,
        //                             CMD_TO_AIDL_STREAM,
        //                             SUB_CMD_OF_STREAM_VX_CHANNELS,
        //                             native_postprocess->effect_in_ch,
        //                             EFFECT_CMD_SET_PARAM);
        // if (ret != 0) {
        //     ALOGD("%s() Error, set AmlStream Virtualx channels:%d", __func__, native_postprocess->effect_in_ch);
        // }
    }

    return 0;
}

bool is_dca_channel_changed(struct aml_native_postprocess *native_postprocess) {
    uint32_t cur_chmask = dca_get_out_chmask_internal();
    if (native_postprocess->vx_force_stereo == 1) {
        cur_chmask = AML_DTS_CHANNEL_MASK_2_0;
    }
    if (cur_chmask == 0) {
        cur_chmask = AML_DTS_CHANNEL_MASK_2_0;
    }

    if (native_postprocess->effect_in_chmask != cur_chmask) {
        return true;
    } else {
        return false;
    }
}

static void dump_effect_info_list(struct aml_native_postprocess *native_postprocess)
{
    ALOGD("--- Dump effect info list ---");
    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
        struct aml_post_effect_info *temp = &native_postprocess->postprocessors[i];
        ALOGD("\ti:%d effect:%s index:%d", i, (temp->idesc != NULL? temp->idesc->name : "customer"), temp->index);
    }
}

void update_effect_info_list(struct aml_native_postprocess *native_postprocess)
{
    int num_postprocessors = native_postprocess->num_postprocessors;
    struct aml_post_effect_info *newEffectInfo = &native_postprocess->postprocessors[num_postprocessors - 1];
    //If the effect is not dev by amlogic then insert it to the list tail
    if (newEffectInfo->idesc == NULL) {
        ALOGW("%s() warning, idesc = NULL not impl by AML, return!", __func__);
        return;
    }

    if (newEffectInfo->idesc->seq < 0 || num_postprocessors <= 1) {
        goto exit;
    }

    //adjust insert sequence
    int insert_index = -1;
    for (int i = 0; i < num_postprocessors; i++) {
        struct aml_post_effect_info *tempEffect;
        tempEffect =  &native_postprocess->postprocessors[i];
        if (!tempEffect->idesc) {
            insert_index = tempEffect->index;
            continue;
        }

        if (tempEffect->idesc && tempEffect->idesc->seq < 0) {
            insert_index = tempEffect->index;
            break;
        }

        if (tempEffect->idesc && newEffectInfo->idesc->seq < tempEffect->idesc->seq) {
            insert_index = tempEffect->index;
            break;
        }
    }

    //swap old effect with new effect by insert index
    if (insert_index >= 0 && insert_index < num_postprocessors) {
        struct aml_post_effect_info tailEffect = native_postprocess->postprocessors[num_postprocessors -1];
        for (int i = num_postprocessors - 1; i > insert_index; i--) {
            native_postprocess->postprocessors[i] = native_postprocess->postprocessors[i - 1];
        }
        native_postprocess->postprocessors[insert_index] = tailEffect;
        for (int i = 0; i < num_postprocessors; i++) {
            struct aml_post_effect_info *tempEffect =  &native_postprocess->postprocessors[i];
            tempEffect->index = i;
        }

        newEffectInfo = &native_postprocess->postprocessors[insert_index];
        ALOGD("%s() Adjust seq! effect:%s new_index:%d old_index:%d", __func__, newEffectInfo->idesc->name, newEffectInfo->index, num_postprocessors - 1);
    }

exit:
    //some special process
    if (newEffectInfo->idesc->type == EFFECT_TYPE_TRUE_SURROUND_HD) {
        native_postprocess->AML_DTS_index = newEffectInfo->index;
    }
    ALOGD("%s() effect:%s handle:%p type:%d port_handle:%d index: %d", __func__,
        newEffectInfo->idesc->name, newEffectInfo->itfe, newEffectInfo->idesc->type, newEffectInfo->port, newEffectInfo->index);
}

int aml_add_audio_effect(struct aml_native_postprocess *native_postprocess, effect_handle_t effect, audio_port_handle_t port_handle)
{
    int status = 0;
    effect_descriptor_t desc;

    if (!native_postprocess) {
        ALOGE("%s() native_postprocess is NULL", __func__);
        return -EINVAL;
    }

    if (!effect || !(*effect)) {
        ALOGE("%s() invalid effect handle", __func__);
        return -EINVAL;
    }

    if (native_postprocess->num_postprocessors >= MAX_POSTPROCESSORS) {
        status = -ENOSYS;
        ALOGW("%s() warning, num_postprocessors > MAX_POSTPROCESSORS", __func__);
        return status;
    }

    status = (*effect)->get_descriptor(effect, &desc);
    if (status != 0) {
        goto exit;
    }

    /* save audio effect handle in audio hal. if it is saved, skip this. */
    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
        if (native_postprocess->postprocessors[i].itfe == effect) {
            status = 0;
            ALOGW("%s() Warning, effect:%s already added!", __func__, desc.name);
            goto exit;
        }
    }

    const struct effect_insert_seq_desc *insert_desc = find_effect_insert_desc_by_name(desc.name);
    if (insert_desc == NULL) {
        ALOGW("%s() warning, Not find Effect:%s in Amlgic effect list!", __func__, desc.name);
    }

    native_postprocess->postprocessors[native_postprocess->num_postprocessors].itfe = effect;
    native_postprocess->postprocessors[native_postprocess->num_postprocessors].idesc = insert_desc;
    native_postprocess->postprocessors[native_postprocess->num_postprocessors].index = native_postprocess->num_postprocessors;
    native_postprocess->postprocessors[native_postprocess->num_postprocessors].port = port_handle;
    native_postprocess->num_postprocessors++;

    update_effect_info_list(native_postprocess);

exit:
#ifdef DEBUG_ENABLE_DUMP_EFFECT_INFO
    dump_effect_info_list(native_postprocess);
#endif
    ALOGI("%s() ret:%d effect:%s handle:%p port:%d num_postprocessors:%d", __FUNCTION__, status,
        (status ==0? desc.name : "null"), effect, port_handle, native_postprocess->num_postprocessors);
    return status;
}

int aml_remove_audio_effect(struct aml_native_postprocess *native_postprocess, effect_handle_t effect, audio_port_handle_t port_handle __unused)
{
    int status = -EINVAL;
    bool found = false;
    effect_descriptor_t desc;
    struct aml_post_effect_info *rmEffectInfo = NULL;

    if (!native_postprocess) {
        ALOGE("%s() native_postprocess is NULL", __func__);
        return -EINVAL;
    }

    if (!effect || !(*effect)) {
        ALOGE("%s() invalid effect handle", __func__);
        return -EINVAL;
    }

    if (native_postprocess->num_postprocessors <= 0) {
        status = -ENOSYS;
        goto exit;
    }

    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
        if (found) {
            native_postprocess->postprocessors[i - 1].itfe = native_postprocess->postprocessors[i].itfe;
            native_postprocess->postprocessors[i - 1].index = native_postprocess->postprocessors[i].index;
            native_postprocess->postprocessors[i - 1].idesc = native_postprocess->postprocessors[i].idesc;
            native_postprocess->postprocessors[i - 1].port = native_postprocess->postprocessors[i].port;
            continue;
        }

        if (native_postprocess->postprocessors[i].itfe == effect) {
            native_postprocess->postprocessors[i].itfe = NULL;
            native_postprocess->postprocessors[i].index = -1;
            native_postprocess->postprocessors[i].idesc = NULL;
            native_postprocess->postprocessors[i].port = -1;
            status = 0;
            found = true;
        }
    }

    if (status != 0) {
        goto exit;
    }

    native_postprocess->num_postprocessors--;
    status = (*effect)->get_descriptor(effect, &desc);
    //update exist effect array offset
    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
        struct aml_post_effect_info * temp = &native_postprocess->postprocessors[i];
        temp->index = i;
    }

exit:
#ifdef DEBUG_ENABLE_DUMP_EFFECT_INFO
    dump_effect_info_list(native_postprocess);
#endif
    ALOGI("%s() ret:%d effect:%s handle:%p port:%d num_postprocessors:%d", __FUNCTION__, status,
        (status == 0 ? desc.name : "null"), effect, port_handle, native_postprocess->num_postprocessors);
    return status;
}

bool check_vx_effect_in_low_latency_mode(struct aml_native_postprocess *native_postprocess, effect_handle_t effect, int index)
{
    if (!native_postprocess || !effect || !(*effect) || !(*effect)->get_descriptor) {
        return false;
    }

    if (native_postprocess->effect_ctrl.is_low_latency_mode && (index == 0)) {
        char *name_VX = "VirtualX_V4";
        effect_descriptor_t tmpdesc;

        if ((*effect)->get_descriptor(effect, &tmpdesc) != 0) {
            return false;
        }
        if (0 == strcmp(tmpdesc.name, name_VX)) {
            return true;
        }
    }

    return false;
}

/*
Data path:
  case 1: src_format != proc_format
    in_buffer [src_format] -> {pre_process_stereo() [proc_format] } -> itfe.process() [proc_format] -> {post_process_stereo [src_format]}
  case 2: src_format == proc_format
    in_buffer [src_format] -> itfe.process() [proc_format]
Note: return value must be: in_frames
*/
size_t audio_post_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format)
{
    int ret = 0, j = 0;
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    int frames = in_frames;

    if (!native_postprocess) {
        ALOGE("%s() native_postprocess is NULL", __func__);
        return frames;
    }

    if (format != AUDIO_FORMAT_PCM_16_BIT && format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGE("%s() Not support format:%x return!",__func__, format);
        return frames;
    }

    pthread_mutex_lock(&native_postprocess->lock);
    if (native_postprocess->num_postprocessors == 0) {
        pthread_mutex_unlock(&native_postprocess->lock);
        return frames;
    }

    if (native_postprocess->libvx_running) {
        check_dts_chmask_config(native_postprocess);
    }

    for (j = 0; j < native_postprocess->num_postprocessors; j++) {
        effect_handle_t effect = native_postprocess->postprocessors[j].itfe;
        const struct aml_post_effect_info *effectInfo = &native_postprocess->postprocessors[j];
        bool bypass_vx = check_vx_effect_in_low_latency_mode(native_postprocess, effect, j);
        if (effect && (*effect) && (*effect)->process && in_buffer) {
            if ((native_postprocess->libvx_running && (native_postprocess->effect_in_ch == 6 || native_postprocess->effect_in_ch == 8) && j == 0) ||
                  (((native_postprocess->effect_ctrl.effect_mode == EFFECT_MODE_AUTO) && !(native_postprocess->effect_ctrl.is_dts)) && j == 0)  || bypass_vx) {

                /* skip multi channel processing for dts streaming in VX */
                continue;
            } else {
                /* do 2 channel processing */
                in_buf.frameCount =  out_buf.frameCount = frames;
                in_buf.raw = out_buf.raw = in_buffer;
                if (effectInfo->idesc == NULL) {
                    /* Effect designed by customer without pre/post process */
                    ret = (*effect)->process(effect, &in_buf, &out_buf);
                } else {
                    native_postprocess->src_format = format;
                    ret = do_effect_process(native_postprocess, effect, in_buffer, in_frames);
                }
            }
            frames = out_buf.frameCount;
        }
    }

    if (ret < 0) {
        ALOGE("postprocess failed! ret:%d", ret);
    }

    pthread_mutex_unlock(&native_postprocess->lock);
    return frames;
}

size_t audio_peq_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format) {
    audio_buffer_t in_buf;
    int frames = in_frames;

    if (!native_postprocess) {
        ALOGE("%s() native_postprocess is NULL", __func__);
        return frames;
    }

    if (format != AUDIO_FORMAT_PCM_16_BIT && format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGE("%s() Not support format:%x return!",__func__, format);
        return frames;
    }

    if (native_postprocess->dynamic_PEQ && native_postprocess->dynamic_PEQ_handle &&
        native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable &&
        native_postprocess->src_format == AUDIO_FORMAT_PCM_32_BIT &&
        native_postprocess->proc_format == AUDIO_FORMAT_PCM_32_BIT) {
        /* now only support 32bit, stereo processing */
        aml_peq_processing(native_postprocess->dynamic_PEQ_handle, in_buffer, in_frames*sizeof(int32_t)*2);
    }

    return frames;
}

int audio_VX_post_process(struct aml_native_postprocess *native_postprocess, int16_t *in_buffer, size_t bytes, audio_format_t format)
{
    int ret = 0;
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    size_t src_samples = bytes / audio_bytes_per_sample(format);
    size_t proced_samples = 0;
    void *processing_buffer = in_buffer;
    //virtual:x using source buffer to do memmove
    //so, here should allocate enough buffer
    //TODO: The management of buffer combinations will be implemented in the underlying layer
    int buffer_need_size = bytes * 3; // src_format to proc_format need size.
    int out_frames = 0;

    if (!native_postprocess) {
        ALOGE("%s() native_postprocess is NULL", __func__);
        return 0;
    }

    if (native_postprocess->libvx_running) {
        check_dts_chmask_config(native_postprocess);
    }

    if (native_postprocess->proc_format != format) {
        buffer_need_size = src_samples * audio_bytes_per_sample(native_postprocess->proc_format);
        ret = aml_audio_check_and_realloc((void **)&native_postprocess->temp_vx_proc_buffer, &native_postprocess->temp_vx_proc_capacity, buffer_need_size);
        R_CHECK_RET(ret, "alloc temp_vx_proc_buffer size:%d fail", buffer_need_size);
        processing_buffer = native_postprocess->temp_vx_proc_buffer;
        ret = 0;
    }

    effect_handle_t effect = native_postprocess->postprocessors[0].itfe;
    if (effect && (*effect) && (*effect)->process && in_buffer &&
        native_postprocess->libvx_running && (native_postprocess->effect_in_ch == 6 || native_postprocess->effect_in_ch == 8)) {
        memcpy_by_audio_format(processing_buffer, native_postprocess->proc_format, in_buffer, format, src_samples);
        /* do multi channel processing for dts streaming in VX */
        size_t frame_count = src_samples / native_postprocess->effect_in_ch;
        in_buf.frameCount = frame_count;
        out_buf.frameCount = frame_count;
        in_buf.s32 = out_buf.s32 = (int32_t *)processing_buffer;
        ret = (*effect)->process(effect, &in_buf, &out_buf);
        if (ret < 0) {
            ALOGE("postprocess failed\n");
            out_frames = 0;
        } else {
            out_frames = bytes / native_postprocess->effect_in_ch / audio_bytes_per_sample(format);
            proced_samples = out_frames * 2;   // (frameCount * effect_out_ch) For TV, Virtual:X always output 2ch.
            memcpy_by_audio_format(in_buffer, format, processing_buffer, native_postprocess->proc_format, proced_samples);
            if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                aml_dump_audio_bitstreams("/data/vendor/audiohal/after_vx_processed.raw", in_buffer, proced_samples * audio_bytes_per_sample(format));
            }
        }
    }

    return (out_frames * audio_bytes_per_sample(format) * 2 /*out channels*/);
}

/*
Function: bit convert to ::proc_format before enter effect_process
Description:
    effect chain fixed support 32bit process, if input data is not 32 bit do bit convert
Data Path:
    in_buffer -> pre_process -> pre_out (temp_proc_buffer)
*/
static int pre_process_stereo(struct aml_native_postprocess *post_handle, void *in, size_t in_frames, void **out, size_t *out_frames)
{
    audio_format_t in_format = post_handle->src_format;
    audio_format_t out_format = post_handle->proc_format;
    if (in_format != out_format) {
        size_t request_buffer_size = in_frames * 2 /*channels*/ * audio_bytes_per_sample(out_format);
        if (request_buffer_size >= post_handle->temp_proc_capacity) {
            request_buffer_size += EFFECT_PROCESS_BLOCK_SIZE;
            void *addr = aml_audio_realloc(post_handle->temp_proc_buffer, request_buffer_size);
            post_handle->temp_proc_buffer = addr;
            post_handle->temp_proc_capacity = request_buffer_size;
            ALOGE_IF(addr == NULL, "%s() line:%d Fatal error, No memory!", __func__, __LINE__);
        }
        memcpy_by_audio_format(post_handle->temp_proc_buffer, out_format, in, in_format, in_frames * 2 /*channels*/);
        *out = post_handle->temp_proc_buffer;
        *out_frames = in_frames;
    } else {
        *out = in;
        *out_frames = in_frames;
    }
    return 0;
}

/*
Function: bit convert to ::src_format after effect_process
Data Path:
   in -> post_process -> post_out (out)
*/
static int post_process_stereo(struct aml_native_postprocess *post_handle, void *in, size_t in_frames, void *out, size_t *out_frames)
{
    //no pre_process
    if (in == out) {
        *out_frames = in_frames;
        return 0;
    }

    audio_format_t in_format = post_handle->proc_format;
    audio_format_t out_format = post_handle->src_format;
    if (in_format != out_format) {
        size_t samples = in_frames * 2 /*channels*/;
        memcpy_by_audio_format(out, out_format, in, in_format, samples);
    }
    *out_frames = in_frames;
    return 0;
}

static int do_effect_process(struct aml_native_postprocess *native_postprocess, const effect_handle_t effect, void *in_buffer, size_t in_frames)
{
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    int ret = 0;

    if (native_postprocess->src_format == native_postprocess->proc_format) {
        in_buf.frameCount = out_buf.frameCount = in_frames;
        in_buf.s32 = out_buf.s32 = (int32_t*)in_buffer;
        //do effect process
        ret = (*effect)->process(effect, &in_buf, &out_buf);
    }
    else
    {
        void *pre_out_buffer = NULL;
        size_t pre_out_frames = 0;
        pre_process_stereo(native_postprocess, in_buffer, in_frames, &pre_out_buffer, &pre_out_frames);

        //do effect process
        if (pre_out_frames != 0) {
            in_buf.frameCount = out_buf.frameCount = pre_out_frames;
            in_buf.s32 = out_buf.s32 = (int32_t*)pre_out_buffer;
            ret = (*effect)->process(effect, &in_buf, &out_buf);

            void *post_out_buf = in_buffer;
            size_t post_out_frames = in_frames;
            post_process_stereo(native_postprocess, out_buf.raw, out_buf.frameCount, post_out_buf, &post_out_frames);
            if (post_out_frames != in_frames) {
                ALOGW("%s() Warning! post_out_frames:%zu != in_frames:%zu", __func__, post_out_frames, in_frames);
            }
        }
    }

    return ret;
}

/*
* AIDL effect processing APIs
*/
void set_post_process_callback(struct aml_native_postprocess *native_postprocess, void *owner, AmlEffectCallbacks *callbacks)
{
    if (!native_postprocess) {
        ALOGE("%s() native_postprocess is NULL", __func__);
        return;
    }

    int try_count = 0;
    while (true && (try_count < 20)) {
        int ret = pthread_mutex_trylock(&native_postprocess->lock);
        try_count++;
        if (ret == 0) {
            native_postprocess->amlStreamOut = owner;
            native_postprocess->callbacks = callbacks;
            pthread_mutex_unlock(&native_postprocess->lock);
            ALOGD("%s OK, try_count:%d owner:%p callback:%p", __func__, try_count, owner, callbacks);
            break;
        } else if (ret == EBUSY) {
            usleep(100);
            ALOGD("%s pthread_mutex_trylock Busy! try_count:%d, ret:%d", __func__, try_count);
        } else {
            ALOGW("%s pthread_mutex_trylock failed! ret:%d",__func__, ret);
        }
    }
}

int aidl_vx_ext_process(struct aml_native_postprocess *native_postprocess, void *buffer, size_t bytes, audio_format_t format) {
    int ret = 0;
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    size_t src_samples = bytes / audio_bytes_per_sample(format);
    size_t proced_samples = 0;
    void *processing_buffer = buffer;
    //virtual:x using source buffer to do memmove
    //so, here should allocate enough buffer
    //TODO: The management of buffer combinations will be implemented in the underlying layer
    int buffer_need_size = bytes * 3; // src_format to proc_format need size.
    int out_frames = 0;

    if (native_postprocess->libvx_running && is_dca_channel_changed(native_postprocess)) {
        ALOGI("%s() VX_J_0 DCA changed to Multi-channels! format:%d, bytes:%d", __func__, format, bytes);
        check_dts_chmask_config(native_postprocess);
    }

    if (native_postprocess->proc_format != format) {
        buffer_need_size = src_samples * audio_bytes_per_sample(native_postprocess->proc_format);
        ret = aml_audio_check_and_realloc((void **)&native_postprocess->temp_vx_proc_buffer, &native_postprocess->temp_vx_proc_capacity, buffer_need_size);
        R_CHECK_RET(ret, "alloc temp_vx_proc_buffer size:%d fail", buffer_need_size);
        processing_buffer = native_postprocess->temp_vx_proc_buffer;
        ret = 0;
    }

    if (buffer && native_postprocess->libvx_running && (native_postprocess->effect_in_ch == 6 || native_postprocess->effect_in_ch == 8)) {
        memcpy_by_audio_format(processing_buffer, native_postprocess->proc_format, buffer, format, src_samples);
        /* do multi channel processing for dts streaming in VX */
        size_t frame_count = src_samples / native_postprocess->effect_in_ch;
        in_buf.frameCount = frame_count;
        out_buf.frameCount = frame_count;
        in_buf.s32 = out_buf.s32 = (int32_t *)processing_buffer;

        native_postprocess->callbacks->vxExtProcess(native_postprocess->amlStreamOut, in_buf.raw, (size_t)src_samples * sizeof(int32_t));

        out_frames = bytes / native_postprocess->effect_in_ch / audio_bytes_per_sample(format);
        proced_samples = out_frames * 2;   // (frameCount * effect_out_ch) For TV, Virtual:X always output 2ch.
        memcpy_by_audio_format(buffer, format, processing_buffer, native_postprocess->proc_format, proced_samples);
        if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
            aml_dump_audio_bitstreams("/data/vendor/audiohal/after_vx_processed.raw", buffer, proced_samples * audio_bytes_per_sample(format));
        }
    }

    int out_bytes = (out_frames * audio_bytes_per_sample(format) * 2 /*out channels*/);

    ALOGV("%s() format:%d inbytes:%d inframes:%d out_bytes:%d out_frames:%d", __func__, format, bytes, in_buf.frameCount, out_bytes, out_frames);
    return out_bytes;
}

int aidl_command(struct aml_native_postprocess *native_postprocess,
                    int type,
                    uint32_t cmdCode,
                    uint32_t cmdSize,
                    void* pCmdData,
                    uint32_t* replySize,
                    void* pReplyData)
{
    if (!native_postprocess->amlStreamOut || !native_postprocess->callbacks) {
        ALOGW("%s() Warning, AmlStream::process_callback is Null!", __func__);
        return -1;
    }

    int ret = 0;
    void *owner = native_postprocess->amlStreamOut;
    ret =  native_postprocess->callbacks->command(owner, type, cmdCode, cmdSize, pCmdData, replySize, pReplyData);
    return ret;
}

size_t aidl_effect_process(struct aml_native_postprocess *native_postprocess, audio_buffer_t inBuffer, audio_buffer_t outBuffer)
{
    static int32_t sLog_count = 0;
    if (!native_postprocess->amlStreamOut || !native_postprocess->callbacks) {
        if ((sLog_count == 0) || sLog_count > 50) {
            ALOGV("%s() Warning, AmlStream::process_callback is Null!", __func__);
            sLog_count = 0;
        }
        sLog_count++;
        return inBuffer.frameCount;
    }

    if ((inBuffer.raw == NULL) || (inBuffer.frameCount == 0)) {
        ALOGE("%s() Invalid buffer, addr: %p, frameCount:%zu", __func__, inBuffer.raw, inBuffer.frameCount);
        return inBuffer.frameCount;
    }

    void *owner = native_postprocess->amlStreamOut;
    size_t bytes = inBuffer.frameCount * sizeof(int32_t) /*PCM32*/ * 2 /*2 channels*/;
    void *raw = inBuffer.raw;
    native_postprocess->callbacks->process(owner, raw, bytes);
    outBuffer = inBuffer;
    //ALOGD("%s() native_postprocess frameCount:%zu", __func__, inBuffer.frameCount);
    return outBuffer.frameCount;
}

static int do_aidl_effect_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames)
{
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    int ret = 0;

    if (native_postprocess->src_format == native_postprocess->proc_format) {
        in_buf.frameCount = out_buf.frameCount = in_frames;
        in_buf.s32 = out_buf.s32 = (int32_t*)in_buffer;
        //do effect process
        ret = aidl_effect_process(native_postprocess, in_buf, out_buf);
    }
    else
    {
        void *pre_out_buffer = NULL;
        size_t pre_out_frames = 0;
        pre_process_stereo(native_postprocess, in_buffer, in_frames, &pre_out_buffer, &pre_out_frames);

        //do effect process
        if (pre_out_frames != 0) {
            in_buf.frameCount = out_buf.frameCount = pre_out_frames;
            in_buf.s32 = out_buf.s32 = (int32_t*)pre_out_buffer;

            ret = aidl_effect_process(native_postprocess, in_buf, out_buf);

            void *post_out_buf = in_buffer;
            size_t post_out_frames = in_frames;
            post_process_stereo(native_postprocess, out_buf.raw, out_buf.frameCount, post_out_buf, &post_out_frames);
            if (post_out_frames != in_frames) {
                ALOGW("%s() Warning! post_out_frames:%zu != in_frames:%zu", __func__, post_out_frames, in_frames);
            }
        }
    }

    return ret;
}

size_t aidl_audio_post_process(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format)
{
    int ret = 0, j = 0;
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    int frames = in_frames;

    if (format != AUDIO_FORMAT_PCM_16_BIT && format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGE("%s() Not support format:%x return!",__func__, format);
        return frames;
    }

    pthread_mutex_lock(&native_postprocess->lock);
    native_postprocess->src_format = format;
    ret = do_aidl_effect_process(native_postprocess, in_buffer, in_frames);
    pthread_mutex_unlock(&native_postprocess->lock);
    return frames;
}

size_t audio_post_process_all(struct aml_native_postprocess *native_postprocess, void *in_buffer, size_t in_frames, audio_format_t format) {
    int frames = in_frames;

    if (is_bootvideo_running()) {
        return frames;
    }

    frames = aidl_audio_post_process(native_postprocess, in_buffer, in_frames, format);
    frames = audio_post_process(native_postprocess, in_buffer, in_frames, format);
    return frames;
}

static int VirtualX_setparameter(struct aml_native_postprocess *native_postprocess, int target, int param, int ch_num, int cmdCode)
{
    int32_t replyData = 0;
    uint32_t replySize = sizeof(int32_t);
    uint32_t cmdSize = (int)(sizeof(effect_param_t) + sizeof(uint32_t) + sizeof(uint32_t));
    uint32_t buf32[sizeof(effect_param_t) / sizeof(uint32_t) + 2];
    effect_param_t *p = (effect_param_t *)buf32;
    effect_handle_t effect = native_postprocess->postprocessors[0].itfe;

    p->psize = sizeof(uint32_t);
    p->vsize = sizeof(uint32_t);
    *(int32_t *)p->data = param;
    *((int32_t *)p->data + 1) = ch_num;

    // aidl_command(native_postprocess,
    //         target,
    //         cmdCode,
    //         cmdSize,
    //         (void *)p,
    //         &replySize,
    //         &replyData);

    if (effect && (*effect) && (*effect)->command) {
        (*effect)->command(effect, cmdCode, cmdSize, (void *)p, &replySize, &replyData);
    }
    return replyData;
}

void VirtualX_decoder_type_config(struct aml_native_postprocess *native_postprocess, int dts_lib_type)
{
     if (native_postprocess->libvx_running) {
         VirtualX_setparameter(native_postprocess,
                                CMD_TO_AIDL_EFFECT,
                                DTS_PARAM_DECODER_TYPE,
                                dts_lib_type, EFFECT_CMD_SET_PARAM);
     }

     return;
}

void VirtualX_reset(struct aml_native_postprocess *native_postprocess)
{
     if (native_postprocess->libvx_running) {
        //VirtualX_setparameter(native_postprocess, CMD_TO_AIDL_EFFECT, 0, 0, EFFECT_CMD_RESET);
        ALOGI("Cancel VirtualX_reset!\n");
     }
     return;
}

void VirtualX_Channel_reconfig(struct aml_native_postprocess *native_postprocess, int ch_num)
{
    int ret = -1;

    if (native_postprocess->libvx_running) {
        ret = VirtualX_setparameter(native_postprocess,
                                    CMD_TO_AIDL_EFFECT,
                                    PARAM_CHANNEL_NUM,
                                    ch_num, EFFECT_CMD_SET_PARAM);
        if (ret != 0) {
            ALOGE("Set VX input channel error: channel %d, ret = %d\n", ch_num, ret);
            /* if VX can't set input mode, force dts decoder stereo output */
            if (ret == 2) {
                dca_set_out_ch_internal(2);
            }
        }
    }

    return;
}

void VirtualX_ChannelMask_reconfig(struct aml_native_postprocess *native_postprocess, uint32_t chmask)
{
    int ret = -1;

    if (native_postprocess->libvx_running) {
        ret = VirtualX_setparameter(native_postprocess,
                                    CMD_TO_AIDL_EFFECT,
                                    PARAM_IN_CHANNEL_MASK,
                                    chmask, EFFECT_CMD_SET_PARAM);
        if (ret != 0) {
            ALOGE("Set VX input channel mask error: chmask 0x%x, ret = %d\n", chmask, ret);
            /* if VX can't set input mode, force dts decoder stereo output */
            if (ret == 2) {
                dca_set_out_ch_internal(2);
            }
        }
    }

    return;
}

bool Check_VX_lib(void)
{
    void *h_libvx_handle = NULL;

    int fd = open(VIRTUALX_LICENSE_LIB_PATH, O_RDONLY);
    if (fd < 0) {
        ALOGD("%s, there isn't VX lib in (%s)", __func__, VIRTUALX_LICENSE_LIB_PATH);
        return false;
    } else {
        close(fd);
    }

    h_libvx_handle = dlopen(VIRTUALX_LICENSE_LIB_PATH, RTLD_NOW);
    if (!h_libvx_handle) {
        ALOGE("%s, fail to dlopen %s(%s)", __func__, VIRTUALX_LICENSE_LIB_PATH, dlerror());
        return false;
    } else {
        void *testSymbol = NULL;
#ifdef DTS_VX_V4_ENABLE
        testSymbol = dlsym(h_libvx_handle, "VX_V4_init");
#else
        testSymbol = dlsym(h_libvx_handle, "VX_init_api");
#endif
        dlclose(h_libvx_handle);
        h_libvx_handle = NULL;
        if (testSymbol) {
            ALOGD("%s, success to load %s", __func__, VIRTUALX_LICENSE_LIB_PATH);
            return true;
        } else {
            ALOGD("%s, fail to load %s", __func__, VIRTUALX_LICENSE_LIB_PATH);
            return false;
        }
    }
}

bool is_vendor_support_libvx(struct aml_native_postprocess *native_postprocess)
{
    return native_postprocess->libvx_running;
}


int init_vendor_post_process(struct aml_native_postprocess *native_postprocess, audio_format_t src_format)
{
    if (!native_postprocess) {
        ALOGW("%s() Warning, native_postprocess = NULL!", __func__);
        return -EINVAL;
    }

    memset(native_postprocess, 0, sizeof(struct aml_native_postprocess));
    pthread_mutex_init(&native_postprocess->lock, NULL);
    native_postprocess->src_format = src_format;
    native_postprocess->proc_format = EFFECT_PROCESSING_FORMAT;

    ALOGI("%s() source_format:0x%x proc_format:0x%x native_postprocess:%p lock:%p", __func__,
        native_postprocess->src_format, native_postprocess->proc_format, native_postprocess, &native_postprocess->lock);
    return 0;
}

void destroy_vendor_post_process(struct aml_native_postprocess *native_postprocess)
{
    if (!native_postprocess) {
        ALOGW("%s() Warning, native_postprocess = NULL!", __func__);
        return;
    }

    if (native_postprocess->temp_proc_buffer != NULL) {
        aml_audio_free(native_postprocess->temp_proc_buffer);
        native_postprocess->temp_proc_buffer = NULL;
    }

    if (native_postprocess->temp_vx_proc_buffer != NULL) {
        aml_audio_free(native_postprocess->temp_vx_proc_buffer);
        native_postprocess->temp_vx_proc_buffer = NULL;
        native_postprocess->temp_vx_proc_capacity = 0;
    }

    pthread_mutex_destroy(&native_postprocess->lock);
}

int init_vendor_process_dynamic_PEQ(struct aml_native_postprocess *native_postprocess)
{
    if (!native_postprocess || !native_postprocess->dynamic_PEQ) {
        ALOGW("%s() Warning, native_postprocess or dynamic_PEQ is NULL!", __func__);
        return -EINVAL;
    }

    if (native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable) {
        unsigned int PEQ_band = (unsigned int)native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_band;

        /* now always for stereo, 48K speaker */
        native_postprocess->dynamic_PEQ_handle = aml_peq_init(PEQ_band, 2, 48000);
        if (!native_postprocess->dynamic_PEQ_handle)
            return -EINVAL;

        /* set default peq parameters of section 0 */
        native_postprocess->volume_section_index = 0;
        for (int i = 0; i < PEQ_band; i++) {
            unsigned int fc = (unsigned int)native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].freq;
            float Gain = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].gain;
            float Q = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].Q;
            int filter_type = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].filter_type;
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 0);
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 1);
        }

        aml_peq_enable(native_postprocess->dynamic_PEQ_handle, true);
        ALOGD("%s() dynamic_PEQ is init and enable!", __func__);
    }

    return 0;
}

void release_vendor_process_dynamic_PEQ(struct aml_native_postprocess *native_postprocess)
{
    if (!native_postprocess || !native_postprocess->dynamic_PEQ)
        return;

    if (native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable)
        aml_peq_release(native_postprocess->dynamic_PEQ_handle);

    return;
}

void set_volume_dependent_PEQ(struct aml_native_postprocess *native_postprocess, int volume_index) {
    if (!native_postprocess || !native_postprocess->dynamic_PEQ || !native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_enable)
        return;

    int aml_volume_section_num = native_postprocess->dynamic_PEQ->aml_volume_section_num;
    int i = 0, current_vlume_section = 0;
    for (i = 0; i < aml_volume_section_num; i++) {
        int min_volume_index = native_postprocess->dynamic_PEQ->section_volume[i].section_min_volume_index;
        int max_volume_index = native_postprocess->dynamic_PEQ->section_volume[i].section_max_volume_index;
        if (volume_index >= min_volume_index && volume_index <= max_volume_index) {
            current_vlume_section = i;
            break;
        }
    }
    if (native_postprocess->volume_section_index != current_vlume_section) {
        unsigned int PEQ_band = (unsigned int)native_postprocess->dynamic_PEQ->aml_dynamic_PEQ_band;
        native_postprocess->volume_section_index = current_vlume_section;
        ALOGD("%s() reconfig volume dependet PEQ, volume_index = %d, section_index = %d!", __func__, volume_index, current_vlume_section);
        for (i = 0; i < PEQ_band; i++) {
            unsigned int fc = (unsigned int)native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].freq;
            float Gain = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].gain;
            float Q = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].Q;
            int filter_type = native_postprocess->dynamic_PEQ->section_volume[native_postprocess->volume_section_index].dynamic_peq[i].filter_type;
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 0);
            aml_peq_set_param(native_postprocess->dynamic_PEQ_handle, Q, Gain, fc, i, filter_type, 1);
        }
    }

    return;
}
