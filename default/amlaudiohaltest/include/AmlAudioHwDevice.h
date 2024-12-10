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

#include <utils/Log.h>
#include <system/audio.h>
#include <utils/RefBase.h>
#include <utils/Errors.h>

#include <media/audiohal/DeviceHalInterface.h>

namespace android {

class AmlAudioStreamOut;

class AmlAudioHwDevice {
  public:
    AmlAudioHwDevice(const char *moduleName,const sp<DeviceHalInterface>& hwDevice)
    : mModuleName(strdup(moduleName)),
      mHwDevice(hwDevice){}

    sp<DeviceHalInterface> hwDevice() const { return mHwDevice; }
    status_t openOutputStream(
            AmlAudioStreamOut **ppStreamOut,
            audio_io_handle_t handle,
            audio_devices_t deviceType,
            audio_output_flags_t *flags,
            struct audio_config *config,
            const char *address);
    status_t setParameters(const String8& keyValuePairs);

  private:
    const char * const mModuleName;
    sp<DeviceHalInterface> mHwDevice;
};

} // namespace android


