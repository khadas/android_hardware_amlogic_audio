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
#define LOG_TAG "audio_hw_utils_cfgparser"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <cutils/log.h>
#include <string.h>
#include <stdbool.h>
#include "aml_config_parser.h"
#include "aml_malloc_debug.h"

void aml_printf_cJSON(const char *json_name, cJSON *pcj)
{
    char *temp;
    temp = cJSON_Print(pcj);
    ALOGI("%s %s\n", json_name, temp);
    free(temp);
}

static cJSON *aml_createJsonRoot(const char *filename)
{
    FILE *fp;
    int len, ret;
    char *input = NULL;
    cJSON *temp;

    ALOGD("%s enter \n", __FUNCTION__);
    if (NULL == filename) {
        ALOGE("%s filename is NULL\n", __FUNCTION__);
        return NULL;
    }

    fp = fopen(filename, "r");
    if (fp == NULL) {
        ALOGD("cannot open the default json file %s\n", filename);
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    len = (int)ftell(fp);
    if (len < 0) {
        fclose(fp);
        ALOGE(" ftell is error");
        return NULL;
    }
    ALOGD(" length = %d\n", len);

    fseek(fp, 0, SEEK_SET);

    input = (char *)aml_audio_malloc(len + 10);
    if (input == NULL) {
        ALOGD("Cannot malloc the address size = %d\n", len);
        fclose(fp);
        return NULL;
    }
    input[len + 10 - 1] = '\0';
    ret = fread(input, 1, len, fp);
    // allocate the
    temp = cJSON_Parse(input);

    fclose(fp);
    aml_audio_free(input);

    return temp;
}

cJSON * aml_config_parser(char * config_files)
{
    cJSON *config_root = NULL;
    cJSON * temp;
    int i = 0;
    int item_cnt = 0;

    config_root = aml_createJsonRoot(config_files);
    if (config_root) {
        ALOGI("%s use json file name=%s\n", __FUNCTION__, config_files);
    } else {
        ALOGI("%s use default json file=%s\n", __FUNCTION__, AML_AUDIO_CONFIG_FILE_PATH);
        config_root = aml_createJsonRoot(AML_AUDIO_CONFIG_FILE_PATH);
    }
    //printf_cJSON("aml audio config:",config_root);

    return config_root;
}

cJSON * aml_config_parser_l(char * config_files)
{
    cJSON *config_root = NULL;
    cJSON * temp;
    int i = 0;
    int item_cnt = 0;

    config_root = aml_createJsonRoot(config_files);
    if (config_root) {
        ALOGI("%s use json file name=%s\n", __FUNCTION__, config_files);
    } else {
        ALOGI("%s No json file=%s\n", __FUNCTION__, config_files);
    }

    return config_root;
}

cJSON *audio_config_jason = NULL;

int aml_audio_config_parser()
{
    audio_config_jason = aml_config_parser(AML_AUDIO_CONFIG_FILE_PATH);
    if (audio_config_jason) {
        return 0;
    } else {
        return -1;
    }
}

int aml_audio_config_parser_l(char * file_path)
{
    audio_config_jason = aml_config_parser_l(file_path);
    if (audio_config_jason) {
        return 0;
    } else {
        return -1;
    }
}

int aml_get_jason_int_value(char* key,int defvalue)
{
    cJSON *temp = NULL;
    int value = defvalue;
    if (audio_config_jason) {
        temp = cJSON_GetObjectItem(audio_config_jason, key);
        aml_printf_cJSON(key, temp);
        if (temp) {
            value = temp->valueint;
        }
    }
    return value;
}

const char *aml_get_jason_str_value(const char* key, const char* defvalue)
{
    if (audio_config_jason) {
        cJSON *temp = cJSON_GetObjectItem(audio_config_jason, key);
        aml_printf_cJSON(key, temp);
        if (temp) {
            return temp->valuestring;
        }
    }
    return defvalue;
}

bool aml_get_codec_support(char* aformat)
{
    cJSON *item = NULL;
    cJSON *list = NULL;
    cJSON *format = NULL;
    cJSON *support = NULL;
    int array_size = 0;
    ALOGI("aformat %s!\n", aformat);
    if (audio_config_jason) {
        list = cJSON_GetObjectItem(audio_config_jason, "Codec_Support_List");
        if (!list || !cJSON_IsArray(list)) {
            ALOGI("no Codec_Support_List or not a Array!");
            return false;
        }

        array_size = cJSON_GetArraySize(list);
        for (int i=0; i< array_size; i++) {
            item = cJSON_GetArrayItem(list, i);
            format = cJSON_GetObjectItem(item, "Format");
            if (!format) {
                ALOGI("no format string!");
                continue;
            }
            if (strcmp(aformat, format->valuestring) == 0) {
                support = cJSON_GetObjectItem(item, "Support");
                if (!support) {
                    ALOGI("no support string!\n");
                    return false;
                } else {
                    ALOGI("support:%d", support->type == cJSON_True);
                    return (support->type == cJSON_True);
                }
            }
        }

    }
    return false;
}
