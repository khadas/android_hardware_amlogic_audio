/*
 * Copyright (C) 2024 Amlogic Corporation.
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

#ifdef __cplusplus
extern "C" {
#endif

struct aml_audio_device;
struct audio_config_base;

int32_t aml_bluetooth_audio_adev_open(struct aml_audio_device *dev);
int32_t aml_bluetooth_audio_adev_close();

int32_t aml_bluetooth_audio_open(audio_devices_t device);

int32_t aml_bluetooth_audio_close(audio_devices_t device);

ssize_t aml_bluetooth_audio_write(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes);;

ssize_t aml_bluetooth_audio_read(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes);

uint32_t aml_bluetooth_audio_get_latency(audio_devices_t device);

int32_t aml_bluetooth_audio_set_parameters(audio_devices_t device, const char *kvpairs);

int32_t aml_bluetooth_audio_dump(int fd);

int32_t aml_bluetooth_audio_set_mute(bool isMute);
bool aml_bluetooth_audio_get_mute(void);

#ifdef __cplusplus
}
#endif

