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
 *      This file implements a DBX_TV effect.
 *
 */

#include "system/audio_effect.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#define LOG_TAG "DBX_Effect"
// #define LOG_NDEBUG 0

#include "dbx2.h"

#include <assert.h>
#include <cutils/log.h>
#include <cutils/properties.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <hardware/audio_effect.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <inttypes.h>

#include "ARM32DBXEffect.h"
#include "IniParser.h"
#include "../../../include/aml_effect_param.h"

extern "C" {
#define BUFFSIZE (1024)

#if defined(__LP64__)
#define LIBDBX_PATH_A "/vendor/lib64/soundfx/libTotalSonicsAmlogic.so"
#else
#define LIBDBX_PATH_A "/vendor/lib/soundfx/libTotalSonicsAmlogic.so"
#endif

#define MODEL_SUM_DEFAULT_PATH "/mnt/vendor/odm_ext/etc/tvconfig/model/model_sum.ini"
#define AUDIO_EFFECT_DEFAULT_PATH "/mnt/vendor/odm_ext/etc/tvconfig/audio/AUDIO_EFFECT.ini"

U64 Password = 0x0000E8519E470302;  // 0x0000E8519E4C5DB8; //0x000090E4689E3F3F; //0x0000E8519E7B325D;
                                    // //0x0000BC6BFF87D1E1;//0x0000BC6BFF87CB55;
#define MAX_DBX_PROCESS_FRAME 512
#define AUDIO_CHANNEL 2
#define DBX_PROCESS_BUF_SIZE MAX_DBX_PROCESS_FRAME *AUDIO_CHANNEL * sizeof(int32_t)
#define DBX_TOTAL_IMMERSION_INDEX 124
#define CHAN_LR 0
#define CHAN_SUB 1

const char *DBXStatusstr[] = {"Disable", "Enable"};
U64 licensedMACs[4] = {
    0x3B8BA4E07E2DCC6A, 0x0000000100000004, 0x00002CCF674FB000, 0x00002CCF674FB100,
};

// effect_handle_t interface implementation for DBX effectextern
extern const struct effect_interface_s DBXInterface;

// DBXTV effect TYPE: a41cedc0-578e-11e5-9cb0-0002a5d5c51b
// DBXTV effect UUID: 07210842-7432-4624-8b97-35ac8782efa3

const effect_descriptor_t DBXDescriptor = {
    {0xa41cedc0, 0x578e, 0x11e5, 0x9cb0, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}},  // type
    {0x07210842, 0x7432, 0x4624, 0x8b97, {0x35, 0xac, 0x87, 0x82, 0xef, 0xa3}},  // uuid
    EFFECT_CONTROL_API_VERSION,
    EFFECT_FLAG_TYPE_POST_PROC | EFFECT_FLAG_DEVICE_IND | EFFECT_FLAG_NO_PROCESS | EFFECT_FLAG_OFFLOAD_SUPPORTED,
    DBX_CUP_LOAD_ARM9E,
    DBX_MEM_USAGE,
    "DBX",
    "THAT Corporation",
};

enum DBX_state_e {
    DBX_STATE_UNINITIALIZED,
    DBX_STATE_INITIALIZED,
    DBX_STATE_ACTIVE,
};

typedef void *(*AML_DBXEffectCreate)(void);
typedef U64 (*AML_DBXInitialize)(void *);
typedef void (*AML_DBXReset)(void *);
typedef void (*AML_DBXEffectDestroy)(void *);
typedef void (*AML_DBXEffectSetProfile)(void *, I32, I32, I32);
typedef U32 (*AML_DBXEffectProcess32)(void *, I32 *, I32 *, I32 *, U32);
typedef int (*AML_DBXEffectTune)(char *);
typedef char *(*AML_DBXVersion)(void);
typedef U32 (*AML_DBXReadParam)(void *, U32, U32);
typedef U32 (*AML_DBXReadCoeff)(void *, U32, U32);
typedef void (*AML_DBXWriteParam)(void *, U32, I32, U32);
typedef void (*AML_DBXWriteCoeff)(void *, U32, I32, U32);
typedef void (*AML_DBXWriteVCF)(void *, I32, I32);
typedef void (*AML_DBXWriteSWKey)(void *, U64);
typedef void (*AML_DBXWritePreset)(void *, U32, U32, U32, U32, I32, U32);
typedef void (*AML_DBXMute)(void *);
typedef U32 (*AML_DBXVerifyMAC)(void *, U64 *);
typedef U32 (*AML_DBXReadPreset)(void *, U32, U32, U32, U32, U32);

typedef struct DBXapi_s {
    AML_DBXEffectCreate pDBXCreate;
    AML_DBXInitialize pDBXInit;
    AML_DBXReset pDBXReset;
    AML_DBXEffectDestroy pDBXDestroy;
    AML_DBXEffectSetProfile pDBXProfile;
    AML_DBXEffectProcess32 pDBXProcess;
    AML_DBXEffectTune pDBXTune;
    AML_DBXVersion pDBXVersion;
    AML_DBXReadParam pDBXReadParam;
    AML_DBXReadCoeff pDBXReadCoeff;
    AML_DBXWriteParam pDBXWriteParam;
    AML_DBXWriteCoeff pDBXWriteCoeff;
    AML_DBXWriteVCF pDBXWriteVCF;
    AML_DBXWriteSWKey pDBXWriteSWKey;
    AML_DBXMute pDBXMute;
    AML_DBXVerifyMAC pDBXVerifyMAC;
    AML_DBXWritePreset pDBXWritePreset;
    AML_DBXReadPreset pDBXReadPreset;
} DBxapi;

typedef enum {
    DBX_ENABLE = 0,
    DBX_MODE,
    DBX_PARAM,
    DBX_COEFF,
    DBX_VCF,
    DBX_MUTE,
    DBX_VERSION,
    DBX_IMMERSION,
    DBX_PRESET,
} DBXparams;

static const char *DBXparams_str[] = {
    "DBX_ENABLE",
    "DBX_MODE",
    "DBX_PARAM",
    "DBX_COEFF",
    "DBX_VCF",
    "DBX_MUTE",
    "DBX_VERSION",
    "DBX_IMMERSION",
    "DBX_PRESET",
};

static const char *effect_command_str[] = {
   "EFFECT_CMD_INIT",
   "EFFECT_CMD_SET_CONFIG",
   "EFFECT_CMD_RESET",
   "EFFECT_CMD_ENABLE",
   "EFFECT_CMD_DISABLE",
   "EFFECT_CMD_SET_PARAM",
   "EFFECT_CMD_SET_PARAM_DEFERRED",
   "EFFECT_CMD_SET_PARAM_COMMIT",
   "EFFECT_CMD_GET_PARAM",
   "EFFECT_CMD_SET_DEVICE",
   "EFFECT_CMD_SET_VOLUME",
   "EFFECT_CMD_SET_AUDIO_MODE",
   "EFFECT_CMD_SET_CONFIG_REVERSE",
   "EFFECT_CMD_SET_INPUT_DEVICE",
   "EFFECT_CMD_GET_CONFIG",
   "EFFECT_CMD_GET_CONFIG_REVERSE",
   "EFFECT_CMD_GET_FEATURE_SUPPORTED_CONFIGS",
   "EFFECT_CMD_GET_FEATURE_CONFIG",
   "EFFECT_CMD_SET_FEATURE_CONFIG",
   "EFFECT_CMD_SET_AUDIO_SOURCE",
   "EFFECT_CMD_OFFLOAD",
   "EFFECT_CMD_DUMP",
   "EFFECT_CMD_FIRST_PROPRIETARY",
};

typedef struct DBXmode_s {
    int32_t son_mode;
    int32_t vol_mode;
    int32_t sur_mode;
} DBXmode;

typedef struct DBXdata_s {
    int enable;
    DBXmode mode;
    int32_t fade_state;                // fade state for fade-in/fade-out
} DBXdata;

typedef struct DBXContext_s {
    const struct effect_interface_s *itfe;
    effect_config_t config;
    DBX_state_e state;
    void *gDBXLibHandler;
    DBxapi gDBXapi;
    DBXdata gDBXdata;
    int32_t *DBX_process_inBuffer;
    int32_t *DBX_process_outBuffer;
    void *pdbx_decinfo;  // DBX handle
} DBXContext;

int DBX_get_model_name(char *model_name, int size) {
    int ret = -1;
    char node[PROPERTY_VALUE_MAX];

    ret = property_get("vendor.tv.model_name", node, NULL);

    if (ret < 0)
        snprintf(model_name, size, "DEFAULT");
    else
        snprintf(model_name, size, "%s", node);
    ALOGD("%s: Model Name -> %s", __FUNCTION__, model_name);
    return ret;
}

int DBX_get_ini_file(char *ini_name, int size) {
    int result = -1;
    char model_name[50] = {0};
    IniParser *pIniParser = NULL;
    const char *ini_value = NULL;
    const char *filename = MODEL_SUM_DEFAULT_PATH;

    DBX_get_model_name(model_name, sizeof(model_name));
    pIniParser = new IniParser();
    if (pIniParser->parse(filename) < 0) {
        ALOGW("%s: Load INI file -> %s Failed", __FUNCTION__, filename);
        goto exit;
    }

    ini_value = pIniParser->GetString(model_name, "AMLOGIC_AUDIO_EFFECT_INI_PATH", AUDIO_EFFECT_DEFAULT_PATH);
    if (ini_value == NULL || access(ini_value, F_OK) == -1) {
        ALOGD("%s: INI File is not exist", __FUNCTION__);
        goto exit;
    }
    ALOGD("%s: INI File -> %s", __FUNCTION__, ini_value);
    strncpy(ini_name, ini_value, size);

    result = 0;
exit:
    delete pIniParser;
    pIniParser = NULL;
    return result;
}

int DBX_load_ini_file(DBXContext *pContext) {
    int result = -1;
    char ini_name[100] = {0};
    const char *ini_value = NULL;
    char *Rch = NULL;
    DBXdata *data = &pContext->gDBXdata;
    IniParser *pIniParser = NULL;
    char *remaining_string = NULL;

    if (DBX_get_ini_file(ini_name, sizeof(ini_name)) < 0) goto error;

    pIniParser = new IniParser();
    if (pIniParser->parse((const char *)ini_name) < 0) {
        ALOGD("%s: %s load failed", __FUNCTION__, ini_name);
        goto error;
    }

    ini_value = pIniParser->GetString("DBX", "enable", "1");
    if (ini_value == NULL) goto error;
    ALOGD("%s: enable -> %s", __FUNCTION__, ini_value);
    data->enable = atoi(ini_value);

    ini_value = pIniParser->GetString("DBX", "mode", "NULL");
    if (ini_value == NULL) goto error;
    Rch = (char *)ini_value;
    remaining_string = (char *)ini_value;
    Rch = strtok_r(Rch, ",", &remaining_string);
    if (Rch == NULL) {
        goto error;
    }
    data->mode.son_mode = atoi(Rch);
    // Some additional init parameters need to be set
    ALOGD("sonics mode is %d", data->mode.son_mode);
    Rch = strtok_r(NULL, ",", &remaining_string);
    if (Rch == NULL) {
        goto error;
    }
    data->mode.vol_mode = atoi(Rch);
    ALOGD("volume mode is %d", data->mode.vol_mode);
    Rch = strtok_r(NULL, ",", &remaining_string);
    if (Rch == NULL) {
        goto error;
    }
    data->mode.sur_mode = atoi(Rch);
    ALOGD("surround mode is %d", data->mode.sur_mode);
    result = 0;
error:
    ALOGD("%s: %s", __FUNCTION__, result == 0 ? "successful" : "failed");
    delete pIniParser;
    pIniParser = NULL;
    return result;
}

int DBX_load_lib(DBXContext *pContext) {
    pContext->gDBXLibHandler = dlopen(LIBDBX_PATH_A, RTLD_NOW);
    if (!pContext->gDBXLibHandler) {
        const char *error = dlerror();
        if (error != NULL) {
            ALOGE("Failed to load library: %s\n", error);
        } else {
            ALOGE("Unknown error occurred while loading library.\n");
        }
        ALOGE("%s: failed", __FUNCTION__);
        return -EINVAL;
    }
    pContext->gDBXapi.pDBXCreate = (AML_DBXEffectCreate)dlsym(pContext->gDBXLibHandler, "AML_DBXEffectCreate");
    if (!pContext->gDBXapi.pDBXCreate) {
        ALOGE("%s: find func pDBXCreate() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXInit = (AML_DBXInitialize)dlsym(pContext->gDBXLibHandler, "AML_DBXInitialize");
    if (!pContext->gDBXapi.pDBXInit) {
        ALOGE("%s: find func DBX_init() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXReset = (AML_DBXReset)dlsym(pContext->gDBXLibHandler, "AML_DBXReset");
    if (!pContext->gDBXapi.pDBXReset) {
        ALOGE("%s: find func pDBXReset() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXDestroy = (AML_DBXEffectDestroy)dlsym(pContext->gDBXLibHandler, "AML_DBXEffectDestroy");
    if (!pContext->gDBXapi.pDBXDestroy) {
        ALOGE("%s: find func pDBXDestroy() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXProfile = (AML_DBXEffectSetProfile)dlsym(pContext->gDBXLibHandler, "AML_DBXEffectSetProfile");
    if (!pContext->gDBXapi.pDBXProfile) {
        ALOGE("%s: find func pDBXProfile() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXProcess = (AML_DBXEffectProcess32)dlsym(pContext->gDBXLibHandler, "AML_DBXEffectProcess32");
    if (!pContext->gDBXapi.pDBXProcess) {
        ALOGE("%s: find func pDBXProcess() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXTune = (AML_DBXEffectTune)dlsym(pContext->gDBXLibHandler, "AML_DBXEffectTune");
    if (!pContext->gDBXapi.pDBXTune) {
        ALOGE("%s: find func pDBXTune() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXVersion = (AML_DBXVersion)dlsym(pContext->gDBXLibHandler, "AML_DBXVersion");
    if (!pContext->gDBXapi.pDBXVersion) {
        ALOGE("%s: find func pDBXVersion() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXReadParam = (AML_DBXReadParam)dlsym(pContext->gDBXLibHandler, "AML_DBXReadParam");
    if (!pContext->gDBXapi.pDBXReadParam) {
        ALOGE("%s: find func pDBXVersion() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXReadCoeff = (AML_DBXReadCoeff)dlsym(pContext->gDBXLibHandler, "AML_DBXReadCoeff");
    if (!pContext->gDBXapi.pDBXReadCoeff) {
        ALOGE("%s: find func pDBXReadCoeff() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXWriteParam = (AML_DBXWriteParam)dlsym(pContext->gDBXLibHandler, "AML_DBXWriteParam");
    if (!pContext->gDBXapi.pDBXWriteParam) {
        ALOGE("%s: find func pDBXWriteParam() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXWriteCoeff = (AML_DBXWriteCoeff)dlsym(pContext->gDBXLibHandler, "AML_DBXWriteCoeff");
    if (!pContext->gDBXapi.pDBXWriteParam) {
        ALOGE("%s: find func pDBXWriteParam() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXWriteVCF = (AML_DBXWriteVCF)dlsym(pContext->gDBXLibHandler, "AML_DBXWriteVCF");
    if (!pContext->gDBXapi.pDBXWriteVCF) {
        ALOGE("%s: find func pDBXWriteVCF() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXWriteSWKey = (AML_DBXWriteSWKey)dlsym(pContext->gDBXLibHandler, "AML_DBXWriteSWKey");
    if (!pContext->gDBXapi.pDBXWriteSWKey) {
        ALOGE("%s: find func pDBXWriteSWKey() failed\n", __FUNCTION__);
        goto Error;
    }

    pContext->gDBXapi.pDBXMute = (AML_DBXMute)dlsym(pContext->gDBXLibHandler, "AML_DBXMute");
    if (!pContext->gDBXapi.pDBXMute) {
        ALOGE("%s: find func pDBXMute() failed\n", __FUNCTION__);
        goto Error;
    }
    pContext->gDBXapi.pDBXVerifyMAC = (AML_DBXVerifyMAC)dlsym(pContext->gDBXLibHandler, "AML_DBXVerifyMAC");
    if (!pContext->gDBXapi.pDBXVerifyMAC) {
        ALOGE("%s: find func pDBXVerifyMAC() failed\n", __FUNCTION__);
        goto Error;
    }
    pContext->gDBXapi.pDBXWritePreset = (AML_DBXWritePreset)dlsym(pContext->gDBXLibHandler, "AML_DBXWritePreset");
    if (!pContext->gDBXapi.pDBXWritePreset) {
        ALOGE("%s: find func pDBXWritePreset() failed\n", __FUNCTION__);
        goto Error;
    }
    pContext->gDBXapi.pDBXReadPreset = (AML_DBXReadPreset)dlsym(pContext->gDBXLibHandler, "AML_DBXReadPreset");
    if (!pContext->gDBXapi.pDBXReadPreset) {
        ALOGE("%s: find func pDBXReadPreset() failed\n", __FUNCTION__);
        goto Error;
    }
    ALOGD("%s: successful", __FUNCTION__);
    return 0;
Error:
    memset(&pContext->gDBXapi, 0, sizeof(pContext->gDBXapi));
    dlclose(pContext->gDBXLibHandler);
    pContext->gDBXLibHandler = NULL;
    return -EINVAL;
}

int unload_DBX_lib(DBXContext *pContext) {
    // if (pContext->pdbx_decinfo) pContext->gDBXapi.pDBXDestroy(pContext->pdbx_decinfo);  // Free dbx-tv memory
    memset(&pContext->gDBXapi, 0, sizeof(pContext->gDBXapi));
    return 0;
}

int DBX_init(DBXContext *pContext) {
    U64 DeviceMAC = pContext->gDBXapi.pDBXInit(pContext->pdbx_decinfo);  // Initialize dbx-tv processing

    /*Load tuning file
     * pDBXTune() function provides the ability change the DSP presets for a particular device.
     * It utilizes a tuning file dbx-tv_Presets.h that is created by the dbx-tv tuning tool.*/
    char TuneFile[] = "/vendor/etc/audio_config/dbx-tv_PresetsLoad.ini";
    switch (pContext->gDBXapi.pDBXTune(TuneFile)) {
        case 0:
            ALOGI("DBXTV_LoadPresetsFile success.\n");
            break;
        case 1:
            ALOGI("DBXTV_LoadPresetsFile error - could not open file.\n");
            break;
        case 2:
            ALOGI("DBXTV_LoadPresetsFile error - invalid file.\n");
            break;
        default:
            printf("DBXTV_LoadPresetsFile error - unknown error.\n");
            break;
    }
    U32 MACMatch2 = pContext->gDBXapi.pDBXVerifyMAC(pContext->pdbx_decinfo, licensedMACs);
    ALOGI("%s():DeviceMAC = %" PRIu64 ",MACMatch2 = %x\n", __func__, DeviceMAC, MACMatch2);
    pContext->DBX_process_inBuffer = (I32 *)malloc(DBX_PROCESS_BUF_SIZE);
    pContext->DBX_process_outBuffer = (I32 *)malloc(DBX_PROCESS_BUF_SIZE);
    if (pContext->DBX_process_inBuffer == NULL || pContext->DBX_process_outBuffer == NULL) {
        ALOGE("Malloc temp buffer failed !\n");
        return -EINVAL;
    }
    pContext->gDBXapi.pDBXProfile(pContext->pdbx_decinfo, pContext->gDBXdata.mode.son_mode, (I32)2, (I32)2);
    pContext->gDBXapi.pDBXWriteParam(pContext->pdbx_decinfo, 124, 0X1, CHAN_LR);
    // MFETEST should be 0dB VCPosition should be 0*256
    pContext->gDBXapi.pDBXWriteVCF(pContext->pdbx_decinfo, 0 * 256, 0);
    pContext->gDBXapi.pDBXReset(pContext->pdbx_decinfo);
    ALOGI("%s: successful", __FUNCTION__);
    pContext->state = DBX_STATE_INITIALIZED;
    return 0;
}

int DBX_getParameter(DBXContext *pContext, void *pParam, size_t *pValueSize, void *pValue) {
    int32_t *pParam32 = (int32_t *)pParam;
    int32_t *pValue32 = (int32_t *)pValue;
    int32_t param = pParam32[0];
    int32_t DbxChannel = 0;
    int32_t DbxIndex = 0;
    DBXdata *data = &pContext->gDBXdata;
    DBXmode modecfg;
    ALOGD("DBX_getParameter: param = %d , %s", param, DBXparams_str[param]);
    switch (param) {
        case DBX_ENABLE:
            if (*pValueSize < sizeof(int32_t)) {
                *pValueSize = 0;
                return -EINVAL;
            }
            pValue32[0] = data->enable;
            *pValueSize = sizeof(int32_t);
            ALOGD("%s: Get status -> %s", __FUNCTION__, DBXStatusstr[pValue32[0]]);
            break;
        case DBX_MODE:
            if (*pValueSize < sizeof(DBXmode)) {
                *pValueSize = 0;
                return -EINVAL;
            }
            pValue32[0] = data->mode.son_mode;
            pValue32[1] = data->mode.vol_mode;
            pValue32[2] = data->mode.sur_mode;
            *pValueSize = 3 * sizeof(int32_t);
            ALOGD("%s():son_mode = %d ,vol_mode = %d , sur_mode = %d\n", __func__, pValue32[0], pValue32[1], pValue32[2]);
            break;

        case DBX_PARAM:
            DbxIndex = pParam32[1];
            DbxChannel = pParam32[2];
            pValue32[0] = pContext->gDBXapi.pDBXReadParam(pContext->pdbx_decinfo, DbxIndex, DbxChannel);
            ALOGD("Read param index:%d value = %x", DbxIndex, pValue32[0]);
            *pValueSize = sizeof(int32_t);
            break;
        case DBX_COEFF:
            DbxIndex = pParam32[1];
            DbxChannel = pParam32[2];
            pValue32[0] = pContext->gDBXapi.pDBXReadCoeff(pContext->pdbx_decinfo, DbxIndex, DbxChannel);
            ALOGD("Read Coeff index:%d value = %x", DbxIndex, pValue32[0]);
            *pValueSize = sizeof(int32_t);
            break;
        case DBX_PRESET:{
            int32_t presetType = pParam32[1];
            int32_t modeIndex = pParam32[2];
            int32_t paramOrCoeff = pParam32[3];
            int32_t index = pParam32[4];
            int32_t channel = pParam32[5];
            pValue32[0] = pContext->gDBXapi.pDBXReadPreset(pContext->pdbx_decinfo, presetType, modeIndex, paramOrCoeff, index, channel);
            ALOGD("Read Preset presetType:%d modeIndex:%d paramOrCoeff:%d index:%d channel:%d value = %x", presetType, modeIndex, paramOrCoeff, index, channel, pValue32[0]);
            *pValueSize = sizeof(int32_t);
            break;
        }
        case PARAM_POST_EFFECT_ENABLE:
            if (*pValueSize < sizeof(int32_t)) {
                *pValueSize = 0;
                return -EINVAL;
            }
            if (data->fade_state == PARAM_FADE_STATE_BASE) {
                pValue32[0] = data->enable;
            } else {
                pValue32[0] = data->fade_state == PARAM_FADE_STATE_OUT ? 0 : 1;
            }
            *pValueSize = sizeof(int32_t);
            ALOGD("[FADE_OUT_IN] %s: Get enable -> %d (fade_state=%s)", __FUNCTION__,
                  pValue32[0], FadeStatusstr[data->fade_state]);
            break;
        case PARAM_POST_EFFECT_FADE_STATE:
            if (*pValueSize < sizeof(int32_t)) {
                *pValueSize = 0;
                return -EINVAL;
            }
            pValue32[0] = data->fade_state;
            *pValueSize = sizeof(int32_t);
            ALOGD("[FADE_OUT_IN] %s: Get fade state -> %s", __FUNCTION__, FadeStatusstr[data->fade_state]);
            break;
        default:
            ALOGE("%s: unknown param %d", __FUNCTION__, param);
            return -EINVAL;
    }
    return 0;
}

int DBX_setParameter(DBXContext *pContext, void *pParam, void *pValue) {
    int32_t param = *(int32_t *)pParam;
    int32_t *pValue32 = (int32_t *)pValue;
    int32_t DbxIndex = 0;
    int32_t DbxValue = 0;
    int32_t DbxChannel = 0;
    DBXmode modecfg;
    DBXdata *data = &pContext->gDBXdata;
    if (!pContext->pdbx_decinfo) {
        return 0;
    }
    ALOGD("DBX_setParameter: param = %d , %s", param, DBXparams_str[param]);
    switch (param) {
        case DBX_ENABLE:
            DbxValue = pValue32[1];
            data->enable = DbxValue;
            ALOGD("%s: Set status -> %s", __FUNCTION__, DBXStatusstr[DbxValue]);
            break;

        case DBX_MODE:
            modecfg.son_mode = pValue32[1];
            modecfg.vol_mode = pValue32[2];
            modecfg.sur_mode = pValue32[3];
            pContext->gDBXapi.pDBXProfile(pContext->pdbx_decinfo, modecfg.son_mode, modecfg.vol_mode,
                                          modecfg.sur_mode);
            ALOGD("%s: Set DBX mode -> %d , Total Volume ->%d , Total Surround -> %d", __FUNCTION__,
                  modecfg.son_mode, modecfg.vol_mode, modecfg.sur_mode);
            data->mode.son_mode = modecfg.son_mode;
            data->mode.vol_mode = modecfg.vol_mode;
            data->mode.sur_mode = modecfg.sur_mode;
            break;

        case DBX_PARAM:
            DbxIndex = pValue32[1];
            DbxValue = pValue32[2];
            DbxChannel = pValue32[3];
            pContext->gDBXapi.pDBXWriteParam(pContext->pdbx_decinfo, DbxIndex, DbxValue, DbxChannel);
            ALOGD("%s():set ParamIndex %d, ParamValue=%x Channel=%d", __FUNCTION__, DbxIndex, DbxValue, DbxChannel);
            break;

        case DBX_COEFF:
            DbxIndex = pValue32[1];
            DbxValue = pValue32[2];
            DbxChannel = pValue32[3];
            pContext->gDBXapi.pDBXWriteCoeff(pContext->pdbx_decinfo, DbxIndex, DbxValue, CHAN_LR);
            ALOGD("%s():set Coeff ParamIndex %d, ParamValue=%x Channel=%d", __FUNCTION__, DbxIndex, DbxValue, DbxChannel);
            break;

        case DBX_VCF:
            DbxIndex = pValue32[1];
            DbxValue = pValue32[2];
            pContext->gDBXapi.pDBXWriteVCF(pContext->pdbx_decinfo, DbxIndex, DbxValue);
            ALOGD("%s():set VCF ParamIndex %d, ParamValue=%x", __FUNCTION__, DbxIndex, DbxValue);
            break;

        case DBX_MUTE:
            // it will mute dbx output 500ms
            pContext->gDBXapi.pDBXMute(pContext->pdbx_decinfo);
            ALOGD("%s(): will mute dbx output 500ms", __FUNCTION__);
            break;

        case DBX_VERSION:
            ALOGD("%s() DBX version:%s", __FUNCTION__, pContext->gDBXapi.pDBXVersion());
            break;

        // case DBX_IMMERSION:
        //     DbxValue = *(int32_t *)pValue;
        //     pContext->gDBXapi.pDBXWriteParam(pContext->pdbx_decinfo, DBX_TOTAL_IMMERSION_INDEX, DbxValue, CHAN_LR);
        //     ALOGD("%s() Set DBX Total_Immersion to:%d", __FUNCTION__, DbxValue);
        //     break;

        case PARAM_POST_EFFECT_ENABLE:
            data->enable = pValue32[1];
            data->fade_state = PARAM_FADE_STATE_BASE;
            ALOGD("[FADE_OUT_IN] %s: Set enable -> %d, reset fade_state to BASE", __FUNCTION__, data->enable);
            break;
        case PARAM_POST_EFFECT_FADE_STATE:
            data->fade_state = pValue32[1];
            ALOGD("[FADE_OUT_IN] %s: Set fade state -> %s", __FUNCTION__, FadeStatusstr[data->fade_state]);
            break;
        default:
            ALOGE("%s: unknown param %08x", __FUNCTION__, param);
            return -EINVAL;
    }
    return 0;
}

int DBX_release(DBXContext *pContext) {
    if (pContext->DBX_process_inBuffer != NULL || pContext->DBX_process_outBuffer != NULL) {
        free(pContext->DBX_process_inBuffer);
        pContext->DBX_process_inBuffer = NULL;
        free(pContext->DBX_process_outBuffer);
        pContext->DBX_process_outBuffer = NULL;
    }
    if (pContext->pdbx_decinfo) {
        pContext->gDBXapi.pDBXDestroy(pContext->pdbx_decinfo);
    }
    ALOGI("%s():DBX2 release", __func__);
    return 0;
}

static void effect_dump_audio_bitstreams(const char *path, const void *buf, size_t bytes) {
    FILE *filp = fopen(path, "ab");
    if (filp != nullptr) {
        fwrite(buf, 1, bytes, filp);
        fclose(filp);
    }
}

int DBX_process(effect_handle_t self, audio_buffer_t *inBuffer, audio_buffer_t *outBuffer) {
    DBXContext *pContext = (DBXContext *)self;
    if (pContext == NULL) return -EINVAL;

    if (inBuffer == NULL || inBuffer->raw == NULL || outBuffer == NULL || outBuffer->raw == NULL ||
        pContext->pdbx_decinfo == NULL || inBuffer->frameCount != outBuffer->frameCount || inBuffer->frameCount == 0) {
        ALOGI("%s() %d error\n", __func__, __LINE__);
        return -EINVAL;
    }
    int32_t *in = (int32_t *)inBuffer->raw;
    int32_t *out = (int32_t *)outBuffer->raw;

    if (pContext->state != DBX_STATE_ACTIVE || !pContext->gDBXdata.enable) {
        // ALOGI("DBX_process: DBX is not active");
        for (int i = 0; i < inBuffer->frameCount; i++) {
            *out++ = *in++;
            *out++ = *in++;
        }
    } else {
        int32_t process_frame = 0;
        int32_t left_frame = inBuffer->frameCount;
        uint32_t nFrames = (uint32_t)inBuffer->frameCount;
        // ALOGI("DBX_process: DBX is active");
#ifdef AML_DUMP_AUDIOHAL_EFFECT
            effect_dump_audio_bitstreams("/data/vendor/audiohal/dbx_audio_in.pcm", inBuffer->raw, nFrames * 2 * 4);
#endif
        do {
            process_frame = left_frame > MAX_DBX_PROCESS_FRAME ? MAX_DBX_PROCESS_FRAME : left_frame;
            // 8 = sizeof(int32_t) * AUDIO_CHANNEL
            pContext->gDBXapi.pDBXProcess(pContext->pdbx_decinfo, in, out, NULL, process_frame * 8);
            in += AUDIO_CHANNEL * process_frame;
            left_frame -= process_frame;
            out += AUDIO_CHANNEL * process_frame;
        } while (left_frame > 0);
#ifdef AML_DUMP_AUDIOHAL_EFFECT
            effect_dump_audio_bitstreams("/data/vendor/audiohal/dbx_audio_out.pcm", outBuffer->raw, nFrames * 2 * 4);
#endif
    }
    return 0;
}

int DBX_command(effect_handle_t self, uint32_t cmdCode, uint32_t cmdSize, void *pCmdData, uint32_t *replySize,
                void *pReplyData) {
    DBXContext *pContext = (DBXContext *)self;
    effect_param_t *p;
    int voffset;
    ALOGD("%s:cmd = %u, %s", __FUNCTION__, cmdCode, effect_command_str[cmdCode]);
    if (pContext == NULL) {
        return -EINVAL;
    }
    switch (cmdCode) {
        case EFFECT_CMD_INIT:
            if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int)) return -EINVAL;
            if (pContext->state == DBX_STATE_UNINITIALIZED) {
                *(int *)pReplyData = DBX_init(pContext);
            } else {
                ALOGI("%s: DBX has already initialized", __FUNCTION__);
                *(int *)pReplyData = 0;
            }
            break;
        case EFFECT_CMD_SET_CONFIG:
            if (pCmdData == NULL || cmdSize != sizeof(effect_config_t) || pReplyData == NULL || replySize == NULL || *replySize != sizeof(int))
                break;
            pContext->config = *(effect_config_t *)pCmdData;
            break;
        case EFFECT_CMD_ENABLE:
            if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int)) return -EINVAL;
            if (pContext->state != DBX_STATE_INITIALIZED) return -ENOSYS;
            pContext->state = DBX_STATE_ACTIVE;
            *(int *)pReplyData = 0;
            break;

        case EFFECT_CMD_DISABLE:
            if (pReplyData == NULL || replySize == NULL || *replySize != sizeof(int)) return -EINVAL;
            if (pContext->state != DBX_STATE_ACTIVE) return -ENOSYS;
            pContext->state = DBX_STATE_INITIALIZED;
            *(int *)pReplyData = 0;
            break;
        case EFFECT_CMD_GET_PARAM:
            if (pCmdData == NULL || pReplyData == NULL || replySize == NULL ) {
                ALOGE("%s: invalid param pCmdData = %p, pReplyData = %p, replySize = %p", __FUNCTION__, pCmdData, pReplyData, replySize);
                return -EINVAL;
            }
            p = (effect_param_t *)pCmdData;
            memcpy(pReplyData, pCmdData, sizeof(effect_param_t) + p->psize);
            p = (effect_param_t *)pReplyData;

            voffset = ((p->psize - 1) / sizeof(int32_t) + 1) * sizeof(int32_t);

            p->status = DBX_getParameter(pContext, p->data, (size_t *)&p->vsize, p->data + voffset);
            *replySize = sizeof(effect_param_t) + voffset + p->vsize;
            break;
        case EFFECT_CMD_SET_PARAM:
            if (pCmdData == NULL || cmdSize == 0 ||
                pReplyData == NULL || replySize == NULL || *replySize != sizeof(int32_t)) {
                return -EINVAL;
            }
            p = (effect_param_t *)pCmdData;
            if (p->psize != sizeof(uint32_t)) {
                *(int32_t *)pReplyData = -EINVAL;
                break;
            }
            *(int *)pReplyData = DBX_setParameter(pContext, (void *)p->data, p->data + p->psize);
            break;
        default:
            ALOGE("%s: invalid command %d", __FUNCTION__, cmdCode);
            return -EINVAL;
    }

    return 0;
}

int DBX_getDescriptor(effect_handle_t self, effect_descriptor_t *pDescriptor) {
    DBXContext *pContext = (DBXContext *)self;

    if (pContext == NULL || pDescriptor == NULL) {
        ALOGE("%s: invalid param", __FUNCTION__);
        return -EINVAL;
    }

    *pDescriptor = DBXDescriptor;
    ALOGI("%s():DBX2 getDescriptor", __func__);
    return 0;
}
//-------------------- Effect Library Interface Implementation------------------------

int DBXLib_Create(const effect_uuid_t *uuid, int32_t sessionId, int32_t ioId, effect_handle_t *pHandle) {
    if (pHandle == NULL || uuid == NULL) {
        ALOGE("%s: called with NULL pointer", __FUNCTION__);
        return -EINVAL;
    }

    if (memcmp(uuid, &DBXDescriptor.uuid, sizeof(effect_uuid_t)) != 0) {
        ALOGE("%s: invalid uuid", __FUNCTION__);
        return -EINVAL;
    }

    DBXContext *pContext = new DBXContext;
    if (!pContext) {
        ALOGE("%s: alloc DBXContext failed", __FUNCTION__);
        return -EINVAL;
    }
    memset(pContext, 0, sizeof(DBXContext));

    if (DBX_load_ini_file(pContext) < 0) {
        ALOGE("%s: Load INI File failed, use default param", __FUNCTION__);
        pContext->gDBXdata.enable = 1;
    }

    if (DBX_load_lib(pContext) < 0) {
        ALOGE("%s: Load Library File failed", __FUNCTION__);
        delete pContext;
        return -EINVAL;
    }
    pContext->pdbx_decinfo = pContext->gDBXapi.pDBXCreate();  // Create data structure
    char *version = pContext->gDBXapi.pDBXVersion();
    ALOGD("%s() DBX version:%s", __FUNCTION__, version);

    /* This function writes the software key that enables dbx-tv processing to function in production mode.
     *  If the proper key is not written, dbx-tv will mute the audio output for 10 seconds of each hour.
     * Once the proper key is provided the mute will be turned off.*/
    pContext->gDBXapi.pDBXWriteSWKey(pContext->pdbx_decinfo, Password);
    pContext->itfe = &DBXInterface;
    pContext->state = DBX_STATE_UNINITIALIZED;

    // Initialize fade state
    pContext->gDBXdata.fade_state = PARAM_FADE_STATE_BASE;

    *pHandle = (effect_handle_t)pContext;
    ALOGD("%s: pContext= %p, fade_state initialized to BASE", __FUNCTION__, pContext);
    return 0;
}

int DBXLib_Create_3_1(const effect_uuid_t *uuid, int32_t sessionId, int32_t ioId, int32_t deviceId __unused, effect_handle_t *pHandle) {
    return DBXLib_Create(uuid, sessionId, ioId, pHandle);
}

int DBXLib_Release(effect_handle_t handle) {
    DBXContext *pContext = (DBXContext *)handle;
    if (pContext == NULL) return -EINVAL;

    DBX_release(pContext);
    unload_DBX_lib(pContext);
    pContext->state = DBX_STATE_UNINITIALIZED;

    delete pContext;
    ALOGD("DBXLib_Release");
    return 0;
}

int DBXLib_GetDescriptor(const effect_uuid_t *uuid, effect_descriptor_t *pDescriptor) {
    if (pDescriptor == NULL || uuid == NULL) {
        ALOGE("%s: called with NULL pointer", __FUNCTION__);
        return -EINVAL;
    }
    if (memcmp(uuid, &DBXDescriptor.uuid, sizeof(effect_uuid_t)) == 0) {
        *pDescriptor = DBXDescriptor;
        return 0;
    }
    return -EINVAL;
}

// effect_handle_t interface implementation for DBX effect
const struct effect_interface_s DBXInterface = {
    DBX_process,
    DBX_command,
    DBX_getDescriptor,
    NULL,
};

audio_effect_library_t AUDIO_EFFECT_LIBRARY_INFO_SYM = {
    .tag = AUDIO_EFFECT_LIBRARY_TAG,
    .version = EFFECT_LIBRARY_API_VERSION_3_1,
    .name = "DBX",
    .implementor = "THAT Corporation",
    .create_effect = DBXLib_Create,
    .release_effect = DBXLib_Release,
    .get_descriptor = DBXLib_GetDescriptor,
    .create_effect_3_1 = DBXLib_Create_3_1,
};

};  // extern c
