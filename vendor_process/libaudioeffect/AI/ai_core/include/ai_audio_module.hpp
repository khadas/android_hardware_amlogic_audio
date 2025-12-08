/*
* Copyright 2023 Amlogic Inc. All rights reserved.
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

#ifndef __AI_AUDIO_MODULE__
#define __AI_AUDIO_MODULE__

#include <stdint.h>
#include <system/audio.h>
#include "aml_audio_ai_core.h"

#define UNUSED(x) (void)(x)

typedef struct {
    int32_t frames;
    AmlAiConfig config;
    uint8_t* pInBuffer;
    uint8_t* pOutBuffer;
} AmlAiAudioProcessInfo;

class AmlAiModule {
public:
    virtual int32_t openModule(AmlAiConfig config, int32_t input_channel, void *tag) = 0;
    virtual int32_t closeModule() = 0;
    virtual int32_t setEnable(bool enable) = 0;
    virtual int32_t setParam(AmlAiCmds key, AmlAiValues value) = 0;
    virtual AmlAiValues getParam(AmlAiCmds key) = 0;
    virtual int32_t processData(AmlAiAudioProcessInfo *info) = 0;
    virtual int32_t updateConfig(AmlAiConfig config) = 0;
    virtual ~AmlAiModule() {};
};

#endif