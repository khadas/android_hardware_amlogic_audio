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


//#include <media/AudioSystem.h>
#include <system/audio.h>
#include <utils/RefBase.h>
#include <utils/Errors.h>



namespace android
{

class AmlAudioHwDevice;
class DeviceHalInterface;
class StreamOutHalInterface;

class AmlAudioStreamOut
{
  public:
    AmlAudioStreamOut(AmlAudioHwDevice *dev);
    AmlAudioHwDevice * const audioHwDev;
    sp<StreamOutHalInterface> stream;
    audio_output_flags_t flags = AUDIO_OUTPUT_FLAG_NONE;
    sp<DeviceHalInterface> hwDev() const;
    virtual status_t open(
            audio_io_handle_t handle,
            audio_devices_t deviceType,
            struct audio_config *config,
            audio_output_flags_t *flagsPtr,
            const char *address);

    /**
    * Write audio buffer to driver. Returns number of bytes written, or a
    * negative status_t. If at least one frame was written successfully prior to the error,
    * it is suggested that the driver return that successful (short) byte count
    * and then return an error in the subsequent call.
    *
    * If set_callback() has previously been called to enable non-blocking mode
    * the write() is not allowed to block. It must write only the number of
    * bytes that currently fit in the driver/hardware buffer and then return
    * this byte count. If this is less than the requested write size the
    * callback function must be called when more space is available in the
    * driver/hardware buffer.
    */
    virtual ssize_t write(const void *buffer, size_t bytes);
    virtual status_t flush();
    virtual status_t standby();
    virtual ~AmlAudioStreamOut();

    void post_process(void *buffer, size_t bytes);

  protected:
    uint64_t mFramesWritten = 0; // reset by flush
    uint64_t mFramesWrittenAtStandby = 0;
    int mRateMultiplier = 1;
    bool mHalFormatHasProportionalFrames = false;
    size_t mHalFrameSize = 0;
};
}

