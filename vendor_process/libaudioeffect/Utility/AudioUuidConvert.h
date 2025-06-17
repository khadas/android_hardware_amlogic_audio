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

#pragma  once

#include <system/audio_effects/effect_uuid.h>

namespace aidl::android::hardware::audio::effect {

using aidl::android::media::audio::common::AudioUuid;

inline const AudioUuid& getEffectImplUuid(const char* str) {
    static const ::android::base::NoDestructor<AudioUuid> uuid(stringToUuid(str));
    return *uuid;
}

inline const AudioUuid& getEffectTypeUuid(const char* str) {
    static const ::android::base::NoDestructor<AudioUuid> uuid(stringToUuid(str));
    return *uuid;
}

};