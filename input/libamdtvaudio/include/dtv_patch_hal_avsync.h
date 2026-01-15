/*
 * Copyright (C) 2018 Amlogic Corporation.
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

#ifndef _DTV_PATCH_HAL_AVSYNC_H_
#define _DTV_PATCH_HAL_AVSYNC_H_

#define PTSSERVER_DEVICE "/dev/ptsserver"
#define PTSSERVER_IOC_MAGIC 'P'
#define PTSSERVER_IOC_CHECKOUT_APTS   _IOW(PTSSERVER_IOC_MAGIC, 0x12, int)
#define PTSSERVER_IOC_INSTANCE_STATIC_BINDER   _IOW(PTSSERVER_IOC_MAGIC, 0x13, int)
#define PTSSERVER_IOC_GET_LIST_SIZE   _IOW(PTSSERVER_IOC_MAGIC, 0x14, int)
#define PTSSERVER_IOC_INSTANCE_SET_ID   _IOW(PTSSERVER_IOC_MAGIC, 0x15, int)
#define PTSSERVER_IOC_SET_OFFSET_MARGIN   _IOW(PTSSERVER_IOC_MAGIC, 0x16, int)
typedef struct ps_alloc_para {
    uint32_t mMaxCount;
    uint32_t mLookupThreshold;
    uint32_t kDoubleCheckThreshold;
} ptsserver_alloc_para;

typedef struct checkoutptsoffset {
    uint64_t offset;
    uint64_t pts_90k;
    uint64_t pts_64;
} checkout_pts_offset;
struct aml_dtv_audio_instance;

int32_t PtsServ_open();
int32_t PtsServ_close(int PServerDev);
int32_t PtsServ_ioctl(int32_t PServerDevId,
                             int32_t PServerCmd,
                             uint64_t param);

int64_t lookup_apts_by_data_offset(struct aml_dtv_audio_instance *dtv_audio_instance, int64_t data_offset);

#endif  /* _DTV_PATCH_HAL_AVSYNC_H_ */
