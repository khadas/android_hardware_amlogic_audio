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
 */

#ifndef AML_EFFECT_CALLBACK_H_
#define AML_EFFECT_CALLBACK_H_

#include <sys/types.h>

typedef void (*ProcessCallback)(void* userData, void* buffer, size_t bytes);
typedef void (*VxExtProcessCallback)(void* userData, void* buffer, size_t bytes);
typedef int (*CommandCallback)(void* userData, int type, uint32_t cmdCode, uint32_t cmdSize, void* pCmdData, uint32_t* replySize, void* pReplyData);

typedef struct {
    ProcessCallback process;
    CommandCallback command;
    VxExtProcessCallback vxExtProcess;
} AmlEffectCallbacks;

#endif