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
#include <string>
#include <memory>
#include <system/audio.h>

#include "AmlLegacyEffect.h"
#include "aidl/android/hardware/audio/effect/Parameter.h"

using aidl::android::hardware::audio::effect::Parameter;

class AmlEffectParamConverter {
public:
    AmlEffectParamConverter(const std::shared_ptr<AmlLegacyEffect>& lcEffect) : mLcEffect(lcEffect) { }

    static void dumpEffectParam(const effect_param_t *param, const char *prefix);

    Parameter createParameterFromId(const Parameter::Id& id);

    int32_t setParametersToLegacyEffect(const Parameter &aidlParam);

    int32_t getParametersFromLegacyEffect(const Parameter &inParam, Parameter &outParam);

private:
    const std::shared_ptr<AmlLegacyEffect>& mLcEffect;
};