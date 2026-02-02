/*
 * Copyright (C) 2019 Amlogic Corporation.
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

#define LOG_TAG "audio_hw_hal_mmap"
#define __USE_GNU
//#define LOG_NDEBUG 0

#include <cutils/log.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <inttypes.h>
#include <ion_4.12.h>

#include "audio_hw.h"
#include "audio_hw_ms12.h"
#include "audio_hw_utils.h"
#include "audio_virtual_buf.h"
#include <cutils/properties.h>
#include <sys/utsname.h>

#include "aml_android_utils.h"
#include "aml_audio_timer.h"
#include "aml_mmap_audio.h"
#include "aml_volume_utils.h"
#include "aml_malloc_debug.h"
#include "dolby_lib_api.h"
#include "audio_hw_ms12_common.h"
#include "aml_fast_mixer.h"

#define MMAP_SAMPLE_RATE_HZ             (48000)

#define MMAP_BUFFER_BURSTS_NUM              (4)
#define MMAP_WRITE_SIZE_FRAME               (384) // 8 ms
#define MMAP_WRITE_PERIOD_TIME_MS           (MMAP_WRITE_SIZE_FRAME * MSEC_PER_SEC / MMAP_SAMPLE_RATE_HZ)
#define MMAP_WRITE_PERIOD_TIME_NANO         (MMAP_WRITE_SIZE_FRAME * NSEC_PER_SEC / MMAP_SAMPLE_RATE_HZ)

#define MMAP_MS12_BUFFER_BURSTS_NUM         (6)
#define MMAP_MS12_WRITE_SIZE_FRAME          (256) // 5.33 ms
#define MMAP_MS12_WRITE_PERIOD_TIME_MS      (MMAP_MS12_WRITE_SIZE_FRAME * MSEC_PER_SEC / MMAP_SAMPLE_RATE_HZ)
#define MMAP_MS12_WRITE_PERIOD_TIME_NANO    (MMAP_MS12_WRITE_SIZE_FRAME * NSEC_PER_SEC / MMAP_SAMPLE_RATE_HZ)


#define MMAP_INPUT_FILE                  "/data/vendor/audiohal/pcm_mmap"


// MMAP POST MIX Settings
#define MMAP_POST_MIX_BUFFER_NUM                 8     // 64 ms

#define AML_MS12_SCHEDULE_FRAMES                 256
#define MMAP_THREAD_SCHEDULE_MAX_DELAY_FRAMES    192   // 4 ms
#if (MMAP_THREAD_SCHEDULE_MAX_DELAY_FRAMES >= AML_MS12_SCHEDULE_FRAMES)
#define MMAP_POST_MIX_START_THRESHOLD_FRAMES  (MMAP_MS12_WRITE_SIZE_FRAME * 2)
#else
#define MMAP_POST_MIX_START_THRESHOLD_FRAMES  (MMAP_MS12_WRITE_SIZE_FRAME * 2 - (AML_MS12_SCHEDULE_FRAMES - MMAP_THREAD_SCHEDULE_MAX_DELAY_FRAMES))
#endif


enum aml_mmap_audio_status_t {
    MMAP_INIT,
    MMAP_START,
    MMAP_START_DONE,
    MMAP_STOP,
    MMAP_STOP_DONE,
    MMAP_INVALID = -1,
};

#define AML_MMAP_AUDIO_CLIENT_MAX_NUM     8

typedef struct _aml_mmap_audio_client_st {
    int                             s32AllocId;
    int                             s32PostMixPortId;
    uint8_t                         *pu8TempBuf;
    size_t                          uxTempBufLen;
    uint32_t                        u32BytesAvail;
    uint32_t                        u32FramesAvail;
    struct aml_stream_out           *stStream;
    void                            *pPostMixer;
    struct audioCfg                 stCfg;
    enum aml_mmap_audio_status_t    status;
    bool                            bBufferReady;
    bool                            bCallbackEnable;

    bool                            bMute;
    bool                            bUseHwmixer;
    pthread_mutex_t                 statusMutex;
} aml_mmap_audio_client_st;


typedef struct _aml_mmap_audio_manager_st {
    aml_mmap_audio_client_st        *pstClientList[AML_MMAP_AUDIO_CLIENT_MAX_NUM];
    uint32_t                        u32ProcessFrames;
    aml_pcm_mixing_st               stMultichMixer;
    pthread_mutex_t                 mutex;
    int32_t                         s32WriteSizeFrame;
    int32_t                         s32BufferBurstNum;
    uint64_t                        u64WritePeriodTimeNano;

    bool                            bMs12;
    bool                            bUseThread;
    aml_mmap_thread_param_st        stThreadParam;
    bool                            bSupportDmaBuffer;
    bool                            bNetflixStreamMute;
    bool                            bEnableHwmixerFlow;
} aml_mmap_audio_manager_st;


static enum aml_mmap_audio_status_t mmap_audio_get_client_status(void *pstManager, int client_id);
static void mmap_audio_set_buffer_ready(void *pstManager, int client_id, bool buffer_ready);
static bool mmap_audio_get_buffer_ready(void *pstManager, int client_id);
static void mmap_audio_free_buffer(void *pstManager, aml_mmap_audio_param_st *pstParam);
static int mmap_audio_init_info_hw(struct audio_mmap_buffer_info *info,
                                   aml_mmap_audio_manager_st* pstMmapManager,
                                   aml_mmap_audio_param_st* pstParam,
                                   int client_id);

static void *outMmapThread(void *pArg) {
    aml_mmap_audio_manager_st   *pstManager = (aml_mmap_audio_manager_st *)pArg;
    struct aml_audio_device     *adev = (struct aml_audio_device *)adev_get_handle();
    struct audio_virtual_buf    *pstVirtualBuffer = NULL;
    unsigned char               *pu8TempBufferAddr = NULL;
    size_t                      uxTempBufferLen = 0;
    size_t                      uxReqBufBytes = 0;
    int                         s32ProcessBytes = 0;
    aml_mmap_thread_param_st    *pstThread = NULL;
    unsigned int                u32BurstSizeByte = 0;
    struct audioCfg             stNewCfg  = {0};
    struct audioCfg             stCurrCfg = {0};
    bool                        bConfigUpdate = false;
    struct dolby_ms12_desc      *ms12 = NULL;
    uint64_t                    u64BufferFrameNs = 0;
    int                         ret = 0;
    int                         sched_priority = AUDIO_FIFO_THREAD_DEFAULT_PRIORITY;

    R_CHECK_POINTER_LEGAL(NULL, adev, "adev")
    R_CHECK_POINTER_LEGAL(NULL, pstManager, "pstManager")
    pstThread = &pstManager->stThreadParam;
    ms12 = &adev->ms12;
    u64BufferFrameNs = pstManager->u64WritePeriodTimeNano * pstManager->s32BufferBurstNum;

    /*
     * Sometimes(e.g. atmos playback start playing) ms12 will occupy apu about 10ms+,
     * resulting in mmap audio can not be scheduled in time.
     * So it is necessary to set mmap audio(IO thread) to high priority, avoid scheduling delay too long.
    */
    sched_priority = AUDIO_FIFO_THREAD_HIGH_PRIORITY;

    /* init enable config of hwmixer flow from json */
    if (adev->board_config.aaudio_hwmixer_enable) {
        pstManager->bEnableHwmixerFlow = true;
    } else {
        pstManager->bEnableHwmixerFlow = false;
    }
    AM_LOGI("bEnableHwmixerFlow = %d", pstManager->bEnableHwmixerFlow);

    prctl(PR_SET_NAME, (unsigned long)"outMmapThread");
    aml_set_thread_sched_priority("outMmapThread", pstThread->threadId, sched_priority);
    aml_audio_set_cpu_affinity(true);

    while (false == pstThread->bExitThread) {
        if (!mmap_audio_writer_should_standby(pstManager)) {
            if (true == pstThread->bStopPlay) {
                int64_t s64StartTimeUs = aml_gettime();
                int delay_ms = 0;
                int sleep_ms = 0;

                if (pstThread->s64StopTimeUs > 0 && s64StartTimeUs > pstThread->s64StopTimeUs) {
                    delay_ms = (s64StartTimeUs - pstThread->s64StopTimeUs) / 1000;
                    if (delay_ms < 0) {
                        delay_ms = 0;
                    }
                }
                if (delay_ms < 26) {
                    sleep_ms = 26 - delay_ms;
                    AM_LOGI("sleep %d ms to wait ms12 app buffer underrun", sleep_ms);
                    aml_audio_sleep(delay_ms * 1000);
                }
                pstThread->s64StopTimeUs = 0;

                if (pstVirtualBuffer) {
                    audio_virtual_buf_reset(pstVirtualBuffer);
                    audio_virtual_buf_process((void *)pstVirtualBuffer, u64BufferFrameNs);
                }
                pstThread->bStopPlay = false;
            }
            if (pstVirtualBuffer == NULL) {
                audio_virtual_buf_open((void **)&pstVirtualBuffer, "aaudio mmap",
                        u64BufferFrameNs, u64BufferFrameNs, 0, 0);
                audio_virtual_buf_process((void *)pstVirtualBuffer, u64BufferFrameNs);
            }

            // data process
            mmap_audio_process_data(pstManager, pstManager->s32WriteSizeFrame);

            if (mmap_audio_prepare_merge(pstManager, &stNewCfg) != 0) {
                AM_LOGE("mmap_audio_prepare_merge fail");
                continue;
            }
            bConfigUpdate = false;
            if (memcmp(&stCurrCfg, &stNewCfg, sizeof(stNewCfg))) {
                AM_LOGI("channelMask update 0x%x -> 0x%x", stCurrCfg.channelMask, stNewCfg.channelMask);
                memcpy(&stCurrCfg, &stNewCfg, sizeof(stNewCfg));
                bConfigUpdate = true;
            }

            uxReqBufBytes = pstManager->s32WriteSizeFrame * stNewCfg.frame_size;
            ret = aml_audio_check_and_realloc((void **)&pu8TempBufferAddr, &uxTempBufferLen, uxReqBufBytes);
            if ((ret != 0) || (pu8TempBufferAddr == NULL)) {
                AM_LOGE("allocate aaudio_buf(%zu bytes) failed", uxReqBufBytes);
                continue;
            }
            s32ProcessBytes = mmap_audio_merge_data(pstManager, &stCurrCfg, pu8TempBufferAddr, uxTempBufferLen);

            // data writing, only support ms12
            // for non-dolby, mmap audio is read by submix directly.
            if (s32ProcessBytes > 0 && pstManager->bMs12) {
                size_t used_bytes = 0;
                dolby_ms12_multi_app_process(ms12, \
                    pu8TempBufferAddr, s32ProcessBytes, &used_bytes, &stCurrCfg, bConfigUpdate);

                if (used_bytes != s32ProcessBytes) {
                    AM_LOGW("ms12 only consume %zu, input %d", used_bytes, s32ProcessBytes);
                }
            }

            // virtual buffer sleep
            audio_virtual_buf_process((void *)pstVirtualBuffer, pstManager->u64WritePeriodTimeNano);
        } else {
            struct timespec tv;
            pstThread->s64StopTimeUs = aml_gettime();
            clock_gettime(CLOCK_MONOTONIC, &tv);
            // The suspend time set to 30 sec, reduce cpu power consumption.
            // And waiting time can be awakened by out_start func.
            tv.tv_sec += 30;
            pstThread->bStopPlay = true;
            memset(&stCurrCfg, 0, sizeof(stCurrCfg));
            pthread_mutex_lock(&pstThread->mutex);
            /* coverity[dead_wait] */
            if (mmap_audio_writer_should_standby(pstManager)) {
                pthread_cond_timedwait(&pstThread->cond, &pstThread->mutex, &tv);
            }
            pthread_mutex_unlock(&pstThread->mutex);
        }
    }

    if (pstVirtualBuffer != NULL) {
        audio_virtual_buf_close((void **)&pstVirtualBuffer);
    }
    aml_audio_free(pu8TempBufferAddr);
    pu8TempBufferAddr = NULL;
    AM_LOGI(" exit threadloop, pstManager:%p", pstManager);
    return NULL;
}


static int outMmapStart(const struct audio_stream_out *stream)
{
    AM_LOGI("stream:%p", stream);
    struct aml_stream_out    *out = (struct aml_stream_out *) stream;
    aml_mmap_audio_param_st  *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    aml_mmap_audio_manager_st *pstMmapManager = out->mmap_audio_manager;
    aml_mmap_thread_param_st *pstThread = &pstMmapManager->stThreadParam;
    struct aml_audio_device *adev = out->dev;
    struct dolby_ms12_desc *ms12 = &(adev->ms12);
    struct amlAudioMixer *audio_mixer = adev->mixerData;

    pstParam->u32FramePosition = 0;
    pstParam->s64BufferEmptyNs = 0;
    if (mmap_audio_start_client(pstMmapManager, out->mmap_audio_client_id) != 0) {
        AM_LOGE("mmap_audio_start_client failed(client_id %d)", out->mmap_audio_client_id);
        return -ENOSYS;
    }

    // wake up ms12 and submix, may be too late
    if (eDolbyMS12Lib == adev->dolby_lib_type) {
        if (ms12->ms12_scheduler_state != MS12_SCHEDULER_RUNNING) {
            ALOGI("%s : send RUNNING msg to ms12", __func__);
            aml_audiohal_sch_state_2_ms12(ms12, MS12_SCHEDULER_RUNNING);
        }
    } else if (adev->useAudioMixer) {
        if (aml_get_submix_scheduler_last_state(audio_mixer) != SUBMIX_SCHEDULER_RUNNING) {
            ALOGI("%s : send RUNNING msg to submix", __func__);
            aml_audiohal_sch_state_2_submix(audio_mixer, SUBMIX_SCHEDULER_RUNNING);
        }
    }

    if (pstMmapManager->bUseThread) {
        pthread_mutex_lock(&pstThread->mutex);
        pthread_cond_signal(&pstThread->cond);
        pthread_mutex_unlock(&pstThread->mutex);
    }
    AM_LOGI("--stream:%p", stream);
    return 0;
}


static int outMmapStop(const struct audio_stream_out *stream)
{
    AM_LOGI("stream:%p", stream);
    struct aml_stream_out    *out = (struct aml_stream_out *) stream;
    aml_mmap_audio_param_st  *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    void *mmap_audio_manager = out->mmap_audio_manager;
    int mmap_audio_client_id = out->mmap_audio_client_id;

    if (mmap_audio_stop_client(mmap_audio_manager, mmap_audio_client_id) != 0) {
        AM_LOGE("mmap_audio_stop_client failed(client_id %d)", mmap_audio_client_id);
        return -ENOSYS;
    }

    /*
     * sleep some time, to make sure the read thread read all the data
     * currently, nts aaudio server buffer is about 16ms(minus 1ms for system jitter)
    */
    if (pstParam->time_nanoseconds > 0) {
        pstParam->s64BufferEmptyNs = pstParam->time_nanoseconds + 15 * 1000 * 1000;
        aml_audio_sleep(8 * 1000);
    } else {
        pstParam->s64BufferEmptyNs = 0;
    }
    /*
    if (mmap_audio_stop_client_complete(mmap_audio_manager, mmap_audio_client_id) != 0) {
        AM_LOGE("mmap_audio_stop_client failed(client_id %d)", mmap_audio_client_id);
        return -ENOSYS;
    }
    memset(pstParam->pu8MmapAddr, 0, pstParam->u32BufferSize);
    pstParam->u32FramePosition = 0;
    */
    AM_LOGI("--stream:%p", stream);
    return 0;
}

static int ion_buffer_allocate_new (aml_mmap_audio_param_st *pstParam)
{
    int ret  = 0;
    int num_heaps = 0;
    unsigned int heap_mask = 0;

    AM_LOGI("enter");

    ret = ion_query_heap_cnt(pstParam->s32IonFd, &num_heaps);
    if (ret < 0) {
        AM_LOGE("ion_query_heap_cnt fail! no ion heaps for alloc!!! ret:%#x", ret);
        return -ENOMEM;
    }
    struct ion_heap_data * const heaps = (struct ion_heap_data *) aml_audio_calloc (1, num_heaps * sizeof(struct ion_heap_data));
    if (num_heaps <= 0 || heaps == NULL) {
        AM_LOGE("heaps is NULL or no heaps, num_heaps:%d", num_heaps);
        aml_audio_free(heaps);
        return -ENOMEM;
    }

    ret = ion_query_get_heaps(pstParam->s32IonFd, num_heaps, heaps);
    if (ret < 0) {
        AM_LOGE("ion_query_get_heaps fail! no ion heaps for alloc!!! ret:%#x", ret);
        aml_audio_free(heaps);
        return -ENOMEM;
    }
    for (int i = 0; i != num_heaps; ++i) {
        if ((1 << heaps[i].type) == ION_HEAP_SYSTEM_MASK) {
            heap_mask = 1 << heaps[i].heap_id;
            break;
        }
    }
    aml_audio_free(heaps);
    if (heap_mask == 0) {
        AM_LOGE("don't find match heap!!!");
        return -ENOMEM;
    }

    ret = ion_alloc_fd(pstParam->s32IonFd, pstParam->u32BufferSize, 0, heap_mask, 0, &pstParam->s32IonShareFd);
    if (ret < 0) {
       AM_LOGE("ion_alloc_fd failed, u32BufferSize:%d, ret:%#x, errno:%d", pstParam->u32BufferSize, ret, errno);
       return -ENOMEM;
    }

    pstParam->pu8MmapAddr = mmap(NULL, pstParam->u32BufferSize,  PROT_WRITE | PROT_READ,
                                   MAP_SHARED, pstParam->s32IonShareFd, 0);
    AM_LOGI("s32IonFd:%d, s32IonShareFd:%d, b_size:%d, frame size:%d, add:%p",
        pstParam->s32IonFd, pstParam->s32IonShareFd, pstParam->u32BufferSize, pstParam->u32FrameSize, pstParam->pu8MmapAddr);

    if (pstParam->pu8MmapAddr == MAP_FAILED) {
        AM_LOGE("mmap fail, close ion buffer");
        close(pstParam->s32IonShareFd);
        ion_close(pstParam->s32IonFd);
        pstParam->s32IonShareFd = -1;
        pstParam->s32IonFd = -1;
        return -ENOMEM;
    }
    return 0;
}

static int ion_buffer_allocate_legacy(aml_mmap_audio_param_st *pstParam)
{
    int ret = 0;
    AM_LOGI("enter");

    ret = ion_alloc(pstParam->s32IonFd, pstParam->u32BufferSize, 32, ION_HEAP_SYSTEM_MASK, 0,
                        &pstParam->hIonHandle);
    if (ret < 0) {
        ALOGE("[%s:%d] ion_alloc fail ret:%#x", __func__, __LINE__, ret);
        return -1;
    }
    ret = ion_share(pstParam->s32IonFd, pstParam->hIonHandle, &pstParam->s32IonShareFd);
    if (ret < 0) {
        ALOGE("[%s:%d] ion_share fail ret:%#x", __func__, __LINE__, ret);
        return -1;
    }

    pstParam->pu8MmapAddr = mmap(NULL, pstParam->u32BufferSize,  PROT_WRITE | PROT_READ,
                                   MAP_SHARED, pstParam->s32IonShareFd, 0);
    ALOGI("[%s:%d] s32IonFd:%d, s32IonShareFd:%d, pu8MmapAddr:%p", __func__, __LINE__,
        pstParam->s32IonFd, pstParam->s32IonShareFd, pstParam->pu8MmapAddr);

    if (pstParam->pu8MmapAddr == MAP_FAILED) {
        AM_LOGE("mmap fail, close ion buffer");
        close(pstParam->s32IonShareFd);
        ion_free(pstParam->s32IonFd, pstParam->hIonHandle);
        ion_close(pstParam->s32IonFd);
        pstParam->s32IonShareFd = -1;
        pstParam->s32IonFd = -1;
        pstParam->hIonHandle = 0;
        return -1;
    }
    return 0;
}


static int dma_buffer_allocate(aml_mmap_audio_param_st *pstParam)
{
    int ret = 0;
    AM_LOGI("enter");
    const char* heap_name = kDmabufSystemUncachedHeapName;

    BufferAllocator* bufferAllocator = CreateDmabufHeapBufferAllocator();
    if (!bufferAllocator) {
        AM_LOGE("unable to get allocator\n");
        return -1;
    }
    pstParam->pstBufferAllocator = bufferAllocator;

    /*
     * Legacy ion devices may have hardcoded heap IDs that do not
     * match the ion UAPI header. Map heap name 'system' to a heap mask
     * of all 1s so that these devices will allocate from the first
     * available heap when asked to allocate from a heap of name 'system'.
     */
    ret = MapDmabufHeapNameToIonHeap(bufferAllocator, heap_name,
                                     "" /* no mapping for non-legacy */,
                                     0 /* no mapping for non-legacy ion */,
                                     ~0 /* legacy ion heap mask */, 0 /* legacy ion heap flag */);
    if (ret < 0) {
        AM_LOGE("MapDmabufHeapNameToIonHeap failed: %d\n", ret);
        return -1;
    }

    pstParam->s32DmaFd = DmabufHeapAlloc(bufferAllocator, heap_name, pstParam->u32BufferSize, 0, 0);
    if (pstParam->s32DmaFd < 0) {
        printf("Alloc failed: %d\n", pstParam->s32DmaFd);
        return -1;
     }

    pstParam->pu8MmapAddr = mmap(NULL, pstParam->u32BufferSize,  PROT_WRITE | PROT_READ,
                                   MAP_SHARED, pstParam->s32DmaFd, 0);
    AM_LOGI("s32DmaFd:%d, pu8MmapAddr:%p", pstParam->s32DmaFd,pstParam->pu8MmapAddr);

    if (pstParam->pu8MmapAddr == MAP_FAILED) {
        AM_LOGE("mmap fail, close dma buffer");
        close(pstParam->s32DmaFd);
        if (pstParam->pstBufferAllocator) {
            FreeDmabufHeapBufferAllocator(pstParam->pstBufferAllocator);
        }
        pstParam->s32DmaFd = -1;
        pstParam->pstBufferAllocator = NULL;
        return -1;
    }
    return 0;
}

static void mmap_audio_free_buffer(void *pstManager, aml_mmap_audio_param_st *pstParam)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;

    if (pstMmapManager == NULL
        || pstParam == NULL
        || pstParam->pu8MmapAddr == NULL
        || pstParam->pu8MmapAddr == MAP_FAILED) {
        ALOGE("%s : invalid params !", __func__);
        return;
    }

    if (pstParam->fastMixType == AML_FAST_MIX_TYPE_HW_NOIRQ) {
        ALOGI("%s : skip HW_NOIRQ buffer here", __func__);
        return;
    }

    munmap(pstParam->pu8MmapAddr, pstParam->u32BufferSize);
    pstParam->pu8MmapAddr = NULL;

    if (pstMmapManager->bSupportDmaBuffer) {
        close(pstParam->s32DmaFd);
        if (pstParam->pstBufferAllocator) {
            FreeDmabufHeapBufferAllocator(pstParam->pstBufferAllocator);
        }
        pstParam->s32DmaFd = -1;
        pstParam->pstBufferAllocator = NULL;
    } else {
        close(pstParam->s32IonShareFd);
        if (ion_is_legacy(pstParam->s32IonFd))
            ion_free(pstParam->s32IonFd, pstParam->hIonHandle);
        ion_close(pstParam->s32IonFd);
        pstParam->s32IonShareFd = -1;
        pstParam->s32IonFd = -1;
    }
}

static int outMmapCreateBuffer(const struct audio_stream_out *stream,
                                             int32_t min_size_frames,
                                             struct audio_mmap_buffer_info *info)
{
    AM_LOGI("stream:%p, min_size_frames:%d", stream, min_size_frames);
    struct aml_stream_out       *out = (struct aml_stream_out *) stream;
    aml_mmap_audio_param_st     *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    aml_mmap_audio_manager_st   *pstMmapManager = out->mmap_audio_manager;
    int ret = 0;
    int write_size_frame = 0;
    int buffer_burst_num = 0;
    int default_buffer_num = 0;
    int default_buffer_frame = 0;
    R_CHECK_POINTER_LEGAL(-ENOSYS, pstParam, "");
    R_CHECK_PARAM_LEGAL(-EINVAL, min_size_frames, -1, INT_MAX - 1, "");

    // AmlModule::populateConnectedDevicePort : halConfig.frame_count = 2048
    // rather than using framework or apk config, so the min_size_frames is a fake value, don't use it
    min_size_frames = 0;

    if (mmap_audio_get_buffer_ready(pstMmapManager, out->mmap_audio_client_id)) {
        ALOGW("%s : mmap buffer already allocated, free and realloc buffer", __func__);
        mmap_audio_free_buffer(pstMmapManager, pstParam);
    }

    mmap_audio_get_burst_info(pstMmapManager, &write_size_frame, &default_buffer_num);
    default_buffer_frame = write_size_frame * default_buffer_num;
    if (min_size_frames > default_buffer_frame) {
        buffer_burst_num = (min_size_frames + (write_size_frame - 1)) / write_size_frame;
    } else {
        buffer_burst_num = default_buffer_num;
    }
    pstParam->u32BufferSize = buffer_burst_num * write_size_frame *pstParam->u32FrameSize;
    AM_LOGI("stream %p, write_size_frame %d, buffer_burst_num %d, u32FrameSize %d, u32BufferSize %d",
        stream, write_size_frame, buffer_burst_num, pstParam->u32FrameSize, pstParam->u32BufferSize);

    /* HW mixer mmap noirq type */
    if (pstParam->fastMixType == AML_FAST_MIX_TYPE_HW_NOIRQ) {
        if (mmap_audio_init_info_hw(info, pstMmapManager, pstParam, out->mmap_audio_client_id)) {
            return -1;
        }
    } else {
        /* SW and HW mixer with irq type */
        if (!pstMmapManager->bSupportDmaBuffer) {
            pstParam->s32IonFd = ion_open();
            if (pstParam->s32IonFd < 0) {
               AM_LOGE("ion_open fail! s32IonFd:%d", pstParam->s32IonFd);
               return -1;
            }
            if (ion_is_legacy(pstParam->s32IonFd)) {
                ret = ion_buffer_allocate_legacy(pstParam);
            } else {
                ret = ion_buffer_allocate_new(pstParam);
            }
        } else {
            ret = dma_buffer_allocate(pstParam);
        }
        if (ret != 0) {
            AM_LOGE("allocate %s buffer failed !", pstMmapManager->bSupportDmaBuffer ? "DMA" : "ION");
            return -1;
        }

        info->shared_memory_address = pstParam->pu8MmapAddr;
        if (pstMmapManager->bSupportDmaBuffer) {
            info->shared_memory_fd = pstParam->s32DmaFd;
        } else {
            info->shared_memory_fd = pstParam->s32IonShareFd;
        }
        info->buffer_size_frames = write_size_frame * buffer_burst_num;
        info->burst_size_frames  = write_size_frame;
    }
    mmap_audio_set_buffer_ready(pstMmapManager, out->mmap_audio_client_id, true);

    info->flags |= AUDIO_MMAP_APPLICATION_SHAREABLE;
    AM_LOGI("buffer_size_frames:%d, burst_size_frames:%d", info->buffer_size_frames, info->burst_size_frames);
    AM_LOGI("mmap_fd:%d, mmap address:%p", info->shared_memory_fd, pstParam->pu8MmapAddr);
    return 0;
}

static int outMmapGetPosition(const struct audio_stream_out *stream,
                                           struct audio_mmap_position *position)
{
    struct aml_stream_out       *out = (struct aml_stream_out *) stream;
    aml_mmap_audio_param_st     *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    enum aml_mmap_audio_status_t status = MMAP_INVALID;
    int compensate_frames = 2 * out->hal_rate / 1000;  // experience value : 2 ms

    position->time_nanoseconds = pstParam->time_nanoseconds;
    position->position_frames = pstParam->u32FramePosition;

    /* HW mixer mmap noirq */
    if (pstParam->fastMixType == AML_FAST_MIX_TYPE_HW_NOIRQ) {
        int ret = 0;
        struct timespec timestamp = {0, 0};
        uint64_t frames = 0;
        /* get client */
        aml_mmap_audio_manager_st   *pstMmapManager = out->mmap_audio_manager;
        aml_mmap_audio_client_st *pstMmapClient = NULL;
        pstMmapClient = pstMmapManager->pstClientList[out->mmap_audio_client_id];
        if (pstMmapClient == NULL) {
            AM_LOGW("no mmap client");
            return -1;
        }
        /* get hw ptr from fastmixer */
        ret = aml_fast_mixer_inport_get_position(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId,
                                                 &frames, &timestamp);
        if (ret < 0) {
            AM_LOGE("aml_fast_mixer_inport_get_position err: %d", ret);
            return ret;
        }
        position->position_frames = frames;
        position->time_nanoseconds = (long long)timestamp.tv_sec * NSEC_PER_SEC + (long long)timestamp.tv_nsec;
    } else {
        /* SW mixer */
        status = mmap_audio_get_client_status(out->mmap_audio_manager, out->mmap_audio_client_id);
        if (!out->aaudio_low_latency) {
            // compensate for schedule delay
            compensate_frames = 1 * out->hal_rate / 1000;
        }

        // nts llp aaudio threshold is high, let audiohal has more empty room.
        if (out->is_netflix_src_stream && (position->position_frames > compensate_frames)) {
            position->position_frames -= compensate_frames;
        }

        if (position->position_frames == 0 || status < MMAP_START_DONE) {
            AM_LOGW("status:%d not start done or position:%d is 0",
                status, position->position_frames);
            /*1)if return -ENOSYS, StreamHAL report error "function not implemented"(-38)
                Here should be changed to 0, the cts can pass.
              2)GetMmapPositionOfNonMmapedStream of vts, it should return -ENOSYS that this case can pass.
            */
            if ((status == MMAP_INIT && pstParam->is_first_fetch_position) || status == MMAP_INVALID) {
                pstParam->is_first_fetch_position = false;
                AM_LOGI("  is first_fetch_position and return -ENOSYS");
                return -ENOSYS;
            } else {
                return 0;
            }
        }
    }
    if (out->dev->debug_flag) {
        AM_LOGD("stream:%p, position_frames:%d, nano:%lld frame diff=%lu ms time diff=%" PRId64 " ms", stream,
            position->position_frames, (long long)position->time_nanoseconds,
            (position->position_frames - out->last_mmap_position) * MSEC_PER_SEC / MMAP_SAMPLE_RATE_HZ,
            (position->time_nanoseconds - out->last_mmap_nano_second) / NSEC_PER_MSEC);
    }
    out->last_mmap_position = position->position_frames;
    out->last_mmap_nano_second   = position->time_nanoseconds;

    return 0;
}

int outMmapInit(struct aml_stream_out *out)
{
    AM_LOGI("stream:%p", out);
    int                         ret = 0;
    int                         write_size_frame = 0;
    int                         buffer_burst_num = 0;
    aml_mmap_audio_param_st     *pstParam = NULL;
    struct aml_audio_device     *adev = (struct aml_audio_device *)adev_get_handle();
    aml_mmap_audio_manager_st   *pstMmapManager = NULL;

    if (adev == NULL) {
        AM_LOGE("adev is NULL");
        return -1;
    }
    pstMmapManager = adev->mmap_audio_manager;
    if (pstMmapManager == NULL) {
        AM_LOGE("pstMmapManager is NULL");
        return -1;
    }

    out->stream.start = outMmapStart;
    out->stream.stop = outMmapStop;
    out->stream.create_mmap_buffer = outMmapCreateBuffer;
    out->stream.get_mmap_position = outMmapGetPosition;

    mmap_audio_get_burst_info(pstMmapManager, &write_size_frame, &buffer_burst_num);

    if (out->pstMmapAudioParam) {
       AM_LOGW("already init, can't again init");
       return 0;
    }
    out->pstMmapAudioParam = (aml_mmap_audio_param_st *)aml_audio_malloc(sizeof(aml_mmap_audio_param_st));
    pstParam = out->pstMmapAudioParam;
    R_CHECK_POINTER_LEGAL(-1, pstParam, "mmap memory malloc fail");
    memset(pstParam, 0, sizeof(aml_mmap_audio_param_st));
    pstParam->u32FrameSize = audio_bytes_per_frame(out->config.channels, out->hal_format);
    pstParam->is_first_fetch_position = true;
    out->mmap_audio_client_id = -1;

    if (mmap_audio_register_client(pstMmapManager, out) < 0) {
        AM_LOGE("mmap_audio_register_client fail !");
        return -1;
    }
    return ret;
}

int outMmapDeInit(struct aml_stream_out *out)
{
    AM_LOGI("stream:%p", out);
    aml_mmap_audio_param_st     *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    aml_mmap_audio_manager_st   *pstMmapManager = out->mmap_audio_manager;
    struct aml_audio_device     *adev = (struct aml_audio_device *)adev_get_handle();
    R_CHECK_POINTER_LEGAL(-1, pstParam, "uninitialized, can't deinit");
    R_CHECK_POINTER_LEGAL(-1, pstMmapManager, "");

    mmap_audio_unregister_client(pstMmapManager, out->mmap_audio_client_id);
    mmap_audio_enable_post_mix(pstMmapManager, out->mmap_audio_client_id, adev->hal_post_mixer, false);
    mmap_audio_free_buffer(pstMmapManager, pstParam);

    aml_audio_free(pstParam);
    out->pstMmapAudioParam = NULL;
    return 0;
}

// set stream volume
int outMmapSetVolume(struct aml_stream_out *out, float volume) {
    if (!out) {
        AM_LOGE("stream is NULL!");
        return -1;
    }
    if (volume < 0) {
        AM_LOGE("volume = %f invalid!", volume);
    }
    AM_LOGI("stream:%p volume:%f", out, volume);
    aml_mmap_audio_param_st     *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    aml_mmap_audio_manager_st   *pstMmapManager = out->mmap_audio_manager;
    aml_mmap_audio_client_st    *pstMmapClient = NULL;
    R_CHECK_POINTER_LEGAL(-1, pstParam, "can not set volume because uninitialized");
    R_CHECK_POINTER_LEGAL(-1, pstMmapManager, "");
    int ret = -1;

    pthread_mutex_lock(&pstMmapManager->mutex);
    pstMmapClient = pstMmapManager->pstClientList[out->mmap_audio_client_id];

    if (pstMmapClient && pstParam->fastMixType == AML_FAST_MIX_TYPE_HW_NOIRQ) {
        aml_fast_mixer_inport_set_volume(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId, volume);
    } else {
        // nothing to do when sw mix
        // mmap_audio_process_client_data will process volume with out->volume_l
    }
    pthread_mutex_unlock(&pstMmapManager->mutex);

    return ret;
}


void* mmap_audio_new_manager(bool is_ms12)
{
    int ret = 0;
    struct utsname info;
    int kernel_version_major = 4;
    int kernel_version_minor = 9;
    char buf[PROPERTY_VALUE_MAX];
    aml_mmap_audio_manager_st *pstManager = NULL;

    pstManager = (aml_mmap_audio_manager_st *)aml_audio_calloc(1, sizeof(aml_mmap_audio_manager_st));
    if (pstManager == NULL) {
        AM_LOGE("calloc aml_mmap_audio_manager_st failed !");
        return NULL;
    }
    pthread_mutex_init(&pstManager->mutex, NULL);
    pstManager->bMs12 = is_ms12;
    if (is_ms12) {
        pstManager->s32WriteSizeFrame = MMAP_MS12_WRITE_SIZE_FRAME;
        pstManager->s32BufferBurstNum = MMAP_MS12_BUFFER_BURSTS_NUM;
        pstManager->u64WritePeriodTimeNano = MMAP_MS12_WRITE_PERIOD_TIME_NANO;
    } else {
        pstManager->s32WriteSizeFrame = MMAP_WRITE_SIZE_FRAME;
        pstManager->s32BufferBurstNum = MMAP_BUFFER_BURSTS_NUM;
        pstManager->u64WritePeriodTimeNano = MMAP_WRITE_PERIOD_TIME_NANO;
    }
    pstManager->bNetflixStreamMute = false;

    if (is_ms12) {
        pstManager->bUseThread = true;
        AM_LOGI("use thread to move data");
    } else {
        pstManager->bUseThread = false;
    }

    if (uname(&info) || sscanf(info.release, "%d.%d", &kernel_version_major, &kernel_version_minor) <= 0) {
        ALOGW("Could not get linux version: %s", strerror(errno));
    }

    if (kernel_version_major >= 5 || kernel_version_minor >= 15) {
        AM_LOGI("kernel %d.%d use DMA buffer", kernel_version_major, kernel_version_minor);
        pstManager->bSupportDmaBuffer = true;
    } else {
        AM_LOGI("kernel %d.%d use ION buffer", kernel_version_major, kernel_version_minor);
        pstManager->bSupportDmaBuffer = false;
    }

    if (pstManager->bUseThread) {
        aml_mmap_thread_param_st *pstThread = &pstManager->stThreadParam;
        if (pstThread->threadId != 0) {
            AM_LOGW("mmap thread already exist, recreate thread");
            pstThread->bExitThread = true;
            pstThread->bStopPlay = true;
            pthread_mutex_lock(&pstThread->mutex);
            pthread_cond_signal(&pstThread->cond);
            pthread_mutex_unlock(&pstThread->mutex);
            pthread_join(pstThread->threadId, NULL);
            memset(pstThread, 0, sizeof(aml_mmap_thread_param_st));
        } else {
            pthread_mutex_init (&pstThread->mutex, NULL);
        }
        pthread_condattr_init(&pstThread->condAttr);
        pthread_condattr_setclock(&pstThread->condAttr, CLOCK_MONOTONIC);
        pthread_cond_init(&pstThread->cond, &pstThread->condAttr);
        pstThread->bExitThread = false;
        pstThread->bStopPlay = true;
        pstThread->status = MMAP_INIT;
        ret = pthread_create(&pstThread->threadId, NULL, &outMmapThread, pstManager);
        if (ret != 0) {
            AM_LOGE("create mmap thread failed !");
            pstManager->bUseThread = false;
        }
    }
    return pstManager;
}

void mmap_audio_free_manager(void *pstManager)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    if (pstMmapManager == NULL) {
        return;
    }

    if (pstMmapManager->bUseThread) {
        aml_mmap_thread_param_st *pstThread = &pstMmapManager->stThreadParam;
        pstThread->bExitThread = true;
        pthread_mutex_lock(&pstThread->mutex);
        pthread_cond_signal(&pstThread->cond);
        pthread_mutex_unlock(&pstThread->mutex);
        if (pstThread->threadId != 0) {
           pthread_join(pstThread->threadId, NULL);
        }
        pstMmapManager->bUseThread = false;
    }
    deinit_aml_pcm_mixer(&pstMmapManager->stMultichMixer);
    aml_audio_free(pstManager);
}

int mmap_audio_get_burst_info(void *pstManager, int32_t *ps32WriteSizeFrame, int32_t *ps32DefaultBufferNum)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    if (pstMmapManager == NULL) {
        return -1;
    }

    *ps32WriteSizeFrame = pstMmapManager->s32WriteSizeFrame;
    *ps32DefaultBufferNum = pstMmapManager->s32BufferBurstNum;
    return 0;
}

int mmap_audio_register_client(void *pstManager, struct aml_stream_out *aml_out)
{
    int index = 0;
    int alloc_id = 0;
    struct audioCfg audio_cfg;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    if (pstManager == NULL || aml_out == NULL) {
        return -1;
    }
    if (!(aml_out->flags & AUDIO_OUTPUT_FLAG_MMAP_NOIRQ)) {
        AM_LOGE("aml_out %p is not a mmap output stream", aml_out);
        return -1;
    }

    memset(&audio_cfg, 0, sizeof(audio_cfg));
    audio_cfg.sampleRate = aml_out->hal_rate;
    audio_cfg.channelCnt = aml_out->hal_ch;
    audio_cfg.channelMask = aml_out->hal_channel_mask;
    audio_cfg.format = aml_out->hal_format;
    audio_cfg.frame_size = aml_out->hal_frame_size;

    pthread_mutex_lock(&pstMmapManager->mutex);
    for (index = 0; index < AML_MMAP_AUDIO_CLIENT_MAX_NUM; index++) {
        if (pstMmapManager->pstClientList[index] == NULL) {
            break;
        }
    }
    if (index >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("no available client id !");
        pthread_mutex_unlock(&pstMmapManager->mutex);
        return -1;
    }

    pstMmapClient = (aml_mmap_audio_client_st *)aml_audio_calloc(1, sizeof(aml_mmap_audio_client_st));
    if (pstMmapClient == NULL) {
        AM_LOGE("calloc aml_mmap_audio_client_st failed !");
        pthread_mutex_unlock(&pstMmapManager->mutex);
        return -1;
    }
    pstMmapClient->s32AllocId = index;
    pstMmapClient->pu8TempBuf = NULL;
    pstMmapClient->uxTempBufLen = 0;
    pstMmapClient->u32BytesAvail = 0;
    pstMmapClient->u32FramesAvail = 0;
    pstMmapClient->stStream = aml_out;
    pstMmapClient->bMute = false;
    memcpy(&pstMmapClient->stCfg, &audio_cfg, sizeof(audio_cfg));
    pstMmapClient->status = MMAP_INIT;
    pstMmapClient->bBufferReady = false;
    pstMmapClient->bCallbackEnable = false;
    pstMmapClient->pPostMixer = NULL;
    pstMmapClient->s32PostMixPortId = -1;
    pstMmapClient->bUseHwmixer = false;
    pstMmapManager->pstClientList[index] = pstMmapClient;
    aml_out->mmap_audio_manager = pstMmapManager;
    aml_out->mmap_audio_client_id = index;
    pthread_mutex_init(&pstMmapClient->statusMutex, NULL);
    pthread_mutex_unlock(&pstMmapManager->mutex);
    AM_LOGI("OK ! stream %p, client id %d",  aml_out, index);

    return index;
}


void mmap_audio_unregister_client(void *pstManager, int client_id)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    if (pstManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstManager, client_id);
        return;
    }

    pthread_mutex_lock(&pstMmapManager->mutex);
    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient == NULL) {
        AM_LOGE("client_id %d has been release !", client_id);
        pthread_mutex_unlock(&pstMmapManager->mutex);
        return;
    }
    pstMmapManager->pstClientList[client_id] = NULL;
    pthread_mutex_unlock(&pstMmapManager->mutex);

    if (pstMmapClient->pu8TempBuf) {
        aml_audio_free(pstMmapClient->pu8TempBuf);
        pstMmapClient->pu8TempBuf = NULL;
        pstMmapClient->uxTempBufLen = 0;
    }
    pthread_mutex_destroy(&pstMmapClient->statusMutex);
    AM_LOGI("OK ! stream %p, client id %d",  pstMmapClient->stStream, client_id);
    aml_audio_free(pstMmapClient);
}


int mmap_audio_start_client(void *pstManager, int client_id)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    int retry_count = 8;

    if (pstManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstManager, client_id);
        return -1;
    }

    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient == NULL) {
        AM_LOGW("no mmap client");
        return -ENODATA;
    }
    if (!pstMmapClient->bBufferReady) {
        AM_LOGW("client_id %d, buffer not ready!", client_id);
        return -ENODATA;
    }

    while (pstMmapClient->status == MMAP_STOP && retry_count >= 0) {
        aml_audio_sleep(4*1000);
        retry_count --;
        AM_LOGI("wait client %d last stop done", pstMmapClient->s32AllocId);
    }

    if (pstMmapClient->status != MMAP_INIT && pstMmapClient->status != MMAP_STOP_DONE) {
        AM_LOGE("mmap status is %d !", pstMmapClient->status);
        return -ENODATA;
    }

    if (pstMmapClient->s32PostMixPortId >= 0) {
        retry_count = 5;
        aml_fast_mixer_inport_send_message(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId, AML_FAST_MIXER_MSG_RESUME);

        if (pstMmapClient->bCallbackEnable && pstMmapManager->bMs12) {
            // waiting alsa running stable
            while (!aml_fast_mixer_output_is_stable(pstMmapClient->pPostMixer)) {
                AM_LOGI("id %d, waiting alsa run stably", pstMmapClient->s32AllocId);
                usleep(6 * 1000);
                retry_count--;
                if (retry_count <= 0) {
                    break;
                }
            }
        }
    }

    pthread_mutex_lock(&pstMmapClient->statusMutex);
    pstMmapClient->status = MMAP_START;
    pthread_mutex_unlock(&pstMmapClient->statusMutex);
    return 0;
}

int mmap_audio_stop_client(void *pstManager, int client_id)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;

    if (pstMmapManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstMmapManager, client_id);
        return -1;
    }
    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient == NULL) {
        AM_LOGW("no mmap client");
        return -ENODATA;
    }

    struct aml_stream_out *out = pstMmapClient->stStream;
    aml_mmap_audio_param_st *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    /* send message stop when AML_FAST_MIX_TYPE_HW_NOIRQ */
    if (pstParam->fastMixType == AML_FAST_MIX_TYPE_HW_NOIRQ && pstMmapClient->s32PostMixPortId >= 0) {
        aml_fast_mixer_inport_send_message(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId, AML_FAST_MIXER_MSG_STOP);
    }

    pthread_mutex_lock(&pstMmapClient->statusMutex);
    if (pstMmapClient->status != MMAP_START_DONE) {
        AM_LOGW("not start done mmap status is %d !",pstMmapClient->status);
        pthread_mutex_unlock(&pstMmapClient->statusMutex);
        return -ENODATA;
    }
    pstMmapClient->status = MMAP_STOP;
    pthread_mutex_unlock(&pstMmapClient->statusMutex);
    AM_LOGI("stream %p, client id %d, stop",  pstMmapClient->stStream, client_id);
    return 0;
}

int mmap_audio_stop_client_complete(void *pstManager, int client_id)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;

    if (pstMmapManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstMmapManager, client_id);
        return -1;
    }
    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient == NULL) {
        AM_LOGW("no mmap client");
        return -ENODATA;
    }
    pthread_mutex_lock(&pstMmapClient->statusMutex);
    if (pstMmapClient->status != MMAP_STOP) {
        AM_LOGW("not in stop status mmap status is %d !",pstMmapClient->status);
        pthread_mutex_unlock(&pstMmapClient->statusMutex);
        return -ENODATA;
    }
    pstMmapClient->status = MMAP_STOP_DONE;
    pthread_mutex_unlock(&pstMmapClient->statusMutex);
    AM_LOGI("stream %p, client id %d, stop_done",  pstMmapClient->stStream, client_id);
    return 0;
}


static bool inline mmap_audio_client_is_active(aml_mmap_audio_client_st *pstMmapClient)
{
    if (pstMmapClient == NULL) {
        return false;
    }
    enum aml_mmap_audio_status_t status = pstMmapClient->status;
    if (!pstMmapClient->bBufferReady) {
        return false;
    }
    return (status == MMAP_START || status == MMAP_START_DONE || status == MMAP_STOP);
}

static enum aml_mmap_audio_status_t mmap_audio_get_client_status(void *pstManager, int client_id)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    enum aml_mmap_audio_status_t status = MMAP_INVALID;

    if (pstManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstManager, client_id);
        return status;
    }
    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient != NULL) {
        status = pstMmapClient->status;
    }
    return status;
}

static void mmap_audio_set_buffer_ready(void *pstManager, int client_id, bool buffer_ready)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;

    if (pstManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstManager, client_id);
        return;
    }
    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient != NULL) {
        pstMmapClient->bBufferReady = buffer_ready;
    }
}

/* init info when use hwmixer */
static int mmap_audio_init_info_hw(struct audio_mmap_buffer_info *info,
                                   aml_mmap_audio_manager_st* pstMmapManager,
                                   aml_mmap_audio_param_st* pstParam, int client_id)
{
    int ret = -1;
    aml_mmap_audio_manager_st *pstManager = pstMmapManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    struct pcm *temp_pcm = NULL;

    if (pstManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstManager, client_id);
        return -1;
    }

    pstMmapClient = pstManager->pstClientList[client_id];
    if (pstMmapClient == NULL) {
        AM_LOGW("no mmap client");
        return -ENODATA;
    }
    /* get basic info from fastmixer */
    ret = aml_fast_mixer_inport_get_pcm_info(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId,
                                             temp_pcm, &pstParam->stHwMixerPcmCfg);
    if (ret < 0) {
        AM_LOGE("aml_fast_mixer_inport_get_pcm_info error = %d", ret);
        return -1;
    }

    aml_fast_mixer_pcm_data_st fast_pcm_data;
    memset(&fast_pcm_data, 0, sizeof(aml_fast_mixer_pcm_data_st));
    void *temp_pcm_areas = NULL;
    fast_pcm_data.pcm_areas = temp_pcm_areas;

    /* call hwmixer pcm mmap begin for get addr */
    ret = aml_fast_mixer_inport_pcm_func(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId,
                                         AML_FAST_MIXER_PCM_MMAP_BEGIN, &fast_pcm_data);
    if (ret < 0) {
        AM_LOGE("AML_FAST_MIXER_PCM_MMAP_BEGIN error");
        return ret;
    }

    /* update addr and fd */
    pstParam->pu8MmapAddr = (unsigned char *)fast_pcm_data.pcm_areas;
    int pcm_fd = aml_fast_mixer_inport_pcm_func(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId,
                                                AML_FAST_MIXER_PCM_GET_POLL_FD, NULL);

    /* update buffer size */
    int buf_frames = aml_fast_mixer_inport_pcm_func(pstMmapClient->pPostMixer,
                                                             pstMmapClient->s32PostMixPortId,
                                                             AML_FAST_MIXER_PCM_GET_BUFFER_SIZE,
                                                             NULL);

    if (buf_frames < 0) {
        AM_LOGE("%s get buffer frames failed, ret = %d", __func__, buf_frames);
        pstParam->u32BufferSize = 0;
        fast_pcm_data.frames = 0;
        return -1;
    } else {
        fast_pcm_data.frames = (unsigned int)buf_frames;
        pstParam->u32BufferSize = aml_fast_mixer_inport_pcm_func(pstMmapClient->pPostMixer,
                                                                 pstMmapClient->s32PostMixPortId,
                                                                 AML_FAST_MIXER_PCM_FRAMES_TO_BYTES,
                                                                 &fast_pcm_data);
        if (pstParam->u32BufferSize == 0 && buf_frames > 0) {
            AM_LOGE("%s frames=%u but buffer size=0", __func__, buf_frames);
        }
    }

    AM_LOGD("pu8MmapAddr = %p, pcm_fd = %d, buf_frames = %d, u32BufferSize = %d",
             pstParam->pu8MmapAddr, pcm_fd, buf_frames, pstParam->u32BufferSize);

    info->shared_memory_address = pstParam->pu8MmapAddr;
    info->shared_memory_fd = pcm_fd;
    info->buffer_size_frames = buf_frames;
    info->burst_size_frames = pstParam->stHwMixerPcmCfg.period_size;

    /* call hwmixer pcm mmap commit for sync ptr */
    memset(info->shared_memory_address, 0, buf_frames);
    fast_pcm_data.frames = info->burst_size_frames;
    ret = aml_fast_mixer_inport_pcm_func(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId,
                                         AML_FAST_MIXER_PCM_MMAP_COMMIT, &fast_pcm_data);
    if (ret < 0) {
        AM_LOGE("AML_FAST_MIXER_PCM_MMAP_COMMIT error");
    } else {
        AM_LOGD("AML_FAST_MIXER_PCM_MMAP_COMMIT success ret = %d", ret);
        ret = 0;
    }

    return ret;
}

static bool mmap_audio_get_buffer_ready(void *pstManager, int client_id)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    bool ready = false;

    if (pstManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstManager, client_id);
        return ready;
    }
    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient != NULL) {
        ready = pstMmapClient->bBufferReady;
    }
    return ready;
}

static int mmap_audio_process_client_data(aml_mmap_audio_manager_st *pstMmapManager, aml_mmap_audio_client_st *pstMmapClient, int frames)
{
    if (pstMmapClient == NULL || frames <= 0) {
        return -1;
    }
    int                      ret = 0;
    int                      ret_frames = 0;
    struct aml_stream_out    *out = pstMmapClient->stStream;
    aml_mmap_audio_param_st  *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    unsigned char            *pu8CurReadAddr = pstParam->pu8CurReadAddr;
    unsigned char            *pu8StartAddr = pstParam->pu8MmapAddr;
    unsigned int             u32BurstSizeByte = frames * pstParam->u32FrameSize;
    unsigned char            *pu8TempBufferAddr = NULL;
    struct timespec          timestamp;
    char                     aaudio_name[64];
    int64_t                  last_time_ns = pstParam->time_nanoseconds;


    if (!mmap_audio_client_is_active(pstMmapClient)) {
        pstMmapClient->u32BytesAvail = 0;
        pstMmapClient->u32FramesAvail = 0;
        return 0;
    }

    ret = aml_audio_check_and_realloc((void **)&pstMmapClient->pu8TempBuf, &pstMmapClient->uxTempBufLen, u32BurstSizeByte);
    if ((ret != 0) || (pstMmapClient->pu8TempBuf == NULL)) {
        AM_LOGE("allocate tempBuf(%d bytes) failed", u32BurstSizeByte);
        return -1;
    }
    pu8TempBufferAddr = pstMmapClient->pu8TempBuf;

    if (pstMmapClient->status == MMAP_START) {
       AM_LOGI("client %d ====> start", pstMmapClient->s32AllocId);
       pu8CurReadAddr = pu8StartAddr;
       pstParam->u32FramePosition = 0;
       clock_gettime(CLOCK_MONOTONIC, &timestamp);
       pstParam->time_nanoseconds = (long long)timestamp.tv_sec * NSEC_PER_SEC + (long long)timestamp.tv_nsec;
       pstMmapClient->status = MMAP_START_DONE;
       last_time_ns = 0;
    }

    unsigned int u32RemainSizeByte =  (pstParam->u32BufferSize + pu8StartAddr) - pu8CurReadAddr;
    if (u32RemainSizeByte >= u32BurstSizeByte) {

        memcpy(pu8TempBufferAddr, pu8CurReadAddr, u32BurstSizeByte);
        memset(pu8CurReadAddr, 0, u32BurstSizeByte);
        pu8CurReadAddr += u32BurstSizeByte;
    } else {
        memcpy(pu8TempBufferAddr, pu8CurReadAddr, u32RemainSizeByte);
        memset(pu8CurReadAddr, 0, u32RemainSizeByte);

        memcpy(pu8TempBufferAddr + u32RemainSizeByte, pu8StartAddr, u32BurstSizeByte - u32RemainSizeByte);
        memset(pu8StartAddr, 0, u32BurstSizeByte - u32RemainSizeByte);
        pu8CurReadAddr = pu8StartAddr + u32BurstSizeByte - u32RemainSizeByte;
    }
    pstParam->u32FramePosition += frames;
    pstParam->pu8CurReadAddr = pu8CurReadAddr;
    // Absolute time must be used when get timestamp.
    clock_gettime(CLOCK_MONOTONIC, &timestamp);
    pstParam->time_nanoseconds = (long long)timestamp.tv_sec * NSEC_PER_SEC + (long long)timestamp.tv_nsec;

    if (get_debug_value(AML_DEBUG_AUDIOHAL_LEVEL_DETECT)) {
        memset(aaudio_name, 0, sizeof(aaudio_name));
        snprintf(aaudio_name, sizeof(aaudio_name)-1, "aaudio_in_%d", pstMmapClient->s32AllocId);
        check_audio_level(aaudio_name, pu8TempBufferAddr, u32BurstSizeByte);
    }

    if (get_debug_value(AML_DEBUG_AUDIOHAL_DETECT_ZERO_DATA)) {
        int64_t diff_time_ms = (pstParam->time_nanoseconds - last_time_ns)/NSEC_PER_MSEC;
        memset(aaudio_name, 0, sizeof(aaudio_name));
        snprintf(aaudio_name, sizeof(aaudio_name)-1, "aaudio_%d", pstMmapClient->s32AllocId);
        aml_check_buffer_zero_data(aaudio_name, pu8TempBufferAddr, u32BurstSizeByte, out->hal_ch, out->hal_format);

        if (last_time_ns > 0 && (diff_time_ms >= MMAP_WRITE_PERIOD_TIME_MS*2)) {
            memset(aaudio_name, 0, sizeof(aaudio_name));
            snprintf(aaudio_name, sizeof(aaudio_name)-1, "aaudio_%d_gap", pstMmapClient->s32AllocId);
            aml_audio_trace_int(aaudio_name, diff_time_ms);
            ALOGI("%s : atrace name(value) : %s %" PRId64 "", __func__, aaudio_name, diff_time_ms);
            property_set(AML_TRACE_STREAM_ZERO_PROP, "1");
        }
    }

    if (get_debug_value(AML_DUMP_AUDIOHAL_MMAP)) {
        char filepath[64];
        memset(filepath, 0, sizeof(filepath));
        snprintf(filepath, sizeof(filepath)-1, "%s_%d", MMAP_INPUT_FILE, pstMmapClient->s32AllocId);
        aml_dump_audio_bitstreams(filepath, pu8TempBufferAddr, u32BurstSizeByte);
    }

    apply_volume(out->volume_l, pu8TempBufferAddr, 2, u32BurstSizeByte);
    pstMmapClient->u32BytesAvail = u32BurstSizeByte;
    pstMmapClient->u32FramesAvail = frames;
    ret_frames = frames;

    if (pstMmapManager->bNetflixStreamMute && out->is_netflix_src_stream) {
        if (!pstMmapClient->bMute) {
            if (out->hal_format == AUDIO_FORMAT_PCM_32_BIT) {
                audio_fade_func_32bit(pu8TempBufferAddr, u32BurstSizeByte, 0, out->hal_ch);
            } else {
                audio_fade_func_16bit(pu8TempBufferAddr, u32BurstSizeByte, 0, out->hal_ch);
            }
            pstMmapClient->bMute = true;
        } else {
            memset(pu8TempBufferAddr, 0, u32BurstSizeByte);
        }
    }

    // NTS AUDIO-AGGRPLAYDELAY
    // All ui audio data should be played and stop-start latency still be short.
    pthread_mutex_lock(&pstMmapClient->statusMutex);
    if (pstMmapClient->status == MMAP_STOP) {
        int64_t interval_ns = pstParam->time_nanoseconds - pstParam->s64BufferEmptyNs;
        if (pstMmapClient->status == MMAP_STOP && interval_ns >= 0) {
            pstMmapClient->status = MMAP_STOP_DONE;
            memset(pstParam->pu8MmapAddr, 0, pstParam->u32BufferSize);
            pstParam->u32FramePosition = 0;
            pstParam->s64BufferEmptyNs = 0;

            if (pstMmapClient->s32PostMixPortId >= 0) {
                aml_fast_mixer_inport_send_message(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId, AML_FAST_MIXER_MSG_STOP);
            }
            AM_LOGI("stream %p, client id %d, stop_done", out, pstMmapClient->s32AllocId);
        }
    }
    pthread_mutex_unlock(&pstMmapClient->statusMutex);

    if (pstMmapClient->s32PostMixPortId >= 0) {
        if (!pstMmapClient->bCallbackEnable) {
            aml_fast_mixer_inport_write(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId, pu8TempBufferAddr, u32BurstSizeByte);
            ret_frames = 0;
        }
        pstMmapClient->u32BytesAvail = 0;
        pstMmapClient->u32FramesAvail = 0;
    }

    if (out->dev->debug_flag || get_debug_value(AML_DEBUG_AUDIOHAL_FAST_MIXER)) {
        int buffer_frames = pstParam->u32BufferSize/pstParam->u32FrameSize;
        AM_LOGI("Id %d, CurReadAddr:%p, RemainSize:%d, FramePosition:%d offset=%d",
            pstMmapClient->s32AllocId, pu8CurReadAddr, u32RemainSizeByte, pstParam->u32FramePosition,
            pstParam->u32FramePosition % buffer_frames);
    }
    return ret_frames;
}


int mmap_audio_process_data(void *pstManager, int frames)
{
    int client_id = 0;
    int ret_frames = 0;
    int process_frames = 0;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    if (pstMmapManager == NULL) {
        return -1;
    }

    pstMmapManager->u32ProcessFrames = 0;
    for (client_id = 0; client_id < AML_MMAP_AUDIO_CLIENT_MAX_NUM; client_id++) {
        pstMmapClient = pstMmapManager->pstClientList[client_id];
        if (pstMmapClient && pstMmapClient->stStream) {
            if (pstMmapClient->s32PostMixPortId >= 0
                && pstMmapClient->bCallbackEnable) {
                // callback will call mmap_audio_process_client_data, here to skip ...
                continue;
            }
            process_frames = mmap_audio_process_client_data(pstMmapManager, pstMmapClient, frames);
            if (process_frames > 0) {
                ret_frames = process_frames;
                pstMmapManager->u32ProcessFrames = process_frames;
            }
        }
    }
    return ret_frames;
}


int mmap_audio_prepare_merge(void *pstManager, struct audioCfg *pstMergeCfg)
{
    int client_id = 0;
    uint32_t sampleRate = 0;
    struct audioCfg *pstClientCfg = NULL;
    uint32_t in_max_ch_count = 1;
    audio_channel_mask_t in_max_ch_mask = AUDIO_CHANNEL_OUT_MONO;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    aml_pcm_mixing_st         *pstMultichMixer = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;

    if (pstMmapManager == NULL || pstMergeCfg == NULL) {
        return -1;
    }

    for (client_id = 0; client_id < AML_MMAP_AUDIO_CLIENT_MAX_NUM; client_id++) {
        pstMmapClient = pstMmapManager->pstClientList[client_id];
        if (pstMmapClient == NULL || pstMmapClient->bCallbackEnable) {
            // bCallbackEnable data will not be merged, here to skip.
            continue;
        }
        pstClientCfg = &pstMmapClient->stCfg;
        sampleRate = pstClientCfg->sampleRate;
        if (pstClientCfg->channelCnt > in_max_ch_count) {
            in_max_ch_count = pstClientCfg->channelCnt;
            in_max_ch_mask = pstClientCfg->channelMask;
        }
    }

    if (pstClientCfg == NULL) {
        AM_LOGW("can not find an active client");
        return -1;
    }
    memset(pstMergeCfg, 0, sizeof(*pstMergeCfg));
    pstMergeCfg->sampleRate = 48000;
    pstMergeCfg->channelCnt = in_max_ch_count;
    pstMergeCfg->channelMask = in_max_ch_mask;
    pstMergeCfg->format = pstClientCfg->format;
    pstMergeCfg->frame_size = audio_bytes_per_frame(pstMergeCfg->channelCnt, pstMergeCfg->format);
    return 0;
}


static int _mmap_audio_merge_data(void *pstManager, const struct audioCfg *pstMergeCfg, void **pp_output_buf)
{
    int ret = 0;
    int client_id = 0;
    int active_num = 0;
    uint32_t mixed_data_size = 0;
    uint32_t u32ProcessFrames = 0;
    aml_mmap_audio_client_st  *pstMmapClient = NULL;
    aml_pcm_mixing_st         *pstMultichMixer = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;

    if (pstMmapManager == NULL
        || pstMmapManager->u32ProcessFrames == 0
        || pstMergeCfg->frame_size == 0
        || pp_output_buf == NULL) {
        return 0;
    }
    if (pstMmapManager->u32ProcessFrames != pstMmapManager->s32WriteSizeFrame) {
        AM_LOGW("MMAP writeSizeFrame(%d) != processFrames(%d), maybe abnormal !",
            pstMmapManager->s32WriteSizeFrame, pstMmapManager->u32ProcessFrames);
    }

    for (client_id = 0; client_id < AML_MMAP_AUDIO_CLIENT_MAX_NUM; client_id++) {
        pstMmapClient = pstMmapManager->pstClientList[client_id];
        if (pstMmapClient && pstMmapClient->u32FramesAvail) {
            active_num++;
        }
    }
    if (active_num <= 0) {
        AM_LOGV("active_num %d", active_num);
        return 0;
    }

    u32ProcessFrames = pstMmapManager->u32ProcessFrames;
    pstMultichMixer = &pstMmapManager->stMultichMixer;
    if (memcmp(&pstMultichMixer->cfg, pstMergeCfg, sizeof(*pstMergeCfg))
        || pstMultichMixer->mixed_frames < u32ProcessFrames) {
        AM_LOGI("multichMixer config change, re-init");
        deinit_aml_pcm_mixer(pstMultichMixer);
        if (init_aml_pcm_mixer(pstMultichMixer, pstMergeCfg, u32ProcessFrames)) {
            AM_LOGI("init multichMixer failed !");
            return -1;
        }
    }

    pcm_mixer_mix_start(pstMultichMixer);
    for (client_id = 0; client_id < AML_MMAP_AUDIO_CLIENT_MAX_NUM; client_id++) {
        pstMmapClient = pstMmapManager->pstClientList[client_id];
        if (pstMmapClient && pstMmapClient->u32FramesAvail) {

            pcm_mixer_add_data(pstMultichMixer, pstMmapClient->pu8TempBuf, \
                        pstMmapClient->u32FramesAvail, &pstMmapClient->stCfg);
            pstMmapClient->u32FramesAvail = 0;
            pstMmapClient->u32BytesAvail = 0;
        }
    }
    pcm_mixer_mix_end(pstMultichMixer);

    pstMmapManager->u32ProcessFrames = 0;
    *pp_output_buf = pstMultichMixer->mixed_buf;
    mixed_data_size = u32ProcessFrames * pstMergeCfg->frame_size;

    return mixed_data_size;
}

int mmap_audio_merge_data(void *pstManager, const struct audioCfg *pstMergeCfg, uint8_t *pu8DataBuf, uint32_t u32DataBytes)
{
    void *data_ptr = NULL;
    uint32_t data_size = 0;
    uint32_t u32CopyBytes = 0;

    data_size = _mmap_audio_merge_data(pstManager, pstMergeCfg, &data_ptr);
    if (data_size <= 0) {
        return 0;
    }

    u32CopyBytes = data_size;
    if (u32CopyBytes > u32DataBytes) {
        AM_LOGW("buffer too small, truncate data bytes %d -> %d", u32CopyBytes, u32DataBytes);
        u32CopyBytes = u32DataBytes;
    }
    memcpy(pu8DataBuf, data_ptr, u32CopyBytes);
    return u32CopyBytes;
}

int mmap_audio_merge_data_to_rbuffer(void *pstManager, const struct audioCfg *pstMergeCfg, struct ring_buffer *rbuffer)
{
    void *data_ptr = NULL;
    uint32_t data_size = 0;
    uint32_t u32CopyBytes = 0;

    data_size = _mmap_audio_merge_data(pstManager, pstMergeCfg, &data_ptr);
    if (data_size <= 0) {
        return 0;
    }
    u32CopyBytes = ring_buffer_write(rbuffer, data_ptr, data_size, UNCOVER_WRITE);
    return u32CopyBytes;
}


bool mmap_audio_has_active_client(void *pstManager)
{
    int client_id = 0;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    if (pstMmapManager == NULL) {
        return false;
    }

    pthread_mutex_lock(&pstMmapManager->mutex);
    for (client_id = 0; client_id < AML_MMAP_AUDIO_CLIENT_MAX_NUM; client_id++) {
        pstMmapClient = pstMmapManager->pstClientList[client_id];
        if (pstMmapClient && pstMmapClient->stStream) {
            if (mmap_audio_client_is_active(pstMmapClient)) {
                pthread_mutex_unlock(&pstMmapManager->mutex);
                return true;
            }
        }
    }
    pthread_mutex_unlock(&pstMmapManager->mutex);
    return false;
}

bool mmap_audio_writer_should_standby(void *pstManager)
{
    int client_id = 0;
    bool standby = true;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    if (pstManager == NULL) {
        return true;
    }

    pthread_mutex_lock(&pstMmapManager->mutex);
    for (client_id = 0; client_id < AML_MMAP_AUDIO_CLIENT_MAX_NUM; client_id++) {
        pstMmapClient = pstMmapManager->pstClientList[client_id];
        if (pstMmapClient && pstMmapClient->stStream) {
            if (mmap_audio_client_is_active(pstMmapClient)) {
                if (!(pstMmapClient->s32PostMixPortId >= 0
                    && pstMmapClient->bCallbackEnable)) {
                    standby = false;
                    break;
                }
            }
        }
    }
    pthread_mutex_unlock(&pstMmapManager->mutex);
    return standby;
}

int mmap_audio_max_client_num()
{
    return AML_MMAP_AUDIO_CLIENT_MAX_NUM;
}


int mmap_audio_read_client_data(void *pstManager, int client_id, uint8_t *pu8DataBuf, uint32_t u32BufBytes)
{
    int ret = 0;
    uint32_t u32CopyBytes = 0;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    uint32_t u32ProcessFrames = 0;

    if (pstMmapManager == NULL) {
        return -1;
    }
    if (client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid client_id %d", client_id);
        return -1;
    }
    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient == NULL || pstMmapClient->u32BytesAvail == 0) {
        return 0;
    }

    u32CopyBytes = pstMmapClient->u32BytesAvail;
    if (u32CopyBytes > u32BufBytes) {
        AM_LOGW("buffer too small, truncate data bytes %d -> %d", u32CopyBytes, u32BufBytes);
        u32CopyBytes = u32BufBytes;
    }

    memcpy(pu8DataBuf, pstMmapClient->pu8TempBuf, u32CopyBytes);
    pstMmapClient->u32BytesAvail = 0;
    pstMmapClient->u32FramesAvail = 0;
    return u32CopyBytes;
}

void mmap_audio_set_netflix_stream_mute(void *pstManager, bool mute)
{
    int client_id = 0;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    if (pstMmapManager == NULL) {
        return;
    }
    pstMmapManager->bNetflixStreamMute = mute;

    pthread_mutex_lock(&pstMmapManager->mutex);
    for (client_id = 0; client_id < AML_MMAP_AUDIO_CLIENT_MAX_NUM; client_id++) {
        pstMmapClient = pstMmapManager->pstClientList[client_id];
        if (pstMmapClient == NULL
            || pstMmapClient->stStream == NULL
            || pstMmapClient->s32PostMixPortId < 0
            || pstMmapClient->pPostMixer == NULL
            || !pstMmapClient->stStream->is_netflix_src_stream
            || !pstMmapClient->bUseHwmixer) {
            continue;
        }
        // only hw mixer need to set mute event
        aml_fast_mixer_inport_set_mute(pstMmapClient->pPostMixer, pstMmapClient->s32PostMixPortId, mute);
    }
    pthread_mutex_unlock(&pstMmapManager->mutex);
}

static int mmap_audio_read_callback(void *callback_data, bool drop_enable, void* buffer, int bytes)
{
    int frame_size = 1;
    int read_frames = 1;
    int read_bytes = 0;
    int request_frames = 1;
    struct aml_stream_out *out = NULL;
    aml_mmap_audio_manager_st *pstMmapManager = NULL;
    aml_mmap_audio_client_st *pstMmapClient = (aml_mmap_audio_client_st *)callback_data;

    if (pstMmapClient == NULL || pstMmapClient->stStream == NULL || buffer == NULL || bytes <= 0) {
        AM_LOGE("invalid param : pstMmapClient %p, stStream %p, buffer %p, bytes %d",
            pstMmapClient, pstMmapClient->stStream, buffer, bytes);
        return -1;
    }
    frame_size = pstMmapClient->stCfg.frame_size;
    if (frame_size <= 0) {
        AM_LOGE("invalid pstMmapClient(id %d) frames_size %d", pstMmapClient->s32AllocId, frame_size);
        return -1;
    }
    request_frames = bytes / frame_size;
    out = pstMmapClient->stStream;
    pstMmapManager = out->mmap_audio_manager;
    if (!mmap_audio_client_is_active(pstMmapClient)) {
        return 0;
    }

    read_frames = mmap_audio_process_client_data(pstMmapManager, pstMmapClient, request_frames);
    if (read_frames != request_frames) {
        AM_LOGD("read_frames %d, request_frames %d", read_frames, request_frames);
    }
    read_bytes = read_frames * frame_size;
    if (drop_enable) {
        return 0;
    }

    if (read_frames > 0) {
        memcpy(buffer, pstMmapClient->pu8TempBuf, read_bytes);
    }
    return read_bytes;
}


int mmap_audio_enable_post_mix(void *pstManager, int client_id, void *post_mixer, bool enable)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;
    aml_mmap_audio_client_st *pstMmapClient = NULL;

    if (pstManager == NULL || client_id < 0 || client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM) {
        AM_LOGE("invalid param : pstManager %p, client_id %d", pstManager, client_id);
        return -1;
    }

    pstMmapClient = pstMmapManager->pstClientList[client_id];
    if (pstMmapClient == NULL) {
        AM_LOGW("no mmap client");
        return -1;
    }

    struct aml_stream_out *out = pstMmapClient->stStream;
    aml_mmap_audio_param_st *pstParam = (aml_mmap_audio_param_st *)out->pstMmapAudioParam;
    /* init with sw mixer type */
    pstParam->fastMixType = AML_FAST_MIX_TYPE_SW;

    if (enable) {
        // Currently, low latency stream all use callback
        if (out->aaudio_low_latency) {
            pstMmapClient->bCallbackEnable = true;
            AM_LOGI("stream %p, bCallbackEnable", out);
        }
        if (pstMmapClient->s32PostMixPortId < 0) {
            aml_fast_mixer_inport_param_st mixer_param;

            memset(&mixer_param, 0, sizeof(mixer_param));
            memcpy(&mixer_param.config, &pstMmapClient->stCfg, sizeof(mixer_param.config));
            /* try with hwmixer mmap noirq type from json config and format */
            if (pstMmapManager->bEnableHwmixerFlow &&
                out->aaudio_low_latency &&
                out->hal_format == AUDIO_FORMAT_PCM_32_BIT) {
                if (aml_hwmixer_is_avail()) {
                    pstParam->fastMixType = AML_FAST_MIX_TYPE_HW_NOIRQ;
                }
            }
            /* init inport parameters */
            mixer_param.mixer_type = pstParam->fastMixType;

            if (pstMmapClient->bCallbackEnable) {
                mixer_param.read_callback = mmap_audio_read_callback;
                mixer_param.callback_data = pstMmapClient;
                AM_LOGI("use fast mixer callback");
            } else {
                mixer_param.start_threshold_frame = MMAP_POST_MIX_START_THRESHOLD_FRAMES;
                mixer_param.buffer_frame_count = MMAP_POST_MIX_BUFFER_NUM * MMAP_WRITE_SIZE_FRAME;
                mixer_param.estimate_buffer_level = true;
                AM_LOGI("use fast mixer ringbuffer");
            }
            mixer_param.disable_fading = true;

            pstMmapClient->pPostMixer = post_mixer;
            pstMmapClient->s32PostMixPortId = aml_fast_mixer_inport_add(post_mixer, &mixer_param);

            /* retry add inport with sw mixer type if hw mixer noirq fail */
            if (pstMmapClient->s32PostMixPortId < 0 && pstParam->fastMixType == AML_FAST_MIX_TYPE_HW_NOIRQ) {
                pstParam->fastMixType = AML_FAST_MIX_TYPE_SW;
                pstMmapClient->s32PostMixPortId = aml_fast_mixer_inport_add(post_mixer, &mixer_param);
            }

            if (pstMmapClient->s32PostMixPortId < 0) {
                AM_LOGE("client_id %d enable post mix fail !", client_id);
                pstMmapClient->pPostMixer = NULL;
            } else {
                AM_LOGI("client_id %d enable post mix (port id %d)", client_id, pstMmapClient->s32PostMixPortId);
            }
            /* update flag whether use hwmixer or not */
            if (pstParam->fastMixType == AML_FAST_MIX_TYPE_HW_NOIRQ) {
                pstMmapClient->bUseHwmixer = true;
            } else {
                pstMmapClient->bUseHwmixer = false;
            }
        } else {
            AM_LOGD("client_id %d already enable post mix (port id %d)", client_id, pstMmapClient->s32PostMixPortId);
        }
    } else {
        if (pstMmapClient->s32PostMixPortId < 0) {
            AM_LOGD("client_id %d does not enable post mix", client_id);
        } else {
            AM_LOGI("client_id %d remove post mix (port id %d)", client_id, pstMmapClient->s32PostMixPortId);
            aml_fast_mixer_inport_remove(post_mixer, pstMmapClient->s32PostMixPortId);
            pstMmapClient->s32PostMixPortId = -1;
            pstMmapClient->pPostMixer = NULL;
        }
    }
    return 0;
}

void mmap_stream_wait_stop_complete(struct aml_stream_out *out)
{
    aml_mmap_audio_manager_st *pstMmapManager = NULL;
    aml_mmap_audio_client_st *pstMmapClient = NULL;
    int retry_count = 8;

    if (out == NULL
        || out->mmap_audio_client_id < 0
        || out->mmap_audio_client_id >= AML_MMAP_AUDIO_CLIENT_MAX_NUM
        || out->mmap_audio_manager == NULL) {
        return;
    }
    pstMmapManager = out->mmap_audio_manager;
    pstMmapClient = pstMmapManager->pstClientList[out->mmap_audio_client_id];
    if (pstMmapClient == NULL) {
        return;
    }

    while (mmap_audio_client_is_active(pstMmapClient) && retry_count >= 0) {
        aml_audio_sleep(4*1000);
        retry_count --;
        AM_LOGI("wait client %d stop done", pstMmapClient->s32AllocId);
    }
}

int mmap_audio_get_write_frame(void *pstManager)
{
    aml_mmap_audio_manager_st *pstMmapManager = pstManager;

    if (pstMmapManager == NULL) {
        return 0;
    }
    return pstMmapManager->s32WriteSizeFrame;
}
