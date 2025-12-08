/*
* Copyright 2023 Amlogic Inc. All rights reserved.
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

#define LOG_TAG "[AUDIO_AI][Wrapper] aml_audio_loudness"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdbool.h>
#include <dlfcn.h>
#include <cutils/log.h>

#include "audio_utils/channels.h"
#include "audio_post_process.h"
#include "aml_ringbuffer.h"
#include "aml_audio_loudness.h"
#include "audio_hw_utils.h"
#include <audio_utils/format.h>

#define AUDIO_DLC_DUMP_INPUT               "/data/vendor/audiohal/input_audio_loudness.pcm"
#define AUDIO_DLC_DUMP_OUTPUT               "/data/vendor/audiohal/output_audio_loudness.pcm"
#define AUDIO_DLC_DUMP_BEFORE               "/data/vendor/audiohal/before_audio_loudness.pcm"
#define AUDIO_DLC_DUMP_AFTER               "/data/vendor/audiohal/after_audio_loudness.pcm"

#define AUDIO_DLC_FRAMECOUNT                (512)   // Unit: frames, 10.667ms
#define MAX_AUDIO_DLC_CHANNEL               (6)

#define LOUDNESS_MODE_OFF                   (0)
#define LOUDNESS_MODE_LOW                   (1)
#define LOUDNESS_MODE_MEDIUM                (2)
#define LOUDNESS_MODE_HIGH                  (3)

#define MIN_TARGET_LOUDNESS_GAIN            (-34.0)
#define MAX_TARGET_LOUDNESS_GAIN            (-14.0)
#define UNUSED(x) (void)(x)

struct audio_config_base DEFAULT_DLC_PROCESSING_CONFIG = {
    .sample_rate = 48000,
    .channel_mask = AUDIO_CHANNEL_OUT_STEREO,
    .format = AUDIO_FORMAT_PCM_FLOAT,
};

//############ IVA Audio DLC library APIs #############//
static int iva_libraries_open(audio_dlc_libraries_context_t *ivaLibContext, const char *lib_path)
{
    void* dl_handle = dlopen(lib_path, RTLD_NOW);
    if (!dl_handle) {
        ALOGE("%s() dlopen() %s error:%s", __func__, lib_path, dlerror());
        return -EINVAL;
    }

    ivaLibContext->iva_init = dlsym(dl_handle, "aai_iva_dlc_init");
    if (!ivaLibContext->iva_init) {
        ALOGE("%s() dlsym() aai_iva_dlc_init error:%s", __func__, dlerror());
        goto exit;
    }

    ivaLibContext->iva_deinit = dlsym(dl_handle, "aai_iva_dlc_deinit");
    if (!ivaLibContext->iva_deinit) {
        ALOGE("%s() dlsym() aai_iva_dlc_deinit error:%s", __func__, dlerror());
        goto exit;
    }

    ivaLibContext->iva_process = dlsym(dl_handle, "aai_iva_dlc_process");
    if (!ivaLibContext->iva_process) {
        ALOGE("%s() dlsym() aai_iva_dlc_process error:%s", __func__, dlerror());
        goto exit;
    }

    ivaLibContext->iva_param_set = dlsym(dl_handle, "aai_iva_dlc_param_set");
    if (!ivaLibContext->iva_param_set) {
        ALOGE("%s() dlsym() aai_iva_dlc_param_set error:%s", __func__, dlerror());
        goto exit;
    }

    ivaLibContext->iva_param_get = dlsym(dl_handle, "aai_iva_dlc_param_get");
    if (!ivaLibContext->iva_param_get) {
        ALOGE("%s() dlsym() aai_iva_dlc_param_get error:%s", __func__, dlerror());
        goto exit;
    }

    ivaLibContext->dl_handle = dl_handle;
    ALOGI("%s() parse iva library symbol SUCCESS!", __func__);
    return 0;

exit:
    ivaLibContext->dl_handle = NULL;
    dlclose(dl_handle);
    return -EINVAL;
}

static int iva_libraries_close(audio_dlc_libraries_context_t *ivaLibContext)
{
    /* Clear DLC API function pointers that are present in the context */
    if (ivaLibContext->iva_init) {
        ivaLibContext->iva_init = NULL;
    }
    if (ivaLibContext->iva_param_set) {
        ivaLibContext->iva_param_set = NULL;
    }
    if (ivaLibContext->iva_param_get) {
        ivaLibContext->iva_param_get = NULL;
    }
    if (ivaLibContext->iva_process) {
        ivaLibContext->iva_process = NULL;
    }
    if (ivaLibContext->iva_deinit) {
        ivaLibContext->iva_deinit = NULL;
    }

    /* Close the dynamic library handle if opened */
    if (ivaLibContext->dl_handle) {
        dlclose(ivaLibContext->dl_handle);
        ivaLibContext->dl_handle = NULL;
    }
    return 0;
}

static int aml_audio_loudness_deinit(aml_audio_loudness_module_t *pAudioDlcModule)
{
    ALOGV("%s, enter", __func__);
    if (!pAudioDlcModule) {
        ALOGE("%s() audio_loudness_handle is NULL, return!", __func__);
        return -1;
    }

    if (pAudioDlcModule->process_in_buffer) {
        free(pAudioDlcModule->process_in_buffer);
        pAudioDlcModule->process_in_buffer = NULL;
    }
    if (pAudioDlcModule->process_out_buffer) {
        free(pAudioDlcModule->process_out_buffer);
        pAudioDlcModule->process_out_buffer = NULL;
    }
    if (pAudioDlcModule->process_pick_buffer) {
        free(pAudioDlcModule->process_pick_buffer);
        pAudioDlcModule->process_pick_buffer = NULL;
    }
    pAudioDlcModule->process_buffer_size = 0;

    ring_buffer_release(&pAudioDlcModule->input_rbuffer);
    ring_buffer_release(&pAudioDlcModule->output_rbuffer);

    audio_dlc_libraries_context_t *pstIvaDlcHandle = &pAudioDlcModule->iva_lib_context;
    if (pstIvaDlcHandle->iva_handle) {
        pstIvaDlcHandle->iva_deinit(pstIvaDlcHandle->iva_handle);
        pstIvaDlcHandle->iva_handle = NULL;
    }

    iva_libraries_close(pstIvaDlcHandle);

    free(pAudioDlcModule);
    return 0;
}

void * aml_open_audio_loudness_module(audio_config_base_t *audio_config, int32_t channel_width)
{
    /* only support 48K 16 or 32bit audio processing */
    if (!audio_config || audio_config->sample_rate != 48000 ||
        (audio_config->format != AUDIO_FORMAT_PCM_FLOAT && audio_config->format != AUDIO_FORMAT_PCM_32_BIT && audio_config->format != AUDIO_FORMAT_PCM_16_BIT)) {
        ALOGE("%s() invalid param(sampleRate:%d format:%x) for audio dlc", __func__, audio_config->sample_rate, audio_config->format);
        return NULL;
    }

    int ret = 0;
    aml_audio_loudness_module_t *pAudioDlcModule = (aml_audio_loudness_module_t *)calloc(1, sizeof(aml_audio_loudness_module_t));
    if (!pAudioDlcModule) {
        ALOGE("%s malloc error", __func__);
        return NULL;
    }

    ALOGD("%s() audio_config, format:0x%x rate:%d", __func__, audio_config->format, audio_config->sample_rate);

    memcpy(&pAudioDlcModule->audio_config, audio_config, sizeof(audio_config_base_t));
    pAudioDlcModule->channel_width = channel_width;
    pAudioDlcModule->process_channel_width = channel_width > MAX_AUDIO_DLC_CHANNEL ? MAX_AUDIO_DLC_CHANNEL : channel_width;
    pAudioDlcModule->channel_mask = audio_config->channel_mask;

    pAudioDlcModule->stDlcParam.sample_rate = audio_config->sample_rate;
    pAudioDlcModule->stDlcParam.num_channels = pAudioDlcModule->process_channel_width;
    pAudioDlcModule->stDlcParam.frame_size = AUDIO_DLC_FRAMECOUNT;
    pAudioDlcModule->stDlcParam.in_interleave = 1;
    pAudioDlcModule->stDlcParam.out_interleave = 1;
    pAudioDlcModule->stDlcParam.target_loudness = -30;

    // iva library dlopen/dlsym
    audio_dlc_libraries_context_t *pAudioDlcLibContext = &pAudioDlcModule->iva_lib_context;
    ret = iva_libraries_open(pAudioDlcLibContext, AUDIO_AI_LIB_PATH);
    if (ret < 0) {
        ret = iva_libraries_open(pAudioDlcLibContext, AUDIO_AI_LIB64_PATH);
    }
    if (ret < 0) {
        free(pAudioDlcModule);
        pAudioDlcModule = NULL;
        ALOGI("%s() exit, dlopen() failed!", __func__);
        return NULL;
    }

    pAudioDlcLibContext->iva_handle = pAudioDlcLibContext->iva_init(&pAudioDlcModule->stDlcParam);
    if (pAudioDlcLibContext->iva_handle == NULL) {
        ALOGE("%s() aai_iva_dlc_init() failed!", __func__);
        goto _exit;
    }

    int processing_sample_size = audio_bytes_per_sample(DEFAULT_DLC_PROCESSING_CONFIG.format);
    int buffer_size = AUDIO_DLC_FRAMECOUNT * processing_sample_size * MAX_AUDIO_DLC_CHANNEL;
    if (ring_buffer_init(&pAudioDlcModule->input_rbuffer, buffer_size * 2)) {
        goto _exit;
    }

    if (ring_buffer_init(&pAudioDlcModule->output_rbuffer, buffer_size * 2)) {
        goto _exit;
    }

    // FIXME: alloc buffer according to audio_config. But now fixed size due to the iva performance.
    pAudioDlcModule->process_buffer_size = buffer_size;
    pAudioDlcModule->process_in_buffer = calloc(1, pAudioDlcModule->process_buffer_size);
    if (pAudioDlcModule->process_in_buffer == NULL) {
        ALOGE("calloc for audio DLC process in buffer failed");
        goto _exit;
    }
    pAudioDlcModule->process_out_buffer = calloc(1, pAudioDlcModule->process_buffer_size);
    if (pAudioDlcModule->process_out_buffer == NULL) {
        ALOGE("calloc for audio DLC process out buffer failed");
        goto _exit;
    }
    pAudioDlcModule->process_pick_buffer = calloc(1, pAudioDlcModule->process_buffer_size);
    if (pAudioDlcModule->process_pick_buffer == NULL) {
        ALOGE("calloc for audio DLC process pick buffer failed");
        goto _exit;
    }

    pAudioDlcModule->music_gain = 0.0;

    ALOGI("%s() success, ret = %d", __func__, ret);
    return pAudioDlcModule;

_exit:
    if (pAudioDlcModule) {
        aml_audio_loudness_deinit(pAudioDlcModule);
        pAudioDlcModule = NULL;
    }
    ALOGI("%s() Failed to exit, ret = %d", __func__, ret);
    return NULL;
}


int aml_close_audio_loudness_module(void *loudness)
{
    ALOGD("%s, enter", __func__);
    if (!loudness) {
        ALOGE("%s() audio_loudness_handle is NULL!", __func__);
        return -1;
    }

    aml_audio_loudness_module_t *pDlcModule = (aml_audio_loudness_module_t *)loudness;
    aml_audio_loudness_deinit(pDlcModule);
    return 0;
}

int aml_set_audio_loudness_enable(void *loudness, bool enable)
{
    ALOGD("%s, enable:%d", __func__, enable);
    if (!loudness) {
        ALOGE("%s() audio_loudness_handle is NULL!", __func__);
        return -1;
    }

    aml_audio_loudness_module_t *pAudioDlcModule = (aml_audio_loudness_module_t *)loudness;

    if (enable) {
        ring_buffer_reset(&pAudioDlcModule->input_rbuffer);
        ring_buffer_reset(&pAudioDlcModule->output_rbuffer);
    }

    pAudioDlcModule->enable = enable;
    return 0;
}

int aml_get_audio_loudness_enable(void *handler)
{
    ALOGV("%s, enter", __func__);
    if (!handler) {
        ALOGE("%s() audio_loudness_handle is NULL!", __func__);
        return 0;
    }

    aml_audio_loudness_module_t *pAudioDlcModule = (aml_audio_loudness_module_t *)handler;
    return pAudioDlcModule->enable;
}

int aml_set_audio_loudness_gain(void *handler, int mode)
{
    if (!handler) {
        ALOGE("%s() audio_loudness_handle is NULL!", __func__);
        return -1;
    }

    int param_gain = mode;
    if (param_gain > MAX_TARGET_LOUDNESS_GAIN || param_gain < MIN_TARGET_LOUDNESS_GAIN) {
        return -1;
    }

    ALOGD("%s() mode:%d param_gain:%d", __func__, mode, param_gain);

    aml_audio_loudness_module_t *pAudioDlcModule = (aml_audio_loudness_module_t *)handler;
    audio_dlc_libraries_context_t *pAudioDlcLibContext = &pAudioDlcModule->iva_lib_context;
    pAudioDlcModule->gain = param_gain;
    pAudioDlcModule->stDlcParam.target_loudness = param_gain;
    pAudioDlcLibContext->iva_param_set(pAudioDlcLibContext->iva_handle, &pAudioDlcModule->stDlcParam);
    return 0;
}

int aml_update_audio_loudness_volume(void *handler, int32_t music_gain)
{
    if (!handler) {
        ALOGE("%s() audio_loudness_handle is NULL!", __func__);
        return -1;
    }

    aml_audio_loudness_module_t *pAudioDlcModule = (aml_audio_loudness_module_t *)handler;
    if (pAudioDlcModule->music_gain != music_gain) {
        float volume_gain = (float)music_gain / 100;
        pAudioDlcModule->volume_gain = DbToAmpl(volume_gain);
        pAudioDlcModule->compensation_gain = DbToAmpl(-1*volume_gain);
        ALOGD("%s, volume change from %ddB to %ddB, volume gain = %f, compensation gain = %f", __func__, pAudioDlcModule->music_gain/100,
            music_gain/100, pAudioDlcModule->volume_gain, pAudioDlcModule->compensation_gain);
        pAudioDlcModule->music_gain = music_gain;
    }
    return 0;
}

int check_and_realloc_buffer(aml_audio_loudness_module_t *pAudioDlcModule, int data_bytes)
{
    int processing_sample_size = audio_bytes_per_sample(DEFAULT_DLC_PROCESSING_CONFIG.format);
    int processing_frame_size = processing_sample_size * pAudioDlcModule->channel_width;
    int processing_byte = AUDIO_DLC_FRAMECOUNT * processing_frame_size;
    struct ring_buffer *input_rbuffer = &pAudioDlcModule->input_rbuffer;
    struct ring_buffer *output_rbuffer = &pAudioDlcModule->output_rbuffer;

    if (get_buffer_write_space(input_rbuffer) < data_bytes + processing_byte) {
        if (ring_buffer_realloc(input_rbuffer, (data_bytes + processing_byte) * 2) < 0) {
            ALOGE("realloc ringbuffer(%d) for audio loudness failed", (data_bytes + processing_byte) * 2);
            return -1;
        }
        ALOGI("realloc input_ringbuffer for audio loudness success, new size:%d", input_rbuffer->size);
    }

    if (get_buffer_write_space(output_rbuffer) < data_bytes) {
        if (ring_buffer_realloc(output_rbuffer, (data_bytes + processing_byte) * 2) < 0) {
            ALOGE("realloc ringbuffer(%d) for audio loudness failed", (data_bytes + processing_byte) * 2);
            return -1;
        }
        ALOGI("realloc output_ringbuffer for audio loudness failed, new size:%d", output_rbuffer->size);
    }

    return 0;
}

/* Data Pipeline Flow
* 1.Input Buffer (inBuf) → [Format Conversion: Source Format → IVA Processing Format] → Processing Input Buffer (u8ProcessingInBuf)
* 2.Processing Input Buffer (u8ProcessingInBuf) → Input Ring Buffer (ringInBuffer)
    ,until the buffer size meets the IVA single processing data size requirement
* 3.Input Ring Buffer → Processing Input Buffer (u8ProcessingInBuf) → IVA Core Processing → Output Ring Buffer (ringOutBuffer)
    ,until the cached frame count meets the frame count requirement of Output Buffer (outBuf)
* 4.Output Ring Buffer (ringOutBuffer) → Processed Output Buffer (u8ProcessedOutBuf) → [Inverse Format Conversion: IVA Processing Format → Target Format] → Output Buffer (outBuf)
*/
int aml_audio_loudness_module_process(void *handle, audio_buffer_t *inBuf, audio_buffer_t *outBuf)
{
    if (!handle || !inBuf || !outBuf) {
        ALOGV("%s() line:%d Warning! handle:%p inBuf:%p outBuf:%p", __func__, __LINE__, handle, inBuf, outBuf);
        return -EINVAL;
    }

    aml_audio_loudness_module_t *pAudioDlcModule = (aml_audio_loudness_module_t *)handle;
    audio_dlc_libraries_context_t *pAudioDlcLibContext = &pAudioDlcModule->iva_lib_context;

    audio_format_t source_format = pAudioDlcModule->audio_config.format;
    int nInputChannels = pAudioDlcModule->channel_width;
    int nProcessChannels = pAudioDlcModule->process_channel_width;
    audio_channel_mask_t channel_mask = pAudioDlcModule->channel_mask;
    uint32_t inframeCount = inBuf->frameCount;
    const int32_t source_sample_size = audio_bytes_per_sample(source_format);
    uint32_t source_frame_size = source_sample_size * nInputChannels;
    uint32_t source_data_bytes = source_frame_size * inframeCount;
    unsigned char *u8SourceRawBuf = inBuf->u8;

    if (get_debug_value(AML_DUMP_AUDIOHAL_AIAUDIO)) {
        aml_dump_audio_bitstreams(AUDIO_DLC_DUMP_INPUT, inBuf->raw, source_data_bytes);
    }

    if (!pAudioDlcModule->enable) {
        if (inBuf->raw != outBuf->raw) {
            memcpy(outBuf->raw, inBuf->raw, source_data_bytes);
        }
        return 0;
    }

    if (channel_mask != pAudioDlcModule->audio_config.channel_mask) {
        ALOGI("channel mask is changed from 0x%x to 0x%x", pAudioDlcModule->audio_config.channel_mask, pAudioDlcModule->channel_mask);
        pAudioDlcModule->audio_config.channel_mask = pAudioDlcModule->channel_mask;
    }

    aai_iva_dlc_input_t t_dlc_input;
    aai_iva_dlc_output_t t_dlc_output;
    struct ring_buffer *input_rbuffer = &pAudioDlcModule->input_rbuffer;
    struct ring_buffer *output_rbuffer = &pAudioDlcModule->output_rbuffer;
    unsigned char *u8ProcessingInBuf = (unsigned char *)pAudioDlcModule->process_in_buffer;
    unsigned char *u8ProcessedOutBuf = (unsigned char *)pAudioDlcModule->process_out_buffer;
    unsigned char *u8ProcessingPickBuf = (unsigned char *)pAudioDlcModule->process_pick_buffer;

    int processing_sample_size = audio_bytes_per_sample(DEFAULT_DLC_PROCESSING_CONFIG.format);
    int processing_frame_size = processing_sample_size * nProcessChannels;
    int processing_source_bytes = processing_frame_size * inBuf->frameCount;
    //IVA's single-process data size
    int processing_byte = AUDIO_DLC_FRAMECOUNT * processing_frame_size;

    adjust_channels(u8SourceRawBuf, pAudioDlcModule->channel_width, u8ProcessingPickBuf,
                    pAudioDlcModule->process_channel_width, source_sample_size, source_data_bytes);

    ALOGV("source_frame_size:%d source_data_bytes:%d processing_frame_size:%d processing_source_bytes:%d processing_byte:%d",
        source_frame_size, source_data_bytes, processing_frame_size, processing_source_bytes, processing_byte);

    if (check_and_realloc_buffer(pAudioDlcModule, processing_source_bytes) < 0 ) {
        ALOGE("%s() realloc ring buffer failed!", __func__);
        return 0;
    }

    //1.source format convert
    memcpy_by_audio_format(u8ProcessingInBuf, DEFAULT_DLC_PROCESSING_CONFIG.format,
                          u8ProcessingPickBuf, source_format, inBuf->frameCount * nProcessChannels);

    //2.send processing data to ring buffer
    ring_buffer_write(input_rbuffer, u8ProcessingInBuf, processing_source_bytes, UNCOVER_WRITE);

    while (get_buffer_read_space(input_rbuffer) >= processing_byte) {
        ring_buffer_read(input_rbuffer, u8ProcessingInBuf, processing_byte);

        t_dlc_input.samples =(float *) u8ProcessingInBuf;
        t_dlc_input.frame_size = AUDIO_DLC_FRAMECOUNT;
        t_dlc_input.num_channels = nProcessChannels;

        t_dlc_output.samples = (float *)u8ProcessedOutBuf;
        t_dlc_output.frame_size = AUDIO_DLC_FRAMECOUNT;
        t_dlc_output.num_channels = nProcessChannels;

        int32_t processing_samples = processing_byte / processing_sample_size;

        // unify the input to full scale
        if (pAudioDlcModule->music_gain < 0 && pAudioDlcModule->music_gain > -6000) {
            apply_volume_float(pAudioDlcModule->compensation_gain, t_dlc_input.samples, processing_samples);
        }

        if (get_debug_value(AML_DUMP_AUDIOHAL_AIAUDIO)) {
            aml_dump_audio_bitstreams(AUDIO_DLC_DUMP_BEFORE, u8ProcessingInBuf, processing_byte);
        }

        //3.IVA processing
        pAudioDlcLibContext->iva_process(pAudioDlcLibContext->iva_handle, &t_dlc_input, &t_dlc_output);
        // ALOGD("input_frame_size:%d output_frame_size:%d", t_dlc_input.frame_size, t_dlc_output.frame_size);

        if (get_debug_value(AML_DUMP_AUDIOHAL_AIAUDIO)) {
            aml_dump_audio_bitstreams(AUDIO_DLC_DUMP_AFTER, u8ProcessedOutBuf, processing_byte);
        }

        if (pAudioDlcModule->music_gain < 0 && pAudioDlcModule->music_gain > -6000) {
            apply_volume_float(pAudioDlcModule->volume_gain, t_dlc_output.samples, processing_samples);
        }

        ring_buffer_write(output_rbuffer, u8ProcessedOutBuf, processing_byte, UNCOVER_WRITE);
    }

    //4.Inverse Format Conversion
    int dest_out_bytes = outBuf->frameCount * processing_frame_size;
    if (get_buffer_read_space(output_rbuffer) >= dest_out_bytes) {
        ring_buffer_read(output_rbuffer, u8ProcessedOutBuf, dest_out_bytes);
        memcpy_by_audio_format(u8ProcessingPickBuf, source_format, u8ProcessedOutBuf,
                               DEFAULT_DLC_PROCESSING_CONFIG.format, outBuf->frameCount * nProcessChannels);
        adjust_selected_channels(u8ProcessingPickBuf, pAudioDlcModule->process_channel_width, outBuf->raw,
                                 pAudioDlcModule->channel_width, source_sample_size, dest_out_bytes);
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_AIAUDIO)) {
        aml_dump_audio_bitstreams(AUDIO_DLC_DUMP_OUTPUT, outBuf->raw, source_data_bytes);
    }

    return 0;
}
