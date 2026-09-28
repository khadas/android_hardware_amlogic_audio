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

#define LOG_TAG  "audio_hw_hal_bt"
//#define LOG_NDEBUG 0
#include <system/audio.h>
#include <cinttypes>
#include <cutils/log.h>
#include <thread>
#include <shared_mutex>
#include <cutils/properties.h>
#include <android-base/strings.h>
#include <audio_utils/primitives.h>

#include "audio_bt_hal.h"
#include "audio_bt_hw.h"
#include "aml_audio_resampler.h"


extern "C" {
#include "audio_hw_utils.h"
#include "aml_audio_stream.h"
#include "aml_audio_timer.h"
#include "aml_stream_manager.h"
}

using namespace std;
using android::bluetooth::audio::aidl::BluetoothAudioPortAidl;

#define BT_RING_BUFFER_DELAY_TIME_MS              (64)
#define BT_SEND_DATA_TIMEOUT_RESET_MS             (300)
#define BT_WAIT_STATE_DELAY_TIME_US               (5000)
#define BT_WRITE_DATE_TIME_OUT_MS                 (64)
#define BT_LATENCY_INVALID_NS                     (NSEC_PER_SEC)
#define BT_DEFAULT_LATENCY_NS                     (100 * NSEC_PER_MSEC) // Default delay to use when BT device does not report a delay
#define BT_STATIC_DELAY_MS                        (0) // Additional device-specific delay
#define BT_TEST_AUDIO_FILE_PATH                   "/data/bt_test.wav"
#define BT_TEST_AUDIO_FILE_PROP                   "vendor.media.audiohal.bt.test"
#define BT_TEST_AUDIO_CHECK_MUTE_PROP             "vendor.media.audiohal.bt.checkmute"
#define BT_TEST_SINK_DEVICE_LATENCY_PROP          "vendor.media.audiohal.bt.test.sink.device.latency"
#define BT_TEST_SINK_DEVICE_THRESHOLD_PROP        "vendor.media.audiohal.bt.test.sink.device.mic.threshold"
// The 25ms is an empirical middle-ground value based on the BT stack FMQ size.
// Reference: hardware/interfaces/bluetooth/audio/aidl/default/A2dpSoftwareAudioProvider.cpp
// Calculation: kDataMqSize = 4 (byte/frame) * 96 (frame/rtp) * 10 (rtp/p) * 2 (buf) = 7680 bytes.
// Total capacity is ~40ms @ 48kHz. 25ms is used as an empirical average watermark.
#define BT_TEST_SINK_FMQ_DELAY_MS                 (25)

static const char *btDev2Str(audio_devices_t device) {
    switch (device) {
        case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP:
            return "O_A2dp";
        case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES:
            return "O_A2dpHdp";
        case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER:
            return "O_A2dpSpk";
        case AUDIO_DEVICE_OUT_HEARING_AID:
            return "O_Aid";
        case AUDIO_DEVICE_OUT_BLE_HEADSET:
            return "O_BleHeadset";
        case AUDIO_DEVICE_OUT_BLE_SPEAKER:
            return "O_BleSpk";
        case AUDIO_DEVICE_IN_BLE_HEADSET:
            return "I_BleHeadSet";
        case AUDIO_DEVICE_OUT_BLE_BROADCAST:
            return "O_BleBroadCast";
        default:
            return "UNKNOWN";
    }
}

class AmlBluetoothAudioHal : public BluetoothAudioPortAidl {
public:
    AmlBluetoothAudioHal(struct aml_audio_device *dev, audio_devices_t device);
    ~AmlBluetoothAudioHal();
    int32_t open();
    int32_t close();
    int32_t setMute(bool isMute);
    ssize_t write(struct audio_config_base *config, const void* buffer, size_t bytes);
    ssize_t read(struct audio_config_base *config, void* buffer, size_t bytes);
    uint32_t getLatency();
    int32_t setParameters (const char *kvpairs);
    int32_t dump(int fd);

private:
    int32_t standby();
    int32_t resume();
    bool waitStatus(const char *caller);

    void dumpData(const void *buffer, size_t size);
    void notifyMonitor(bool isSending = false);
    void monitorThread();
    bool stateProcess(audio_config_base_t *config, size_t inFrames);
    ssize_t dataProcess(audio_config_base_t *config, const void *buffer, size_t bytes);
    ssize_t resampleProcess(audio_config_base_t *inputCfg,
        const void *buffer, size_t inFrames, const void **outputBuffer);
    ssize_t write_l(audio_config_base_t *config, const void* buffer, size_t bytes);

    void checkAudioMute(const struct audio_config *config, const void *buffer, size_t bytes);

    bool checkNonSilentFrame(const void *buffer, size_t bytes, int threshold, int* maxParam = nullptr, int* firstFrameIdx = nullptr);
    void checkMicBeepDataThread();

    struct aml_audio_device *adev;
    audio_devices_t mDevice;
    shared_mutex mStateLock;
    audio_config mBtCapabilityCfg;
    aml_audio_resample_t *mpResample;
    uint64_t mStartWriteTimeUs;
    uint64_t mLastWriteTimeUs;
    uint64_t mframeWriteSum;
    char *mpBuffConvert;
    size_t mBuffSizeConvert;
    BluetoothStreamState mBtState;
    uint64_t mLatencyNs;
    bool mIsSendingData;
    bool mExitMonitorThread;
    thread mMonitorThread;
    mutex   mMonitorThreadLock;
    condition_variable  mMonitorThreadCond;
    bool mIsOpended;
    bool mIsMute = false;

    // Latency check for bt sink device
    uint64_t mTestStartTimeUs;  // beep start time
    bool mTestStartIsBeepData;
    bool mTestStopIsBeepData;
    thread mCheckMicThread;
    bool mExitCheckMicThread;
    // For bt audio data silent check debug
    uint64_t mSilentFrames = 0;
    bool mFirstSilentFramesCheck = true;
};

AmlBluetoothAudioHal::AmlBluetoothAudioHal(
    struct aml_audio_device *dev, audio_devices_t device) :
        adev(dev), mDevice(device), mBtCapabilityCfg{}, mpResample(nullptr), mStartWriteTimeUs(0), mLastWriteTimeUs(0),
        mframeWriteSum(0), mpBuffConvert(nullptr), mBuffSizeConvert(0), mBtState(BluetoothStreamState::UNKNOWN),
        mLatencyNs(BT_LATENCY_INVALID_NS), mIsSendingData(false), mExitMonitorThread(false), mIsOpended(false),
        mTestStartTimeUs(0), mTestStartIsBeepData(false), mTestStopIsBeepData(false), mExitCheckMicThread(false) {
}

AmlBluetoothAudioHal::~AmlBluetoothAudioHal() {
    if (mpResample) {
        aml_audio_resample_close(mpResample);
        mpResample = nullptr;
    }
    if (mpBuffConvert) {
        aml_audio_free(mpBuffConvert);
        mpBuffConvert = nullptr;
    }
}

bool AmlBluetoothAudioHal::waitStatus(const char *caller) {
    mBtState = GetState();
    int retry = 0;
    // max timeout 1s.
    while (retry < 200) {
        if ((mBtState != BluetoothStreamState::STARTING) && (mBtState != BluetoothStreamState::SUSPENDING)) {
            if (retry > 0) {
                AM_LOGI("%s (%s) wait for state change to successd. waited: %d ms cur state:%s", btDev2Str(mDevice), caller,
                    retry * BT_WAIT_STATE_DELAY_TIME_US / 1000, streamState2String(mBtState));
            }
            if (audio_is_a2dp_out_device(mDevice)) {
                usleep(3000); // wait bt stack successfully chenge state. workaround
            }
            return true;
        }
        usleep(BT_WAIT_STATE_DELAY_TIME_US);
        notifyMonitor(false);
        retry++;
        // Warning log once every 200ms after timeout.
        if (retry % 40 == 0) {
            AM_LOGW("%s (%s) timeout: %d ms, cur state:%s, contine waiting >>>>>>", btDev2Str(mDevice), caller,
                retry * BT_WAIT_STATE_DELAY_TIME_US / 1000, streamState2String(mBtState));
        }
        mBtState = GetState();
    }
    AM_LOGE("%s (%s) waiting for state change failed, timeout: %d ms, cur state:%s", btDev2Str(mDevice), caller,
        retry * BT_WAIT_STATE_DELAY_TIME_US / 1000, streamState2String(mBtState));
    return false;
}

void AmlBluetoothAudioHal::dumpData(const void *buffer, size_t size) {
    if (get_debug_value(AML_DUMP_AUDIOHAL_A2DP)) {
        char acFilePathStr[ENUM_TYPE_STR_MAX_LEN];
        size_t outPerSampleByte = audio_bytes_per_sample(mBtCapabilityCfg.format);
        size_t outChannelByte = audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask);
        sprintf(acFilePathStr, "/data/audio/%s_%d_%zuC_%zuB.pcm", btDev2Str(mDevice),
            mBtCapabilityCfg.sample_rate, outChannelByte, outPerSampleByte);
        aml_dump_audio_bitstreams(acFilePathStr, buffer, size);
    }
}

void AmlBluetoothAudioHal::notifyMonitor(bool isSending) {
    unique_lock<mutex> _lock(mMonitorThreadLock);
    mIsSendingData = isSending;
    mMonitorThreadCond.notify_one();
}

void AmlBluetoothAudioHal::monitorThread() {
    bool isStandby = true;
    AM_LOGI("%s Start monitoring the write rate+++", btDev2Str(mDevice));
    while (true) {
        uint64_t timeNs;
        uint32_t timeoutMs = 0;
        cv_status ret = cv_status::no_timeout;
        {
            unique_lock<mutex> _lock(mMonitorThreadLock);
            if (mExitMonitorThread) {
                break;
            }
            if (isStandby) {
                mMonitorThreadCond.wait(_lock);
            } else {
                timeoutMs = BT_RING_BUFFER_DELAY_TIME_MS; // 64 ms
                if (mIsSendingData) {
                    timeoutMs = BT_SEND_DATA_TIMEOUT_RESET_MS; // 300ms
                }
                /* Here is an empirical value 64ms, when each write interval is greater than this value, we think standby BT,
                 * needed to reduce power consumption.
                 */
                timeNs = aml_audio_get_systime_ns();
                ret = mMonitorThreadCond.wait_for(_lock, chrono::milliseconds(timeoutMs));
            }
            if (timeoutMs == BT_SEND_DATA_TIMEOUT_RESET_MS) {
                AM_LOGV("%s send bt elapsed time: %" PRIu64 " ms", btDev2Str(mDevice),
                    (aml_audio_get_systime_ns() - timeNs) / NSEC_PER_MSEC);
            }
        }
        if (ret == cv_status::timeout && mExitMonitorThread == false) {
            if (timeoutMs == BT_SEND_DATA_TIMEOUT_RESET_MS) {
                AM_LOGW("%s send BT stack timeout %dms, need standby, curState:%s",
                    btDev2Str(mDevice), timeoutMs, streamState2String(mBtState));
            } else {
                AM_LOGI("%s audio write timeout %dms, need standby, curState:%s",
                    btDev2Str(mDevice), timeoutMs, streamState2String(mBtState));
            }
            standby();
            isStandby = true;
        } else {
            isStandby = false;
        }
    }
    AM_LOGI("%s Exit the monitor---", btDev2Str(mDevice));
}

void AmlBluetoothAudioHal::checkAudioMute(const struct audio_config *config, const void *buffer, size_t bytes) {
    if (!buffer || bytes == 0) {
        return;
    }

    uint32_t sampleRate = config ? config->sample_rate : mBtCapabilityCfg.sample_rate;
    audio_format_t format = config ? config->format : mBtCapabilityCfg.format;
    audio_channel_mask_t channelMask = config ? config->channel_mask : mBtCapabilityCfg.channel_mask;

    if (sampleRate == 0) {
        sampleRate = 48000;
    }
    if (format == 0) {
        format = AUDIO_FORMAT_PCM_16_BIT;
    }
    if (channelMask == 0) {
        channelMask = AUDIO_CHANNEL_OUT_STEREO;
    }

    size_t channels = 0;
    if (audio_is_input_device(mDevice)) {
        channels = audio_channel_count_from_in_mask((audio_channel_mask_t)channelMask);
    } else {
        channels = audio_channel_count_from_out_mask((audio_channel_mask_t)channelMask);
    }
    if (channels == 0) {
        channels = 2;
    }

    size_t bytesPerSample = audio_bytes_per_sample(format);
    if (bytesPerSample == 0) {
        bytesPerSample = 2;
    }

    size_t frameSize = channels * bytesPerSample;
    if (frameSize == 0 || bytes < frameSize) {
        return;
    }

    size_t totalFrames = bytes / frameSize;
    const uint64_t threshold_10ms_frames = (uint64_t)sampleRate * 10 / 1000;
    const uint64_t threshold_2ms_frames = (uint64_t)sampleRate * 2 / 1000;

    for (size_t f = 0; f < totalFrames; f++) {
        const uint8_t *framePtr = (const uint8_t *)buffer + f * frameSize;
        bool isSilent = true;

        if (format == AUDIO_FORMAT_PCM_16_BIT) {
            const int16_t *samples = (const int16_t *)framePtr;
            for (size_t c = 0; c < channels; c++) {
                if (samples[c] != 0) {
                    isSilent = false;
                    break;
                }
            }
        } else if (format == AUDIO_FORMAT_PCM_32_BIT || format == AUDIO_FORMAT_PCM_8_24_BIT) {
            const int32_t *samples = (const int32_t *)framePtr;
            for (size_t c = 0; c < channels; c++) {
                if (samples[c] != 0) {
                    isSilent = false;
                    break;
                }
            }
        } else if (format == AUDIO_FORMAT_PCM_FLOAT) {
            const float *samples = (const float *)framePtr;
            for (size_t c = 0; c < channels; c++) {
                if (samples[c] != 0.0f) {
                    isSilent = false;
                    break;
                }
            }
        } else {
            for (size_t b = 0; b < frameSize; b++) {
                if (framePtr[b] != 0) {
                    isSilent = false;
                    break;
                }
            }
        }

        if (isSilent) {
            mSilentFrames++;
            if (mSilentFrames == threshold_10ms_frames) {
                AM_LOGI("%s playing silent data ---------------------", btDev2Str(mDevice));
                mFirstSilentFramesCheck = false;
            }
        } else {
            if (mSilentFrames >= threshold_10ms_frames || mFirstSilentFramesCheck) {
                uint64_t duration_ms = (mSilentFrames * 1000) / sampleRate;
                AM_LOGI("%s playing valid data +++++++++++++++++++++(mute: %" PRIu64 " ms)",
                    btDev2Str(mDevice), duration_ms);
                mFirstSilentFramesCheck = false;
            } else if (mSilentFrames >= threshold_2ms_frames) {
                uint64_t duration_ms = (mSilentFrames * 1000) / sampleRate;
                double duration_ms_float = (double)mSilentFrames * 1000.0 / sampleRate;
                AM_LOGI("%s playing silent_valid ----------+++++++++++ mute: %" PRIu64 " ms (%.2f ms)",
                    btDev2Str(mDevice), duration_ms, duration_ms_float);
            }
            mSilentFrames = 0;
        }
    }
}

bool AmlBluetoothAudioHal::checkNonSilentFrame(const void *buffer, size_t bytes, int threshold, int* maxParam, int* firstFrameIdx) {
    const int16_t *samples = (const int16_t *)buffer;
    size_t numSamples = bytes / sizeof(int16_t);
    int channels = 2; // Assuming stereo for index calculation

    if (maxParam == nullptr && firstFrameIdx == nullptr) {
        for (size_t i = 0; i < numSamples; i++) {
            if (abs(samples[i]) > threshold) {
                return true;
            }
        }
        return false;
    }

    bool detected = false;
    int maxVal = 0;
    int firstIdx = -1;
    for (size_t i = 0; i < numSamples; i++) {
        int val = abs(samples[i]);
        if (val > maxVal) {
             maxVal = val;
        }
        if (val > threshold) {
            if (!detected) {
                detected = true;
                firstIdx = i / channels;
            }
        }
    }
    if (maxParam) *maxParam = maxVal;
    if (firstFrameIdx) *firstFrameIdx = firstIdx;
    return detected;
}

void AmlBluetoothAudioHal::checkMicBeepDataThread() {
    int card = alsa_device_get_card_index();
    int device = alsa_device_update_pcm_index(PORT_BUILTINMIC, CAPTURE);
    struct pcm_config config;
    memset(&config, 0, sizeof(config));
    config.channels = 2;
    config.rate = 48000;
    config.period_size = 512;
    config.period_count = 4;
    config.format = PCM_FORMAT_S16_LE;

    struct pcm *pcm = pcm_open(card, device, PCM_IN | PCM_MONOTONIC, &config);
    if (!pcm || !pcm_is_ready(pcm)) {
        AM_LOGE("Unable to open PCM device %u (%s)", device, pcm_get_error(pcm));
        if (pcm) {
            pcm_close(pcm);
        }
        return;
    }

    size_t buffer_size = pcm_frames_to_bytes(pcm, config.period_size);
    char *buffer = (char *)aml_audio_malloc(buffer_size);
    if (!buffer) {
        AM_LOGE("Failed to allocate buffer");
        pcm_close(pcm);
        return;
    }

    AM_LOGI("checkMicBeepDataThread start");
    while (!mExitCheckMicThread) {
        int ret = pcm_readi(pcm, buffer, config.period_size);
        if (ret < 0) {
            AM_LOGE("pcm_readi fail");
            continue;
        }
        const int16_t *samples = (const int16_t *)buffer;
        int threshold = aml_getprop_int(BT_TEST_SINK_DEVICE_THRESHOLD_PROP) ;
        int maxVal = 0;
        int firstIdx = -1;
        bool isBeep = checkNonSilentFrame(buffer, buffer_size, (threshold <= 0) ? 1000 : threshold, &maxVal, &firstIdx); // Threshold > 0 for mic
        if (!isBeep) {
            mTestStopIsBeepData = false;
            continue;
        }
        if (!mTestStopIsBeepData) {
            mTestStopIsBeepData = true;
            uint64_t currentTimeUs = aml_audio_get_systime();
            // Get delay frames in ALSA buffer
            snd_pcm_sframes_t frames = 0;
            uint64_t bufferDurationMs = 0;
            ret = pcm_ioctl(pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
            if (ret < 0) {
                AM_LOGE("pcm_ioctl SNDRV_PCM_IOCTL_DELAY fail, ret:%#x, error info:%s", ret, strerror(errno));
                continue;
            }
            // Calculate buffer duration: frames / sample_rate * 1000 (ms)
            bufferDurationMs = (uint64_t)frames * 1000 / config.rate;
            int offsetMs = firstIdx * 1000 / config.rate;
            uint64_t arrivalTimeUs = currentTimeUs - bufferDurationMs * 1000 + offsetMs * 1000;
            uint64_t latencyMs = (arrivalTimeUs - mTestStartTimeUs) / 1000 - BT_TEST_SINK_FMQ_DELAY_MS;
            AM_LOGI("bt_sink_latency: %" PRIu64 " ms, mic_delay:%" PRIu64 "ms, offset:%d ms, fmq_delay:%dms, max:%d",
                latencyMs, bufferDurationMs, offsetMs, BT_TEST_SINK_FMQ_DELAY_MS, maxVal);
        }
    }

    aml_audio_free(buffer);
    pcm_close(pcm);
    AM_LOGI("checkMicBeepDataThread exit");
}

int32_t AmlBluetoothAudioHal::open() {
    if (mIsOpended) {
        AM_LOGW("%s is already open", btDev2Str(mDevice));
        return 0;
    }
    if (!SetUp(mDevice)) {
        AM_LOGE("%s BluetoothAudioPortAidl setup fail", btDev2Str(mDevice));
        return -1;
    }
    if (!LoadAudioConfig(&mBtCapabilityCfg)) {
        AM_LOGE("%s LoadAudioConfig fail", btDev2Str(mDevice));
    }
    mMonitorThread = thread(&AmlBluetoothAudioHal::monitorThread, this);
    mExitCheckMicThread = false;

    if (getprop_bool(BT_TEST_SINK_DEVICE_LATENCY_PROP)) {
        mCheckMicThread = thread(&AmlBluetoothAudioHal::checkMicBeepDataThread, this);
    }
    AM_LOGI("%s Rx param rate:%d, format:%s, ch:%d", btDev2Str(mDevice), mBtCapabilityCfg.sample_rate,
        audioFormat2Str(mBtCapabilityCfg.format), audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask));
    mIsOpended = true;
    return 0;
}

int32_t AmlBluetoothAudioHal::close() {
    if (!mIsOpended) {
        AM_LOGW("%s is already close", btDev2Str(mDevice));
        return 0;
    }
    /*coverity[sleep]*/
    waitStatus(__func__);
    mExitMonitorThread = true;
    notifyMonitor();
    if (mMonitorThread.joinable()) {
        mMonitorThread.join();
    }
    mExitCheckMicThread = true;
    if (mCheckMicThread.joinable()) {
        mCheckMicThread.join();
    }
    AM_LOGI("%s", btDev2Str(mDevice));
    Stop();
    TearDown();
    mIsOpended = false;
    return 0;
}

int32_t AmlBluetoothAudioHal::setMute(bool isMute) {
    AM_LOGI("%s mIsMute:%d", btDev2Str(mDevice), mIsMute);
    mIsMute = isMute;
    return 0;
}

int32_t AmlBluetoothAudioHal::resume() {
    AM_LOGI("%s start resume... cur status:%s", btDev2Str(mDevice), streamState2String(mBtState));
    waitStatus(__func__);
    mSilentFrames = 0;
    mFirstSilentFramesCheck = true;
    if (mBtState == BluetoothStreamState::STARTED) {
        AM_LOGI("%s already resumed. status:%s", btDev2Str(mDevice), streamState2String(mBtState));
        return 0;
    } else if (mBtState == BluetoothStreamState::STANDBY) {
        unique_lock<shared_mutex> l(mStateLock);
        if (Start()) {
            BluetoothStreamState curStatus = GetState();
            AM_LOGI("%s status: %s -> %s Resume %s", btDev2Str(mDevice), streamState2String(mBtState), streamState2String(curStatus),
                (curStatus == BluetoothStreamState::STARTED) ? "success." : "in progress...");
            mBtState = curStatus;
            if (mBtState == BluetoothStreamState::STARTED) {
                mframeWriteSum = 0;
                mStartWriteTimeUs = aml_audio_get_systime();
                AM_LOGI("%s starting success, start sending data to bt stack----------->", btDev2Str(mDevice));
            }
            return 0;
        } else {
            AM_LOGW("%s Start fail. mBtState:%s", btDev2Str(mDevice), streamState2String(GetState()));
            return -1;
        }
    } else {
        AM_LOGW("%s cur mBtState:%s error, can't resume", btDev2Str(mDevice), streamState2String(mBtState));
        return -1;
    }
}

int32_t AmlBluetoothAudioHal::standby() {
    int32_t ret = 0;
    AM_LOGI("%s start standby... cur status:%s", btDev2Str(mDevice), streamState2String(mBtState));
    waitStatus(__func__);
    if (mBtState == BluetoothStreamState::STANDBY) {
        AM_LOGI("%s already standby. status:%s", btDev2Str(mDevice), streamState2String(mBtState));
    } else if (mBtState == BluetoothStreamState::STARTED) {
        unique_lock<shared_mutex> l(mStateLock);
        if (Suspend()) {
            BluetoothStreamState curStatus = GetState();
            AM_LOGI("%s status: %s -> %s Standby %s", btDev2Str(mDevice), streamState2String(mBtState), streamState2String(curStatus),
                (curStatus == BluetoothStreamState::STANDBY) ? "success." : "in progress...");
            mBtState = curStatus;
        } else {
            AM_LOGW("%s Suspend fail. mBtState:%s", btDev2Str(mDevice), streamState2String(GetState()));
            ret = -1;
        }
    } else {
        AM_LOGW("%s cur mBtState:%s error, can't standby", btDev2Str(mDevice), streamState2String(mBtState));
        ret = -1;
    }
    return ret;
}

bool AmlBluetoothAudioHal::stateProcess(audio_config_base_t *config, size_t inFrames) {
    BluetoothStreamState    curState = GetState();
    const uint64_t          curWriteTimeUs = aml_audio_get_systime();
    bool                    prepared = false;

    const int64_t writeDeltaTimeUs = curWriteTimeUs - mLastWriteTimeUs;
    int64_t dataDeltaTimeUs = (int64_t)inFrames * USEC_PER_SEC / config->sample_rate - writeDeltaTimeUs;
    mLastWriteTimeUs = curWriteTimeUs;

    auto updatePresentationPosition = [&]() {
        mframeWriteSum = 0;
        mStartWriteTimeUs = curWriteTimeUs;
        ALOGI("[stateProcess:%d] %s starting success, start sending data to bt stack----------->", __LINE__, btDev2Str(mDevice));
    };
    if (mBtState != curState) {
        AM_LOGI("%s state changed: %s -> %s", btDev2Str(mDevice),  streamState2String(mBtState), streamState2String(curState));
        if (curState == BluetoothStreamState::STARTED) {
            updatePresentationPosition();
        }
        mBtState = curState;
    }

    if (adev->debug_flag) {
        const int64_t frameWriteSumTimeMs = (mframeWriteSum * MSEC_PER_SEC) / config->sample_rate;
        const int64_t writeDataJitterMs = frameWriteSumTimeMs - (curWriteTimeUs - mStartWriteTimeUs) / USEC_PER_MSEC;
        AM_LOGD("%s frames:%zu interval:%" PRId64 " ms jitter:%" PRId64 " ms count:%" PRIu64 " ms(%" PRIu64 ") ", btDev2Str(mDevice),
            inFrames, writeDeltaTimeUs / USEC_PER_MSEC, writeDataJitterMs, frameWriteSumTimeMs, mframeWriteSum);
    }

    if (curState == BluetoothStreamState::STARTING) {
        AM_LOGI("%s blocking the write thread %" PRId64 " ms, cur state is %s", btDev2Str(mDevice),
            dataDeltaTimeUs / USEC_PER_MSEC, streamState2String(curState));
        if (dataDeltaTimeUs > 0) {
            //After every sleeping 2ms, monitor the mBtState of BT_stack
            while (dataDeltaTimeUs > 0) {
                usleep((dataDeltaTimeUs < 2000) ?  dataDeltaTimeUs : 2000);
                mBtState = GetState();
                if (mBtState == BluetoothStreamState::STARTED) {
                    AM_LOGI("%s end for wait mBtState changed: %s -> %s", btDev2Str(mDevice),
                        streamState2String(curState), streamState2String(mBtState));
                    updatePresentationPosition();
                    mframeWriteSum += inFrames;
                    return true;
                }
                dataDeltaTimeUs -= 2000;
            }
        }
    } else if (curState == BluetoothStreamState::STARTED) {
        mframeWriteSum += inFrames;
        prepared = true;
    } else if (curState == BluetoothStreamState::DISABLED) {
        // TODO: device is disconnected. do nothing.
    } else {
        resume();
        mLastWriteTimeUs = aml_audio_get_systime();
    }
    return prepared;
}

ssize_t AmlBluetoothAudioHal::dataProcess(audio_config_base_t *config, const void *buffer, size_t bytes) {
    audio_channel_mask_t inChannelMask = config->channel_mask;
    audio_channel_mask_t outChannelMask = mBtCapabilityCfg.channel_mask;
    size_t inChannels = audio_channel_count_from_out_mask(config->channel_mask);
    size_t outChannels = audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask);
    audio_format_t inFormat = config->format;
    audio_format_t outFormat = mBtCapabilityCfg.format;
    size_t inSampleBytes = audio_bytes_per_sample(config->format);
    size_t outSampleBytes = audio_bytes_per_sample(mBtCapabilityCfg.format);
    size_t inFrames = bytes / (inSampleBytes * inChannels);
    size_t outBytes = inFrames * outSampleBytes * outChannels;
    int reallocRet = 0;
    ssize_t reallocSize = outBytes;

    if (bytes > outBytes) {
        reallocSize = bytes;
    }
    reallocRet = aml_audio_check_and_realloc((void **)&mpBuffConvert, &mBuffSizeConvert, reallocSize);
    R_CHECK_RET(reallocRet, "%s alloc memory size:%zu fail", btDev2Str(mDevice), reallocSize);
    // only support 32bit->16bit 24bit, 16bit->32bit 24bit.
    if (inFormat != outFormat) {
        if (inFormat == AUDIO_FORMAT_PCM_16_BIT) {
            if (outFormat == AUDIO_FORMAT_PCM_32_BIT) {
                memcpy_to_i32_from_i16((int32_t *)mpBuffConvert, (int16_t *)buffer, inFrames * inChannels);
            } else if (outFormat == AUDIO_FORMAT_PCM_24_BIT_PACKED) {
                memcpy_to_p24_from_i16((uint8_t *)mpBuffConvert, (int16_t *)buffer, inFrames * inChannels);
            } else {
                AM_LOGW("%s not support outFormat:%#x", btDev2Str(mDevice), outFormat);
                return outBytes;
            }
        } else if (inFormat == AUDIO_FORMAT_PCM_32_BIT) {
            if (outFormat == AUDIO_FORMAT_PCM_16_BIT) {
                memcpy_to_i16_from_i32((int16_t *)mpBuffConvert, (int32_t *)buffer, inFrames * inChannels);
            } else if (outFormat == AUDIO_FORMAT_PCM_24_BIT_PACKED) {
                memcpy_to_p24_from_i32((uint8_t *)mpBuffConvert, (int32_t *)buffer, inFrames * inChannels);
            } else {
                AM_LOGW("%s not support outFormat:%#x", btDev2Str(mDevice), outFormat);
                return outBytes;
            }
        } else {
            AM_LOGW("%s not support inFormat:%#x", btDev2Str(mDevice), inFormat);
            return outBytes;
        }
    } else {
        memcpy(mpBuffConvert, buffer, bytes);
    }

    // only support 2 channel -> 1 channel.
    if (inChannelMask != outChannelMask) {
        if (inChannelMask != AUDIO_CHANNEL_OUT_STEREO) {
            AM_LOGW("%s not support inChannelMask:%#x", btDev2Str(mDevice), inChannelMask);
            return outBytes;
        }
        if (outChannelMask == AUDIO_CHANNEL_OUT_MONO) {
            if (outFormat == AUDIO_FORMAT_PCM_16_BIT) {
                downmix_to_mono_i16_from_stereo_i16((int16_t*)mpBuffConvert, (int16_t*)mpBuffConvert, inFrames);
            } else if (outFormat == AUDIO_FORMAT_PCM_32_BIT) {
                auto downmix_to_mono_i32_from_stereo_i32 = [](int32_t *dst, const int32_t *src, size_t count) {
                    for (; count > 0; --count) {
                        *dst++ = (int32_t)(((int64_t)src[0] + (int64_t)src[1]) >> 1);
                        src += 2;
                    }
                };
                downmix_to_mono_i32_from_stereo_i32((int32_t*)mpBuffConvert, (int32_t*)mpBuffConvert, inFrames);
            } else {
                AM_LOGW("%s not support outFormat:%#x for down mix from stereo to mono.", btDev2Str(mDevice), outFormat);
            }
        } else {
            AM_LOGW("%s not support outChannelMask:%#x", btDev2Str(mDevice), outChannelMask);
        }
    }
    return outBytes;
}

ssize_t AmlBluetoothAudioHal::resampleProcess(audio_config_base_t *inputCfg,
    const void *buffer, size_t inFrames, const void **outputBuffer) {
    size_t inFrameSize = audio_channel_count_from_out_mask(inputCfg->channel_mask) * audio_bytes_per_sample(inputCfg->format);
    ssize_t outBytes = inFrames * inFrameSize;
    *outputBuffer = buffer;
    if (inputCfg->sample_rate != mBtCapabilityCfg.sample_rate) {
        if (mpResample == NULL || mpResample->resample_config.input_sr != inputCfg->sample_rate) {
            audio_resample_config_t resampleCfg;
            resampleCfg.aformat   = inputCfg->format;
            resampleCfg.channels  = audio_channel_count_from_out_mask(inputCfg->channel_mask);
            resampleCfg.input_sr  = inputCfg->sample_rate;
            resampleCfg.output_sr = mBtCapabilityCfg.sample_rate;
            if (mpResample == NULL) {
                AM_LOGI("%s mpResample init, rate: %d -> %d, format:%s, ch:%d", btDev2Str(mDevice), resampleCfg.input_sr, resampleCfg.output_sr,
                    audioFormat2Str((audio_format_t)resampleCfg.aformat), resampleCfg.channels);
                int ret = aml_audio_resample_init(&mpResample, AML_AUDIO_ANDROID_RESAMPLE, &resampleCfg);
                R_CHECK_RET(ret, "%s Resampler is failed initialization !!!", btDev2Str(mDevice));
            } else {
                AM_LOGI("%s mpResample reconfig, input_sr changed %d -> %d", btDev2Str(mDevice), mpResample->resample_config.input_sr, inputCfg->sample_rate);
                memcpy(&mpResample->resample_config, &resampleCfg, sizeof(audio_resample_config_t));
                aml_audio_resample_reset(mpResample);
            }
        }
        aml_audio_resample_process(mpResample, (void *)buffer, inFrames * inFrameSize);
        if (inFrameSize > 0) {
            outBytes = mpResample->resample_size;
        }
        *outputBuffer = mpResample->resample_buffer;
    }
    return outBytes;
}

ssize_t AmlBluetoothAudioHal::write_l(audio_config_base_t *config, const void* buffer, size_t bytes) {
    static long int testFilePosition = 0;
    const void *wrBuff = NULL;
    size_t bytesWritten = 0;
    size_t sent = 0;
    size_t inChannels = audio_channel_count_from_out_mask(config->channel_mask);
    size_t inSampleBytes = audio_bytes_per_sample(config->format);
    size_t inFrames = bytes / (inSampleBytes * inChannels);

    // For debug data.
    aml_audio_read_audio_data_by_file(BT_TEST_AUDIO_FILE_PATH, BT_TEST_AUDIO_FILE_PROP, (char *)buffer, bytes, &testFilePosition);
    if (mIsMute) {
        memset((void *)buffer, 0, bytes);
    }

    ssize_t resampleBytes = resampleProcess(config, buffer, inFrames, &wrBuff);
    if (resampleBytes < 0) {
        return bytes;
    }

    ssize_t outBytes = dataProcess(config, wrBuff, resampleBytes);
    if (outBytes < 0) {
        return bytes;
    }

    if (!stateProcess(config, inFrames)) {
        notifyMonitor();
        return bytes;
    }

    dumpData(mpBuffConvert, outBytes);
    checkAudioMute(&mBtCapabilityCfg, mpBuffConvert, outBytes);
    uint64_t write_enter_time_us = aml_audio_get_systime();
    while (bytesWritten < outBytes) {
        size_t need_write = outBytes - bytesWritten;

        if (getprop_bool(BT_TEST_SINK_DEVICE_LATENCY_PROP)) {
            int maxVal = 0;
            int firstIdx = -1;
            // Latency check for output. Threshold 0 as requested by user.
            bool isBeep = checkNonSilentFrame((char *)mpBuffConvert + bytesWritten, need_write, 0 /* threshold */, &maxVal, &firstIdx);
            if (isBeep) {
                if (!mTestStartIsBeepData) {
                    mTestStartIsBeepData = true;
                    int offsetMs = firstIdx * 1000 / mBtCapabilityCfg.sample_rate;
                    uint64_t now = aml_audio_get_systime();
                    mTestStartTimeUs = now + offsetMs * 1000;
                    if (adev->debug_flag) {
                        AM_LOGD("beep start, write_size:%zu, offset:%d ms, maxVal:%d", need_write, offsetMs, maxVal);
                    }
                }
            } else {
                mTestStartIsBeepData = false;
            }
        }

        notifyMonitor(true);
        uint64_t writeStartTimeUs = aml_audio_get_systime();
        sent = WriteData((char *)mpBuffConvert + bytesWritten, need_write);
        uint64_t writeStopTimeUs = aml_audio_get_systime();
        uint64_t writeDataTimeMs = (writeStopTimeUs - writeStartTimeUs) / USEC_PER_MSEC;
        if ((adev->debug_flag && writeDataTimeMs > 1) || writeDataTimeMs > 40) {
            /* Debug the time of write data to policy and the time of the write_data */
            uint64_t data_time_ms = need_write / (mBtCapabilityCfg.sample_rate * audio_bytes_per_sample(mBtCapabilityCfg.format)
                * audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask) / MSEC_PER_SEC);
            AM_LOGD("%s write:%zu sent:%zu total:%zu write_time: %" PRIu64 " ms data_time: %" PRIu64 " ms", btDev2Str(mDevice),
                need_write, sent, outBytes, writeDataTimeMs, data_time_ms);
        }
        notifyMonitor();
        bytesWritten += sent;
        /* The cache of BT stack is about 40ms data, and exit from writing data
         * after timeout of 64ms here. */
        if (bytesWritten < outBytes &&
            (writeStopTimeUs - write_enter_time_us) > BT_WRITE_DATE_TIME_OUT_MS * USEC_PER_MSEC) {
            AM_LOGW("%s WriteData timeout: %" PRIu64 " ms, quit now.", btDev2Str(mDevice),
                (writeStopTimeUs - write_enter_time_us) / USEC_PER_MSEC);
            break;
        }
    }
    return bytes;
}

ssize_t AmlBluetoothAudioHal::write(audio_config_base_t *config, const void* buffer, size_t bytes) {
    size_t inFrameSize = audio_channel_count_from_out_mask(config->channel_mask) * audio_bytes_per_sample(config->format);
    uint32_t oneMsData = inFrameSize * config->sample_rate / MSEC_PER_SEC;
    uint32_t dateLenMs = bytes / oneMsData;
    const uint32_t periodTimeMs = 32;
    const uint32_t periodTimeSize = oneMsData * periodTimeMs;

    if (bytes == 0) {
        AM_LOGW("%s bytes is 0", btDev2Str(mDevice));
        return -1;
    }
    R_CHECK_POINTER_LEGAL(-1, config, "%s", btDev2Str(mDevice));
    R_CHECK_POINTER_LEGAL(-1, buffer, "%s", btDev2Str(mDevice));

    uint32_t writtenSize = 0;
    while (bytes > writtenSize) {
        uint32_t remainSize = bytes - writtenSize;
        size_t sent = remainSize;
        if (remainSize > periodTimeMs * oneMsData) {
            sent = periodTimeSize;
        }
        /*coverity[sleep]*/
        write_l(config, (char *)buffer + writtenSize, sent);
        AM_LOGV("%s writtenSize:%d, remainSize:%d, sent:%zu", btDev2Str(mDevice), writtenSize, remainSize, sent);
        writtenSize += sent;
    }
    return writtenSize;
}

ssize_t AmlBluetoothAudioHal::read(audio_config_base_t *config, void* buffer, size_t bytes) {
    size_t sent = 0;
    sent = ReadData(buffer, bytes);
    return sent;
}

uint32_t AmlBluetoothAudioHal::getLatency() {
    uint64_t remoteDelayReportNs = 0;
    /* Some BT devices(eg: Xiaomi Air2) will change the latency after the connection is successful,
     * causing Youtube playback fail. */
    if (mLatencyNs == BT_LATENCY_INVALID_NS) {
        uint64_t absorbedBytes = 0;
        struct timespec absorbedTimestamp = {};
        bool success = GetPresentationPosition(&remoteDelayReportNs, &absorbedBytes, &absorbedTimestamp);
        if (!success || remoteDelayReportNs == 0) {
            mLatencyNs = BT_DEFAULT_LATENCY_NS;
        } else {
            mLatencyNs = remoteDelayReportNs;
        }
        AM_LOGI("%s success:%d report_latency:%" PRIu64" ms, latency:%" PRIu64" ms", btDev2Str(mDevice), success,
            remoteDelayReportNs / NSEC_PER_MSEC, mLatencyNs / NSEC_PER_MSEC);
    }
    remoteDelayReportNs = mLatencyNs;
    return static_cast<uint32_t>(remoteDelayReportNs / NSEC_PER_MSEC + BT_STATIC_DELAY_MS);
}

static std::unordered_map<std::string, std::string> ParseAudioParams(const std::string& params) {
    std::vector<std::string> segments = android::base::Split(params, ";");
    std::unordered_map<std::string, std::string> paramsMap;
    for (const auto& segment : segments) {
        if (segment.length() == 0) {
            continue;
        }
        std::vector<std::string> kv = android::base::Split(segment, "=");
        if (kv[0].empty()) {
            //AM_LOGD("Invalid audio parameter: ", segment.char());
            continue;
        }
        paramsMap[kv[0]] = (kv.size() > 1 ? kv[1] : "");
    }
    return paramsMap;
}

int32_t AmlBluetoothAudioHal::setParameters(const char *kvpairs) {
    std::unordered_map<std::string, std::string> params = ParseAudioParams(kvpairs);
    if (params.empty())
        return 0;

    if (params.find("A2dpSuspended") != params.end()) {
        if (params["A2dpSuspended"] == "true") {
            if (GetState() != BluetoothStreamState::DISABLED)
                Stop();
        } else {
            if (GetState() == BluetoothStreamState::DISABLED)
                SetState(BluetoothStreamState::STANDBY);
        }
    }
    if (params["closing"] == "true") {
        if (GetState() != BluetoothStreamState::DISABLED) {
            Stop();
        }
    }
    return 0;
}

int32_t AmlBluetoothAudioHal::dump(int fd) {
    uint32_t sampleRate = mBtCapabilityCfg.sample_rate ? mBtCapabilityCfg.sample_rate : 48000;
    dprintf(fd, "------------ [AM_HAL][bt_device: %s] ------------------------------------\n", btDev2Str(mDevice));
    dprintf(fd, "-[AML_HAL]      out_rate      : %10d     |     out_ch           :%10d\n", mBtCapabilityCfg.sample_rate,
        audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask));
    dprintf(fd, "-[AML_HAL]      outFormat     : %10s     |     curState         :%10s\n",
        audioFormat2Str(mBtCapabilityCfg.format), streamState2String(GetState()));
    dprintf(fd, "-[AML_HAL]      mLatencyNs    : %" PRIu64" ms\n", mLatencyNs / NSEC_PER_MSEC);
    dprintf(fd, "-[AML_HAL]      mIsMute       : %10d     |     mutePlayTime     :%" PRIu64" ms\n",
        mIsMute, (mSilentFrames * 1000) / sampleRate);
    if (mpResample) {
        audio_resample_config_t *config = &mpResample->resample_config;
        dprintf(fd, "-[AML_HAL] mpResample in_sr     : %10d     |     out_sr           :%10d\n", config->input_sr, config->output_sr);
        dprintf(fd, "-[AML_HAL] mpResample ch        : %10d     |     type             :%10d\n", config->channels, mpResample->resample_type);
    }
    return 0;
}

class AmlBluetoothAudioHalManager {
public:
    AmlBluetoothAudioHalManager(struct aml_audio_device *dev) : adev(dev) {
        mBtDeviceMutexs = {
            {AUDIO_DEVICE_OUT_BLUETOOTH_A2DP, std::make_shared<std::mutex>()},
            {AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES, std::make_shared<std::mutex>()},
            {AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER, std::make_shared<std::mutex>()},
            {AUDIO_DEVICE_OUT_HEARING_AID, std::make_shared<std::mutex>()},
            {AUDIO_DEVICE_OUT_BLE_HEADSET, std::make_shared<std::mutex>()},
            {AUDIO_DEVICE_OUT_BLE_SPEAKER, std::make_shared<std::mutex>()},
            {AUDIO_DEVICE_OUT_BLE_BROADCAST, std::make_shared<std::mutex>()},
            {AUDIO_DEVICE_IN_BLE_HEADSET, std::make_shared<std::mutex>()}
        };
    }

    int32_t open(audio_devices_t device) {
        auto deviceIt = mBtDeviceMutexs.find(device);
        if (deviceIt == mBtDeviceMutexs.end()) {
            AM_LOGE("%s is not supported device", audioDevType2Str(device));
            return -1;
        }
        lock_guard<mutex> lock(*mBtDeviceMutexs[device]);
        auto it = mDevices.find(device);
        if (it != mDevices.end()) {
            AM_LOGW("%s is already open", audioDevType2Str(device));
            return 0;
        }
        mDevices[device] = make_shared<AmlBluetoothAudioHal>(adev, device);
        return mDevices[device]->open();
    }

    int32_t close(audio_devices_t device) {
        lock_guard<mutex> lock(*mBtDeviceMutexs[device]);
        auto it = mDevices.find(device);
        if (it == mDevices.end()) {
            AM_LOGW("%s is already close", audioDevType2Str(device));
            return 0;
        }
        int32_t ret = 0;
        ret = it->second->close();
        mDevices.erase(device);
        return ret;
    }

    int32_t setMute(audio_devices_t device, bool isMute) {
        auto deviceIt = mBtDeviceMutexs.find(device);
        if (deviceIt == mBtDeviceMutexs.end()) {
            AM_LOGE("%s is not supported device", audioDevType2Str(device));
            return -1;
        }
        lock_guard<mutex> lock(*mBtDeviceMutexs[device]);
        auto it = mDevices.find(device);
        if (it == mDevices.end()) {
            return 0;
        }
        return it->second->setMute(isMute);
    }

    ssize_t write(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes) {
        lock_guard<mutex> lock(*mBtDeviceMutexs[device]);
        auto it = mDevices.find(device);
        if (it == mDevices.end()) {
            if (adev->debug_flag) {
                AM_LOGD("%s disconnected", audioDevType2Str(device));
            }
            return 0;
        }
        return it->second->write(config, buffer, bytes);
    }

    ssize_t read(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes) {
        lock_guard<mutex> lock(*mBtDeviceMutexs[device]);
        auto it = mDevices.find(device);
        if (it == mDevices.end()) {
            if (adev->debug_flag) {
                AM_LOGD("%s disconnected", audioDevType2Str(device));
            }
            return 0;
        }
        return it->second->read(config, buffer, bytes);
    }

    uint32_t getLatency(audio_devices_t device) {
        lock_guard<mutex> lock(*mBtDeviceMutexs[device]);
        auto it = mDevices.find(device);
        if (it == mDevices.end()) {
            if (adev->debug_flag) {
                AM_LOGD("%s disconnected", audioDevType2Str(device));
            }
            return BT_DEFAULT_LATENCY_NS / NSEC_PER_MSEC;
        }
        return it->second->getLatency();
    }

    int setParameters(audio_devices_t device, const char *kvpairs) {
        lock_guard<mutex> lock(*mBtDeviceMutexs[device]);
        auto it = mDevices.find(device);
        if (it == mDevices.end()) {
            return 0;
        }
        return it->second->setParameters(kvpairs);
    }

    int dump(int fd) {
        dprintf(fd, "------------ [AM_HAL][bt devices dump] --------------------------------\n");
        for (auto& pair : mBtDeviceMutexs) {
            audio_devices_t device = pair.first;
            lock_guard<mutex> lock(*(pair.second));
            auto it = mDevices.find(device);
            if (it == mDevices.end()) {
                continue;
            }
            it->second->dump(fd);
        }
        return 0;
    }

private:
    map<audio_devices_t, shared_ptr<AmlBluetoothAudioHal>> mDevices;
    map<audio_devices_t, shared_ptr<mutex>> mBtDeviceMutexs;
    struct aml_audio_device *adev;
};

static mutex g_btManagerMutex;
static AmlBluetoothAudioHalManager *g_pAmlBluetoothAudioHalManager;

int32_t aml_bluetooth_audio_adev_open(struct aml_audio_device *dev) {
    lock_guard<mutex> lock(g_btManagerMutex);
    if (g_pAmlBluetoothAudioHalManager == nullptr) {
        g_pAmlBluetoothAudioHalManager = new AmlBluetoothAudioHalManager(dev);
    }
    return 0;
}

int32_t aml_bluetooth_audio_adev_close() {
    lock_guard<mutex> lock(g_btManagerMutex);
    if (g_pAmlBluetoothAudioHalManager) {
        delete g_pAmlBluetoothAudioHalManager;
        g_pAmlBluetoothAudioHalManager = nullptr;
    }
    return 0;
}

int32_t aml_bluetooth_audio_open(audio_devices_t device) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->open(device);
}

int32_t aml_bluetooth_audio_close(audio_devices_t device) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->close(device);
}

int32_t aml_bluetooth_audio_set_mute(audio_devices_t device, bool isMute) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->setMute(device, isMute);
}

ssize_t aml_bluetooth_audio_write(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->write(device, config, buffer, bytes);
}

ssize_t aml_bluetooth_audio_read(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->read(device, config, buffer, bytes);
}

uint32_t aml_bluetooth_audio_get_latency(audio_devices_t device) {
    R_CHECK_POINTER_LEGAL(0, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->getLatency(device);
}

int32_t aml_bluetooth_audio_set_parameters (audio_devices_t device, const char *kvpairs) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->setParameters(device, kvpairs);
}

int32_t aml_bluetooth_audio_dump(int fd) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->dump(fd);
}

