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

#pragma once

#include <cutils/compiler.h>
#include <system/audio.h>
#include <hardware/audio_effect.h>
#include <utils/String8.h>
#include "aidl/android/hardware/audio/effect/Parameter.h"
#include "AmlEffectDefines.h"

using aidl::android::hardware::audio::effect::Parameter;
using android::String8;

class AmlEffectParamToHal {
public:
    AmlEffectParamToHal() = default;
    Parameter createParameterFromId(const Parameter::Id& id);
    static void dumpEffectParam(const effect_param_t *param, const char *prefix);
    int32_t setParametersToLegacyEffect(aml_effect_type_e type, const Parameter &aidlParam);
    int32_t getParametersFromLegacyEffect(aml_effect_type_e type, const Parameter &inParam, Parameter &outParam);
    int32_t setParametersToDevice(aml_effect_type_e type, bool setup);
};
