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

#ifndef _TV_PATCH_CTRL_H_
#define _TV_PATCH_CTRL_H_

#define ALSA_LEVEL_OF_GAME_MODE        (3 * LOW_LATENCY_PLAYBACK_PERIOD_SIZE)   /* 16ms */
#define ALSA_LEVEL_OF_STANDARD_MODE    (20 * 48)   /* 20ms */

/*==================================input commands=========================================*/
int input_stream_channels_adjust(struct audio_stream_in *stream,
                        struct aml_audio_patch *patch, size_t bytes, bool downmix);
void *input_stream_do_resample(struct audio_stream_in *stream, void *buffer, int *bytes);
bool is_game_mode(struct aml_audio_device *aml_dev, struct aml_audio_patch *patch);
void aml_check_pic_mode(struct aml_audio_patch *patch);
bool signal_status_check(audio_devices_t in_device, int *mute_time,
                         struct audio_stream_in *stream, struct aml_audio_patch *patch);

/*
*@brief check tv signal need to mute or not
* return false if signal need to mute
*/
bool check_tv_stream_signal (struct audio_stream_in *stream, struct aml_audio_patch *patch);

/*
*@brief check digital-in signal need to mute(PAUSE/MUTE) or not
* return false if signal need to mute
*/
bool check_digital_in_stream_signal(struct audio_stream_in *stream, struct aml_audio_patch *patch);

/*
 * @brief set HDMIIN audio mode: "SPDIF", "I2S", "TDM"
 * return negative if fails.
 */
int set_hdmiin_audio_mode(struct aml_mixer_handle *mixer_handle, char *mode);

enum hdmiin_audio_mode {
    HDMIIN_MODE_SPDIF = 0,
    HDMIIN_MODE_I2S   = 1,
    HDMIIN_MODE_TDM   = 2
};
enum hdmiin_audio_mode get_hdmiin_audio_mode(struct aml_mixer_handle *mixer_handle);


void audio_raw_data_continuous_check(struct aml_audio_device *aml_dev, struct aml_audio_patch *patch, audio_type_parse_t *status, char *buffer, int size);
int reconfig_read_param_through_hdmiin(struct aml_audio_device *aml_dev,
                                       struct aml_stream_in *stream_in, struct aml_audio_patch *patch,
                                       ring_buffer_t *ringbuffer, int buffer_size);

int stream_check_reconfig_param(struct audio_stream_out *stream);


/*==================================mixer control commands=========================================*/
int enable_HW_resample(struct aml_mixer_handle *mixer_handle, int enable_sr);
int get_spdifin_samplerate(struct aml_mixer_handle *mixer_handle);
eMixerHwResample get_eArcIn_samplerate(struct aml_mixer_handle *mixer_handle);
int get_hdmiin_samplerate(struct aml_mixer_handle *mixer_handle);
int get_hdmiin_channel(struct aml_mixer_handle *mixer_handle);
int get_hdmiin_channel_allocation(struct aml_mixer_handle *mixer_handle);
hdmiin_audio_packet_t get_hdmiin_audio_packet(struct aml_mixer_handle *mixer_handle);
int set_resample_source(struct aml_mixer_handle *mixer_handle, enum ResampleSource source);
int get_resample_source(struct aml_mixer_handle *mixer_handle);
int set_spdifin_pao(struct aml_mixer_handle *mixer_handle,int enable);

/*@brief check the hdmi rx audio stability by HW register */
bool is_hdmi_in_stable_hw(struct audio_stream_in *stream);
bool is_spdif_in_stable_hw(struct audio_stream_in *stream, struct aml_audio_patch *patch);
bool is_earc_in_status_change(struct audio_stream_in *stream, struct aml_audio_patch *patch);
bool is_earcrx_stable(struct aml_mixer_handle *mixer_handle);
int get_arcin_ca(struct aml_mixer_handle *mixer_handle);

/*@brief check the hdmi rx audio format stability by SW parser */
bool is_hdmi_in_stable_sw(struct audio_stream_in *stream, struct aml_audio_patch *patch);
/*@brief check the ATV audio stability by HW register */
bool is_atv_in_stable_hw(struct audio_stream_in *stream);
/*@brief check the AV audio stability by HW register */
bool is_av_in_stable_hw(struct audio_stream_in *stream);
bool is_hdmi_in_sample_rate_changed(struct audio_stream_in *stream, struct aml_audio_patch *patch);
bool is_hdmi_in_hw_format_change(struct audio_stream_in *stream, struct aml_audio_patch *audio_patch);
bool is_data_packet_changed(struct aml_stream_in *stream_in);
bool is_earcrx_support_hw_multi_ch_resample(struct aml_mixer_handle *alsa_mixer);
void enable_tv_avsync(struct aml_stream_out *out, bool do_avsync);
int hdmiin_gamemode_audio_stream_init(struct aml_stream_in *stream_in, struct aml_audio_patch *patch, void *post_mixer);
int hdmiin_gamemode_audio_stream_write(struct aml_audio_patch *patch, void *buffer, int bytes);
void hdmiin_gamemode_audio_set_stream_state(struct aml_audio_patch *patch, bool enable);
int hdmiin_gamemode_audio_stream_deinit(struct aml_audio_device *adev, struct aml_audio_patch *patch);
bool is_pcpd_monitor_format_change(struct audio_stream_in *stream, struct aml_audio_patch *audio_patch);
void check_status_of_pcpd_monitor(struct aml_audio_device *adev, struct aml_audio_patch *patch);
void hdmi_fadein_process_init(struct aml_audio_patch *patch);
#endif /* _TV_PATCH_CTRL_H_ */

