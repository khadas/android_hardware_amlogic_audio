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
 *
 *  DESCRIPTION:
 *      This file implements a special EQ  from Amlogic.
 *
 */

#define LOG_TAG "aml_effect_util"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <cutils/properties.h>
#include <utils/Log.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <hardware/audio_effect.h>
#include <cutils/properties.h>
#include <stdio.h>
#include <unistd.h>
#include <inttypes.h>
#include <errno.h>

#include "AmlEffectIniUtils.h"
#include "IniParser.h"
#include "SystemControlClient.h"

#define MODEL_SUM_DEFAULT_PATH      "/mnt/vendor/odm_ext/etc/tvconfig/model/"
#define MODEL_FILE_P1               "model_sum.ini"
#define MODEL_NAME_P1_SECTION       "FHD"
#define MODEL_FILE_P2_PREFIX        "Project_index_"
#define MODEL_AUDIO_SECTION         "AUDIO"
#define  MODEL_FILE_PRI_P1           0
#define  MODEL_FILE_PRI_P2           1

//tag layer: default ini value for specified Tag
#define AUDIO_EFFECT_TAG            "AMLOGIC_AUDIO_EFFECT_INI_PATH"
#define AUDIO_EFFECT_DEFAULT_PATH   "/mnt/vendor/odm_ext/etc/tvconfig/audio/AUDIO_EFFECT.ini"
#define AUDIO_EFFECT_SOC_TAG        "AMLOGIC_SOC_INI_PATH"
#define AMLOGIC_SOC_INI_PATH        "/mnt/vendor/odm_ext/etc/tvconfig/audio/AMLOGIC_SOC.ini"
#define EXT_AMP_INI_PATH_TAG        "EXT_AMP_INI_PATH"
#define EXT_AMP_INI_PATH            "/mnt/vendor/odm_ext/etc/tvconfig/audio/EXT_AMP.ini"


#ifdef __cplusplus
extern "C" {
#endif

static ::android::sp<::android::SystemControlClient> gSysctrlClient = nullptr;
static std::string gModelName;

int readUnifyKey() {
    if (gSysctrlClient == nullptr) {
        gSysctrlClient = ::android::SystemControlClient::getInstance();
    }
    if (!gModelName.empty()) {
        return 0;
    }

    bool result = gSysctrlClient->readUnifyKey("model_name", gModelName);
    if (result) {
        if (gModelName.empty()) {
            ALOGW("%s: Warning, unify key model_name is empty!", __func__);
            return -1;
        } else {
            return 0;
        }
    } else {
        ALOGE("%s: Failed to read model_name from unify key! ret:%d", __FUNCTION__, result);
        return -1;
    }
}

/*
  priority:
    1.firstly try to read model name from: unify key
    2.if failed then try to get from: property
    3.if failed then use default model name: FHD
*/
int get_model_name(char *model_name, int size)
{
    int ret = -1;
    ret = readUnifyKey();
    if (ret == 0) {
        memset(model_name, 0, size);
        strncpy(model_name, gModelName.c_str(), gModelName.size());
        ALOGI("%s: Model Name from unify_key -> %s", __FUNCTION__, model_name);
        return 0;
    }

    char node[PROPERTY_VALUE_MAX] = {0};
    ret = property_get("vendor.tv.model_name", node, NULL);
    if (ret <= 0) {
        ret = 0;
        memset(model_name, 0, size);
        strncpy(model_name, MODEL_NAME_P1_SECTION, strlen(MODEL_NAME_P1_SECTION));
        ALOGW("%s: Warning, Model Name is empty, Use default: %s", __FUNCTION__, MODEL_NAME_P1_SECTION);
    } else {
        ret = 0;
        snprintf(model_name, size, "%s", node);
        ALOGI("%s: Model Name from property -> %s", __FUNCTION__, model_name);
    }
    return ret;
}

/* Two type of model file, P1 or P2, 1st priority is to load P1
   P1: model_sum.in
   P2: Project_Index_${model_name}.ini
   P3: if P1 and P2 both failed then try to access default model file: "model_sum.ini", if failed then return error
*/
int get_model_file(char *model_file, int size, const char *model_name) {
    if (!model_name || strlen(model_name) == 0) {
        ALOGE("%s: error, model_name is null or empty!", __func__);
        return -1;
    }

    char model_file_temp[256] = {0};
    // Try to find section/model_name in model file P1, if failed then try to check P2
    snprintf(model_file_temp, sizeof(model_file_temp), "%s%s", MODEL_SUM_DEFAULT_PATH, MODEL_FILE_P1);
    IniParser* pIniParser = new IniParser();
    if (pIniParser->parse(model_file_temp) >= 0) {
        INI_SECTION* model_section = IniParser::getSection(pIniParser, model_name);
        if (model_section != NULL) {
            snprintf(model_file, size, "%s", model_file_temp);
            ALOGD("%s: model_file P1 -> %s", __func__, model_file);
            delete pIniParser;
            return MODEL_FILE_PRI_P1;
        } else {
            ALOGD("%s: Not find section:%s in model file P1: %s, then try P2", __func__, model_name, model_file_temp);
        }
    }
    delete pIniParser;

    // Try to find section/model_name in model file P2
    snprintf(model_file_temp, sizeof(model_file_temp), "%s%s%s.ini", MODEL_SUM_DEFAULT_PATH, MODEL_FILE_P2_PREFIX, model_name);
    pIniParser = new IniParser();
    if (pIniParser->parse(model_file_temp) >= 0) {
        INI_SECTION* model_section = IniParser::getSection(pIniParser, MODEL_AUDIO_SECTION);
        if (model_section != NULL) {
            snprintf(model_file, size, "%s", model_file_temp);
            ALOGD("%s: model_file P2 -> %s", __func__, model_file);
            delete pIniParser;
            return MODEL_FILE_PRI_P2;
        } else {
            ALOGD("%s: Fail to find section:%s in model file P2: %s", __func__, MODEL_AUDIO_SECTION, model_file_temp);
        }
    }
    delete pIniParser;

    //Try default model file: model_sum.ini, if failed then return error
    snprintf(model_file_temp, sizeof(model_file_temp), "%s%s", MODEL_SUM_DEFAULT_PATH, MODEL_FILE_P1);
    if (access(model_file_temp, F_OK) != -1) {
        snprintf(model_file, size, "%s", model_file_temp);
        ALOGD("%s: Use default model file -> %s", __func__, model_file);
        return MODEL_FILE_PRI_P1;
    } else {
        ALOGE("%s: Fail to find default model file: %s", __func__, model_file_temp);
    }
    return -1;
}

/* How to parse INI File for tag in model_file
*  [model_name -> model file -> tag => tag_value (INI File) ]
*   P1: Fixed model_file: "model_sum.ini"
*       -Dynamic Section: {model_name}, ex:"FHD"
*            -Tag:under specified section, ex:AMLOGIC_AUDIO_EFFECT_INI_PATH
*            -Tag_value: (INI File)
*   P2: Dynamic model file: Project_Index_${model_name}.ini
*       -Fixed Section: "Audio"
*            -Tag:under specified section, ex:AMLOGIC_AUDIO_EFFECT_INI_PATH
*            -Tag_value: (INI File)
*/
int get_ini_value_from_model_file(char *ini_value, int size, const char *tag) {

    int ret = 0;
    char model_name[96] = {0};
    char model_file[256] = {0};
    const char *tag_value = NULL;
    IniParser* pIniParser = nullptr;

    if (get_model_name(model_name, sizeof(model_name)) < 0) {
        ALOGE("%s: Fail to get model name!", __func__);
        return -1;
    }

    int file_type = get_model_file(model_file, sizeof(model_file), model_name);
    if (file_type < 0) {
        ALOGE("%s: Fail to get model file!", __func__);
        return -1;
    }

    pIniParser = new IniParser();
    if (pIniParser->parse(model_file) < 0) {
        ALOGW("%s: Fail to load Model file -> %s", __FUNCTION__, model_file);
        delete pIniParser;
        return -1;
    }

    if (file_type == MODEL_FILE_PRI_P1) {
        if (strcmp(tag, AUDIO_EFFECT_TAG) == 0) {
            tag_value = pIniParser->GetString(model_name, tag, AUDIO_EFFECT_DEFAULT_PATH);
        } else if (strcmp(tag, AUDIO_EFFECT_SOC_TAG) == 0) {
            tag_value = pIniParser->GetString(model_name, tag, AMLOGIC_SOC_INI_PATH);
        } else if (strcmp(tag, EXT_AMP_INI_PATH_TAG) == 0) {
            tag_value = pIniParser->GetString(model_name, tag, EXT_AMP_INI_PATH);
        } else {
            tag_value = pIniParser->GetString(model_name, tag, AUDIO_EFFECT_DEFAULT_PATH);
            ALOGW("%s: Warning, Not find matched tag:%s in model file P1, using default:%s", __func__, tag, tag_value);
         }

    } else if (file_type == MODEL_FILE_PRI_P2) {
        if (strcmp(tag, AUDIO_EFFECT_TAG) == 0) {
            tag_value = pIniParser->GetString(MODEL_AUDIO_SECTION, tag, AUDIO_EFFECT_DEFAULT_PATH);
        } else if (strcmp(tag, AUDIO_EFFECT_SOC_TAG) == 0) {
            tag_value = pIniParser->GetString(MODEL_AUDIO_SECTION, tag, AMLOGIC_SOC_INI_PATH);
        } else if (strcmp(tag, EXT_AMP_INI_PATH_TAG) == 0) {
            tag_value = pIniParser->GetString(MODEL_AUDIO_SECTION, tag, EXT_AMP_INI_PATH);
        } else {
            tag_value = pIniParser->GetString(MODEL_AUDIO_SECTION, tag, AUDIO_EFFECT_DEFAULT_PATH);
            ALOGW("%s: Warning, Not find matched tag:%s in model file P2, using default:%s", __func__, tag, tag_value);
        }
    }

    if (tag_value && access(tag_value, F_OK) != -1) {
        ALOGD("%s: Tag: %s Ini_value: %s", __func__, tag, tag_value);
        strncpy(ini_value, tag_value, size);
        ret = 0;
    } else {
        ALOGW("%s: Not find Ini for Tag: %s", __func__, tag);
        ret = -1;
    }

    delete pIniParser;
    return ret;
}

int parse_default_effect_setting(struct aq_default_setting_t *pdata) {
    char file_name[128] = {0};
    int result = get_ini_value_from_model_file(file_name, 128, AUDIO_EFFECT_TAG);
    if (result < 0) {
        /* default: standard */
        pdata->sound_mode_default = 1;
        /* default: AVL Disable */
        pdata->avl_enable = 0;
        pdata->avl_volume_level_default = 0;
        pdata->avl_limiter_post_gain = 0;
        /* default: Auto */
        pdata->digital_format_default = 1;
        pdata->speaker_delay_default = 0;
        pdata->dmx_mode_default = 0;
        pdata->dialog_mode_default = 0;
        /* default media volume: 20 */
        pdata->media_volume_default = 20;
        pdata->system_volume_default = 20;
        /* default basic processing: enable */
        pdata->basic_processing_default = 1;
        /* default dual effect mode: auto */
        pdata->dual_effect_mode_default = 0;
        ALOGW("%s: Warning, No matched tag: %s, using default values", __func__, AUDIO_EFFECT_TAG);
        return result;
    }

    const char *ini_value = NULL;
    IniParser* pIniParser = new IniParser();

    if (pIniParser->parse((const char *)file_name) < 0) {
        ALOGD("%s: %s load failed", __FUNCTION__, file_name);
        goto error;
    }

    /* 1:standard, 2:music, 3:news, 4:movie, 5:game, 6:night, 7:custom */
    ini_value = pIniParser->GetString("SoundMode", "sound_mode_default", "1");
    ALOGD("%s: sound_mode_default -> %s", __FUNCTION__, ini_value);
    pdata->sound_mode_default = atoi(ini_value);

    ini_value = pIniParser->GetString("AVL", "avl_enable", "0");
    ALOGD("%s: avl_enable -> %s", __FUNCTION__, ini_value);
    pdata->avl_enable = atoi(ini_value);

    ini_value = pIniParser->GetString("AVL", "avl_volume_level_default", "0");
    ALOGD("%s: avl_volume_level_default -> %s", __FUNCTION__, ini_value);
    pdata->avl_volume_level_default = atoi(ini_value);

    ini_value = pIniParser->GetString("AVL", "avl_limiter_post_gain", "0");
    ALOGD("%s: avl_limiter_post_gain -> %s", __FUNCTION__, ini_value);
    pdata->avl_limiter_post_gain = atoi(ini_value);

    /* 0: None, 1: Auto, 3: Passthrough */
    ini_value = pIniParser->GetString("DigitalOutput", "digital_format_default", "1");
    ALOGD("%s: digital_format_default -> %s", __FUNCTION__, ini_value);
    pdata->digital_format_default = atoi(ini_value);

    ini_value = pIniParser->GetString("SpeakerDelay", "speaker_delay_default", "0");
    ALOGD("%s: speaker_delay_default -> %s", __FUNCTION__, ini_value);
    pdata->speaker_delay_default = atoi(ini_value);

    /* 0: surround, 1:stereo */
    ini_value = pIniParser->GetString("DownmixMode", "dmx_mode_default", "0");
    ALOGD("%s: dmx_mode_default -> %s", __FUNCTION__, ini_value);
    pdata->dmx_mode_default = atoi(ini_value);

    /* 0: off, 1: low, 2: medium, 3: highest */
    ini_value = pIniParser->GetString("DialogEnhancer", "dialog_mode_default", "0");
    ALOGD("%s: dialog_mode_default -> %s", __FUNCTION__, ini_value);
    pdata->dialog_mode_default = atoi(ini_value);

    /* range: [0, 100] */
    ini_value = pIniParser->GetString("SystemVolume", "media_volume_default", "20");
    ALOGD("%s: media_volume_default -> %s", __FUNCTION__, ini_value);
    pdata->media_volume_default = atoi(ini_value);
    /* range: [0, 100] */
    ini_value = pIniParser->GetString("SystemVolume", "system_volume_default", "20");
    ALOGD("%s: system_volume_default -> %s", __FUNCTION__, ini_value);
    pdata->system_volume_default = atoi(ini_value);

    ini_value = pIniParser->GetString("BasicProcessing", "basicprocessing_enable", "1");
    ALOGD("%s: basic processing -> %s", __FUNCTION__, ini_value);
    pdata->basic_processing_default = atoi(ini_value);

    /* 0: auto, 1: dts, 2: dolby, 3: off */
    ini_value = pIniParser->GetString("DualEffectMode", "mode", "0");
    ALOGD("%s: dual effect mode -> %s", __FUNCTION__, ini_value);
    pdata->dual_effect_mode_default = atoi(ini_value);

error:
    delete pIniParser;
    return 0;
}

#ifdef __cplusplus
}
#endif
