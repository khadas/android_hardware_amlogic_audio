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

#define LOG_TAG "AmlAudioStreamOut"
//#define LOG_NDEBUG 0

#include "AmlAudioStreamOut.h"
#include "AmlAudioHwDevice.h"
#include <utils/Log.h>
#include <system/audio.h>
#include <media/audiohal/DeviceHalInterface.h>
#include <media/audiohal/StreamHalInterface.h>


namespace android {
AmlAudioStreamOut::AmlAudioStreamOut(AmlAudioHwDevice *dev)
          : audioHwDev(dev){}

AmlAudioStreamOut::~AmlAudioStreamOut() {
    ALOGI("%s %p", __FUNCTION__, this);
    if (stream != nullptr) {
#if defined(AML_BOARD_COMPILE_AOSP_TYPE) && PLATFORM_SDK_VERSION >= 36
        // Ask HAL stream to release its resources explicitly.
        // Most StreamOutHalInterface implementations provide a close() method.
        stream->exit();
        stream->close();
#endif
        stream.clear();
    }
}
sp<DeviceHalInterface> AmlAudioStreamOut::hwDev() const
{
     return audioHwDev->hwDevice();
}
 status_t AmlAudioStreamOut::open(
         audio_io_handle_t handle,
         audio_devices_t deviceType,
         struct audio_config *config,
         audio_output_flags_t *flagsPtr,
         const char *address)
 {
     sp<StreamOutHalInterface> outStream;
     audio_output_flags_t customFlags = (config->format == AUDIO_FORMAT_IEC61937)
                 ? (audio_output_flags_t)(*flagsPtr | AUDIO_OUTPUT_FLAG_IEC958_NONAUDIO)
                 : *flagsPtr;
     *flagsPtr = flags = customFlags;
     int status = hwDev()->openOutputStream(
             handle,
             deviceType,
             customFlags,
             config,
             address,
             &outStream);
     ALOGD("AmlAudioStreamOut::open(), HAL returned stream %p, sampleRate %d, format %#x,"
             " channelMask %#x, status %d", outStream.get(), config->sample_rate, config->format,
              config->channel_mask, status);
    if (status == NO_ERROR) {
          stream = outStream;
          mHalFormatHasProportionalFrames = audio_has_proportional_frames(config->format);
          status = stream->getFrameSize(&mHalFrameSize);
          if (status != OK || mHalFrameSize == 0) {
              ALOGE("Error: status=%d, mHalFrameSize=%zu", status, mHalFrameSize);
#if defined(AML_BOARD_COMPILE_AOSP_TYPE) && PLATFORM_SDK_VERSION >= 36
              stream->exit();
              stream->close();
#endif
              stream.clear();
              return (status != OK) ? status : BAD_VALUE;
          }
    }
    return status;
}

ssize_t AmlAudioStreamOut::write(const void *buffer, size_t numBytes)
{
      size_t bytesWritten;
      const status_t result = stream->write(buffer, numBytes, &bytesWritten);
      if (result == OK && bytesWritten > 0 && mHalFrameSize > 0) {
          mFramesWritten += bytesWritten / mHalFrameSize;
      }
     return result == OK ? bytesWritten : result;
}

int AmlAudioStreamOut::flush()
{
    mFramesWritten = 0;
    mFramesWrittenAtStandby = 0;
    const status_t result = stream->flush();
    return result != INVALID_OPERATION ? result : NO_ERROR;
}

int AmlAudioStreamOut::standby()
{
      mFramesWrittenAtStandby = mFramesWritten;
      return stream->standby();
}

}
