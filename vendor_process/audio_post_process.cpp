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
#include <cstdint>
#include <cutils/bitops.h>
#include <system/audio-hal-enums.h>
#include <time.h>
#include <inttypes.h>
#include <sys/queue.h>
#include <string.h>
#include <memory>

extern "C" {
#include "audio_eq_drc_parser.h"
#include "audio_post_process.h"
#include "aml_dec_api.h"
#include "aml_dtshd_dec_api.h"
#include "aml_dtsx_dec_api.h"
#include "aml_effects_util.h"
#include "aml_audio_nonms12_render.h"
#include "audio_hw_utils.h"
#include "aml_dts_chmask_table.h"
#include "aml_volume_ease.h"
#include "audio_hw_resource_def.h"
#include "aml_audio_types_def.h"
#include "aml_effect_fade_in_out.h"
#include "aml_effect_param.h"
}

#include "AmlEffectInfo.hpp"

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

//#define ENABLE_ALL_EFFECTS_DUMP    1


bool Check_VX_lib(void);
static inline uint32_t get_aq_speaker_layout_channels_l(struct aml_native_postprocess *native_postprocess);
static void update_effect_states_on_fade_out(void* context);
int aml_audio_trigger_fade_ex(struct aml_native_postprocess *native_postprocess, int silence_duration_ms, int fade_out_duration_ms, int fade_in_duration_ms);

static struct effect_insert_seq_desc Effect_Insert_Seq_List[] = {
    {
        .type = EFFECT_TYPE_VIRTUAL_X,
        .seq = 0, /* insert on the head of Effect chain */
        .name = "VirtualX",
        .isSupportMultiChannel = true,
    },
    {
        .type = EFFECT_TYPE_HPEQ,
        .seq = 3,
        .name = "Hpeq",
        .isSupportMultiChannel = false,
    },
    {
        .type = EFFECT_TYPE_BALANCE,
        .seq = 6,
        .name = "Balance",
        .isSupportMultiChannel = true,
    },
    {
        .type = EFFECT_TYPE_TREBLEBASE,
        .seq = 4,
        .name = "TrebleBass",
        .isSupportMultiChannel = false,
    },
    {
        .type = EFFECT_TYPE_DBX,
        .seq = -1,
        .name = "DBX",
        .isSupportMultiChannel = false,
    },
    {
        .type = EFFECT_TYPE_DPE,
        .seq = 2,
        .name = "DPE",
        .isSupportMultiChannel = true,
    },
    {
        .type = EFFECT_TYPE_MS12_V2_DAP,
        .seq = 1,
        .name = "MS12v2 DAP",
        .isSupportMultiChannel = true,
    },
    {
        .type = EFFECT_TYPE_VIRTUAL_SURROUND,
        .seq = 5,
        .name = "Virtualsurround",
        .isSupportMultiChannel = false,
    },
};


/*
* AIDL effect processing APIs
*/
void set_post_process_callback(struct aml_native_postprocess *native_postprocess, void *owner, AmlEffectCallbacks *callbacks)
{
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


/*
* Basic APIs
*/
struct effect_insert_seq_desc *find_effect_insert_desc_by_name(const char* name)
{
    for (int i= 0; i < ARRAY_SIZE(Effect_Insert_Seq_List); i++) {
        if (strncmp(name, Effect_Insert_Seq_List[i].name, strlen(Effect_Insert_Seq_List[i].name)) == 0) {
            return &Effect_Insert_Seq_List[i];
        }
    }
    return NULL;
}

static void dump_effect_info_list(struct aml_native_postprocess *native_postprocess)
{
    ALOGD("--- Dump effect info list ---");
    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
        AmlPostEffect *temp = (AmlPostEffect *)native_postprocess->post_effects[i];
        ALOGD("\ti:%d effect:%s index:%d", i, temp->getName(), temp->getIndex());
    }
}

void update_effect_info_list(struct aml_native_postprocess *native_postprocess)
{
    int insert_index = -1;
    int num_postprocessors = native_postprocess->num_postprocessors;
    if (num_postprocessors <= 1) {
        return;
    }
    AmlPostEffect *newEffect = (AmlPostEffect *)native_postprocess->post_effects[num_postprocessors - 1];
    //If the effect is not dev by amlogic then insert it to the list tail
    if (newEffect->getInsertDesc() == NULL) {
        ALOGW("%s() warning, idesc = NULL not impl by AML, return!", __func__);
        return;
    }

    if (newEffect->getInsertDesc()->seq < 0 || num_postprocessors <= 1) {
        return;
    }

    //adjust insert sequence
    for (int i = 0; i < num_postprocessors; i++) {
        AmlPostEffect *tempEffect = (AmlPostEffect *)native_postprocess->post_effects[i];
        if (!tempEffect->getInsertDesc()) {
            insert_index = tempEffect->getIndex();
            continue;
        }

        if (tempEffect->getInsertDesc() && tempEffect->getInsertDesc()->seq < 0) {
            insert_index = tempEffect->getIndex();
            break;
        }

        if (tempEffect->getInsertDesc() && newEffect->getInsertDesc()->seq < tempEffect->getInsertDesc()->seq) {
            insert_index = tempEffect->getIndex();
            break;
        }
    }

    //swap old effect with new effect by insert index
    if (insert_index >= 0 && insert_index < num_postprocessors) {
        AmlPostEffect *tailEffect = (AmlPostEffect *)native_postprocess->post_effects[num_postprocessors -1];
        for (int i = num_postprocessors - 1; i > insert_index; i--) {
            native_postprocess->post_effects[i] = native_postprocess->post_effects[i - 1];
        }
        native_postprocess->post_effects[insert_index] = tailEffect;
        for (int i = 0; i < num_postprocessors; i++) {
            AmlPostEffect *tempEffect = (AmlPostEffect *)native_postprocess->post_effects[i];
            tempEffect->setIndex(i);
        }

        newEffect = (AmlPostEffect *)native_postprocess->post_effects[insert_index];
        ALOGD("%s() Adjust seq! effect:%s new_index:%d old_index:%d", __func__,
            newEffect->getInsertDesc()->name, newEffect->getIndex(), num_postprocessors - 1);
    }

    //newEffect->dump();
}

int aml_add_audio_effect(struct aml_native_postprocess *native_postprocess, effect_handle_t effect, audio_port_handle_t port_handle)
{
    int status = 0;
    effect_descriptor_t desc;
    bool isAdded = false;
    const struct effect_insert_seq_desc *insert_desc = nullptr;
    AmlPostEffect * newPostEffect = nullptr;

    if (native_postprocess->num_postprocessors >= MAX_POSTPROCESSORS) {
        status = -ENOSYS;
        ALOGW("%s() warning, num_postprocessors > MAX_POSTPROCESSORS", __func__);
        return status;
    }

    status = (*effect)->get_descriptor(effect, &desc);
    if (status != 0) {
        ALOGW("%s: failed to get_descriptor() for effect: %p",__func__, effect);
        goto exit;
    }

    /* save audio effect handle in audio hal. if it is saved, skip this. */
    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
        AmlPostEffect *temp = (AmlPostEffect *)native_postprocess->post_effects[i];
        if (temp->isSameEffectHandle(effect)) {
            status = 0;
            ALOGW("%s() Warning, effect:%s already added!", __func__, desc.name);
            isAdded = true;
            break;
        }
    }
    if (isAdded) {
        goto exit;
    }

    insert_desc = find_effect_insert_desc_by_name(desc.name);
    if (insert_desc == NULL) {
        ALOGW("%s() warning, Not find Effect:%s in Amlgic effect list!", __func__, desc.name);
    }

    newPostEffect = new AmlPostEffect(desc.name,effect, insert_desc, port_handle, 0);
    if (newPostEffect == NULL) {
        ALOGE("%s() Failed to allocate AmlPostEffect, Effect: %s", __func__, desc.name);
        goto exit;
    }

    //Todo: each effect or special effect
    //newPostEffect->checkAndsetOutputChannelInfo(&effectOutBufferInfo);

    native_postprocess->post_effects[native_postprocess->num_postprocessors] = newPostEffect;
    native_postprocess->num_postprocessors++;
    update_effect_info_list(native_postprocess);

    if (newPostEffect->isDTSVx()) {
        native_postprocess->mVirtualxEffect = newPostEffect;
    } else if (newPostEffect->isHpeq()) {
        native_postprocess->mHpeqEffect = newPostEffect;
    }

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
    AmlPostEffect *rmEffect = NULL;

    if (native_postprocess->num_postprocessors <= 0) {
        status = -ENOSYS;
        goto exit;
    }

    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
        if (found) {
            native_postprocess->post_effects[i - 1] = native_postprocess->post_effects[i];
            continue;
        }

        AmlPostEffect *temp = (AmlPostEffect *)native_postprocess->post_effects[i];
        if (temp->isSameEffectHandle(effect)) {
            rmEffect = (AmlPostEffect *)native_postprocess->post_effects[i];
            status = 0;
            found = true;
        }
    }

    if (status != 0) {
        goto exit;
    }

    if (rmEffect->isDTSVx()) {
        native_postprocess->mVirtualxEffect = nullptr;
    } else if (rmEffect->isHpeq()) {
        native_postprocess->mHpeqEffect = nullptr;
    }

    delete rmEffect;
    native_postprocess->post_effects[native_postprocess->num_postprocessors - 1] = NULL;
    native_postprocess->num_postprocessors--;
    status = (*effect)->get_descriptor(effect, &desc);
    //update exist effect array offset
    for (int i = 0; i < native_postprocess->num_postprocessors; i++) {
         AmlPostEffect * temp = (AmlPostEffect *)native_postprocess->post_effects[i];
        temp->setIndex(i);
    }

exit:
#ifdef DEBUG_ENABLE_DUMP_EFFECT_INFO
    dump_effect_info_list(native_postprocess);
#endif
    ALOGI("%s() ret:%d effect:%s handle:%p port:%d num_postprocessors:%d", __FUNCTION__, status,
        (status == 0 ? desc.name : "null"), effect, port_handle, native_postprocess->num_postprocessors);
    return status;
}

bool byPassVirtualx_l(struct aml_native_postprocess *native_postprocess)
{
    if (!native_postprocess->libvx_running) {
        ALOGW("Warning: VirtualX is not running!");
        return true;
    }

    //check dual effect mode setting
    const int dualEffectMode = native_postprocess->effect_ctrl.effect_mode;
    if (dualEffectMode == EFFECT_MODE_DAP || dualEffectMode == EFFECT_MODE_OFF) {
        return true;
    }

    if ((dualEffectMode == EFFECT_MODE_AUTO) && !(native_postprocess->effect_ctrl.is_dts)) {
        return true;
    }
    return false;
}

int audio_VX_post_process(struct aml_native_postprocess *native_postprocess,
                            void *in_buffer,
                            size_t frame_count,
                            struct aml_effect_buffer_info *sourceBufferInfo,
                            struct aml_effect_buffer_info *outBufferInfo)
{
    AmlPostEffect *virtualXEffect = (AmlPostEffect *)native_postprocess->mVirtualxEffect;
    int ret = 0;
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    int source_channels = sourceBufferInfo->channels;
    int effect_out_ch = virtualXEffect->getOutChNum();

    //copy sourceBufferInfo to outBufferInfo
    //update outBufferInfo.channels by virtualx process
    *outBufferInfo = *sourceBufferInfo;

    //ALOGD("+%s: sourceFrom:%s sourceChannel:%d effectOutCh:%d", __func__, aml_audio_effect_source_enum_to_string(sourceBufferInfo->sourceType), source_channels, effect_out_ch);
    int speakerLayoutChannels = get_aq_speaker_layout_channels_l(native_postprocess);
    if (effect_out_ch != speakerLayoutChannels) {
        struct aml_effect_buffer_info newOutBufferInfo = *sourceBufferInfo;
        newOutBufferInfo.channels = speakerLayoutChannels;
        newOutBufferInfo.channelMask = audio_channel_out_mask_from_count(speakerLayoutChannels);
        ret = virtualXEffect->checkAndsetOutputChannelInfo(&newOutBufferInfo);
        if (ret != 0) {
            ALOGW("%s() Failed set virtualx output channel:%d", __func__, speakerLayoutChannels);
            return frame_count;
        }
    }

    effect_out_ch = virtualXEffect->getOutChNum();
    if (effect_out_ch != speakerLayoutChannels) {
        ALOGW("%s Skip VX process, vxOutputChannels:%d != speakerLayoutChannels:%d",
                __func__, virtualXEffect->getOutChNum() , speakerLayoutChannels);
        return frame_count;
    }

    if (virtualXEffect->isDtsVxInputChannelChanged(sourceBufferInfo)) {
        struct aml_effect_buffer_info newInputBufferInfo = virtualXEffect->getNewVxInputChanneInfo(sourceBufferInfo);
        ret = virtualXEffect->checkAndsetInputChannelInfo(&newInputBufferInfo);
        if (ret != 0) {
            ALOGW("%s() Failed set virtualx input channel:%d", __func__, source_channels);
            return frame_count;
        }
    }

    /* If platform not install MS12: The processing pipeline is executed in two separate passes.
    * 1st time do vx processing: DTS Decoder -> M ch -> VX process - 2ch
    * 2nd time only do basic processing: submix -> 2 ch -> post process
    */
    if (virtualXEffect->getInChNum() != source_channels) {
        ALOGD("%s: skip virtualx process, dataChannels:%d != inputChannels:%d",
             __func__, source_channels, virtualXEffect->getInChNum());
        return frame_count;
    }

    in_buf.frameCount = frame_count;
    out_buf.frameCount = frame_count;
    in_buf.s32 = out_buf.s32 = (int32_t *)in_buffer;
    ret = virtualXEffect->process(&in_buf, &out_buf, sourceBufferInfo);
    if (ret < 0) {
        ALOGW("%s: Warning: Effect::process() failed!", __func__);
        return frame_count;
    }

    outBufferInfo->channels = effect_out_ch;
    outBufferInfo->channelMask = audio_channel_out_mask_from_count(effect_out_ch);
    outBufferInfo->frameSize = effect_out_ch * audio_bytes_per_sample(outBufferInfo->format);
    outBufferInfo->frameCount = frame_count;

    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
        char filePathName[256] = {0};
        snprintf(filePathName, 256, "/data/vendor/audiohal/after_vx_processed_src%d_data_%dch.raw", source_channels, effect_out_ch);
        size_t out_bytes =  frame_count * effect_out_ch * audio_bytes_per_sample(outBufferInfo->format);
        aml_dump_audio_bitstreams(filePathName, in_buffer, out_bytes);
    }

    //ALOGD("-%s: sourceFrom:%s sourceChannel:%d effectOutCh:%d", __func__, aml_audio_effect_source_enum_to_string(sourceBufferInfo->sourceType), source_channels, effect_out_ch);
    return frame_count;
}

void set_post_process_bypass(struct aml_native_postprocess *native_postprocess, bool bypassed) {
    if (native_postprocess->bypass_post_process == bypassed) {
        AM_LOGI("bypassed:%d is same as current, no need to update!", bypassed);
        return;
    }

    pthread_mutex_lock(&native_postprocess->lock);
    if (native_postprocess->bypass_post_process && !bypassed) {
        aml_audio_trigger_fade_ex(native_postprocess, 50, 0, 100);
    }
    AM_LOGI("bypassed:%d -> %d", native_postprocess->bypass_post_process, bypassed);
    native_postprocess->bypass_post_process = bypassed;
    pthread_mutex_unlock(&native_postprocess->lock);
}

int aml_audio_post_process(struct aml_native_postprocess *native_postprocess,
                            void *in_buffer,
                            size_t frame_count,
                            float volume,
                            int dev,
                            struct aml_effect_buffer_info *sourceBufferInfo,
                            struct aml_effect_buffer_info *outBufferInfo)
{
    *outBufferInfo = *sourceBufferInfo;
    //ALOGD("+%s: inCh:%d  outCh:%d num:%d", __func__, sourceBufferInfo->channels, outBufferInfo->channels, native_postprocess->num_postprocessors);

    if (is_bootvideo_running()) {
        return frame_count;
    }

    if (sourceBufferInfo->format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGE("%s() unsupport format:%x return!", __func__, sourceBufferInfo->format);
        return frame_count;
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
        char filePathName[256] = {0};
        snprintf(filePathName, 256, "/data/vendor/audiohal/before_post_process_%d_ch.raw", sourceBufferInfo->channels);
        size_t out_bytes =  frame_count *  sourceBufferInfo->channels * audio_bytes_per_sample(sourceBufferInfo->format);
        aml_dump_audio_bitstreams(filePathName, in_buffer, out_bytes);
    }

    pthread_mutex_lock(&native_postprocess->lock);
    if (native_postprocess->num_postprocessors == 0 || native_postprocess->bypass_post_process) {
        if (dev == OUTPORT_SPEAKER) {
            struct audio_data_info dataInfo = {
                .audio_format = sourceBufferInfo->format,
                .channels = (uint32_t)sourceBufferInfo->channels,
                .sample_rate = 48000,
            };
            int bytes = sourceBufferInfo->frameSize * sourceBufferInfo->frameCount;
            volume_ease_process(native_postprocess, dev, in_buffer, bytes, volume, &dataInfo);
        }

        if (native_postprocess->bypass_post_process) {
            int speakerLayoutChannels = get_aq_speaker_layout_channels_l(native_postprocess);
            if (sourceBufferInfo->channels != speakerLayoutChannels) {
                AM_LOGD("bypass post process! source_channel:%d -> speakerLayoutChannels:%d", sourceBufferInfo->channels, speakerLayoutChannels);
                outBufferInfo->channels = speakerLayoutChannels;
                outBufferInfo->channelMask = audio_channel_out_mask_from_count(speakerLayoutChannels);
                outBufferInfo->frameSize = speakerLayoutChannels * audio_bytes_per_sample(outBufferInfo->format);
                outBufferInfo->frameCount = frame_count;
            }
        }
        pthread_mutex_unlock(&native_postprocess->lock);
        return frame_count;
    }

    AmlPostEffect *virtualXEffect = (AmlPostEffect *)native_postprocess->mVirtualxEffect;
    if (virtualXEffect) {
        if (native_postprocess->effect_ctrl.vx_switch) {
            virtualXEffect->updateInputChannelMask();
            native_postprocess->effect_ctrl.vx_switch = false;
        }
        if (!byPassVirtualx_l(native_postprocess)) {
            //Only do vx processing for multi-channel output from DCA in none-ms12 render path
            //Basic processing called after mixing
            uint32_t dcaChannels = virtualXEffect->getDtsDcaChannels();
            if (dcaChannels != virtualXEffect->getInChNum()) {
                virtualXEffect->updateInputChannelMask();
            }
            if (dcaChannels > 2/*ch*/ && sourceBufferInfo->sourceType == AUDIO_SOURCE_DTS) {
                //ALOGD("From DTS: DCA channel:%d sourceChannel:%d", virtualXEffect->getDtsDcaChannels(), sourceBufferInfo->channels);
                audio_VX_post_process(native_postprocess, in_buffer, frame_count, sourceBufferInfo, outBufferInfo);
                pthread_mutex_unlock(&native_postprocess->lock);
                return frame_count;
            }

            if (dcaChannels <= 2) {
                //ALOGD("From None: DCA channel:%d sourceChannel:%d", virtualXEffect->getDtsDcaChannels(), sourceBufferInfo->channels);
                audio_VX_post_process(native_postprocess, in_buffer, frame_count, sourceBufferInfo, outBufferInfo);
            }
        } else {
            virtualXEffect->flush();
        }
    }

    // only do vx multi-channel process and vx process output 2 channel
    // basic 2ch processing called after mixing
    //if (outBufferInfo->channels == 2 && sourceBufferInfo->channels > 2) {
    //    pthread_mutex_unlock(&native_postprocess->lock);
    //    return frame_count;
    //}

    int ret = 0, j = 0;
    audio_buffer_t in_buf;
    audio_buffer_t out_buf;
    in_buf.frameCount = out_buf.frameCount = frame_count;
    in_buf.raw = out_buf.raw = in_buffer;
    struct aml_effect_buffer_info basicInBufferInfo = *outBufferInfo;
    //basic AQ processing
    for (j = 0; j < native_postprocess->num_postprocessors; j++) {
        AmlPostEffect *effect =(AmlPostEffect *) native_postprocess->post_effects[j];
        if (effect->isDTSVx() || effect->isHpeq() || effect->isDap()) {
            continue;
        }

        if (basicInBufferInfo.channels > 2 && !effect->isSupportMultiChannel()) {
            continue;
        }

        if (effect->isInputChannelChanged(&basicInBufferInfo)) {
            ret = effect->checkAndsetInputChannelInfo(&basicInBufferInfo);
            if (ret != 0) {
                ALOGW("%s: Effect:%s failed to reconfig channel info!", __func__, effect->getName());
                continue;
            }
        }

        ret = effect->process(&in_buf, &out_buf, &basicInBufferInfo);
        if (ret < 0 || out_buf.frameCount != frame_count) {
            ALOGE("postprocess failed! ret:%d inFrames:%zu outFrames:%zu", ret, frame_count, out_buf.frameCount);
        }

#if ENABLE_ALL_EFFECTS_DUMP
        if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
            size_t out_bytes =  basicInBufferInfo.frameSize * basicInBufferInfo.frameCount;
            char filePathName[256] = {0};
            snprintf(filePathName, 256, "/data/vendor/audiohal/after_basic_effect_%s_%dch.raw", effect->getName(), basicInBufferInfo.channels);
            aml_dump_audio_bitstreams(filePathName, out_buf.raw, out_bytes);
        }
#endif
    }

    //third party effect process
    aidl_effect_process(native_postprocess, in_buf, out_buf);

    //do volume ease process before HPEQ if exist
    if (dev == OUTPORT_SPEAKER) {
        struct audio_data_info dataInfo = {
            .audio_format = basicInBufferInfo.format,
            .channels = (uint32_t)basicInBufferInfo.channels,
            .sample_rate = 48000,
        };
        int bytes = basicInBufferInfo.frameSize * basicInBufferInfo.frameCount;
        volume_ease_process(native_postprocess, dev, in_buf.raw, bytes, volume, &dataInfo);
    }

    AmlPostEffect *hpeqEffect = (AmlPostEffect *)native_postprocess->mHpeqEffect;
    if (hpeqEffect && basicInBufferInfo.channels == 2) { //Todo: Hpeq support multi-channel
        if (hpeqEffect->isInputChannelChanged(&basicInBufferInfo)) {
            ret = hpeqEffect->checkAndsetInputChannelInfo(&basicInBufferInfo);
            if (ret != 0) {
                ALOGW("%s: Effect:%s failed to reconfig channel info!", __func__, hpeqEffect->getName());
            }
        }

        ret = hpeqEffect->process(&in_buf, &out_buf, &basicInBufferInfo);
        if (ret < 0 || out_buf.frameCount != frame_count) {
            ALOGE("Hpeq::process() failed! ret:%d inFrames:%zu outFrames:%zu", ret, frame_count, out_buf.frameCount);
        }
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
        size_t out_bytes =  basicInBufferInfo.frameSize * basicInBufferInfo.frameCount;
        aml_dump_audio_bitstreams("/data/vendor/audiohal/after_post_processed.raw", out_buf.raw, out_bytes);
    }

    // Debug log to verify fade processing is called
    if (native_postprocess->fade_in_out) {
        // ALOGD("[FADE_OUT_IN] %s: calling aml_audio_fade_in_out_process with %d frames",
        //       __func__, outBufferInfo->frameCount);
        aml_audio_fade_in_out_process((aml_fade_handle_t*)native_postprocess->fade_in_out,
                                     out_buf.raw, outBufferInfo->channels,
                                     outBufferInfo->format, outBufferInfo->frameCount);
    } else {
        // ALOGW("[FADE_OUT_IN] %s: fade_in_out is NULL, skipping fade processing", __func__);
    }

    //ALOGD("-%s: inCh:%d  outCh:%d", __func__, sourceBufferInfo->channels, outBufferInfo->channels);
    pthread_mutex_unlock(&native_postprocess->lock);
    return frame_count;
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

static inline uint32_t get_aq_speaker_layout_channels_l(struct aml_native_postprocess *native_postprocess)
{
    if (native_postprocess->speaker_layout_channels <= 8 && native_postprocess->speaker_layout_channels >= 2 ) {
        return native_postprocess->speaker_layout_channels;
    } else {
        return 2;
    }
}

void set_aq_speaker_layout(struct aml_native_postprocess *native_postprocess, uint32_t speaker_layout_chmask)
{
    ALOGD("+%s: speaker_layout_chmask = 0x%x",__FUNCTION__, speaker_layout_chmask);
    pthread_mutex_lock(&native_postprocess->lock);
    int speaker_out_channels = popcount(speaker_layout_chmask);
    if (speaker_out_channels <= 8 && speaker_out_channels >= 2 ) {
        native_postprocess->speaker_layout_chmask = speaker_layout_chmask;
        native_postprocess->speaker_layout_channels = speaker_out_channels;
        ALOGI("-%s: speaker_layout_chmask: 0x%x, channels:%d", __func__, native_postprocess->speaker_layout_chmask, native_postprocess->speaker_layout_channels);
    } else {
        native_postprocess->speaker_layout_chmask = AUDIO_CHANNEL_OUT_STEREO;
        native_postprocess->speaker_layout_channels = 2;
        ALOGW("-%s: Invalid speaker_layout_chmask: 0x%x, use default: 0x%x", __func__, speaker_layout_chmask, native_postprocess->speaker_layout_chmask);
    }
    pthread_mutex_unlock(&native_postprocess->lock);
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
    native_postprocess->src_format = src_format;
    native_postprocess->proc_format = EFFECT_PROCESSING_FORMAT;
    pthread_mutex_init(&native_postprocess->lock, NULL);

    aml_audio_fade_io_config_t fade_io_config = {48000, 2, AUDIO_FORMAT_PCM_32_BIT};
    native_postprocess->fade_in_out = aml_audio_fade_in_out_open(fade_io_config);

    // Set effect state update function for fade-out completion
    if (native_postprocess->fade_in_out != NULL) {
        aml_fade_handle_t* fade_handle = (aml_fade_handle_t*)native_postprocess->fade_in_out;

        // Set the effect state update function
        aml_audio_fade_set_effect_update_func(fade_handle,
                                             update_effect_states_on_fade_out,
                                             native_postprocess);
    } else {
        ALOGW("%s() failed to create fade effect", __func__);
    }

    ALOGI("%s() src_format:0x%x", __func__, src_format);
    return 0;
}

void destroy_vendor_post_process(struct aml_native_postprocess *native_postprocess)
{
    if (!native_postprocess) {
        ALOGW("%s() Warning, native_postprocess = NULL!", __func__);
        return;
    }

    if (native_postprocess->fade_in_out != NULL) {
        aml_audio_fade_in_out_close((aml_fade_handle_t*)native_postprocess->fade_in_out);
        native_postprocess->fade_in_out = NULL;
    }

    pthread_mutex_destroy(&native_postprocess->lock);
}

/* Effect state update function for fade-out completion */
static void update_effect_states_on_fade_out(void* context) {
    struct aml_native_postprocess *native_postprocess = (struct aml_native_postprocess *)context;
    if (!native_postprocess) {
        return;
    }

    // This function is called by the fade effect module when fade-out completes.
    // It updates effect enable states based on their fade state.
    // Note: This should be called from the fade effect's context, not holding its mutex,
    // to avoid deadlock with native_postprocess->lock.

    ALOGD("[FADE_OUT_IN] %s: updating effect states after fade-out", __func__);

    // We need to acquire the lock to safely access effect states
    // But careful: This could cause deadlock if called while holding fade effect mutex
    // The fade effect module ensures this is called without holding its mutex
    pthread_mutex_lock(&native_postprocess->lock);
    for (int j = 0; j < native_postprocess->num_postprocessors; j++) {
        AmlPostEffect *effect = (AmlPostEffect *)native_postprocess->post_effects[j];
        uint32_t fade_state = 0;
        effect->getParam((uint32_t)PARAM_POST_EFFECT_FADE_STATE, fade_state);
        if (fade_state == PARAM_FADE_STATE_IN) {
            effect->setParam(PARAM_POST_EFFECT_ENABLE, 1);
        } else if (fade_state == PARAM_FADE_STATE_OUT) {
            effect->setParam(PARAM_POST_EFFECT_ENABLE, 0);
        }
    }
    pthread_mutex_unlock(&native_postprocess->lock);
}

/* Helper function to trigger fade effect directly */
int aml_audio_trigger_fade(struct aml_native_postprocess *native_postprocess, audio_msg_type_t type,
                        int duration_ms) {
    if (!native_postprocess || !native_postprocess->fade_in_out) {
        return -EINVAL;
    }

    if (type != MSG_TYPE_FADE_OUT_IN) {
        return -EINVAL;
    }

    // Directly trigger fade effect (no message queue)
    aml_fade_handle_t* fade_handle = (aml_fade_handle_t*)native_postprocess->fade_in_out;

    // Set user context so fade handle can access audio device for command worker
    // Use native_postprocess->adev if available, which should be set during initialization
    // If adev is not set, try to use amlStreamOut as fallback
    void *user_context = NULL;
    if (native_postprocess->adev) {
        user_context = native_postprocess->adev;
        ALOGD("[FADE_OUT_IN] %s: Setting user context to adev=%p", __func__, user_context);
    } else {
        ALOGW("[FADE_OUT_IN] %s: Cannot set user context for fade effect - command worker may not work", __func__);
    }
    aml_audio_fade_set_user_context(fade_handle, user_context);
    return aml_audio_fade_in_out_trigger(fade_handle, duration_ms);
}

int aml_audio_trigger_fade_ex(struct aml_native_postprocess *native_postprocess, int silence_duration_ms, int fade_out_duration_ms, int fade_in_duration_ms) {
    if (!native_postprocess || !native_postprocess->fade_in_out) {
        return -EINVAL;
    }

    // Directly trigger fade effect (no message queue)
    aml_fade_handle_t* fade_handle = (aml_fade_handle_t*)native_postprocess->fade_in_out;

    // Set user context so fade handle can access audio device for command worker
    // Use native_postprocess->adev if available, which should be set during initialization
    // If adev is not set, try to use amlStreamOut as fallback
    void *user_context = NULL;
    if (native_postprocess->adev) {
        user_context = native_postprocess->adev;
        ALOGD("[FADE_OUT_IN] %s: Setting user context to adev=%p", __func__, user_context);
    } else {
        ALOGW("[FADE_OUT_IN] %s: Cannot set user context for fade effect - command worker may not work", __func__);
    }
    aml_audio_fade_set_user_context(fade_handle, user_context);
    return aml_audio_fade_in_out_trigger_ex(fade_handle, silence_duration_ms, fade_out_duration_ms, fade_in_duration_ms);
}