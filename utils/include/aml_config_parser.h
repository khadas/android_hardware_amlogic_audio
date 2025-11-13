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
#ifndef _AML_CONFIG_PARSER_H_
#define _AML_CONFIG_PARSER_H_

#include <cJSON.h>

#define AML_AUDIO_CONFIG_FILE_PATH "/vendor/etc/aml_audio_config.json"
#define AML_AUDIO_EDID_FILE_PATH "/vendor/etc/aml_audio_edid_config.json"

cJSON *aml_config_parser(char * config_files);
cJSON * aml_config_parser_l(char * config_files);
void aml_printf_cJSON(const char *json_name, cJSON *pcj);

int aml_audio_config_parser();
int aml_audio_config_parser_l(char * file_path);
int aml_get_jason_int_value(char* key,int defvalue);
const char *aml_get_jason_str_value(const char* key, const char* defvalue);
bool aml_get_codec_support(char* aformat);

#endif
