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
#include <algorithm>
#include <shared_mutex>
#include <cutils/properties.h>
#include <android-base/strings.h>
#include <audio_utils/primitives.h>
#include <audio_utils/resampler.h>
#ifdef AML_BOARD_COMPILE_AOSP_TYPE
#include <android_media_audio.h>
#endif

#include "audio_bt_hal.h"
#include "audio_bt_hw.h"
#include "aml_audio_resampler.h"


extern "C" {
#include "audio_hw_utils.h"
#include "aml_audio_stream.h"
#include "aml_audio_timer.h"
#include "aml_stream_manager.h"
#include "alsa_config_parameters.h"
}

using namespace std;
using android::bluetooth::audio::aidl::BluetoothAudioPortAidl;

#define BT_RING_BUFFER_DELAY_TIME_MS              (64)
#define BT_IO_TIMEOUT_RESET_MS                    (300)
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

static bool g_bScoManagedByAudio = false;
static bool g_bHfpSoftwareEnable = false;
static const char *btDev2Str(audio_devices_t device) {
    switch (device) {
        case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP:
            return "O_A2dp";
        case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES:
            return "O_A2dpHdp";
        case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER:
            return "O_A2dpSpk";
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO:
            return "O_SCO";
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET:
            return "O_ScoHeadset";
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT:
            return "O_ScoCarkit";
        case AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET:
            return "I_ScoHeadset";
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

class AmlBluetoothAudioHalManager;
bool aml_bluetooth_audio_is_peer_output_standby(audio_devices_t device);
class AmlBluetoothAudioHal : public BluetoothAudioPortAidl {
public:
    AmlBluetoothAudioHal(struct aml_audio_device *dev, audio_devices_t device);
    virtual ~AmlBluetoothAudioHal();
    virtual int32_t open();
    virtual int32_t close();
    virtual int32_t setMute(bool isMute);
    virtual ssize_t write(struct audio_config_base *config, void* buffer, size_t bytes);
    virtual ssize_t read(struct audio_config_base *config, void* buffer, size_t bytes);
    uint32_t getLatency();
    virtual int setParameters (const char *kvpairs);
    virtual char *getParameters(const char *keys);
    virtual int32_t dump(int fd);

    virtual void AudioConfigurationChangedHandler(uint16_t cookie);
    void LowLatencyModeAllowedHandler(uint16_t cookie, bool allowed);

protected:
    int32_t standby();
    int32_t resume();

    bool waitStatus(const char *caller);
    virtual ssize_t writeAudioData(char *data, size_t bytes);
    virtual ssize_t readAudioData(char *data, size_t bytes);

    void dumpData(const void *buffer, size_t size);
    void notifyMonitor(bool isActive = false);
    void monitorThread();
    bool stateProcess(audio_config_base_t *config, size_t inFrames);
    ssize_t dataProcess(audio_config_base_t *config, const void *buffer, size_t bytes);
    ssize_t resampleProcess(audio_config_base_t *inputCfg,
        const void *buffer, size_t inFrames, const void **outputBuffer);

    size_t getChannelCount(audio_channel_mask_t mask) const {
        return audio_is_input_device(mDevice)
            ? audio_channel_count_from_in_mask(mask)
            : audio_channel_count_from_out_mask(mask);
    }

    void checkAudioMute(const struct audio_config *config, const void *buffer, size_t bytes);

    bool checkNonSilentFrame(const void *buffer, size_t bytes, int threshold, int* maxParam = nullptr, int* firstFrameIdx = nullptr);
    void checkMicBeepDataThread();
    int32_t getAudioConfig();

    struct aml_audio_device *adev;
    audio_devices_t mDevice;
    mutex mStateLock;
    audio_config mBtCapabilityCfg;
    struct resampler_itfe *mpResample = nullptr;
    uint32_t mResampleInRate = 0;
    uint32_t mResampleOutRate = 0;
    size_t mResampleChannels = 0;
    int16_t *mResamplerInBuf = nullptr;
    size_t mResamplerInBufSizeInFrames = 0;
    size_t mResamplerInFrames = 0;
    int16_t *mResampleOutBuf = nullptr;
    size_t mResampleOutBufSizeInFrames = 0;
    char *mResampleFormatBuf = nullptr;
    size_t mResampleFormatBufSize = 0;
    bool mIsEnable = true;
    uint64_t mStartWriteTimeUs;
    uint64_t mLastWriteTimeUs;
    uint64_t mframeWriteSum;
    char *mpBuffConvert;
    size_t mBuffSizeConvert;
    BluetoothStreamState mBtState;
    uint64_t mLatencyNs;
    bool mIsDataActive;
    uint32_t mMonitorTimeoutMs;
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

class AmlBluetoothHfpAudioHal : public AmlBluetoothAudioHal {
public:
    AmlBluetoothHfpAudioHal(struct aml_audio_device *dev, audio_devices_t device);
    virtual ~AmlBluetoothHfpAudioHal();
    int32_t open() override;
    int32_t close() override;
    int32_t setMute(bool isMute) override;
    int setParameters(const char *kvpairs) override;
    char *getParameters(const char *keys) override;
    void AudioConfigurationChangedHandler(uint16_t cookie) override;
    ssize_t write(struct audio_config_base *config, void* buffer, size_t bytes) override;
    ssize_t read(struct audio_config_base *config, void* buffer, size_t bytes) override;

protected:
    ssize_t writeAudioData(char *data, size_t bytes) override;
    ssize_t readAudioData(char *data, size_t bytes) override;

private:
    void closeScoAlsaDevice();

    struct pcm *mpHfpScoOutPcm = nullptr;
    struct pcm *mpHfpScoInPcm = nullptr;
    struct pcm_config mScoPcmConfig;
    mutex mHfpScoOutPcmLock;
    mutex mHfpScoInPcmLock;
};

AmlBluetoothAudioHal::AmlBluetoothAudioHal(
    struct aml_audio_device *dev, audio_devices_t device) :
        adev(dev), mDevice(device), mBtCapabilityCfg{}, mpResample(nullptr), mStartWriteTimeUs(0), mLastWriteTimeUs(0),
        mframeWriteSum(0), mpBuffConvert(nullptr), mBuffSizeConvert(0), mBtState(BluetoothStreamState::UNKNOWN),
        mLatencyNs(BT_LATENCY_INVALID_NS), mIsDataActive(false), mMonitorTimeoutMs(BT_RING_BUFFER_DELAY_TIME_MS), mExitMonitorThread(false), mIsOpended(false),
        mTestStartTimeUs(0), mTestStartIsBeepData(false), mTestStopIsBeepData(false), mExitCheckMicThread(false) {
}

AmlBluetoothAudioHal::~AmlBluetoothAudioHal() {
    if (mpResample) {
        release_resampler(mpResample);
        mpResample = nullptr;
    }
    if (mResamplerInBuf) {
        free(mResamplerInBuf);
        mResamplerInBuf = nullptr;
        mResamplerInBufSizeInFrames = 0;
    }
    if (mResampleOutBuf) {
        free(mResampleOutBuf);
        mResampleOutBuf = nullptr;
        mResampleOutBufSizeInFrames = 0;
    }
    if (mResampleFormatBuf) {
        free(mResampleFormatBuf);
        mResampleFormatBuf = nullptr;
        mResampleFormatBufSize = 0;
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
        size_t sampleBytes = audio_bytes_per_sample(mBtCapabilityCfg.format);
        size_t channelCount = getChannelCount(mBtCapabilityCfg.channel_mask);
        sprintf(acFilePathStr, "/data/vendor/audiohal/%s_%d_%zuC_%zuB.pcm", btDev2Str(mDevice),
            mBtCapabilityCfg.sample_rate, channelCount, sampleBytes);
        aml_dump_audio_bitstreams(acFilePathStr, buffer, size);
    }
}

void AmlBluetoothAudioHal::notifyMonitor(bool isActive) {
    unique_lock<mutex> _lock(mMonitorThreadLock);
    mIsDataActive = isActive;
    mMonitorThreadCond.notify_one();
}

void AmlBluetoothAudioHal::monitorThread() {
    bool isStandby = true;
    AM_LOGI("%s Start monitoring the data rate+++", btDev2Str(mDevice));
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
                timeoutMs = mMonitorTimeoutMs;
                if (mIsDataActive) {
                    timeoutMs = BT_IO_TIMEOUT_RESET_MS; // 300ms
                }
                timeNs = aml_audio_get_systime_ns();
                ret = mMonitorThreadCond.wait_for(_lock, chrono::milliseconds(timeoutMs));
            }
            if (timeoutMs == BT_IO_TIMEOUT_RESET_MS) {
                AM_LOGV("%s active IO elapsed time: %" PRIu64 " ms", btDev2Str(mDevice),
                    (aml_audio_get_systime_ns() - timeNs) / NSEC_PER_MSEC);
            }
        }
        if ((ret == cv_status::timeout) && mExitMonitorThread == false) {
            AM_LOGI("%s mIsEnable:%d timeout:%d(%d) state:%s need standby", btDev2Str(mDevice),
                mIsEnable, (ret == cv_status::timeout), timeoutMs, streamState2String(mBtState));
            if (mBtState != BluetoothStreamState::STANDBY) {
                standby();
            }
            isStandby = true;
        } else {
            isStandby = (mBtState != BluetoothStreamState::STARTED && mBtState != BluetoothStreamState::STARTING) ? true : false;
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

int32_t AmlBluetoothAudioHal::getAudioConfig() {
    if (!LoadAudioConfig(&mBtCapabilityCfg)) {
        AM_LOGE("%s LoadAudioConfig fail", btDev2Str(mDevice));
        return -1;
    }
    if (audio_is_bluetooth_sco_device(mDevice)) {
    }
    AM_LOGI("%s rate:%d, format:%s, ch:%zu", btDev2Str(mDevice), mBtCapabilityCfg.sample_rate,
        audioFormat2Str(mBtCapabilityCfg.format), getChannelCount(mBtCapabilityCfg.channel_mask));
    return 0;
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

    mMonitorThread = thread(&AmlBluetoothAudioHal::monitorThread, this);
    mExitCheckMicThread = false;

    if (getprop_bool(BT_TEST_SINK_DEVICE_LATENCY_PROP)) {
        mCheckMicThread = thread(&AmlBluetoothAudioHal::checkMicBeepDataThread, this);
    }
    getAudioConfig();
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
    Stop();
    TearDown();
    if (mpResample) {
        release_resampler(mpResample);
        mpResample = nullptr;
    }
    mResampleInRate = 0;
    mResampleOutRate = 0;
    mResampleChannels = 0;
    mResamplerInFrames = 0;
    AM_LOGI("%s", btDev2Str(mDevice));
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
        unique_lock<mutex> l(mStateLock, std::try_to_lock);
        if (!l.owns_lock()) {
            AM_LOGI("%s skip resume, state lock is busy", btDev2Str(mDevice));
            return 0;
        }
        if (Start()) {
            BluetoothStreamState curStatus = GetState();
            AM_LOGI("%s status: %s -> %s Resume %s", btDev2Str(mDevice), streamState2String(mBtState), streamState2String(curStatus),
                (curStatus == BluetoothStreamState::STARTED) ? "success." : "in progress...");
            mBtState = curStatus;
            if (mBtState == BluetoothStreamState::STARTED) {
                mframeWriteSum = 0;
                mStartWriteTimeUs = aml_audio_get_systime();
                AM_LOGI("%s starting success ----------->", btDev2Str(mDevice));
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
        lock_guard<mutex> l(mStateLock);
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
    int64_t dataDeltaTimeUs = (int64_t)inFrames * USEC_PER_SEC / mBtCapabilityCfg.sample_rate - writeDeltaTimeUs;
    mLastWriteTimeUs = curWriteTimeUs;

    auto updatePresentationPosition = [&]() {
        mframeWriteSum = 0;
        mStartWriteTimeUs = curWriteTimeUs;
        ALOGI("[stateProcess:%d] %s starting success ----------->", __LINE__, btDev2Str(mDevice));
    };
    if (mBtState != curState) {
        AM_LOGI("%s state changed: %s -> %s", btDev2Str(mDevice),  streamState2String(mBtState), streamState2String(curState));
        if (curState == BluetoothStreamState::STARTED) {
            updatePresentationPosition();
        }
        mBtState = curState;
    }
    if (adev->debug_flag) {
        const int64_t frameWriteSumTimeMs = (mframeWriteSum * MSEC_PER_SEC) / mBtCapabilityCfg.sample_rate;
        const int64_t writeDataJitterMs = frameWriteSumTimeMs - (curWriteTimeUs - mStartWriteTimeUs) / USEC_PER_MSEC;
        AM_LOGD("%s frames:%zu interval:%" PRId64 " ms jitter:%" PRId64 " ms count:%" PRIu64 " ms(%" PRIu64 ") ", btDev2Str(mDevice),
            inFrames, writeDeltaTimeUs / USEC_PER_MSEC, writeDataJitterMs, frameWriteSumTimeMs, mframeWriteSum);
    }

    bool peerStandby = aml_bluetooth_audio_is_peer_output_standby(mDevice);
    if (curState == BluetoothStreamState::STARTING || !peerStandby) {
        AM_LOGI("%s drop data, mIsMute:%d peerStandby:%d sleep:%" PRId64 " ms state:%s", btDev2Str(mDevice),
            mIsMute, peerStandby, dataDeltaTimeUs / USEC_PER_MSEC, streamState2String(curState));
        if (dataDeltaTimeUs > 0) {
            //After every sleeping 2ms, monitor the mBtState of BT_stack
            while (dataDeltaTimeUs > 0) {
                usleep((dataDeltaTimeUs < 2000) ?  dataDeltaTimeUs : 2000);
                mBtState = GetState();
                if (mBtState == BluetoothStreamState::STARTED && peerStandby) {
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
    size_t intermediateBytes = inFrames * inChannels * outSampleBytes;
    if ((ssize_t)intermediateBytes > reallocSize) {
        reallocSize = intermediateBytes;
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
    size_t channels = audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask);
    if (channels == 0) {
        channels = 1;
    }
    size_t sampleBytes = audio_bytes_per_sample(mBtCapabilityCfg.format);
    if (sampleBytes == 0) {
        sampleBytes = sizeof(int16_t);
    }
    size_t frameSize = channels * sampleBytes;
    ssize_t outBytes = inFrames * frameSize;
    *outputBuffer = buffer;

    if (inputCfg->sample_rate == mBtCapabilityCfg.sample_rate || mBtCapabilityCfg.sample_rate == 0) {
        return outBytes;
    }

    uint32_t inRate = inputCfg->sample_rate;
    uint32_t outRate = mBtCapabilityCfg.sample_rate;
    if (inRate == 0 || outRate == 0) {
        return outBytes;
    }

    if (mpResample == nullptr || mResampleInRate != inRate ||
        mResampleOutRate != outRate || mResampleChannels != channels) {
        if (mpResample != nullptr) {
            release_resampler(mpResample);
            mpResample = nullptr;
        }
        int ret = create_resampler(inRate, outRate, channels, RESAMPLER_QUALITY_DEFAULT, NULL, &mpResample);
        if (ret != 0 || mpResample == nullptr) {
            AM_LOGE("%s create_resampler failed: ret=%d, %d -> %d, ch:%zu", btDev2Str(mDevice), ret, inRate, outRate, channels);
            return outBytes;
        }
        mResampleInRate = inRate;
        mResampleOutRate = outRate;
        mResampleChannels = channels;
        mResamplerInFrames = 0;
        AM_LOGI("%s resampler created: %d -> %d, ch:%zu", btDev2Str(mDevice), inRate, outRate, channels);
    }

    size_t in16FrameSize = channels * sizeof(int16_t);
    size_t totalInFrames = mResamplerInFrames + inFrames;
    if (mResamplerInBufSizeInFrames < totalInFrames) {
        int16_t *newBuf = (int16_t *)realloc(mResamplerInBuf, totalInFrames * in16FrameSize);
        if (!newBuf) {
            AM_LOGE("%s realloc mResamplerInBuf failed", btDev2Str(mDevice));
            return outBytes;
        }
        mResamplerInBuf = newBuf;
        mResamplerInBufSizeInFrames = totalInFrames;
    }

    // Android native resampler (create_resampler) only supports 16-bit PCM (int16_t).
    // Conversion 1 (Input down-conversion): If the stream format is 32-bit or 24-bit PCM,
    // convert it down to 16-bit PCM before feeding into the resampler input buffer.
    int16_t *dst16 = mResamplerInBuf + mResamplerInFrames * channels;
    size_t sampleCount = inFrames * channels;
    if (mBtCapabilityCfg.format == AUDIO_FORMAT_PCM_16_BIT) {
        memcpy(dst16, buffer, inFrames * in16FrameSize);
    } else if (mBtCapabilityCfg.format == AUDIO_FORMAT_PCM_32_BIT) {
        memcpy_to_i16_from_i32(dst16, (const int32_t *)buffer, sampleCount);
    } else if (mBtCapabilityCfg.format == AUDIO_FORMAT_PCM_24_BIT_PACKED) {
        memcpy_to_i16_from_p24(dst16, (const uint8_t *)buffer, sampleCount);
    } else {
        AM_LOGW("%s not support format:%#x for resample", btDev2Str(mDevice), mBtCapabilityCfg.format);
        return outBytes;
    }
    mResamplerInFrames = totalInFrames;

    size_t outCapacityFrames = (mResamplerInFrames * outRate / inRate) + 32;
    if (mResampleOutBufSizeInFrames < outCapacityFrames) {
        int16_t *newBuf = (int16_t *)realloc(mResampleOutBuf, outCapacityFrames * in16FrameSize);
        if (!newBuf) {
            AM_LOGE("%s realloc mResampleOutBuf failed", btDev2Str(mDevice));
            return outBytes;
        }
        mResampleOutBuf = newBuf;
        mResampleOutBufSizeInFrames = outCapacityFrames;
    }

    size_t inFramesToProcess = mResamplerInFrames;
    size_t outFramesProduced = outCapacityFrames;
    mpResample->resample_from_input(mpResample,
                                    mResamplerInBuf, &inFramesToProcess,
                                    mResampleOutBuf, &outFramesProduced);
    if (mResamplerInFrames > inFramesToProcess) {
        mResamplerInFrames -= inFramesToProcess;
        memmove(mResamplerInBuf,
                mResamplerInBuf + inFramesToProcess * channels,
                mResamplerInFrames * in16FrameSize);
    } else {
        mResamplerInFrames = 0;
    }

    if (outFramesProduced == 0) {
        *outputBuffer = mResampleOutBuf;
        return 0;
    }

    if (mBtCapabilityCfg.format == AUDIO_FORMAT_PCM_16_BIT) {
        *outputBuffer = mResampleOutBuf;
        return outFramesProduced * in16FrameSize;
    }

    // Conversion 2 (Output up-conversion): Since native resampler produces 16-bit PCM,
    // if target BT format is 32-bit or 24-bit, convert resampled 16-bit PCM back to the
    // target bit-depth into mResampleFormatBuf for writing out.
    size_t finalBytes = outFramesProduced * frameSize;
    if (mResampleFormatBufSize < finalBytes) {
        char *newBuf = (char *)realloc(mResampleFormatBuf, finalBytes);
        if (!newBuf) {
            AM_LOGE("%s realloc mResampleFormatBuf failed", btDev2Str(mDevice));
            return 0;
        }
        mResampleFormatBuf = newBuf;
        mResampleFormatBufSize = finalBytes;
    }

    if (mBtCapabilityCfg.format == AUDIO_FORMAT_PCM_32_BIT) {
        memcpy_to_i32_from_i16((int32_t *)mResampleFormatBuf, mResampleOutBuf, outFramesProduced * channels);
    } else if (mBtCapabilityCfg.format == AUDIO_FORMAT_PCM_24_BIT_PACKED) {
        memcpy_to_p24_from_i16((uint8_t *)mResampleFormatBuf, mResampleOutBuf, outFramesProduced * channels);
    } else {
        *outputBuffer = mResampleOutBuf;
        return outFramesProduced * in16FrameSize;
    }

    *outputBuffer = mResampleFormatBuf;
    return finalBytes;
}

ssize_t AmlBluetoothAudioHal::write(audio_config_base_t *config, void* buffer, size_t bytes) {
    if (bytes == 0) {
        AM_LOGW("%s bytes is 0", btDev2Str(mDevice));
        return -1;
    }
    R_CHECK_POINTER_LEGAL(-1, config, "%s", btDev2Str(mDevice));
    R_CHECK_POINTER_LEGAL(-1, buffer, "%s", btDev2Str(mDevice));

    static long int testFilePosition = 0;
    const void *wrBuff = NULL;
    size_t bytesWritten = 0;
    size_t sent = 0;
    size_t inChannels = audio_channel_count_from_out_mask(config->channel_mask);
    size_t inSampleBytes = audio_bytes_per_sample(config->format);
    if (inChannels == 0 || inSampleBytes == 0) {
        return bytes;
    }
    size_t inFrames = bytes / (inSampleBytes * inChannels);

    // For debug data.
    aml_audio_read_audio_data_by_file(BT_TEST_AUDIO_FILE_PATH, BT_TEST_AUDIO_FILE_PROP, (char *)buffer, bytes, &testFilePosition);
    if (mIsMute) {
        memset((void *)buffer, 0, bytes);
    }

    ssize_t outBytes = dataProcess(config, buffer, bytes);
    if (outBytes <= 0) {
        AM_LOGW("dataProcess outBytes:%zd invalid size, bytes:%zu", outBytes, bytes);
        return bytes;
    }

    wrBuff = mpBuffConvert;
    ssize_t resampleBytes = resampleProcess(config, mpBuffConvert, inFrames, &wrBuff);
    if (resampleBytes <= 0) {
        if (resampleBytes < 0) {
            AM_LOGW("resampleBytes:%zd invalid size, bytes:%zu", resampleBytes, bytes);
        }
        return bytes;
    }
    outBytes = resampleBytes;
    size_t outFrames = outBytes / (audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask) * audio_bytes_per_sample(mBtCapabilityCfg.format));
    uint32_t outDurationMs = outFrames * 1000 / mBtCapabilityCfg.sample_rate;

    if (!stateProcess(config, outFrames)) {
        notifyMonitor();
        return bytes;
    }

    dumpData(wrBuff, outBytes);
    checkAudioMute(&mBtCapabilityCfg, wrBuff, outBytes);

    // The cache of BT stack is about 40ms data, and exit from writing data after timeout of timeoutMs here.
    uint32_t timeoutMs = std::max<uint32_t>(outFrames * 1000 / mBtCapabilityCfg.sample_rate, 40);
    uint64_t write_enter_time_us = aml_audio_get_systime();
    while (bytesWritten < outBytes) {
        size_t need_write = outBytes - bytesWritten;
        if (getprop_bool(BT_TEST_SINK_DEVICE_LATENCY_PROP)) {
            int maxVal = 0;
            int firstIdx = -1;
            // Latency check for output. Threshold 0 as requested by user.
            bool isBeep = checkNonSilentFrame((char *)wrBuff + bytesWritten, need_write, 0 /* threshold */, &maxVal, &firstIdx);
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
        sent = writeAudioData((char *)wrBuff + bytesWritten, need_write);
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
        if (bytesWritten < outBytes &&
            (writeStopTimeUs - write_enter_time_us) > (uint64_t)timeoutMs * USEC_PER_MSEC) {
            AM_LOGW("%s write bt data timeout: %" PRIu64 " ms, write %zu/%zu(%u ms)", btDev2Str(mDevice),
                (writeStopTimeUs - write_enter_time_us) / USEC_PER_MSEC, bytesWritten, outBytes, outDurationMs);
            break;
        }
        usleep(1000);
    }
    return bytes;
}

ssize_t AmlBluetoothAudioHal::read(audio_config_base_t *config, void* buffer, size_t bytes) {
    if (bytes == 0) {
        AM_LOGW("%s bytes is 0", btDev2Str(mDevice));
        return -1;
    }
    R_CHECK_POINTER_LEGAL(-1, config, "%s", btDev2Str(mDevice));
    R_CHECK_POINTER_LEGAL(-1, buffer, "%s", btDev2Str(mDevice));
    size_t inFrameSize = audio_channel_count_from_in_mask(config->channel_mask) * audio_bytes_per_sample(config->format);
    if (inFrameSize == 0) {
        AM_LOGW("%s in config frameSize is 0", btDev2Str(mDevice));
        return bytes;
    }
    size_t inFrames = bytes / inFrameSize;
    uint32_t durationMs = inFrames * 1000 / config->sample_rate;
    if (adev->debug_flag) {
        AM_LOGD("%s bytes:%zu", btDev2Str(mDevice), bytes);
    }

    if (!stateProcess(config, inFrames)) {
        notifyMonitor();
        memset(buffer, 0, bytes);
        return bytes;
    }

    uint32_t timeoutMs = (durationMs > 0 ? durationMs : 10) + 20;
    int maxRetry = timeoutMs;

    size_t readBytes = 0;
    int retryCount = 0;
    while (readBytes < bytes) {
        notifyMonitor(true);
        size_t r = readAudioData((char*)buffer + readBytes, bytes - readBytes);
        notifyMonitor();
        readBytes += r;
        if (readBytes >= bytes) {
            break;
        }
        if (retryCount++ >= maxRetry) {
            AM_LOGW("%s read bt data timeout %ums, read %zu/%zu(%u ms)", btDev2Str(mDevice), timeoutMs, readBytes, bytes, durationMs);
            break;
        }
        usleep(1000);
    }

    if (readBytes < bytes) {
        memset((char*)buffer + readBytes, 0, bytes - readBytes);
        readBytes = bytes;
    }
    if (adev->debug_flag) {
        checkAudioMute(&mBtCapabilityCfg, buffer, readBytes);
    }
    dumpData(buffer, readBytes);
    return readBytes;
}

ssize_t AmlBluetoothAudioHal::readAudioData(char *data, size_t bytes) {
    return ReadData(data, bytes);
}

ssize_t AmlBluetoothAudioHal::writeAudioData(char *data, size_t bytes) {
    return WriteData(data, bytes);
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

void AmlBluetoothAudioHal::AudioConfigurationChangedHandler(uint16_t cookie) {
    if (!in_use()) {
        AM_LOGE("BluetoothAudioPortAidl is not in use");
        return;
    }
    AM_LOGI("%s, cookie=%#x", btDev2Str(mDevice), cookie_);
    getAudioConfig();
}

void AmlBluetoothAudioHal::LowLatencyModeAllowedHandler(uint16_t cookie, bool allowed) {
  if (!in_use()) {
    AM_LOGE("BluetoothAudioPortAidl is not in use");
    return;
  }
  AM_LOGI("%s, cookie=%#x, allowed:%d", btDev2Str(mDevice), cookie_, allowed);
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
    if (params.empty()) {
        return 0;
    }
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

char *AmlBluetoothAudioHal::getParameters(const char *keys) {
    return nullptr;
}

int32_t AmlBluetoothAudioHal::dump(int fd) {
    uint32_t sampleRate = mBtCapabilityCfg.sample_rate ? mBtCapabilityCfg.sample_rate : 48000;
    dprintf(fd, "------------ [AM_HAL][bt_device: %s] ------------------------------------\n", btDev2Str(mDevice));
    dprintf(fd, "-[AML_HAL]          rate      : %10d     |     channel          :%10d\n", mBtCapabilityCfg.sample_rate,
        audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask));
    dprintf(fd, "-[AML_HAL]         format     : %10s     |     curState         :%10s\n",
        audioFormat2Str(mBtCapabilityCfg.format), streamState2String(GetState()));
    dprintf(fd, "-[AML_HAL]      mLatencyNs    : %" PRIu64" ms\n", mLatencyNs / NSEC_PER_MSEC);
    dprintf(fd, "-[AML_HAL]      mIsMute       : %10d     |     mutePlayTime     :%" PRIu64" ms\n",
        mIsMute, (mSilentFrames * 1000) / sampleRate);
    if (mpResample) {
        dprintf(fd, "-[AML_HAL] mpResample in_sr   : %10d     |     out_sr           :%10d\n", mResampleInRate, mResampleOutRate);
        dprintf(fd, "-[AML_HAL] mpResample ch      : %10zu     |\n", mResampleChannels);
    }
    return 0;
}

AmlBluetoothHfpAudioHal::AmlBluetoothHfpAudioHal(struct aml_audio_device *dev, audio_devices_t device)
    : AmlBluetoothAudioHal(dev, device) {
    memset(&mScoPcmConfig, 0, sizeof(struct pcm_config));
    mScoPcmConfig.channels = 1;
    mScoPcmConfig.period_size = audio_is_bluetooth_out_sco_device(device) ? 1024 : DEFAULT_PLAYBACK_PERIOD_SIZE;
    mScoPcmConfig.period_count = PLAYBACK_PERIOD_COUNT;
    mScoPcmConfig.format = PCM_FORMAT_S16_LE;
    mScoPcmConfig.silence_size = LONG_MAX;
    mMonitorTimeoutMs = 128;
}

AmlBluetoothHfpAudioHal::~AmlBluetoothHfpAudioHal() {
    closeScoAlsaDevice();
}

int32_t AmlBluetoothHfpAudioHal::open() {
    AM_LOGI("%s g_bScoManagedByAudio:%d, g_bHfpSoftwareEnable:%d",
        btDev2Str(mDevice), g_bScoManagedByAudio, g_bHfpSoftwareEnable);
    if (g_bScoManagedByAudio) {
        return AmlBluetoothAudioHal::open();
    }
    if (mIsOpended) {
        AM_LOGW("%s is already open", btDev2Str(mDevice));
        return 0;
    }
    if (mBtCapabilityCfg.sample_rate == 0) {
        mBtCapabilityCfg.sample_rate = 8000;
    }
    mBtCapabilityCfg.format = AUDIO_FORMAT_PCM_16_BIT;
    if (audio_is_bluetooth_out_sco_device(mDevice)) {
        mBtCapabilityCfg.channel_mask = AUDIO_CHANNEL_OUT_MONO;
    } else {
        mBtCapabilityCfg.channel_mask = AUDIO_CHANNEL_IN_MONO;
    }
    mIsOpended = true;
    return 0;
}

int32_t AmlBluetoothHfpAudioHal::close() {
    int32_t ret = 0;
    if (g_bScoManagedByAudio) {
        ret = AmlBluetoothAudioHal::close();
    } else {
        if (!mIsOpended) {
            AM_LOGW("%s is already close", btDev2Str(mDevice));
            return 0;
        }
        AM_LOGI("%s", btDev2Str(mDevice));
        mIsOpended = false;
    }
    closeScoAlsaDevice();
    return ret;
}

int32_t AmlBluetoothHfpAudioHal::setMute(bool isMute) {
    int32_t ret = AmlBluetoothAudioHal::setMute(isMute);
    if (isMute) {
        closeScoAlsaDevice();
    }
    return ret;
}

void AmlBluetoothHfpAudioHal::AudioConfigurationChangedHandler(uint16_t cookie) {
    if (g_bScoManagedByAudio) {
        audio_config pre_config = mBtCapabilityCfg;
        AmlBluetoothAudioHal::AudioConfigurationChangedHandler(cookie);
        if (pre_config.sample_rate != mBtCapabilityCfg.sample_rate) {
            closeScoAlsaDevice();
            AM_LOGI("%s, sample_rate changed: %d -> %d", btDev2Str(mDevice), pre_config.sample_rate, mBtCapabilityCfg.sample_rate);
        }
    }
}

char *AmlBluetoothHfpAudioHal::getParameters(const char *keys) {
    R_CHECK_POINTER_LEGAL(nullptr, keys,);
    std::unordered_map<std::string, std::string> params = ParseAudioParams(keys);
    if (params.empty()) {
        return nullptr;
    }

    std::string result;
    if (params.find(AUDIO_PARAMETER_KEY_HFP_SET_SAMPLING_RATE) != params.end()) {
        result += std::string(AUDIO_PARAMETER_KEY_HFP_SET_SAMPLING_RATE) + "=" +
                  std::to_string(mBtCapabilityCfg.sample_rate > 0 ? mBtCapabilityCfg.sample_rate : 8000) + ";";
    }
    if (params.find(AUDIO_PARAMETER_KEY_BT_SCO_WB) != params.end()) {
        result += std::string(AUDIO_PARAMETER_KEY_BT_SCO_WB) + "=" +
                  (mBtCapabilityCfg.sample_rate > 8000 ? "on;" : "off;");
    }
    if (params.find(AUDIO_PARAMETER_KEY_BT_SCO) != params.end()) {
        result += std::string(AUDIO_PARAMETER_KEY_BT_SCO) + "=" +
                  (mBtState == BluetoothStreamState::STARTED ? "on;" : "off;");
    }

    if (!result.empty()) {
        if (result.back() == ';') {
            result.pop_back();
        }
        return strdup(result.c_str());
    }
    return nullptr;
}

int AmlBluetoothHfpAudioHal::setParameters(const char *kvpairs) {
    R_CHECK_POINTER_LEGAL(-1, kvpairs,);
    int ret = AmlBluetoothAudioHal::setParameters(kvpairs);
    std::unordered_map<std::string, std::string> params = ParseAudioParams(kvpairs);

    if (params.find(AUDIO_PARAMETER_KEY_BT_SCO) != params.end()) {
        bool enableHfp = (params[AUDIO_PARAMETER_KEY_BT_SCO] == AUDIO_PARAMETER_VALUE_ON);
        AM_LOGI("%s, enableHfp:%d", btDev2Str(mDevice), enableHfp);
    }
    if (params.find(AUDIO_PARAMETER_KEY_BT_SCO_WB) != params.end()) {
        bool wbs = (params[AUDIO_PARAMETER_KEY_BT_SCO_WB] == AUDIO_PARAMETER_VALUE_ON);
        audio_config pre_config = mBtCapabilityCfg;
        mBtCapabilityCfg.sample_rate = wbs ? 16000 : 8000;
        if (pre_config.sample_rate != mBtCapabilityCfg.sample_rate) {
            closeScoAlsaDevice();
            AM_LOGI("%s, sample_rate changed: %d -> %d", btDev2Str(mDevice), pre_config.sample_rate, mBtCapabilityCfg.sample_rate);
        }
    }
    if (params.find(AUDIO_PARAMETER_KEY_HFP_SET_SAMPLING_RATE) != params.end()) {
        int32_t rate = 8000;
        if (params[AUDIO_PARAMETER_KEY_HFP_SET_SAMPLING_RATE] == "16000") {
            rate = 16000;
        } else if (params[AUDIO_PARAMETER_KEY_HFP_SET_SAMPLING_RATE] == "32000") {
            rate = 32000;
        }
        audio_config pre_config = mBtCapabilityCfg;
        mBtCapabilityCfg.sample_rate = rate;
        if (pre_config.sample_rate != mBtCapabilityCfg.sample_rate) {
            closeScoAlsaDevice();
            AM_LOGI("%s, sample_rate changed: %d -> %d", btDev2Str(mDevice), pre_config.sample_rate, mBtCapabilityCfg.sample_rate);
        }
    }

    return ret;
}

ssize_t AmlBluetoothHfpAudioHal::write(audio_config_base_t *config, void* buffer, size_t bytes) {
    if (g_bScoManagedByAudio) {
        return AmlBluetoothAudioHal::write(config, buffer, bytes);
    }

    if (bytes == 0 || buffer == nullptr || config == nullptr) {
        return bytes;
    }

    size_t inChannels = audio_channel_count_from_out_mask(config->channel_mask);
    size_t inSampleBytes = audio_bytes_per_sample(config->format);
    if (inChannels == 0 || inSampleBytes == 0) {
        return bytes;
    }
    size_t inFrames = bytes / (inSampleBytes * inChannels);
    if (inFrames == 0) {
        return bytes;
    }
    ssize_t convertedBytes = dataProcess(config, buffer, bytes);
    if (convertedBytes <= 0) {
        AM_LOGW("%s dataProcess failed, bytes:%zu", btDev2Str(mDevice), bytes);
        return bytes;
    }

    const void *wrBuff = mpBuffConvert;
    ssize_t outBytes = resampleProcess(config, mpBuffConvert, inFrames, &wrBuff);
    if (outBytes <= 0) {
        return bytes;
    }
    size_t outFrameSize = audio_channel_count_from_out_mask(mBtCapabilityCfg.channel_mask) * audio_bytes_per_sample(mBtCapabilityCfg.format);
    uint32_t outDurationMs = (outBytes  * 1000 / outFrameSize) / mBtCapabilityCfg.sample_rate;

    if (adev->debug_flag) {
        AM_LOGD("%s inBytes:%zu outBytes:%zu(%u ms)", btDev2Str(mDevice), bytes, (size_t)outBytes, outDurationMs);
    }
    dumpData((void *)wrBuff, outBytes);
    size_t writeBytes = 0;
    int retryCount = 0;
    while (writeBytes < (size_t)outBytes) {
        notifyMonitor(true);
        size_t w = writeAudioData((char *)wrBuff + writeBytes, outBytes - writeBytes);
        notifyMonitor();
        writeBytes += w;
        if (writeBytes >= (size_t)outBytes) {
            break;
        }
        if (retryCount++ >= 50) {
            AM_LOGW("%s writeAudioData timeout 100ms, write %zu/%zu(%u ms)", btDev2Str(mDevice),
                writeBytes, (size_t)outBytes, outDurationMs);
            break;
        }
        usleep(2000);
    }
    return bytes;
}

ssize_t AmlBluetoothHfpAudioHal::read(struct audio_config_base *config, void* buffer, size_t bytes) {
    if (g_bScoManagedByAudio) {
        return AmlBluetoothAudioHal::read(config, buffer, bytes);
    } else {
        size_t inFrameSize = audio_channel_count_from_in_mask(config->channel_mask) * audio_bytes_per_sample(config->format);
        uint32_t durationMs = (bytes * 1000 / inFrameSize) / config->sample_rate;
        if (adev->debug_flag) {
            AM_LOGD("I_ScoHeadset bytes:%zu", bytes);
        }
        size_t readBytes = 0;
        int retryCount = 0;
        while (readBytes < bytes) {
            notifyMonitor(true);
            size_t r = readAudioData((char*)buffer + readBytes, bytes - readBytes);
            notifyMonitor();
            readBytes += r;
            if (readBytes >= bytes) {
                break;
            }
            if (retryCount++ >= 50) {
                AM_LOGW("%s readAudioData timeout 100ms, read %zu/%zu(%u ms)", btDev2Str(mDevice), readBytes, bytes, durationMs);
                break;
            }
            usleep(2000);
        }
        if (readBytes > 0) {
            dumpData(buffer, readBytes);
        }
        return readBytes;
    }
}

void AmlBluetoothHfpAudioHal::closeScoAlsaDevice() {
    {
        unique_lock<mutex> _lock(mHfpScoOutPcmLock);
        if (mpHfpScoOutPcm != nullptr) {
            pcm_close(mpHfpScoOutPcm);
            mpHfpScoOutPcm = nullptr;
            AM_LOGI("%s pcm_close hfp out pcm device", btDev2Str(mDevice));
        }
    }
    {
        unique_lock<mutex> _lock(mHfpScoInPcmLock);
        if (mpHfpScoInPcm != nullptr) {
            pcm_close(mpHfpScoInPcm);
            mpHfpScoInPcm = nullptr;
            AM_LOGI("%s pcm_close hfp in pcm device", btDev2Str(mDevice));
        }
    }
    if (mpResample != nullptr) {
        release_resampler(mpResample);
        mpResample = nullptr;
    }
    mResampleInRate = 0;
    mResampleOutRate = 0;
    mResampleChannels = 0;
    mResamplerInFrames = 0;
}

ssize_t AmlBluetoothHfpAudioHal::writeAudioData(char *data, size_t bytes) {
    if (g_bHfpSoftwareEnable) {
        return WriteData(data, bytes);
    } else {
        unique_lock<mutex> _lock(mHfpScoOutPcmLock);
        if (!mpHfpScoOutPcm) {
            unsigned int alsaDevice = alsa_device_update_pcm_index(PORT_PCM, PLAYBACK);
            mScoPcmConfig.rate = mBtCapabilityCfg.sample_rate;
            AM_LOGI("%s pcm_open rate:%d, ch:%d, format:%d", btDev2Str(mDevice), mScoPcmConfig.rate,
                    mScoPcmConfig.channels, mScoPcmConfig.format);
            mpHfpScoOutPcm = pcm_open(adev->card, alsaDevice, PCM_OUT | PCM_MMAP, &mScoPcmConfig);
            if (!pcm_is_ready(mpHfpScoOutPcm)) {
                AM_LOGE("%s cannot open pcm:%s, card:%d, alsa_device:%d", btDev2Str(mDevice),
                        pcm_get_error(mpHfpScoOutPcm), adev->card, alsaDevice);
                pcm_close(mpHfpScoOutPcm);
                mpHfpScoOutPcm = nullptr;
                return bytes;
            }
        }
        R_CHECK_POINTER_LEGAL(bytes, mpHfpScoOutPcm, "mpHfpScoOutPcm is null")
        ssize_t ret = pcm_write(mpHfpScoOutPcm, data, bytes);
        if (ret < 0) {
            AM_LOGE("pcm_write failed, err:%s", strerror(errno));
            return bytes;
        }
        return bytes;
    }
}

ssize_t AmlBluetoothHfpAudioHal::readAudioData(char *data, size_t bytes) {
    if (g_bHfpSoftwareEnable) {
        return ReadData(data, bytes);
    } else {
        unique_lock<mutex> _lock(mHfpScoInPcmLock);
        if (!mpHfpScoInPcm) {
            unsigned int alsaDevice = alsa_device_update_pcm_index(PORT_PCM, CAPTURE);
            mScoPcmConfig.rate = mBtCapabilityCfg.sample_rate;
            AM_LOGI("%s pcm_open rate:%d, ch:%d, format:%d", btDev2Str(mDevice), mScoPcmConfig.rate,
                    mScoPcmConfig.channels, mScoPcmConfig.format);
            mpHfpScoInPcm = pcm_open(adev->card, alsaDevice, PCM_IN | PCM_MMAP, &mScoPcmConfig);
            if (!pcm_is_ready(mpHfpScoInPcm)) {
                AM_LOGE("%s cannot open pcm:%s, card:%d, alsa_device:%d", btDev2Str(mDevice),
                        pcm_get_error(mpHfpScoInPcm), adev->card, alsaDevice);
                pcm_close(mpHfpScoInPcm);
                mpHfpScoInPcm = nullptr;
                return bytes;
            }
        }
        R_CHECK_POINTER_LEGAL(bytes, mpHfpScoInPcm, "mpHfpScoInPcm is null")
        int ret = pcm_readi(mpHfpScoInPcm, data, pcm_bytes_to_frames(mpHfpScoInPcm, bytes));
        if (ret < 0) {
            AM_LOGE("pcm_readi failed, err:%s", strerror(errno));
            return 0;
        }
        return pcm_frames_to_bytes(mpHfpScoInPcm, ret);
    }
}

class AmlBluetoothAudioHalManager {
public:
    AmlBluetoothAudioHalManager(struct aml_audio_device *dev) : adev(dev) {
        mBtDeviceMutexs = {
            {AUDIO_DEVICE_OUT_BLUETOOTH_A2DP, std::make_shared<std::shared_mutex>()},
            {AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET, std::make_shared<std::shared_mutex>()},
            {AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET, std::make_shared<std::shared_mutex>()},
            {AUDIO_DEVICE_OUT_HEARING_AID, std::make_shared<std::shared_mutex>()},
            {AUDIO_DEVICE_OUT_BLE_SPEAKER, std::make_shared<std::shared_mutex>()},
            {AUDIO_DEVICE_OUT_BLE_BROADCAST, std::make_shared<std::shared_mutex>()},
            {AUDIO_DEVICE_IN_BLE_HEADSET, std::make_shared<std::shared_mutex>()}
        };
#ifdef AML_BOARD_COMPILE_AOSP_TYPE
        g_bScoManagedByAudio = android::media::audio::sco_managed_by_audio() &&
            property_get_bool("bluetooth.sco.managed_by_audio", false);
#endif
        g_bHfpSoftwareEnable = property_get_bool("bluetooth.hfp.software_datapath.enabled", false);
    }

    audio_devices_t getMapDevice(audio_devices_t device) {
        if (device & AUDIO_DEVICE_OUT_ALL_A2DP) {
            return AUDIO_DEVICE_OUT_BLUETOOTH_A2DP;
        }
        if (device & AUDIO_DEVICE_OUT_ALL_SCO) {
            return AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET;
        }
        if (device == AUDIO_DEVICE_OUT_BLE_HEADSET || device == AUDIO_DEVICE_OUT_BLE_SPEAKER) {
            return AUDIO_DEVICE_OUT_BLE_SPEAKER;
        }
        if (audio_is_bluetooth_in_sco_device(device)) {
            if (g_bScoManagedByAudio && !g_bHfpSoftwareEnable) {
                // For hardware offload datapath, map SCO IN to the shared SCO OUT instance
                return AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET;
            }
            return AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET;
        }
        if (device == AUDIO_DEVICE_OUT_HEARING_AID ||
            device == AUDIO_DEVICE_OUT_BLE_BROADCAST ||
            device == AUDIO_DEVICE_IN_BLE_HEADSET) {
            return device;
        }
        AM_LOGE("%s(%#x) is not supported device", audioDevType2Str(device), device);
        return AUDIO_DEVICE_NONE;
    }

    int32_t open(audio_devices_t device) {
        audio_devices_t mapDevice = getMapDevice(device);
        if (mapDevice == AUDIO_DEVICE_NONE) {
            return -1;
        }

        unique_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDevice]);
        auto it = mDevices.find(mapDevice);
        if (it != mDevices.end()) {
            mRefCounts[mapDevice]++;
            AM_LOGI("%s is already open, refcount:%d (request for %s)", audioDevType2Str(mapDevice),
                    mRefCounts[mapDevice], audioDevType2Str(device));
            return 0;
        }

        if (audio_is_bluetooth_sco_device(mapDevice)) {
            mDevices[mapDevice] = make_shared<AmlBluetoothHfpAudioHal>(adev, mapDevice);
        } else {
            mDevices[mapDevice] = make_shared<AmlBluetoothAudioHal>(adev, mapDevice);
        }
        int32_t ret = mDevices[mapDevice]->open();
        if (ret == 0) {
            mRefCounts[mapDevice] = 1;
            AM_LOGI("%s open success, refcount:1 (request for %s)", audioDevType2Str(mapDevice), audioDevType2Str(device));
        } else {
            mDevices.erase(mapDevice);
        }
        return ret;
    }

    int32_t close(audio_devices_t device) {
        audio_devices_t mapDevice = getMapDevice(device);
        if (mapDevice == AUDIO_DEVICE_NONE) return -1;

        unique_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDevice]);
        auto it = mDevices.find(mapDevice);
        if (it == mDevices.end()) {
            AM_LOGW("%s is already close", audioDevType2Str(mapDevice));
            return 0;
        }

        AM_LOGI("%s close, refcount:%d (request for %s)", audioDevType2Str(mapDevice),
                mRefCounts[mapDevice], audioDevType2Str(device));
        mRefCounts[mapDevice]--;
        if (mRefCounts[mapDevice] > 0) {
            return 0;
        }

        int32_t ret = it->second->close();
        mDevices.erase(mapDevice);
        mRefCounts.erase(mapDevice);
        return ret;
    }

    int32_t setMute(audio_devices_t device, bool isMute) {
        audio_devices_t mapDevice = getMapDevice(device);
        if (mapDevice == AUDIO_DEVICE_NONE) return -1;

        shared_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDevice]);
        auto it = mDevices.find(mapDevice);
        if (it == mDevices.end()) {
            AM_LOGW("%s is already close", audioDevType2Str(mapDevice));
            return 0;
        }
        return it->second->setMute(isMute);
    }

    bool isPeerOutputStandby(audio_devices_t device) {
        audio_devices_t peerDevice = AUDIO_DEVICE_NONE;
        if (device & AUDIO_DEVICE_OUT_ALL_A2DP) {
            peerDevice = AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET;
        } else if (device & AUDIO_DEVICE_OUT_ALL_SCO ||
            device & AUDIO_DEVICE_IN_ALL_SCO) {
            peerDevice = AUDIO_DEVICE_OUT_BLUETOOTH_A2DP;
        }
        if (peerDevice == AUDIO_DEVICE_NONE) {
            return true;
        }

        auto itMutex = mBtDeviceMutexs.find(peerDevice);
        if (itMutex == mBtDeviceMutexs.end() || !itMutex->second) {
            return true;
        }
        shared_lock<shared_mutex> lock(*itMutex->second);
        auto it = mDevices.find(peerDevice);
        if (it == mDevices.end() || !it->second) {
            return true;
        }
        BluetoothStreamState peerState = it->second->GetState();
        return (peerState == BluetoothStreamState::STANDBY ||
                peerState == BluetoothStreamState::DISABLED);
    }

    ssize_t write(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes) {
        audio_devices_t mapDevice = getMapDevice(device);
        if (mapDevice == AUDIO_DEVICE_NONE) return 0;

        shared_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDevice]);
        auto it = mDevices.find(mapDevice);
        if (it == mDevices.end()) {
            if (adev->debug_flag) {
                AM_LOGD("%s disconnected", audioDevType2Str(mapDevice));
            }
            return 0;
        }
        return it->second->write(config, buffer, bytes);
    }

    ssize_t read(audio_devices_t device, struct audio_config_base *config, void* buffer, size_t bytes) {
        audio_devices_t mapDevice = getMapDevice(device);
        if (mapDevice == AUDIO_DEVICE_NONE) return 0;

        shared_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDevice]);
        auto it = mDevices.find(mapDevice);
        if (it == mDevices.end()) {
            if (adev->debug_flag) {
                AM_LOGD("%s disconnected", audioDevType2Str(mapDevice));
            }
            return 0;
        }
        return it->second->read(config, buffer, bytes);
    }

    uint32_t getLatency(audio_devices_t device) {
        audio_devices_t mapDevice = getMapDevice(device);
        if (mapDevice == AUDIO_DEVICE_NONE) return 0;

        shared_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDevice]);
        auto it = mDevices.find(mapDevice);
        if (it == mDevices.end()) {
            if (adev->debug_flag) {
                AM_LOGD("%s disconnected", audioDevType2Str(mapDevice));
            }
            return BT_DEFAULT_LATENCY_NS / NSEC_PER_MSEC;
        }
        return it->second->getLatency();
    }

    int32_t setParameters(const char *kvpairs) {
        R_CHECK_POINTER_LEGAL(-1, kvpairs,);
        std::unordered_map<std::string, std::string> params = ParseAudioParams(kvpairs);
        if (params.find(AUDIO_PARAMETER_KEY_BT_SCO) != params.end() ||
            params.find(AUDIO_PARAMETER_KEY_BT_SCO_WB) != params.end() ||
            params.find(AUDIO_PARAMETER_KEY_HFP_SET_SAMPLING_RATE) != params.end()) {
            audio_devices_t sco_devices[] = {
                AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET,
                AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET
            };
            int32_t ret = 0;
            for (audio_devices_t dev : sco_devices) {
                audio_devices_t mapDev = getMapDevice(dev);
                shared_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDev]);
                auto it = mDevices.find(mapDev);
                if (it != mDevices.end() && it->second) {
                    ret |= it->second->setParameters(kvpairs);
                } else {
                    AM_LOGW("%s disconnected", audioDevType2Str(dev));
                    ret |= -1;
                }
            }
            return ret;
        }

        int32_t ret = 0;
        for (auto& pair : mDevices) {
            audio_devices_t device = pair.first;
            if (pair.second) {
                shared_lock<shared_mutex> lock(*mBtDeviceMutexs[device]);
                ret |= pair.second->setParameters(kvpairs);
            }
        }
        return ret;
    }

    char *getParameters(const char *keys) {
        R_CHECK_POINTER_LEGAL(nullptr, keys,);
        std::unordered_map<std::string, std::string> params = ParseAudioParams(keys);
        if (params.find(AUDIO_PARAMETER_KEY_BT_SCO) != params.end() ||
            params.find(AUDIO_PARAMETER_KEY_BT_SCO_WB) != params.end() ||
            params.find(AUDIO_PARAMETER_KEY_HFP_SET_SAMPLING_RATE) != params.end()) {
            audio_devices_t sco_devices[] = {
                AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET,
                AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET
            };
            for (audio_devices_t dev : sco_devices) {
                audio_devices_t mapDev = getMapDevice(dev);
                shared_lock<shared_mutex> lock(*mBtDeviceMutexs[mapDev]);
                auto it = mDevices.find(mapDev);
                if (it != mDevices.end() && it->second) {
                    char *res = it->second->getParameters(keys);
                    if (res) return res;
                } else {
                    AM_LOGW("%s disconnected", audioDevType2Str(dev));
                }
            }
        }
        AM_LOGE("error, return null keys:%s", keys);
        return nullptr;
    }

    int32_t dump(int fd) {
        dprintf(fd, "------------ [AM_HAL][bt devices dump] --------------------------------\n");
        dprintf(fd, "-[AML_HAL] g_bScoManagedByAudio:%10d     | g_bHfpSoftwareEnable:%d\n",
            g_bScoManagedByAudio, g_bHfpSoftwareEnable);
        for (auto& pair : mBtDeviceMutexs) {
            audio_devices_t device = pair.first;
            shared_lock<shared_mutex> lock(*(pair.second));
            auto it = mDevices.find(device);
            if (it == mDevices.end()) {
                continue;
            }
            dprintf(fd, "-[AML_HAL] Device:%s, refcount:%d\n", audioDevType2Str(device), mRefCounts[device]);
            it->second->dump(fd);
        }
        return 0;
    }

private:
    map<audio_devices_t, shared_ptr<AmlBluetoothAudioHal>> mDevices;
    map<audio_devices_t, shared_ptr<shared_mutex>> mBtDeviceMutexs;
    map<audio_devices_t, int> mRefCounts;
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

bool aml_bluetooth_audio_is_peer_output_standby(audio_devices_t device) {
    R_CHECK_POINTER_LEGAL(true, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->isPeerOutputStandby(device);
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

int32_t aml_bluetooth_audio_set_parameters (const char *kvpairs) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->setParameters(kvpairs);
}

char *aml_bluetooth_audio_get_parameters(const char *keys) {
    R_CHECK_POINTER_LEGAL(NULL, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->getParameters(keys);
}

int32_t aml_bluetooth_audio_dump(int fd) {
    R_CHECK_POINTER_LEGAL(-1, g_pAmlBluetoothAudioHalManager,);
    return g_pAmlBluetoothAudioHalManager->dump(fd);
}

bool aml_bluetooth_audio_is_sco_managed_by_audio(void) {
    return g_bScoManagedByAudio;
}

bool aml_bluetooth_audio_is_hfp_software_enabled(void) {
    return g_bHfpSoftwareEnable;
}

