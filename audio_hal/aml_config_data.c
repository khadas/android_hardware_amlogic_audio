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
#define LOG_TAG "audio_hw_hal_cfgdata"


#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <cutils/log.h>
#include <string.h>
#include <hardware/audio.h>
#include <audio_hw_utils.h>

#include "aml_config_data.h"
#include "device_proxy/channel_layout.h"


typedef struct edid_info_struct {
    enum AML_EDID_TYPE edid_type;
    char name[128];
} edid_info_struct_t;

edid_info_struct_t aml_edid_info_list[EDID_MAX_ITEM] = {
    {EDID_MS12_CONFIG_X,          "edid_of_ms12_config_X"},
    {EDID_MS12_CONFIG_Y,          "edid_of_ms12_config_Y"},
    {EDID_MS12_CONFIG_Z,          "edid_of_ms12_config_Z"},
    {EDID_DDP_LICENSE,            "edid_of_ddp_license"},
    {EDID_DTS_M6,                 "edid_of_dts_m6"},
    {EDID_DTSX,                   "edid_of_dtsx"},
    {EDID_MPEGH,                  "edid_of_mpegh"},
    {EDID_PCM,                    "edid_of_pcm"},
};

void aml_parse_edid_info_from_json_file(struct audio_board_config *config)
{
    /* Parse edid information from file "aml_audio_config.json". */
    char *pt = NULL, *tmp = NULL, *edid_array = NULL;
    int i, j, remainder = 0;

    memset(config->edid_length, 0, EDID_TYPE_LEN);

    for (i = 0; i < EDID_TYPE_LEN; i++) {
         const char* edid_str = aml_get_jason_str_value(aml_edid_info_list[i].name, NULL);
         if (NULL != edid_str) {
             AM_LOGI("edid_str=%s", edid_str);

             edid_array = &config->edid_array[i][0];
             memset(edid_array, 0, EDID_ARRAY_LEN);

             j = 0;
             pt = strtok_r ((char*)edid_str, "[], ", &tmp);
             while (pt != NULL) {
                edid_array[j] = atoi (pt);
                pt = strtok_r (NULL, "[], ", &tmp);
                j++;
             }
             config->edid_length[i] = j;
             remainder = j % 3;
             if (remainder != 0) {
                 memset(edid_array, 0, EDID_ARRAY_LEN);
                 config->edid_length[i] = 0;
             }
         } else {
             AM_LOGI("No edid information of type %s", aml_edid_info_list[i].name);
         }
    }
}

void aml_audio_board_config_init(struct audio_board_config *config)
{
    config->hdmitx_src = -1;
    config->hdmitx_hbr_src = -1;
    config->hdmitx_multi_ch_src = -1;
    config->cpux_affinity_support = -1;

    if (aml_audio_config_parser() == 0) {
        config->hdmitx_src = aml_get_jason_int_value("HDMITX_Src_Select", -1);
        if (config->hdmitx_src != -1) {
            config->spdif_independent = true;
        }

        config->hdmitx_multi_ch_src = aml_get_jason_int_value("HDMITX_Multi_CH_Src_Select", -1);
        config->hdmitx_hbr_src = aml_get_jason_int_value("HDMITX_HBR_Src_Select", -1);
        config->default_alsa_ch = aml_get_jason_int_value("ALSA_Speaker_Channels", 2);
        if (config->default_alsa_ch > 2) {
            config->is_multi_channel_spk = true;
        }
        config->config_alsa_output_ch = aml_get_jason_int_value("Config_ALSA_Speaker_Channels", 0);
        /* alsa speaker layout init parse by jason file */
        const char *alsa_layout_str = aml_get_jason_str_value("ALSA_Speaker_layout", "0");
        if (config->alsa_spk_layout) {
            free(config->alsa_spk_layout);
        }
        config->alsa_spk_layout = alsa_layout_str ? strdup(alsa_layout_str) : NULL;

        /* dap speaker layout init parse by jason file */
        const char* real_spk_layout_str = aml_get_jason_str_value("Real_Speaker_Layout", "0");
        int ret = parse_real_spk_layout(real_spk_layout_str, &config->real_spk_layout_mask);
        if (ret < 0) {
            ALOGE("ret:%d, parse_real_spk_layout failed", ret);
        } else {
            ALOGD("real_spk_layout_mask:0x%x", config->real_spk_layout_mask);
        }
        /* get proxy use case and default USECASE_PLAYBACK_STEREO_HEADPHONE_SPDIF */
        config->proxy_use_case = aml_get_jason_int_value("Proxy_Use_Case", 3);

        config->ms12_output_mask = aml_get_jason_int_value("MS12_Output_Masks", 0);
        config->DTS_output_ch = aml_get_jason_int_value("DTS_Output_Channels", 0);
        config->cpux_affinity_support = aml_get_jason_int_value("CPUX_Affinity_Support", -1);
        config->audio_process_bitwidth    = aml_get_jason_int_value("Audio_Process_BitWidth", 32);
        config->audio_hw_samesource_enable    = aml_get_jason_int_value("Audio_HW_SameSource_Enable", 1);
        config->low_power = aml_get_jason_int_value("Audio_Low_Power", 0);
#ifdef SUPPORT_KARAOKE
        /* get project config of karaoke */
        karaoke_get_project_config((void *)config);
#endif
        /*The default channel mask in the sbr json file is AUDIO_CHANNEL_OUT-STEREO = 0x3u*/
        if (aml_audio_check_sbr_product()) {
            config->sbr_default_channel_masks = aml_get_jason_int_value("SBR_Default_Channel_Masks", -1);
            if (config->is_multi_channel_spk) {
                config->sbr_default_channel_masks = config->real_spk_layout_mask;
            }
        }

        /* Start: Audio Setting UI/Core relevant configurations */
        /*if not support MS12, to change Dolby_MS12_Audio_Config with "-1" in adev_open() */
        const char* str_val = aml_get_jason_str_value("Dolby_MS12_Audio_Config", "Y");
        if (strcasestr(str_val, "Z") != NULL) {
            config->dolby_ms12_audio_config = MS12_CONFIG_Z;
        } else if (strcasestr(str_val, "X") != NULL) {
            config->dolby_ms12_audio_config = MS12_CONFIG_X;
        } else if (strcasestr(str_val, "W") != NULL) {
            config->dolby_ms12_audio_config = MS12_CONFIG_W;
        } else {
            config->dolby_ms12_audio_config = MS12_CONFIG_Y;
        }
        str_val = aml_get_jason_str_value("OTT_Dolby_MS12_Audio_Config", "N");
        if (strcasestr(str_val, "Z") != NULL) {
            config->ott_dolby_ms12_audio_config = MS12_CONFIG_Z;
        } else if (strcasestr(str_val, "X") != NULL) {
            config->ott_dolby_ms12_audio_config = MS12_CONFIG_X;
        } else if (strcasestr(str_val, "Y") != NULL) {
            config->ott_dolby_ms12_audio_config = MS12_CONFIG_Y;
        } else {
            config->ott_dolby_ms12_audio_config = -1;
        }
        config->dts_virtualx_audio_config = aml_get_jason_int_value("Dts_Virtualx_Audio_Config", 0);
        config->effect_EQ_Audio_Config = aml_get_jason_int_value("Effect_EQ_Audio_Config", 0);
        config->effect_Balance_Audio_Config = aml_get_jason_int_value("Effect_Balance_Audio_Config", 0);
        config->effect_TrebleBass_Audio_Config = aml_get_jason_int_value("Effect_TrebleBass_Audio_Config", 0);
        config->effect_VirtualSurround_Audio_Config = aml_get_jason_int_value("Effect_VirtualSurround_Audio_Config", 0);
        config->effect_DPE_Audio_Config = aml_get_jason_int_value("Effect_DPE_Audio_Config", 0);
        config->effect_aml_peq_Audio_Config = aml_get_jason_int_value("Aml_Peq_Audio_Config", 0);
        config->dolby_DRC_Audio_Config = aml_get_jason_int_value("Dolby_DRC_Audio_Config", 0);
        config->dts_DRC_Audio_Config = aml_get_jason_int_value("Dts_DRC_Audio_Config", 0);
        config->audio_Latency_Config = aml_get_jason_int_value("Audio_Latency_Config", 0);
        config->force_DDP_Config = aml_get_jason_int_value("Force_DDP_Config", 0);
        config->passthrough_Audio_Config = aml_get_jason_int_value("Passthrough_Audio_Config", 0);
        config->engineer_Mode_Audio_Config = aml_get_jason_int_value("Engineer_Mode_Audio_Config", 0);
        config->volume_eq_config = aml_get_jason_int_value("Effect_Volume_Eq_Config", 0);
        config->ai_audio_config = aml_get_jason_int_value("Effect_Ai_Audio_Config", 0);
        config->ai_de_config = aml_get_jason_int_value("Effect_Ai_De_Config", 0);
        config->ai_aq_config = aml_get_jason_int_value("Effect_Ai_Aq_Config", 0);
        config->ai_loudness_config = aml_get_jason_int_value("Effect_Ai_Loudness_Config", 0);
        config->ai_vocal_isolate_config = aml_get_jason_int_value("Effect_Ai_Vocal_Isolate_Config", 0);
        config->sbr_spk_ott_hbr_same_tdm = aml_get_jason_int_value("SBR_Speaker_OTT_HBR_Same_TDM", 0);
        config->global_Mic_Device_Type = aml_get_jason_int_value("Global_Mic_Device_Type_Config", 0);
        config->vad_Switch_Audio_Config = aml_get_jason_int_value("VAD_Switch_Audio_Config", 0);
        config->effect_DBX_Audio_Config = aml_get_jason_int_value("Effect_DBX_Audio_Config", 0);
        config->use_hwmixer_for_hdmiin = aml_get_jason_int_value("Use_hwmixer_for_hdmiin", 0);
        /* End: Audio Setting UI/Core relevant configurations */

        /* get config of alsa device id for builtinmic, default -1 for using pdm device */
        config->builtinmic_alsa_dev_id = aml_get_jason_int_value("Builtinmic_Alsa_Dev_Id", -1);
        /* config for aaudio whether try to use hwmixer and default 0 means disable */
        config->aaudio_hwmixer_enable = aml_get_jason_int_value("AAudio_Hwmixer_Enable", 0);
        config->audio_single_spk_reset_enable = aml_get_jason_int_value("Audio_Single_SPK_Reset_Enable", 0);
        config->fixed_digital_output_volume = aml_get_jason_int_value("Fixed_Digital_Audio_Volume", 1);
        config->spk_delay_unmute_duration = aml_get_jason_int_value("Audio_Switching_SPK_Delay_Unmute_Duration", 1900);
    } else {
        ALOGW("%s() Fail!", __func__);
    }
}

bool aml_audio_parse_edid_info_from_json_file(struct audio_board_config *config)
{
    if (aml_audio_config_parser_l(AML_AUDIO_EDID_FILE_PATH) == 0) {
        aml_parse_edid_info_from_json_file(config);
        return 1;
    } else {
        ALOGW("%s() No edid json file!", __func__);
        return 0;
    }
}

char * get_parameters_from_json_config(struct audio_board_config *board_config, const char *keys)
{
    char temp_buf[AUDIO_HAL_CHAR_MAX_LEN] = {0};
    if (!strcmp(keys, "Dolby_MS12_Audio_Config")) {
        /* if config W (3), further to refine here! */
        sprintf(temp_buf, "Dolby_MS12_Audio_Config=%s",
            (board_config->dolby_ms12_audio_config >= 2 ? "Z" :\
            (board_config->dolby_ms12_audio_config == 0 ? "Y" :\
            (board_config->dolby_ms12_audio_config == 1 ? "X" :"N"))));
        ALOGV("%s() temp_buf=%s",__func__, temp_buf);
        return strdup(temp_buf);
    } else if (!strcmp(keys, "OTT_Dolby_MS12_Audio_Config")) {
        sprintf(temp_buf, "OTT_Dolby_MS12_Audio_Config=%s",
            (board_config->ott_dolby_ms12_audio_config == MS12_CONFIG_Z ? "Z" :\
            (board_config->ott_dolby_ms12_audio_config == MS12_CONFIG_Y ? "Y" :\
            (board_config->ott_dolby_ms12_audio_config == MS12_CONFIG_X ? "X" :"N"))));
        ALOGV("%s() temp_buf=%s",__func__, temp_buf);
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Dts_Virtualx_Audio_Config")) {
        sprintf(temp_buf, "Dts_Virtualx_Audio_Config=%s",
            (((board_config->dts_virtualx_audio_config == 1) && Check_VX_lib()) ? "1" : "0"));
        ALOGV("%s() temp_buf=%s",__func__, temp_buf);
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_EQ_Audio_Config")) {
        sprintf(temp_buf, "Effect_EQ_Audio_Config=%s",
            (board_config->effect_EQ_Audio_Config == 1 ? "1" :\
            (board_config->effect_EQ_Audio_Config == 5 ? "5" :\
            (board_config->effect_EQ_Audio_Config == 7 ? "7" :\
            (board_config->effect_EQ_Audio_Config == 9 ? "9" : "0")))));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_Balance_Audio_Config")) {
        sprintf(temp_buf, "Effect_Balance_Audio_Config=%s",
            (board_config->effect_Balance_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_TrebleBass_Audio_Config")) {
        sprintf(temp_buf, "Effect_TrebleBass_Audio_Config=%s",
            (board_config->effect_TrebleBass_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_VirtualSurround_Audio_Config")) {
        sprintf(temp_buf, "Effect_VirtualSurround_Audio_Config=%s",
            (board_config->effect_VirtualSurround_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_DPE_Audio_Config")) {
        sprintf(temp_buf, "Effect_DPE_Audio_Config=%s",
            (board_config->effect_DPE_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Aml_Peq_Audio_Config")) {
        sprintf(temp_buf, "Aml_Peq_Audio_Config=%s",
            (board_config->effect_aml_peq_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Dolby_DRC_Audio_Config")) {
        sprintf(temp_buf, "Dolby_DRC_Audio_Config=%s",
            (board_config->dolby_DRC_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Dts_DRC_Audio_Config")) {
        sprintf(temp_buf, "Dts_DRC_Audio_Config=%s",
            (board_config->dts_DRC_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Audio_Latency_Config")) {
        sprintf(temp_buf, "Audio_Latency_Config=%s",
            (board_config->audio_Latency_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Force_DDP_Config")) {
        sprintf(temp_buf, "Force_DDP_Config=%s",
            (board_config->force_DDP_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    }  else if (!strcmp(keys, "Passthrough_Audio_Config")) {
        sprintf(temp_buf, "Passthrough_Audio_Config=%s",
            (board_config->passthrough_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Engineer_Mode_Audio_Config")) {
        sprintf(temp_buf, "Engineer_Mode_Audio_Config=%s",
            (board_config->engineer_Mode_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_Volume_Eq_Config")) {
        sprintf(temp_buf, "Effect_Volume_Eq_Config=%s",
             (board_config->volume_eq_config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_Ai_Audio_Config")) {
        sprintf(temp_buf, "Effect_Ai_Audio_Config=%s",
             (board_config->ai_audio_config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_Ai_De_Config")) {
        sprintf(temp_buf, "Effect_Ai_De_Config=%s",
             ((board_config->ai_de_config == 1 && board_config->ai_audio_config == 1) ? "1" : "0"));
        return strdup(temp_buf);
    }  else if (!strcmp(keys, "Effect_Ai_Aq_Config")) {
        sprintf(temp_buf, "Effect_Ai_Aq_Config=%s",
             ((board_config->ai_aq_config == 1 && board_config->ai_audio_config == 1) ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_Ai_Loudness_Config")) {
        sprintf(temp_buf, "Effect_Ai_Loudness_Config=%s",
             ((board_config->ai_loudness_config == 1 && board_config->ai_audio_config == 1) ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_Ai_Vocal_Isolate_Config")) {
        sprintf(temp_buf, "Effect_Ai_Vocal_Isolate_Config=%s",
             ((board_config->ai_vocal_isolate_config == 1 && board_config->ai_audio_config == 1) ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Global_Mic_Device_Type_Config")) {
        sprintf(temp_buf, "Global_Mic_Device_Type_Config=%s",
            (board_config->global_Mic_Device_Type == 0 ? "0" :\
            (board_config->global_Mic_Device_Type == 1 ? "1" :\
            (board_config->global_Mic_Device_Type == 2 ? "2" :\
            (board_config->global_Mic_Device_Type == 3 ? "3" : "0")))));
        return strdup(temp_buf);
    }  else if (!strcmp(keys, "VAD_Switch_Audio_Config")) {
        sprintf(temp_buf, "VAD_Switch_Audio_Config=%s",
            (board_config->vad_Switch_Audio_Config == 1 ? "1" : "0"));
    } else if (!strcmp(keys, "builtinmic_alsa_dev_id_Config")) {
        sprintf(temp_buf, "builtinmic_alsa_dev_id_Config=%s",
             (board_config->builtinmic_alsa_dev_id != -1 ? "1" : "0"));
        return strdup(temp_buf);
    } else if (!strcmp(keys, "Effect_DBX_Audio_Config")) {
        sprintf(temp_buf, "Effect_DBX_Audio_Config=%s",
            (board_config->effect_DBX_Audio_Config == 1 ? "1" : "0"));
        return strdup(temp_buf);
    }

    return NULL;
}

