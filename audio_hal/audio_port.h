/*
 * Copyright (C) 2018 The Android Open Source Project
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

#ifndef _AUDIO_PORT_H_
#define _AUDIO_PORT_H_

#include <system/audio.h>
#include <tinyalsa/asoundlib.h>
#include <cutils/list.h>
#include <alsa_device_profile.h>
#include <audio_data_process.h>
#include "alsa_manager.h"
#ifdef SUPPORT_KARAOKE
#include "karaoke_manager.h"
#endif

/* Forward declaration for aml_audio_device structure */
struct aml_audio_device;

/* Max number of pcm mixing ports */
#define NR_INPORTS    (8)
#define MAX_IN_PORT_CHANNEL_COUNT (8)

typedef enum {
    IDLE,
    ACTIVE,
    STOPPED,
    FLUSHING,
    FLUSHED,
    RESUMING,
    PAUSING,
    PAUSING_1, //pausing and easing
    PAUSED,
} port_state;

typedef enum {
    MSG_PAUSE,
    MSG_FLUSH,
    MSG_RESUME,
    MSG_SINK_GAIN,
    MSG_EQ_DATA,
    MSG_SRC_GAIN,
    MSG_EFFECT,
    MSG_CNT
} PORT_MSG;
const char *port_msg_to_str(PORT_MSG msg);

typedef enum AML_MIXER_INPUT_PORT_TYPE{
    AML_MIXER_INPUT_PORT_INVAL          = -1,
    AML_MIXER_INPUT_PORT_PCM_SYSTEM     = 0,
    AML_MIXER_INPUT_PORT_PCM_DIRECT     = 1,
    AML_MIXER_INPUT_PORT_PCM_MMAP       = 2,
    AML_MIXER_INPUT_PORT_UI_AUDIO       = 3,
    //AML_MIXER_INPUT_PORT_BITSTREAM_RAW  = 4,

    AML_MIXER_INPUT_PORT_BUTT           = 4,
} aml_mixer_input_port_type_e;

struct fade_out {
    float vol;
    float target_vol;
    int fade_size;
    int sample_size;
    int channel_cnt;
    //int frame_size;
    float stride;
};

typedef struct {
    PORT_MSG msg_what;
    struct listnode list;
    int info_length;
    char info[0];
} port_message;

typedef struct {
    float curr_speed;
    float next_speed;
    bool speed_changed;
    uint64_t next_speed_position;  // uints:frames; used with input_frame_sum
    uint64_t input_frame_sum;
    uint64_t curr_speed_frame;
    uint64_t output_frames;        // base on speed 1.0f
    uint64_t output_frame_sum;     // base on speed 1.0f
} port_speed_info;


/*typedef int (*meta_data_cbk_t)(void *cookie,
            uint64_t offset,
            struct hw_avsync_header *header,
            int *diff_ms);*/


typedef struct INPUT_PORT {
    aml_mixer_input_port_type_e enInPortType;
    // flags for extra mixing port which duplicates to the basic port type
    unsigned int ID;
    struct audioCfg cfg;
    struct ring_buffer *r_buf;              /* input port ring buffer. */
    char *data;                             /* input port temp buffer. */
    size_t data_buf_frame_cnt;              /* input port temp buffer, data frames for one cycle. */
    size_t data_len_bytes;                  /* input port temp buffer, data size for one cycle. */
    int64_t buffer_len_ns;                   /* input port temp buffer, input buffer size, the unit is ns. */

    int data_valid;
    size_t bytes_to_insert;                 /* insert 0 data count index. Units: Byte */
    size_t bytes_to_skip;                   /* drop data count index. Units: Byte */
    bool is_hwsync;
    size_t consumed_bytes;
    port_state port_status;
    ssize_t (*write)(struct INPUT_PORT *port, const void *buffer, int bytes);
    ssize_t (*read)(struct INPUT_PORT *port, void *buffer, int bytes);
    uint32_t (*get_latency_frames)(struct INPUT_PORT *port);
    int (*rbuf_avail)(struct INPUT_PORT *port);
    void *notify_cbk_data;
    int (*on_notify_cbk)(void *data);
    void *input_avail_cbk_data;
    int (*on_input_avail_cbk)(void *data);
    void *meta_data_cbk_data;
    /*meta_data_cbk_t*/void * meta_data_cbk; //these cbk can be deleted later.
    bool (*is_active)(struct INPUT_PORT *port);
    float volume;
    struct fade_out fout;
    struct listnode msg_list;
    pthread_mutex_t msg_lock;
    struct timespec timestamp;
    /* get from out stream when init */
    uint64_t initial_frames;
    /* consumed by read after init */
    uint64_t mix_consumed_frames;
    uint64_t presentation_frames;
    int64_t  s64_negative_frames;
    int padding_frames;
    bool pts_valid;
    bool        first_read;
    int         inport_start_threshold;
    int64_t     start_threshold_ns;
    /* channel mux mixer need these configs*/
    uint32_t mux_channel_table[MAX_IN_PORT_CHANNEL_COUNT];
    uint32_t mux_channels;
    unsigned int last_avail;
    port_speed_info speed;
    bool mute_flag;
} input_port;

typedef enum {
    MIXER_OUTPUT_PORT_INVAL         = -1,
    MIXER_OUTPUT_PORT_STEREO_PCM    = 0,
    MIXER_OUTPUT_PORT_MULTI_PCM     = 1,
    //MIXER_OUTPUT_PORT_BITSTREAM_RAW = 1,
    MIXER_OUTPUT_PORT_NUM           = 2,
} MIXER_OUTPUT_PORT;

typedef struct OUTPUT_PORT {
    MIXER_OUTPUT_PORT enOutPortType;
    struct audioCfg src_cfg;
    struct audioCfg cfg;
    // data buf to hold tmp out data
    char *data_buf;
    size_t buf_frames;
    size_t frames_avail;
    size_t bytes_avail;
    size_t data_buf_frame_cnt;
    size_t data_buf_len;
    void *processed_buf;
    size_t processed_bytes;
    void *vol_buf;
    size_t vol_buf_size;
    float *sink_gain;
    float volume;
    float eq_gain;
    float src_gain;
    struct eq_drc_data *eq_data;
    struct pcm *pcm_handle;
    port_state port_status;
    struct pcm *loopback_handle;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    ssize_t (*write)(struct OUTPUT_PORT *port, void *buffer, int bytes);
    ssize_t (*process)(struct OUTPUT_PORT *port, void *buffer, int bytes);
    int (*start)(struct OUTPUT_PORT *port);
    int (*standby)(struct OUTPUT_PORT *port);
    struct timespec tval_last;
    /* pcm device need to stop/start to enable same source */
    bool pcm_restart;
    int dummy;
    struct listnode msg_list;
    pthread_mutex_t msg_lock;
    struct aml_native_postprocess *postprocess;
#ifdef ENABLE_AEC_APP
    struct aec_t *aec;
#endif
#ifdef SUPPORT_KARAOKE
    struct kara_manager *kara; //usb kara
    struct kara_manager *linein_kara; //linein kara
#endif
    uint32_t alsa_buffer_frames;
    void *spdifout_handle;
    void *audio_mixer;

    struct timespec alsa_delay_ts;
    uint32_t alsa_delay_ms;
    int alsa_limit_frame;
    uint32_t write_cnt;
} output_port;

bool is_inport_valid(aml_mixer_input_port_type_e index);
bool is_outport_valid(MIXER_OUTPUT_PORT index);
bool is_direct_flags(audio_output_flags_t flags);

aml_mixer_input_port_type_e get_input_port_type(struct audio_config *config,
        audio_output_flags_t flags);

int setPortConfig(struct audioCfg *cfg, struct audio_config *config);
int set_input_port_main_channel_mask(input_port *in_port, uint32_t channel_mask);
int set_inport_start_threshold(input_port *port, int start_threshold);


input_port *new_input_port(
        size_t buf_size,
        struct audioCfg *audCfg,
        audio_output_flags_t flags,
        float volume,
        bool direct_on,
        bool is_ui_audio);
int set_inport_padding_size(input_port *port, size_t bytes);
int reset_input_port(input_port *port);
int resize_input_port_buffer(input_port *port, uint buf_size);
int free_input_port(input_port *port);
int set_port_notify_cbk(input_port *port,
        int (*on_notify_cbk)(void *data), void *data);
int set_port_input_avail_cbk(input_port *port,
        int (*on_input_avail_cbk)(void *data), void *data);
int set_port_meta_data_cbk(input_port *port,
        /*meta_data_cbk_t*/void * meta_data_cbk,
        void *data);
int send_inport_message(input_port *port, PORT_MSG msg);
int send_outport_message(output_port *port, PORT_MSG msg, void *info, int info_len);
port_message *get_inport_message(input_port *port);
int remove_inport_message(input_port *port, port_message *p_msg);
int remove_all_inport_messages(input_port *port);
port_message *get_outport_message(output_port *port);
int remove_outport_message(output_port *port, port_message *p_msg);
int remove_all_outport_messages(output_port *port);

int set_inport_state(input_port *port, port_state status);
port_state get_inport_state(input_port *port);
void set_inport_hwsync(input_port *port);
bool is_inport_hwsync(input_port *port);
void set_inport_volume(input_port *port, float vol);
float get_inport_volume(input_port *port);
size_t get_inport_consumed_size(input_port *port);
int inport_buffer_level(input_port *port);
int output_get_default_bus_config(struct audioCfg *cfg);
int output_get_default_config(struct audioCfg *cfg, bool is_tv);
int output_change_config_format(struct audioCfg *cfg, audio_format_t format);
int output_get_alsa_config(output_port *out_port, struct pcm_config *alsa_config);
int output_get_codec_config(void);

output_port *new_output_port(
        MIXER_OUTPUT_PORT port_index,
        struct audioCfg *src_config,
        struct audioCfg *config,
        size_t buf_frames);

input_port *aml_get_inport(void *adev);
output_port  *aml_get_outport(void *adev);

int free_output_port(output_port *port);
int resize_output_port_buffer(output_port *port, size_t buf_frames);
int outport_get_latency_frames(output_port *port);
int set_inport_pts_valid(input_port *in_port, bool valid);
bool is_inport_pts_valid(input_port *in_port);
void outport_pcm_restart(output_port *port);
int outport_stop_pcm(output_port *port);
int outport_set_dummy(output_port *port, bool en);

#ifdef SUPPORT_KARAOKE
/* set karaoke to audio port */
int outport_set_karaoke(output_port *port, struct kara_manager *kara);
#endif

output_port *new_mc_output_port(struct audioCfg *config, size_t buf_frames);
int free_mc_output_port(output_port *mc_port);
void aml_reset_inport_buf(void *adev);

#endif /* _AUDIO_PORT_H_ */
