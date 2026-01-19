/*
 * Copyright (C) 2018 Amlogic Corporation.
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

#ifndef _AUDIO_EQ_DRC_PARSER_H_
#define _AUDIO_EQ_DRC_PARSER_H_

#define MAX_NAME_SIZE 64
#define MAX_FILE_NAME_SIZE 128
#define MAX_EXT_AMP_NUM 8
#define MAX_EQ_NUM 16
#define MAX_INT_TABLE_MAX 2048
#define MAX_STRING_TABLE_MAX 16384
#define MAX_PEQ_BAND 20
#define MAX_DYNAMIC_PEQ_BAND 8
#define MAX_VOLUME_SECTION 10

/*user setting of PEQ/HPF*/
struct audio_PEQ_param_s {
    int band_id;
    int type;
    int fc;
    float G;
    float Q;
};

struct audio_DRC_param_s {
    float threshold;
    int attack_time;
    int release_time;
};

struct audio_user_setting_s {
    struct audio_PEQ_param_s peqs[MAX_PEQ_BAND];
    struct audio_DRC_param_s drc;
};

/*ini file parser*/
struct audio_file_config_s {
    char ini_header[MAX_NAME_SIZE];
    char ini_file[MAX_FILE_NAME_SIZE];
};

/*software source gain in audio hal*/
struct audio_source_gain_s {
    bool enable;
    float atv;
    float dtv;
    float hdmi;
    float av;
    float media;
};

/*software post gain in audio hal*/
struct audio_post_gain_s {
    bool enable;
    float speaker;
    float spdif_arc;
    float headphone;
    float media2spk_extra_gain;
};

/*software noise gate in audio hal*/
struct audio_noise_gate_s {
    bool aml_ng_enable;
    float aml_ng_level;
    int aml_ng_attack_time;
    int aml_ng_release_time;
};

/*software dynamic PEQ in audio hal*/
struct aml_dynamic_peq {
    int freq;
    float gain;
    float Q;
    int filter_type;
};

struct aml_section_volume {
    int section_min_volume_index;
    int section_max_volume_index;
    struct aml_dynamic_peq dynamic_peq[MAX_DYNAMIC_PEQ_BAND];
};

struct audio_dynamic_PEQ_s {
    bool aml_dynamic_PEQ_enable;
    int aml_dynamic_PEQ_band;
    int aml_volume_section_num;
    struct aml_section_volume section_volume[MAX_VOLUME_SECTION];
};

/*hw volume control in soc or AMP*/
struct audio_volume_s {
    char section_name[MAX_NAME_SIZE];
    bool enable;
    int master;
    char master_name[MAX_NAME_SIZE];
    int ch1;
    char ch1_name[MAX_NAME_SIZE];
    int ch2;
    char ch2_name[MAX_NAME_SIZE];
    int LL_vol;
    char LL_vol_name[MAX_NAME_SIZE];
    int RR_vol;
    char RR_vol_name[MAX_NAME_SIZE];
};

#define CC_AUDIO_REG_DATA_MAX   (32)
#define CC_AUDIO_REG_CNT_MAX    (256)

struct audio_reg_s {
    int len;
    unsigned int data[CC_AUDIO_REG_DATA_MAX];
};

struct audio_data_s {
    int reg_cnt;
    char section_name[MAX_NAME_SIZE];
    struct audio_reg_s regs[CC_AUDIO_REG_CNT_MAX];
};

/*hw eq*/
struct audio_eq_s {
    char section_name[MAX_NAME_SIZE];
    bool enable;
    char eq_name[MAX_NAME_SIZE];
    char eq_enable_name[MAX_NAME_SIZE];
    int eq_byte_mode;
    char eq_table_name[MAX_NAME_SIZE];
    int eq_table_num;
    struct audio_data_s *eq_table[MAX_EQ_NUM];
};

/*hw fullband drc*/
struct audio_fdrc_s {
    char section_name[MAX_NAME_SIZE];
    bool enable;
    char fdrc_name[MAX_NAME_SIZE];
    char fdrc_enable_name[MAX_NAME_SIZE];
    int drc_byte_mode;
    char fdrc_table_name[MAX_NAME_SIZE];
    struct audio_data_s *fdrc_table;
    struct audio_data_s *fdrc_headphone_table;
};

/*hw multiband drc*/
struct audio_mdrc_s {
    char section_name[MAX_NAME_SIZE];
    bool enable;
    char mdrc_enable_name[MAX_NAME_SIZE];
    int drc_byte_mode;
    char crossover_table_name[MAX_NAME_SIZE];
    struct audio_data_s *crossover_table;
    char mdrc_table_name[MAX_NAME_SIZE];
    struct audio_data_s *mdrc_table;
};

/*hw reg*/
struct audio_reg_set_s {
    char section_name[MAX_NAME_SIZE];
    bool enable;
    char reg_name[MAX_NAME_SIZE];
    char reg_enable_name[MAX_NAME_SIZE];
    int reg_byte_mode;
    char reg_table_name[MAX_NAME_SIZE];
    int reg_table_num;
    struct audio_data_s *reg_table;
};
struct audio_eq_drc_info_s {
    int id;
    struct audio_volume_s volume;
    struct audio_eq_s eq;
    struct audio_fdrc_s fdrc;
    struct audio_mdrc_s mdrc;
    struct audio_reg_set_s reg_set;
};

struct eq_drc_data {
    int     card;
    bool    eq_enable_setting;

    struct  audio_source_gain_s s_gain;
    struct  audio_post_gain_s p_gain;
    struct  audio_noise_gate_s noise_gate;
    struct  audio_dynamic_PEQ_s dynamic_PEQ;

    struct  audio_eq_drc_info_s *aml_attr;
    int     ext_amp_num;
    char    ext_amp_name[MAX_NAME_SIZE];
    struct  audio_eq_drc_info_s *ext_attr[MAX_EXT_AMP_NUM];
    struct  audio_user_setting_s user_setting;
    int     aed_lch_volume;
    int     aed_rch_volume;
    int     aed_master_volume;
};

typedef enum AML_EQDRC_DEVICE_SOURCE {
    AML_EQDRC_SRC_SPEAKER = 0, //speaker
    AML_EQDRC_SRC_HEADPHONE = 1, //headphone
} eEqDrc_Device_Source;

#ifdef __cplusplus
extern "C" {
#endif

int parse_audio_sum(const char *file_name, char *model_name, struct audio_file_config_s *dev_cfg);
int parse_audio_gain(char *file_name, struct eq_drc_data *p_attr);
int parse_audio_eq_drc_status(char *file_name, struct audio_eq_drc_info_s *p_attr);
int parse_audio_eq_drc_table(char *file_name, struct audio_eq_drc_info_s *p_attr);
int parse_AMP_num(char *file_name, struct eq_drc_data *p_attr);
int parse_AMP_name(char *file_name, struct eq_drc_data *p_attr);
void free_eq_drc_table(struct audio_eq_drc_info_s *p_attr);
int parse_user_setting(char *file_name, struct audio_user_setting_s *user_setting);

#ifdef __cplusplus
}
#endif

#endif //_AUDIO_EQ_DRC_PARSER_H_
