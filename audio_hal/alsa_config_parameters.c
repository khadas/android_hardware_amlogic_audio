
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

#define LOG_TAG "audio_hw_hal_cfgpara"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <system/audio.h>
#include <hardware/audio.h>
#include <tinyalsa/asoundlib.h>


#include "audio_hw_utils.h"
#include "alsa_config_parameters.h"
#include "aml_dump_debug.h"
#include "dolby_lib_api.h"

#define PERIOD_SIZE                     1024
#define HARDWARE_CHANNEL_STEREO         2
#define HARDWARE_CHANNEL_7_1_MULTI      8
#define LOW_LATENCY_PERIOD_SIZE                     256
#define LOW_LATENCY_PLAYBACK_PERIOD_COUNT           4


/*
 *@brief get the hardware config parameters when the output format is DTS-HD
 */
static void get_dts_hd_hardware_config_parameters(
    struct pcm_config *hardware_config
    , unsigned int channels
    , unsigned int rate
    , bool platform_is_tv __unused)
{
    hardware_config->channels = channels;
    hardware_config->format = PCM_FORMAT_S16_LE;
    hardware_config->rate = rate;

    hardware_config->period_size = 4096;
    hardware_config->period_count = 8;
    if (channels == 8) {
        hardware_config->period_count = 4;
    }
    hardware_config->start_threshold = hardware_config->period_count * hardware_config->period_size / 2;
    hardware_config->avail_min = 0;

    return ;
}

static void get_dts_hardware_config_parameters(
    struct pcm_config *hardware_config
    , unsigned int channels __unused
    , unsigned int rate)
{
    hardware_config->channels = 2;
    hardware_config->format = PCM_FORMAT_S16_LE;
    hardware_config->rate = rate;
    hardware_config->period_count = 8;
    hardware_config->period_size = PERIOD_SIZE;
    /* The maximum dts-hd frame duration is 4096 frames, needs to be greater than this to avoid underruns at the start.
     * When the 44.1K bitstream is resampled and aligned, the maximum frame size becomes 4608,
     * so the final adjusted value is 4864 = 4096 + 512 + 256.
     */
    hardware_config->start_threshold = 4864;
    hardware_config->avail_min = 0;

    return ;
}

/*
 *@brief get the hardware config parameters when the output format is MAT
*/
static void get_mat_hardware_config_parameters(
    struct pcm_config *hardware_config
    , unsigned int channels
    , unsigned int rate
    , bool platform_is_tv)
{
    hardware_config->channels = channels;
    hardware_config->format = PCM_FORMAT_S16_LE;
    // for android P, p212 platform found that the rate should not multiply by 4
    hardware_config->rate = rate;
    hardware_config->period_count = PLAYBACK_PERIOD_COUNT;
    if (channels == 8) {
        hardware_config->period_size = 3072; /* period_size in frame unit, MAT IEC61937 frame size (61440) bytes */
    } else {
        hardware_config->period_size = 6144 * 2; /* period_size in frame unit, MAT IEC61937 frame size (61440) bytes */
    }

    hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count/2;
    /* In the TV DUT, the HDMIIN to eARC(MAT-cap) */
    /* when play Atmos_Music_32_Objects_PCM_MAT2.mat / Atmos_Music_16_Objects_TrueHD.mat */
    /* sometime decode some frame(duration is 20ms), but will cost 40~50ms. */
    /* so, increase the alsa start threshold to 100%. */
    /* avoid to effect the STB/OTT DUT's AVSync, active this part only on TV DUT. */
    if (platform_is_tv) {
        hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count;
    }
    hardware_config->avail_min = 0;

    return ;
}

/*
 *@brief get the hardware config parameters when the output format is DDP
*/
static void get_ddp_hardware_config_parameters(
    struct pcm_config *hardware_config
    , unsigned int channels __unused
    , unsigned int rate
    , bool continuous_mode)
{
    hardware_config->channels = 2;
    hardware_config->format = PCM_FORMAT_S16_LE;
    hardware_config->rate = rate /* * 4 */;
    hardware_config->period_count = PLAYBACK_PERIOD_COUNT;
    if (continuous_mode) {
        hardware_config->period_size = PERIOD_SIZE * 4 * 2;
        hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count / 4;
    } else {
        hardware_config->period_size = PERIOD_SIZE * 4;
        hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count / 2;
    }
    hardware_config->avail_min = 0;

    return ;
}

/*
 *@brief get the hardware config parameters when the output format is DD
*/
static void get_dd_hardware_config_parameters(
    struct pcm_config *hardware_config
    , unsigned int channels __unused
    , unsigned int rate
    , bool continuous_mode)
{
    hardware_config->channels = 2;
    hardware_config->format = PCM_FORMAT_S16_LE;
    hardware_config->rate = rate;
    hardware_config->period_size = PERIOD_SIZE;
    if (continuous_mode) {
        hardware_config->period_count = PLAYBACK_PERIOD_COUNT * 2;
        hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count / 4;
    } else {
        hardware_config->period_count = PLAYBACK_PERIOD_COUNT;
        hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count / 2;
    }
    hardware_config->avail_min = 0;

    return ;
}

/*
 *@brief get the hardware config parameters when the output format is MPEG-H
*/
static void get_mpegh_hardware_config_parameters(
    struct pcm_config *hardware_config
    , unsigned int channels __unused
    , unsigned int rate)
{
    hardware_config->channels = 2;
    hardware_config->format = PCM_FORMAT_S16_LE;
    hardware_config->rate = rate;
    hardware_config->period_count = PLAYBACK_PERIOD_COUNT;
    hardware_config->period_size = PERIOD_SIZE * 3 * 2;
    hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count / 2;
    hardware_config->avail_min = 0;

    return ;
}

/*
 *@brief get the hardware config parameters when the output format is PCM
*/
static void get_pcm_hardware_config_parameters(
    struct pcm_config *hardware_config
    , unsigned int channels
    , unsigned int rate
    , bool platform_is_tv
    , bool continuous_mode
    , bool game_mode
    , bool is_netflix)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    hardware_config->format = PCM_FORMAT_S32_LE;
    if (platform_is_tv == false) {
        if (channels <= 2) {
            hardware_config->channels = HARDWARE_CHANNEL_STEREO;
        } else {
            hardware_config->channels = channels;
        }

        if (get_primary_out_format(adev) != AUDIO_FORMAT_PCM_32_BIT && channels <= 2) {
            hardware_config->format = PCM_FORMAT_S16_LE;
        }
    } else {
        /* TV stereo speakers expand to 8 channels(2 speaker + 2 headphone + 2 spdif + 2 padding)
         * And other >2 channels just config as it is.
         */
        if (channels == 2) {
            if (adev->board_config.config_alsa_output_ch > 0) {
                hardware_config->channels = adev->board_config.config_alsa_output_ch;
            } else {
                hardware_config->channels = 8;
            }
        } else
            hardware_config->channels = channels;
    }

    hardware_config->rate = rate;//default sample rate = 48KHz
    if (!game_mode) {
        hardware_config->period_size = PERIOD_SIZE;  // Default is 48K
        if (rate >= 176400) {
            hardware_config->period_size *= 4;
        } else if (rate >= 88200) {
            hardware_config->period_size *= 2;
        }
        /*
        Currently, alsa buffer configured a limited buffer size max 32bit * 8 ch  1024 *8
        the configuration will return fail when channel > 8 as need larger dma buffer size.
        to save mem, we use low buffer memory when 8 ch + speaker product.
       */
        if (continuous_mode) {
            if (channels <= 8) {
                hardware_config->period_count = PLAYBACK_PERIOD_COUNT * 2;
            } else {
                hardware_config->period_count = PLAYBACK_PERIOD_COUNT;
            }
            hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count / 8;
        } else {
            hardware_config->period_count = PLAYBACK_PERIOD_COUNT;
            hardware_config->start_threshold = hardware_config->period_size * hardware_config->period_count / 2;
        }
    } else {
        hardware_config->period_size = LOW_LATENCY_PERIOD_SIZE;
        hardware_config->period_count = LOW_LATENCY_PLAYBACK_PERIOD_COUNT * 2;
        hardware_config->start_threshold = hardware_config->period_size * 3;
    }

    hardware_config->avail_min = 0;

    if (is_netflix && is_aaudio_low_latency_mode()) {
        hardware_config->period_size = LOW_LATENCY_PLAYBACK_NETFLIX_PERIOD_SIZE;
        hardware_config->period_count = LOW_LATENCY_PLAYBACK_NETFLIX_PERIOD_COUNT;
        hardware_config->start_threshold = hardware_config->period_size * 4;
    }

    return ;
}

/*
 *@brief get the hardware config parameters
*/
int get_hardware_config_parameters(
    struct pcm_config *final_config
    , audio_format_t output_format
    , unsigned int channels
    , unsigned int rate
    , bool platform_is_tv
    , bool continuous_mode
    , bool game_mode)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    ALOGI("%s()\n", __FUNCTION__);
    //DD+
    /* for raw data, we fixed to 2ch as it use spdif module */
    if (output_format == AUDIO_FORMAT_E_AC3) {
        get_ddp_hardware_config_parameters(final_config, 2, rate, continuous_mode);
    }
    //DD
    else if (output_format == AUDIO_FORMAT_AC3) {
        get_dd_hardware_config_parameters(final_config, 2, rate, continuous_mode);
    }
    /*
     * MAT1.0-TrueHD inside
     * MAT2.0-PCM inside
     * MAT2.1-PCM_ATMOS inside
     */
    else if ((output_format == AUDIO_FORMAT_MAT) || (output_format == AUDIO_FORMAT_DOLBY_TRUEHD)) {
        get_mat_hardware_config_parameters(final_config, channels, rate, platform_is_tv);

    }
    //DTS-HD
    else if (output_format == AUDIO_FORMAT_DTS_HD) {
        get_dts_hd_hardware_config_parameters(final_config, channels, rate, platform_is_tv);
    }
    // DTS
    else if (output_format == AUDIO_FORMAT_DTS) {
        get_dts_hardware_config_parameters(final_config, 2, rate);
    }
    //MPEG-H
    else if (output_format == AUDIO_FORMAT_MPEGH) {
        get_mpegh_hardware_config_parameters(final_config, 2, rate);
    }
    //PCM
    else {
        get_pcm_hardware_config_parameters(final_config, channels, rate,
                platform_is_tv, continuous_mode, game_mode, adev->is_netflix);
    }
    ALOGI("%s() channels %d format %d period_count %d period_size %d rate %d continuous_mode %d game_mode %d is_netflix %d\n",
            __FUNCTION__, final_config->channels, final_config->format, final_config->period_count,
            final_config->period_size, final_config->rate, continuous_mode, game_mode, adev->is_netflix);

    return 0;
}
