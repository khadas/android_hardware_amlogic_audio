/*
* Copyright (C) 2026 Amlogic Corporation.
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


#ifndef AML_VOLUME_EASE_H
#define AML_VOLUME_EASE_H

int volume_ease_process(struct aml_native_postprocess *native_postprocess, int devType, void *buffer,
    int bytes, float volume, const struct audio_data_info *dataInfo);

#endif