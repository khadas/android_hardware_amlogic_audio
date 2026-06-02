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

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <cutils/log.h>
#include <tinyalsa/asoundlib.h>
#include <cutils/properties.h>
#include <sys/types.h>

#include "audio_hw.h"
#include "audio_eq_drc_compensation.h"
#include "audio_hw_utils.h"
#include "aml_volume_utils.h"
#include "aml_malloc_debug.h"
#include "aml_EQ_param_gen.h"
#include "aml_DRC_param_gen.h"
#include "audio_post_process.h"
#include "aml_audio_nonms12_render.h"
#include "aml_peq.h"
#include "dolby_lib_api.h"
#include "alsa_device_parser.h"
#include "aml_audio_command_worker.h"
#include "aml_audio_aloop_record.h"
#include "../vendor_process/libaudioeffect/Utility/LibAudioEffect.h"
#include "aml_audio_ai_core.h"
#include "aml_audio_ai_config.h"
#include "AmlEffectIniUtils.h"
#include "aml_effect_fade_in_out.h"

#undef  LOG_TAG
#define LOG_TAG  "audio_hw_aq"

static struct audio_file_config_s dev_cfg[3] = {
    {/*amlogic inner EQ & DRC*/
        "AMLOGIC_SOC_INI_PATH",
        "",
    },
    {/*AML amp EQ & DRC*/
        "AML_AMP_INI_PATH",
        "",
    },
    {/*ext amp EQ & DRC*/
        "EXT_AMP_INI_PATH",
        "",
    },
};

uint32_t swapInt32(uint32_t value)
{
    return ((value & 0x000000FF) << 24) |
           ((value & 0x0000FF00) << 8) |
           ((value & 0x00FF0000) >> 8) |
           ((value & 0xFF000000) >> 24) ;
}

int16_t swapInt16(int16_t value)
{
    return ((value & 0x00FF) << 8) |
           ((value & 0xFF00) >> 8) ;
}

int eq_drc_ctl_value_set(int card, int val, char *name)
{
    int ret = -1, i, num_ctl_values;
    struct mixer_ctl *ctl;
    struct mixer *mixer;

    mixer = mixer_open(card);
    if (mixer == NULL) {
        ALOGE("%s: mixer is closed", __FUNCTION__);
        return -1;
    }

    ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl == NULL) {
        ALOGE("%s: get mixer ctl failed: %s", __FUNCTION__, name);
        goto ERROR;
    }

    num_ctl_values = mixer_ctl_get_num_values(ctl);
    for (i = 0; i < num_ctl_values; i++) {
        if (mixer_ctl_set_value(ctl, i, val)) {
            ALOGE("%s: set value = %d failed", __FUNCTION__, val);
            goto ERROR;
        }
    }

    ret = 0;
ERROR:
    mixer_close(mixer);
    return ret;
}

static int eq_drc_ctl_value_get(int card, char *name)
{
    int value = -1;
    struct mixer_ctl *ctl;
    struct mixer *mixer;

    mixer = mixer_open(card);
    if (mixer == NULL) {
        ALOGE("%s: mixer is closed", __FUNCTION__);
        return -1;
    }

    ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl == NULL) {
        ALOGE("%s: get mixer ctl failed: %s", __FUNCTION__, name);
        goto ERROR;
    }

    value = mixer_ctl_get_value(ctl, 0);

ERROR:
    mixer_close(mixer);
    return value;
}

static int eq_status_set(struct audio_eq_drc_info_s *p_attr, int card, bool force_disable)
{
    int ret;

    if (force_disable)
        ret = eq_drc_ctl_value_set(card, 0, p_attr->eq.eq_enable_name);
    else
        ret = eq_drc_ctl_value_set(card, p_attr->eq.enable, p_attr->eq.eq_enable_name);

    if (ret < 0) {
        ALOGE("%s: set EQ status failed", __FUNCTION__);
    }

    return ret;
}


static int drc_status_set(struct audio_eq_drc_info_s *p_attr, int card, bool force_disable)
{
    int ret;

    if (force_disable)
        ret = eq_drc_ctl_value_set(card, 0, p_attr->fdrc.fdrc_enable_name);
    else
        ret = eq_drc_ctl_value_set(card, p_attr->fdrc.enable, p_attr->fdrc.fdrc_enable_name);

    if (ret < 0) {
        ALOGE("%s: set DRC status failed", __FUNCTION__);
    };

    if (force_disable)
        ret = eq_drc_ctl_value_set(card, 0, p_attr->mdrc.mdrc_enable_name);
    else
        ret = eq_drc_ctl_value_set(card, p_attr->mdrc.enable, p_attr->mdrc.mdrc_enable_name);

    if (ret < 0) {
        ALOGE("%s: set MDRC status failed", __FUNCTION__);
    };

    return ret;
}

int eq_drc_set_eq_param(void *eqData, bool is_eq_enable)
{
     int ret = 0;
     int card = 0;
     struct audio_PEQ_param_s *eq_data = (struct audio_PEQ_param_s *)eqData;

     card = alsa_device_get_card_index();
     if (is_eq_enable) {
        //do eq enable action
        ret = eq_drc_ctl_value_set(card, is_eq_enable, "AED EQ enable");
        if (ret < 0) {
            ALOGI("%s:open AED EQ enable fail", __func__);
        }
     } else {
        setpar_eq(eq_data->G,
                     eq_data->Q,
                     eq_data->fc,
                     eq_data->type,
                     eq_data->band_id);
        aml_audio_free(eq_data);
    }

    return 0;
}

static int reg_setting_status_set(struct audio_eq_drc_info_s *p_attr, int card)
{
    int ret;

    ret = eq_drc_ctl_value_set(card, p_attr->reg_set.enable, p_attr->reg_set.reg_enable_name);
    if (ret < 0) {
        ALOGE("%s: set reg status failed", __FUNCTION__);
    }

    return ret;
}

static int volume_set(struct audio_eq_drc_info_s *p_attr, int card)
{
    int ret = 0;

    if (!p_attr->volume.enable)
        goto exit;

    ret = eq_drc_ctl_value_set(card, p_attr->volume.master, p_attr->volume.master_name);
    if (ret < 0) {
        ALOGE("%s: set Master volume failed", __FUNCTION__);
    }

    ret = eq_drc_ctl_value_set(card, p_attr->volume.ch1, p_attr->volume.ch1_name);
    if (ret < 0) {
        ALOGE("%s: set CH1 volume failed", __FUNCTION__);
    }

    ret = eq_drc_ctl_value_set(card, p_attr->volume.ch2, p_attr->volume.ch2_name);
    if (ret < 0) {
        ALOGE("%s: set CH2 volume failed", __FUNCTION__);
    }

    ret = eq_drc_ctl_value_set(card, p_attr->volume.LL_vol, p_attr->volume.LL_vol_name);
    if (ret < 0) {
        ALOGE("%s: set LL volume failed", __FUNCTION__);
    }

    ret = eq_drc_ctl_value_set(card, p_attr->volume.RR_vol, p_attr->volume.RR_vol_name);
    if (ret < 0) {
        ALOGE("%s: set RR volume failed", __FUNCTION__);
    }

exit:
    return ret;
}

static int aml_table_set(struct audio_data_s *table, int card, char *name)
{
    struct mixer_ctl *ctl;
    struct mixer *mixer;
    char param_buf[1024];
    int byte_size = 0;
    unsigned int *ptr;

    mixer = mixer_open(card);
    if (mixer == NULL) {
        ALOGE("%s: mixer is closed", __FUNCTION__);
        return -1;
    }

    ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl == NULL) {
        ALOGE("%s: get mixer ctl failed", __FUNCTION__);
        goto ERROR;
    }

    for (int i = 0; i < table->reg_cnt; i++) {
        ptr = table->regs[i].data;
        memset(param_buf, 0, 1024);
        byte_size = sprintf(param_buf, "0x%x ", *ptr++);
        for (int j = 1; j < table->regs[i].len; j++) {
            byte_size += sprintf(param_buf + byte_size, "0x%8.8x ", *ptr++);
        }
        int ret = mixer_ctl_set_array(ctl, param_buf, byte_size);
        if (ret < 0)
            ALOGE("[%s:%d] failed to set array, error: %d\n",
                    __FUNCTION__, __LINE__, ret);
    }

ERROR:
    mixer_close(mixer);
    return 0;
}

static int drc_set(struct eq_drc_data *pdata)
{
    char *name = pdata->aml_attr->fdrc.fdrc_table_name;
    struct audio_data_s *table = pdata->aml_attr->fdrc.fdrc_table;

    /*fullband drc setting*/
    if (pdata->aml_attr->fdrc.enable)
        aml_table_set(table, pdata->card, name);

    if (pdata->aml_attr->mdrc.enable) {
        name = pdata->aml_attr->mdrc.mdrc_table_name;
        table = pdata->aml_attr->mdrc.mdrc_table;

        /*multiband drc setting*/
        aml_table_set(table, pdata->card, name);

        name = pdata->aml_attr->mdrc.crossover_table_name;
        table = pdata->aml_attr->mdrc.crossover_table;

        /*multiband drc crossover setting*/
        aml_table_set(table, pdata->card, name);
    }
    return 0;
}

static int eq_mode_set(struct eq_drc_data *pdata, int eq_mode)
{
    struct audio_data_s *table = pdata->aml_attr->eq.eq_table[eq_mode];
    char *name = pdata->aml_attr->eq.eq_table_name;

    if (eq_mode >= pdata->aml_attr->eq.eq_table_num) {
        ALOGE("%s: eq mode is invalid", __FUNCTION__);
        return -1;
    }

    if (pdata->aml_attr->eq.enable)
        aml_table_set(table, pdata->card, name);

    return 0;
}

static int ext_table_set(struct audio_data_s *table, int card, char *name)
{
    struct mixer_ctl *ctl;
    struct mixer *mixer;
    unsigned int tlv_header_size = 0, tlv_size = 0;
    char *param_buf, *param_ptr;
    unsigned int *ptr;

    if (table == NULL) {
        ALOGE("%s: didn't get the table!", __FUNCTION__);
        return -1;
    }

    mixer = mixer_open(card);
    if (mixer == NULL) {
        ALOGE("%s: mixer is closed", __FUNCTION__);
        return -1;
    }

    ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl == NULL) {
        ALOGE("%s: get mixer ctl failed", __FUNCTION__);
        goto ERROR;
    }

    if (mixer_ctl_is_access_tlv_rw(ctl)) {
        tlv_header_size = TLV_HEADER_SIZE;
    }

    param_buf = (char *)aml_audio_calloc(1, (MAX_STRING_TABLE_MAX * sizeof(char)));
    if (param_buf == NULL) {
        goto ERROR;
    }

    param_ptr = param_buf + tlv_header_size;

    for (int i = 0; i < table->reg_cnt; i++) {
        for (int j = 0; j < table->regs[i].len; j++, param_ptr++) {
            *param_ptr = (char)table->regs[i].data[j];
        }
        tlv_size += table->regs[i].len;
    }

    ptr = (unsigned int *)param_buf;
    if (mixer_ctl_is_access_tlv_rw(ctl)) {
        ptr[0] = 0;
        ptr[1] = tlv_size;
    }

    ALOGD("%s: param_count = %d, name = %s, tlv_header_size = %d",
            __FUNCTION__, tlv_size, name, tlv_header_size);

    int ret = mixer_ctl_set_array(ctl, param_buf, (tlv_size + tlv_header_size));
    if (ret < 0)
        ALOGE("[%s:%d] failed to set array, error: %d\n",
                __FUNCTION__, __LINE__, ret);

    aml_audio_free(param_buf);
ERROR:
    mixer_close(mixer);
    return 0;
}

int ext_eq_mode_set(struct eq_drc_data *pdata, int eq_mode, int amp_num)
{
    struct audio_data_s *table = pdata->ext_attr[amp_num]->eq.eq_table[eq_mode];
    char *name = pdata->ext_attr[amp_num]->eq.eq_table_name;

    if (eq_mode >= pdata->ext_attr[amp_num]->eq.eq_table_num) {
        ALOGE("%s: eq mode is invalid", __FUNCTION__);
        return -1;
    }

    if (pdata->ext_attr[amp_num]->eq.enable) {
       if (strcasestr(pdata->ext_amp_name, "P555") != NULL)
           aml_table_set(table, pdata->card, name);
       else
           ext_table_set(table, pdata->card, name);
    }

    return 0;
}

static int ext_drc_set(struct eq_drc_data *pdata, int amp_num)
{
    struct audio_data_s *table =  pdata->ext_attr[amp_num]->fdrc.fdrc_table;
    char *name = pdata->ext_attr[amp_num]->fdrc.fdrc_table_name;

    if (pdata->ext_attr[amp_num]->fdrc.enable) {
       if (strcasestr(pdata->ext_amp_name, "P555") != NULL)
           aml_table_set(table, pdata->card, name);
       else
           ext_table_set(table, pdata->card, name);
    }
    return 0;
}

int ext_req_val_set(struct eq_drc_data *pdata, int amp_num)
{
    struct audio_data_s *table =  pdata->ext_attr[amp_num]->reg_set.reg_table;
    char *name = pdata->ext_attr[amp_num]->reg_set.reg_table_name;

    if (pdata->ext_attr[amp_num]->reg_set.enable)
        ext_table_set(table, pdata->card, name);

    return 0;
}

int eq_drc_init(struct eq_drc_data *pdata)
{
    int i, ret;
    alsa_codec_info_type_t codec_index = codec_null;
    int ini_file_index = 0;

    pdata->s_gain.atv = 1.0;
    pdata->s_gain.dtv = 1.0;
    pdata->s_gain.hdmi= 1.0;
    pdata->s_gain.av = 1.0;
    pdata->s_gain.media = 1.0;
    pdata->p_gain.speaker= 1.0;
    pdata->p_gain.spdif_arc = 1.0;
    pdata->p_gain.headphone = 1.0;
    pdata->p_gain.media2spk_extra_gain = 1.0;
    pdata->aed_lch_volume = -1;
    pdata->aed_rch_volume = -1;
    pdata->aed_master_volume = -1;
    pdata->eq_enable_setting = true;

    /* parse amlogic ini file with default value : ini_file_index */
    ret = parse_audio_sum(NULL/*model_file*/, NULL/*model_name*/, &dev_cfg[ini_file_index]);
    if (ret == 0) {
        ret = parse_audio_gain(dev_cfg[ini_file_index].ini_file, pdata);
        if (ret < 0 ) {
            ALOGE("%s: Get amlogic gain config failed!", __FUNCTION__);
        } else {
            if (pdata->s_gain.enable) {
                pdata->s_gain.atv = DbToAmpl(pdata->s_gain.atv);
                pdata->s_gain.dtv = DbToAmpl(pdata->s_gain.dtv);
                pdata->s_gain.hdmi = DbToAmpl(pdata->s_gain.hdmi);
                pdata->s_gain.av = DbToAmpl(pdata->s_gain.av);
                pdata->s_gain.media = DbToAmpl(pdata->s_gain.media);
            }
            if (pdata->p_gain.enable) {
                pdata->p_gain.speaker = DbToAmpl(pdata->p_gain.speaker);
                pdata->p_gain.spdif_arc = DbToAmpl(pdata->p_gain.spdif_arc);
                pdata->p_gain.headphone = DbToAmpl(pdata->p_gain.headphone);
                pdata->p_gain.media2spk_extra_gain = DbToAmpl(pdata->p_gain.media2spk_extra_gain);
            }
        }

        pdata->aml_attr = (struct audio_eq_drc_info_s *)aml_audio_calloc(1, sizeof(struct audio_eq_drc_info_s));
        if (!pdata->aml_attr) {
            ALOGE("%s: calloc amlogic audio_eq_drc_info_s failed", __FUNCTION__);
            ret = -1;
            goto func_exit;
        }

        parse_audio_eq_drc_status(dev_cfg[ini_file_index].ini_file, pdata->aml_attr);
        volume_set(pdata->aml_attr, pdata->card);
        parse_audio_eq_drc_table(dev_cfg[ini_file_index].ini_file, pdata->aml_attr);
        eq_status_set(pdata->aml_attr, pdata->card, true);
        drc_status_set(pdata->aml_attr, pdata->card, true);
        eq_mode_set(pdata, 0);
        drc_set(pdata);
        eq_status_set(pdata->aml_attr, pdata->card, false);
        drc_status_set(pdata->aml_attr, pdata->card, false);
        parse_user_setting(dev_cfg[ini_file_index].ini_file, &pdata->user_setting);
    }
    codec_index =  output_get_codec_config();
    if (codec_index < 0) {
        ALOGE("%s: can not parser codec AMP :%d\n", __FUNCTION__, codec_index);
        ret = 0;
        goto func_exit;
    }
    if (codec_index == codec_aml)
        ini_file_index = 1;
    else
        ini_file_index = 2;
    ret = parse_audio_sum(NULL/*model_file*/, NULL/*model_name*/, &dev_cfg[ini_file_index]);
    if (ret == 0) {
        parse_AMP_name(dev_cfg[ini_file_index].ini_file, pdata);
        parse_AMP_num(dev_cfg[ini_file_index].ini_file, pdata);
        for (int i = 0; i < pdata->ext_amp_num; i++) {
            pdata->ext_attr[i] = (struct audio_eq_drc_info_s *)aml_audio_calloc(1, sizeof(struct audio_eq_drc_info_s));
            if (!pdata->ext_attr[i]) {
                ALOGE("%s: calloc amlogic audio_eq_drc_info_s failed", __FUNCTION__);
                ret = -1;
                goto func_exit;
            }
            pdata->ext_attr[i]->id = i;
            parse_audio_eq_drc_status(dev_cfg[ini_file_index].ini_file, pdata->ext_attr[i]);
            volume_set(pdata->ext_attr[i], pdata->card);
            reg_setting_status_set(pdata->ext_attr[i], pdata->card);
            parse_audio_eq_drc_table(dev_cfg[ini_file_index].ini_file, pdata->ext_attr[i]);
            ext_eq_mode_set(pdata, 0, i);
            ext_drc_set(pdata, i);
            ext_req_val_set(pdata, i);
            eq_status_set(pdata->ext_attr[i], pdata->card, false);
            drc_status_set(pdata->ext_attr[i], pdata->card, false);
        }
    }

    //parser default value for sound effect stored in INI file
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    ret = parse_default_effect_setting(&adev->aq_default_setting);

func_exit:
    //get default volume for aed module in init function.
    {
        int lch_vol = 0, rch_vol = 0, master_vol = 0;
        int ret_val = 0;
        ret_val = aml_get_aed_lrch_volume((struct audio_hw_device *)adev_get_handle(), &lch_vol, &rch_vol);
        if (ret_val == -1) {
            pdata->aed_lch_volume = -1;
            pdata->aed_rch_volume = -1;
        } else {
            pdata->aed_lch_volume = lch_vol;
            pdata->aed_rch_volume = rch_vol;
        }

        ret_val = aml_get_aed_master_volume((struct audio_hw_device *)adev_get_handle(), &master_vol);
        if (ret_val == -1) {
            pdata->aed_master_volume = -1;
        } else {
            pdata->aed_master_volume = master_vol;
        }

        AM_LOGI(" ret_val:%d,  aed l/rch_volume:%d %d, master_volume:%d", ret_val, pdata->aed_lch_volume, pdata->aed_rch_volume, pdata->aed_master_volume);
    }
    return 0;
}

int eq_drc_release(struct eq_drc_data *pdata)
{
    if (pdata->aml_attr) {
        free_eq_drc_table(pdata->aml_attr);
        aml_audio_free(pdata->aml_attr);
        pdata->aml_attr = NULL;
    }

    for (int i = 0; i < pdata->ext_amp_num; i++) {
        if (pdata->ext_attr[i]) {
            free_eq_drc_table(pdata->ext_attr[i]);
            aml_audio_free(pdata->ext_attr[i]);
            pdata->ext_attr[i]= NULL;
        }
    }

    return 0;
}

int get_AQ_parameters(const struct audio_hw_device *dev, char *temp_buf, const char *keys)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int value = -1;
    float val = 0;
    char *parm = NULL;

    parm = strstr(keys, "aq_tuning_peq_enable");
    if (parm) {
        value = eq_drc_ctl_value_get(0, "AED EQ enable");
        sprintf(temp_buf, "aq_tuning_peq_enable=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_soc_drc_enable");
    if (parm) {
        value = eq_drc_ctl_value_get(0, "AED Full-band DRC enable");
        sprintf(temp_buf, "aq_tuning_soc_drc_enable=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apost_spk");
    if (parm) {
        val = AmplToDb(adev->eq_data.p_gain.speaker);
        sprintf(temp_buf, "aq_tuning_apost_spk=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apost_lineout");
    if (parm) {
        val = AmplToDb(adev->eq_data.p_gain.headphone);
        sprintf(temp_buf, "aq_tuning_apost_lineout=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apost_spdif");
    if (parm) {
        val = AmplToDb(adev->eq_data.p_gain.spdif_arc);
        sprintf(temp_buf, "aq_tuning_apost_spdif=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_volume_curve");
    if (parm) {
        val = AmplToDb(adev->sink_gain[OUTPORT_SPEAKER]);
        sprintf(temp_buf, "aq_tuning_volume_curve=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_peq");
    if (parm) {
        parm += 14;
        int band_id = 0;
        sscanf(parm, "%d", &band_id);
        if (band_id < MAX_PEQ_BAND) {
            sprintf(temp_buf, "aq_tuning_peq_%d=%d,%d,%d,%f,%f",
                band_id, band_id,
                adev->eq_data.user_setting.peqs[band_id].type,
                adev->eq_data.user_setting.peqs[band_id].fc,
                adev->eq_data.user_setting.peqs[band_id].G,
                adev->eq_data.user_setting.peqs[band_id].Q);
        } else {
            ALOGE("invalid band id: %d", band_id);
        }
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_soc_drc_value");
    if (parm) {
        sprintf(temp_buf, "aq_tuning_soc_drc_value=%f,%d,%d",
            adev->eq_data.user_setting.drc.threshold,
            adev->eq_data.user_setting.drc.attack_time,
            adev->eq_data.user_setting.drc.release_time);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_dap_enable");
    if (parm) {
        value = !(adev->ms12.dap_bypass_enable);
        sprintf(temp_buf, "aq_tuning_dap_enable=%d", value);
        goto exit;
    }

    if (adev->board_config.ai_audio_config == 1) {
        AmlAiValues ret_values;
        parm = strstr(keys, "ai_audio_result");
        if (parm) {
            ret_values = aml_ai_audio_get_param(AML_AI_TYPE_AIAQ, AIAQ_RESULT);
            sprintf(temp_buf, "aq_tuning:ai_audio_result=%d", ret_values.value);
            goto exit;
        }
        parm = strstr(keys, "audio_enhancement_enable");
        if (parm) {
            ret_values = aml_ai_audio_get_param(AML_AI_TYPE_ENHANCEMENT, ENHANCEMENT_ENABLE);
            sprintf(temp_buf, "audio_enhancement_enable=%d", ret_values.value);
            goto exit;
        }
        parm = strstr(keys, "audio_enhancement_gain");
        if (parm) {
            ret_values = aml_ai_audio_get_param(AML_AI_TYPE_ENHANCEMENT, ENHANCEMENT_GAIN);
            sprintf(temp_buf, "audio_enhancement_gain=%d", ret_values.value);
            goto exit;
        }
        parm = strstr(keys, "audio_vocal_isolate_enable");
        if (parm) {
            ret_values = aml_ai_audio_get_param(AML_AI_TYPE_VOCAL_ISOLATE, VOCAL_ISOLATE_ENABLE);
            sprintf(temp_buf, "audio_vocal_isolate_enable=%d", ret_values.value);
            goto exit;
        }
        parm = strstr(keys, "audio_vocal_gain");
        if (parm) {
            ret_values = aml_ai_audio_get_param(AML_AI_TYPE_VOCAL_ISOLATE, VOCAL_ISOLATE_GAIN);
            sprintf(temp_buf, "audio_vocal_gain=%f", ret_values.fvalue);
            goto exit;
        }
    }
    //Source gain: atv, dtv, av, hdmi, media
    parm = strstr(keys, "aq_tuning_apre_atv");
    if (parm) {
        val = AmplToDb(adev->eq_data.s_gain.atv);
        sprintf(temp_buf, "aq_tuning_apre_atv=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apre_dtv");
    if (parm) {
        val = AmplToDb(adev->eq_data.s_gain.dtv);
        sprintf(temp_buf, "aq_tuning_apre_dtv=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apre_av");
    if (parm) {
        val = AmplToDb(adev->eq_data.s_gain.av);
        sprintf(temp_buf, "aq_tuning_apre_av=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apre_hdmi");
    if (parm) {
        val = AmplToDb(adev->eq_data.s_gain.hdmi);
        sprintf(temp_buf, "aq_tuning_apre_hdmi=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apre_media");
    if (parm) {
        val = AmplToDb(adev->eq_data.s_gain.media);
        sprintf(temp_buf, "aq_tuning_apre_av=%f", val);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_apre_media");
    if (parm) {
        val = AmplToDb(adev->eq_data.s_gain.media);
        sprintf(temp_buf, "aq_tuning_apre_av=%f", val);
        goto exit;
    }
    //default effect settings from INI
    parm = strstr(keys, "aq_tuning_sound_mode_default");
    if (parm) {
        value = adev->aq_default_setting.sound_mode_default;
        sprintf(temp_buf, "aq_tuning_sound_mode_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_avl_enable");
    if (parm) {
        value = adev->aq_default_setting.avl_enable;
        sprintf(temp_buf, "aq_tuning_avl_enable=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_avl_volume_level_default");
    if (parm) {
        value = adev->aq_default_setting.avl_volume_level_default;
        sprintf(temp_buf, "aq_tuning_avl_volume_level_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_avl_limiter_post_gain");
    if (parm) {
        value = adev->aq_default_setting.avl_limiter_post_gain;
        sprintf(temp_buf, "aq_tuning_avl_limiter_post_gain=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_digital_format_default");
    if (parm) {
        value = adev->aq_default_setting.digital_format_default;
        sprintf(temp_buf, "aq_tuning_digital_format_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_speaker_delay_default");
    if (parm) {
        value = adev->aq_default_setting.speaker_delay_default;
        sprintf(temp_buf, "aq_tuning_speaker_delay_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_dmx_mode_default");
    if (parm) {
        value = adev->aq_default_setting.dmx_mode_default;
        sprintf(temp_buf, "aq_tuning_dmx_mode_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_dialog_mode_default");
    if (parm) {
        value = adev->aq_default_setting.dialog_mode_default;
        sprintf(temp_buf, "aq_tuning_dialog_mode_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_media_volume_default");
    if (parm) {
        value = adev->aq_default_setting.media_volume_default;
        sprintf(temp_buf, "aq_tuning_media_volume_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_system_volume_default");
    if (parm) {
        value = adev->aq_default_setting.system_volume_default;
        sprintf(temp_buf, "aq_tuning_system_volume_default=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_basic_processing");
    if (parm) {
        value = adev->aq_default_setting.basic_processing_default;
        sprintf(temp_buf, "aq_tuning_basic_processing=%d", value);
        goto exit;
    }
    parm = strstr(keys, "aq_tuning_dual_effect_mode");
    if (parm) {
        value = adev->aq_default_setting.dual_effect_mode_default;
        sprintf(temp_buf, "aq_tuning_dual_effect_mode=%d", value);
        goto exit;
    }
exit:
    ALOGI("%s(), [%s]", __func__, temp_buf);
    return 0;
}

int aml_get_aed_default_master_volume(struct audio_hw_device *dev, int *master_vol)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = 0;

    *master_vol = adev->eq_data.aed_master_volume;
    if (*master_vol < 0) {
        ret = -1;
    }
    return ret;
}

int aml_get_aed_master_volume(struct audio_hw_device *dev, int *master_vol)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = 0;

    *master_vol = aml_mixer_ctrl_get_int(&adev->alsa_mixer, AML_MIXER_ID_AED_MASTER_VOLUME);
    if (*master_vol < 0) {
        ret = -1;
    }
    return ret;
}

int aml_set_aed_master_volume(struct audio_hw_device *dev, int master_vol)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;

    aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AED_MASTER_VOLUME, master_vol);
    return 0;
}

int aml_get_aed_default_lrch_volume(struct audio_hw_device *dev, int *lch_volume, int *rch_volume)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = 0;

    *lch_volume = adev->eq_data.aed_lch_volume;
    *rch_volume = adev->eq_data.aed_rch_volume;
    if (*lch_volume < 0 || *rch_volume < 0) {
        ret = -1;
    }
    return ret;
}

int aml_get_aed_lrch_volume(struct audio_hw_device *dev, int *lch_volume, int *rch_volume)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = 0;

    *lch_volume = aml_mixer_ctrl_get_int(&adev->alsa_mixer, AML_MIXER_ID_AED_LCH_VOLUME);
    *rch_volume = aml_mixer_ctrl_get_int(&adev->alsa_mixer, AML_MIXER_ID_AED_RCH_VOLUME);
    if (*lch_volume < 0 || *rch_volume < 0) {
        ret = -1;
    }
    return ret;
}

int aml_set_aed_lrch_volume(struct audio_hw_device *dev, int lch_volume, int rch_volume)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;

    aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AED_LCH_VOLUME, lch_volume);
    aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AED_RCH_VOLUME, rch_volume);
    return 0;
}

int fdrc_set_table(struct eq_drc_data *pdata, eEqDrc_Device_Source Source)
{
    char *name = NULL;
    struct audio_data_s *table = NULL;
    int ret = 0;

    if (!pdata) {
        ALOGI("fdrc_set_table: pdata is NULL!\n");
        return -EINVAL;
    }

    if (!pdata->aml_attr) {
        ALOGI("fdrc_set_table: pdata->aml_attr is NULL!\n");
        return -EINVAL;
    }

    if (!pdata->aml_attr->fdrc.enable) {
        ALOGI("fdrc_set_table: fdrc is disabled, skip\n");
        return 0;
    }

    name = pdata->aml_attr->fdrc.fdrc_table_name;
    if (!name) {
        ALOGI("fdrc_set_table: fdrc_table_name is NULL!\n");
        return -EINVAL;
    }

    switch (Source) {
        case AML_EQDRC_SRC_SPEAKER:
            table = pdata->aml_attr->fdrc.fdrc_table;
            break;
        case AML_EQDRC_SRC_HEADPHONE:
            table = pdata->aml_attr->fdrc.fdrc_headphone_table;
            break;
        default:
            ALOGI("fdrc_set_table: invalid Source %d!\n", Source);
            return -EINVAL;
    }

    if (!table) {
        ALOGI("fdrc_set_table: fdrc table is NULL (Source: %d)!\n", Source);
        return -EINVAL;
    }

    ret = aml_table_set(table, pdata->card, name);
    if (ret) {
        ALOGI("fdrc_set_table: aml_table_set failed (ret: %d, Source: %d)!\n", ret, Source);
        return ret;
    }

    ALOGI("fdrc_set_table: set table success (Source: %d)\n", Source);
    return 0;
}

int set_AQ_parameters(struct audio_hw_device *dev, struct str_parms *parms)
{
    struct aml_audio_device *adev = (struct aml_audio_device *)dev;
    int ret = -1, val = 0;
    char value[64] = {'\0'};
    char *parm;

    ret = str_parms_get_str(parms, "aq_tuning", value, sizeof(value));
    if (ret >= 0) {
        /* Amlogic PEQ */
        parm = strstr(value, "peq");
        if (parm) {
            parm += 4;
            ALOGI("%s() Amlogic PEQ Parameters:%s", __func__, parm);
            parm = strstr(value, "-enable");
            if (parm) {
                parm += 8;
                int enable = 0;
                sscanf(parm, "%d", &enable);
                int ret;
                ret = eq_drc_ctl_value_set(0, enable, "AED EQ enable");
                if (ret < 0) {
                    ALOGI("%s:parm set fail", __func__);
                    return -1;
                }
                ALOGI("%s() PEQ & HPF enable: %d", __func__, enable);
                adev->eq_data.eq_enable_setting = enable;
                goto exit;
            }
            parm = strstr(value, "-b");
            if (parm) {
                parm += 3;
                int band = 0, fc = 0, type = 0;
                float G = 0, Q = 0;
                sscanf(parm, "%d -t %d -f %d -G %f -Q %f", &band, &type, &fc, &G, &Q);
                if (band > 0 && band <= 19) {
                    adev->eq_data.user_setting.peqs[band].type = type;
                    adev->eq_data.user_setting.peqs[band].fc = fc;
                    adev->eq_data.user_setting.peqs[band].G = G;
                    adev->eq_data.user_setting.peqs[band].Q = Q;
                    adev->eq_data.user_setting.peqs[band].band_id = band;
                    struct audio_PEQ_param_s *peq_data = aml_audio_calloc(1, sizeof(struct audio_PEQ_param_s));
                    if (peq_data != NULL) {
                        memcpy(peq_data, (void *)&(adev->eq_data.user_setting.peqs[band]), sizeof(struct audio_PEQ_param_s));
                        aml_audio_command_eq_band_param(adev->aml_command_worker, peq_data, 50/*delay time*/);
                    } else {
                        AM_LOGE(" peq_data is %p, aml_audio_calloc failed", peq_data);
                    }
                }
                ALOGI("%s() PEQ: Band:%d, Type:%d, Fc:%dHz, G:%f, Q:%f", __func__, band, type, fc, G, Q);
                goto exit;
            }
            goto exit;
        }
        /* Amlogic DRC Limiter */
        parm = strstr(value, "soc_drc");
        if (parm) {
            parm += 8;
            ALOGI("%s() Amlogic DRC Parameters:%s", __func__, parm);
            parm = strstr(value, "-enable");
            if (parm) {
                parm += 8;
                int enable = 0;
                sscanf(parm, "%d", &enable);
                ALOGI("%s() DRC enable: %d", __func__, enable);
                int ret = 0;
                ret = eq_drc_ctl_value_set(0, enable, "AED Full-band DRC enable");
                if (ret < 0) {
                    ALOGI("%s:parm set fail", __func__);
                    return -1;
                }
                goto exit;
            }
            parm = strstr(value, "-t");
            if (parm) {
                parm += 3;
                int attack_time = 0, decay_time = 0;
                float threshold = 0, offset = 0;
                sscanf(parm, "%f -a %d -d %d -o %f", &threshold, &attack_time, &decay_time, &offset);
                ALOGI("%s() DRC: threshold:%f dB, attack_time:%dms, decay_time:%dms, offset:%f dB",
                    __func__, threshold, attack_time, decay_time, offset);
                setfb_drc(0, attack_time, decay_time, 15, 0, threshold, offset);
                adev->eq_data.user_setting.drc.threshold = threshold;
                adev->eq_data.user_setting.drc.attack_time = attack_time;
                adev->eq_data.user_setting.drc.release_time = decay_time;
                goto exit;
            }
            goto exit;
        }
        /* Volume Curve */
        parm = strstr(value, "volume_curve");
        if (parm) {
            parm += 13;
            float volume = 0,  gain = 0;
            sscanf(parm, "%f", &volume);
            gain = DbToAmpl(volume);
            adev->sink_gain[OUTPORT_SPEAKER] = gain;
            ALOGI("%s() Volume Curve Parameters:%s, %fdB [%f]", __func__, parm, volume, gain);
            goto exit;
        }

        /* Audio DAP */
        parm = strstr(value, "dap");
        if (parm) {
            parm += 4;
            parm = strstr(value, "-enable");
            if (parm) {
                parm += 8;
                int enable = 0;
                sscanf(parm, "%d", &enable);
                adev->ms12.dap_bypass_enable = !(enable & 0x1);
                ALOGI("%s() DAP enable: %d", __func__, enable);
                goto exit;
            }
        }

        /* Audio Post_scaler */
        parm = strstr(value, "apost");
        if (parm) {
            parm += 5;
            ALOGI("%s() Audio Post_scaler Parameters:%s", __func__, parm);
            parm = strstr(value, "-spk");
            if (parm) {
                parm += 5;
                float volume = 0, gain = 0;
                sscanf(parm, "%f", &volume);
                gain = DbToAmpl(volume);
                adev->eq_data.p_gain.speaker = gain;
                ALOGI("%s() speaker post gain: %fdB [%f]", __func__, volume, gain);
                goto exit;
            }
            parm = strstr(value, "-lineout");
            if (parm) {
                parm += 9;
                float volume = 0, gain = 0;
                sscanf(parm, "%f", &volume);
                gain = DbToAmpl(volume);
                adev->eq_data.p_gain.headphone = gain;
                ALOGI("%s() lineout post gain: %fdB [%f]", __func__, volume, gain);
                goto exit;
            }
            parm = strstr(value, "-spdif");
            if (parm) {
                parm += 7;
                float volume = 0, gain = 0;
                sscanf(parm, "%f", &volume);
                gain = DbToAmpl(volume);
                adev->eq_data.p_gain.spdif_arc = gain;
                ALOGI("%s() spdif post gain: %fdB [%f]", __func__, volume, gain);
                goto exit;
            }
            goto exit;
        }

        /* Audio Pre_scaler */
        parm = strstr(value, "apre");
        if (parm) {
            parm += 5;
            parm = strstr(value, "-atv");
            if (parm) {
                parm += 5;
                float fGain = 0;
                sscanf(parm,"%f", &fGain);
                adev->eq_data.s_gain.atv = DbToAmpl(fGain);
                ALOGI("%s() audio source gain: atv: %fdB",__func__, fGain);
                goto exit;
            }
            parm = strstr(value, "-dtv");
            if (parm) {
                parm += 5;
                float fGain = 0;
                sscanf(parm,"%f", &fGain);
                adev->eq_data.s_gain.dtv = DbToAmpl(fGain);
                ALOGI("%s() audio source gain: dtv: %fdB",__func__, fGain);
                goto exit;
            }
            parm = strstr(value, "-hdmi");
            if (parm) {
                parm += 6;
                float fGain = 0;
                sscanf(parm,"%f", &fGain);
                adev->eq_data.s_gain.hdmi = DbToAmpl(fGain);
                ALOGI("%s() audio source gain: hdmi: %fdB",__func__, fGain);
                goto exit;
            }
            parm = strstr(value, "-av");
            if (parm) {
                parm += 4;
                float fGain = 0;
                sscanf(parm,"%f", &fGain);
                adev->eq_data.s_gain.av = DbToAmpl(fGain);
                ALOGI("%s() audio source gain: av: %fdB",__func__, fGain);
                goto exit;
            }
            parm = strstr(value, "-media");
            if (parm) {
                parm += 7;
                float fGain = 0;
                sscanf(parm,"%f", &fGain);
                adev->eq_data.s_gain.media = DbToAmpl(fGain);
                ALOGI("%s() audio source gain: media: %fdB",__func__, fGain);
                goto exit;
            }
        }
    }

    ret = str_parms_get_str(parms, "SOURCE_GAIN", value, sizeof(value));
    if (ret >= 0) {
        float fAtvGainDb = 0, fDtvGainDb = 0, fHdmiGainDb = 0, fAvGainDb = 0, fMediaGainDb = 0;
        sscanf(value,"%f %f %f %f %f", &fAtvGainDb, &fDtvGainDb, &fHdmiGainDb, &fAvGainDb, &fMediaGainDb);
        ALOGI("%s() audio source gain: atv:%f, dtv:%f, hdmiin:%f, av:%f, media:%f", __func__,
        fAtvGainDb, fDtvGainDb, fHdmiGainDb, fAvGainDb, fMediaGainDb);
        adev->eq_data.s_gain.atv = DbToAmpl(fAtvGainDb);
        adev->eq_data.s_gain.dtv = DbToAmpl(fDtvGainDb);
        adev->eq_data.s_gain.hdmi = DbToAmpl(fHdmiGainDb);
        adev->eq_data.s_gain.av = DbToAmpl(fAvGainDb);
        adev->eq_data.s_gain.media = DbToAmpl(fMediaGainDb);
        goto exit;
    }

    ret = str_parms_get_str(parms, "POST_GAIN", value, sizeof(value));
    if (ret >= 0) {
        float fspeakerGainDb = 0, fspdifGainDb = 0, fheadphoneGainDb = 0;
        sscanf(value,"%f %f %f", &fspeakerGainDb, &fspdifGainDb,&fheadphoneGainDb);
        adev->eq_data.p_gain.speaker = DbToAmpl(fspeakerGainDb);
        adev->eq_data.p_gain.spdif_arc = DbToAmpl(fspdifGainDb);
        adev->eq_data.p_gain.headphone = DbToAmpl(fheadphoneGainDb);

        ALOGI("%s() audio device gain: speaker:%f, spdif_arc:%f, headphone:%f", __func__,
        adev->eq_data.p_gain.speaker, adev->eq_data.p_gain.spdif_arc,
        adev->eq_data.p_gain.headphone);
        goto exit;
    }

    ret = str_parms_get_int(parms, "EQ_MODE", &val);
    if (ret >= 0) {
        if (eq_mode_set(&adev->eq_data, val) < 0)
            ALOGE("%s: eq_mode_set failed", __FUNCTION__);
        goto exit;
    }

    ret = str_parms_get_str(parms, "Effect_enable", value, sizeof(value));
    if (ret >= 0) {
        if (strncmp(value, "DAP_ON", 6) == 0) {
            //the "Game mode" refers to picture mode, not sound mode.
            if (!is_tv_game_mode(adev)) {
                char *str = "ms12_runtime=-full_dap_disable 0";
                char *parm = strstr(str, "=");
                pthread_mutex_lock(&adev->lock);
                if (parm)
                    aml_ms12_update_runtime_params(&(adev->ms12), parm+1);
                pthread_mutex_unlock(&adev->lock);
                adev->ms12.dap_full_disable = 0;
            }
            adev->effect_ctrl.dap_enable = 1;
            adev->ms12.dap_bypass_enable = 0;
            adev->is_ui_force_dap_disable = false;
        } else if (strncmp(value, "DAP_OFF", 7) == 0) {
            char *str = "ms12_runtime=-full_dap_disable 1";
            char *parm = strstr(str, "=");
            pthread_mutex_lock(&adev->lock);
            if (parm)
                aml_ms12_update_runtime_params(&(adev->ms12), parm+1);
            pthread_mutex_unlock(&adev->lock);
            adev->ms12.dap_full_disable = 1;
            adev->effect_ctrl.dap_enable = 0;
            adev->ms12.dap_bypass_enable = 1;
            adev->is_ui_force_dap_disable = true;
        } else if (strncmp(value, "VX_ON", 5) == 0) {
            adev->effect_ctrl.vx_enable = 1;
            adev->effect_ctrl.vx_switch = true;
            if (adev->native_postprocess.libvx_running)
                dca_set_out_ch_internal(0);
        } else if (strncmp(value, "VX_OFF", 6) == 0) {
            adev->effect_ctrl.vx_enable = 0;
            adev->effect_ctrl.vx_switch = true;
            dca_set_out_ch_internal(2);
        }

        if (adev->effect_ctrl.dap_enable && adev->effect_ctrl.vx_enable)
            adev->effect_ctrl.effect_mode = EFFECT_MODE_AUTO;
        else if (adev->effect_ctrl.dap_enable && !adev->effect_ctrl.vx_enable)
            adev->effect_ctrl.effect_mode = EFFECT_MODE_DAP;
        else if (!adev->effect_ctrl.dap_enable && adev->effect_ctrl.vx_enable)
            adev->effect_ctrl.effect_mode = EFFECT_MODE_VX;
        else if (!adev->effect_ctrl.dap_enable && !adev->effect_ctrl.vx_enable)
            adev->effect_ctrl.effect_mode = EFFECT_MODE_OFF;

        adev->native_postprocess.effect_ctrl.effect_mode = adev->effect_ctrl.effect_mode;

        ALOGD("set dolby DAP enable %d DTS VX enable %d effect_mode %d", adev->effect_ctrl.dap_enable,
               adev->effect_ctrl.vx_enable, adev->effect_ctrl.effect_mode);
        goto exit;
    }

    /* start, add for UI force speaker mute */
    ret = str_parms_get_int(parms, "cmd_aed_lr_ch_volume_mute", &val);
    if (ret >= 0) {
        if (val == 0) {
            if (adev->eq_data.aml_attr != NULL) {
                aml_set_aed_lrch_volume(dev, adev->eq_data.aml_attr->volume.ch1, adev->eq_data.aml_attr->volume.ch2);
            } else {
                ALOGW("aml_attr is NULL, use default value from eq_data");
                aml_set_aed_lrch_volume(dev, adev->eq_data.aed_lch_volume, adev->eq_data.aed_rch_volume);
            }
        } else {
            aml_set_aed_lrch_volume(dev, 0, 0);
        }
        if (adev->eq_data.aml_attr != NULL) {
            ALOGI("cmd_aed_lr_ch_volume_mute = %d, ch1 = %d, ch2 = %d", val, adev->eq_data.aml_attr->volume.ch1, adev->eq_data.aml_attr->volume.ch2);
        }
        goto exit;
    }

    ret = str_parms_get_int(parms, "cmd_aed_master_volume_mute", &val);
    if (ret >= 0) {
        if (val == 0) {
            if (adev->eq_data.aml_attr != NULL) {
                aml_set_aed_master_volume(dev, adev->eq_data.aml_attr->volume.master);
            } else {
                ALOGE("aml_attr is NULL, check AMLOGIC_SOC.ini path, use default value");
                aml_set_aed_master_volume(dev, adev->eq_data.aed_master_volume);
            }
        } else {
            aml_set_aed_master_volume(dev, 0);
        }
        if (adev->eq_data.aml_attr != NULL) {
            ALOGI("cmd_aed_master_volume_mute = %d, master_volume_value = %d", val, adev->eq_data.aml_attr->volume.master);
        }
        goto exit;
    }

    ret = str_parms_get_int(parms, "dynamic_peq_enable", &val);
    if (ret >= 0) {
        if (adev->native_postprocess.dynamic_PEQ && adev->native_postprocess.dynamic_PEQ_handle &&
            adev->native_postprocess.dynamic_PEQ->aml_dynamic_PEQ_enable) {
            aml_peq_enable(adev->native_postprocess.dynamic_PEQ_handle, val);
            ALOGD("set dynamic peq: %s\n", (val == 1) ? "enable":"disable");
        }
        goto exit;
    }

    if (adev->board_config.ai_audio_config == 1) {
        /* Audio AI AQ */
        parm = strstr(value, "aiaq");
        if (parm) {
            parm += 4;
            parm = strstr(value, "-enable");
            if (parm) {
                parm += 8;
                int enable = 0;
                sscanf(parm, "%d", &enable);
                enable = enable ? 1 : 0;
                if (false == aml_ai_audio_query_module(AML_AI_TYPE_AIAQ) && enable == 1) {
                    AmlAiConfig ai_config;
                    ai_config.samplerate = 48000;
                    if (eDolbyMS12Lib == adev->dolby_lib_type) {
                        /* For ms12 callback, the audio format must 8 or 10 channel, float */
                        ai_config.format = AUDIO_FORMAT_PCM_FLOAT;
                        ai_config.channels = 8;
                    } else {
                        ai_config.format = get_primary_out_format(adev);
                        ai_config.channels = 2;
                    }
                    aml_ai_audio_open_module(ai_config, ai_config.channels, AML_AI_TYPE_AIAQ, &adev->alsa_mixer);
                }
                if (true == aml_ai_audio_query_module(AML_AI_TYPE_AIAQ)) {
                    aml_ai_audio_set_enable(AML_AI_TYPE_AIAQ, enable);
                }
                goto exit;
            }
        }

        /* audio enhancement control */
        ret = str_parms_get_int(parms, "audio_enhancement_gain", &val);
        if (ret >= 0) {
            if (val < MIN_AUDIO_ENHANCEMENT_GAIN) {
                val = MIN_AUDIO_ENHANCEMENT_GAIN;
            } else if (val > MAX_AUDIO_ENHANCEMENT_GAIN) {
                val = MAX_AUDIO_ENHANCEMENT_GAIN;
            }
            AmlAiValues values;
            values.value = val;
            aml_ai_audio_set_param(AML_AI_TYPE_ENHANCEMENT, ENHANCEMENT_GAIN, values);
            ALOGI("audio_enhancement level (low/middle/high): %d", val);
            goto exit;
        }

        ret = str_parms_get_int(parms, "audio_enhancement_enable", &val);
        if (ret >= 0) {
            ALOGI("audio_enhancement: %s\n", (val == 1) ? "enable":"disable");
            if (false == aml_ai_audio_query_module(AML_AI_TYPE_ENHANCEMENT) && val == 1) {
                AmlAiConfig ai_config;
                ai_config.samplerate = 48000;
                if (eDolbyMS12Lib == adev->dolby_lib_type) {
                    /* For ms12 callback, the audio format must 8 or 10 channel, float */
                    ai_config.format = AUDIO_FORMAT_PCM_FLOAT;
                    ai_config.channels = 8;
                } else {
                    ai_config.format = get_primary_out_format(adev);
                    ai_config.channels = 2;
                }
                aml_ai_audio_open_module(ai_config, ai_config.channels, AML_AI_TYPE_ENHANCEMENT, NULL);
            }
            if (true == aml_ai_audio_query_module(AML_AI_TYPE_ENHANCEMENT)) {
                aml_ai_audio_set_enable(AML_AI_TYPE_ENHANCEMENT, val);
            }
            goto exit;
        }

        /* This combining two functions for the command: */
        /* 1) record real output PCM data 2) add delay (ms) to delay actual output. */
        /* we can use record interface to record processed output data to user space to handle. */
        /* at the same time we can add additional delay for the output. */

        /* start to record with audio delay in ms (max 5000ms): "audio_pcm_record_enable=1,2000" */
        /* start to record without audio delay: "audio_pcm_record_enable=1" */
        /* stop to record: "audio_pcm_record_enable=0" */
        /* debug command: param_set 0 "audio_pcm_record_enable=1,2000" */
        /* debug command: tinycap file.wav -r 48000 -c 2 -p 512 -D 1 -d 1 */
        ret = str_parms_get_str(parms, "audio_pcm_record_enable", value, sizeof(value));
        if (ret >= 0) {
            int record_enable = 0;
            int delay_in_ms = 0;
            sscanf(value,"%d,%d", &record_enable, &delay_in_ms);
            if (false == aml_ai_audio_query_module(AML_AI_TYPE_ALOOP) && record_enable == 1) {
                AmlAiConfig ai_config;
                ai_config.samplerate = 48000;
                if (eDolbyMS12Lib == adev->dolby_lib_type) {
                    /* For ms12 callback, the audio format must 8 or 10 channel, float */
                    ai_config.format = AUDIO_FORMAT_PCM_FLOAT;
                    ai_config.channels = 8;
                } else {
                    ai_config.format = get_primary_out_format(adev);
                    ai_config.channels = 2;
                }
                aml_ai_audio_open_module(ai_config, ai_config.channels, AML_AI_TYPE_ALOOP, NULL);
            }
            if (true == aml_ai_audio_query_module(AML_AI_TYPE_ALOOP)) {
                aml_ai_audio_set_enable(AML_AI_TYPE_ALOOP, record_enable);
                delay_in_ms = (delay_in_ms > MAX_DELAY_TIME) ? MAX_DELAY_TIME : delay_in_ms;
                delay_in_ms = (record_enable == 0) ? 0 : delay_in_ms;
                AmlAiValues values;
                values.value = delay_in_ms;
                aml_ai_audio_set_param(AML_AI_TYPE_ALOOP, ALOOP_RECORD_DELAY, values);
                ALOGD("audio_pcm_record_enable: %s, audio delay %dms\n", (record_enable == 1) ? "enable":"disable", delay_in_ms);
            }
            goto exit;
        }

        /* debug command: param_set 0 "audio_vocal_isolate_enable=1" */
        /* debug command: param_set 0 "audio_vocal_gain=0.5" */
        ret = str_parms_get_int(parms, "audio_vocal_isolate_enable", &val);
        if (ret >= 0) {
            ALOGI("audio_vocal_isolate_enable: %s\n", (val == 1) ? "enable":"disable");
            if (false == aml_ai_audio_query_module(AML_AI_TYPE_VOCAL_ISOLATE) && val == 1) {
                AmlAiConfig ai_config;
                ai_config.samplerate = 48000;
                if (eDolbyMS12Lib == adev->dolby_lib_type) {
                    /* For ms12 callback, the audio format must 8 or 10 channel, float */
                    ai_config.format = AUDIO_FORMAT_PCM_FLOAT;
                    ai_config.channels = 8;
                } else {
                    ai_config.format = get_primary_out_format(adev);
                    ai_config.channels = 2;
                }
                aml_ai_audio_open_module(ai_config, ai_config.channels, AML_AI_TYPE_VOCAL_ISOLATE, NULL);
            }
            if (true == aml_ai_audio_query_module(AML_AI_TYPE_VOCAL_ISOLATE)) {
                aml_ai_audio_set_enable(AML_AI_TYPE_VOCAL_ISOLATE, val);
                adev->native_postprocess.external_audio_latency = (val == 1) ? 150 : 0;
            }
            goto exit;
        }

        ret = str_parms_get_str(parms, "audio_vocal_gain", value, sizeof(value));
        if (ret >= 0) {
            float vocal_gain = 0;
            sscanf(value,"%f", &vocal_gain);
            ALOGI("[%s] set vocal gain = %f", __func__, vocal_gain);
            AmlAiValues values;
            values.fvalue = vocal_gain;
            aml_ai_audio_set_param(AML_AI_TYPE_VOCAL_ISOLATE, VOCAL_ISOLATE_GAIN, values);
            goto exit;
        }

        ret = str_parms_get_int(parms, "hal_param_music_gain", &val);
        if (ret >= 0) {
            adev->native_postprocess.music_gain = val;
            ALOGV("music gain: %ddB\n", adev->native_postprocess.music_gain/100);
            AmlAiValues values;
            values.value = val;
            aml_ai_audio_set_param(AML_AI_TYPE_VOCAL_ISOLATE, VOCAL_ISOLATE_VOLUME_GAIN, values);
            aml_ai_audio_set_param(AML_AI_TYPE_LOUDNESS, LOUDNESS_MUSIC_VOLUME, values);
            goto exit;
        }

        ret = str_parms_get_int(parms, "audio_loudness_enable", &val);
        if (ret >= 0) {
            ALOGI("audio_loudness_enable: %s\n", (val == 1) ? "enable":"disable");
            if (false == aml_ai_audio_query_module(AML_AI_TYPE_LOUDNESS) && val == 1) {
                AmlAiConfig ai_config;
                ai_config.samplerate = 48000;
                if (eDolbyMS12Lib == adev->dolby_lib_type) {
                    /* For ms12 callback, the audio format must 8 or 10 channel, float */
                    ai_config.format = AUDIO_FORMAT_PCM_FLOAT;
                    ai_config.channels = 8;
                } else {
                    ai_config.format = get_primary_out_format(adev);
                    ai_config.channels = 2;
                }
                aml_ai_audio_open_module(ai_config, ai_config.channels, AML_AI_TYPE_LOUDNESS, NULL);
            }
            if (true == aml_ai_audio_query_module(AML_AI_TYPE_LOUDNESS)) {
                aml_ai_audio_set_enable(AML_AI_TYPE_LOUDNESS, val);
            }
            goto exit;
        }

        ret = str_parms_get_str(parms, "audio_loudness_gain", value, sizeof(value));
        if (ret >= 0) {
            float loudness_gain = 0;
            sscanf(value,"%f", &loudness_gain);
            ALOGD("[%s] set loudness gain = %f", __func__, loudness_gain);
            AmlAiValues values;
            values.value = loudness_gain;
            aml_ai_audio_set_param(AML_AI_TYPE_LOUDNESS, LOUDNESS_GAIN, values);
            goto exit;
        }
    }

    ret = str_parms_get_str(parms, "hal_param_device_mute_duration", value, sizeof(value));
    if (ret >= 0) {
        //AUDIO_DEVICE_OUT_SPEAKER                   = 0x2u,      (HEX:0x2 --> DEC:2)
        //AUDIO_DEVICE_OUT_HDMI_ARC                  = 0x40000u,  (HEX:0x40000 --> DEC:262144)

        //for example:
        //1)setup spk device mute 3s (time precision is in milliseconds.)
        //param_set 0 "hal_param_device_mute_duration=device 2 duration 3000"

        //2)setup arc device mute 2s (time precision is in milliseconds.)
        //param_set 0 "hal_param_device_mute_duration=device 262144 duration 2000"

        //the duration time is limited to be more than 0 and less than 6000ms.
        //the device should be a valid one.
        int cmd_device = -1, duration_time = -1;
        char *temp_parm = strstr(value, "device");
        if (temp_parm) {
            temp_parm += strlen("device");
            sscanf(temp_parm, "%d", &cmd_device);
        }
        temp_parm = strstr(value, "duration");
        if (temp_parm) {
            temp_parm += strlen("duration");
            sscanf(temp_parm, "%d", &duration_time);
        }
        if (duration_time > 6000) {
            AM_LOGI(" duration_time is %d, that is more than 6s, so force change to 6000ms", duration_time);
            duration_time = 6000;
        }
        AM_LOGI(" value:%s  cmd_device:%d duration_time:%d", value, cmd_device, duration_time);
        if (cmd_device > 0 && duration_time > 0) {
            aml_audio_command_mute_delay_unmute(adev->aml_command_worker, cmd_device, duration_time);
        }
        goto exit;
    }

    ret = str_parms_get_int(parms, "hal_param_effect_fade_in_out_duration", &val);
    if (ret >= 0) {
        ALOGD("[FADE_OUT_IN] hal_param_effect_fade_in_out_duration: %d\n", val);
        val = (val < 0 || val > 1000) ? 1000 : val;
        // aml_audio_fade_in_out_trigger(adev->native_postprocess.fade_in_out, val);
        aml_audio_trigger_fade(&adev->native_postprocess, MSG_TYPE_FADE_OUT_IN, val);
        goto exit;
    }

exit:
    return ret;
}
