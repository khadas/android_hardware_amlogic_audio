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
#define LOG_TAG "audio_hw_hal_proxy_manager"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <audio_utils/channels.h>
#include <hardware/audio_alsaops.h>
#include <aml_dump_debug.h>

#include "alsa_device_profile.h"
#include "alsa_device_proxy.h"
#include "alsa_logging.h"

#include "aml_malloc_debug.h"
#include "alsa_proxy_manager.h"
#include "aml_volume_utils.h"
#include "aml_audio_ease.h"
#include "aml_android_utils.h"
#include "aml_audio_delay.h"
#include "audio_hw.h"
#include "audio_hw_utils.h"

#define MAX_PROFILES 3

#define ID_SPEAKER 0
#define ID_HEADPHONE 1
#define ID_HDMI 2

struct volume_module {
    aml_audio_ease_t *ease_handle;
    float volume;
};

static int volume_ease_processing(struct volume_module *vol_module, void *buffer, int bytes, float volume)
{
    aml_audio_ease_t *ease_handle = NULL;

    if (vol_module)
        ease_handle = vol_module->ease_handle;

    if (ease_handle == NULL) {
        return -1;
    }

    if (!is_float_equal(volume, vol_module->volume)) {
        config_volume_easing(ease_handle, ease_handle->current_volume, volume);
        vol_module->volume = volume;
    }

    aml_audio_ease_process(ease_handle, buffer, bytes, true);
    return 0;
}

static int volume_module_init(struct volume_module *vol_mod)
{
    ease_setting_t ease_setting;
    int ret = 0;

    ret = aml_audio_ease_init(&vol_mod->ease_handle);
    if (ret < 0) {
        vol_mod->ease_handle = NULL;
        return ret;
    }

    vol_mod->volume = 0.0;
    config_volume_easing(vol_mod->ease_handle, 0.0, 0.0);
    vol_mod->ease_handle->ease_status = EaseOut;

    return 0;
}

static int volume_module_deinit(struct volume_module *vol_mod)
{
    if (vol_mod == NULL)
        return -1;

    if (vol_mod->ease_handle) {
        aml_audio_ease_close(vol_mod->ease_handle);
        vol_mod->ease_handle = NULL;
    }
    return 0;
}

//#define MAX_PROXY 3
struct aml_device_proxy {
    alsa_device_proxy alsa_proxy;
    void *buffer;
    size_t buffer_size;
    audio_data_info_t *info;
    struct volume_module vol_mod;
    pthread_mutex_t pcm_lock;
};

struct aml_device_proxy *aml_proxy_array[AUDIO_USECASE_MAX] = {0};
/* real use case, default hp+spdif */
static audio_usecase_t use_case_config = USECASE_PLAYBACK_STEREO_HEADPHONE_SPDIF;
/* last use case, default hp+spdif */
static audio_usecase_t use_case_old = USECASE_PLAYBACK_STEREO_HEADPHONE_SPDIF;

// set proxy use case
void aml_proxy_set_use_case(audio_usecase_t usecase) {
    use_case_config = usecase;
    ALOGD("%s() use_case_config = %d", __func__, use_case_config);
}
// get proxy use case
audio_usecase_t aml_proxy_get_use_case(void) {
    return use_case_config;
}

void log_proxy_array(void)
{
    int i;
    for (i = 0; i < AUDIO_USECASE_MAX; i++)
        ALOGI("%s()-%d, aml device proxy %p", __func__, i, aml_proxy_array[i]);
}

alsa_device_profile alsa_profile_array[MAX_PROFILES] = {0};

/* TODO: read profiles from json or xml */
int alsa_profiles_init(int card)
{
    alsa_device_profile *profile = NULL;
    int i, retval = 0;

    for (i = 0; i < MAX_PROFILES; i++) {
        bool ret = true;

        profile = &alsa_profile_array[i];
        profile_init(profile, PCM_OUT);
        profile->card = card;
        switch (i) {
        case ID_SPEAKER:
        default:
            profile->device = 1;
            break;
        case ID_HEADPHONE:
            profile->device = 0;
            break;
        case ID_HDMI:
            profile->device = 4;
            break;
        }
        ret = profile_read_device_info(profile);
        if (!ret) {
            ALOGE("%s() id %d, fail", __func__, profile->device);
            retval = -1;
            break;
        }
    }

    return retval;
}

static void log_config(struct pcm_config *config)
{
    ALOGI("log_pcm_config() -");
    ALOGI("  channels:%d", config->channels);
    ALOGI("  rate:%d", config->rate);
    ALOGI("  period_size:%d", config->period_size);
    ALOGI("  period_count:%d", config->period_count);
    ALOGI("  format:%d", config->format);
}

struct aml_device_proxy *alsa_device_proxy_init(struct pcm_config *config, audio_usecase_t usecase)
{
    int ret = 0;
    int device = 0;
    alsa_device_proxy *proxy = NULL;
    struct aml_device_proxy *aml_proxy = NULL;
    struct pcm_config proxy_config = *config;
    alsa_device_profile *profile = NULL;

    aml_proxy = aml_audio_calloc(1, sizeof(struct aml_device_proxy));
    ALOGI("%s(): usecase:%d proxy:%p", __func__, usecase, aml_proxy);

    if (aml_proxy == NULL)
        goto err;

    if (usecase == USECASE_PLAYBACK_STEREO_HEADPHONE
        || usecase == USECASE_PLAYBACK_STEREO_SPDIF
        || usecase == USECASE_PLAYBACK_STEREO_HEADPHONE_SPDIF)
        profile = &alsa_profile_array[ID_HEADPHONE];

    if (profile == NULL) {
        goto err_profile;
    }

    proxy = (alsa_device_proxy *)aml_proxy;
    ret = proxy_prepare(proxy, profile, &proxy_config, true);
    if (ret < 0)
        goto err_profile;

    pthread_mutex_init(&aml_proxy->pcm_lock, NULL);
    // register to alsa proxy array.
    aml_proxy_array[usecase] = aml_proxy;
    log_config(&proxy_config);
    ALOGI("line: %d, usecase:%d", __LINE__, usecase);

    return aml_proxy;

err_profile:
    aml_audio_free(aml_proxy);
err:
    return NULL;
}

int alsa_device_proxy_deinit_all(void)
{
    struct aml_device_proxy *aml_proxy = NULL;
    int i;

    for (i = 0; i < AUDIO_USECASE_MAX; i++) {
        aml_proxy = aml_proxy_array[i];
        ALOGI("%s(): proxy: %p", __func__, aml_proxy);
        alsa_device_proxy_deinit(aml_proxy, i);
    }
    return 0;
}

int alsa_device_proxy_deinit(struct aml_device_proxy *aml_proxy, audio_usecase_t usecase)
{
    if (aml_proxy_array[usecase] == NULL)
        return -1;

    if (aml_proxy_array[usecase] == aml_proxy) {
        aml_proxy_array[usecase] = NULL;
        if (aml_proxy->buffer) {
            aml_audio_free(aml_proxy->buffer);
            aml_proxy->buffer = NULL;
            aml_proxy->buffer_size = 0;
        }
        pthread_mutex_destroy(&aml_proxy->pcm_lock);
        aml_audio_free(aml_proxy);
    } else {
        return -1;
    }
    return 0;
}

static struct aml_device_proxy *alsa_get_proxy(audio_usecase_t usecase)
{
    struct aml_device_proxy *aml_proxy = aml_proxy_array[usecase];
    ALOGV("%s(): line: %d usecase: %d proxy:%p",
            __func__, __LINE__, usecase, aml_proxy);

    return aml_proxy;
}

static struct aml_device_proxy *aml_proxy_start(audio_format_t in_format, audio_usecase_t usecase)
{
    struct aml_device_proxy *aml_proxy = NULL;
    alsa_device_proxy *proxy = NULL;
    int ret = 0;

    // TODO: get pcm_config from info
    struct pcm_config pcm_config = {
        .channels = 2,
        .rate = 48000,
        .period_size = 1024,
        .period_count = 4,
        .format = PCM_FORMAT_S32_LE,
    };

    if (usecase == USECASE_PLAYBACK_STEREO_HEADPHONE_SPDIF)
        pcm_config.channels = 4;
    pcm_config.format = pcm_format_from_audio_format(in_format);

    aml_proxy = alsa_device_proxy_init(&pcm_config, usecase);
    if (!aml_proxy) {
        return NULL;
    }

    volume_module_init(&aml_proxy->vol_mod);

    proxy = (alsa_device_proxy *)aml_proxy;
    proxy->alsa_config.period_size = pcm_config.period_size;
    proxy->alsa_config.period_count = pcm_config.period_count;

    ret = proxy_open(proxy);
    if (ret < 0) {
        proxy_close(proxy);
        alsa_device_proxy_deinit(aml_proxy, usecase);
        ALOGE("proxy open failed");
        return NULL;
    }
    use_case_old = usecase;
    ALOGD("%s(), proxy open pass proxy: %p, pcm handle: %p", __func__, proxy, proxy->pcm);

    return aml_proxy;
}

#define AML_OUT_HEADPHONE 0
#define AML_OUT_SPDIF 1

static bool aml_proxy_get_dts_spdif_data(char *buffer, int bytes)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    struct aml_stream_out *dts_active_stream = NULL;

    if (!adev || !buffer || bytes <= 0) {
        ALOGE("%s: adev=%p buffer=%p bytes=%d invalid param", __func__, adev, buffer, bytes);
        return false;
    }

    if (adev->active_outputs[STREAM_RAW_DIRECT]) {
        dts_active_stream = adev->active_outputs[STREAM_RAW_DIRECT];
    } else if (adev->active_outputs[STREAM_RAW_HWSYNC]) {
        dts_active_stream = adev->active_outputs[STREAM_RAW_HWSYNC];
    }

    if (dts_active_stream && !is_dts_format(dts_active_stream->hal_internal_format)) {
        dts_active_stream = NULL;
    }

    if (adev->dts_x.status && adev->dts_lib_type == eDTSXLib && dts_active_stream && adev->useAudioMixer) {
        dtsx_dec_t *p_dtsx = (dtsx_dec_t *)(dts_active_stream->aml_dec);
        if (p_dtsx && get_buffer_read_space(&p_dtsx->spdif_ring_buffer) >= (int)bytes) {
            ring_buffer_read(&p_dtsx->spdif_ring_buffer, ((unsigned char* )(buffer)), bytes);
            if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
                aml_dump_audio_bitstreams("/data/vendor/audiohal/audio_port_dts_spdif.raw", buffer, bytes);
            }
        }
    }

    return true;
}

static int aml_proxy_process_write(struct aml_device_proxy *aml_proxy, const void *buffer, size_t bytes)
{
    if (!aml_proxy || !buffer) {
        ALOGE("%s: aml_proxy or input buffer is NULL", __func__);
        return -1;
    }

    alsa_device_proxy *proxy = (alsa_device_proxy *)aml_proxy;
    audio_data_info_t *info = aml_proxy->info;
    int src_ch = audio_channel_count_from_out_mask(info->channel_mask);
    /* sink_ch must be multiple of src_ch*/
    int sink_ch = aml_proxy->alsa_proxy.alsa_config.channels;
    int to_write_bytes = bytes;
    int sample_size = audio_bytes_per_sample(info->audio_format);
    char *sink = aml_proxy->buffer;
    int enable_dump = get_debug_value(AML_DUMP_AUDIOHAL_TV);
    int data_lane_num = 0;
    int ret = 0;

    if (src_ch != 2 || (sink_ch != 2 && sink_ch != 4)) {
        ALOGE("%s(), invalid src_ch:%d sink_ch: %d", __func__, src_ch, sink_ch);
        return -1;
    }

    data_lane_num = sink_ch / src_ch;
    to_write_bytes = bytes * data_lane_num;
    if (aml_proxy->buffer_size < to_write_bytes) {
        ALOGD("%s(), realloc %d, former size: %zu", __func__, to_write_bytes, aml_proxy->buffer_size);
        ret = aml_audio_check_and_realloc(&aml_proxy->buffer, &aml_proxy->buffer_size, to_write_bytes);
        if (ret) {
            ALOGE("%s(), no memory", __func__);
            return ret;
        }
        sink = aml_proxy->buffer;
        aml_proxy->buffer_size = to_write_bytes;
    }

    /* volume process for different use case */
    if (USECASE_PLAYBACK_STEREO_HEADPHONE_SPDIF == aml_proxy_get_use_case()) {
        /* lane 0: headphone; lane 1: spdif/arc */
        for (int i = 0; i < data_lane_num; i++) {
            memcpy(sink + i * bytes, buffer, bytes);
            if (i == AML_OUT_HEADPHONE)
                volume_ease_processing(&aml_proxy->vol_mod, sink, bytes, info->hp_volume);
            else if (i == AML_OUT_SPDIF) {
                if (!aml_proxy_get_dts_spdif_data(sink + bytes, (int)bytes)) {
                    AM_LOGW("Failed to get DTS SPDIF data, size: %zu", bytes);
                }
                aml_audio_delay_process(AML_DELAY_OUTPORT_SPDIF_PCM, sink + bytes, bytes, info->audio_format, 48000, 2);
                apply_volume(info->spdif_volume, sink + bytes, sample_size, bytes);
            }
        }
    } else {
        memcpy(sink, buffer, bytes);
        /* just lane 0: headphone */
        if (USECASE_PLAYBACK_STEREO_HEADPHONE == aml_proxy_get_use_case())
            volume_ease_processing(&aml_proxy->vol_mod, sink, bytes, info->hp_volume);
        /* just lane 0: spddif/arc */
        if (USECASE_PLAYBACK_STEREO_SPDIF == aml_proxy_get_use_case()) {
            if (!aml_proxy_get_dts_spdif_data(sink, (int)bytes)) {
                AM_LOGW("Failed to get DTS SPDIF data, size: %zu", bytes);
            }
            aml_audio_delay_process(AML_DELAY_OUTPORT_SPDIF_PCM, sink, bytes, info->audio_format, 48000, 2);
            apply_volume(info->spdif_volume, sink, sample_size, bytes);
        }
    }

    /* interleave the headphone and spdif data */
    if (sink_ch == 4)
        adjust_channels_non_destructive(sink, src_ch, sink, sink_ch, sample_size, bytes);

    if (enable_dump) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/proxy_adjusted.pcm", sink, to_write_bytes);
    }

    pthread_mutex_lock(&aml_proxy->pcm_lock);
    ret = proxy_write(proxy, sink, to_write_bytes);
    pthread_mutex_unlock(&aml_proxy->pcm_lock);

    return ret;
}

int alsa_proxy_write(const void *buffer, size_t bytes, audio_data_info_t *info)
{
    audio_usecase_t usecase = aml_proxy_get_use_case();
    struct aml_device_proxy *aml_proxy = alsa_get_proxy(usecase);
    int ret = 0;

    if (info == NULL) {
        ALOGE("%s(), data info is NULL.", __func__);
        return -1;
    }

    if (info->target_audio_device_out != AUDIO_DEVICE_OUT_WIRED_HEADPHONE)
        return -1;

    // close old proxy if usecase change to free hw resource
    if (use_case_old != usecase) {
        struct aml_device_proxy *aml_proxy_old = alsa_get_proxy(use_case_old);
        if (aml_proxy_old) {
            volume_module_deinit(&aml_proxy_old->vol_mod);
            proxy_close((alsa_device_proxy *)aml_proxy_old);
            alsa_device_proxy_deinit(aml_proxy_old, use_case_old);
        }
        use_case_old = usecase;
    }

    /* skip proxy start if usecase invalid or none */
    if (usecase <= USECASE_PLAYBACK_NONE)
        return -1;

    if (aml_proxy == NULL || ((alsa_device_proxy *)aml_proxy)->pcm == NULL) {
        aml_proxy = aml_proxy_start(info->audio_format, usecase);
        if (aml_proxy == NULL) {
            ALOGE("%s(), aml_proxy_start failed.", __func__);
            return -1;
        }
    }

    aml_proxy->info = info;
    ret = aml_proxy_process_write(aml_proxy, buffer, bytes);
    return ret;
}
#if ANDROID_PLATFORM_SDK_VERSION < 36
// android16 SDK API level = 36
static int proxy_stop(alsa_device_proxy *proxy)
{
    int ret = 0;

    ALOGD("proxy_stop() [pcm:%p]", proxy->pcm);
    if (proxy->pcm != NULL)
        ret = pcm_stop(proxy->pcm);

    return ret;
}
#endif
int alsa_proxy_stop(audio_data_info_t *info)
{
    audio_usecase_t usecase = aml_proxy_get_use_case();
    struct aml_device_proxy *aml_proxy = alsa_get_proxy(usecase);
    alsa_device_proxy *proxy = (alsa_device_proxy *)aml_proxy;
    int ret = 0;

    if (proxy == NULL || proxy->pcm == NULL) {
        ALOGW("%s(), alsa proxy not ready.", __func__);
        return 0;
    }

    if (info->target_audio_device_out != AUDIO_DEVICE_OUT_WIRED_HEADPHONE)
        return -1;

    if (aml_proxy) {
        pthread_mutex_lock(&aml_proxy->pcm_lock);
        ret = proxy_stop(proxy);
        pthread_mutex_unlock(&aml_proxy->pcm_lock);
    }
    ALOGD("%s(), alsa proxy raw2pcm restart: %d.", __func__, ret);

    return ret;
}

int alsa_proxy_close(audio_data_info_t *info)
{
    audio_usecase_t usecase = aml_proxy_get_use_case();
    struct aml_device_proxy *aml_proxy = alsa_get_proxy(usecase);

    if (info->target_audio_device_out != AUDIO_DEVICE_OUT_WIRED_HEADPHONE)
        return -1;

    if (aml_proxy) {
        volume_module_deinit(&aml_proxy->vol_mod);
        ALOGD("alsa_proxy_close aml_proxy:%p", aml_proxy);
        proxy_close((alsa_device_proxy *)aml_proxy);
        alsa_device_proxy_deinit(aml_proxy, usecase);
    }
    return 0;
}
