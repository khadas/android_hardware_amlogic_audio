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

#define LOG_TAG "audio_hw_hal_alsamgr"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <system/audio.h>
#include <hardware/audio.h>
#include <tinyalsa/asoundlib.h>
#include <inttypes.h>
#include <cutils/properties.h>

#include "audio_hw.h"
#include "alsa_manager.h"
#include "audio_hw_utils.h"
#include "alsa_device_parser.h"
#include "dolby_lib_api.h"
#include "aml_audio_stream.h"
#include "alsa_config_parameters.h"
#include "aml_audio_timer.h"
#include "audio_hwsync_wrap.h"
#include "aml_hfp.h"
#include "audio_hw_ms12_common.h"
#include "aml_config_data.h"
#include "tv_patch_ctrl.h"
#include "audio_hal_debug.h"
#include "audio_hw_resource_mgr.h"
#include "aml_audio_device_manager.h"
#include "aml_hwmixer_manager.h"
#include "audio_hw_resource_mgr.h"
#include "aml_volume_utils.h"

#define AML_ZERO_ADD_MIN_SIZE 1024

/* raw->pcm switch: mute then fade-in to avoid pop after pcm_stop */
#define RAW2PCM_MUTE_TIME_MS   1000
#define RAW2PCM_FADEIN_TIME_MS 50
#define RAW2PCM_SM_MAX_CH      8

#define AUDIO_EAC3_FRAME_SIZE 16
#define AUDIO_AC3_FRAME_SIZE 4
#define AUDIO_TV_PCM_FRAME_SIZE 32
#define AUDIO_DEFAULT_PCM_FRAME_SIZE 4

#define MAX_AVSYNC_GAP (10*90000)
#define MAX_AVSYNC_WAIT_TIME (3*1000*1000)

#define ALSA_DELAY_THRESHOLD_MS    (32)
// Compensate : MS12 mixer size(256 sample) + DD output, sometimes dd will underrun.
#define ALSA_DELAY_COMPENSATE_MS   (10)

#define ALSA_OUTPUT_PCM_FILE     "/data/vendor/audiohal/alsa_pcm_write.raw"
#define ALSA_OUTPUT_SPDIF_FILE   "/data/vendor/audiohal/alsa_spdif_write"


/* 0: alsa auge. 1: alsa non auge. */
/* speaker, spdif, headphone, other. refer aml_audio_out_dev_type_e.*/
aml_audio_out_dev_type_e alsa_out_ch_mask[2][AML_AUDIO_OUT_DEV_TYPE_BUTT] = {
    {AML_AUDIO_OUT_DEV_TYPE_SPDIF, AML_AUDIO_OUT_DEV_TYPE_SPEAKER, AML_AUDIO_OUT_DEV_TYPE_HEADPHONE, AML_AUDIO_OUT_DEV_TYPE_OTHER},
    {AML_AUDIO_OUT_DEV_TYPE_SPEAKER, AML_AUDIO_OUT_DEV_TYPE_SPDIF, AML_AUDIO_OUT_DEV_TYPE_HEADPHONE, AML_AUDIO_OUT_DEV_TYPE_OTHER},
};


static int aml_audio_get_alsa_debug() {
    int debug_flag = 0;
    debug_flag = get_debug_value(AML_DEBUG_AUDIOHAL_ALSA);
    return debug_flag;
}

enum {
    RAW2PCM_SM_IDLE = 0,
    RAW2PCM_SM_MUTE,
    RAW2PCM_SM_FADEIN,
};

static void raw2pcm_sm_restart(struct aml_audio_device *adev, unsigned int rate)
{
    if (adev == NULL || rate == 0) {
        return;
    }
    /* New stop interrupts any in-progress mute/fade and restarts from mute */
    adev->raw2pcm_sm_state = RAW2PCM_SM_MUTE;
    adev->raw2pcm_sm_frames_done = 0;
    int mute_ms = property_get_int32("vendor.media.audio.raw2pcm.mute_ms", RAW2PCM_MUTE_TIME_MS);
    adev->raw2pcm_sm_mute_frames = rate * mute_ms / 1000;
    adev->raw2pcm_sm_fade_frames = rate * RAW2PCM_FADEIN_TIME_MS / 1000;
    if (adev->raw2pcm_sm_mute_frames == 0) {
        adev->raw2pcm_sm_mute_frames = 1;
    }
    if (adev->raw2pcm_sm_fade_frames == 0) {
        adev->raw2pcm_sm_fade_frames = 1;
    }
    ALOGI("%s restart mute_frames=%u fade_frames=%u rate=%u",
          __func__, adev->raw2pcm_sm_mute_frames, adev->raw2pcm_sm_fade_frames, rate);
}

static void raw2pcm_sm_process(struct aml_audio_device *adev, void *buffer, size_t bytes,
                               int channels, int sample_size)
{
    uint8_t *p;
    size_t frame_size;
    size_t total_frames;
    size_t offset_frames = 0;

    if (adev == NULL || buffer == NULL || bytes == 0 ||
        channels <= 0 || sample_size <= 0 ||
        adev->raw2pcm_sm_state == RAW2PCM_SM_IDLE) {
        return;
    }

    frame_size = (size_t)channels * (size_t)sample_size;
    if (frame_size == 0 || (bytes % frame_size) != 0) {
        return;
    }
    total_frames = bytes / frame_size;
    p = (uint8_t *)buffer;

    while (offset_frames < total_frames && adev->raw2pcm_sm_state != RAW2PCM_SM_IDLE) {
        if (adev->raw2pcm_sm_state == RAW2PCM_SM_MUTE) {
            size_t remain = adev->raw2pcm_sm_mute_frames - adev->raw2pcm_sm_frames_done;
            size_t n = total_frames - offset_frames;
            if (n > remain) {
                n = remain;
            }
            memset(p + offset_frames * frame_size, 0, n * frame_size);
            adev->raw2pcm_sm_frames_done += n;
            offset_frames += n;
            if (adev->raw2pcm_sm_frames_done >= adev->raw2pcm_sm_mute_frames) {
                adev->raw2pcm_sm_state = RAW2PCM_SM_FADEIN;
                adev->raw2pcm_sm_frames_done = 0;
                ALOGI("%s MUTE -> FADEIN", __func__);
            }
        } else if (adev->raw2pcm_sm_state == RAW2PCM_SM_FADEIN) {
            float last_vol[RAW2PCM_SM_MAX_CH];
            float next_vol[RAW2PCM_SM_MAX_CH];
            float vol_start;
            float vol_end;
            size_t remain = adev->raw2pcm_sm_fade_frames - adev->raw2pcm_sm_frames_done;
            size_t n = total_frames - offset_frames;
            int fade_ch = channels;
            int i;

            if (n > remain) {
                n = remain;
            }
            vol_start = (float)adev->raw2pcm_sm_frames_done / (float)adev->raw2pcm_sm_fade_frames;
            vol_end = (float)(adev->raw2pcm_sm_frames_done + n) / (float)adev->raw2pcm_sm_fade_frames;
            if (vol_end > 1.0f) {
                vol_end = 1.0f;
            }

            if (fade_ch > RAW2PCM_SM_MAX_CH) {
                /* uncommon path: apply average gain for the whole chunk */
                apply_volume((vol_start + vol_end) * 0.5f,
                             p + offset_frames * frame_size,
                             sample_size, (int)(n * frame_size));
            } else {
                for (i = 0; i < fade_ch; i++) {
                    last_vol[i] = vol_start;
                    next_vol[i] = vol_end;
                }
                apply_volume_fade(last_vol, next_vol, p + offset_frames * frame_size,
                                  sample_size, fade_ch, (int)(n * frame_size));
            }
            adev->raw2pcm_sm_frames_done += n;
            offset_frames += n;
            if (adev->raw2pcm_sm_frames_done >= adev->raw2pcm_sm_fade_frames) {
                adev->raw2pcm_sm_state = RAW2PCM_SM_IDLE;
                adev->raw2pcm_sm_frames_done = 0;
                ALOGI("%s FADEIN -> IDLE", __func__);
            }
        } else {
            break;
        }
    }
}

static size_t pcm_write_insert_zero(struct pcm *pcm, size_t bytes) {
    if (bytes != 0 && pcm != NULL) {
        int ret = 0;
        void *zero = aml_audio_malloc(bytes);
        if (zero == NULL) {
            ALOGE("%s:%d, pcm_read fail, ret:%#x, error info:%s",
                __func__, __LINE__, ret, strerror(errno));
            return -1;
        }
        memset(zero, 0, bytes);
        ret = pcm_write(pcm, zero, bytes);
        if (ret < 0) {
            const char *err_str = pcm_get_error(pcm);
            ALOGE("%s alsa write fail when drop, err=%s", __func__, err_str);
            /* if pcm is in suspend status, we should prepare then write */
            if (strstr(err_str, "pipe") > 0)
                pcm_ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE);
        }
        aml_audio_free(zero);
    }
    return 0;
}

static void alsa_write_rate_control(struct audio_stream_out *stream, size_t write_frames, audio_format_t out_format) {

    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    size_t frame_size = audio_stream_out_frame_size(stream);
    int mutex_lock_status = 0;
    struct snd_pcm_status status;
    int sample_rate = MM_FULL_POWER_SAMPLING_RATE;
    int rate_multiply = 1;
    uint64_t sleep_frame_ms = 0;
    uint64_t delay_threshold_ms = 0;
    snd_pcm_sframes_t frames = 0;
    int ret = 0;
    bool b_output_ac3 = false;
    uint64_t total_buffer_frames = 0;
    switch (out_format) {
    case AUDIO_FORMAT_E_AC3:
        frame_size = AUDIO_EAC3_FRAME_SIZE;
        break;
    case AUDIO_FORMAT_AC3:
        frame_size = AUDIO_AC3_FRAME_SIZE;
        break;
    default:
        frame_size = (aml_out->is_tv_platform == true) ? AUDIO_TV_PCM_FRAME_SIZE : AUDIO_DEFAULT_PCM_FRAME_SIZE;
        break;
    }

    if (adev->ms12_config.rate != 0) {
        sample_rate = adev->ms12_config.rate;
    }

    pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_STATUS, &status);

    if (status.state == PCM_STATE_RUNNING) {
        total_buffer_frames = pcm_get_buffer_size(aml_out->pcm);
        ret = pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        if (ret < 0) {
            ALOGE ("cannot alsa_write_rate_control \n");
            return ;
        }
        if (out_format == AUDIO_FORMAT_E_AC3) {
            rate_multiply = 4;
        }

        delay_threshold_ms = ALSA_DELAY_THRESHOLD_MS;
        b_output_ac3 = ((adev->optical_format == AUDIO_FORMAT_AC3) || (adev->sink_format == AUDIO_FORMAT_E_AC3));
        if (b_output_ac3 && !adev->continuous_enable_mixer_max_size && (delay_threshold_ms <= 32)) {
            /*
             * MS12 mixer(256 sample) + dap processing, sometimes pcm will output delay,
             * then spdif(dd, 32ms/IEC_Frame) will be underrun.
             * Increase spdif buffer level, so that ms12 have more time to process data.
            */
            delay_threshold_ms += ALSA_DELAY_COMPENSATE_MS;
        }

        sleep_frame_ms = (uint64_t)frames * 1000LL/ (sample_rate * rate_multiply);
        if (is_dts_format(aml_out->hal_internal_format) && (write_frames > (total_buffer_frames - frames))) {
            /*we will go to sleep, unlock mutex*/
            sleep_frame_ms = (uint64_t)(write_frames - (total_buffer_frames - frames)) * 1000LL/ (sample_rate * rate_multiply);
            if (pthread_mutex_unlock(&adev->alsa_pcm_lock) == 0) {
                mutex_lock_status = 1;
            }
            aml_audio_sleep(sleep_frame_ms * 1000);
            if (mutex_lock_status) {
                pthread_mutex_lock(&adev->alsa_pcm_lock);
            }
        } else if (!is_dts_format(aml_out->hal_internal_format) && (sleep_frame_ms > delay_threshold_ms)) {
            /*we will go to sleep, unlock mutex*/
            if (pthread_mutex_unlock(&adev->alsa_pcm_lock) == 0) {
                mutex_lock_status = 1;
            }
            aml_audio_sleep((sleep_frame_ms - delay_threshold_ms) * 1000);
            if (mutex_lock_status) {
                pthread_mutex_lock(&adev->alsa_pcm_lock);
            }
        }
    }
    return;
}

int aml_alsa_output_open(struct audio_stream_out *stream) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct audio_board_config *bd_config = &adev->board_config;
    struct pcm_config *config = &aml_out->config;
     struct aml_audio_patch *audio_patch;
    struct pcm_config config_raw;
    unsigned int device = aml_out->device;
    struct dolby_ms12_desc *ms12 = &(adev->ms12);
    const char *path = "default";
    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        if (adev->ms12.dolby_ms12_enable) {
            config = &(adev->ms12_config);
            device = ms12->device;
            if (aml_out->device != device) {
                ALOGI("%s stream device(%d) differ with current device(%d)!", __func__, aml_out->device, device);
                aml_out->is_device_differ_with_ms12 = true;
            }
            path = "dby/ms12";
        } else {
            audio_format_t output_format = aml_out->alsa_output_format;
            get_hardware_config_parameters(
                config
                , output_format
                , bd_config->default_alsa_ch/*audio_channel_count_from_out_mask(aml_out->hal_channel_mask)*/
                , aml_out->config.rate
                , aml_out->is_tv_platform
                , continuous_mode(adev)
                , is_tv_game_mode(adev));
            switch (output_format) {
                case AUDIO_FORMAT_E_AC3:
                    device = DIGITAL_DEVICE;
                    break;
                case AUDIO_FORMAT_AC3:
                    device = DIGITAL_DEVICE;
                    break;
                case AUDIO_FORMAT_PCM_16_BIT:
                default:
                    device = I2S_DEVICE;
                    break;
            }
            path = "dlb/disable";
        }
    } else if (eDolbyDcvLib == adev->dolby_lib_type) {
        if (aml_out->dual_output_flag && adev->optical_format != AUDIO_FORMAT_PCM_16_BIT) {
            device = I2S_DEVICE;
            config->rate = MM_FULL_POWER_SAMPLING_RATE;
            if (aml_out->is_tv_src_stream && aml_out->tv_param.patch &&
                IS_DIGITAL_IN_HW(aml_out->tv_param.patch->input_src) && is_dts_format(aml_out->hal_internal_format)) {
                // do nothing, the start_threshold was set in mixer_main_buffer_write()
            } else {
                config->start_threshold = DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT;
            }
            path = "dcv/dual&&!16bit";
        } else if (!audio_is_linear_pcm(aml_out->alsa_output_format) &&
                   !audio_is_linear_pcm(aml_out->hal_format)) {
            memset(&config_raw, 0, sizeof(struct pcm_config));
            int period_mul = (aml_out->alsa_output_format  == AUDIO_FORMAT_E_AC3) ? 4 : 1;
            config_raw.channels = 2;
            config_raw.rate = aml_out->config.rate;//MM_FULL_POWER_SAMPLING_RATE ;
            config_raw.period_size = DEFAULT_PLAYBACK_PERIOD_SIZE * period_mul;
            config_raw.period_count = PLAYBACK_PERIOD_COUNT;
            if (is_dts_format(aml_out->hal_internal_format)) {
                config_raw.period_count *= 4;
            }
            config_raw.start_threshold = DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT;
            config_raw.format = PCM_FORMAT_S16_LE;
            config = &config_raw;
            device = DIGITAL_DEVICE;
            path = "dcv/nonpcm";
        } else if (is_tv_game_mode(adev) && (aml_out->hal_format == AUDIO_FORMAT_PCM_16_BIT) &&
                                  (aml_out->alsa_output_format == AUDIO_FORMAT_PCM_16_BIT)) {
            get_hardware_config_parameters(&(adev->dcv_config),
                                 AUDIO_FORMAT_PCM_16_BIT,
                                   bd_config->default_alsa_ch,
                                    aml_out->config.rate,
                                 aml_out->is_tv_platform,
                                    continuous_mode(adev),
                                     is_tv_game_mode(adev));
            config = &(adev->dcv_config);
            path = "dcv/game";
        } else if (config->rate > MM_FULL_POWER_SAMPLING_RATE) {
            device = DIGITAL_DEVICE;
            path = "dcv/hires";
        } else if (adev->ms12.dap_only_enable) {
            config = &(adev->ms12_config);
            device = ms12->device;
            path = "dcv/dap";
        } else if (is_SBR(adev)) {
            config->channels = bd_config->default_alsa_ch;
            config->format = PCM_FORMAT_S32_LE;
            path = "dcv/sbr";
        }
    }
    int card = adev->card;
    char s[PCM_CONFIG_STR_LEN];
    AM_LOGI("device=%d/%s cfg=%s path=%s",
            device, show_alsa_device(device),
            show_pcm_config(config, s, PCM_CONFIG_STR_LEN), path);
    struct pcm *pcm = adev->pcm_handle[device];

    if (aml_out->alsa_output_format == AUDIO_FORMAT_PCM_32_BIT) {
        config->format = PCM_FORMAT_S32_LE;
    }

    //on some chip(S7D), MAT and Multiple Channel PCM(DAP-2ch + Non-DAP-2ch ...) use same sound card TDM-B
    //when soundbar mode is true, MS12 only output Stereo(non-dap) and DAP but no bitstream output.
    //when soundbar mode is false(use the OTT mode), MAT vi TDM-B and PCM vi TDM-C(2.0)
    //This part is used for OTT/SBR mode both choosing correct sound card.
    if (is_SBR(adev) && adev->board_config.sbr_spk_ott_hbr_same_tdm) {
        ALOGI("%s device(%d) enable_soundbar_mode %d", __func__, device, adev->enable_soundbar_mode);
        if (!adev->enable_soundbar_mode) {
            config->channels = 2;
            if (get_primary_out_format(adev) == AUDIO_FORMAT_PCM_32_BIT)
                config->format = PCM_FORMAT_S32_LE;
            else
                config->format = PCM_FORMAT_S16_LE;
            device = PORT_I2S;//TDM-C 0,2 (TDM-C-dummy-alsaPORT-i2s/alsa_port = i2s)
            path="dlb/ms12&pureOTT_HDMI";
        }
    }

    int alsa_port = alsa_device_get_port_index(device);
    int device_index = alsa_device_update_pcm_index(alsa_port, PLAYBACK);

    if (is_SBR_active(adev) && adev->board_config.sbr_spk_ott_hbr_same_tdm) {
        ALOGI("%s device(%d) enable_soundbar_mode %d bd_config->hdmitx_multi_ch_src %d",
            __func__, device, adev->enable_soundbar_mode, bd_config->hdmitx_multi_ch_src);
        if (bd_config->hdmitx_multi_ch_src >= AML_TDM_A_TO_HDMITX) {
            config->channels = bd_config->default_alsa_ch;
            config->format = PCM_FORMAT_S32_LE;
            device_index = bd_config->hdmitx_multi_ch_src - AML_TDM_A_TO_HDMITX;
        }
        path="dlb/ms12&SBR_Speaker";
    }

    // close former and open with configs
    // TODO: check pcm configs and if no changes, do nothing
    if (pcm) {
        ALOGI("pcm device already opened,re-use pcm handle %p device=%d/%s",
              pcm, device, show_alsa_device(device));
    } else {
        /*
        there are some audio format when digital output
        from dd->dd+ or dd+ --> dd,we need reopen the device.
        */
        if (pcm) {
            if (device == I2S_DEVICE)
                ALOGI("pcm device already opened,close the handle %p to reopen", pcm);
            pcm_close(pcm);
            adev->pcm_handle[device] = NULL;
            aml_out->pcm = NULL;
            pcm = NULL;
        }

        //int alsa_port = alsa_device_get_port_index(device);
        //int device_index = alsa_device_update_pcm_index(alsa_port, PLAYBACK);

        config->silence_size = LONG_MAX;
        AM_LOGI("alsa_dev=%d/%s port=%d/%s card=%d dev=%d cfg=%s",
                device, show_alsa_device(device), alsa_port, show_alsa_port(alsa_port),
                card, device_index, show_pcm_config(config, s, PCM_CONFIG_STR_LEN));
        pcm = pcm_open(card, device_index, PCM_OUT | PCM_MONOTONIC | PCM_MMAP, config);
        if (!pcm) {
            ALOGE("%s, pcm %p open failed \n", __func__, pcm);
            return -ENOENT;
        } else if (!pcm_is_ready(pcm)){
            ALOGE("%s, pcm %p open [ready %d] failed: %s", __func__, pcm, pcm_is_ready(pcm), pcm_get_error(pcm));
            pcm_close(pcm);
            usleep(20000);
            return -ENOENT;
        }
    }
    aml_out->pcm = pcm;
    adev->pcm_handle[device] = pcm;
    adev->pcm_refs[device]++;
    aml_out->dropped_size = 0;
    aml_out->device = device;
    aml_out->alsa_write_frames = 0;
    ALOGI("-%s, audio out(%p) device(%d) refs(%d) is_normal_pcm %d, handle %p\n\n",
          __func__, aml_out, device, adev->pcm_refs[device], aml_out->is_normal_pcm, pcm);
    ALOGI("+%s, adev->pcm_handle[%d] %p", __func__, device, adev->pcm_handle[device]);
    if (is_SBR_active(adev) && adev->board_config.sbr_spk_ott_hbr_same_tdm) {
        set_output_device_mute(adev, (audio_devices_t)AML_AUDIO_DEVICE_OUT_EXTERNAL_SPEAKER, false, 0);
    }

    return 0;
}

void aml_alsa_output_close(struct audio_stream_out *stream) {
    ALOGI("\n+%s() stream %p\n", __func__, stream);
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    unsigned int device = aml_out->device;
    struct dolby_ms12_desc *ms12 = &(adev->ms12);

    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        if (aml_out->is_device_differ_with_ms12 && !is_SBR(adev)) {
            ALOGI("%s stream out device(%d) truly use device(%d)\n", __func__, aml_out->device, ms12->device);
            device = ms12->device;
            aml_out->is_device_differ_with_ms12 = false;
        }

    }

    struct pcm *pcm = adev->pcm_handle[device];
    ALOGI("+%s, pcm handle %p aml_out->pcm %p", __func__, pcm, aml_out->pcm);
    ALOGI("+%s, adev->pcm_handle[%d] %p", __func__, device, adev->pcm_handle[device]);

    adev->pcm_refs[device]--;
    if (adev->pcm_refs[device] < 0) {
        adev->pcm_refs[device] = 0;
        ALOGI("%s, device(%d) refs(%d)\n", __func__, device, adev->pcm_refs[device]);
    }
    if (pcm && (adev->pcm_refs[device] == 0)) {
        ALOGI("%s(), pcm_close audio device[%d] pcm handle %p", __func__, device, pcm);
        pcm_close(pcm);
        adev->pcm_handle[device] = NULL;
    }
    aml_out->pcm = NULL;


    /* dual output management */
    /* TODO: only for Dcv, not for MS12 */
    if (is_dual_output_stream(stream) && (eDolbyDcvLib == adev->dolby_lib_type)) {
        device = DIGITAL_DEVICE;
        pcm = adev->pcm_handle[device];
        if (pcm) {
            pcm_close(pcm);
            adev->pcm_handle[device] = NULL;
        }
    }
    ALOGI("-%s()\n\n", __func__);
}

static int aml_alsa_add_zero(struct aml_stream_out *stream, int size) {
    int ret = 0;
    int retry = 10;
    char *buf = NULL;
    int write_size = 0;
    int adjust_bytes = size;
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;

    while (retry--) {
        buf = aml_audio_malloc(AML_ZERO_ADD_MIN_SIZE);
        if (buf != NULL) {
            break;
        }
        usleep(10000);
    }
    if (buf == NULL) {
        return ret;
    }
    memset(buf, 0, AML_ZERO_ADD_MIN_SIZE);

    while (adjust_bytes > 0) {
        write_size = adjust_bytes > AML_ZERO_ADD_MIN_SIZE ? AML_ZERO_ADD_MIN_SIZE : adjust_bytes;
        ret = pcm_write(aml_out->pcm, (void*)buf, write_size);
        if (ret < 0) {
            const char *err_str = pcm_get_error(aml_out->pcm);
            ALOGE("%s alsa write fail when insert, err=%s", __func__, err_str);
            /* if pcm is in suspend status, we should prepare then write */
            if (strstr(err_str, "pipe") > 0)
                pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_PREPARE);
            break;
        }
        adjust_bytes -= write_size;
    }
    aml_audio_free(buf);
    return (size - adjust_bytes);
}

size_t aml_alsa_output_write(struct audio_stream_out *stream,
                             void *buffer,
                             size_t bytes) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_audio_patch *audio_patch = NULL;
    int ret = 0;
    struct pcm_config *config = &aml_out->config;
    int debug_enable = aml_audio_get_alsa_debug();
    bool request_start = false;
    int delay_frames = 0;

    if (aml_out->pcm == NULL) {
        ALOGE("%s: pcm is null", __func__);
        return bytes;
    }

    {
        struct snd_pcm_status status;
        bool alsa_status;
        pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_STATUS, &status);
        alsa_status = (status.state == PCM_STATE_RUNNING);
        if (alsa_status != aml_out->alsa_running_status) {
            ALOGI("%s alsa_running_status[%p] change from %d to %d", __func__, aml_out, aml_out->alsa_running_status, alsa_status);
            aml_out->alsa_running_status = alsa_status;
            aml_out->alsa_status_changed = true;
        }
        if (!alsa_status) {
            request_start = true;
        }

        if (get_debug_value(AML_DUMP_AUDIOHAL_OUT)) {
            aml_dump_audio_bitstreams(ALSA_OUTPUT_PCM_FILE, buffer, bytes);
        }

        if (!adev->continuous_audio_mode && !audio_is_linear_pcm(aml_out->alsa_output_format)) {
            /*to avoid ca noise in Sony TV when audio format switch*/
            if (status.state == PCM_STATE_SETUP ||
                status.state == PCM_STATE_PREPARED ||
                status.state == PCM_STATE_XRUN) {
                ALOGI("mute the first dd+ raw data");
                memset(buffer, 0,bytes);
            }
        }
    }

    /*
    * tdm and spdif have same source for HDMI.
    * Here need to restart pcm/tdm device when select audio source tdm to HDMITx.
    * Or the sink device will no sound when it just only support pcm.
    **/
    if (adev->raw_to_pcm_flag) {
        int stop_now = true;
        snd_pcm_sframes_t frames = 0;
        if (eDolbyMS12Lib == adev->dolby_lib_type)
        {
            ret = pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        }

        if (aml_audio_device_contains_out_arc(adev->cur_out_devices) &&
            aml_audio_earctx_get_type(adev) == ATTEND_TYPE_DISCONNECT)
            stop_now = false;

        if (stop_now) {
            pcm_stop(aml_out->pcm);
            adev->raw_to_pcm_flag = false;
            aml_out->alsa_running_status = false;
            aml_out->alsa_status_changed = true;
            ALOGI("raw to lpcm switch %s\n",__func__);
            /* Interrupt previous mute/fade and restart state machine */
            if (adev->hdmi_connect_triggered) {
                const struct pcm_config *pcm_cfg = pcm_get_config(aml_out->pcm);
                unsigned int sm_rate = (pcm_cfg && pcm_cfg->rate) ?
                        pcm_cfg->rate : MM_FULL_POWER_SAMPLING_RATE;
                raw2pcm_sm_restart(adev, sm_rate);
                adev->hdmi_connect_triggered = false;
            }

            /*ms12 continuous mode need stable alsa output*/
            if (eDolbyMS12Lib == adev->dolby_lib_type)
            {
                request_start = true;
                frames =  frames > 1024 ? 1024 : frames;
                pcm_write_insert_zero(aml_out->pcm, pcm_frames_to_bytes(aml_out->pcm, frames));
                ALOGI("%s need insert %ld frames\n",__func__, frames);

            }
        }
    }

    /*for ms12 case, we control the output buffer level*/
    if ((adev->continuous_audio_mode == 1) && (eDolbyMS12Lib == adev->dolby_lib_type)) {
        //alsa_write_rate_control(stream, bytes, aml_out->alsa_output_format);
    } else if (is_dts_format(aml_out->hal_internal_format)) {
        alsa_write_rate_control(stream, pcm_bytes_to_frames(aml_out->pcm, bytes), aml_out->alsa_output_format);
    }

    aml_out->alsa_write_cnt++;
    aml_out->alsa_write_frames += pcm_bytes_to_frames(aml_out->pcm, bytes);

    if (debug_enable || (aml_out->alsa_write_cnt % 1000) == 0) {
        snd_pcm_sframes_t frames = 0;
        ret = pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        ALOGI("alsa format =0x%x delay frames =%ld total frames=%" PRId64 "", aml_out->alsa_output_format, frames, aml_out->alsa_write_frames);
    }
    if (request_start) {
        ret = pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_DELAY, &delay_frames);
        if (ret != 0) {
            delay_frames = 0;
        }
    }

    if (get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT) && (aml_out->is_tv_platform == false)) {
        check_audio_level("alsa_write", buffer, bytes);
    }

   /* do hfp related when hfp write, maybe need drop the data for write conflict */
    if (if_hfp_running(aml_out, stream, bytes)) {
        return bytes;
    }
    aml_audio_trace_int("alsa_pcm_write", bytes);

    /* raw->pcm recovery: mute 100ms then fade-in; skipped for non-PCM */
    if (adev->raw2pcm_sm_state != RAW2PCM_SM_IDLE &&
        audio_is_linear_pcm(aml_out->alsa_output_format)) {
        const struct pcm_config *pcm_cfg = pcm_get_config(aml_out->pcm);
        if (pcm_cfg) {
            int sample_size = pcm_format_to_bits(pcm_cfg->format) / 8;
            raw2pcm_sm_process(adev, buffer, bytes, pcm_cfg->channels, sample_size);
        }
    }

    /* Mute about 500ms after system wake up */
    if (aml_audio_device_contains(adev->cur_out_devices, AUDIO_DEVICE_OUT_SPEAKER)) {
        if (adev->alsa_cnt == 0) {
            ALOGD("%s mute speaker!", __func__);
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AED_CLIP_THD, 0);
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_TDMOUT_B_MUTE, 1);
            adev->boot_mute = true;
        }
        adev->alsa_cnt++;
        if (adev->boot_mute && adev->alsa_cnt == 100) {
            adev->boot_mute = false;
            do_output_device_routing(adev, AUDIO_DEVICE_OUT_SPEAKER, true);
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AED_CLIP_THD, 0x7fffff);
            aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_TDMOUT_B_MUTE, 0);
            ALOGD("%s unmute speaker!", __func__);
        }
    }

    ret = pcm_write(aml_out->pcm, buffer, bytes);
    aml_audio_trace_int("alsa_pcm_write", 0);
    if (ret < 0) {
        const char *err_str = pcm_get_error(aml_out->pcm);
        ALOGE("%s write failed,pcm handle %p err=%s, stream %p, %s",
            __func__, aml_out->pcm, err_str,
            aml_out, streamType2Str(aml_out->streamType));
        /* if pcm is in suspend status, we should prepare then write */
        if (strstr(err_str, "pipe") > 0)
            pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_PREPARE);
    }

    // Patch for tinyalsa_new mmap start threshold incorrect issue.
    if (request_start) {
        const struct pcm_config *p_pcm_info = pcm_get_config(aml_out->pcm);
        int buf_delay_frames = delay_frames + pcm_bytes_to_frames(aml_out->pcm, bytes);

        if (p_pcm_info && buf_delay_frames >= p_pcm_info->start_threshold) {
            int ret2 = pcm_start(aml_out->pcm);
            if (ret2 != 0) {
                ALOGE("%s pcm_start fail, err=%d (buf_delay_frames %d)", __func__, ret2, buf_delay_frames);
            } else {
                request_start = false;
                ALOGI("%s pcm_start ok (buf_delay_frames %d)", __func__, buf_delay_frames);
            }
        }
    }

    /* hwmix set main stream ready to notice sub stream */
    if (!hwmixer_mgr_get_main_ready() && !hwmixer_mgr_get_switch_outdev_status()) {
        hwmixer_mgr_set_main_ready(true); // 6.set main stream ready
    }

    return ret;
}

int aml_alsa_output_pause(struct audio_stream_out *stream) {
    struct aml_stream_out *out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = out->dev;
    int ret = 0;
    if (out->pcm && pcm_is_ready (out->pcm)) {
        ret = pcm_ioctl (out->pcm, SNDRV_PCM_IOCTL_PAUSE, 1);
        if (ret < 0) {
            ALOGE ("cannot pause channel\n");
        } else {
            // set the pcm pause state
            if (out->pcm == adev->pcm)
                adev->pcm_paused = true;
            else
                ALOGE ("out->pcm and adev->pcm are assumed same handle");
        }
    }

    return ret;
}

int aml_alsa_output_resume(struct audio_stream_out *stream) {
    struct aml_stream_out *out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = out->dev;
    int ret = 0;
    struct snd_pcm_status status;
    bool alsa_status;

    if (out->pcm && pcm_is_ready (out->pcm) ) {
        ret = pcm_ioctl (out->pcm, SNDRV_PCM_IOCTL_PREPARE, 0);
        if (ret < 0) {
            ALOGE ("%s(), cannot resume channel\n", __func__);
        } else {
            // clear the pcm pause state
            if (out->pcm == adev->pcm)
                adev->pcm_paused = false;
        }

        pcm_ioctl(out->pcm, SNDRV_PCM_IOCTL_STATUS, &status);
        alsa_status = (status.state == PCM_STATE_RUNNING);
    } else {
        alsa_status = false;
    }

    if (alsa_status != out->alsa_running_status) {
        ALOGI("%s alsa_running_status[%p] change from %d to %d", __func__, out, out->alsa_running_status, alsa_status);
        out->alsa_running_status = alsa_status;
        out->alsa_status_changed = true;
   }

    return 0;
}

int aml_alsa_output_stop(struct audio_stream_out *stream) {
    struct aml_stream_out *out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = out->dev;
    int ret = 0;
    if (out->pcm && pcm_is_ready (out->pcm)) {
        ret = pcm_stop(out->pcm);
        if (ret < 0) {
            ALOGE ("cannot stop alsa pcm\n");
        }
    }

    return ret;
}


int aml_alsa_output_get_latency(struct audio_stream_out *stream) {
    const struct aml_stream_out *aml_out = (const struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct dolby_ms12_desc *ms12 = &(adev->ms12);
    int ret = 0;
    snd_pcm_sframes_t frames = 0;
    int start_threshold = aml_out->config.start_threshold;
    if (aml_out->pcm && pcm_is_ready(aml_out->pcm)) {
        ret = pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        if (ret < 0) {
            ALOGE("%s:%d, pcm_ioctl fail, ret:%#x, error info:%s",
                __func__, __LINE__, ret, strerror(errno));
            return ret;
        }
        ALOGV("aml_alsa_output_get_latency frames %ld start_threshold %d",frames, start_threshold);
        if ( frames > 0) {
            return (frames * 1000) / aml_out->config.rate;
        } else {
             if (eDolbyMS12Lib == adev->dolby_lib_type) {
                 if (start_threshold == 0) {
                      start_threshold =  2 * DEFAULT_PLAYBACK_PERIOD_SIZE * PLAYBACK_PERIOD_COUNT;
                 }
                 if (ms12->master_pcm_frames < start_threshold ) {
                     frames = start_threshold;
                     ALOGI("aml_alsa_output_get_latency frames %ld",frames);
                     return (frames * 1000) / aml_out->config.rate;
                 }
             }
        }
    }

    return 0;
}

int aml_alsa_output_get_delayframe(struct audio_stream_out *stream) {
    const struct aml_stream_out *aml_out = (const struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct dolby_ms12_desc *ms12 = &(adev->ms12);
    int ret = 0;
    snd_pcm_sframes_t frames = 0;
    if (aml_out->pcm && pcm_is_ready(aml_out->pcm)) {
        ret = pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        if (ret < 0) {
            ALOGE("%s:%d, pcm_ioctl fail, ret:%#x, error info:%s",
                __func__, __LINE__, ret, strerror(errno));
            return 0;
        }
        ALOGV("aml_alsa_output_get_delayframe frames %ld",frames);

        if (eDolbyMS12Lib == adev->dolby_lib_type) {
            struct snd_pcm_status status;
            pcm_ioctl(aml_out->pcm, SNDRV_PCM_IOCTL_STATUS, &status);
            if ((status.state != PCM_STATE_RUNNING)) {
                ALOGI("%s status=%d", __func__, status.state);
                return 0;
            }
        }

        if ( frames > 0) {
            return frames;
        }
    }

    return 0;

}


void aml_close_continuous_audio_device(struct audio_hw_device *dev) {
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int pcm_index = 0;
    int spdif_index = 1;
    struct pcm *continuous_pcm_device = adev->pcm_handle[pcm_index];
    struct pcm *continuous_spdif_device = adev->pcm_handle[1];
    if (continuous_pcm_device) {
        pcm_close(continuous_pcm_device);
        continuous_pcm_device = NULL;
        adev->pcm_handle[pcm_index] = NULL;
        adev->pcm_refs[pcm_index] = 0;
    }
    if (continuous_spdif_device) {
        pcm_close(continuous_spdif_device);
        continuous_spdif_device = NULL;
        adev->pcm_handle[spdif_index] = NULL;
        adev->pcm_refs[spdif_index] = 0;
    }
    return ;
}

#define WAIT_COUNT_MAX 5  /* max 50ms timeout for PCM stream */
size_t aml_alsa_input_read(struct audio_stream_in *stream,
                        void *buffer,
                        size_t bytes) {
    struct aml_stream_in *in = (struct aml_stream_in *)stream;
    struct aml_audio_device *aml_dev = in->dev;
    char  *read_buf = (char *)buffer;
    int ret = 0;
    size_t  read_bytes = 0;
    int nodata_count = 0;
    struct pcm *pcm_handle = in->pcm;
    unsigned int read_frames = 0;

    if (in->is_tv_src_stream && in->tv_param.patch)
        in->tv_param.patch->data_read_from_alsa = 0;

    while (read_bytes < bytes) {
        if (in->is_tv_src_stream) {
            if (in->tv_param.patch && in->tv_param.patch->input_thread_exit) {
                memset((void*)buffer, 0, bytes);
                read_bytes = bytes;
                ret = 0;
                goto exit;
            }
        }

        pcm_handle = in->pcm;
        if (pcm_handle == NULL) {
            ALOGE("%s pcm_handle is NULL", __FUNCTION__);
            ret = -1;
            goto exit;
        }

        read_frames = pcm_bytes_to_frames(pcm_handle, bytes - read_bytes);
        ret = pcm_readi(pcm_handle, (unsigned char *)buffer + read_bytes, read_frames);
        if (ret >= 0) {
            int ret_bytes = pcm_frames_to_bytes(pcm_handle, ret);

            if (get_debug_value(AML_DUMP_AUDIOHAL_IN) && pcm_handle != NULL) {
                aml_dump_audio_bitstreams("/data/vendor/audiohal/alsa_read_original.raw", (char *)buffer + read_bytes, ret_bytes);
            }

            nodata_count = 0;
            read_bytes += ret_bytes;
            /* Return 0 when all data are captured */
            if (read_bytes == bytes)
                ret = 0;
            if (in->is_tv_src_stream && in->tv_param.patch)
                in->tv_param.patch->data_read_from_alsa += ret_bytes;
            ALOGV("pcm_handle:%p, ret:%d read_bytes:%zu, bytes:%zu ",
            pcm_handle, ret, read_bytes, bytes);
        } else if (errno != EAGAIN) {
            ALOGD("%s:%d, pcm_read fail, ret:%#x, error info:%s",
                __func__, __LINE__, ret, strerror(errno));
            memset((void*)buffer,0,bytes);
            read_bytes = bytes;
            goto exit;
        } else {
            /* For some input device, the input stream sample rate and channel can't response the real data size,
               so add a multiply factor */
            /* coverity[overflow_sink] */
            usleep((bytes - read_bytes) * 1000 / audio_stream_in_frame_size(stream) /
                (in->config.rate / 1000) / in->tv_param.read_mul_factor);

            nodata_count++;
            if (nodata_count >= WAIT_COUNT_MAX) {
                AM_LOGI("read timeout, in:%p read_bytes:%zu need:%zu read_mul_factor:%d",
                    in, read_bytes, bytes, in->tv_param.read_mul_factor);
                memset((void*)buffer, 0, bytes);
                read_bytes = bytes;
                ret = 0;
                goto exit;
            }
        }
    }

exit:
    if (get_debug_value(AML_DUMP_AUDIOHAL_IN) && pcm_handle != NULL) {
        aml_dump_audio_bitstreams("/data/vendor/audiohal/input_read.raw", buffer, read_bytes);
    }

    return ret;
}

int aml_alsa_input_flush(struct audio_stream_in *stream)
{
    struct aml_stream_in *in = (struct aml_stream_in *)stream;
    struct pcm *pcm_handle = in->pcm;
    int ret = 0;

    if (in->pcm && pcm_is_ready (in->pcm)) {
        ret = pcm_ioctl(pcm_handle, SNDRV_PCM_IOCTL_RESET, 0);
        if (ret < 0) {
            ALOGE("cannot reset pcm!");
            return ret;
        }
    }

    return 0;
}

int aml_alsa_input_stop(struct audio_stream_in *stream) {
    struct aml_stream_in *in = (struct aml_stream_in *)stream;
    struct pcm *pcm_handle = in->pcm;
    int ret = 0;

    if (in->pcm && pcm_is_ready (in->pcm)) {
        ret = pcm_stop(in->pcm);
        if (ret < 0) {
            ALOGE ("cannot stop alsa pcm\n");
        }
    }

    return ret;
}

typedef struct alsa_handle {
    unsigned int card;
    unsigned int pcm_index;   /*used for open the alsa device*/
    struct pcm_config config;
    struct pcm *pcm;
    int    block_mode;
    unsigned int alsa_port;  /*refer to PORT_SPDIF, PORT***/
    audio_format_t  format;
    uint32_t write_cnt;
    uint64_t write_frames;
    int pcm2_mute_cnt;
} alsa_handle_t;

void *get_internal_pcm(void *handle) {
    if (!handle) {
        return NULL;
    }
    return ((alsa_handle_t *)handle)->pcm;
}

static void alsa_write_new_rate_control(void *handle) {

    alsa_handle_t * alsa_handle = (alsa_handle_t *)handle;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    snd_pcm_sframes_t frames = 0;
    struct snd_pcm_status status;
    int ret = 0;
    int rate = alsa_handle->config.rate;
    int rate_multiply = 1;
    int frame_ms = 0;

    pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_STATUS, &status);

    if (alsa_handle->format == AUDIO_FORMAT_MAT) {
        rate_multiply = 4;
    } else if (alsa_handle->format == AUDIO_FORMAT_E_AC3) {
        rate_multiply = 4;
    }

    if (status.state == PCM_STATE_RUNNING) {
        ret = pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        if (ret < 0) {
            ALOGE("%s:%d, pcm_read fail, ret:%#x, error info:%s",
                __func__, __LINE__, ret, strerror(errno));
            return ;
        }

        frame_ms = (uint64_t)frames * 1000LL/ (rate * rate_multiply);
        ALOGI("format %#x frame_ms=%d", alsa_handle->format, frame_ms);
        if (frame_ms > ALSA_DELAY_THRESHOLD_MS) {
            aml_audio_sleep((uint64_t)(frame_ms - ALSA_DELAY_THRESHOLD_MS) * 1000);

        }
    }
    return;
}

static int alsa_get_device_index(aml_device_config_t *device_config)
{
    int pcm_index = 0;

    /* Directly get feasible pcm index from device_config(aml_audio_config.json).
     * Otherwise use former way to get from dai-link name.
     */
    if (device_config->alsa_pcm_index < 0) {
        int alsa_port = device_config->device_port;
        if (alsa_port < 0) {
            ALOGE("Wrong alsa_device ID\n");
            return -1;
        }
        pcm_index = alsa_device_update_pcm_index(alsa_port, PLAYBACK);
    } else {
        pcm_index = device_config->alsa_pcm_index;
    }

    return pcm_index;
}

int aml_alsa_output_open_new(void **handle, aml_stream_config_t * stream_config, aml_device_config_t *device_config)
{
    int ret = -1;
    struct pcm_config *config = NULL;
    int card = 0;
    int alsa_port = 0;
    int pcm_index = -1;
    struct pcm *pcm = NULL;
    alsa_handle_t * alsa_handle = NULL;
    bool platform_is_tv = 0;
    audio_format_t  format = AUDIO_FORMAT_PCM_16_BIT;
    unsigned int channels = 0;
    unsigned int rate = 0;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    struct audio_board_config *bd_config = &adev->board_config;

    alsa_handle = (alsa_handle_t *)aml_audio_calloc(1, sizeof(alsa_handle_t));
    if (alsa_handle == NULL) {
        ALOGE("malloc alsa_handle failed\n");
        return -1;
    }

    config = &alsa_handle->config;
    if (stream_config->config.format == AUDIO_FORMAT_IEC61937) {
        format = stream_config->config.offload_info.format;
    }
    channels = audio_channel_count_from_out_mask(stream_config->config.channel_mask);
    rate     = stream_config->config.sample_rate;
    if (audio_is_linear_pcm(format))
        get_hardware_config_parameters(config, format, bd_config->default_alsa_ch, rate, platform_is_tv,
                continuous_mode(adev), is_tv_game_mode(adev));
    else
        get_hardware_config_parameters(config, format, channels, rate, platform_is_tv,
                continuous_mode(adev), is_tv_game_mode(adev));
    /*when eARC output MAT, should increase the mat output buffer.*/
    if (aml_audio_device_contains_out_arc(adev->cur_out_devices)
        && (format == AUDIO_FORMAT_MAT || format == AUDIO_FORMAT_DOLBY_TRUEHD)) {
        config->period_count *= 2;
    }

    config->channels = channels;
    config->rate     = rate;
    if (config->rate == 0 || config->channels == 0) {

        ALOGE("Invalid samplerate=%d channel=%d\n", config->rate, config->channels);
        goto exit;
    }

    config->format = aml_pcm_format_from_audio_format(format);
    config->avail_min = 0;
    config->silence_size = LONG_MAX;
    card = alsa_device_get_card_index();
    pcm_index = alsa_get_device_index(device_config);

    ALOGI("In pcm open ch=%d rate=%d\n", config->channels, config->rate);
    ALOGI("%s, audio open card(%d), device(%d) \n", __func__, card, pcm_index);
    ALOGI("ALSA open configs: channels %d format %d period_count %d period_size %d rate %d \n",
          config->channels, config->format, config->period_count, config->period_size, config->rate);
    ALOGI("ALSA open configs: threshold start %lu stop %lu silence %lu silence_size %lu avail_min %ld \n",
          config->start_threshold, config->stop_threshold, config->silence_threshold, config->silence_size, config->avail_min);

    pcm = pcm_open(card, pcm_index, PCM_OUT | PCM_MONOTONIC | PCM_MMAP, config);
    if (!pcm) {
        ALOGE("%s, pcm %p open failed \n", __func__, pcm);
        goto exit;
    } else if (!pcm_is_ready(pcm)) {
        ALOGE("%s, pcm %p open [ready %d] failed: %s \n", __func__, pcm, pcm_is_ready(pcm), pcm_get_error(pcm));
        pcm_close(pcm);
        goto exit;
    }

    alsa_handle->card = card;
    alsa_handle->alsa_port = pcm_index;
    alsa_handle->pcm = pcm;
    alsa_handle->alsa_port = alsa_port;
    alsa_handle->format = format;
    alsa_handle->write_cnt = 0;
    alsa_handle->write_frames = 0;

    *handle = (void*)alsa_handle;

    return 0;

exit:
    if (alsa_handle) {
        aml_audio_free(alsa_handle);
    }
    *handle = NULL;
    return -1;

}

int aml_alsa_output_start_new(void *handle)
{
    int ret = -1;
    alsa_handle_t * alsa_handle = (alsa_handle_t *)handle;

    if (handle == NULL) {
        return -1;
    }
    if (alsa_handle->pcm) {
        ret = pcm_start(alsa_handle->pcm);
        if (ret < 0) {
            ALOGE("%s error %d", __func__, ret);
        }
    }
    return ret;
}

void aml_alsa_output_close_new(void *handle) {
    ALOGI("\n+%s() handle %p\n", __func__, handle);
    alsa_handle_t * alsa_handle = NULL;
    struct pcm *pcm = NULL;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    alsa_handle = (alsa_handle_t *)handle;

    if (alsa_handle == NULL) {
        ALOGE("%s handle is NULL\n", __func__);
        return;
    }

    if (alsa_handle->pcm == NULL) {
        ALOGE("%s PCM is NULL\n", __func__);
        return;
    }
    pcm = alsa_handle->pcm;
    pcm_close(pcm);
    aml_audio_free(alsa_handle);

    ALOGI("-%s()\n\n", __func__);
}


size_t aml_alsa_output_write_new(void *handle, const void *buffer, size_t bytes) {
    int ret = -1;
    int write_frames = bytes / 4;
    int overflow_flag = 0,underrun_flag = 0;
    alsa_handle_t * alsa_handle = NULL;
    struct pcm *dd_pcm = NULL,*ddp_pcm = NULL;
    alsa_handle = (alsa_handle_t *)handle;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    char file_name[128] = { 0 };
    char audio_type[32] = { 0 };
    int debug_enable = aml_audio_get_alsa_debug();
    bool request_start = false;

    if (alsa_handle == NULL || alsa_handle->pcm == NULL || buffer == NULL || bytes == 0) {
        ALOGW("[%s:%d] invalid param, bytes:%zu",
            __func__, __LINE__, bytes);
        return -1;
    }

    {
        struct snd_pcm_status status;
        pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_STATUS, &status);
        if (status.state == PCM_STATE_XRUN) {
            aml_audio_trace_int("bitstream_underrun", bytes);
            ALOGW("[%s:%d] format =0x%x alsa underrun", __func__, __LINE__, alsa_handle->format);
            aml_audio_trace_int("bitstream_underrun", 0);
        }

        if (status.state != PCM_STATE_RUNNING) {
            if (alsa_handle->format == AUDIO_FORMAT_MAT) {
                aml_alsa_clear_mat_buf_calcu_ms();
            }
            AM_LOGW("format =0x%x status.state %d", alsa_handle->format, status.state);
            request_start = true;
        }
    }
    if (get_debug_value(AML_DUMP_AUDIOHAL_OUT) ||
        get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT)) {
        if (alsa_handle->format == AUDIO_FORMAT_AC3) {
            snprintf(audio_type, 32, "%s", "dd");
        } else if (alsa_handle->format == AUDIO_FORMAT_E_AC3) {
            snprintf(audio_type, 32, "%s", "ddp");
        } else if (alsa_handle->format == AUDIO_FORMAT_MAT) {
            snprintf(audio_type, 32, "%s", "mat");
        } else if ((alsa_handle->format == AUDIO_FORMAT_DTS) || (alsa_handle->format == AUDIO_FORMAT_DTS_HD)) {
            snprintf(audio_type, 32, "%s", "dts");
        } else if(alsa_handle->format == AUDIO_FORMAT_MPEGH) {
            snprintf(audio_type, 32, "%s", "mpegh");
        } else {
            snprintf(audio_type, 32, "%s", "pcm");
        }
        snprintf(file_name, 128, "%s.%s", ALSA_OUTPUT_SPDIF_FILE, audio_type);
    }

    if (get_debug_value(AML_DEBUG_AUDIOHAL_DETECT_ZERO_DATA)
        && eDolbyDcvLib == adev->dolby_lib_type
        && audio_is_linear_pcm(alsa_handle->format)) {
        int channels = alsa_handle->config.channels;
        audio_format_t format = AUDIO_FORMAT_PCM_16_BIT;

        if (alsa_handle->config.format == PCM_FORMAT_S32_LE) {
            format = AUDIO_FORMAT_PCM_32_BIT;
        }
        aml_check_buffer_zero_data("spdif_pcm_out", buffer, bytes, channels, format);
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_OUT)) {
        aml_dump_audio_bitstreams(file_name, buffer, bytes);
    }

    alsa_handle->write_cnt++;
    alsa_handle->write_frames += pcm_bytes_to_frames(alsa_handle->pcm, bytes);
    if (debug_enable || (alsa_handle->write_cnt % 1000) == 0) {
        snd_pcm_sframes_t frames = 0;
        ret = pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        ALOGI("alsa format =0x%x delay frames =%ld total frames=%" PRId64 "", alsa_handle->format, frames, alsa_handle->write_frames);
    }

    snd_pcm_sframes_t delay_frames = 0;
    ret = pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_DELAY, &delay_frames);

    if (alsa_handle->format == AUDIO_FORMAT_AC3) {
        aml_audio_trace_int("aml_ac3_delay_frames", delay_frames);
    } else if (alsa_handle->format == AUDIO_FORMAT_E_AC3) {
        aml_audio_trace_int("aml_eac3_delay_frames", delay_frames);
    } else if (alsa_handle->format == AUDIO_FORMAT_MAT) {
        aml_audio_trace_int("aml_mat_delay_frames", delay_frames);
    } else if (alsa_handle->format == AUDIO_FORMAT_DTS) {
        aml_audio_trace_int("aml_dts_delay_frames", delay_frames);
    } else {
        aml_audio_trace_int("aml_pcm_delay_frames", delay_frames);
    }
    ALOGV("alsa format =0x%x delay frames =%ld total frames=%" PRId64 "", alsa_handle->format, delay_frames, alsa_handle->write_frames);
    if (alsa_handle->format == AUDIO_FORMAT_AC3) {
        aml_audio_trace_int("aml_ac3_delay_frames", 0);
    } else if (alsa_handle->format == AUDIO_FORMAT_E_AC3) {
        aml_audio_trace_int("aml_eac3_delay_frames", 0);
    } else if (alsa_handle->format == AUDIO_FORMAT_MAT) {
        aml_audio_trace_int("aml_mat_delay_frames", 0);
    } else if (alsa_handle->format == AUDIO_FORMAT_DTS) {
        aml_audio_trace_int("aml_dts_delay_frames", 0);
    } else {
        aml_audio_trace_int("aml_pcm_delay_frames", 0);
    }

    if (alsa_handle->format == AUDIO_FORMAT_MAT) {
        int delay_ms = 0;
        int rate_multiply = 1;

        if (alsa_handle->config.channels == 8) {
            rate_multiply = 1;
        } else {
            rate_multiply = 4;
        }
        delay_ms = delay_frames * 1000 / (alsa_handle->config.rate * rate_multiply);
        aml_alsa_add_mat_buf_calcu_ms(delay_ms);
    }


#if 0
    /*for ms12 case, we control the output buffer level*/
    if ((adev->continuous_audio_mode == 1) && (eDolbyMS12Lib == adev->dolby_lib_type)) {
        alsa_write_new_rate_control(alsa_handle);
    }
#endif

    if (get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT)) {
        check_audio_level(audio_type, buffer, bytes);
    }
    ret = pcm_write(alsa_handle->pcm, buffer, bytes);

    // Patch for tinyalsa_new mmap start threshold incorrect issue.
    if (request_start) {
        int buf_delay_frames = delay_frames + pcm_bytes_to_frames(alsa_handle->pcm, bytes);
        if (buf_delay_frames >= alsa_handle->config.start_threshold) {
            int ret2 = pcm_start(alsa_handle->pcm);
            if (ret2 != 0) {
                ALOGE("%s pcm_start fail, err=%d (buf_delay_frames %d)", __func__, ret2, buf_delay_frames);
            } else {
                request_start = false;
                ALOGI("%s pcm_start ok (buf_delay_frames %d)", __func__, buf_delay_frames);
            }
        }
    }

    if (ret < 0) {
        const char *err_str = pcm_get_error(alsa_handle->pcm);
        ALOGE("%s alsa write fail when drop, err=%s", __func__, err_str);
        /* if pcm is in suspend status, we should prepare then write */
        if (strstr(err_str, "pipe") > 0)
            pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_PREPARE);
    }
    return ret;
}

static int get_spdifout_mute_count(void)
{
    char buf[PROPERTY_VALUE_MAX];
    int ret = -1;
    int mute_count = 1;
    char *prop_name = "vendor.media.audio.hal.spdif_mute_cnt";

    if (prop_name) {
        ret = property_get(prop_name, buf, NULL);
        if (ret > 0) {
            mute_count = atoi(buf);
        }
    }
    ALOGI("%s mute_count:%d", __func__, mute_count);
    return mute_count;
}

int aml_alsa_output_data_handle(void *handle, void *output_buffer, size_t size, int value, bool is_mute)
{
    alsa_handle_t *alsa_handle = (alsa_handle_t *)handle;

    if (alsa_handle == NULL) {
        return 0;
    }

    if (is_mute) {
        memset(output_buffer, 0, size);
        return 0;
    }

    if (size &&
        ((alsa_handle->format == AUDIO_FORMAT_E_AC3) || (alsa_handle->format == AUDIO_FORMAT_AC3))) {
        struct snd_pcm_status status;
        pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_STATUS, &status);
        if (status.state == PCM_STATE_SETUP ||
            status.state == PCM_STATE_PREPARED ||
            status.state == PCM_STATE_XRUN) {
            /*for sony tv, we need mute first 1 frames to avoid "ca" noise*/
            alsa_handle->pcm2_mute_cnt = get_spdifout_mute_count();
            ALOGI("alsa_handle:%p, spdif mute the data cnt =%d", alsa_handle, alsa_handle->pcm2_mute_cnt);
        }
        if (alsa_handle->pcm2_mute_cnt) {
            alsa_handle->pcm2_mute_cnt--;
            memset(output_buffer, value, size);
        }
    }

    return 0;
}

int aml_alsa_output_getinfo(void *handle, alsa_info_type_t type, alsa_output_info_t * info) {
    int ret = -1;
    alsa_handle_t * alsa_handle = NULL;
    alsa_handle = (alsa_handle_t *)handle;

    if (handle == NULL) {
        return -1;
    }
    switch (type) {
    case OUTPUT_INFO_DELAYFRAME: {
        snd_pcm_sframes_t delay = 0;
        int rate = alsa_handle->config.rate;
        int rate_multiply = 1;
        ret = pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_DELAY, &delay);
        if (ret < 0) {
            info->delay_ms = 0;
            return -1;
        }
        if (alsa_handle->format == AUDIO_FORMAT_MAT) {
            if (alsa_handle->config.channels == 2) {
                rate_multiply = 4;
            }
        } else if (alsa_handle->format == AUDIO_FORMAT_E_AC3) {
            rate_multiply = 4;
        }
        info->delay_ms = delay * 1000 / (rate * rate_multiply);
        return 0;
    }
    case OUTPUT_INFO_STATUS: {
        struct snd_pcm_status status;
        ret = pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_STATUS, &status);
        if (ret < 0) {
            info->alsa_state = -1;
            return -1;
        }
        info->alsa_state = status.state;
        return 0;
    }

    default:
        return -1;
    }
    return -1;
}

int aml_alsa_output_pause_new(void *handle) {
    int ret = -1;
    alsa_handle_t * alsa_handle = (alsa_handle_t *)handle;

    if (handle == NULL) {
        return -1;
    }
    if (alsa_handle->pcm) {
        ret = pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_PAUSE, 1);
        if (ret < 0) {
            ALOGE("%s error %d", __func__, ret);
        }
    }
    if (alsa_handle->format == AUDIO_FORMAT_MAT) {
        aml_alsa_clear_mat_buf_calcu_ms();
    }
    return ret;
}

int aml_alsa_output_resume_new(void *handle) {
    int ret = -1;
    alsa_handle_t * alsa_handle = (alsa_handle_t *)handle;

    if (handle == NULL) {
        return -1;
    }
    if (alsa_handle->pcm) {
        ret = pcm_ioctl(alsa_handle->pcm, SNDRV_PCM_IOCTL_PREPARE);
        if (ret < 0) {
            ALOGE("%s error %d", __func__, ret);
        }
    }
    return ret;
}

int aml_alsa_output_stop_new(void *handle) {
    int ret = -1;
    alsa_handle_t * alsa_handle = (alsa_handle_t *)handle;

    if (handle == NULL) {
        return -1;
    }
    if (alsa_handle->pcm) {
        ret = pcm_stop(alsa_handle->pcm);
        if (ret < 0) {
            ALOGE("%s error %d", __func__, ret);
        }
    }
    if (alsa_handle->format == AUDIO_FORMAT_MAT) {
        aml_alsa_clear_mat_buf_calcu_ms();
    }

    return ret;
}


void alsa_out_reconfig_params(struct audio_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    int ret = 0;

    ALOGD("%s()!", __func__);
    pthread_mutex_lock(&adev->alsa_pcm_lock);
    aml_alsa_output_close(stream);
    ret = aml_alsa_output_open(stream);
    if (ret < 0) {
        ALOGE("%s() open failed", __func__);
    }
    pthread_mutex_unlock(&adev->alsa_pcm_lock);

}

char *show_pcm_config(struct pcm_config *cfg, char *s, size_t len)
{
    if (cfg == NULL) {
        snprintf(s, len, "(nil)");
    } else {
        // should < STR_CFG_LEN
        snprintf(s, len, "(fmt=%d,rt=%d,ch=%d,period=%d*%d,thr=%lu-%lu,sil=%lu-%lu,avail_min=%lu)",
                 cfg->format, cfg->rate, cfg->channels,
                 cfg->period_count, cfg->period_size,
                 cfg->start_threshold, cfg->stop_threshold,
                 cfg->silence_threshold, cfg->silence_size,
                 cfg->avail_min);
    }
    return s; // return pointer for nest-calling
}

int get_alsa_next_write_timestamp(const struct audio_stream_out *stream, int64_t *timestamp) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    int64_t system_time = aml_audio_get_systime_ns();
    int debug = get_debug_value(AML_DEBUG_AUDIOHAL_MRM);
    int latency_size_bytes = 0;
    struct timespec htimestamp;
    unsigned int avail = 0;
    int64_t htimevalue = 0;

    if (aml_out->pcm && pcm_get_htimestamp(aml_out->pcm, &avail, &htimestamp) == 0) {
        htimevalue = htimestamp.tv_sec * 1000000000LL + htimestamp.tv_nsec;
        latency_size_bytes = (((pcm_get_buffer_size(aml_out->pcm)  - avail)) * (aml_out->config.channels * audio_bytes_per_sample(aml_audio_format_from_pcm_format(aml_out->config.format))));

        *timestamp = htimevalue;
        aml_out->last_htime_value = htimevalue;

        //convert remaining kernel buffer in byte to HRT domain with 10GHZ (nanosecond)
        int64_t buff_time_counter = (((int64_t)latency_size_bytes * NSEC_PER_SEC) / (aml_out->config.rate * aml_out->config.channels * audio_bytes_per_sample(aml_audio_format_from_pcm_format(aml_out->config.format))));
        if ((adev->sink_format == AUDIO_FORMAT_E_AC3) || (adev->sink_format == AUDIO_FORMAT_E_AC3_JOC)) {
            buff_time_counter >>= 2;
        } else if (adev->sink_format == AUDIO_FORMAT_MAT) {
            // MAT output is 192Khz 8ch
            buff_time_counter >>= 4;
        }
        if (debug) {
            ALOGI("%s() time=%" PRId64 " sys time=%" PRId64 " alsa time diff =%" PRId64 "  sys diff=%" PRId64 " total diff=%" PRId64 " ",
                __func__, *timestamp, system_time, *timestamp - aml_out->last_alsa_timestamp, system_time - aml_out->last_systime, *timestamp - system_time);
            ALOGI("%s  latency=%d buff_time_counter=%" PRId64 " ", __func__, latency_size_bytes, buff_time_counter);
        }

        aml_out->last_alsa_timestamp = (long long)(*timestamp);
        *timestamp = *timestamp + buff_time_counter;
    } else {
        *timestamp = -1;
        ALOGE("WHA timestamp reading error");
    }
    if (debug)
        ALOGI("%s(), sink =0x%x get Next buffer timestamp=%" PRId64 " diff=%" PRId64 " ", __FUNCTION__, adev->sink_format, *timestamp, *timestamp - aml_out->last_alsa_timestamp);
    aml_out->last_systime = system_time;

    return 0;
}

