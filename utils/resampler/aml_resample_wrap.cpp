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

#define LOG_TAG "audio_hw_utils_resampler"
// #define LOG_NDEBUG 0

#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <errno.h>
#include <inttypes.h>
#include <time.h>
#include <math.h>
#include <audio_utils/primitives.h>
#include <audio_utils/sndfile.h>
#include <utils/Vector.h>
#include <media/AudioBufferProvider.h>
#include <media/AudioResampler.h>
#include <aml_resample_wrap.h>
#include <utils/Log.h>
#include "aml_malloc_debug.h"
extern "C"
{
#include "aml_dump_debug.h"
}

namespace android
{

class Provider: public AudioBufferProvider
{
public:
    Provider(size_t frameSize, read_func read, void *handle)
    : mFrameSize(frameSize),
    mRead(read),
    mHandle(handle) {
        mWorkBufSize = 16384;
        mWorkBuf = (unsigned char*)aml_audio_malloc(mWorkBufSize);
        if (!mWorkBuf) {
            ALOGE("fail failed check!!!\n");
        }
    }

    virtual status_t getNextBuffer(Buffer* buffer) {
        size_t byte_read;
        size_t requestedFrames = buffer->frameCount;
        size_t input_size = requestedFrames * mFrameSize;

        if (input_size > mWorkBufSize) {
            mWorkBuf = (unsigned char *)aml_audio_realloc(mWorkBuf, input_size);
            if (!mWorkBuf) {
                ALOGE("malloc %zu fail\n",input_size);
            } else {
                mWorkBufSize = input_size;
            }
        }
        byte_read = mRead(mHandle, mWorkBuf, input_size);

        if (byte_read == 0) {
            buffer->frameCount = 0;
            buffer->raw = NULL;
            //ALOGE("There is no enough data\n");
            return NOT_ENOUGH_DATA;
        }
        if (input_size != byte_read) {
            //ALOGE("reading failed,check! need=%d read=%d\n",input_size, byte_read);
            buffer->frameCount = byte_read/mFrameSize;
        }

        buffer->raw = (char *)mWorkBuf;

        return NO_ERROR;
    }
    virtual void releaseBuffer(Buffer* buffer) {
        buffer->frameCount = 0;
        buffer->raw = NULL;
    }

    ~Provider() {
        if (mWorkBuf) {
            aml_audio_free(mWorkBuf);
            mWorkBuf = NULL;
        }
    }
private:
    const size_t    mFrameSize; // size of each frame in bytes
    unsigned char   *mWorkBuf;
    size_t          mWorkBufSize;
    read_func       mRead;
    void            *mHandle;
};

#define AUDIO_OUTPUT_SR (48000)

extern "C" int android_resample_init(android_resample_handle_t *handle,
                                     int sr,
                                     audio_format_t aformat,
                                     int ch,
                                     read_func read,
                                     void *read_handle)
{

    AudioResampler* resampler = NULL;
    Provider*       provider = NULL;

    int sample_size = audio_bytes_per_sample(aformat);

    if (aformat == AUDIO_FORMAT_PCM_16_BIT) {
        resampler = AudioResampler::create(AUDIO_FORMAT_PCM_16_BIT,
                                    ch,
                                    handle->output_sr,
                                    AudioResampler::DYN_MED_QUALITY
                                    );
    } else if (aformat == AUDIO_FORMAT_PCM_32_BIT) {
        resampler = AudioResampler::create(AUDIO_FORMAT_PCM_FLOAT,
                                    ch,
                                    handle->output_sr,
                                    AudioResampler::DYN_MED_QUALITY
                                    );
    }
    if (!resampler) {
        ALOGE("create resample failed\n");
        return -1;
    }

    resampler->setSampleRate(sr);
    resampler->setVolume(AudioResampler::UNITY_GAIN_FLOAT,AudioResampler::UNITY_GAIN_FLOAT);
    provider = new Provider(ch * sample_size, read, read_handle);
    if (!provider) {
      ALOGE("new provider failed\n");
      delete resampler;
      resampler = NULL;
      return -1;
    }

    handle->resampler = (void *)resampler;
    handle->provider  = (void *)provider;

    handle->output_buf_size = 512 * ch * sample_size;
    handle->output_buf = aml_audio_calloc(1, handle->output_buf_size);
    if (handle->output_buf == NULL) {
        ALOGE("malloc output_buf failed\n");
        return -1;
    }

    ALOGI("%s input sr = %d, ch=%d, output sr = %d, audio_format_t = 0x%x\n",__func__, sr , ch, handle->output_sr, aformat);
    return 0;
}

//we are using the same buffer for audio resamping hook function
extern "C" int android_resample_read(android_resample_handle_t *handle, void *buf, size_t in_size)
{
    size_t resampled_frame = 0;
    size_t resampled_size = 0;
    int ret = -1;
    AudioResampler* resampler = NULL;
    Provider*       provider = NULL;
    void*           out_buf = NULL;
    int output_channels = 0;
    if (handle == NULL) {
        return -1;
    }

    resampler = (AudioResampler*) handle->resampler;
    provider  = (Provider*) handle->provider;

    if (resampler) {
        size_t frame_size = handle->channels * audio_bytes_per_sample(handle->aformat);
        size_t input_samples = in_size / frame_size;
        size_t output_framesize = 0;
        size_t out_size  = 0;

        /*android resample always output stereo channels for mono input*/
        if (handle->channels == 1) {
            output_channels = 2;
        } else {
            output_channels = handle->channels;
        }
        if (handle->aformat == AUDIO_FORMAT_PCM_16_BIT) {
            output_framesize = output_channels * sizeof(int32_t);
        } else if (handle->aformat == AUDIO_FORMAT_PCM_32_BIT) {
            output_framesize = output_channels * sizeof(float);
        } else {
            output_framesize = output_channels * sizeof(int32_t);
        }

        out_size = input_samples * output_framesize;
        ret = aml_audio_check_and_realloc((void **)&handle->output_buf, &handle->output_buf_size, out_size);
        if (ret != 0) {
            ALOGE("%s alloc output_buf_size size:%zu fail", __func__, out_size);
            return -1;
        }

        /*must init the buf, otherwise it will cause noise*/
        out_buf = handle->output_buf;
        memset(out_buf, 0, handle->output_buf_size);

        resampled_frame = resampler->resample((int32_t *)out_buf, (in_size / frame_size), provider);

        if (handle->channels != 1) {
            if (handle->aformat == AUDIO_FORMAT_PCM_16_BIT) {
                memcpy_to_i16_from_q4_27(reinterpret_cast<int16_t*>(buf),
                                     reinterpret_cast<int32_t*>(out_buf),
                                     resampled_frame * handle->channels);
            } else if (handle->aformat == AUDIO_FORMAT_PCM_32_BIT) {
                memcpy_to_i32_from_float(reinterpret_cast<int32_t*>(buf),
                                     reinterpret_cast<float*>(out_buf),
                                     resampled_frame * handle->channels);
            }
        } else {
            if (handle->aformat == AUDIO_FORMAT_PCM_16_BIT) {
                /*2ch q4_27 --> 2ch int16_t*/
                memcpy_to_i16_from_q4_27(reinterpret_cast<int16_t*>(out_buf),
                                     reinterpret_cast<int32_t*>(out_buf),
                                     resampled_frame * 2);
                /*stereo to mono*/
                downmix_to_mono_i16_from_stereo_i16(reinterpret_cast<int16_t*>(buf), reinterpret_cast<int16_t*>(out_buf), resampled_frame);

            } else if (handle->aformat == AUDIO_FORMAT_PCM_32_BIT) {
                /*stereo to mono*/
                downmix_to_mono_float_from_stereo_float(reinterpret_cast<float*>(out_buf), reinterpret_cast<float*>(out_buf), resampled_frame);
                /*1ch float --> 1ch int32_t*/
                memcpy_to_i32_from_float(reinterpret_cast<int32_t*>(buf),
                                     reinterpret_cast<float*>(out_buf),
                                     resampled_frame * 1);
            }

        }

        resampled_size = resampled_frame * frame_size;
    }

    return resampled_size;
}

extern "C" int android_resample_release(android_resample_handle_t *handle)
{
    AudioResampler* resampler = NULL;
    Provider*       provider = NULL;

    if (handle == NULL) {
        return -1;
    }

    resampler = (AudioResampler*) handle->resampler;
    provider  = (Provider*) handle->provider;


    if (resampler) {
        resampler->reset();
        delete resampler;
        resampler = NULL;
    }

    if (provider) {
        delete provider;
        provider = NULL;
    }

    if (handle->output_buf) {
        aml_audio_free(handle->output_buf);
        handle->output_buf = NULL;
    }

    ALOGI("%s done\n",__func__);
    return 0;
}

}
