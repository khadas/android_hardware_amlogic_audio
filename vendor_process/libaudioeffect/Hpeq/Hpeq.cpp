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

#define LOG_TAG "HPEQ_Effect"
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

#include "IniParser.h"
#include "Hpeq.h"
#include "AmlEffectIniUtils.h"

extern "C" {

#include "libAmlHpeq.h"
#include "../Utility/AudioFade.h"
#include "../Utility/LibAudioEffect.h"
#include "aml_dump_debug.h"
#include "../../include/aml_effect_param.h"
//#define HPEQ_DEBUG

#define HPEQ_5_BAND 5
#define HPEQ_7_BAND 7
#define HPEQ_9_BAND 9

// effect_handle_t interface implementation for HPEQ effect
extern const struct effect_interface_s HPEQInterface;

//HPEQ effect TYPE: ce2c14af-84df-4c36-acf5-87e428ed05fc
//HPEQ effect UUID: 049754aa-c4cf-439f-897e-37dd0c381120
const effect_descriptor_t HPEQDescriptor = {
        {0xce2c14af, 0x84df, 0x4c36, 0xacf5, {0x87, 0xe4, 0x28, 0xed, 0x05, 0xfc}}, // type
        {0x049754aa, 0xc4cf, 0x439f, 0x897e, {0x37, 0xdd, 0x0c, 0x38, 0x11, 0x20}}, // uuid
        EFFECT_CONTROL_API_VERSION,
        EFFECT_FLAG_TYPE_POST_PROC | EFFECT_FLAG_DEVICE_IND | EFFECT_FLAG_NO_PROCESS | EFFECT_FLAG_OFFLOAD_SUPPORTED,
        HPEQ_CUP_LOAD_ARM9E,
        HPEQ_MEM_USAGE,
        "Hpeq",
        "Amlogic",
};

enum hpeq_state_e {
    HPEQ_STATE_UNINITIALIZED,
    HPEQ_STATE_INITIALIZED,
    HPEQ_STATE_ACTIVE,
};

typedef enum {
    HPEQ_PARAM_INVALID = -1,
    HPEQ_PARAM_ENABLE,
    HPEQ_PARAM_BAND_NUMBER,
    HPEQ_PARAM_EFFECT_MODE,
    HPEQ_PARAM_EFFECT_CUSTOM,
    HPEQ_PARAM_EFFECT_CUSTOM_ALL,
    HPEQ_PARAM_EFFECT_LEVEL_RANGE_MIN,
    HPEQ_PARAM_EFFECT_LEVEL_RANGE_MAX,
    HPEQ_PARAM_EFFECT_RESET,
} HPEQparams;

typedef struct HPEQcfg_s {
    int band[9];
} HPEQcfg;

typedef struct HPEQcfg_8bit_s {
    signed char band[9];
} HPEQcfg_8bit;

typedef struct HPEQdata_s {
    /* This struct is used to initialize HPEQ default config*/
    HPEQcfg       cfg;
    int32_t       *usr_cfg;
    int32_t       count;
    int32_t       enable;
    int32_t       mode;
    int32_t       mode_num;
    int32_t       band_num;
    int32_t       data_num;
    int32_t       level_range_min;
    int32_t       level_range_max;
    int32_t       fade_state;
} HPEQdata;

typedef struct HPEQContext_s {
    const struct effect_interface_s *itfe;
    effect_config_t                 config;
    hpeq_state_e                    state;
    HPEQdata                        gHPEQdata;

    // when receive setting change from app,
    //"fade audio out->do setting->fade audio In"
    int                             bUseFade;
    AudioFade_t                     gAudFade;
    int32_t                         modeValue;
} HPEQContext;

const char *HPEQStatusstr[] = {"Disable", "Enable"};

const int32_t default_usr_cfg_5_band[] = {
     0,  0,  0,  0,  0,   /* standard */
     3,  5, -3,  5,  0,   /* music */
     0,  3,  3,  0,  0,   /* news */
     2,  6,  6,  2,  3,   /* movie */
     6, -2, -2,  6, -3,   /* game */
     0,  0,  0,  0,  0,   /* user */
};

const int32_t default_usr_cfg_7_band[] = {
     0,  0,  0,  0,  0,  0,  0,   /* standard */
     3,  4,  5,  0, -3,  0,  5,   /* music */
     0,  0,  3,  3,  3,  0,  0,   /* news */
     2,  4,  6,  6,  4,  3,  2,   /* movie */
     6,  2, -2, -2,  0,  3,  3,   /* game */
     0,  0,  0,  0,  0,  0,  0,   /* user */
};

const int32_t default_usr_cfg_9_band[] = {
     0,  0,  0,  0,  0,  0,  0,  0,  0,   /* standard */
     3,  4,  5,  0, -3, -4,  0,  3,  3,   /* music */
     0,  0,  3,  3,  3,  0,  0,  0,  0,   /* news */
     2,  4,  6,  6,  6,  4,  2,  3,  3,   /* movie */
     6,  2,  0,  0, -2,  0,  2,  2,  3,   /* game */
     0,  0,  0,  0,  0,  0,  0,  0,  0,   /* user */
};

int HPEQ_get_ini_file(char *ini_name, int size)
{
    int result = -1;
    result = get_ini_value_from_model_file(ini_name, size, "AMLOGIC_AUDIO_EFFECT_INI_PATH");
    return result;
}

int HPEQ_parse_mode_config(HPEQContext *pContext, int mode_num, int band_num, const char *buffer)
{
    int i;
    char *Rch = (char *)buffer;
    HPEQdata *data = &pContext->gHPEQdata;

    if (data->usr_cfg == NULL) {
        data->usr_cfg = (int *)calloc(mode_num * band_num, sizeof(int));
        if (!data->usr_cfg) {
            ALOGE("%s: alloc failed", __FUNCTION__);
            return -EINVAL;
        }
    }

    for (i = 0; i < mode_num * band_num; i++) {
        if (i == 0)
            Rch = strtok(Rch, ",");
        else
            Rch = strtok(NULL, ",");
        if (Rch == NULL) {
            ALOGE("%s: Config Parse failed, using default config", __FUNCTION__);
            return -1;
        }
        data->usr_cfg[i] = atoi(Rch);
    }

    return 0;
}

int HPEQ_load_ini_file(HPEQContext *pContext)
{
    int result = -1;
    char ini_name[100] = {0};
    const char *ini_value = NULL;
    HPEQdata *data = &pContext->gHPEQdata;
    IniParser* pIniParser = NULL;

    if (HPEQ_get_ini_file(ini_name, sizeof(ini_name)) < 0)
        goto error;

    pIniParser = new IniParser();
    if (pIniParser->parse((const char *)ini_name) < 0) {
        ALOGD("%s: %s load failed", __FUNCTION__, ini_name);
        goto error;
    }
    ini_value = pIniParser->GetString("Hpeq", "hpeq_enable", "1");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: enable -> %s", __FUNCTION__, ini_value);
    data->enable = atoi(ini_value);

    ini_value = pIniParser->GetString("Hpeq", "hpeq_modenum", "6");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: sound mode num -> %s", __FUNCTION__, ini_value);
    data->mode_num = atoi(ini_value);
    ini_value = pIniParser->GetString("Hpeq", "hpeq_bandnum", "5");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: sound mode num -> %s", __FUNCTION__, ini_value);
    data->band_num = atoi(ini_value);
    // level parse
    ini_value = pIniParser->GetString("Hpeq", "hpeq_config", "NULL");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: condig -> %s", __FUNCTION__, ini_value);
    result = HPEQ_parse_mode_config(pContext, data->mode_num, data->band_num, ini_value);
    data->data_num = data->mode_num * data->band_num;
    result = 0;

    ini_value = pIniParser->GetString("Hpeq", "level_range_min", "-10");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: sound level min -> %s", __FUNCTION__, ini_value);
    data->level_range_min = atoi(ini_value);

    ini_value = pIniParser->GetString("Hpeq", "level_range_max", "-10");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: sound level max -> %s", __FUNCTION__, ini_value);
    data->level_range_max = atoi(ini_value);

error:
    ALOGD("%s: %s", __FUNCTION__, result == 0 ? "successful" : "failed");
    delete pIniParser;
    pIniParser = NULL;
    return result;
}

int HPEQ_init(HPEQContext *pContext)
{
    HPEQdata *data = &pContext->gHPEQdata;
    //int32_t count = data->count;

    pContext->config.inputCfg.accessMode = EFFECT_BUFFER_ACCESS_READ;
    pContext->config.inputCfg.channels = AUDIO_CHANNEL_OUT_STEREO;
    pContext->config.inputCfg.format = AUDIO_FORMAT_PCM_32_BIT;
    pContext->config.inputCfg.samplingRate = 48000;
    pContext->config.inputCfg.bufferProvider.getBuffer = NULL;
    pContext->config.inputCfg.bufferProvider.releaseBuffer = NULL;
    pContext->config.inputCfg.bufferProvider.cookie = NULL;
    pContext->config.inputCfg.mask = EFFECT_CONFIG_ALL;
    pContext->config.outputCfg.accessMode = EFFECT_BUFFER_ACCESS_ACCUMULATE;
    pContext->config.outputCfg.channels = AUDIO_CHANNEL_OUT_STEREO;
    pContext->config.outputCfg.format = AUDIO_FORMAT_PCM_32_BIT;
    pContext->config.outputCfg.samplingRate = 48000;
    pContext->config.outputCfg.bufferProvider.getBuffer = NULL;
    pContext->config.outputCfg.bufferProvider.releaseBuffer = NULL;
    pContext->config.outputCfg.bufferProvider.cookie = NULL;
    pContext->config.outputCfg.mask = EFFECT_CONFIG_ALL;

    /* default band is usr_cfg[(count>>LSR)+1] */
    for (int i = 0; i < 9; i++) {
        data->cfg.band[i] = 0/*data->usr_cfg[(count >> LSR) + 1].band[i]*/;
    }

    HPEQ_init_api((void *)data, HPEQ_5_BAND);

    ALOGD("%s: successful", __FUNCTION__);

    return 0;
}

int HPEQ_reset(HPEQContext *pContext __unused, int bandSum)
{
    HPEQ_reset_api(bandSum);
    return 0;
}

int HPEQ_configure(HPEQContext *pContext, effect_config_t *pConfig)
{
    if (pConfig->inputCfg.samplingRate != pConfig->outputCfg.samplingRate)
        return -EINVAL;
    if (pConfig->inputCfg.channels != pConfig->outputCfg.channels)
        return -EINVAL;
    if (pConfig->inputCfg.format != pConfig->outputCfg.format)
        return -EINVAL;
    if (pConfig->inputCfg.channels != AUDIO_CHANNEL_OUT_STEREO) {
        ALOGW("%s: channels in = 0x%x channels out = 0x%x", __FUNCTION__, pConfig->inputCfg.channels, pConfig->outputCfg.channels);
        pConfig->inputCfg.channels = pConfig->outputCfg.channels = AUDIO_CHANNEL_OUT_STEREO;
    }
    if (pConfig->outputCfg.accessMode != EFFECT_BUFFER_ACCESS_WRITE &&
            pConfig->outputCfg.accessMode != EFFECT_BUFFER_ACCESS_ACCUMULATE)
        return -EINVAL;
    if (pConfig->inputCfg.format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGW("%s: format in = 0x%x format out = 0x%x", __FUNCTION__, pConfig->inputCfg.format, pConfig->outputCfg.format);
        pConfig->inputCfg.format = pConfig->outputCfg.format = AUDIO_FORMAT_PCM_32_BIT;
    }

    memcpy(&pContext->config, pConfig, sizeof(effect_config_t));

    if (pContext->bUseFade) {
        int channels = 2;
        if (pConfig->inputCfg.channels == AUDIO_CHANNEL_OUT_STEREO) {
            channels = 2;
        }
        AudioFadeSetFormat(&pContext->gAudFade, pConfig->inputCfg.samplingRate, channels, pConfig->inputCfg.format);
    }

    return 0;
}

int HPEQ_getParameter(HPEQContext *pContext, void *pParam, size_t *pValueSize, void *pValue)
{
    int32_t param = *(int32_t *)pParam;
    int32_t i, value;
    HPEQcfg_8bit_s custom_value;
    HPEQdata *data = &pContext->gHPEQdata;

    switch (param) {
    case HPEQ_PARAM_ENABLE:
    case PARAM_POST_EFFECT_ENABLE:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        if (data->fade_state == PARAM_FADE_STATE_BASE) {
            value = data->enable;
        } else {
            value = data->fade_state == PARAM_FADE_STATE_OUT ? 0 : 1;
        }
        *(int32_t *) pValue = value;
        ALOGD("%s: Get status -> %s", __FUNCTION__, HPEQStatusstr[value]);
        break;
    case HPEQ_PARAM_BAND_NUMBER:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->band_num;
        *(int32_t *) pValue = value;
        ALOGD("%s: Get band number -> %d", __FUNCTION__, value);
        if (value == HPEQ_5_BAND) {
            ALOGD("%s: HPEQ_v1.2-2022/11/10.Five bands are 120HZ, 500HZ, 1.5KKHZ, 5KHz, 10KHZ", __FUNCTION__);
        } else if (value == HPEQ_7_BAND) {
            ALOGD("%s: HPEQ_v1.2-2022/11/10.Seven bands are 100HZ, 250HZ, 600HZ, 1KHZ, 2.5KKHZ, 6KHz, 10KHZ", __FUNCTION__);
        } else if (value == HPEQ_9_BAND) {
            ALOGD("%s: HPEQ_v1.2-2022/11/10.Nine bands are 100HZ, 250HZ, 500HZ, 800HZ, 1KHZ, 2.5KKHZ, 5KHz, 8KHZ, 10KHZ", __FUNCTION__);
        }
        break;
    case HPEQ_PARAM_EFFECT_MODE:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->mode;
        *(int32_t *) pValue = value;
        ALOGD("%s: Get Mode -> %d", __FUNCTION__, value);
        break;
    case HPEQ_PARAM_EFFECT_CUSTOM:
        if (*pValueSize < sizeof(HPEQcfg_8bit_s) || data->usr_cfg == NULL) {
            ALOGE("%s: value_size = %zu, size of HPEQcfg_8bit_s = %zu, usr_cfg is %s", __FUNCTION__,
                *pValueSize, sizeof(HPEQcfg_8bit_s), (data->usr_cfg == NULL) ? "NULL" : "OK");
            *pValueSize = 0;
            return -EINVAL;
        }

        custom_value.band[0] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num];
        custom_value.band[1] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 1];
        custom_value.band[2] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 2];
        custom_value.band[3] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 3];
        custom_value.band[4] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 4];
        if (data->band_num == HPEQ_7_BAND || data->band_num == HPEQ_9_BAND) {
            custom_value.band[5] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 5];
            custom_value.band[6] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 6];
        }
        if (data->band_num == HPEQ_9_BAND) {
            custom_value.band[7] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 7];
            custom_value.band[8] = (signed char)data->usr_cfg[(data->mode_num - 1) * data->band_num + 8];
        }

        *(HPEQcfg_8bit_s *) pValue = custom_value;
        for (i = 0; i < data->band_num; i++) {
            ALOGD("%s: Get band[%d] -> %d", __FUNCTION__, i + 1, data->usr_cfg[(data->mode_num - 1) * data->band_num + i]);
        }
    break;
    case HPEQ_PARAM_EFFECT_CUSTOM_ALL:
        if (*pValueSize < data->data_num || data->usr_cfg == NULL) {
            *pValueSize = 0;
            return -EINVAL;
        }
        for (int i=0; i<data->data_num; i++) {
            ((signed char *) pValue)[i] = (signed char)data->usr_cfg[i];
            ALOGV("get eq data %d: %d ",i,((signed char *) pValue)[i]);
        }
    break;
    case HPEQ_PARAM_EFFECT_LEVEL_RANGE_MIN:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->level_range_min;
        *(int32_t *) pValue = value;
        ALOGD("%s: Get level range min -> %d", __FUNCTION__, value);
        break;
    case HPEQ_PARAM_EFFECT_LEVEL_RANGE_MAX:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->level_range_max;
        *(int32_t *) pValue = value;
        ALOGD("%s: Get level range max -> %d", __FUNCTION__, value);
        break;
    case PARAM_POST_EFFECT_FADE_STATE:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->fade_state;
        *(int32_t *) pValue = value;
        ALOGD("[FADE_OUT_IN] %s: Get fade state -> %s", __FUNCTION__, FadeStatusstr[value]);
        break;
    default:
        ALOGE("%s: unknown param %d", __FUNCTION__, param);
        return -EINVAL;
    }

    return 0;
}

int HPEQ_setParameter(HPEQContext *pContext, void *pParam, void *pValue)
{
    int32_t param = *(int32_t *)pParam;
    int32_t i, value;
    int needFade = 0;
    HPEQcfg_8bit_s custom_value;
    HPEQdata *data = &pContext->gHPEQdata;

    switch (param) {
    case HPEQ_PARAM_ENABLE:
    case PARAM_POST_EFFECT_ENABLE:
        value = *(int32_t *)pValue;
        data->enable = value;
        if (param == PARAM_POST_EFFECT_ENABLE) {
            ALOGD("[FADE_OUT_IN] %s: Set fade state %s -> %s", __FUNCTION__,
                        FadeStatusstr[data->fade_state],
                        FadeStatusstr[PARAM_FADE_STATE_BASE]);
            data->fade_state = PARAM_FADE_STATE_BASE;
        }
        ALOGD("%s: Set status -> %s", __FUNCTION__, HPEQStatusstr[value]);
        break;
    case HPEQ_PARAM_BAND_NUMBER:
        value = *(int32_t *)pValue;
        if ((HPEQ_5_BAND != value) && (HPEQ_7_BAND != value) && (HPEQ_9_BAND != value)) {
            ALOGE("%s: incorrect band number %d", __FUNCTION__, value);
            return -EINVAL;
        }
        if (data->band_num < value) {
            data->usr_cfg = (int *)realloc((void *)data->usr_cfg, data->mode_num * value * (sizeof(int)));
            if (!data->usr_cfg) {
                ALOGE("%s: realloc failed", __FUNCTION__);
                return -EINVAL;
            } else {
                ALOGD("%s: realloc success", __FUNCTION__);
            }
        }
        if (data->band_num == value) {
            ALOGE("%s: band_num = %d not changed, return!", __FUNCTION__, data->band_num);
            return 0;
        }

        data->band_num = value;
        if (data->band_num == HPEQ_5_BAND) {
            memcpy((void *) data->usr_cfg, (void *) &default_usr_cfg_5_band,
                data->band_num * data->mode_num * sizeof(int));
        } else if (data->band_num == HPEQ_7_BAND) {
            memcpy((void *) data->usr_cfg, (void *) &default_usr_cfg_7_band,
                data->band_num * data->mode_num * sizeof(int));
        } else if (data->band_num == HPEQ_9_BAND) {
            memcpy((void *) data->usr_cfg, (void *) &default_usr_cfg_9_band,
                data->band_num * data->mode_num * sizeof(int));
        }

        HPEQ_init_api((void *)data, value);
        ALOGD("%s: Set band num  -> %d", __FUNCTION__, value);
        break;
    case HPEQ_PARAM_EFFECT_MODE:
        value = *(int32_t *)pValue;
        if (value < 0 || value > data->mode_num) {
            ALOGE("%s: incorrect mode value %d", __FUNCTION__, value);
            return -EINVAL;
        }
        data->mode = value;
        pContext->modeValue = data->mode;
        ALOGD("%s: Set Mode -> %d, bUseFade = %d", __FUNCTION__, value , pContext->bUseFade);
        if (pContext->bUseFade) {
            AudioFade_t *pAudioFade = (AudioFade_t *) & (pContext->gAudFade);
            AudioFadeInit(pAudioFade, fadeLinear, 10, 0);
            AudioFadeSetState(pAudioFade, AUD_FADE_OUT_START);
        } else {
            for (i = 0; i < data->band_num; i++) {
                ALOGD("%s: Set band[%d] -> %d", __FUNCTION__, i + 1, data->usr_cfg[value * data->band_num + i]);
                HPEQ_setBand_api(data->usr_cfg[data->mode * data->band_num + i], i + 1, data->band_num);
            }
        }
        break;
    case HPEQ_PARAM_EFFECT_CUSTOM:
        custom_value = *(HPEQcfg_8bit_s *)pValue;
        data->usr_cfg[data->mode * data->band_num] = (signed int)custom_value.band[0];
        data->usr_cfg[data->mode * data->band_num + 1] = (signed int)custom_value.band[1];
        data->usr_cfg[data->mode * data->band_num + 2] = (signed int)custom_value.band[2];
        data->usr_cfg[data->mode * data->band_num + 3] = (signed int)custom_value.band[3];
        data->usr_cfg[data->mode * data->band_num + 4] = (signed int)custom_value.band[4];
        if (data->band_num == HPEQ_7_BAND || data->band_num == HPEQ_9_BAND) {
            data->usr_cfg[data->mode * data->band_num + 5] = (signed int)custom_value.band[5];
            data->usr_cfg[data->mode * data->band_num + 6] = (signed int)custom_value.band[6];
        }
        if (data->band_num == HPEQ_9_BAND) {
            data->usr_cfg[data->mode * data->band_num + 7] = (signed int)custom_value.band[7];
            data->usr_cfg[data->mode * data->band_num + 8] = (signed int)custom_value.band[8];
        }

        if (pContext->modeValue != data->mode) {
            // if we change from other mode to "CUSTOM" mode , need to do fade
            needFade = 1;
        } else {
            // if we are already in "CUSTOM" mode , no need to do fade
            needFade = 0;
        }

        pContext->modeValue = data->mode;
        ALOGD("%s: Custom Set Mode -> %d, bUseFade = %d", __FUNCTION__, pContext->modeValue , pContext->bUseFade);
        if (pContext->bUseFade && needFade) {
            AudioFade_t *pAudioFade = (AudioFade_t *) & (pContext->gAudFade);
            AudioFadeInit(pAudioFade, fadeLinear, 10, 0);
            AudioFadeSetState(pAudioFade, AUD_FADE_OUT_START);
        } else {
            for (i = 0; i < data->band_num; i++) {
                ALOGD("%s: Set band[%d] -> %d", __FUNCTION__, i + 1, data->usr_cfg[data->mode * data->band_num + i]);
                HPEQ_setBand_api(data->usr_cfg[data->mode * data->band_num + i], i + 1, data->band_num);
            }
        }
    break;
    case HPEQ_PARAM_EFFECT_CUSTOM_ALL:
        for (int i=0; i<data->data_num; i++) {
            data->usr_cfg[i] = ((signed char *) pValue)[i];
            ALOGD("set eq data %d: %d ",i,data->usr_cfg[i]);
        }
    break;
    case PARAM_POST_EFFECT_FADE_STATE:
        value = *(int32_t *)pValue;
        data->fade_state = (aml_fade_state_type)value;
        ALOGD("[FADE_OUT_IN] %s: Set fade state -> %s", __FUNCTION__, FadeStatusstr[value]);
        break;
    case HPEQ_PARAM_EFFECT_RESET:
        HPEQ_load_ini_file(pContext);
        ALOGD("%s: Reset from default ini", __FUNCTION__);
        break;
    default:
        ALOGE("%s: unknown param %08x", __FUNCTION__, param);
        return -EINVAL;
    }

    return 0;
}

int HPEQ_release(HPEQContext *pContext)
{
    HPEQdata *data = &pContext->gHPEQdata;
    HPEQ_release_api();
    if (data->usr_cfg != NULL) {
        free(data->usr_cfg);
        data->usr_cfg = NULL;
    }
    return 0;
}

//-------------------Effect Control Interface Implementation--------------------------

int HPEQ_process(effect_handle_t self, audio_buffer_t *inBuffer, audio_buffer_t *outBuffer)
{
    HPEQContext * pContext = (HPEQContext *)self;
    if (pContext == NULL) {
        return -EINVAL;
    }

   if (inBuffer == NULL || inBuffer->raw == NULL ||
        outBuffer == NULL || outBuffer->raw == NULL ||
        inBuffer->frameCount != outBuffer->frameCount ||
        inBuffer->frameCount == 0) {
        return -EINVAL;
    }

    int32_t *in  = (int32_t *)inBuffer->raw;
    int32_t *out = (int32_t *)outBuffer->raw;
    HPEQdata *data = &pContext->gHPEQdata;
    if (!data->enable) {
        for (size_t i = 0; i < inBuffer->frameCount; i++) {
            *out++ = *in++;
            *out++ = *in++;
        }
    } else {
        if (pContext->bUseFade) {
            int i;
            AudioFade_t *pAudFade = (AudioFade_t *) & (pContext->gAudFade);
            unsigned int modeValue;
            unsigned int nFrames = (unsigned int)inBuffer->frameCount;

            if (pAudFade->mFadeState != AUD_FADE_IDLE) {
                ALOGI("%s: mFadeState -> %d, nSamples = %u", __FUNCTION__, pAudFade->mFadeState, nFrames);
            }

            // do audio transition
            switch (pAudFade->mFadeState) {
            case AUD_FADE_OUT_START: {
                pAudFade->mTargetVolume = 0;
                pAudFade->mStartVolume = (long long) 1 << 32;
                pAudFade->mCurrentVolume = (long long) 1 << 32;
                pAudFade->mfadeTimeUsed = 0;
                pAudFade->mfadeFramesUsed = 0;
                pAudFade->mfadeTimeTotal = DEFAULT_FADE_OUT_MS;
                pAudFade->muteCounts = 1;
                AudioFadeBuf(pAudFade, in, nFrames);
                pAudFade->mFadeState = AUD_FADE_OUT;
            }
            break;
            case AUD_FADE_OUT: {
                // do fade out process
                if (pAudFade->mCurrentVolume != 0) {
                    AudioFadeBuf(pAudFade, in, nFrames);
                } else {
                    pAudFade->mFadeState = AUD_FADE_MUTE;
                    // do actually setting
                    modeValue = pContext->modeValue;
                    for (i = 0; i < data->band_num; i++) {
                        ALOGD("%s: Set band[%d] -> %d", __FUNCTION__, i + 1, data->usr_cfg[modeValue * data->band_num + i]);
                        HPEQ_setBand_api(data->usr_cfg[modeValue * data->band_num + i], i + 1, data->band_num);
                    }
                    mutePCMBuf(pAudFade, in, nFrames);
                }
            }
            break;
            case AUD_FADE_MUTE: {
                if (pAudFade->muteCounts <= 0) {
                    pAudFade->mFadeState = AUD_FADE_IN;
                    // slowly increase audio volume
                    pAudFade->mTargetVolume = (long long) 1 << 32;
                    pAudFade->mStartVolume = 0;
                    pAudFade->mCurrentVolume = 0;
                    pAudFade->mfadeTimeUsed = 0;
                    pAudFade->mfadeFramesUsed = 0;
                    pAudFade->mfadeTimeTotal = DEFAULT_FADE_IN_MS;
                    mutePCMBuf(pAudFade, in, nFrames);
                } else {
                    mutePCMBuf(pAudFade, in, nFrames);
                    pAudFade->muteCounts--;
                }
            }
            break;
            case AUD_FADE_IN: {
                AudioFadeBuf(pAudFade, in, nFrames);
                if (pAudFade->mCurrentVolume == (long long)1 << 32) {
                    pAudFade->mFadeState = AUD_FADE_IDLE;
                }
            }
            break;
            case AUD_FADE_IDLE:
                // do nothing
                break;
            default:
                break;
            }

#ifdef HPEQ_DEBUG
            if (get_debug_value(AML_DUMP_AUDIOHAL_EFFECT)) {
                aml_dump_audio_bitstreams("/data/vendor/audiohal/hped_audio_in.pcm", in, nFrames * 2 * 4);
            }
#endif

            HPEQ_process_api(in, out, inBuffer->frameCount, data->band_num);

#ifdef HPEQ_DEBUG
            if (get_debug_value(AML_DUMP_AUDIOHAL_EFFECT)) {
                aml_dump_audio_bitstreams("/data/vendor/audiohal/hpeq_audio_out.pcm", out, nFrames * 2 * 4);
            }
#endif

        } else {
            // original processing
            HPEQ_process_api(in, out, inBuffer->frameCount, data->band_num);
        }
    }
    return 0;
}

int dump(HPEQContext *pContext __unused)
{
    return 0;
}

int HPEQ_command(effect_handle_t self, uint32_t cmdCode, uint32_t cmdSize,
        void *pCmdData, uint32_t *replySize, void *pReplyData)
{
    HPEQContext * pContext = (HPEQContext *)self;
    HPEQdata *data = &pContext->gHPEQdata;

    effect_param_t *p;
    int voffset;
    if (pContext == NULL || pContext->state == HPEQ_STATE_UNINITIALIZED) {
        return -EINVAL;
    }

    ALOGD("%s: cmd = %u", __FUNCTION__, cmdCode);
    switch (cmdCode) {
    case EFFECT_CMD_INIT:
        if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int)) {
            return -EINVAL;
        }
        *(int *) pReplyData = HPEQ_init(pContext);
        break;
    case EFFECT_CMD_SET_CONFIG:
        if (pCmdData == NULL || cmdSize != sizeof(effect_config_t) || pReplyData == NULL || replySize == NULL || *replySize != sizeof(int))
            return -EINVAL;
        *(int *) pReplyData = HPEQ_configure(pContext, (effect_config_t *) pCmdData);
        break;
    case EFFECT_CMD_RESET:
        HPEQ_reset(pContext, data->band_num);
        break;
    case EFFECT_CMD_ENABLE:
        if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int)) {
            return -EINVAL;
        }
        if (pContext->state != HPEQ_STATE_INITIALIZED) {
            return -ENOSYS;
        }
        pContext->state = HPEQ_STATE_ACTIVE;
        *(int *)pReplyData = 0;
        break;
    case EFFECT_CMD_DISABLE:
        if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int))
            return -EINVAL;
        if (pContext->state != HPEQ_STATE_ACTIVE)
            return -ENOSYS;
        pContext->state = HPEQ_STATE_INITIALIZED;
        *(int *)pReplyData = 0;
        break;
    case EFFECT_CMD_GET_PARAM:
        if (pCmdData == NULL ||
            cmdSize < (int)(sizeof(effect_param_t) + sizeof(uint32_t)) ||
            pReplyData == NULL || replySize == NULL ||
            (*replySize < (int)(sizeof(effect_param_t) + sizeof(uint32_t) + sizeof(uint32_t)) &&
            *replySize < (int)(sizeof(effect_param_t) + sizeof(uint32_t) + sizeof(HPEQcfg_8bit_s))))
            return -EINVAL;
        p = (effect_param_t *)pCmdData;
        memcpy(pReplyData, pCmdData, sizeof(effect_param_t) + p->psize);
        p = (effect_param_t *)pReplyData;

        voffset = ((p->psize - 1) / sizeof(int32_t) + 1) * sizeof(int32_t);

        p->status = HPEQ_getParameter(pContext, p->data, (size_t  *)&p->vsize, p->data + voffset);
        *replySize = sizeof(effect_param_t) + voffset + p->vsize;
        break;
    case EFFECT_CMD_SET_PARAM:
        if (pCmdData == NULL ||
            cmdSize < (int)(sizeof(effect_param_t) + sizeof(uint32_t) + sizeof(uint32_t))||
            pReplyData == NULL || replySize == NULL || *replySize != sizeof(int32_t)) {
            ALOGE("%s: cmdsize %d effect_param_t size %d", __FUNCTION__, cmdSize, (int)sizeof(effect_param_t));
            return -EINVAL;
        }
        p = (effect_param_t *)pCmdData;
        if (p->psize != sizeof(uint32_t) && p->vsize != sizeof(HPEQcfg_8bit_s)) {
            *(int32_t *)pReplyData = -EINVAL;
            break;
        }
        *(int *)pReplyData = HPEQ_setParameter(pContext, (void *)p->data, p->data + p->psize);
        break;
    case EFFECT_CMD_OFFLOAD:
        *(int *)pReplyData = 0;
        break;
    case EFFECT_CMD_SET_DEVICE:
    case EFFECT_CMD_SET_VOLUME:
    case EFFECT_CMD_SET_AUDIO_MODE:
        break;
    case EFFECT_CMD_DUMP:
        dump(pContext);
        break;
    default:
        ALOGE("%s: invalid command %d", __FUNCTION__, cmdCode);
        return -EINVAL;
    }

    return 0;
}

int HPEQ_getDescriptor(effect_handle_t self, effect_descriptor_t *pDescriptor)
{
    HPEQContext * pContext = (HPEQContext *) self;

    if (pContext == NULL || pDescriptor == NULL) {
        ALOGE("%s: invalid param", __FUNCTION__);
        return -EINVAL;
    }

    *pDescriptor = HPEQDescriptor;

    return 0;
}

//-------------------- Effect Library Interface Implementation------------------------

int HPEQLib_Create(const effect_uuid_t *uuid, int32_t sessionId __unused, int32_t ioId __unused, effect_handle_t *pHandle)
{
    //int ret;

    if (pHandle == NULL || uuid == NULL) {
        return -EINVAL;
    }

    if (memcmp(uuid, &HPEQDescriptor.uuid, sizeof(effect_uuid_t)) != 0) {
        return -EINVAL;
    }

    HPEQContext *pContext = new HPEQContext;
    if (!pContext) {
        ALOGE("%s: alloc HPEQContext failed", __FUNCTION__);
        return -EINVAL;
    }
    memset(pContext, 0, sizeof(HPEQContext));

    if (HPEQ_load_ini_file(pContext) < 0) {
        ALOGE("%s: Load INI File failed, use default param", __FUNCTION__);
        pContext->gHPEQdata.enable = 1;
        pContext->gHPEQdata.mode_num = 6;
        pContext->gHPEQdata.band_num = HPEQ_5_BAND;

        if (pContext->gHPEQdata.usr_cfg == NULL) {
            pContext->gHPEQdata.usr_cfg = (int *)calloc(pContext->gHPEQdata.band_num * pContext->gHPEQdata.mode_num, sizeof(int));
            if (!pContext->gHPEQdata.usr_cfg) {
                ALOGE("%s: default alloc failed", __FUNCTION__);
                return -EINVAL;
            }
        }
        if (pContext->gHPEQdata.band_num == HPEQ_5_BAND) {
            memcpy((void *) pContext->gHPEQdata.usr_cfg, (void *) &default_usr_cfg_5_band,
                pContext->gHPEQdata.band_num * pContext->gHPEQdata.mode_num * sizeof(int));
        }

        /*for (int i = 0; i < pContext->gHPEQdata.band_num * 6; i++) {
            ALOGD("%s: default i: %d , usr cfg: %d  ", __FUNCTION__, i, pContext->gHPEQdata.usr_cfg[i]);
        }*/

    }

    pContext->gHPEQdata.fade_state = PARAM_FADE_STATE_BASE;
    pContext->itfe = &HPEQInterface;
    pContext->state = HPEQ_STATE_UNINITIALIZED;

    *pHandle = (effect_handle_t)pContext;

    pContext->state = HPEQ_STATE_INITIALIZED;

    pContext->bUseFade = 1;
    AudioFadeInit((AudioFade_t *) & (pContext->gAudFade), fadeLinear, 10, 0);
    AudioFadeSetState((AudioFade_t *) & (pContext->gAudFade), AUD_FADE_IDLE);

    ALOGD("%s: %p", __FUNCTION__, pContext);

    return 0;
}

int HPEQLib_Create_3_1(const effect_uuid_t *uuid, int32_t sessionId, int32_t ioId, int32_t deviceId __unused, effect_handle_t *pHandle)
{
    return HPEQLib_Create(uuid, sessionId, ioId, pHandle);
}

int HPEQLib_Release(effect_handle_t handle)
{
    HPEQContext * pContext = (HPEQContext *)handle;

    if (pContext == NULL) {
        return -EINVAL;
    }

    HPEQ_release(pContext);
    pContext->state = HPEQ_STATE_UNINITIALIZED;
    delete pContext;

    return 0;
}

int HPEQLib_GetDescriptor(const effect_uuid_t *uuid, effect_descriptor_t *pDescriptor)
{
    if (pDescriptor == NULL || uuid == NULL) {
        ALOGE("%s: called with NULL pointer", __FUNCTION__);
        return -EINVAL;
    }

    if (memcmp(uuid, &HPEQDescriptor.uuid, sizeof(effect_uuid_t)) == 0) {
        *pDescriptor = HPEQDescriptor;
        return 0;
    }

    return  -EINVAL;
}

// effect_handle_t interface implementation for HPEQ effect
const struct effect_interface_s HPEQInterface = {
        HPEQ_process,
        HPEQ_command,
        HPEQ_getDescriptor,
        NULL,
};

audio_effect_library_t AUDIO_EFFECT_LIBRARY_INFO_SYM = {
    .tag = AUDIO_EFFECT_LIBRARY_TAG,
    .version = EFFECT_LIBRARY_API_VERSION_3_1,
    .name = "Hpeq",
    .implementor = "Amlogic",
    .create_effect = HPEQLib_Create,
    .create_effect_3_1 = HPEQLib_Create_3_1,
    .release_effect = HPEQLib_Release,
    .get_descriptor = HPEQLib_GetDescriptor,
};

}; // extern "C"
