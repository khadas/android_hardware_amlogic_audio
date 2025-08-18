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

#ifndef _AML_AVSYNC_SAMPLER_H_
#define _AML_AVSYNC_SAMPLER_H_

/*
 * debug item for avsync/latency check
*/
#define AVSYNC_SAMPLER_MAIN_AUDIO        0x1
#define AVSYNC_SAMPLER_SYSTEM_AUDIO      0x2
#define AVSYNC_SAMPLER_MMAP_AUDIO        0x4

#define AVSYNC_SAMPLER_SHOW_BUFFER_VALUE 0x10000


#define NETFLIX_EP_STANDBY_PROP  "vendor.media.audiohal.netflix_ep_standby"



typedef struct _avsync_sampler_tunel_info {
    uint64_t pts;
    uint64_t pts_tune;
    uint64_t pts_output_us;  // gettimeofday, unit : us
    uint64_t pcr;
} avsync_sampler_tunel_info;


typedef struct _avsync_sampler_nontunel_info {
    uint64_t frames;
    uint64_t frames_tune;
    uint64_t frames_mono_us;  // clock_gettime(CLOCK_MONOTONIC), unit : us
    uint64_t cur_mono_ms;
} avsync_sampler_nontunel_info;


typedef union {
    avsync_sampler_tunel_info tunel;
    avsync_sampler_nontunel_info nontunel;
} avsync_sampler_pts;


typedef struct {
    avsync_sampler_tunel_info tunel;
    avsync_sampler_nontunel_info nontunel;
    int64_t tone_sys_ms;
} avsync_sampler_info;


typedef struct {
    avsync_sampler_info input;
    avsync_sampler_info output;
    int alsa_delay_ms;

    // Temporary save non-tunel frames and timestamp.
    uint64_t temp_frames;
    struct timespec temp_timestamp;

    // check if sampler is processing,  avoid stream close unexpectedly when it is active.
    bool  is_active;
} avsync_sampler_stream_info;


/*
 * Check if the request audio type is enabled ?
 *
 * req_audio_type : is the combination of
 *      AVSYNC_SAMPLER_MAIN_AUDIO
 *      AVSYNC_SAMPLER_SYSTEM_AUDIO
 *      AVSYNC_SAMPLER_MMAP_AUDIO
*/
int get_avsync_sampler_debug(int req_audio_type);

/*
 * Add a stream type output stream into avsync sampler watchlists.
 *
 * out : aml_stream_out
 * stream_type : same as the value of enum "stream_type_t streamType"
*/
void aml_avsync_sampler_add_stream(struct aml_stream_out *out, int stream_type);

/*
 * Remove a stream type output stream from avsync sampler watchlists.
 *
 * out          :  aml_stream_out
 * stream_type  :  same as the value of enum "stream_type_t streamType"
*/
void aml_avsync_sampler_remove_stream(struct aml_stream_out *out, int stream_type);

/*
 * Set the tunnel info into the audio output stream.
 *
 * aml_out      :  the source aml_stream_out
 * pts          :  the hal calculated pts value, without the latency tuning param(defined in audio_avsync_table_aml_ms12_v2.h)
 * pts_tune     :  the final pts value which is set to mediasync interface, with the latency tuning param.
 * curr_ts      :  current timestamp, same as "clock_gettime(CLOCK_REALTIME, &ts);"
*/
void aml_avsync_sampler_out_set_tunel(struct aml_stream_out *aml_out, uint64_t pts, uint64_t pts_tune, uint64_t pcr, struct timespec *curr_ts);

/*
 * Set the non-tunnel info into the audio output stream.
 *
 * aml_out      :  the source aml_stream_out
 * frames       :  the hal calculated frames value, without the latency tuning param(defined in audio_avsync_table_aml_ms12_v2.h)
 * frames_tune  :  the final frames value which is reported to the frameworks, with the latency tuning param.
 * timestamp    :  the timestamp which is reported to the frameworks, same as "clock_gettime(CLOCK_MONOTONIC, timestamp);"
*/
void aml_avsync_sampler_out_set_nontunel(struct aml_stream_out *aml_out, uint64_t frames, uint64_t frames_tune, struct timespec *timestamp);

/*
 * Parse the outptut audio tone, then show the avsync/latency info of the req_audio_type streams.
 *
 * aml_out      :  the hw_write/alsa output aml_stream_out
 * in_data      :  the input data buffer pointer
 * in_frames    :  the input data frames number
 * channels     :  the input data channel number
 * format       :  the input data audio format
 * threshold_16bit  :  the threshold value(full scale is 16 bit pcm) of audio tone, an experienced value and changed as casually.
*/
void aml_avsync_sampler_out_parse_tone(struct aml_stream_out *aml_out,
    const void *in_data, size_t in_frames,
    int channels, audio_format_t format,
    int threshold_16bit);

/*
 * Parse the input audio tone, then save into the output streams.
 *
 * aml_out      :  the source aml_stream_out
 * audioBuffer  :  the input audioBuffer info
 * threshold_16bit  :  the threshold value(full scale is 16 bit pcm) of audio tone, an experienced value and changed as casually.
 * func_name    :  the caller function name, used for debug.
*/
void aml_avsync_sampler_in_parse_tone(struct aml_stream_out *aml_out,
    aml_audio_buffer_t *audioBuffer, int threshold_16bit, const char *func_name);

#endif  /* _AML_AVSYNC_SAMPLER_H_ */
