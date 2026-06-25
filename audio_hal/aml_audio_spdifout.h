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

#ifndef _SPDIF_OUT_API_H_
#define _SPDIF_OUT_API_H_

#include <system/audio.h>
#include <aml_alsa_mixer.h>

#include "aml_audio_types_fwd.h"
#define IEC_DD_FRAME_SIZE 1536
#define IEC_DDP_FRAME_SIZE 6144

enum {
    AML_SPDIFOUT_PROCESS_INVALID,
    AML_SPDIFOUT_PROCESS_ERROR = -1,

    AML_SPDIFOUT_PROCESS_OK = 0,
    AML_SPDIFOUT_PROCESS_ALSA_IS_NULL = 10,

    AML_SPDIFOUT_PROCESS_MAX
};


/*
 * Define enum to indicate data type(pcm or digital raw)
 * and the data should be written wo which alsa device(tdm/spdifa or spdifb/earc).
 *
 * This is used for no hw same source,
 * AudioHal should write multi pcm/raw data to different alsa device.
 */
typedef enum {
    AML_AUDIO_FLAG_DEFAULT = -1,

    AML_AUDIO_FLAG_PCM_TO_TDM = 0,
    AML_AUDIO_FLAG_PCM_TO_SPDIF1,//indicating pcm for optical.
    AML_AUDIO_FLAG_PCM_TO_SPDIF2,//indicating pcm for hdmitx or arc.
    AML_AUDIO_FLAG_PCM_TO_EARC,  //indicating pcm data for earc.
    AML_AUDIO_FLAG_DIGITAL_RAW_TO_SPDIF1,//indicating AC3,DTS for optical.
    AML_AUDIO_FLAG_DIGITAL_RAW_TO_SPDIF2,//indicating AC3,EAC3,DTS,DTSHD for hdmitx or arc.
    AML_AUDIO_FLAG_DIGITAL_RAW_TO_EARC,//indicating AC3,EAC3,MAT,DTS,DTSHD,DTS_UHD for earc.

    AML_AUDIO_FLAG_MAX
} aml_audio_flag_t;


typedef enum {
    AML_AUDIO_USAGE_INVALID = -1,

    AML_AUDIO_USAGE_STEREO_PCM,
    AML_AUDIO_USAGE_MULTICH_PCM,
    AML_AUDIO_USAGE_BITSTREAM_DD,
    AML_AUDIO_USAGE_BITSTREAM_DDP,
    AML_AUDIO_USAGE_BITSTREAM_MAT,

    AML_AUDIO_USAGE_MAX
} aml_audio_usage_t;


typedef struct {
    audio_format_t audio_format;
    audio_format_t sub_format;
    uint32_t      rate;
    int           data_ch;  /*the channel for transfer the pcm data, eg, the pcm data is 8ch, but only contains 2ch audio data*/
    audio_channel_mask_t channel_mask;  /*exactly audio channel in the data*/
    bool          mute;
    bool is_dtscd;
    aml_audio_flag_t output_flag;
} spdif_config_t;

int aml_audio_get_spdif_port(eMixerSpdif_Format spdif_format);
int aml_audio_get_spdifa_port(void);
void aml_audio_set_spdif_format(int spdif_port, eMixerSpdif_Format aml_spdif_format, struct aml_stream_out *stream);

void aml_audio_select_src_to_hdmi(enum AML_SRC_TO_HDMITX);

int aml_audio_spdifout_open(void **pphandle, spdif_config_t *spdif_config);

int aml_audio_spdifout_process(void *phandle, void *buffer, size_t byte);

int aml_audio_spdifout_close(void *phandle);

int aml_audio_spdifout_mute(void *phandle, bool b_mute);
int aml_audio_spdifout_get_status(void *phandle);

int aml_audio_spdifout_pause(void *phandle);

int aml_audio_spdifout_resume(void *phandle);

int aml_audio_spdifout_start(void *phandle);

int aml_audio_spdifout_stop(void *phandle);

int aml_audio_spdifout_reset_hdmitx(void *phandle);

int aml_audio_spdifout_get_delay(void *phandle);

/**
* @brief convert the audio channel mask layout to earc channel allocation and set to arc
* @param  phandle:   spdif handle
*         channel_mask:  the channel mask for the data
* @return [success]: 0 set success
*         [fail]: -1
*/
int aml_audio_spdifout_config_earc_ca(void *phandle, int channel_mask);

int aml_audio_get_spdifout_mute_status(void *phandle);


/**
* @brief get the spdif handle current sample num which consumed by the function:aml_audio_spdifout_process()
* @param  phandle:   spdif handle
* @return [success]: >=0 (ms)
*         [fail]: -1
*/
int get_aml_audio_spdifout_samplenum(void *phandle);

/**
* @brief get the spdif handle current duration which consumed by the function:aml_audio_spdifout_process()
* @param  phandle:   spdif handle
* @return [success]: >=0 (ms)
*         [fail]: -1
*/
int get_aml_audio_spdifout_duration(void *phandle);

#endif
