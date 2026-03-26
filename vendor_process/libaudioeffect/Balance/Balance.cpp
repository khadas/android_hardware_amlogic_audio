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

#include <cstdint>
#define LOG_TAG "Balance_Effect"
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <utils/Log.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <hardware/audio_effect.h>
#include <system/audio.h>
#include <cutils/properties.h>
#include <stdio.h>
#include <unistd.h>

#include "IniParser.h"
#include "Balance.h"
#include "../../include/aml_effect_param.h"
#include "AmlEffectIniUtils.h"

extern "C" {

// effect_handle_t interface implementation for Balance effect
extern const struct effect_interface_s BalanceInterface;

//Balance effect TYPE: 7cb34dc0-242e-11e6-bb63-0002a5d5c51b
//Balance effect UUID: 6f33b3a0-578e-11e5-892f-0002a5d5c51b
const effect_descriptor_t BalanceDescriptor = {
        {0x7cb34dc0, 0x242e, 0x11e6, 0xbb63, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}, // type
        {0x6f33b3a0, 0x578e, 0x11e5, 0x892f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}, // uuid
        EFFECT_CONTROL_API_VERSION,
        EFFECT_FLAG_TYPE_POST_PROC | EFFECT_FLAG_DEVICE_IND | EFFECT_FLAG_NO_PROCESS | EFFECT_FLAG_OFFLOAD_SUPPORTED,
        BALANCE_CUP_LOAD_ARM9E,
        BALANCE_MEM_USAGE,
        "Balance",
        "Amlogic",
};

enum balance_state_e {
    BALANCE_STATE_UNINITIALIZED,
    BALANCE_STATE_INITIALIZED,
    BALANCE_STATE_ACTIVE,
};

typedef struct Balancecfg_s {
    int32_t num;
    float   *level;
} Balancecfg;

typedef struct Balancedata_s {
    Balancecfg  usr_cfg;
    int32_t     enable;
    int32_t     index;
    float       RampVolumeL;
    float       RampVolumeR;
    int32_t     index_default;
    int32_t     fade_state;
} Balancedata;

typedef struct BalanceContext_s{
    const struct effect_interface_s *itfe;
    effect_config_t                 config;
    balance_state_e                 state;
    Balancedata                     gBalancedata;
    audio_channel_mask_t            channelMask;
    bool                            isChannelConfigUpdate;
    pthread_mutex_t                 lock;
} BalanceContext;

#define LSR (1)
/*Absolute min volume in dB (can be represented in single precision normal float value)*/
float default_level[] = {
    -50.0, -48.0, -46.0, -44.0, -42.0,  /*0-4*/
    -40.0, -38.0, -36.0, -34.0, -32.0,  /*5-9*/
    -30.0, -28.0, -26.0, -24.0, -22.0,  /*10-14*/
    -20.0, -18.0, -16.0, -14.0, -12.0,  /*15-19*/
    -10.0, -8.0,  -6.0,  -4.0,  -2.0,   /*20-24*/
    0.0,                                /*25*/
    -2.0,  -4.0,  -6.0,  -8.0,  -10.0,  /*26-30*/
    -12.0, -14.0, -16.0, -18.0, -20.0,  /*31-35*/
    -22.0, -24.0, -26.0, -28.0, -30.0,  /*36-40*/
    -32.0, -34.0, -36.0, -38.0, -40.0,  /*41-45*/
    -42.0, -44.0, -46.0, -48.0, -50.0   /*46-50*/
};

const char *BalanceStatusstr[] = {"Disable", "Enable"};

float db_to_ampl(float decibels)
{
    /*exp( dB * ln(10) / 20 )*/
    return exp( decibels * 0.115129f);
}

int16_t clamp16(int32_t sample)
{
    if ((sample >> 15) ^ (sample >> 31))
        sample = 0x7FFF ^ (sample >> 31);
    return sample;
}

static inline int32_t clamp32(int64_t sample)
{
    if ((sample>>31) ^ (sample>>63))
        sample = 0x7fffffff ^ (sample>>63);
    return sample;
}

int Balance_get_ini_file(char *ini_name, int size)
{
    int result = -1;
    result = get_ini_value_from_model_file(ini_name, size, "AMLOGIC_AUDIO_EFFECT_INI_PATH");
    return result;
}

int32_t Balance_parse_level(BalanceContext *pContext, int32_t num, const char *buffer)
{
    int32_t i;
    char *Rch = (char *)buffer;
    Balancedata *data = &pContext->gBalancedata;

    if (data->usr_cfg.level == NULL) {
        data->usr_cfg.level = (float *)calloc(num, sizeof(float));
        if (!data->usr_cfg.level) {
            ALOGE("%s: alloc failed", __FUNCTION__);
            return -EINVAL;
        }
    }

    for (i = 0; i < num; i++) {
        if (i == 0)
            Rch = strtok(Rch, ",");
        else
            Rch = strtok(NULL, ",");
        if (Rch == NULL) {
            ALOGE("%s: Level Parse failed", __FUNCTION__);
            return -1;
        }
        data->usr_cfg.level[i] = db_to_ampl(atof(Rch));
        //ALOGD("%s: Level[%d] = %s -> %f", __FUNCTION__, i, Rch, data->usr_cfg.level[i]);
    }

    return 0;
}

static int32_t get_channel_index(uint32_t mask, uint32_t target)
{
    if (!(mask & target))
        return -1;

    int32_t index = 0;
    for (int32_t bit = 0; bit < 32; bit++) {
        uint32_t b = 1u << bit;
        if (mask & b) {
            if (b == target)
                return index;
            index++;
        }
    }
    return -1;
}

int32_t Balance_load_ini_file(BalanceContext *pContext)
{
    int32_t result = -1;
    char ini_name[100] = {0};
    const char *ini_value = NULL;
    Balancedata *data = &pContext->gBalancedata;
    IniParser* pIniParser = NULL;

    if (Balance_get_ini_file(ini_name, sizeof(ini_name)) < 0)
        goto error;

    pIniParser = new IniParser();
    if (pIniParser->parse((const char *)ini_name) < 0) {
        ALOGD("%s: %s load failed", __FUNCTION__, ini_name);
        goto error;
    }
    ini_value = pIniParser->GetString("Balance", "balance_enable", "1");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: enable -> %s", __FUNCTION__, ini_value);
    data->enable = atoi(ini_value);

    ini_value = pIniParser->GetString("Balance", "balance_num", "51");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: num -> %s", __FUNCTION__, ini_value);
    data->usr_cfg.num = atoi(ini_value);

    // level parse
    ini_value = pIniParser->GetString("Balance", "balance_level", "NULL");
    if (ini_value == NULL)
        goto error;
    ALOGD("%s: level -> %s", __FUNCTION__, ini_value);
    result = Balance_parse_level(pContext, data->usr_cfg.num, ini_value);
    if (result < 0)
        goto error;

    ini_value = pIniParser->GetString("Balance", "balance_index_default", "0");
    if (result < 0)
        goto error;
    ALOGD("%s: index_default -> %s", __FUNCTION__, ini_value);
    data->index_default = atoi(ini_value);

    result = 0;
error:
    ALOGD("%s: %s", __FUNCTION__, result == 0 ? "successful" : "failed");
    delete pIniParser;
    pIniParser = NULL;
    return result;
}

int32_t Balance_init(BalanceContext *pContext)
{
    Balancedata *data = &pContext->gBalancedata;
    int32_t num = data->usr_cfg.num;

    pContext->channelMask = AUDIO_CHANNEL_OUT_STEREO;
    pContext->config.inputCfg.accessMode = EFFECT_BUFFER_ACCESS_READ;
    pContext->config.inputCfg.channels = pContext->channelMask;
    pContext->config.inputCfg.format = AUDIO_FORMAT_PCM_32_BIT;
    pContext->config.inputCfg.samplingRate = 48000;
    pContext->config.inputCfg.bufferProvider.getBuffer = NULL;
    pContext->config.inputCfg.bufferProvider.releaseBuffer = NULL;
    pContext->config.inputCfg.bufferProvider.cookie = NULL;
    pContext->config.inputCfg.mask = EFFECT_CONFIG_ALL;
    pContext->config.outputCfg.accessMode = EFFECT_BUFFER_ACCESS_ACCUMULATE;
    pContext->config.outputCfg.channels = pContext->channelMask;
    pContext->config.outputCfg.format = AUDIO_FORMAT_PCM_32_BIT;
    pContext->config.outputCfg.samplingRate = 48000;
    pContext->config.outputCfg.bufferProvider.getBuffer = NULL;
    pContext->config.outputCfg.bufferProvider.releaseBuffer = NULL;
    pContext->config.outputCfg.bufferProvider.cookie = NULL;
    pContext->config.outputCfg.mask = EFFECT_CONFIG_ALL;

    data->index = (num>>LSR);
    data->RampVolumeL = 1.0;
    data->RampVolumeR = 1.0;
    pthread_mutex_init(&pContext->lock, NULL);

    ALOGD("%s: successful", __FUNCTION__);

    return 0;
}

int32_t Balance_reset(BalanceContext *pContext __unused)
{
    return 0;
}

int32_t Balance_configure(BalanceContext *pContext, effect_config_t *pConfig)
{
    if (pConfig->inputCfg.samplingRate != pConfig->outputCfg.samplingRate)
        return -EINVAL;
    if (pConfig->inputCfg.channels != pConfig->outputCfg.channels)
        return -EINVAL;
    if (pConfig->inputCfg.format != pConfig->outputCfg.format)
        return -EINVAL;
    int32_t processChannelCount = audio_channel_count_from_out_mask(pConfig->inputCfg.channels);
    if (processChannelCount <= 0) {
        ALOGW("%s: unsupported channel mask 0x%x", __FUNCTION__, pConfig->inputCfg.channels);
        return -EINVAL;
    }
    if (pConfig->outputCfg.accessMode != EFFECT_BUFFER_ACCESS_WRITE &&
            pConfig->outputCfg.accessMode != EFFECT_BUFFER_ACCESS_ACCUMULATE)
        return -EINVAL;
    if (pConfig->inputCfg.format != AUDIO_FORMAT_PCM_32_BIT) {
        ALOGW("%s: format in = 0x%x format out = 0x%x", __FUNCTION__, pConfig->inputCfg.format, pConfig->outputCfg.format);
        pConfig->inputCfg.format = pConfig->outputCfg.format = AUDIO_FORMAT_PCM_32_BIT;
    }

    memcpy(&pContext->config, pConfig, sizeof(effect_config_t));

    return 0;
}

int32_t Balance_getParameter(BalanceContext *pContext, void *pParam, size_t *pValueSize, void *pValue)
{
    int32_t param = *(int32_t *)pParam;
    int32_t value;
    float scale;
    Balancedata *data = &pContext->gBalancedata;

    switch (param) {
    case BALANCE_PARAM_LEVEL:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->index;
        scale = data->usr_cfg.level[value];
        *(int32_t *) pValue = value << LSR;
        ALOGD("%s: Get Balance Gain %d -> %f", __FUNCTION__, value, scale);
        break;
    case BALANCE_PARAM_INDEX_DEFAULT:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->index_default;
        *(int32_t *) pValue = value;
        ALOGD("%s: Get Balance index_default %d -> %f", __FUNCTION__, value);
        break;
    case BALANCE_PARAM_ENABLE:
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
        ALOGD("%s: Get status -> %s", __FUNCTION__, BalanceStatusstr[value]);
        break;
    case BALANCE_PARAM_LEVEL_NUM:
        if (*pValueSize < sizeof(int32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        }
        value = data->usr_cfg.num;
        *(int32_t *) pValue = value;
        break;
    case BALANCE_PARAM_INDEX:
        float *pTmp;
        pTmp = (float *)pValue;
        for (int32_t i = 0; i < data->usr_cfg.num ; i++) {
            *pTmp++ = data->usr_cfg.level[i];
            //ALOGE(" Level[%f]",data->usr_cfg.level[i]);
         }
        break;
    case PARAM_POST_EFFECT_IN_CHANNEL_MASK:
    case PARAM_POST_EFFECT_OUT_CHANNEL_MASK:
        if (*pValueSize != sizeof(uint32_t)) {
            *pValueSize = 0;
            return -EINVAL;
        } else {
            *(uint32_t *)pValue = pContext->channelMask;
            ALOGD("%s: Get channelMask 0x%x", __FUNCTION__, pContext->channelMask);
        }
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

int32_t Balance_setParameter(BalanceContext *pContext, void *pParam, void *pValue)
{
    int32_t param = *(int32_t *)pParam;
    int32_t value;
    uint32_t mask;
    Balancedata *data = &pContext->gBalancedata;

    pthread_mutex_lock(&pContext->lock);
    switch (param) {
    case BALANCE_PARAM_LEVEL:
        value = (*(int32_t *)pValue >> LSR);
        if (value >= data->usr_cfg.num)
            value = data->usr_cfg.num -1;
        else if (value < 0)
            value = 0;
        data->index = value;
        ALOGD("%s: Set Balance Gain %d -> %f", __FUNCTION__, value, data->usr_cfg.level[value]);
        break;
    case BALANCE_PARAM_ENABLE:
    case PARAM_POST_EFFECT_ENABLE:
        value = *(int32_t *)pValue;
        data->enable = value;
        if (param == PARAM_POST_EFFECT_ENABLE) {
            ALOGD("[FADE_OUT_IN] %s: Set fade state %s -> %s", __FUNCTION__,
                        FadeStatusstr[data->fade_state],
                        FadeStatusstr[PARAM_FADE_STATE_BASE]);
            data->fade_state = PARAM_FADE_STATE_BASE;
        }
        ALOGD("%s: Set status -> %s", __FUNCTION__, BalanceStatusstr[value]);
        break;
    case PARAM_POST_EFFECT_IN_CHANNEL_MASK:
    case PARAM_POST_EFFECT_OUT_CHANNEL_MASK:
        mask = *(uint32_t *)pValue;
        if (pContext->channelMask != (audio_channel_mask_t)mask) {
            pContext->channelMask = (audio_channel_mask_t)mask;
            pContext->isChannelConfigUpdate = true;
            ALOGD("%s: update Balance channelMask 0x%x", __FUNCTION__, pContext->channelMask);
        }
        break;
    case PARAM_POST_EFFECT_FADE_STATE:
        value = *(int32_t *)pValue;
        ALOGD("[FADE_OUT_IN] %s: Set fade state -> %s", __FUNCTION__, FadeStatusstr[value]);
        data->fade_state = (aml_fade_state_type)value;
        break;
    default:
        ALOGE("%s: unknown param %08x", __FUNCTION__, param);
        pthread_mutex_unlock(&pContext->lock);
        return -EINVAL;
    }
    pthread_mutex_unlock(&pContext->lock);

    return 0;
}

int32_t Balance_release(BalanceContext *pContext)
{
    Balancedata *data = &pContext->gBalancedata;

    if (data->usr_cfg.level != NULL) {
        free(data->usr_cfg.level);
        data->usr_cfg.level = NULL;
    }

    return 0;
}

//-------------------Effect Control Interface Implementation--------------------------
int32_t Balance_process(effect_handle_t self, audio_buffer_t *inBuffer, audio_buffer_t *outBuffer)
{
    BalanceContext * pContext = (BalanceContext *)self;
    if (pContext == NULL)
        return -EINVAL;

    if (inBuffer == NULL || inBuffer->raw == NULL ||
        outBuffer == NULL || outBuffer->raw == NULL ||
        inBuffer->frameCount != outBuffer->frameCount ||
        inBuffer->frameCount == 0)
        return -EINVAL;

    pthread_mutex_lock(&pContext->lock);
    if (pContext->isChannelConfigUpdate) {
        ALOGD("Balance_process() isChannelConfigUpdate true, update channelMask channels 0x%x", pContext->channelMask);
        pContext->isChannelConfigUpdate = false;
    }

    int32_t *in  = (int32_t *)inBuffer->raw;
    int32_t *out = (int32_t *)outBuffer->raw;
    Balancedata *data = &pContext->gBalancedata;
    int32_t val = data->index;
    uint32_t mask = pContext->channelMask;
    uint32_t processChannelCount = audio_channel_count_from_out_mask((audio_channel_mask_t)mask);

    if (processChannelCount <= 0) {
        pthread_mutex_unlock(&pContext->lock);
        return -EINVAL;
    }

    int32_t leftIdx[8];
    int32_t rightIdx[8];
    int32_t pairCount = 0;

    int32_t l, r;

    l = get_channel_index(mask, AUDIO_CHANNEL_OUT_FRONT_LEFT);
    r = get_channel_index(mask, AUDIO_CHANNEL_OUT_FRONT_RIGHT);
    if (l >= 0 && r >= 0) {
        leftIdx[pairCount] = l;
        rightIdx[pairCount] = r;
        pairCount++;
    }

    l = get_channel_index(mask, AUDIO_CHANNEL_OUT_BACK_LEFT);
    r = get_channel_index(mask, AUDIO_CHANNEL_OUT_BACK_RIGHT);
    if (l >= 0 && r >= 0 && pairCount < (int32_t)(sizeof(leftIdx)/sizeof(leftIdx[0]))) {
        leftIdx[pairCount] = l;
        rightIdx[pairCount] = r;
        pairCount++;
    }

    l = get_channel_index(mask, AUDIO_CHANNEL_OUT_SIDE_LEFT);
    r = get_channel_index(mask, AUDIO_CHANNEL_OUT_SIDE_RIGHT);
    if (l >= 0 && r >= 0 && pairCount < (int32_t)(sizeof(leftIdx)/sizeof(leftIdx[0]))) {
        leftIdx[pairCount] = l;
        rightIdx[pairCount] = r;
        pairCount++;
    }

    l = get_channel_index(mask, AUDIO_CHANNEL_OUT_TOP_FRONT_LEFT);
    r = get_channel_index(mask, AUDIO_CHANNEL_OUT_TOP_FRONT_RIGHT);
    if (l >= 0 && r >= 0 && pairCount < (int32_t)(sizeof(leftIdx)/sizeof(leftIdx[0]))) {
        leftIdx[pairCount] = l;
        rightIdx[pairCount] = r;
        pairCount++;
    }

    l = get_channel_index(mask, AUDIO_CHANNEL_OUT_TOP_BACK_LEFT);
    r = get_channel_index(mask, AUDIO_CHANNEL_OUT_TOP_BACK_RIGHT);
    if (l >= 0 && r >= 0 && pairCount < (int32_t)(sizeof(leftIdx)/sizeof(leftIdx[0]))) {
        leftIdx[pairCount] = l;
        rightIdx[pairCount] = r;
        pairCount++;
    }

    int32_t mid = (data->usr_cfg.num >> LSR);
    if (!data->enable || pairCount == 0 || val < 0 || val >= data->usr_cfg.num) {
        for (size_t f = 0; f < inBuffer->frameCount; f++) {
            size_t base = f * processChannelCount;
            for (int32_t ch = 0; ch < processChannelCount; ch++) {
                out[base + ch] = in[base + ch];
            }
        }
    } else {
        float targetL = 1.0f;
        float targetR = 1.0f;

        if (val < mid) {
            targetR = data->usr_cfg.level[val];
            targetL = 1.0f;
        } else if (val > mid) {
            targetL = data->usr_cfg.level[val];
            targetR = 1.0f;
        } else {
            targetL = 1.0f;
            targetR = 1.0f;
        }

        float startL = data->RampVolumeL;
        float startR = data->RampVolumeR;

        size_t frames = inBuffer->frameCount;
        float stepL = (frames > 0) ? (targetL - startL) / (float)frames : 0.0f;
        float stepR = (frames > 0) ? (targetR - startR) / (float)frames : 0.0f;

        for (size_t f = 0; f < frames; f++) {
            size_t base = f * processChannelCount;
            for (int32_t ch = 0; ch < processChannelCount; ch++) {
                out[base + ch] = in[base + ch];
            }

            float gainL = (stepL == 0.0f) ? targetL : (startL + stepL * (float)f);
            float gainR = (stepR == 0.0f) ? targetR : (startR + stepR * (float)f);

            if (gainL != 1.0f) {
                for (int32_t p = 0; p < pairCount; p++) {
                    int32_t lidx = base + leftIdx[p];
                    out[lidx] = clamp32((int64_t)((int64_t)in[lidx] * gainL));
                }
            }

            if (gainR != 1.0f) {
                for (int32_t p = 0; p < pairCount; p++) {
                    int32_t ridx = base + rightIdx[p];
                    out[ridx] = clamp32((int64_t)((int64_t)in[ridx] * gainR));
                }
            }
        }

        data->RampVolumeL = targetL;
        data->RampVolumeR = targetR;
    }

    pthread_mutex_unlock(&pContext->lock);
    return 0;
}

int32_t dump(BalanceContext *pContext __unused)
{
    return 0;
}

int32_t Balance_command(effect_handle_t self, uint32_t cmdCode, uint32_t cmdSize,
        void *pCmdData, uint32_t *replySize, void *pReplyData)
{
    BalanceContext * pContext = (BalanceContext *)self;
    effect_param_t *p;
    int32_t voffset;

    if (pContext == NULL || pContext->state == BALANCE_STATE_UNINITIALIZED)
        return -EINVAL;

    ALOGD("%s: cmd = %u", __FUNCTION__, cmdCode);
    switch (cmdCode) {
    case EFFECT_CMD_INIT:
        if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int32_t))
            return -EINVAL;
        *(int32_t *) pReplyData = Balance_init(pContext);
        break;
    case EFFECT_CMD_SET_CONFIG:
        if (pCmdData == NULL || cmdSize != sizeof(effect_config_t) || pReplyData == NULL || replySize == NULL || *replySize != sizeof(int32_t))
            return -EINVAL;
        *(int32_t *) pReplyData = Balance_configure(pContext,(effect_config_t *) pCmdData);
        break;
    case EFFECT_CMD_RESET:
        Balance_reset(pContext);
        break;
    case EFFECT_CMD_ENABLE:
        if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int32_t))
            return -EINVAL;
        if (pContext->state != BALANCE_STATE_INITIALIZED)
            return -ENOSYS;
        pContext->state = BALANCE_STATE_ACTIVE;
        *(int32_t *)pReplyData = 0;
        break;
    case EFFECT_CMD_DISABLE:
        if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int32_t))
            return -EINVAL;
        if (pContext->state != BALANCE_STATE_ACTIVE)
            return -ENOSYS;
        pContext->state = BALANCE_STATE_INITIALIZED;
        *(int32_t *)pReplyData = 0;
        break;
    case EFFECT_CMD_GET_PARAM:
        if (pCmdData == NULL || pReplyData == NULL || replySize == NULL)
            return -EINVAL;
        p = (effect_param_t *)pCmdData;
        memcpy(pReplyData, pCmdData, sizeof(effect_param_t) + p->psize);
        p = (effect_param_t *)pReplyData;
        voffset = ((p->psize - 1) / sizeof(int32_t) + 1) * sizeof(int32_t);
        p->status = Balance_getParameter(pContext, p->data, (size_t  *)&p->vsize, p->data + voffset);
        *replySize = sizeof(effect_param_t) + voffset + p->vsize;
        break;
    case EFFECT_CMD_SET_PARAM:
        if (pCmdData == NULL || pReplyData == NULL || replySize == NULL) {
            ALOGW("%s() Warning, cmdSize:%d replySize:%d", __func__, cmdSize, *replySize);
            return -EINVAL;
        }
        p = (effect_param_t *)pCmdData;
        *(int32_t *)pReplyData = Balance_setParameter(pContext, (void *)p->data, p->data + p->psize);
        break;
    case EFFECT_CMD_OFFLOAD:
        *(int32_t *)pReplyData = 0;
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

int32_t Balance_getDescriptor(effect_handle_t self, effect_descriptor_t *pDescriptor)
{
    BalanceContext * pContext = (BalanceContext *) self;

    if (pContext == NULL || pDescriptor == NULL) {
        ALOGE("%s: invalid param", __FUNCTION__);
        return -EINVAL;
    }

    *pDescriptor = BalanceDescriptor;

    return 0;
}

//-------------------- Effect Library Interface Implementation------------------------

int32_t BalanceLib_Create(const effect_uuid_t *uuid, int32_t sessionId __unused, int32_t ioId __unused, effect_handle_t *pHandle)
{
    int32_t i;
    ALOGD("+++%s()", __func__);
    if (pHandle == NULL || uuid == NULL) {
        ALOGE("%s: Invalid! pHandle or uuid is null", __FUNCTION__);
        return -EINVAL;
    }

    if (memcmp(uuid, &BalanceDescriptor.uuid, sizeof(effect_uuid_t)) != 0) {
        ALOGE("%s: UUID not match!", __FUNCTION__);
        return -EINVAL;
    }

    BalanceContext *pContext = new BalanceContext;
    if (!pContext) {
        ALOGE("%s: alloc BalanceContext failed", __FUNCTION__);
        return -EINVAL;
    }
    memset(pContext, 0, sizeof(BalanceContext));
    if (Balance_load_ini_file(pContext) < 0) {
        ALOGE("%s: Load INI File failed, use default param", __FUNCTION__);
        pContext->gBalancedata.enable = 1;
        pContext->gBalancedata.usr_cfg.num = sizeof(default_level)/sizeof(float);
        pContext->gBalancedata.usr_cfg.level = (float *)calloc(pContext->gBalancedata.usr_cfg.num, sizeof(float));
        if (!pContext->gBalancedata.usr_cfg.level) {
            ALOGE("%s: alloc failed", __FUNCTION__);
            delete pContext;
            return -EINVAL;
        }
        for (i = 0; i < pContext->gBalancedata.usr_cfg.num; i++)
            pContext->gBalancedata.usr_cfg.level[i] = db_to_ampl(default_level[i]);
    }

    pContext->itfe = &BalanceInterface;
    pContext->state = BALANCE_STATE_UNINITIALIZED;

    *pHandle = (effect_handle_t)pContext;

    pContext->state = BALANCE_STATE_INITIALIZED;

    ALOGD("---%s: %p", __FUNCTION__, pContext);

    return 0;
}

int32_t BalanceLib_Create_3_1(const effect_uuid_t *uuid, int32_t sessionId, int32_t ioId, int32_t deviceId __unused, effect_handle_t *pHandle)
{
    return BalanceLib_Create(uuid, sessionId, ioId, pHandle);
}

int32_t BalanceLib_Release(effect_handle_t handle)
{
    BalanceContext * pContext = (BalanceContext *)handle;

    if (pContext == NULL)
        return -EINVAL;

    Balance_release(pContext);
    pContext->state = BALANCE_STATE_UNINITIALIZED;
    delete pContext;

    return 0;
}

int32_t BalanceLib_GetDescriptor(const effect_uuid_t *uuid, effect_descriptor_t *pDescriptor)
{
    if (pDescriptor == NULL || uuid == NULL) {
        ALOGE("%s: called with NULL pointer", __FUNCTION__);
        return -EINVAL;
    }

    if (memcmp(uuid, &BalanceDescriptor.uuid, sizeof(effect_uuid_t)) == 0) {
        *pDescriptor = BalanceDescriptor;
        return 0;
    }

    return  -EINVAL;
}

// effect_handle_t interface implementation for Balance effect
const struct effect_interface_s BalanceInterface = {
        Balance_process,
        Balance_command,
        Balance_getDescriptor,
        NULL,
};

audio_effect_library_t AUDIO_EFFECT_LIBRARY_INFO_SYM = {
    .tag = AUDIO_EFFECT_LIBRARY_TAG,
    .version = EFFECT_LIBRARY_API_VERSION_3_1,
    .name = "Balance",
    .implementor = "Amlogic",
    .create_effect = BalanceLib_Create,
    .release_effect = BalanceLib_Release,
    .get_descriptor = BalanceLib_GetDescriptor,
    .create_effect_3_1 = BalanceLib_Create_3_1,
};

}; // extern "C"
