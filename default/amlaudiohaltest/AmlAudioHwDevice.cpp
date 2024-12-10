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

#define LOG_TAG "AmlAudioHwDevice"
//#define LOG_NDEBUG 0
#include <system/audio.h>
#include <utils/Log.h>

#include "AmlAudioHwDevice.h"
#include "AmlAudioStreamOut.h"

namespace android {

status_t AmlAudioHwDevice::openOutputStream(
          AmlAudioStreamOut **ppStreamOut,
          audio_io_handle_t handle,
          audio_devices_t deviceType,
          audio_output_flags_t *flags,
          struct audio_config *config,
          const char *address)
{
    auto outputStream = new AmlAudioStreamOut(this);
    // Try to open the HAL first using the current format.
    ALOGD("openOutputStream(), try sampleRate %d, format %#x, channelMask %#x", config->sample_rate,config->format, config->channel_mask);
    status_t status = outputStream->open(handle, deviceType,config, flags, address);

    if (status != NO_ERROR) {
        ALOGE("ERROR - openOutputStream() fail");
        return  status;
    }
    *ppStreamOut = outputStream;
    return status;
}

}
