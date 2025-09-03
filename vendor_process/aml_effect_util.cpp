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

#include "IniParser.h"
#include "include/aml_effect_util.h"
#include "SystemControlClient.h"

static android::sp<android::SystemControlClient> gSysctrlClient = nullptr;

//model layer: default model file
/*
#if ANDROID_PLATFORM_SDK_VERSION < 29
#define MODEL_SUM_DEFAULT_PATH "/odm/etc/tvconfig/model/"
#elif ANDROID_PLATFORM_SDK_VERSION > 29
#define MODEL_SUM_DEFAULT_PATH "/mnt/vendor/odm_ext/etc/tvconfig/model/"
#endif
*/
#define MODEL_SUM_DEFAULT_PATH "/mnt/vendor/odm_ext/etc/tvconfig/model/"

#define MODEL_FILE_P1           "model_sum.ini"
#define MODEL_NAME_P1_SECTION     "FHD"
#define MODEL_FILE_P2_PREFIX    "Project_index_"
#define MODEL_AUDIO_SECTION     "AUDIO"

//tag layer: default ini value for specified Tag
#define AUDIO_EFFECT_TAG            "AMLOGIC_AUDIO_EFFECT_INI_PATH"
#define AUDIO_EFFECT_DEFAULT_PATH   "/mnt/vendor/odm_ext/etc/tvconfig/audio/AUDIO_EFFECT.ini"

#define  MODEL_FILE_PRI_P1   0
#define  MODEL_FILE_PRI_P2   1

//Below macros ared used for read model name by UNIFYKEY
#define UNIFYKEY_PATH		"/sys/class/unifykeys/"
#define UNIFYKEY_ATTACH		"/sys/class/unifykeys/attach"
#define UNIFYKEY_NAME		"/sys/class/unifykeys/name"
#define UNIFYKEY_WRITE		"/sys/class/unifykeys/write"
#define UNIFYKEY_READ		"/sys/class/unifykeys/read"
#define UNIFYKEY_EXIST		"/sys/class/unifykeys/exist"
#define MAX_LINE_LEN        1024

#ifdef __cplusplus
extern "C" {
#endif

static int WriteSysFile(const char *dir, const char *fileName, const char *wBuf, int len)
{
	int fd;
	char fileBuf[MAX_LINE_LEN];

	snprintf(fileBuf, MAX_LINE_LEN, "%s%s", dir, fileName);
	if ((fd = open(fileBuf, O_RDWR)) < 0) {
        ALOGE("%s: Failed to open file %s: %s", __FUNCTION__, fileBuf, strerror(errno));
		return -1;
	}

	if (write(fd, (const void *)wBuf, len+1) < 0) {
		ALOGE("write %s: %s", fileBuf, strerror(errno));
		close(fd);
		return -1;
	}

	close(fd);
	return 0;
}

static int ReadSysFile(const char *dir, const char *fileName, char *wBuf, int len)
{
	int fd;
	int slen;
	char fileBuf[MAX_LINE_LEN];

	snprintf(fileBuf, MAX_LINE_LEN, "%s%s", dir, fileName);
	if ((fd = open(fileBuf, O_RDONLY)) < 0) {
        ALOGE("%s: Failed to open file %s: %s", __FUNCTION__, fileBuf, strerror(errno));
		return -1;
	}

	slen = read(fd, (void *)wBuf, len - 1);
	if (slen < 0) {
		ALOGE("read %s: %s", fileBuf, strerror(errno));
		close(fd);
		return -1;
	}

	wBuf[slen] = '\0';
	close(fd);
	return 0;
}

int ReadUnifykey(const char *key, char *wBuf, int len)
{
	char existKey[10] = {0};

	WriteSysFile(UNIFYKEY_PATH, "attach", "1", 1);
	WriteSysFile(UNIFYKEY_PATH, "name", key, strlen(key));
	ReadSysFile(UNIFYKEY_PATH, "exist", existKey, 10);

	if (strncmp(existKey, "exist", strlen("exist"))) {
		ALOGE("key is not exist: %s", strerror(errno));
		return -1;
	}

	if (ReadSysFile(UNIFYKEY_PATH, "read", wBuf, len)) {
		ALOGE("failed to read key %s", strerror(errno));
		return -1;
	}

	ALOGI("key = %s", wBuf);
	return 0;
}

int readUnifyKey() {
    if (gSysctrlClient == nullptr) {
        gSysctrlClient = android::SystemControlClient::getInstance();
    }
    std::string value;
    bool ret = gSysctrlClient->readUnifyKey("model_name", value);
    ALOGI("%s: read unify key model_name, ret:%d, value:%s", __FUNCTION__, ret, value.c_str());
    return ret ? 0 : -1;
}

int get_model_name(char *model_name, int size)
{
    int ret = -1;
    char node[PROPERTY_VALUE_MAX];
#if 0
    strcpy(node, "test");
    ret = 4;
#else
    //ret = ReadUnifykey("model_name", model_name, size);
    ret = readUnifyKey();
    if (ret == 0) {
        ALOGI("%s: Model Name from unify_key -> %s", __FUNCTION__, model_name);
        return 0;
    } else {
        ret = property_get("vendor.tv.model_name", node, NULL);
        ALOGE("%s: Failed to read model_name from unify key! try property, ret:%d", __FUNCTION__, ret);
    }
#endif

    if (ret <= 0) {
        ret = 0;
        memset(model_name, 0, size);
        strncpy(model_name, MODEL_NAME_P1_SECTION, 3);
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
            ALOGV("%s: Not find section:%s in model file P1: %s, then try P2", __func__, model_name, model_file_temp);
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
    return -1;
}

/* How to parse INI File for tag in model_file
*  [model_name -> model file -> tag => tag_value (INI File) ]
*   P1: model_name -> model_sum.ini -> tag => tag_value (INI File)
*   P2: model_name -> Project_Index_${model_name}.ini -> tag => tag_value (INI File)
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
        tag_value = pIniParser->GetString(model_name, tag, AUDIO_EFFECT_DEFAULT_PATH);
    } else if (file_type == MODEL_FILE_PRI_P2) {
        tag_value = pIniParser->GetString(MODEL_AUDIO_SECTION, tag, AUDIO_EFFECT_DEFAULT_PATH);
    }

    if (tag_value && access(tag_value, F_OK) != -1) {
        ALOGD("Tag: %s Ini: %s", tag, tag_value);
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
        ALOGE("%s: Error, No matched tag:%s", __func__, AUDIO_EFFECT_TAG);
        return result;
    }

    const char *ini_value = NULL;
    IniParser* pIniParser = new IniParser();

    if (pIniParser->parse((const char *)file_name) < 0) {
        ALOGD("%s: %s load failed", __FUNCTION__, file_name);
        goto error;
    }

    ini_value = pIniParser->GetString("SoundMode", "sound_mode_default", "0");
    ALOGD("%s: sound_mode_default -> %s", __FUNCTION__, ini_value);
    pdata->sound_mode_default = atoi(ini_value);

    ini_value = pIniParser->GetString("AVL", "avl_enable", "0");
    ALOGD("%s: avl_enable -> %s", __FUNCTION__, ini_value);
    pdata->avl_enable = atoi(ini_value);

    ini_value = pIniParser->GetString("AVL", "avl_volume_level_default", "0");
    ALOGD("%s: avl_enable -> %s", __FUNCTION__, ini_value);
    pdata->avl_volume_level_default = atoi(ini_value);

    ini_value = pIniParser->GetString("AVL", "avl_limiter_post_gain", "0");
    ALOGD("%s: avl_enable -> %s", __FUNCTION__, ini_value);
    pdata->avl_limiter_post_gain = atoi(ini_value);

    ini_value = pIniParser->GetString("DigitalOutput", "digital_format_default", "0");
    ALOGD("%s: digital_format_default -> %s", __FUNCTION__, ini_value);
    pdata->digital_format_default = atoi(ini_value);

    ini_value = pIniParser->GetString("SpeakerDelay", "speaker_delay_default", "0");
    ALOGD("%s: speaker_delay_default -> %s", __FUNCTION__, ini_value);
    pdata->speaker_delay_default = atoi(ini_value);

    ini_value = pIniParser->GetString("DownmixMode", "dmx_mode_default", "0");
    ALOGD("%s: dmx_mode_default -> %s", __FUNCTION__, ini_value);
    pdata->dmx_mode_default = atoi(ini_value);

    ini_value = pIniParser->GetString("DialogEnhancer", "dialog_mode_default", "0");
    ALOGD("%s: dialog_mode_default -> %s", __FUNCTION__, ini_value);
    pdata->dialog_mode_default = atoi(ini_value);

    ini_value = pIniParser->GetString("SystemVolume", "media_volume_default", "10");
    ALOGD("%s: media_volume_default -> %s", __FUNCTION__, ini_value);
    pdata->media_volume_default = atoi(ini_value);

    ini_value = pIniParser->GetString("SystemVolume", "system_volume_default", "10");
    ALOGD("%s: system_volume_default -> %s", __FUNCTION__, ini_value);
    pdata->system_volume_default = atoi(ini_value);

    ini_value = pIniParser->GetString("BasicProcessing", "basicprocessing_enable", "1");
    ALOGD("%s: basic processing -> %s", __FUNCTION__, ini_value);
    pdata->basic_processing_default = atoi(ini_value);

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
