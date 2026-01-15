/*
 * Copyright (C) 2021 Amlogic Corporation.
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



#define LOG_TAG "audio_mediasync_manager"
#define LOG_NDEBUG 0
#include <errno.h>
#include <pthread.h>
#include <sys/time.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <stdint.h>
#include <inttypes.h>
#include <cutils/log.h>
#include <string.h>
#include <errno.h>
#include <sys/utsname.h>
#include <cutils/properties.h>
#include "audio_hw_utils.h"
#include "audio_mediasync_manager.h"

typedef struct media_sync_info {
    void *handle;
    int32_t id;
    // Sometimes NTS(fly audio) two output streams use same mediasync id,
    // Can not simply release mediasync instance when close output stream.
    int ref_count;
} media_sync_info_t;

struct mediasync_manager {
	pthread_mutex_t lock;
    int mediasync_handle_count;
    bool manager_init_flag;
    media_sync_info_t mediasync[HW_SYNC_MAX];
};


void aml_mediasync_manager_init(struct mediasync_manager *mediasync_manager_handle)
{

    media_sync_info_t *pMediaSyncTable = mediasync_manager_handle->mediasync;
    mediasync_manager_handle->mediasync_handle_count = 0;
    mediasync_manager_handle->manager_init_flag = true;
	if (pthread_mutex_init(&mediasync_manager_handle->lock, NULL)) {
        ALOGE(" pthread_mutex_init(mediasync_manager_handle->lock) failed");
        return;
    }
    int index = 0;
    for (index = 0; index < HW_SYNC_MAX; ++index) {
        pMediaSyncTable[index].handle = NULL;
        pMediaSyncTable[index].id = -1;
    }
}

struct mediasync_manager *aml_get_mediasync_manager()
{
    struct aml_audio_device *aml_dev =  (struct aml_audio_device *)aml_adev_get_handle();
    if (!aml_dev->mediasync_manager) {
        aml_dev->mediasync_manager = aml_audio_calloc(1, sizeof(struct mediasync_manager));
        if (!aml_dev->mediasync_manager) {
            ALOGE("mediasync_manager_handle malloc failed");
            return NULL;
        }
        aml_mediasync_manager_init(aml_dev->mediasync_manager);
    }
    return aml_dev->mediasync_manager;
}

void aml_add_mediasync_info(void *pItem, int32_t id)
{
    struct mediasync_manager *mediasync_manager_handle = aml_get_mediasync_manager();
    if (!mediasync_manager_handle) {
        ALOGE("%s mediasync_manager_handle NULL", __FUNCTION__);
        return;
    }

	pthread_mutex_lock(&mediasync_manager_handle->lock);
    media_sync_info_t *pMediaSyncTable = mediasync_manager_handle->mediasync;
    int index = 0;
    for (index = 0; index < HW_SYNC_MAX; ++index) {
        if (pMediaSyncTable[index].handle == NULL) {
            pMediaSyncTable[index].handle = pItem;
            pMediaSyncTable[index].id = id;
            pMediaSyncTable[index].ref_count = 0;
            break;
        }
    }
    mediasync_manager_handle->mediasync_handle_count++;
    pthread_mutex_unlock(&mediasync_manager_handle->lock);
    if (index >= HW_SYNC_MAX) {
        AM_LOGW("no enough space to store mediasync info in MediaSyncTable");
    }
}

// return the media sync item ref_count
int aml_remove_mediasync_info(void *pItem)
{
    struct mediasync_manager *mediasync_manager_handle = aml_get_mediasync_manager();
    if (!mediasync_manager_handle) {
        ALOGE("%s mediasync_manager_handle NULL", __FUNCTION__);
        return 0;
    }
    pthread_mutex_lock(&mediasync_manager_handle->lock);
    media_sync_info_t *pMediaSyncTable = mediasync_manager_handle->mediasync;
    int index = 0;
    int ref_count = 0;
    for (index = 0; index < HW_SYNC_MAX; ++index) {
        if (pMediaSyncTable[index].handle == pItem) {
            pMediaSyncTable[index].ref_count--;
            ref_count = pMediaSyncTable[index].ref_count;
            if (ref_count <= 0) {
                pMediaSyncTable[index].handle = NULL;
                pMediaSyncTable[index].id = -1;
                mediasync_manager_handle->mediasync_handle_count--;
            }
            break;
        }
    }
	pthread_mutex_unlock(&mediasync_manager_handle->lock);
    return ref_count;
}

void aml_add_mediasync_ref_count(int32_t id)
{
    struct mediasync_manager *mediasync_manager_handle = aml_get_mediasync_manager();
    if (!mediasync_manager_handle) {
        ALOGE("%s mediasync_manager_handle NULL", __FUNCTION__);
        return;
    }
    pthread_mutex_lock(&mediasync_manager_handle->lock);
    media_sync_info_t *pMediaSyncTable = mediasync_manager_handle->mediasync;
    int index = 0;
    for (index = 0; index < HW_SYNC_MAX; ++index) {
        if (pMediaSyncTable[index].id == id) {
            pMediaSyncTable[index].ref_count++;
            break;
        }
    }
	pthread_mutex_unlock(&mediasync_manager_handle->lock);
}

void *aml_lookup_mediasync_handle(int32_t id)
{
    struct mediasync_manager *mediasync_manager_handle = aml_get_mediasync_manager();
    if (!mediasync_manager_handle) {
        ALOGE("%s mediasync_manager_handle NULL", __FUNCTION__);
        return NULL;
    }
	pthread_mutex_lock(&mediasync_manager_handle->lock);
    media_sync_info_t *pMediaSyncTable = mediasync_manager_handle->mediasync;

    int index = 0;
    void *pHandle = NULL;
    for (index = 0; index < HW_SYNC_MAX; ++index) {
        if (pMediaSyncTable[index].id == id) {
            pHandle = pMediaSyncTable[index].handle;
            break;
        }
    }
    pthread_mutex_unlock(&mediasync_manager_handle->lock);
    return pHandle;
}
