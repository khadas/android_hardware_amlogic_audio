/*
 * Copyright (C) 2019 Amlogic Corporation.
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
#ifndef _AML_CONFIG_DATA_H_
#define _AML_CONFIG_DATA_H_

#include <stdbool.h>
#include <aml_alsa_mixer.h>

#include "aml_config_parser.h"
#ifdef SUPPORT_KARAOKE
#include "karaoke_manager.h"
#endif

#define EDID_TYPE_LEN 8
#define EDID_ARRAY_LEN 12

enum AML_EDID_TYPE {
    EDID_MS12_CONFIG_X = 0,
    EDID_MS12_CONFIG_Y,
    EDID_MS12_CONFIG_Z,
    EDID_DDP_LICENSE,
    EDID_DTS_M6,
    EDID_DTSX,
    EDID_MPEGH,
    EDID_PCM,
    EDID_MAX_ITEM,
};

/* board specific json configs */
struct audio_board_config {
    int hdmitx_src; /* HDMITX src select for TDM */
    bool spdif_independent;  /*spdif output can be independent with HDMI output*/
    enum AML_SRC_TO_HDMITX hdmitx_multi_ch_src;
    enum AML_SRC_TO_HDMITX hdmitx_hbr_src;
    /*
    defined for default speaker alsa output channels:
    stb: 2: default stereo channel mask.
    tv:  2: default remap to 8 channels(2ch speaker,2ch spdif,2ch headphone)
         8: multi-channel, layout defined by alsa_spk_layout
    soundbar: 2: default, stereo channel mask;
              8: multi-channel, layout defined by alsa_spk_layout
    */
    int default_alsa_ch;
    /* multi-channel flag */
    int is_multi_channel_spk;
    /*multi-channel alsa speaker layout */
    char *alsa_spk_layout;
    /* multi-channel real speaker layout */
    int real_spk_layout_mask;
    /* proxy use case for hp/spdif/arc output and defined from audio_usecase_t */
    int proxy_use_case;
    int DTS_output_ch;
    int cpux_affinity_support;
    int audio_process_bitwidth;   /*this control the bidwidth of audio hal processing*/
    int audio_hw_samesource_enable; /*this variable indicates samesource enable or disable in driver, default is enable*/
    int config_alsa_output_ch;/*similar to default_alsa_ch,use for speaker output channels*/
#ifdef SUPPORT_KARAOKE
    struct karaoke_config usb_kara_config; /* usb karaoke config */
    struct karaoke_config linein_kara_config; /* linein karaoke config */
#endif
    int low_power;                /*when there is no audio playing, enter standby mode and close alsa device*/
    /*
      -1: Not support MS12
      0: config with Y
      1: config with X
      2: config with Z
    */
    int dolby_ms12_audio_config;
    /*
      0: off virtualx
      1: on virtualx
    */
    int dts_virtualx_audio_config;
    /*
      0: off HPEQ
      1/5: on 5 band HPEQ
      7: on 5 band HPEQ
      9: on 9 band HPEQ
    */
    int effect_EQ_Audio_Config;
    /*
      0: off Balance
      1: on Balance
    */
    int effect_Balance_Audio_Config;
    /*
      0: off Balance
      1: on Balance
    */
    int effect_TrebleBass_Audio_Config;
    /*
      0: off VirtualSurround
      1: on VirtualSurround
    */
    int effect_VirtualSurround_Audio_Config;
    /*
      0: off DPE
      1: on DPE
    */
    int effect_DPE_Audio_Config;
    /*
    */
   int effect_aml_peq_Audio_Config;
    /*
      0: hide Dolby DRC UI
      1: Display Dolby DRC UI
    */
    int dolby_DRC_Audio_Config;
    /*
      0: hide DTS DRC UI
      1: display DTS DRC UI
    */
    int dts_DRC_Audio_Config;
    /*
      0: hide audio latency UI
      1: display audio latency UI
    */
    int audio_Latency_Config;
    /*
      0: hide force DDP UI
      1: display force DDP UI
    */
    int force_DDP_Config;
    /*
      Advanced -> Select format -> Sub UI: Passthrough
      0: hide passthrough UI
      1: display passthrough under "Select format"
    */
    int passthrough_Audio_Config;
    /*
      0: hide EQ Volume UI
      1: display EQ Volume UI
    */
    int volume_eq_config;

    /*
      0: enable AI Audio
      1: disable AI Audio
    */
    int ai_audio_config;
    /*
      0: hide AI DE UI
      1: display AI DE UI
    */
    int ai_de_config;
    /*
      0: hide AI AQ UI
      1: display AI AQ UI
    */
    int ai_aq_config;
    /*
      0: hide AI Loudness UI
      1: display AI Loudness UI
    */
    int ai_loudness_config;
    /*
      0: hide AI vocal isolate UI
      1: display AI vocal isolate UI
    */
    int ai_vocal_isolate_config;

    /*
      0: hide engineer Mode UI
      1: display engineer Mode UI
    */
    int engineer_Mode_Audio_Config;

    /*
      0: Soundbar, Speaker(8ch-PCM) vs HDMI(MAT), HBR do not use a same TDM.
      1: Soundbar, Speaker(8ch-PCM) vs HDMI(MAT), HBR use a same TDM.
    */
    int sbr_spk_ott_hbr_same_tdm;

    /*
      some models of chips do not support pdm
      some projects do not use pdm for builtinmic
      define alsa device id for builtinmic
      -1: use default id of pdm device (default -1)
      >= 0: specific alsa device id for builtinmic
    */
    int builtinmic_alsa_dev_id;

    /*
      The type of Global Mic for UI
      0: None
      1: USB
      2: Linein
      3: USB + Linein
    */
    int global_Mic_Device_Type;

    /*
      0: hide VAD Switch UI
      1: display VAD Switch UI
    */
   int vad_Switch_Audio_Config;
    /*
      Currently, the OTT MS12 config X differs from the general MS12 config X
      -1: Not support MS12
      1: config with X but there are functional differences
    */
   int ott_dolby_ms12_audio_config;
   /*
      0: hide DBX UI
      1: display DBX UI
    */
   int effect_DBX_Audio_Config;

   /*
      Flag for AAudio enable hwmixer flow or not
      0: disable
      1: enable
    */
    int aaudio_hwmixer_enable;

    /*
       Flag for single spk reset enable or not
       0: disable
       1: enable
     */
    int audio_single_spk_reset_enable;
    /*
       Flag for loading edid from json file or not
       0: disable
       1: enable
    */
    int load_edid_from_json_file;

    /* Edid info */
    char edid_array[EDID_TYPE_LEN][EDID_ARRAY_LEN];
    int edid_length[EDID_TYPE_LEN];
   /*
      It can use hardware mixer to reduce the latency in game mode of hdmi.
      0: Hardware mixer disable
      1: Hardware mixer enable
    */
   int use_hwmixer_for_hdmiin;

    /*
       Flag for spdif/arc/hdmi pcm volume control
       0: volume bar affect audio data
       1: audio data keep original
    */
    int fixed_digital_output_volume;

    /*
      it is used to config spk delay unmute duration.
      default is 800ms.
    */
    int spk_delay_unmute_duration;

    /*
      it is used to config mpegh system setting ui show or not.
    */
    int mpegh_setting_ui_enable;
};

void aml_audio_board_config_init(struct audio_board_config *config);
char * get_parameters_from_json_config(struct audio_board_config *board_config, const char *keys);
bool aml_audio_parse_edid_info_from_json_file(struct audio_board_config *config);
#endif
