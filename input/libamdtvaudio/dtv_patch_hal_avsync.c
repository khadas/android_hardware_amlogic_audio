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
 *
 * Function:
 * this file is created for starting play avsync
 */

#define LOG_TAG "audio_hw_input_dtv"

#include <cutils/atomic.h>
#include <cutils/log.h>
#include <errno.h>
#include <fcntl.h>
#include <hardware/hardware.h>
#include <inttypes.h>
#include <linux/ioctl.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <system/audio.h>
#include <time.h>
#include <utils/Timers.h>
#include <hardware/audio.h>
#include <aml_android_utils.h>
#include <aml_data_utils.h>
#include "aml_audio_stream.h"
#include "audio_hw_utils.h"
#include "aml_audio_ms12_sync.h"
#include "dtv_patch.h"
#include "dtv_patch_hal_avsync.h"
#include "dtv_private_object.h"
#include "aml_ddp_dec_api.h"
#include "audio_hw_resource_mgr.h"
#include "aml_audio_device_manager.h"
#include "dolby_lib_api.h"

int32_t PtsServ_close(int PServerDev)
{
    int32_t ret = -1;
    if (PServerDev < 0) {
        ALOGE("PServerDev is fail\n");
        return ret;
    }

    ret = close(PServerDev);
    if (ret < 0) {
        ALOGE("close is fail\n");
    } else {
        PServerDev = -1;
    }
    return ret;
}

int32_t PtsServ_open()
{
    int32_t r = -1;
    int32_t retry_open_times = 0;
retry_open:
    r = open(PTSSERVER_DEVICE, O_WRONLY);
    if (r < 0) {
        if (errno != -13) {
            retry_open_times++;
            usleep(10000);
            if (retry_open_times < 20) {
                goto retry_open;
            }
        }
        ALOGE("PtsServ_open [%s] failed,ret=%d error=%d(%s) used_times=%d*10(ms)\n",
                                PTSSERVER_DEVICE ,
                                r,
                                errno,
                                strerror(errno),
                                retry_open_times);
    }
    return r;
}

int32_t PtsServ_ioctl(int32_t PServerDevId,
                             int32_t PServerCmd,
                             uint64_t param)
{
    int32_t ret = -1;
    if (PServerDevId < 0) {
        ALOGE("PtsServ_ioctl PServerDevId:%d\n", PServerDevId);
        return ret;
    }

    ret = ioctl(PServerDevId, PServerCmd, param);
    if (ret < 0) {
        ALOGE("PtsServ_ioctl cmd [%d] faided,ret:%d error:%d(%s)\n",
                PServerCmd, ret, errno,strerror(errno));
    }
    return ret;
}

int64_t lookup_apts_by_data_offset(struct aml_dtv_audio_instance *dtv_audio_instance, int64_t data_offset)
{
    checkout_pts_offset checkout_pts;
    int debug_enable = get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG);
    int64_t out_pts;
    /*look up the checkin list by dynamic margin size that valued by es data framesize */
    if (dtv_audio_instance->in_read_frame_size  && dtv_audio_instance->pts_margin != dtv_audio_instance->in_read_frame_size) {
        dtv_audio_instance->pts_margin = dtv_audio_instance->in_read_frame_size;
        PtsServ_ioctl(dtv_audio_instance->PServerDev, PTSSERVER_IOC_SET_OFFSET_MARGIN, (unsigned long)&dtv_audio_instance->pts_margin);
    }

    checkout_pts.offset = data_offset;
    if (dtv_audio_instance->PServerDev != -1) {
        PtsServ_ioctl(dtv_audio_instance->PServerDev, PTSSERVER_IOC_CHECKOUT_APTS, (unsigned long)&checkout_pts);
    }

    if (checkout_pts.pts_90k != -1) {
        out_pts = checkout_pts.pts_90k;
    } else {
        out_pts = 0;
    }
    if (debug_enable)
        ALOGD("offset:%" PRId64 " PtsServ_checkout_pts64:%" PRId64 " out_pts  %" PRId64 "\n",checkout_pts.offset, checkout_pts.pts_64, out_pts);

    return out_pts;

}
