/*
 * Copyright (C) 2010 Amlogic Corporation.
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



#define LOG_TAG "audio_hw_hal_utils"
//#define LOG_NDEBUG 0
#define __USE_GNU

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <sys/time.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <utils/Timers.h>
#include <cutils/log.h>
#include <cutils/str_parms.h>
#include <cutils/properties.h>
#include <linux/ioctl.h>
#include <hardware/audio_alsaops.h>
#include <hardware/hardware.h>
#include <system/audio.h>
#include <hardware/audio.h>
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <cutils/sched_policy.h>
#include <string.h>
#include <sys/resource.h>


#define ATRACE_TAG ATRACE_TAG_AUDIO
#include <cutils/trace.h>

#include "audio_hw_utils.h"
#include "audio_hw.h"
#include "aml_audio_stream.h"

#include "audio_hwsync.h"
#include "amlAudioMixer.h"
#include <audio_utils/primitives.h>
#include "audio_bt_hal.h"
#include "audio_avsync_table_aml_ms12_v2.h"
#include "audio_hw_ms12_v2.h"
#include "tv_private_object.h"
#include "dtv_private_object.h"
#include "audio_hw_resource_mgr.h"
#include "device_patch.h"
#include "aml_audio_spdifout.h"
#include "dolby_lib_api.h"
#include "aml_mlock_library.h"
#include <ctype.h>
#include "aml_audio_sysfs.h"
#include "aml_audio_device_manager.h"
#include "aml_audio_ms12_sync.h"
#include "audio_hw_ms12_common.h"

#ifdef LOG_NDEBUG_FUNCTION
#define LOGFUNC(...) ((void)0)
#else
#define LOGFUNC(...) (ALOGD(__VA_ARGS__))
#endif

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif


//DRC Mode
#define DRC_MODE_BIT  0
#define DRC_HIGH_CUT_BIT 3
#define DRC_LOW_BST_BIT 16

#define WRITE_TIME_PRINT_THRESHOLD (100) // milliseconds

//add array of chip name,index is chip id
static const char* aml_chip_name[]= {
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, "m3", "m6,", "m6tv",
    "m6tvlite", "m8", "m6tvd", "m8baby", "g9tv", NULL, "g9bb", "gxbb",
    "gxtvbb", "gxl", "gxm", "txl", "txlx", "axg", "gxlx", "txhd",
    "g12a", "g12b", "gxlx2", "sm1", "a1", NULL, "tl1", "tm2",
    "c1", NULL, "sc2", "c2", "t5", "t5d", "t7", "s4",
    "t3", "p1", "s4d","t5w", "a5", "c3", "s5", "gxlx3",
    "a4", "t5m", "t3x", "t6w", "txhd2", "s1a", "s7", "s7d",
    "s6", "t6d", NULL, "t6x", "c4", "a9"
};

// add array of dd/ddp mute frame for mute function
const unsigned int muted_frame_dd[DD_MUTE_FRAME_SIZE] = {
    0x4e1ff872, 0x50000001, 0xcdc80b77, 0xe1ff2430, 0x9200fcf4, 0x5578fc02, 0x187f6186, 0x9f3eceaf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9,
    0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf7ff7cf9, 0x7cf93abe, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7,
    0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xdffcf3e7, 0xf3e7eaf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f,
    0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x7ff3cf9f, 0xcf9fabe7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c,
    0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xffce3e7d, 0x3e7caf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,
    0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xff3af9f7, 0x3891e53e, 0x89102244, 0x3fa0fd00, 0xc78f1de3, 0xdddd1ddd,     0xdc00,          0,          0,          0,
             0,          0, 0xbbbb003b, 0x6db6b6db, 0xcd6bdbe7, 0xb5af5ad6, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c,     0xe7c0, 0xbc780003, 0xbbbbf1e3, 0x8000bbbb,          0,          0,          0,
             0,          0,  0x7770000, 0xdb6d7776, 0x7cf9b6db, 0x5ad6ad6b, 0xe7cfb5f3, 0x7cf99f3e, 0xcf9ff3e7, 0xfbf03e7c,   0x67013e, 0x3c778f1e, 0x77707777,          0,          0,          0,
             0,          0,          0, 0xeedbeeee, 0xdb6f6db6, 0xad6b9f35, 0xbe7c5ad6, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7,          0, 0xe3c70ef1, 0xeeee8eee,     0xee00,          0,          0,
             0,          0,          0, 0xdddd001d, 0xb6dbdb6d, 0xe6b56df3, 0x5ad7ad6b, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e,     0xf3e0, 0xde3c0001, 0xdddd78f1, 0xc000dddd,          0,          0,
             0,          0,          0,  0x3bb0000, 0x6db6bbbb, 0xbe7cdb6d, 0xad6bd6b5, 0xf3e75af9, 0x3e7ccf9f, 0xe7cff9f3, 0x7c009f3e,   0x3b0000,     0xc07e,   0x7f01fa, 0xc78f403b, 0xbbbb1e3b,
        0xbbb8,          0,          0,          0,          0,          0, 0x77770000, 0xb6db776d, 0xcf9a6db7, 0xad6bd6b5, 0x7cf95f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x8000e7cf,  0x7780000, 0xc777f1e3,
    0x77007777,          0,          0,          0,          0,          0,    0xe0000, 0xedb6eeee, 0xb6f9db6d, 0xd6b5f35a, 0xe7cfad6b, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f73e7c, 0x7c00e002, 0x3c78cf1e,
    0xeeeeeeee,     0xe000,          0,          0,          0,          0,          0, 0xdddd01dd, 0x6db6b6db, 0x6b5adf3e, 0xad7cd6b5, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7,     0x3e00, 0xe3c7001d,
    0xdddd8f1d,     0xdddc,          0,          0,          0,          0,          0, 0x3bbb0000, 0xdb6dbbb6, 0xe7cdb6db, 0xd6b56b5a, 0x3e7caf9f, 0xe7cff9f3, 0x7cf99f3e, 0xc000f3e7,  0x3bc0000,
    0xe3bb78f1, 0xbb80bbbb,          0,          0,          0,          0,          0,    0x70000, 0x76db7777, 0xdb7c6db6, 0x6b5af9ad, 0xf3e7d6b5, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf89f3e,          0,
    0xfc007780, 0xf4000003, 0x778ffe80, 0x77771e3c, 0x70007777,          0,          0,          0,          0,          0,   0xee0000, 0xdb6deeee, 0x6f9fb6db, 0x6b5a35ad, 0x7cf9d6be, 0xcf9ff3e7,
    0xf9f33e7c, 0x9f00e7cf,    0xe0000, 0xc78ef1e3, 0xeeeeeeee,          0,          0,          0,          0,          0,          0, 0xdddb1ddd, 0xdb6d6db6, 0xb5adf3e6, 0xd7cf6b5a, 0x7cf99f3e,
    0xcf9ff3e7, 0xf9f33e7c,  0x4f8efc0, 0x3c78019e, 0xddddf1dd,     0xddc0,          0,          0,          0,          0,          0, 0xbbbb0003, 0xb6dbbb6d, 0x7cd66dbe, 0x6b5ab5ad, 0xe7cff9f3,
    0x7cf99f3e, 0xcf9ff3e7,     0x3e7c, 0x3bc70000, 0x3bbb8f1e, 0xb800bbbb,          0,          0,          0,          0,          0,   0x770000, 0x6db67777, 0xb7cfdb6d, 0xb5ad9ad6, 0x3e7c6b5f,
    0xe7cff9f3, 0x7cf99f3e, 0xcf80f3e7,    0x70000, 0xe3c778f1, 0x77777777,          0,          0,          0,          0,          0,          0, 0xeeed0eee, 0x6db6b6db, 0x5ad6f9f3, 0x6be7b5ad,
    0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e,     0xf000,  0x1f800ef,  0x8380000, 0xea4402ad, 0xfd8909ba,  0x7559e6c, 0xf4008783, 0x778ffe80, 0x77771e3c, 0x70007777,          0,          0,          0,
             0,          0,   0xee0000, 0xdb6deeee, 0x6f9fb6db, 0x6b5a35ad, 0x7cf9d6be, 0xcf9ff3e7, 0xf9f33e7c, 0x9f00e7cf,    0xe0000, 0xc78ef1e3, 0xeeeeeeee,          0,          0,          0,
             0,          0,          0, 0xdddb1ddd, 0xdb6d6db6, 0xb5adf3e6, 0xd7cf6b5a, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c,  0x4f8efc0, 0x3c78019e, 0xddddf1dd,     0xddc0,          0,          0,
             0,          0,          0, 0xbbbb0003, 0xb6dbbb6d, 0x7cd66dbe, 0x6b5ab5ad, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7,     0x3e7c, 0x3bc70000, 0x3bbb8f1e, 0xb800bbbb,          0,          0,
             0,          0,          0,   0x770000, 0x6db67777, 0xb7cfdb6d, 0xb5ad9ad6, 0x3e7c6b5f, 0xe7cff9f3, 0x7cf99f3e, 0xcf80f3e7,    0x70000, 0xe3c778f1, 0x77777777,          0,          0,
             0,          0,          0,          0, 0xeeed0eee, 0x6db6b6db, 0x5ad6f9f3, 0x6be7b5ad, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e,     0xf000,  0x1f800ef,  0x9600000, 0x678702c0, 0x7755b8ed,
    0x4cbcd453, 0xab7696aa, 0x4b47bdb4, 0xebe40734, 0x511930e9, 0x3ea40092, 0x684037ec, 0x9db490bc, 0x96bbccc3,  0xf17adba, 0xce80f164, 0x90c75984, 0x1598a7da, 0x20c19a22, 0x7202ee1d, 0xc1106588,
    0xd9bbc22c, 0x77b2c1c6, 0x56c22a12, 0x36a3b0d1, 0xfe80f400, 0x1e3c778f, 0x77777777,     0x7000,          0,          0,          0,          0,          0, 0xeeee00ee, 0xb6dbdb6d, 0x35ad6f9f,
    0xd6be6b5a, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,     0x9f00, 0xf1e3000e, 0xeeeec78e,     0xeeee,          0,          0,          0,          0,          0, 0x1ddd0000, 0x6db6dddb, 0xf3e6db6d,
    0x6b5ab5ad, 0x9f3ed7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xefc0f9f3,  0x19e04f8, 0xf1dd3c78, 0xddc0dddd,          0,          0,          0,          0,          0,    0x30000, 0xbb6dbbbb, 0x6dbeb6db,
    0xb5ad7cd6, 0xf9f36b5a, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f,          0, 0x8f1e3bc7, 0xbbbb3bbb,     0xb800,          0,          0,          0,          0,          0, 0x77770077, 0xdb6d6db6,
    0x9ad6b7cf, 0x6b5fb5ad, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9,     0xcf80, 0x78f10007, 0x7777e3c7,     0x7777,          0,          0,          0,          0,          0,  0xeee0000, 0xb6dbeeed,
    0xf9f36db6, 0xb5ad5ad6, 0xcf9f6be7, 0xf9f33e7c, 0x9f3ee7cf, 0xf0007cf9,   0xef0000,      0x1f8,   0x1f095c, 0x152cc7df, 0xe0a1af0b, 0xbd3f4b74, 0x71b859e9, 0xb4da9f21, 0x515fd7d9, 0xfe05c0db,
    0x819022dd, 0x96c4b6a1, 0xfc593cef, 0x7d127a7c, 0xcfac240e, 0xb6ec0a66, 0xed96e243, 0x3e5e6c62, 0x5c0a6d81, 0x1158a269, 0x1d0ecbd5, 0x39e9a681, 0x2ea4f735, 0xb2077aac,   0xfef3f4, 0x8f1e8077,
    0x77773c77,     0x7770,          0,          0,          0,          0,          0, 0xeeee0000, 0x6db6eedb, 0x9f35db6f, 0x5ad6ad6b, 0xf9f3be7c, 0x9f3ee7cf, 0xf3e77cf9,     0xcf9f,  0xef10000,
    0x8eeee3c7, 0xee00eeee,          0,          0,          0,          0,          0,   0x1d0000, 0xdb6ddddd, 0x6df3b6db, 0xad6be6b5, 0xcf9f5ad7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3ef7cf9, 0xf801c004,
    0x78f19e3c, 0xdddddddd,     0xc000,          0,          0,          0,          0,          0, 0xbbbb03bb, 0xdb6d6db6, 0xd6b5be7c, 0x5af9ad6b, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf,     0x7c00,
    0xc78f003b, 0xbbbb1e3b,     0xbbb8,          0,          0,          0,          0,          0, 0x77770000, 0xb6db776d, 0xcf9a6db7, 0xad6bd6b5, 0x7cf95f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x8000e7cf,
     0x7780000, 0xc777f1e3, 0x77007777,          0,          0,          0,          0,          0,    0xe0000, 0xedb6eeee, 0xb6f9db6d, 0xd6b5f35a, 0xe7cfad6b, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f03e7c,
             0, 0xf9e9ef00,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
};

const unsigned int muted_frame_ddp[DDP_MUTE_FRAME_SIZE] = {
    0x4e1ff872,  0xbe40715,  0x5f10b77, 0xfffa3f67,   0x484900,    0x40000,    0x80000, 0x6186e100, 0xff3a1861, 0xf9f3be7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7,
    0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0xfceae7df, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f,
    0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0xf3ab9f7f, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c,
    0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xceaf7dff, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,
    0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0x3abef7ff, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf,
    0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0xeb94dffc, 0x137ef8e0, 0xc3c7c280, 0x3bbb8f1e, 0xb800bbbb,          0,          0,          0,
             0,          0,   0x770000, 0x6db67777, 0xb7cfdb6d, 0xb5ad9ad6, 0x3e7c6b5f, 0xe7cff9f3, 0x7cf99f3e, 0xcfb9f3e7, 0x27d33873, 0xe3c778f1, 0x77777777,          0,          0,          0,
             0,          0,          0, 0xeeed0eee, 0x6db6b6db, 0x5ad6f9f3, 0x6be7b5ad, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xf21bf0d9, 0x1e3c876f, 0xeeee78ee,     0xeee0,          0,          0,
             0,          0,          0, 0xdddd0001, 0xdb6dddb6, 0x3e6bb6df, 0xb5ad5ad6, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0xe4e19f3e, 0x4de3cc9f, 0x1dddc78f, 0xdc00dddd,          0,          0,
             0,          0,          0,   0x3b0000, 0xb6dbbbbb, 0xdbe76db6, 0x5ad6cd6b, 0x9f3eb5af, 0xf3e77cf9, 0x3e7ccf9f, 0xe7c3f9f3, 0x6e1d67c8, 0xf1e3bc78, 0xbbbbbbbb,     0x8000,          0,
             0,          0,          0,          0, 0x77760777, 0xb6dbdb6d, 0xad6b7cf9, 0xb5f35ad6, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xffc0f804, 0x90008077, 0x614009bf, 0xc78f61e3, 0xdddd1ddd,
        0xdc00,          0,          0,          0,          0,          0, 0xbbbb003b, 0x6db6b6db, 0xcd6bdbe7, 0xb5af5ad6, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9c39e7dc, 0xbc7893e9, 0xbbbbf1e3,
    0x8000bbbb,          0,          0,          0,          0,          0,  0x7770000, 0xdb6d7776, 0x7cf9b6db, 0x5ad6ad6b, 0xe7cfb5f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf86c3e7c, 0xc3b7f90d, 0x3c778f1e,
    0x77707777,          0,          0,          0,          0,          0,          0, 0xeedbeeee, 0xdb6f6db6, 0xad6b9f35, 0xbe7c5ad6, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xe64f7270, 0xe3c7a6f1,
    0xeeee8eee,     0xee00,          0,          0,          0,          0,          0, 0xdddd001d, 0xb6dbdb6d, 0xe6b56df3, 0x5ad7ad6b, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xb3e4f3e1, 0xde3c370e,
    0xdddd78f1, 0xc000dddd,          0,          0,          0,          0,          0,  0x3bb0000, 0x6db6bbbb, 0xbe7cdb6d, 0xad6bd6b5, 0xf3e75af9, 0x3e7ccf9f, 0xe7cff9f3, 0x7c029f3e, 0x403b7fe0,
    0xfa00c800,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,    0x20000, 0x50186fd8, 0xe3c778f1, 0x77777777,          0,          0,
             0,          0,          0,          0, 0xeeed0eee, 0x6db6b6db, 0x5ad6f9f3, 0x6be7b5ad, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e,  0xe64f727, 0x1e3cfa6f, 0xeeee78ee,     0xeee0,          0,
             0,          0,          0,          0, 0xdddd0001, 0xdb6dddb6, 0x3e6bb6df, 0xb5ad5ad6, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x1b3e9f3e, 0xede34370, 0x1dddc78f, 0xdc00dddd,          0,
             0,          0,          0,          0,   0x3b0000, 0xb6dbbbbb, 0xdbe76db6, 0x5ad6cd6b, 0x9f3eb5af, 0xf3e77cf9, 0x3e7ccf9f, 0xe7dcf9f3, 0x93e99c39, 0xf1e3bc78, 0xbbbbbbbb,     0x8000,
             0,          0,          0,          0,          0, 0x77760777, 0xb6dbdb6d, 0xad6b7cf9, 0xb5f35ad6, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xf90df86c, 0x8f1ec3b7, 0x77773c77,     0x7770,
             0,          0,          0,          0,          0, 0xeeee0000, 0x6db6eedb, 0x9f35db6f, 0x5ad6ad6b, 0xf9f3be7c, 0x9f3ee7cf, 0xf3e77cf9,   0x9fcf9f,  0xef2f810, 0x37ec0001, 0x3c78280c,
    0xbbbbf1e3, 0x8000bbbb,          0,          0,          0,          0,          0,  0x7770000, 0xdb6d7776, 0x7cf9b6db, 0x5ad6ad6b, 0xe7cfb5f3, 0x7cf99f3e, 0xcf9ff3e7, 0xfb933e7c, 0x7d378732,
    0x3c778f1e, 0x77707777,          0,          0,          0,          0,          0,          0, 0xeedbeeee, 0xdb6f6db6, 0xad6b9f35, 0xbe7c5ad6, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0x21b80d9f,
    0xe3c776f1, 0xeeee8eee,     0xee00,          0,          0,          0,          0,          0, 0xdddd001d, 0xb6dbdb6d, 0xe6b56df3, 0x5ad7ad6b, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0x4e1cf3ee,
    0xde3cc9f4, 0xdddd78f1, 0xc000dddd,          0,          0,          0,          0,          0,  0x3bb0000, 0x6db6bbbb, 0xbe7cdb6d, 0xad6bd6b5, 0xf3e75af9, 0x3e7ccf9f, 0xe7cff9f3, 0x7c369f3e,
    0xe1db7c86, 0x1e3bc78f, 0xbbb8bbbb,          0,          0,          0,          0,          0,          0, 0x776d7777, 0x6db7b6db, 0xd6b5cf9a, 0x5f3ead6b, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,
    0xfc08804f,      0x779, 0x14069bf6, 0x78f11e3c, 0xdddddddd,     0xc000,          0,          0,          0,          0,          0, 0xbbbb03bb, 0xdb6d6db6, 0xd6b5be7c, 0x5af9ad6b, 0xcf9ff3e7,
    0xf9f33e7c, 0x9f3ee7cf, 0xc3997dc9, 0xc78f3e9b, 0xbbbb1e3b,     0xbbb8,          0,          0,          0,          0,          0, 0x77770000, 0xb6db776d, 0xcf9a6db7, 0xad6bd6b5, 0x7cf95f3e,
    0xcf9ff3e7, 0xf9f33e7c, 0x86cfe7cf, 0x3b7890dc, 0xc777f1e3, 0x77007777,          0,          0,          0,          0,          0,    0xe0000, 0xedb6eeee, 0xb6f9db6d, 0xd6b5f35a, 0xe7cfad6b,
    0x7cf99f3e, 0xcf9ff3e7, 0xf9f73e7c, 0x64fa270e, 0x3c786f1e, 0xeeeeeeee,     0xe000,          0,          0,          0,          0,          0, 0xdddd01dd, 0x6db6b6db, 0x6b5adf3e, 0xad7cd6b5,
    0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0x3e433e1b, 0xe3c770ed, 0xdddd8f1d,     0xdddc,          0,          0,          0,          0,          0, 0x3bbb0000, 0xdb6dbbb6, 0xe7cdb6db, 0xd6b56b5a,
    0x3e7caf9f, 0xe7cff9f3, 0x7cf99f3e, 0xc027f3e7,  0x3bcfe04, 0x4dfb8000,  0xf1e0a03, 0xeeee3c78, 0xe000eeee,          0,          0,          0,          0,          0,  0x1dd0000, 0xb6dbdddd,
    0xdf3e6db6, 0xd6b56b5a, 0xf9f3ad7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3ee4cf9f, 0x9f4de1cc, 0x8f1de3c7, 0xdddcdddd,          0,          0,          0,          0,          0,          0, 0xbbb63bbb,
    0xb6dbdb6d, 0x6b5ae7cd, 0xaf9fd6b5, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0xc86ec367, 0x78f11dbc, 0xbbbbe3bb,     0xbb80,          0,          0,          0,          0,          0, 0x77770007,
    0x6db676db, 0xf9addb7c, 0xd6b56b5a, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0x93877cfb, 0x378f327d, 0x77771e3c, 0x70007777,          0,          0,          0,          0,          0,   0xee0000,
    0xdb6deeee, 0x6f9fb6db, 0x6b5a35ad, 0x7cf9d6be, 0xcf9ff3e7, 0xf9f33e7c, 0x9f0de7cf, 0xb8769f21, 0xc78ef1e3, 0xeeeeeeee,          0,          0,          0,          0,          0,          0,
    0xdddb1ddd, 0xdb6d6db6, 0xb5adf3e6, 0xd7cf6b5a, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0xff02e013,      0x1de,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,    0x30000,  0x8a1e6a4,          0,          0,          0,          0,          0,

};

const unsigned int muted_frame_atmos[DDP_MUTE_FRAME_SIZE] = {
    0x4e1ff872,  0xbe40715,  0x5f10b77, 0xfffa3f67, 0x41014900, 0x20000f01, 0x10000000, 0x23840000, 0x18610186, 0xeaf987fc, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,
    0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xabe77ff3, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf,
    0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7dcf9f, 0xaf9fffce, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e,
    0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f73e7c, 0xbe7cff3a, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9,
    0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7dff9f3, 0xf9f3fcea, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7,
    0xf9f33e7c, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c, 0x9f7fe7cf, 0x53e3f3ae,   0x7f87fe, 0x1e3c80ef, 0xeeee78ee,     0xeee0,          0,          0,
             0,          0,          0, 0xdddd0001, 0xdb6dddb6, 0x3e6bb6df, 0xb5ad5ad6, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,  0x23f9f3e, 0x1de3e040, 0x1dddc78f, 0xdc00dddd,          0,          0,
             0,          0,          0,   0x3b0000, 0xb6dbbbbb, 0xdbe76db6, 0x5ad6cd6b, 0x9f3eb5af, 0xf3e77cf9, 0x3e7ccf9f, 0xe7c0f9f3,    0x30400, 0xf1e3bc78, 0xbbbbbbbb,     0x8000,          0,
             0,          0,          0,          0, 0x77760777, 0xb6dbdb6d, 0xad6b7cf9, 0xb5f35ad6, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0x8000f801, 0x8f1e4077, 0x77773c77,     0x7770,          0,
             0,          0,          0,          0, 0xeeee0000, 0x6db6eedb, 0x9f35db6f, 0x5ad6ad6b, 0xf9f3be7c, 0x9f3ee7cf, 0xf3e77cf9,   0x30cf9f,  0xef10008, 0x8eeee3c7, 0xee00eeee,          0,
             0,          0,          0,          0,   0x1d0000, 0xdb6ddddd, 0x6df3b6db, 0xad6be6b5, 0xcf9f5ad7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e07cf9,  0xb0657fb,  0x3ff1e40, 0xc077003f, 0x3c778f1e,
    0x77707777,          0,          0,          0,          0,          0,          0, 0xeedbeeee, 0xdb6f6db6, 0xad6b9f35, 0xbe7c5ad6, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0xf020011f, 0xe3c70ef1,
    0xeeee8eee,     0xee00,          0,          0,          0,          0,          0, 0xdddd001d, 0xb6dbdb6d, 0xe6b56df3, 0x5ad7ad6b, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e,  0x200f3e0, 0xde3c0001,
    0xdddd78f1, 0xc000dddd,          0,          0,          0,          0,          0,  0x3bb0000, 0x6db6bbbb, 0xbe7cdb6d, 0xad6bd6b5, 0xf3e75af9, 0x3e7ccf9f, 0xe7cff9f3, 0x7c009f3e, 0x203bc000,
    0x1e3bc78f, 0xbbb8bbbb,          0,          0,          0,          0,          0,          0, 0x776d7777, 0x6db7b6db, 0xd6b5cf9a, 0x5f3ead6b, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,    0x48018,
    0xf1e30778, 0x7777c777,     0x7700,          0,          0,          0,          0,          0, 0xeeee000e, 0xdb6dedb6, 0xf35ab6f9, 0xad6bd6b5, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0x2bfdf9f0,
     0xf208583, 0x583803e8,  0x86900ce,     0x81c0, 0x5e000c04, 0x2000b83f, 0x8443481f, 0xa27fe000, 0x40ffbe80, 0x81df3f00,  0x3fc0201,  0xa100402, 0x41501f80,  0x20a81f4, 0x20108400, 0x1f900074,
     0x384008f, 0xa9a90161, 0xa9a9a9a9, 0xa9a9a9a9, 0xa9a9a9a9,     0xa800, 0x60180001,     0x5954,    0x90000, 0x88dad018,    0xc0000,     0x1600,  0x3050000,     0x8000,          0,          0,
             0,          0,          0, 0x4492000c,     0x8000,          0,          0,          0,          0,          0,          0, 0xb2d00030,          0,          0,          0,          0,
             0,          0,     0x182c,          0, 0x61750002, 0x21802d12, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd,
    0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd,
    0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd,
    0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd,
    0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xcdcdcdcd, 0xffc0cd00, 0x1de30ff0, 0x1dddc78f, 0xdc00dddd,          0,
             0,          0,          0,          0,   0x3b0000, 0xb6dbbbbb, 0xdbe76db6, 0x5ad6cd6b, 0x9f3eb5af, 0xf3e77cf9, 0x3e7ccf9f, 0xe7c0f9f3,  0x80347fc, 0xf1e3bc78, 0xbbbbbbbb,     0x8000,
             0,          0,          0,          0,          0, 0x77760777, 0xb6dbdb6d, 0xad6b7cf9, 0xb5f35ad6, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f, 0x8000f800, 0x8f1e0077, 0x77773c77,     0x7770,
             0,          0,          0,          0,          0, 0xeeee0000, 0x6db6eedb, 0x9f35db6f, 0x5ad6ad6b, 0xf9f3be7c, 0x9f3ee7cf, 0xf3e77cf9,   0x30cf9f,  0xef10008, 0x8eeee3c7, 0xee00eeee,
             0,          0,          0,          0,          0,   0x1d0000, 0xdb6ddddd, 0x6df3b6db, 0xad6be6b5, 0xcf9f5ad7, 0xf9f33e7c, 0x9f3ee7cf, 0xf3e07cf9,  0x1010600, 0x78f1de3c, 0xdddddddd,
        0xc000,          0,          0,          0,          0,          0, 0xbbbb03bb, 0xdb6d6db6, 0xd6b5be7c, 0x5af9ad6b, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf, 0xff617c0a, 0xc80060c3,  0x7f87fe0,
    0xe3c70ef1, 0xeeee8eee,     0xee00,          0,          0,          0,          0,          0, 0xdddd001d, 0xb6dbdb6d, 0xe6b56df3, 0x5ad7ad6b, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf99f3e, 0x23fef3e0,
    0xde3c0401, 0xdddd78f1, 0xc000dddd,          0,          0,          0,          0,          0,  0x3bb0000, 0x6db6bbbb, 0xbe7cdb6d, 0xad6bd6b5, 0xf3e75af9, 0x3e7ccf9f, 0xe7cff9f3, 0x7c009f3e,
      0x3b4000, 0x1e3bc78f, 0xbbb8bbbb,          0,          0,          0,          0,          0,          0, 0x776d7777, 0x6db7b6db, 0xd6b5cf9a, 0x5f3ead6b, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3,
       0x48018, 0xf1e30778, 0x7777c777,     0x7700,          0,          0,          0,          0,          0, 0xeeee000e, 0xdb6dedb6, 0xf35ab6f9, 0xad6bd6b5, 0x9f3ee7cf, 0xf3e77cf9, 0x3e7ccf9f,
     0x300f9f0, 0xef1e0080, 0xeeee3c78, 0xe000eeee,          0,          0,          0,          0,          0,  0x1dd0000, 0xb6dbdddd, 0xdf3e6db6, 0xd6b56b5a, 0xf9f3ad7c, 0x9f3ee7cf, 0xf3e77cf9,
    0x3e05cf9f, 0xb0617fb0, 0x3ff0e400,  0x77803fc, 0xc777f1e3, 0x77007777,          0,          0,          0,          0,          0,    0xe0000, 0xedb6eeee, 0xb6f9db6d, 0xd6b5f35a, 0xe7cfad6b,
    0x7cf99f3e, 0xcf9ff3e7, 0xf9f03e7c,  0x20011ff, 0x3c78ef1e, 0xeeeeeeee,     0xe000,          0,          0,          0,          0,          0, 0xdddd01dd, 0x6db6b6db, 0x6b5adf3e, 0xad7cd6b5,
    0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7, 0x20003e00, 0xe3c7001d, 0xdddd8f1d,     0xdddc,          0,          0,          0,          0,          0, 0x3bbb0000, 0xdb6dbbb6, 0xe7cdb6db, 0xd6b56b5a,
    0x3e7caf9f, 0xe7cff9f3, 0x7cf99f3e, 0xc00cf3e7,  0x3bc0002, 0xe3bb78f1, 0xbb80bbbb,          0,          0,          0,          0,          0,    0x70000, 0x76db7777, 0xdb7c6db6, 0x6b5af9ad,
    0xf3e7d6b5, 0x3e7ccf9f, 0xe7cff9f3, 0x7cf89f3e,   0x400180, 0x1e3c778f, 0x77777777,     0x7000,          0,          0,          0,          0,          0, 0xeeee00ee, 0xb6dbdb6d, 0x35ad6f9f,
    0xd6be6b5a, 0xf3e77cf9, 0x3e7ccf9f, 0xe7cff9f3, 0xbfd89f02, 0xf2005830,  0x1fe1ff8, 0x78f103bc, 0xbbbbe3bb,     0xbb80,          0,          0,          0,          0,          0, 0x77770007,
    0x6db676db, 0xf9addb7c, 0xd6b56b5a, 0xcf9ff3e7, 0xf9f33e7c, 0x9f3ee7cf,  0x8ff7cf8, 0x778f8100, 0x77771e3c, 0x70007777,          0,          0,          0,          0,          0,   0xee0000,
    0xdb6deeee, 0x6f9fb6db, 0x6b5a35ad, 0x7cf9d6be, 0xcf9ff3e7, 0xf9f33e7c, 0x9f00e7cf,    0xe1000, 0xc78ef1e3, 0xeeeeeeee,          0,          0,          0,          0,          0,          0,
    0xdddb1ddd, 0xdb6d6db6, 0xb5adf3e6, 0xd7cf6b5a, 0x7cf99f3e, 0xcf9ff3e7, 0xf9f33e7c,    0x1e006, 0x3c7801de, 0xddddf1dd,     0xddc0,          0,          0,          0,          0,          0,
    0xbbbb0003, 0xb6dbbb6d, 0x7cd66dbe, 0x6b5ab5ad, 0xe7cff9f3, 0x7cf99f3e, 0xcf9ff3e7,   0xc03e7c, 0x3bc70020, 0x3bbb8f1e, 0xb800bbbb,          0,          0,          0,          0,          0,
      0x770000, 0x6db67777, 0xb7cfdb6d, 0xb5ad9ad6, 0x3e7c6b5f, 0xe7cff9f3, 0x7cf99f3e, 0xcf81f3e7, 0x2c185fec,     0x7800,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,          0,
             0,          0,          0,          0,          0,          0,          0,          0,          0,    0x30000, 0x19b76198,          0,          0,          0,          0,          0,
};

const unsigned int muted_frame_mat[MAT_MUTE_FRAME_SIZE] = {
    0x4e1ff872, 0x2de60016,    0x4079e,  0x1038401, 0x85008580,  0xb73913b,  0x2478111,  0x11f8008,    0x40901, 0x85830180, 0x47801102,   0x410c01,  0x82f43c2, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,     0xffff,        0x0, 0xffffffff, 0xffffffff, 0xffffffff,     0xffff, 0xffffffff, 0xffffffff, 0xffffffff,        0x0,        0x0, 0xffffffff,
    0xffffffff, 0xffffffff,     0xffff,        0x0, 0xffff0000, 0xffffffff,     0xffff,        0x0,        0x0, 0xffffffff, 0xffffffff,     0xffff,        0x0, 0xffffffff,     0xffff, 0xffffffff,
    0xffffffff,     0xffff,        0x0,        0x0,        0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
        0xffff,        0x0, 0xffff0000, 0xffffffff, 0xffffffff,     0xffff, 0xffff0000, 0xffffffff,        0x0, 0xffff0000,        0x0,        0x0,        0x0,        0x0, 0xffff0000,     0xffff,
           0x0,        0x0,        0x0,        0x0,        0x0,        0x0,        0x0, 0xffff0000,     0xffff,        0x0,        0x0,        0x0,        0x0,        0x0,        0x0,        0x0,
           0x0,        0x0,        0x0,        0x0,        0x0,        0x0,        0x0,        0x0,        0x0, 0xffffffff, 0xffffffff,        0x0,        0x0,        0x0,     0xffff,        0x0,
           0x0,        0x0,        0x0,        0x0,        0x0,        0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,     0xffff,
    0xffff0000,     0xffff,        0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,     0xffff,        0x0,        0x0, 0xffff0000, 0xffffffff, 0xffffffff,        0x0,        0x0, 0xffff0000,     0xffff,
           0x0,        0x0,        0x0,        0x0,        0x0,        0x0,     0xffff,        0x0, 0xffffffff, 0xffffffff,     0xffff,        0x0,     0xffff, 0xffffffff,     0xffff,        0x0,
    0xffff0000, 0xffffffff,     0xffff,        0x0,        0x0,        0x0,     0xffff,        0x0, 0xffff0000,        0x0, 0xffff0000,     0xffff,        0x0, 0xffff0000, 0xffffffff, 0xffffffff,
        0xffff,        0x0,        0x0,        0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0xffffffff,        0x0, 0xffffffff, 0xffffffff, 0xffffffff,     0xffff,
           0x0, 0xffff0000,     0xffff,        0x0, 0xffff0000, 0xffffffff, 0xffffffff,        0x0, 0xffff0000, 0xffffffff,     0xffff,        0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,     0xffff,        0x0,        0x0,     0xffff,        0x0, 0xffffffff,        0x0,        0x0,        0x0, 0xffff0000, 0xffffffff,
        0xffff,        0x0, 0xffffffff, 0xffffffff, 0xffffffff,        0x0, 0xffffffff,     0xffff, 0xffffffff, 0xffffffff,        0x0,        0x0,        0x0, 0x1102c383,  0xc014780, 0x43c20141,
    0x82f, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffff, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xc3830000, 0x47801102, 0x2410c01, 0x82f43c2, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0xffff0000, 0xffffffff, 0x0, 0x0, 0x0,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff,
    0xffff, 0xffffffff, 0xffffffff, 0x0, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0x0, 0xffffffff, 0x0,
    0xffff, 0x0, 0xffff0000, 0xffffffff, 0xffff0000, 0xffff, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0x0,
    0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff,
    0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff,
    0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0xffff, 0xffff0000, 0xffff, 0x0, 0x0, 0x0, 0xffff, 0x0, 0x0, 0xffff0000,
    0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffff0000,
    0xffffffff, 0x0, 0xffff, 0xffff0000, 0x0, 0xffff0000, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0xffff, 0x0, 0x0, 0x0,
    0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffff,
    0xffff0000, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0xffff0000, 0xffff, 0xffff0000, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffff,
    0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffff, 0x0, 0xffff0000, 0xffffffff, 0x1102c383, 0xc014780, 0x43c20341, 0xffff082f, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xc3830000, 0x47801102, 0x4410c01, 0x82f43c2, 0x0, 0xffff0000, 0xffffffff, 0xffff, 0xffff0000,
    0x0, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffff,
    0x0, 0x0, 0x0, 0xffff0000, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0x0,
    0x0, 0x0, 0x0, 0x0, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0,
    0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffff, 0x0, 0x0, 0xffffffff, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffff, 0xffff0000, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffff, 0xffff0000, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffff0000, 0xffff,
    0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0x0, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000,
    0x0, 0x0, 0x0, 0x0, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff,
    0xffffffff, 0x0, 0x0, 0x0, 0xffffffff, 0x0, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000,
    0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffff0000, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0xffffffff, 0x0, 0xffffffff, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffff, 0x0,
    0xffff0000, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0x0, 0x0, 0x0, 0x1102c383, 0xc014780, 0x43c20541, 0xffff082f, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xc3c50000, 0x8409c100,
    0x82110b75, 0x80080247, 0x901011f, 0x1800004, 0x11028583, 0xc014780, 0x43c20041, 0x82f, 0xffff0000, 0xffffffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff,
    0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0x0, 0x0, 0x0, 0x0,
    0xffff, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0,
    0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0,
    0xffffffff, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0x0, 0x0, 0x0, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0x0, 0xffffffff, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff, 0x0, 0x0, 0xffff, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0x0, 0xffff0000, 0xffff, 0x0, 0xffffffff, 0xffff,
    0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffff0000, 0xffffffff, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffff,
    0xffff0000, 0xffffffff, 0x0, 0xffffffff, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffff,
    0x0, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffff, 0x0, 0x0, 0xffff0000, 0xffffffff, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffffffff, 0xc383ffff, 0x47801102, 0x1410c01, 0x82f43c2, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x1102c383, 0xc014780, 0x43c20241, 0xffff082f, 0xffff,
    0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff,
    0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffff, 0xffffffff, 0x0,
    0x0, 0xffff0000, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff, 0xffff0000, 0xffff, 0xffff0000, 0xffff, 0x0, 0xffff0000, 0xffff, 0xffff0000, 0xffff,
    0xffffffff, 0xffff, 0xffffffff, 0xffff, 0xffff0000, 0x0, 0xffff0000, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffff, 0xffff0000,
    0xffffffff, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0xffff, 0xffff0000, 0xffffffff, 0x0, 0xffffffff, 0x0, 0xffff0000, 0xffffffff,
    0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0,
    0x0, 0xffff0000, 0xffff, 0xffff0000, 0xffff, 0xffffffff, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff, 0x0,
    0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffff, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0x0, 0x0,
    0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffff, 0x0, 0x0, 0x0, 0x0,
    0xffffffff, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0x0, 0x0, 0xffffffff, 0xffff, 0xffff0000, 0x0, 0xffffffff, 0xffff0000, 0xffffffff, 0xffff0000, 0xffff,
    0xffff0000, 0xffffffff, 0xffff, 0xffff0000, 0xffff, 0xffff0000, 0x0, 0xffffffff, 0xffffffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xc3830000, 0x47801102,
    0x3410c01, 0x82f43c2, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x1102c383, 0xc014780, 0x43c20441, 0x82f, 0x0, 0xffffffff, 0xffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff, 0x0, 0x0, 0x0, 0xffff, 0xffff0000, 0x0,
    0x0, 0xffff0000, 0xffffffff, 0xffff, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0xffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0,
    0xffff0000, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffff0000, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffff0000, 0x0,
    0x0, 0x0, 0x0, 0xffffffff, 0x0, 0x0, 0x0, 0xffff0000, 0xffff, 0x0, 0xffff0000, 0x0, 0xffffffff, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffff, 0xffff0000, 0xffff, 0x0, 0xffffffff, 0xffff, 0xffff0000, 0xffff,
    0xffffffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff,
    0x0, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0x0, 0xffffffff,
    0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0,
    0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0x0, 0x0, 0xffff0000, 0xffffffff, 0x0, 0xffffffff, 0x0, 0xffffffff, 0xffff, 0x0, 0xffff0000,
    0xffffffff, 0xffffffff, 0xffff, 0xffffffff, 0xffffffff, 0xc383ffff, 0x47801102, 0x5410c01, 0x82f43c2, 0x0, 0x0, 0xffffffff, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, 0xffff, 0x0,
    0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffff, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffff0000, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xffffffff, 0xffffffff, 0xffffffff, 0xc2c5c3c5, 0xc400c0c5, 0xc8e4, 0x0, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

int64_t aml_gettime(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return ((int64_t)(tv.tv_sec) * 1000000 + (int64_t)(tv.tv_usec));
}
int get_sysfs_uint(const char *path, uint *value)
{
    int fd = 0, ret = 0;
    char valstr[64];
    uint val = 0;
    fd = open(path, O_RDONLY);
    if (fd >= 0) {
        memset(valstr, 0, 64);
        valstr[sizeof(valstr) - 1] = '\0';
        ret = read(fd, valstr, 64 - 1);
        if (ret < 0) {
            ALOGE("get_sysfs_uint read fail \n");
            close(fd);
            return -1;
        }
        close(fd);
    } else {
        ALOGE("unable to open file %s\n", path);
        return -1;
    }
    if (sscanf(valstr, "0x%x", &val) < 1) {
        if (sscanf(valstr, "%u", &val) < 1) {
            ALOGE("unable to get pts from: %s", valstr);
            return -1;
        }
    }
    *value = val;
    return 0;
}

int get_sysfs_int(const char *path)
{
    int val = 0,ret = 0;
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        char bcmd[17];
        ret = read(fd, bcmd, sizeof(bcmd)-1);
        if (ret < 0) {
            ALOGE("get_sysfs_int read fail \n");
            close(fd);
            return -1;
        }
        bcmd[16] = '\0';
        val = strtol(bcmd, NULL, 10);
        close(fd);
    } else {
        ALOGD("[%s]open %s node failed! return 0\n", path, __FUNCTION__);
    }
    return val;
}

int set_sysfs_int(const char *path, int value)
{
    char buf[16];
    int fd = open(path, O_WRONLY);
    if (fd >= 0) {
        memset(buf, 0, sizeof(buf));
        snprintf(buf, sizeof(buf), "%d", value);
        write(fd, buf, sizeof(buf));
        close(fd);
    } else {
        ALOGI("[%s]open %s node failed! return 0\n", __FUNCTION__, path);
        return -1;
    }
    return 0;
}

int mystrstr(char *mystr, char *substr)
{
    int i = 0;
    int j = 0;
    int score = 0;
    int substrlen = strlen(substr);
    int ok = 0;
    for (i = 0; i < 1024 - substrlen; i++) {
        for (j = 0; j < substrlen; j++) {
            score += (substr[j] == mystr[i + j]) ? 1 : 0;
        }
        if (score == substrlen) {
            ok = 1;
            break;
        }
        score = 0;
    }
    return ok;
}

int find_offset_in_file_strstr(char *mystr, char *substr)
{
    int i = 0;
    int j = 0;
    int score = 0;
    int substrlen = strlen(substr);
    int ok = 0;
    for (i = 0; i < 1024 - substrlen; i++) {
        for (j = 0; j < substrlen; j++) {
            score += (substr[j] == mystr[i + j]) ? 1 : 0;
        }
        if (score == substrlen) {
            ok = 1;
            break;
        }
        score = 0;
    }
    if (ok) {
        return (i + j - substrlen);
    }
    else {
        return -1;
    }
}

void set_codec_type(int type)
{
    char buf[16];
    int fd = open("/sys/class/audiodsp/digital_codec", O_WRONLY);

    if (fd >= 0) {
        memset(buf, 0, sizeof(buf));
        snprintf(buf, sizeof(buf), "%d", type);

        write(fd, buf, sizeof(buf));
        close(fd);
    }
}
unsigned char codec_type_is_raw_data(int type)
{
    switch (type) {
    case TYPE_AC3:
    case TYPE_EAC3:
    case TYPE_TRUE_HD:
    case TYPE_DTS:
    case TYPE_DTS_HD:
    case TYPE_DTS_HD_MA:
    case TYPE_AC4:
        return 1;
    default:
        return 0;
    }
}

int get_codec_type(int format)
{
    switch (format) {
    case AUDIO_FORMAT_AC3:
        return TYPE_AC3;
    case AUDIO_FORMAT_E_AC3:
        return TYPE_EAC3;
    case AUDIO_FORMAT_DTS:
        return TYPE_DTS;
    case AUDIO_FORMAT_DTS_HD:
        return TYPE_DTS_HD;
    case AUDIO_FORMAT_DTS_UHD_P2:
        return TYPE_DTSX;
    case AUDIO_FORMAT_DOLBY_TRUEHD:
        return TYPE_TRUE_HD;
    case AUDIO_FORMAT_AC4:
        return TYPE_AC4;
    case AUDIO_FORMAT_MAT:
        return TYPE_MAT;
    case AUDIO_FORMAT_AAC:
        return TYPE_AAC;
    case AUDIO_FORMAT_HE_AAC_V1:
    case AUDIO_FORMAT_HE_AAC_V2:
    case AUDIO_FORMAT_AAC_LATM:
        return TYPE_HEAAC;
    case AUDIO_FORMAT_PCM:
    case AUDIO_FORMAT_PCM_16_BIT:
    case AUDIO_FORMAT_PCM_32_BIT:
        return TYPE_PCM;
    case AUDIO_FORMAT_MPEGH:
    case AUDIO_FORMAT_MPEGH_BL_L3:
    case AUDIO_FORMAT_MPEGH_BL_L4:
    case AUDIO_FORMAT_MPEGH_LC_L3:
    case AUDIO_FORMAT_MPEGH_LC_L4:
        return TYPE_MPEGH;
    default:
        return TYPE_PCM;
    }
}
int getprop_bool(const char *path)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;

    ret = property_get(path, buf, NULL);
    if (ret > 0) {
        if (strcasecmp(buf, "true") == 0 || strcmp(buf, "1") == 0) {
            return 1;
        }
    }
    return 0;
}

int check_chip_name(char *chip_name, unsigned int length,
                    struct aml_mixer_handle *mixer_handle)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret =0;

    ret = property_get("ro.board.platform", buf, NULL);
    if (ret > 0) {
        if (strncasecmp(buf, chip_name, length) == 0) {
            return true;
        }
    }

    if (alsa_device_is_auge()) {
        int chip_id = 0;
        chip_id = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_AML_CHIP_ID);
        if (chip_id >= sizeof(aml_chip_name) / sizeof(aml_chip_name[0]) || chip_id < 0) {
            AM_LOGW("chip_id:%d out of array range, return false", chip_id);
            return false;
        }
        const char* cur_chip_name = aml_chip_name[chip_id];
        if (cur_chip_name == NULL) {
            AM_LOGW("cur chip name is null, chip_id:%d, return false", chip_id);
            return false;
        }
        if (strncasecmp(cur_chip_name, chip_name, length) == 0) {
            return true;
        } else {
            return false;
        }
    }

    return false;
}

/*t5,t5d and t6d don't have independent arc/earc ip and use spdifb as arc/earc.
**The other chip have independent arc/earc ip.
**Here add a function to get this arc infos.
*/
bool aml_chip_is_independent_arc(void)
{
    bool ret_value = false;
    struct aml_audio_device *adev = adev_get_handle();

    //t5, t5d, t6d, spdif use as arc.
    if (check_chip_name("t5", 3, &adev->alsa_mixer)
        || check_chip_name("t5d", 3, &adev->alsa_mixer)
        || check_chip_name("t6d", 3, &adev->alsa_mixer)
        || check_chip_name("txhd2", 5, &adev->alsa_mixer)) {
        ret_value = false;
    } else {
        ret_value = true;
    }

    return ret_value;
}

/*get audio driver same source enable or not from json config
**return value: true --> hw samesource was enable;
**              false --> sw multi data write to alsa device,
**                        and hw samesource was disable.
**default value is true, which support samesource in driver/HW.
*/
bool aml_is_audio_samesource_enable(void)
{
    struct aml_audio_device *adev = adev_get_handle();
    return (adev->board_config.audio_hw_samesource_enable == 1) ? true : false;
}

/*
convert audio formats to supported audio format
8 ch goes to 32 bit
2 ch can be 16 bit or 32 bit
@return input buffer used by alsa drivers to do the data write
*/
void *convert_audio_sample_for_output(int input_frames, int input_format, int input_ch, void *input_buf, int *out_size)
{
    float lvol = 1.0;
    int *out_buf = NULL;
    short *p16 = (short*)input_buf;
    int *p32 = (int*)input_buf;
    int max_ch =  input_ch;
    int i;
    //ALOGV("input frame %d,input ch %d,buf ptr %p,vol %f\n", input_frames, input_ch, input_buf, lvol);
    ALOG_ASSERT(input_buf);
    if (input_ch > 2) {
        max_ch = 8;
    }
    //our HW need round the frames to 8 channels
    out_buf = aml_audio_calloc(1,sizeof(int) * max_ch * input_frames);
    if (out_buf == NULL) {
        ALOGE("malloc buffer failed\n");
        return NULL;
    }
    switch (input_format) {
    case AUDIO_FORMAT_PCM_16_BIT:
        break;
    case AUDIO_FORMAT_PCM_32_BIT:
        break;
    case AUDIO_FORMAT_PCM_8_24_BIT:
        for (i = 0; i < input_frames * input_ch; i++) {
            p32[i] = p32[i] << 8;
        }
        break;
    case AUDIO_FORMAT_PCM_FLOAT:
        memcpy_to_i16_from_float((short*)out_buf, input_buf, input_frames * input_ch);
        memcpy(input_buf, out_buf, sizeof(short)*input_frames * input_ch);
        break;
    }
    //current all the data are in the input buffer
    if (input_ch == 8) {
        short *p16_temp;
        int i, NumSamps;
        int *p32_temp = out_buf;
        float m_vol = lvol;
        NumSamps = input_frames * input_ch;
        //here to swap the channel data here
        //actual now:L,missing,R,RS,RRS,,LS,LRS,missing
        //expect L,C,R,RS,RRS,LRS,LS,LFE (LFE comes from to center)
        //actual  audio data layout  L,R,C,none/LFE,LRS,RRS,LS,RS
        if (input_format == AUDIO_FORMAT_PCM_16_BIT) {
            p16_temp = (short*)out_buf;
            for (i = 0; i < NumSamps; i = i + 8) {
                p16_temp[0 + i]/*L*/ = m_vol * p16[0 + i];
                p16_temp[1 + i]/*R*/ = m_vol * p16[1 + i];
                p16_temp[2 + i] /*LFE*/ = m_vol * p16[3 + i];
                p16_temp[3 + i] /*C*/ = m_vol * p16[2 + i];
                p16_temp[4 + i] /*LS*/ = m_vol * p16[6 + i];
                p16_temp[5 + i] /*RS*/ = m_vol * p16[7 + i];
                p16_temp[6 + i] /*LRS*/ = m_vol * p16[4 + i];
                p16_temp[7 + i]/*RRS*/ = m_vol * p16[5 + i];
            }
            memcpy(p16, p16_temp, NumSamps * sizeof(short));
            for (i = 0; i < NumSamps; i++) { //suppose 16bit/8ch PCM
                p32_temp[i] = p16[i] << 16;
            }
        } else {
            p32_temp = out_buf;
            for (i = 0; i < NumSamps; i = i + 8) {
                p32_temp[0 + i]/*L*/ = m_vol * p32[0 + i];
                p32_temp[1 + i]/*R*/ = m_vol * p32[1 + i];
                p32_temp[2 + i] /*LFE*/ = m_vol * p32[3 + i];
                p32_temp[3 + i] /*C*/ = m_vol * p32[2 + i];
                p32_temp[4 + i] /*LS*/ = m_vol * p32[6 + i];
                p32_temp[5 + i] /*RS*/ = m_vol * p32[7 + i];
                p32_temp[6 + i] /*LRS*/ = m_vol * p32[4 + i];
                p32_temp[7 + i]/*RRS*/ = m_vol * p32[5 + i];
            }

        }
        *out_size = NumSamps * sizeof(int);

    } else if (input_ch == 6) {
        int j, NumSamps, real_samples;
        short *p16_temp;
        int *p32_temp = out_buf;
        float m_vol = lvol;
        NumSamps = input_frames * input_ch;
        real_samples = NumSamps;
        NumSamps = real_samples * 8 / 6;
        //ALOGI("6ch to 8 ch real %d, to %d\n",real_samples,NumSamps);
        if (input_format == AUDIO_FORMAT_PCM_16_BIT) {
            p16_temp = (short*)out_buf;
            for (i = 0; i < real_samples; i = i + 6) {
                p16_temp[0 + i]/*L*/ = m_vol * p16[0 + i];
                p16_temp[1 + i]/*R*/ = m_vol * p16[1 + i];
                p16_temp[2 + i] /*LFE*/ = m_vol * p16[3 + i];
                p16_temp[3 + i] /*C*/ = m_vol * p16[2 + i];
                p16_temp[4 + i] /*LS*/ = m_vol * p16[4 + i];
                p16_temp[5 + i] /*RS*/ = m_vol * p16[5 + i];
            }
            memcpy(p16, p16_temp, real_samples * sizeof(short));
            memset(p32_temp, 0, NumSamps * sizeof(int));
            for (i = 0, j = 0; j < NumSamps; i = i + 6, j = j + 8) { //suppose 16bit/8ch PCM
                p32_temp[j + 0] = p16[i] << 16;
                p32_temp[j + 1] = p16[i + 1] << 16;
                p32_temp[j + 2] = p16[i + 2] << 16;
                p32_temp[j + 3] = p16[i + 3] << 16;
                p32_temp[j + 4] = p16[i + 4] << 16;
                p32_temp[j + 5] = p16[i + 5] << 16;
            }
        } else {
            p32_temp = out_buf;
            memset(p32_temp, 0, NumSamps * sizeof(int));
            for (i = 0, j = 0; j < NumSamps; i = i + 6, j = j + 8) { //suppose 16bit/8ch PCM
                p32_temp[j + 0] = m_vol * p32[i + 0];
                p32_temp[j + 1] = m_vol * p32[i + 1] ;
                p32_temp[j + 2] = m_vol * p32[i + 2] ;
                p32_temp[j + 3] = m_vol * p32[i + 3] ;
                p32_temp[j + 4] = m_vol * p32[i + 4] ;
                p32_temp[j + 5] = m_vol * p32[i + 5] ;
            }
        }
        *out_size = NumSamps * sizeof(int);
    } else {
        //2ch with 24 bit/32/float audio
        int *p32_temp = out_buf;
        short *p16_temp = (short*)out_buf;
        for (i = 0; i < input_frames; i++) {
            p16_temp[2 * i + 0] =  lvol * p16[2 * i + 0];
            p16_temp[2 * i + 1] =  lvol * p16[2 * i + 1];
        }
        *out_size = sizeof(short) * input_frames * input_ch;
    }
    return out_buf;

}

int aml_audio_get_debug_flag()
{
    int debug_flag = 0;
    debug_flag = get_debug_value(AML_DEBUG_AUDIOHAL_DEBUG);
    return debug_flag;
}

int aml_audio_get_default_alsa_output_ch()
{
    char buf[PROPERTY_VALUE_MAX] ={0};
    int ret = 0;
    /* default 8 channels for TV product */
    int channel_num =  8;
    ret = property_get("ro.vendor.platform.alsa.spk.ch", buf, NULL);
    if (ret > 0) {
        channel_num = atoi(buf);
    }
    return channel_num;
}

/*
this prop judgment is borrowed from CEC framework, which is used
to detect TV/SBR product, audio HAL can also use that.
*/
bool aml_audio_check_sbr_product()
{
#ifdef PRODUCT_SOUNDBAR
    return true;
#else
    return false;
#endif
}


int aml_audio_debug_set_optical_format()
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;

    ret = property_get("vendor.media.audio.hal.optical", buf, NULL);
    if (ret > 0) {
        if (strcasecmp(buf, "pcm") == 0 || strcmp(buf, "0") == 0) {
            return TYPE_PCM;
        }
        if (strcasecmp(buf, "dd") == 0 || strcmp(buf, "1") == 0) {
            return TYPE_AC3;
        }
        if (strcasecmp(buf, "ddp") == 0 || strcmp(buf, "2") == 0) {
            return TYPE_EAC3;
        }
    }
    return -1;
}

//Tune the eRAC with non-tunnel for earc-ddp
int aml_audio_get_earc_latency_offset(int aformat, bool is_show_tuning_info)
{
    int latency_ms = 0;
    char *prop_name = NULL;
    (void)aformat;

    prop_name = AVSYNC_NONMS12_AUDIO_HAL_EARC_LATENCY_DDP_PROPERTY;
    latency_ms = AVSYNC_NONMS12_AUDIO_HAL_EARC_LATENCY_DDP;

    latency_ms = get_the_final_value(prop_name, latency_ms, is_show_tuning_info);

    return latency_ms;
}

int aml_audio_get_avsync_tune_property_status(const struct audio_stream_out * stream)
{
    struct aml_stream_out *out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = out->dev;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = -1;
    char *prop_name = NULL;

    // Get the debug trigger property value
    ret = property_get("vendor.media.audio.debug.trigger",
                                  buf,
                                  NULL);

    if (ret > 0) {
        // Check if the property value equals "avsync"
        if (strcmp(buf, "avsync") == 0) {
            out->audio_dbg_trigger = TUNE_AVSYNC_FILTER;
            out->flag_print_done = false;
            ALOGI("%s getprop of vendor.media.audio.debug.trigger: %s audio_dbg_trigger %d",
                __func__, buf, out->audio_dbg_trigger);
        }
    }

    return 0;
}


int get_the_final_value(char *prop_name, int latency_ms, bool is_show_tuning_info)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = -1;

    if (prop_name) {
        if (is_show_tuning_info) {
            ALOGI("%s line %d, prop_name %s default tuning value %dms\n", __func__, __LINE__, prop_name, latency_ms);
        }
        ret = property_get(prop_name, buf, NULL);
        if (ret > 0) {
            latency_ms = atoi(buf);
            if (is_show_tuning_info) {
                ALOGI("%s line %d, prop_name %s current tuning value %dms\n", __func__, __LINE__, prop_name, latency_ms);
            }
            return latency_ms;//new latency value;
        }
        else {
            return latency_ms;//the property is empty, so use the default value.
        }
    }
    else {
        return latency_ms;//the property_name is NULL, so use the default value.
    }

}

int aml_audio_get_netflix_port_latency(enum OUT_PORT port, audio_format_t output_format, bool is_show_tuning_info)
{
    int latency_ms = 0;
    char *prop_name = NULL;

    switch (port)  {
        case OUTPORT_HDMI_ARC:
            if (output_format == AUDIO_FORMAT_AC3) {
                latency_ms = AVSYNC_NONMS12_NETFLIX_HDMI_ARC_OUT_DD_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_HDMI_ARC_OUT_DD_LATENCY_PROPERTY;
            } else if (output_format == AUDIO_FORMAT_E_AC3) {
                latency_ms = AVSYNC_NONMS12_NETFLIX_HDMI_ARC_OUT_DDP_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_HDMI_ARC_OUT_DDP_LATENCY_PROPERTY;
            } else {
                latency_ms = AVSYNC_NONMS12_NETFLIX_HDMI_ARC_OUT_PCM_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_HDMI_ARC_OUT_PCM_LATENCY_PROPERTY;
            }
            break;
        case OUTPORT_HDMI:
            if (output_format == AUDIO_FORMAT_AC3) {
                latency_ms = AVSYNC_NONMS12_NETFLIX_HDMI_OUT_DD_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_HDMI_OUT_DD_LATENCY_PROPERTY;
            } else if (output_format == AUDIO_FORMAT_E_AC3) {
                latency_ms = AVSYNC_NONMS12_NETFLIX_HDMI_OUT_DDP_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_HDMI_OUT_DDP_LATENCY_PROPERTY;
            } else {
                latency_ms = AVSYNC_NONMS12_NETFLIX_HDMI_OUT_PCM_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_HDMI_OUT_PCM_LATENCY_PROPERTY;
            }
            break;
        case OUTPORT_SPEAKER:
        case OUTPORT_AUX_LINE:
        case OUTPORT_HEADPHONE:
            if ((output_format == AUDIO_FORMAT_PCM_16_BIT) || (output_format == AUDIO_FORMAT_PCM_32_BIT)) {
                latency_ms = AVSYNC_NONMS12_NETFLIX_SPEAKER_OUT_PCM_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_SPEAKER_OUT_PCM_LATENCY_PROPERTY;
            } else {
                latency_ms = AVSYNC_NONMS12_NETFLIX_SPEAKER_OUT_RAW_LATENCY;
                prop_name = AVSYNC_NONMS12_NETFLIX_SPEAKER_OUT_RAW_LATENCY_PROPERTY;
            }
            break;
        default :
            break;
    }

    latency_ms = get_the_final_value(prop_name, latency_ms, is_show_tuning_info);

    return latency_ms;
}


//Tune the eRAC with non-tunnel for arc-ddp
int aml_audio_get_arc_latency_offset(int aformat, bool is_show_tuning_info)
{
    int latency_ms = 0;
    char *prop_name = NULL;
    (void)aformat;

    prop_name = AVSYNC_NONMS12_AUDIO_HAL_ARC_LATENCY_DDP_PROPERTY;
    latency_ms = AVSYNC_NONMS12_AUDIO_HAL_ARC_LATENCY_DDP;
    latency_ms = get_the_final_value(prop_name, latency_ms, is_show_tuning_info);

    return latency_ms;
}

int aml_audio_get_ddp_latency_offset(int aformat,  bool dual_spdif)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    int latency_ms = 0;
    char *prop_name = NULL;
    (void)aformat;
    prop_name = "vendor.media.audio.hal.latency.ddp";
    /* the difference between dual_spdif and no dual_spdif is:
     * dcv decode need 2 frame and output 1 frame, spdif enc only
     * need one frame and can output the frame, so there is one frame diff
     */
    if (dual_spdif) {
        latency_ms = -80;
    } else {
        latency_ms = -48;
    }
    ret = property_get(prop_name, buf, NULL);
    if (ret > 0) {
        latency_ms = atoi(buf);
    }
    return latency_ms;
}

int aml_audio_get_pcm_latency_offset(int aformat, bool is_netflix)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    int latency_ms = 0;
    char *prop_name = NULL;
    (void)aformat;
    struct aml_audio_device *adev = adev_get_handle();

    if (is_netflix) {
        return aml_audio_get_netflix_port_latency(
            aml_audio_device_get_single_device(adev->cur_out_devices), AUDIO_FORMAT_PCM_16_BIT, false /* todo later */);
    }

    //32ms Omx decoder delay
    //16ms video delay
    //16ms Sub Mix delay
    /* 384Bytes*8 = 16ms*48kHz(newAmlAudioMixer tmp_buffer size is MIXER_FRAME_COUNT * MIXER_OUT_FRAME_SIZE) */
    latency_ms = 64;

    prop_name = "vendor.media.audio.hal.latency.pcm";
    ret = property_get(prop_name, buf, NULL);
    if (ret > 0) {
        latency_ms = atoi(buf);
    }
    return latency_ms;
}


int aml_audio_get_hwsync_latency_offset(bool b_raw)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    int latency_ms = 0;
    char *prop_name = NULL;
    if (!b_raw) {
        prop_name = "vendor.media.audio.hal.hwsync_latency.pcm";
        latency_ms = -7; // left offset 0 --> -15 --> -27 --> -22 --> -7
    } else {
        prop_name = "vendor.media.audio.hal.hwsync_latency.ddp";
        latency_ms = -45; // left offset -30 --> -50 --> -45
    }
    ret = property_get(prop_name, buf, NULL);
    if (ret > 0) {
        latency_ms = atoi(buf);
    }
    return latency_ms;
}


int aml_audio_get_ddp_frame_size()
{
    int frame_size = DDP_FRAME_SIZE;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    char *prop_name = "vendor.media.audio.hal.frame_size";
    ret = property_get(prop_name, buf, NULL);
    if (ret > 0) {
        frame_size = atoi(buf);
    }
    return frame_size;
}

uint32_t out_get_outport_latency(const struct audio_stream_out *stream)
{
    struct aml_stream_out *out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = out->dev;
    struct amlAudioMixer *audio_mixer = adev->mixerData;
    int frames = 0, latency_ms = 0;

   audio_devices_t bt_device = aml_audio_device_get_one_bt_device(out->out_device);
    if (bt_device != AUDIO_DEVICE_NONE) {
        return aml_bluetooth_audio_get_latency(bt_device);
    }
    if ((int)out->inputPortID >=0 && out->inputPortID < NR_INPORTS) {
        int outport_latency_frames = mixer_get_outport_latency_frames(audio_mixer);

        if (outport_latency_frames <= 0)
            outport_latency_frames = out->config.period_size * out->config.period_count / 2;

        frames = outport_latency_frames;
        ALOGV("%s(), total frames %d", __func__, frames);
        latency_ms = (frames * 1000) / out->config.rate;
        ALOGV("%s(), latencyMs %d, rate %d", __func__, latency_ms,out->config.rate);
    }
    return latency_ms;
}

static bool is_4x_rate_fmt(audio_format_t afmt)
{
    return (afmt == AUDIO_FORMAT_E_AC3) ||
        (afmt == AUDIO_FORMAT_DTS_HD) ||
        (afmt == AUDIO_FORMAT_DOLBY_TRUEHD);
}

uint32_t out_get_latency_frames(const struct audio_stream_out *stream)
{
    const struct aml_stream_out *out = (const struct aml_stream_out *)stream;
    struct aml_audio_device *adev = out->dev;
    audio_format_t afmt = get_output_format((struct audio_stream_out *)stream);
    snd_pcm_sframes_t frames = 0;
    uint32_t whole_latency_frames;
    int ret = 0;
    int mul = 1;

    if (is_4x_rate_fmt(afmt))
        mul = 4;

    whole_latency_frames = out->config.period_size * out->config.period_count;
    if (!out->pcm || !pcm_is_ready(out->pcm)) {
        return whole_latency_frames / mul;
    }
    ret = pcm_ioctl(out->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
    if (ret < 0) {
        return whole_latency_frames / mul;
    }
    return frames / mul;
}

uint32_t out_get_alsa_latency_frames(const struct audio_stream_out *stream)
{
    const struct aml_stream_out *out = (const struct aml_stream_out *)stream;
    struct aml_audio_device *adev = out->dev;
    audio_format_t afmt = get_output_format((struct audio_stream_out *)stream);
    snd_pcm_sframes_t frames = 0;
    uint32_t whole_latency_frames = 0;
    int ret = 0;

    audio_devices_t bt_device = aml_audio_device_get_one_bt_device(out->out_device);
     if (bt_device != AUDIO_DEVICE_NONE) {
         return aml_bluetooth_audio_get_latency(bt_device) * out->hal_rate / 1000;
     }
    whole_latency_frames = out->config.period_size * out->config.period_count / 2;
    if (adev->useAudioMixer) {
        int delay_ms = 0;
        struct amlAudioMixer *audio_mixer = adev->mixerData;
        if (out->standby)
            return whole_latency_frames;

        if (adev->sink_format == AUDIO_FORMAT_E_AC3
            && !audio_is_linear_pcm(out->hal_format)
            && out->spdifout_handle) {
            // npcm data will not enter submmix process, only npcm decoded data will.
            delay_ms = aml_audio_spdifout_get_delay(out->spdifout_handle);
            if (delay_ms <= 0) {
                return whole_latency_frames;
            } else {
                frames = delay_ms * out->config.rate/1000;
            }
        } else {
            int inport_latency_frames = 0;
            if (out->inputPortID != -1) {
                inport_latency_frames = mixer_get_inport_latency_frames(audio_mixer, out->inputPortID);
            }

            int outport_latency_frames = mixer_get_outport_latency_frames(audio_mixer);
            if (adev->debug_flag > 1)
                ALOGI("inport_latency_frames %d outport_latency_frames %d ",
                    inport_latency_frames, outport_latency_frames);
            frames = inport_latency_frames + outport_latency_frames;
        }
    } else {
        if (!out->pcm || !pcm_is_ready(out->pcm)) {
            return whole_latency_frames;
        }
        ret = pcm_ioctl(out->pcm, SNDRV_PCM_IOCTL_DELAY, &frames);
        if (ret < 0) {
            return whole_latency_frames;
        }
    }

    return frames;
}


int aml_audio_get_spdif_tuning_latency(void)
{
    char *prop_name = "persist.vendor.audio.hal.spdif_ltcy_ms";
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int latency_ms = 0;
    int ret = 0;

    ret = property_get(prop_name, buf, NULL);
    if (ret > 0) {
        latency_ms = atoi(buf);
    }

    return latency_ms;
}

int aml_audio_get_arc_tuning_latency(audio_format_t arc_fmt)
{
    char *prop_name = NULL;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int latency_ms = 0;
    int ret = 0;

    switch (arc_fmt) {
    case AUDIO_FORMAT_PCM_16_BIT:
        prop_name = "persist.vendor.audio.arc_ltcy.pcm";
        break;
    case AUDIO_FORMAT_AC3:
        prop_name = "persist.vendor.audio.arc_ltcy.dd";
        break;
    case AUDIO_FORMAT_E_AC3:
        prop_name = "persist.vendor.audio.arc_ltcy.ddp";
        break;
    default:
        ALOGE("%s(), unsupported audio arc_fmt: %#x", __func__, arc_fmt);
        return 0;
    }

    ret = property_get(prop_name, buf, NULL);
    if (ret > 0) {
        latency_ms = atoi(buf);
    }

    return latency_ms;
}

int aml_audio_get_src_tune_latency(enum patch_src_assort patch_src) {
    char *prop_name = NULL;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int latency_ms = 0;
    int ret = 0;

    switch (patch_src)
    {
    case SRC_HDMIIN:
        prop_name = "persist.vendor.audio.tune_ms.hdmiin";
        break;
    case SRC_ATV:
        prop_name = "persist.vendor.audio.tune_ms.atv";
        break;
    case SRC_LINEIN:
        prop_name = "persist.vendor.audio.tune_ms.linein";
        break;
    default:
        ALOGE("%s(), unsupported audio patch source: %s", __func__, patchSrc2Str(patch_src));
        return 0;
    }

    ret = property_get(prop_name, buf, NULL);
    if (ret > 0)
    {
        latency_ms = atoi(buf);
    }

    return latency_ms;
}

void audio_fade_func_16bit(void *buf, int fade_size, int is_fadein, int channel_num) {
    float fade_vol = is_fadein ? 0.0 : 1.0;
    int i = 0;
    int j = 0;
    int frame_size = 2 * channel_num;
    float fade_step = is_fadein ? 1.0/(fade_size/frame_size):-1.0/(fade_size/frame_size);
    int16_t *sample = (int16_t *)buf;
    if (channel_num <= 0) {
        return;
    }

    for (i = 0; i < fade_size/2; i += channel_num) {
        for (j = 0; j < channel_num; j++) {
            sample[i + j] = sample[i+j]*fade_vol;
        }
        fade_vol += fade_step;
    }
    ALOGI("do fade %s done,size %d ch %d",is_fadein?"in":"out",fade_size, channel_num);
}

void audio_fade_func_32bit(void *buf, int fade_size, int is_fadein, int channel_num) {
    float fade_vol = is_fadein ? 0.0 : 1.0;
    int i = 0;
    int j = 0;
    int frame_size = 4 * channel_num;
    float fade_step = is_fadein ? 1.0/(fade_size/frame_size):-1.0/(fade_size/frame_size);
    int32_t *sample = (int32_t *)buf;
    if (channel_num <= 0) {
        return;
    }

    for (i = 0; i < fade_size/4; i += channel_num) {
        for (j = 0; j < channel_num; j++) {
            sample[i + j] = sample[i+j]*fade_vol;
        }
        fade_vol += fade_step;
    }
    ALOGI("do fade %s done,size %d ch %d",is_fadein?"in":"out",fade_size, channel_num);
}

void ts_wait_time_us(struct timespec *ts, uint32_t time_us)
{
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += (time_us / 1000000);
    ts->tv_nsec += (time_us * 1000);
    if (ts->tv_nsec >= 1000000000) {
        ts->tv_sec++;
        ts->tv_nsec -= 1000000000;
    }
}

int cpy_16bit_data_with_gain(int16_t *dst, int16_t *src, int size_in_bytes, float vol)
{
    int size_in_short = size_in_bytes / 2;
    int i = 0;

    if (size_in_bytes % 2) {
        ALOGE("%s(), size inval %d", __func__, size_in_bytes);
        return -EINVAL;
    }

    if (vol > 1.0 || vol < 0) {
        ALOGE("%s(), inval vol %f, should in [0,1]", __func__, vol);
        return -EINVAL;
    }

    for (i = 0; i < size_in_short; i++) {
        dst[i] = src[i] * vol;
    }

    return 0;
}

static inline uint64_t timespec_ns(struct timespec tspec)
{
    return ((uint64_t)tspec.tv_sec * 1000000000 + (uint64_t)tspec.tv_nsec);
}

uint64_t get_systime_ns(void)
{
    struct timespec tval;

    clock_gettime(CLOCK_MONOTONIC, &tval);

    return timespec_ns(tval);
}

int aml_audio_get_hdmi_latency_offset(audio_format_t source_format,
                                      audio_format_t sink_format,int ms12_enable, bool is_show_tuning_info)
{
    char *prop_name = NULL;
    int latency_ms = 0;

    if (source_format == AUDIO_FORMAT_PCM_16_BIT || source_format == AUDIO_FORMAT_PCM_32_BIT) {
        prop_name = "vendor.media.audio.hal.hdmi_latency.pcm";
        if (ms12_enable) {
           if (sink_format == AUDIO_FORMAT_E_AC3) {
              latency_ms = -10;
           } else if (sink_format == AUDIO_FORMAT_AC3) {
              latency_ms = -10;
           } else {
              /*
               * PCM[AC3/EAC3 through OMX decoder with mixer thread], TB44 target [-45, 0] for PCM output
               * old tuning value is zero as the avsync(avg) result is about 8/+16.4. so in OTT-22503
               * change the 0 to (-20), the avsync(avg) finally result change to -12/-3.8(hope)
               */
              latency_ms = -20;
           }
        } else {
             /*
              * PCM[AC3/EAC3 through OMX decoder with mixer thread + DDP-Lib], TB44 target [-45, 0] for PCM output
              * old tuning value is -30 as the avsync(avg) result is about -3.8(Self-test).so in OTT-22450
              * change the (-30) to (-45), finally the avsync(avg) result change to -12.6(Self-test)
              */
            //latency_ms = -130; /*TB44 v1.2, pcm(DDP with omx decoder), target [-40, 40]*/
            latency_ms = -40;  // If abs(latency_ms) too large, youtube will write data slowly and cause audio glitch.
        }
    } else {
        prop_name = "vendor.media.audio.hal.hdmi_latency.raw";
        if (source_format == AUDIO_FORMAT_E_AC3) {
             if (ms12_enable) {
                 if (sink_format == AUDIO_FORMAT_E_AC3) {
                        latency_ms = -80;
                 } else if (sink_format == AUDIO_FORMAT_PCM_16_BIT) {
                        latency_ms = -80;
                 }
             } else {
                 /*
                  * Bitstream[AC3/EAC3 Direct thread + DDP-Lib], TB44 target [-100, 0] for PCM output
                  * old tuning value is -95 as the avsync(avg) result is about -14.4(Self-test).so in OTT-22450
                  * change the -95 to (-115), finally the avsync(avg) result change to -38.2(Self-test)
                  */
                 latency_ms = 45; /*TB44 v1.2, DDP(DDP with Direct), target [-40, 40]*/
             }
        } else  if(source_format == AUDIO_FORMAT_AC3) {
            if (ms12_enable)
                latency_ms = 0;
             else {
                 /*
                  * Bitstream[AC3/EAC3 Direct thread + DDP-Lib], TB44 target [-100, 0] for PCM output
                  * old tuning value is -95 as the avsync(avg) result is about 3. so in OTT-22450
                  * change the -95 to (-115), finally the avsync(avg) result change to
                  */
                 latency_ms = 45; /*TB44 v1.2, DDP(DDP with Direct), target [-40, 40]*/
             }
        } else if (is_mpegh_format(source_format)) {//taregt [-60, 40]
            prop_name = "vendor.media.audio.hal.hdmi_latency.mpegh";
            latency_ms = -70;

            /*Test Procedures for Set-Top-Box Device Profile requirements:
            A MPEG-H audio sink (soundbar or AVR) that receives MPEG-H bitstream introduces a fixed delay of 250 ms from HDMI
            input to its acoustics output, while having a (low delay) video passthrough. Therefore, a MPEG-H audio source (like a STB)
            that outputs MPEG-H bitstream, needs to introduce a 250 ms video delay to compensate for the audio delay introduced
            by the sink.*/
            if (is_mpegh_format(sink_format)) {
                latency_ms = -210;
            }
        }
    }

    latency_ms = get_the_final_value(prop_name, latency_ms, is_show_tuning_info);

    return latency_ms;
}


int aml_audio_get_speaker_latency_offset(int aformat, int ms12_enable, bool is_show_tuning_info)
{
    char *prop_name = NULL;
    int latency_ms = 0;

    (void)aformat;
    // PCM latency
    if (aformat == AUDIO_FORMAT_PCM_16_BIT || aformat == AUDIO_FORMAT_PCM_32_BIT) {
        prop_name = "vendor.media.audio.hal.speaker_latency.pcm";
        if (ms12_enable)
           latency_ms = 105;
        else
           latency_ms = 0;
    } else {
        prop_name = "vendor.media.audio.hal.speaker_latency.raw";
        latency_ms = 20;
    }

    latency_ms = get_the_final_value(prop_name, latency_ms, is_show_tuning_info);
    return latency_ms;
}

int aml_audio_get_a2dp_latency_offset(int aformat, int ms12_enable, bool is_show_tuning_info)
{
    char *prop_name = NULL;
    int latency_ms = 0;

    (void)aformat;
    // PCM latency
    if (aformat == AUDIO_FORMAT_PCM_16_BIT || aformat == AUDIO_FORMAT_PCM_32_BIT) {
        prop_name = "vendor.media.audio.hal.a2dp_latency.pcm";
        if (ms12_enable)
           latency_ms = 105;
        else
           latency_ms = 0;
    } else {
        prop_name = "vendor.media.audio.hal.a2dp_latency.raw";
    }

    latency_ms = get_the_final_value(prop_name, latency_ms, is_show_tuning_info);
    return latency_ms;
}

int aml_audio_get_latency_offset(void* devices, audio_format_t source_format,
                                      audio_format_t sink_format, int ms12_enable, int is_eARC, const struct audio_stream_out *stream)
{
    int latency_ms = 0;
    struct aml_audio_device *adev = adev_get_handle();
    struct aml_stream_out *out = (struct aml_stream_out *) stream;
    bool is_show_tuning_info = (out->audio_dbg_trigger & TUNE_AVSYNC_FILTER) && !(out->flags & AUDIO_OUTPUT_FLAG_HW_AV_SYNC);
    int external_latency_ms = 0;

    if (adev && adev->native_postprocess.external_audio_latency > 0) {
        external_latency_ms = adev->native_postprocess.external_audio_latency;
    }

    if (!ms12_enable && adev->is_netflix) {
        latency_ms = aml_audio_get_netflix_port_latency(aml_audio_device_get_single_device(devices), source_format, is_show_tuning_info);
        if (adev->b_VATT_Enable) {
            latency_ms += get_vatt_latency_offset(true, false, is_show_tuning_info);
        }
        return latency_ms;
    }

    if (aml_audio_device_contains_out_arc(devices)) {
        if (is_eARC) {
            latency_ms = aml_audio_get_earc_latency_offset(source_format, is_show_tuning_info);
        } else {
            latency_ms = aml_audio_get_arc_latency_offset(source_format, is_show_tuning_info);
        }
    } else if (aml_audio_device_contains(devices, AUDIO_DEVICE_OUT_HDMI)) {
        latency_ms = aml_audio_get_hdmi_latency_offset(source_format, sink_format, ms12_enable, is_show_tuning_info);
    } else if (aml_audio_device_contains(devices, AUDIO_DEVICE_OUT_SPEAKER) ||
                aml_audio_device_contains(devices, AUDIO_DEVICE_OUT_LINE)) {
        latency_ms = aml_audio_get_speaker_latency_offset(source_format, ms12_enable, is_show_tuning_info);
    } else if (aml_audio_device_contains_out_a2dp(devices)) {
        latency_ms = aml_audio_get_a2dp_latency_offset(source_format, ms12_enable, is_show_tuning_info);
    }

    out->flag_print_done = true;
    latency_ms += external_latency_ms;

    return latency_ms;
}

// tval_new *must* later than tval_old
uint32_t tspec_diff_to_us(struct timespec tval_old,
        struct timespec tval_new)
{
    return (tval_new.tv_sec - tval_old.tv_sec) * 1000000
            + (tval_new.tv_nsec - tval_old.tv_nsec) / 1000;
}


int aml_audio_get_dolby_drc_mode(struct dolby_ms12_desc *ms12, int *drc_mode, int *drc_cut, int *drc_boost)
{
    if (ms12 && drc_mode && drc_cut && drc_boost) {
        *drc_mode = ms12->drc;
        *drc_boost = ms12->bs;
        *drc_cut = ms12->cs;
        return 0;
    }
    return -1;
}

int aml_audio_get_dolby_dap_drc_mode(struct dolby_ms12_desc *ms12, int *drc_mode, int *drc_cut, int *drc_boost)
{
    if (ms12 && drc_mode && drc_cut && drc_boost) {
        *drc_mode = ms12->dap_drc;
        *drc_boost = ms12->b;
        *drc_cut = ms12->c;
        return 0;
    }
    return -1;
}

int aml_set_thread_cpuset_policy(int cpuset_policy)
{
    int                 ret = 0;
    pid_t tid = syscall(SYS_gettid);
    ret = set_cpuset_policy(0, cpuset_policy);
    ALOGD("[%s:%d] set_cpuset_policy, ret:%d tid=%d policy:%d",
        __func__, __LINE__, ret, tid, cpuset_policy);
    return ret;
}

void aml_set_background_cpuset() {
    char buf[16];
    int ret = 0;
    pid_t tid = gettid();
    int fd = open("/dev/cpuset/background/tasks", O_WRONLY);
    if (fd >= 0) {
        memset(buf, 0, sizeof(buf));
        snprintf(buf, sizeof(buf), "%d", tid);
        ret = write(fd, buf, sizeof(buf));
        close(fd);
    } else {
        ALOGE("%s open /dev/cpuset/background/tasks error =%s", __func__, strerror(errno));
    }
}

void aml_set_root_cpuset() {
    char buf[16];
    int ret = 0;
    pid_t tid = gettid();
    int fd = open("/dev/cpuset/tasks", O_WRONLY);
    if (fd >= 0) {
        memset(buf, 0, sizeof(buf));
        snprintf(buf, sizeof(buf), "%d", tid);
        ret = write(fd, buf, sizeof(buf));
        close(fd);
    } else {
        ALOGE("%s open /dev/cpuset/tasks error =%s", __func__, strerror(errno));
    }
}


void aml_audio_set_cpu_affinity(bool APU)
{
    cpu_set_t cpuSet;

    struct aml_audio_device *aml_dev = (struct aml_audio_device *)adev_get_handle();
    struct audio_board_config *bd_config = &aml_dev->board_config;
    CPU_ZERO(&cpuSet);

    if (APU == true && bd_config->cpux_affinity_support > 0) {
        /*set to root cpuset, then it can do sched_setaffinity*/
        aml_set_root_cpuset();
        //aml_set_thread_cpuset_policy(SP_BACKGROUND);
        CPU_SET(bd_config->cpux_affinity_support, &cpuSet);
        ALOGI("%s(), set affinity for some chips which support cpu %d.\n", __FUNCTION__, bd_config->cpux_affinity_support);
    } else {
        CPU_SET(2, &cpuSet);
        CPU_SET(3, &cpuSet);
    }

    int status = sched_setaffinity(0, sizeof(cpu_set_t), &cpuSet);
    if (status) {
        ALOGW("%s(), failed to set cpu affinity", __FUNCTION__);
    }
}


// audio writer thread migrate to apu, to reduce other cpu loading
// currently only apply on local playback
void aml_audio_stream_migrate_to_apu(struct aml_stream_out *aml_out)
{
    int status = 0;
    cpu_set_t cpuSet;
    CPU_ZERO(&cpuSet);
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_stream_out *ms12_out = (struct aml_stream_out *)adev->ms12_out;
    struct audio_board_config *bd_config = &adev->board_config;
    int max_count = property_get_int32("vendor.media.audio.stream.migrate.max_count", 1);

    // don't apply on system/deep buffer audio (it will cause sleep time inaccurate,
    // thus mediavol test fail)
    if (aml_out->is_tv_src_stream || aml_out->is_dtv_src_stream || eDolbyMS12Lib != adev->dolby_lib_type) {
        if (!is_dts_format(aml_out->hal_internal_format))
            return;
    }
    if (aml_out->is_normal_pcm || aml_out->hal_internal_format == AUDIO_FORMAT_DOLBY_TRUEHD) {
        return;
    }

    if (bd_config->cpux_affinity_support <= 0) {
        AM_LOGD("without apu, cpux_affinity_support %d", bd_config->cpux_affinity_support);
        return;
    }

    if (max_count < 0 || max_count > 3) {
        AM_LOGE("invalid max_count %d, use default value 1", max_count);
        max_count = 1;
    }
    if (adev->apu_migrate_stream_count >= max_count) {
        // avoid apu loading too heavy.
        AM_LOGE("max support %d stream migrate to apu, migrate fail !", max_count);
        return;
    }

    /*set to root cpuset, then it can do sched_setaffinity*/
    aml_set_root_cpuset();

    CPU_SET(bd_config->cpux_affinity_support, &cpuSet);
    status = sched_setaffinity(0, sizeof(cpu_set_t), &cpuSet);
    if (status) {
        AM_LOGW("failed to set cpu affinity");
        return;
    }

    status = aml_set_thread_sched_priority("writer", pthread_self(), AUDIO_FIFO_THREAD_DEFAULT_PRIORITY - 2);
    if (status != 0) {
        AM_LOGE("aml_set_thread_sched_priority fail");
        return;
    }

    aml_out->migrated_on_apu = true;
    adev->apu_migrate_stream_count++;
    AM_LOGI("cpu_%d successfully", bd_config->cpux_affinity_support);
}


void aml_audio_stream_priority_upgrade(struct aml_stream_out *aml_out, bool real_time)
{
    int status = 0;
    cpu_set_t cpuSet;
    CPU_ZERO(&cpuSet);
    struct aml_audio_device *adev = aml_out->dev;
    struct aml_stream_out *ms12_out = (struct aml_stream_out *)adev->ms12_out;

    // don't apply on system/deep buffer audio (it will cause sleep time inaccurate,
    // thus mediavol test fail)
    if (aml_out->is_tv_src_stream || aml_out->is_dtv_src_stream || eDolbyMS12Lib != adev->dolby_lib_type) {
        return;
    }
    if (aml_out->is_normal_pcm || aml_out->hal_internal_format == AUDIO_FORMAT_DOLBY_TRUEHD) {
        return;
    }

    // Currently only netflix has dual/triple playback stress test,
    // need to upgrade thread priority
    if (!aml_out->is_netflix_src_stream || aml_out->migrated_on_apu) {
        return;
    }

    if (real_time) {
        status = aml_set_thread_rr_sched_priority("writer", pthread_self(), AUDIO_RR_THREAD_DEFAULT_PRIORITY - 2);
        if (status != 0) {
            AM_LOGE("aml_set_thread_sched_priority fail");
            return;
        }
    } else {
        // dual playback: audiohal require more cpu resource.
        // so apply the highest priority in normal schedule class.
        const int ANDROID_PRIORITY_HIGHEST = -20;
        setpriority(PRIO_PROCESS, 0, ANDROID_PRIORITY_HIGHEST);
    }
}


void aml_audio_stream_delete_migrate_flag(struct aml_stream_out *aml_out)
{
    struct aml_audio_device *adev = aml_out->dev;

    if (aml_out->migrated_on_apu) {
        if (adev->apu_migrate_stream_count > 0) {
            adev->apu_migrate_stream_count--;
        }
        aml_out->migrated_on_apu = false;
    }
    aml_out->b_migrate_check = false;
}

void * aml_audio_get_muteframe(audio_format_t output_format, int * frame_size, int bAtmos) {
    if (output_format == AUDIO_FORMAT_AC3) {
        *frame_size = sizeof(muted_frame_dd);
        return (void*)muted_frame_dd;
    } else if (output_format == AUDIO_FORMAT_E_AC3) {
        if (bAtmos) {
            *frame_size = sizeof(muted_frame_atmos);
            return (void*)muted_frame_atmos;
        } else {
            *frame_size = sizeof(muted_frame_ddp);
            return (void*)muted_frame_ddp;
        }
    } else {
        *frame_size = 0;
        return NULL;
    }
}

/**
 * @brief Switch audio output mode with support for 16-bit, 32-bit integer and 32-bit float formats
 * @param in Input audio buffer
 * @param bytes Size of input buffer in bytes
 * @param format Audio format (PCM_16_BIT, PCM_32_BIT, or PCM_FLOAT)
 * @param mode Output mode selection
 */
void aml_audio_switch_output_mode(void *in, size_t bytes, audio_format_t format, AM_AOUT_OutputMode_t mode)
{
    // 1. Input validation
    if (in == NULL || bytes == 0) {
        ALOGE("Invalid input: in=%p bytes=%zu", in, bytes);
        return;
    }

    size_t sample_size = audio_bytes_per_sample(format);
    if (sample_size == 0) {
        ALOGE("%s wrong audio format =0x%x", __func__, format);
        return;
    }

    // 2. Enhanced debug logging
    ALOGV("%s line %d in %p bytes %zu format %#x mode %d",
          __func__, __LINE__, in, bytes, format, mode);
    ALOGV("Input buffer first 4 samples: [0]=%d [1]=%d [2]=%d [3]=%d",
          ((int32_t*)in)[0], ((int32_t*)in)[1], ((int32_t*)in)[2], ((int32_t*)in)[3]);
    ALOGV("Sample size: %zu, total samples: %zu", sample_size, bytes/sample_size);

    if (format == AUDIO_FORMAT_PCM_16_BIT) {
        int16_t tmp, tmp2;
        int16_t *buf = (int16_t *)in;
        size_t sample_count = bytes / sample_size;

        ALOGV("Processing %zu 16-bit samples in mode %d", sample_count, mode);

        for (unsigned int i = 0; i < sample_count; i = i + 2) {
            switch (mode) {
                case AM_AOUT_OUTPUT_DUAL_LEFT:
                    buf[i + 1] = buf[i];
                    break;
                case AM_AOUT_OUTPUT_DUAL_RIGHT:
                    buf[i] = buf[i + 1];
                    break;
                case AM_AOUT_OUTPUT_SWAP: {
                    tmp = buf[i];
                    buf[i] = buf[i + 1];
                    buf[i + 1] = tmp;
                    break;
                }
                case AM_AOUT_OUTPUT_LRMIX: {
                    // Safe 16-bit mixing algorithm
                    int32_t mixed = ((int32_t)buf[i] + (int32_t)buf[i + 1]) / 2;

                    // Saturation handling
                    tmp = (int16_t)clamp16(mixed);
                    buf[i] = tmp;
                    buf[i + 1] = tmp;
                    break;
                }
                case AM_AOUT_OUTPUT_JOINT_STEREO:
                    tmp = clamp16((int32_t)buf[i] + (int32_t)buf[i + 1]);
                    tmp2 = clamp16((int32_t)buf[i] - (int32_t)buf[i + 1]);
                    buf[i] = tmp;
                    buf[i + 1] = tmp2;
                    break;
                default:
                    //ALOGW("Unknown mode: %d", mode);
                    break;
            }
        }
    } else if (format == AUDIO_FORMAT_PCM_32_BIT) {
        int32_t *buf = (int32_t *)in;
        size_t sample_count = bytes / sample_size;

        ALOGV("Processing %zu 32-bit samples in mode %d", sample_count, mode);

        for (unsigned int i = 0; i < sample_count; i = i + 2) {
            switch (mode) {
                case AM_AOUT_OUTPUT_DUAL_LEFT:
                    buf[i + 1] = buf[i];
                    break;
                case AM_AOUT_OUTPUT_DUAL_RIGHT:
                    buf[i] = buf[i + 1];
                    break;
                case AM_AOUT_OUTPUT_SWAP: {
                    int32_t tmp = buf[i];
                    buf[i] = buf[i + 1];
                    buf[i + 1] = tmp;
                    break;
                }
                case AM_AOUT_OUTPUT_LRMIX: {
                    // Improved 32-bit mixing algorithm
                    int64_t sum = (int64_t)buf[i] + (int64_t)buf[i + 1];
                    int32_t mixed = (int32_t)(sum / 2);

                    // Saturation detection
                    if (abs(mixed) > 0x7FFFFF00) {
                        ALOGV("Warning: possible clipping at sample %d (value=%d)", i, mixed);
                        mixed = clamp32(mixed);
                    }

                    buf[i] = mixed;
                    buf[i + 1] = mixed;
                    break;
                }
                case AM_AOUT_OUTPUT_JOINT_STEREO: {
                    int64_t sum = (int64_t)buf[i] + (int64_t)buf[i + 1];
                    int64_t diff = (int64_t)buf[i] - (int64_t)buf[i + 1];

                    buf[i] = clamp32(sum);
                    buf[i + 1] = clamp32(diff);
                    break;
                }
                default:
                    //ALOGW("Unknown mode: %d", mode);
                    break;
            }
        }
    }
    else if (format == AUDIO_FORMAT_PCM_FLOAT) {
        float *buf = (float*)in;
        size_t sample_count = bytes / sample_size;

        ALOGV("Processing %zu float samples in mode %d", sample_count, mode);

        for (unsigned int i = 0; i < sample_count; i = i + 2) {
            switch (mode) {
                case AM_AOUT_OUTPUT_DUAL_LEFT:
                    buf[i + 1] = buf[i];
                    break;
                case AM_AOUT_OUTPUT_DUAL_RIGHT:
                    buf[i] = buf[i + 1];
                    break;
                case AM_AOUT_OUTPUT_SWAP: {
                    float tmp = buf[i];
                    buf[i] = buf[i+1];
                    buf[i+1] = tmp;
                    break;
                }
                case AM_AOUT_OUTPUT_LRMIX: {
                    // Float mixing with proper scaling
                    float mixed = clamp_float(buf[i] + buf[i+1]) * 0.5f;
                    buf[i] = buf[i+1] = mixed;
                    break;
                }
                case AM_AOUT_OUTPUT_JOINT_STEREO: {
                    // Joint stereo processing for float
                    float sum = clamp_float(buf[i] + buf[i+1]);
                    float diff = clamp_float(buf[i] - buf[i+1]);
                    buf[i] = sum;
                    buf[i+1] = diff;
                    break;
                }
                default:
                    //ALOGW("Unknown mode: %d", mode);
                    break;
            }
        }
    } else {
        ALOGW("Warning! Unsupported format:0x%x mode:%d", format, mode);
    }

    // Final debug output
    ALOGV("Processing completed. First 4 output samples: [0]=%d [1]=%d [2]=%d [3]=%d",
          ((int32_t*)in)[0], ((int32_t*)in)[1], ((int32_t*)in)[2], ((int32_t*)in)[3]);
}




/*****************************************************************************
*   Function Name:  aml_audio_data_detect
*   Description:    accumulate buf in bytes, then compare with detect_value.
*                   the purpose is to detect value of buf that is zero or not.
*   Parameters:     int16_t *: the audio data buffer.
*                   size_t bytes: the buffer length.
*                   int: for compared value.
*   Return value:   true if buf value is zero, or false.
******************************************************************************/
bool aml_audio_data_detect(int16_t *buf, size_t bytes, int detect_value)
{
    int ret = false;
    uint64_t buf_value = 0;
    uint32_t i = 0;
    int8_t *temp_buf = (int8_t *)buf;

    while (i < bytes) {
        buf_value +=  abs(temp_buf[i++]);
    };

    ALOGV("%s bytes:%zu i:%u  buf_value:%" PRIu64 "  sizeof(uint64_t):%zu sizeof(size_t):%zu", __func__,
                bytes, i, buf_value,  sizeof(uint64_t), sizeof(size_t));
    if (buf_value <= detect_value) {
        ret = true;
    } else {
        ret = false;
    }

    return ret;
}

static int mixer_aux_start_ease_in(aml_audio_ease_t *stream_ease, aml_data_format_t *p_data_format)
{
    /*start ease in the audio*/
    ease_setting_t ease_setting;
    if (stream_ease == NULL || p_data_format == NULL) {
        ALOGE("%s fail, stream_ease %p, p_data_format %p", __func__, stream_ease, p_data_format);
        return -1;
    }
    memcpy(&stream_ease->data_format, p_data_format, sizeof(aml_data_format_t));
    stream_ease->ease_type = EaseLinear;
    memset(&ease_setting, 0, sizeof(ease_setting));
    ease_setting.duration = 32;
    ease_setting.start_volume = 0.0;
    ease_setting.target_volume = 1.0;
    aml_audio_ease_config(stream_ease, &ease_setting);

    ALOGV("%s ", __func__);
    return 0;
}

int aml_audio_data_handle_get_info(struct aml_stream_out *aml_out, aml_data_format_t *pdata_info)
{
    if (aml_out == NULL || pdata_info == NULL) {
        ALOGE("%s fail, aml_out %p, pdata_info %p", __func__, aml_out, pdata_info);
        return -1;
    }

    if (!audio_is_linear_pcm(aml_out->hal_format)) {
        if (aml_out->aml_dec == NULL) {
            AM_LOGE("not support audio format 0x%x (without decoded)", aml_out->hal_format);
            memset(pdata_info, 0, sizeof(*pdata_info));
            return -1;
        } else {
            dec_data_info_t *p_dec_info = &aml_out->aml_dec->dec_pcm_data;
            if (p_dec_info == NULL) {
                AM_LOGE("p_dec_info is NULL");
                memset(pdata_info, 0, sizeof(*pdata_info));
                return -1;
            }
            pdata_info->format = p_dec_info->data_format;
            pdata_info->sr = p_dec_info->data_sr;
            pdata_info->ch = p_dec_info->data_ch;
            pdata_info->frame_size = audio_bytes_per_frame(pdata_info->ch, pdata_info->format);
        }
    } else {
        pdata_info->format = aml_out->hal_format;
        pdata_info->sr = aml_out->hal_rate;
        pdata_info->ch = aml_out->hal_ch;
        pdata_info->frame_size = aml_out->hal_frame_size;
    }
    pdata_info->endian = 0;

    if (aml_out->is_normal_pcm) {
        // primary output format, may be changed from float to int32; should use hal_internal_format
        pdata_info->format = aml_out->hal_internal_format;
        pdata_info->frame_size = audio_bytes_per_frame(pdata_info->ch, pdata_info->format);
    }
    return 0;
}

void aml_memcpy_to_i16_from_float(int16_t *dst, const float *src, size_t count)
{
    for (; count > 0; --count) {
        *dst++ = clamp16_from_float(*src++);
    }
}


/*****************************************************************************
*   Function Name:  aml_audio_data_handle
*   Description:    handle audio data before send to driver or decoder.
*                   the purpose is to detect and fade in.
*   Parameters:     struct audio_stream_out: audio output stream pointer.
*                   const void *: the buffer pointer.
*                   size_t: the buffer length.
*   Return value:   true if buf value is zero, or false.
******************************************************************************/
int aml_audio_data_handle(audio_data_handle_info_st *phandle_info, aml_data_format_t *pdata_info, const void* buffer, size_t bytes)
{
// 8ms audio data
#define DETECT_AUDIO_TIME_UNIT (8)
/* value 2000 for filter noise data,
** this value is confirmed according logs.
*/
#define AML_DETECT_VALUE (2000)

    bool ret = false;
    int unit_size = 0;
    int detected_size = 0;
    size_t remaining_size = bytes;
    int detect_data_unit = 0;
    unsigned int sample_rate = pdata_info->sr;
    unsigned int channels = pdata_info->ch;
    unsigned int frame_size = pdata_info->frame_size;
    audio_format_t format = pdata_info->format;

    int8_t *curr_detect_ptr = NULL;
    uint64_t had_detected_time_ms = 0;


    if (format != AUDIO_FORMAT_PCM_16_BIT && format != AUDIO_FORMAT_PCM_32_BIT && format != AUDIO_FORMAT_PCM_FLOAT) {
        AM_LOGE("not support pcm format 0x%x", format);
        return -1;
    }
    if (sample_rate == 0 || frame_size == 0 || channels == 0) {
        AM_LOGE("invalid sample_rate %u, frame_size %u, channels %u", sample_rate, frame_size, channels);
        return -1;
    }

    if ((phandle_info->state <= AUDIO_DATA_HANDLE_NONE) || (phandle_info->state >= AUDIO_DATA_HANDLE_MAX)) {
        AM_LOGE("invalid audio_data_handle_state %d", phandle_info->state);
        return -1;
    }
    detect_data_unit = (DETECT_AUDIO_TIME_UNIT * frame_size * sample_rate / 1000);

    AM_LOGV("phandle_info %p, format:%#x channels:%u --> frame_size:%u, sample_rate:%u, detect_data_unit:%u, bytes:%zu",
          phandle_info, format, channels, frame_size, sample_rate, detect_data_unit, bytes);

    while (phandle_info->state < AUDIO_DATA_HANDLE_FINISHED && remaining_size) {
        if ((phandle_info->state != AUDIO_DATA_HANDLE_DETECT)
            || (phandle_info->run_count <= 10 || (phandle_info->run_count % 10 == 0))) {
            // reduce detect logcat
            AM_LOGD("remaining_size:%zu,  audio_data_handle_status %d", remaining_size, phandle_info->state);
        }
        phandle_info->run_count++;

        switch (phandle_info->state) {
            case AUDIO_DATA_HANDLE_START:
                FALLTHROUGH_INTENDED; /* [[fallthrough]] */
            case AUDIO_DATA_HANDLE_DETECT:
                phandle_info->state = AUDIO_DATA_HANDLE_DETECT;
                while (remaining_size > 0) {
                    if (remaining_size > detect_data_unit) {
                        unit_size = detect_data_unit;
                    } else {
                        unit_size = remaining_size;
                    }
                    curr_detect_ptr = ((int8_t *)buffer + detected_size);

                    if (format == AUDIO_FORMAT_PCM_32_BIT || format == AUDIO_FORMAT_PCM_FLOAT) {
                        int req_buf_size = unit_size/2;
                        pthread_mutex_lock(&phandle_info->lock);
                        ret = aml_audio_check_and_realloc((void **)&phandle_info->pcm16_buf, &phandle_info->pcm16_buf_size, req_buf_size);
                        if ((ret != 0) || (phandle_info->pcm16_buf == NULL)) {
                            pthread_mutex_unlock(&phandle_info->lock);
                            AM_LOGE("allocate format_buf(%d bytes) failed", req_buf_size);
                            break;
                        }
                        memcpy_by_audio_format(phandle_info->pcm16_buf, AUDIO_FORMAT_PCM_16_BIT, (int32_t *)curr_detect_ptr, format, unit_size/4);
                        ret = aml_audio_data_detect(phandle_info->pcm16_buf, req_buf_size , AML_DETECT_VALUE);
                        pthread_mutex_unlock(&phandle_info->lock);
                    } else {
                        ret = aml_audio_data_detect((int16_t *)curr_detect_ptr, unit_size , AML_DETECT_VALUE);
                    }
                    /*
                     * when ease_setting.duration = 0, aml_audio_ease_process will not do easing.
                     * memset detected data, to let fade in waveform completely
                    */
                    memset((int8_t *)buffer + detected_size, 0, unit_size);
                    remaining_size -= unit_size;
                    detected_size += unit_size;
                    phandle_info->has_detected_bytes += unit_size;
                    if (false == ret) {
                        phandle_info->state = AUDIO_DATA_HANDLE_DETECTED;
                        ALOGD("%s  detected the nonzero data, remaining_size:%zu  detected_size:%u", __func__, remaining_size, detected_size);
                        break;
                    }
                    // If data detected time is too long, it will affect NTS avsync test cases first tone's waveform,
                    // causing slope exceed 0.03 and failure.
                    had_detected_time_ms = (phandle_info->has_detected_bytes / frame_size) *1000 / sample_rate;
                    if (phandle_info->max_detect_time_ms > 0 && had_detected_time_ms >= phandle_info->max_detect_time_ms) {
                        AM_LOGD("had detected too much time (%"PRIu64" ms), skip data handle", had_detected_time_ms);
                        phandle_info->state = AUDIO_DATA_HANDLE_FINISHED;
                        break;
                    }
                }
                break;
            // detect finished, then do fade in.
            case AUDIO_DATA_HANDLE_DETECTED:
                phandle_info->state = AUDIO_DATA_HANDLE_EASE_CONFIG;
                break;
            case AUDIO_DATA_HANDLE_EASE_CONFIG:
                if (phandle_info->stream_ease == NULL) {
                    aml_audio_ease_init(&phandle_info->stream_ease);
                    if (phandle_info->stream_ease == NULL) {
                        AM_LOGE("aml_audio_ease_init stream_ease fail !");
                        return -1;
                    }
                }
                mixer_aux_start_ease_in(phandle_info->stream_ease, pdata_info);
                phandle_info->easing_time = 0;
                phandle_info->state = AUDIO_DATA_HANDLE_EASING;
                break;
            case AUDIO_DATA_HANDLE_EASING:
                aml_audio_ease_process(phandle_info->stream_ease, (void *)((uint8_t *)buffer + detected_size), remaining_size, false);
                phandle_info->easing_time += remaining_size/(frame_size * sample_rate / 1000);
                ALOGD("%s  easing_time:%u, audio_stream_ease->ease_time:%u", __func__, phandle_info->easing_time, phandle_info->stream_ease->ease_time);
                remaining_size = 0;
                if (phandle_info->easing_time >=  phandle_info->stream_ease->ease_time) {
                    phandle_info->state = AUDIO_DATA_HANDLE_FINISHED;
                }
                break;
            case AUDIO_DATA_HANDLE_FINISHED:
                aml_audio_data_handle_deinit(phandle_info);
                phandle_info->state = AUDIO_DATA_HANDLE_FINISHED;
                phandle_info->run_count = 0;
                ALOGD("%s  handle finished", __func__);
                break;
            default :
                break;
        };
    }

    if (phandle_info->state == AUDIO_DATA_HANDLE_FINISHED) {
        aml_audio_data_handle_deinit(phandle_info);
    }
    return 0;
}


void aml_audio_data_handle_init(audio_data_handle_info_st *phandle_info)
{
    if (phandle_info == NULL) {
        AM_LOGE("phandle_info is NULL");
        return;
    }
    pthread_mutex_init(&phandle_info->lock, NULL);

    phandle_info->state = AUDIO_DATA_HANDLE_START;
    phandle_info->has_detected_bytes = 0;
    phandle_info->max_detect_time_ms = 0;
    phandle_info->easing_time = 0;
    phandle_info->run_count = 0;
}

void aml_audio_data_handle_deinit(audio_data_handle_info_st *phandle_info)
{
    if (phandle_info == NULL) {
        AM_LOGE("phandle_info is NULL");
        return;
    }

    pthread_mutex_lock(&phandle_info->lock);
    if (phandle_info->pcm16_buf != NULL) {
        aml_audio_free(phandle_info->pcm16_buf);
        phandle_info->pcm16_buf = NULL;
        phandle_info->pcm16_buf_size = 0;
    }
    if (phandle_info->stream_ease != NULL) {
        aml_audio_ease_close(phandle_info->stream_ease);
        phandle_info->stream_ease = NULL;
    }
    pthread_mutex_unlock(&phandle_info->lock);
}

int aml_audio_compensate_video_delay( int enable) {
    int video_delay = 0;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    char *prop_name = NULL;

    if (enable) {
        /*alsa delay is about 80, the MS12 tuning delay is about 70*/
        video_delay = 150;
        prop_name = "vendor.media.audio.hal.video_delay_time";
        ret = property_get(prop_name, buf, NULL);
        if (ret > 0) {
            video_delay = atoi(buf);
        }
    }
    ALOGI("set video delay=%d", video_delay);
    set_sysfs_int("/sys/class/video/video_delay_time", video_delay);
    return 0;
}


int aml_audio_get_ms12_timestamp_offset(void)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    char *prop_name = NULL;
    int delay_time_ms = 0;
    delay_time_ms = 100;
    prop_name = "vendor.media.audio.hal.delay_timestamp";
    ret = property_get(prop_name, buf, NULL);
    if (ret > 0) {
        delay_time_ms = atoi(buf);
    }

    return delay_time_ms;
}


int aml_audio_delay_timestamp(struct timespec *timestamp, int delay_time_us) {
    char buf[PROPERTY_VALUE_MAX];
    int ret = -1;
    char *prop_name = NULL;
    uint64_t new_time_ns;


    new_time_ns = timestamp->tv_sec * 1000000000LL + timestamp->tv_nsec + delay_time_us * 1000LL;
    timestamp->tv_sec = new_time_ns/1000000000LL;
    timestamp->tv_nsec = new_time_ns - timestamp->tv_sec*1000000000LL;

    return 0;
}

int halformat_convert_to_spdif(audio_format_t format, uint32_t ch_mask) {
    int aml_spdif_format = AML_STEREO_PCM;
    switch ((uint32_t)format) {
        case AUDIO_FORMAT_PCM_16_BIT:
        case AUDIO_FORMAT_PCM_32_BIT:
            aml_spdif_format = AML_STEREO_PCM;
            if (audio_channel_count_from_out_mask(ch_mask) > 2) {
                aml_spdif_format = AML_MULTI_CH_LPCM;
            }
            break;
        case AUDIO_FORMAT_AC3:
            aml_spdif_format = AML_DOLBY_DIGITAL;
            break;
        case AUDIO_FORMAT_E_AC3:
            aml_spdif_format = AML_DOLBY_DIGITAL_PLUS;
            break;
        case AUDIO_FORMAT_DTS:
            aml_spdif_format = AML_DTS;
            break;
        case AUDIO_FORMAT_DTS_HD:
            if (ch_mask == AUDIO_CHANNEL_OUT_7POINT1) {
                aml_spdif_format = AML_DTS_HD_MA;
            } else {
                aml_spdif_format = AML_DTS_HD;
            }
            break;
        case AUDIO_FORMAT_DOLBY_TRUEHD:
        case AUDIO_FORMAT_MAT:
            aml_spdif_format = AML_TRUE_HD;
            break;
        case AUDIO_FORMAT_MPEGH:
            if (ch_mask == AUDIO_CHANNEL_OUT_7POINT1) {
                //HBR audio speed rate x4, HDMI TX using THD format
                aml_spdif_format = AML_TRUE_HD;
            } else {
                aml_spdif_format = AML_DOLBY_DIGITAL;
            }
            break;
        default:
            aml_spdif_format = AML_STEREO_PCM;
            break;
    }
    return aml_spdif_format;
}

int halformat_convert_to_arcformat(audio_format_t format, uint32_t ch_mask) {
    int aml_spdif_format = AML_AUDIO_CODING_TYPE_STEREO_LPCM;
    switch ((uint32_t)format) {
        case AUDIO_FORMAT_PCM_16_BIT:
        case AUDIO_FORMAT_PCM_32_BIT:
            aml_spdif_format = AML_AUDIO_CODING_TYPE_STEREO_LPCM;
            if (audio_channel_count_from_out_mask(ch_mask) > 2) {
                aml_spdif_format = AML_AUDIO_CODING_TYPE_MULTICH_8CH_LPCM;
            }
            break;
        case AUDIO_FORMAT_AC3:
            aml_spdif_format = AML_AUDIO_CODING_TYPE_AC3;
            break;
        case AUDIO_FORMAT_E_AC3:
            aml_spdif_format = AML_AUDIO_CODING_TYPE_EAC3;
            break;
        case AUDIO_FORMAT_DTS:
            aml_spdif_format = AML_AUDIO_CODING_TYPE_DTS;
            break;
        case AUDIO_FORMAT_DTS_HD:
            if (audio_channel_count_from_out_mask(ch_mask) > 2) {
                aml_spdif_format = AML_AUDIO_CODING_TYPE_DTS_HD_MA;
            } else {
                aml_spdif_format = AML_AUDIO_CODING_TYPE_DTS_HD;
            }
            break;
        case AUDIO_FORMAT_MAT:
            aml_spdif_format = AML_AUDIO_CODING_TYPE_MLP;
            break;
        case AUDIO_FORMAT_MPEGH:
            if (ch_mask == AUDIO_CHANNEL_OUT_7POINT1) {
                //HBR audio speed rate x4, Only eARC support,using MLP format
                aml_spdif_format = AML_AUDIO_CODING_TYPE_MLP;
            } else {
                aml_spdif_format = AML_AUDIO_CODING_TYPE_AC3;
            }
            break;
        default:
            aml_spdif_format = AML_AUDIO_CODING_TYPE_STEREO_LPCM;
            break;
    }
    return aml_spdif_format;
}


/*
 * convert alsa_device_t to PORT***
 */
int alsa_device_get_port_index(alsa_device_t alsa_device)
{
    int alsa_port = -1;
    if (alsa_device == I2S_DEVICE) {
        alsa_port = PORT_I2S;
    } else if (alsa_device == DIGITAL_DEVICE) {
        alsa_port = PORT_SPDIF;
    } else if (alsa_device == DIGITAL_DEVICE2) {
        alsa_port = PORT_SPDIFB;
    } else if (alsa_device == TDM_DEVICE) {
        alsa_port = PORT_I2S2HDMI;
    } else if (alsa_device == EARC_DEVICE) {
        alsa_port = PORT_EARC;
    }
    return alsa_port;
}
int aml_set_thread_priority(char *pName, pthread_t threadId)
{
    struct sched_param  params = {0};
    int                 ret = 0;
    int                 policy = SCHED_FIFO; /* value:1 [pthread.h] */
    params.sched_priority = AUDIO_FIFO_THREAD_DEFAULT_PRIORITY;
    ret = pthread_setschedparam(threadId, SCHED_FIFO, &params);
    if (ret != 0) {
        ALOGW("[%s:%d] set scheduled param error, ret:%#x", __func__, __LINE__, ret);
    }
    ret = pthread_getschedparam(threadId, &policy, &params);
    ALOGD("[%s:%d] thread:%s set priority, ret:%d policy:%d priority:%d",
        __func__, __LINE__, pName, ret, policy, params.sched_priority);
    return ret;
}

int aml_set_thread_sched_priority(char *pName, pthread_t threadId, int sched_priority)
{
    struct sched_param  params = {0};
    int                 ret = 0;
    int                 policy = SCHED_FIFO; /* value:1 [pthread.h] */
    params.sched_priority = sched_priority;
    ret = pthread_setschedparam(threadId, SCHED_FIFO, &params);
    if (ret != 0) {
        ALOGW("[%s:%d] set scheduled param error, ret:%#x", __func__, __LINE__, ret);
    }
    ret = pthread_getschedparam(threadId, &policy, &params);
    ALOGD("[%s:%d] thread:%s set priority, ret:%d policy:%d priority:%d",
        __func__, __LINE__, pName, ret, policy, params.sched_priority);
    return ret;
}

int aml_set_thread_rr_sched_priority(char *pName, pthread_t threadId, int sched_priority)
{
    struct sched_param  params = {0};
    int                 ret = 0;
    int                 policy = SCHED_RR; /* value:2 [pthread.h] */
    params.sched_priority = sched_priority;
    ret = pthread_setschedparam(threadId, SCHED_RR, &params);
    if (ret != 0) {
        ALOGW("[%s:%d] set scheduled param error, ret:%#x", __func__, __LINE__, ret);
    }
    ret = pthread_getschedparam(threadId, &policy, &params);
    ALOGD("[%s:%d] thread:%s set priority, ret:%d policy:%d priority:%d",
        __func__, __LINE__, pName, ret, policy, params.sched_priority);
    return ret;
}


bool is_multi_channel_pcm(struct audio_stream_out *stream) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;

    return (audio_is_linear_pcm(aml_out->hal_internal_format) &&
           (aml_out->hal_ch > 2));
}

bool is_multi_channel_48k_pcm(struct audio_stream_out *stream) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;

    return (audio_is_linear_pcm(aml_out->hal_internal_format) &&
           (aml_out->hal_ch > 2) && (aml_out->hal_rate == 48000) &&
           (aml_out->hal_internal_format != AUDIO_FORMAT_PCM_FLOAT));
}

bool is_high_rate_pcm(struct audio_stream_out *stream) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;

    return (audio_is_linear_pcm(aml_out->hal_internal_format) &&
           (aml_out->hal_rate > MM_FULL_POWER_SAMPLING_RATE));
}

bool is_disable_ms12_continuous(struct audio_stream_out *stream) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;

    if (is_dts_format(aml_out->hal_internal_format)
        || (aml_out->hal_internal_format == AUDIO_FORMAT_DOLBY_TRUEHD)) {
        /*dts case, we need disable ms12 continuous mode*/
        return true;
    } else if (is_high_rate_pcm(stream)) {
        /*high bit rate pcm case, we need disable ms12 continuous mode*/
        return true;
    } else if (aml_out->hal_internal_format == AUDIO_FORMAT_AC3 \
               || aml_out->hal_internal_format == AUDIO_FORMAT_E_AC3 \
               || aml_out->hal_internal_format == AUDIO_FORMAT_AAC \
               || aml_out->hal_internal_format == AUDIO_FORMAT_AAC_LATM \
               || aml_out->hal_internal_format == AUDIO_FORMAT_HE_AAC_V1 \
               || aml_out->hal_internal_format == AUDIO_FORMAT_HE_AAC_V2) {
        /*only support 48kz ddp/dd*/
        if (aml_out->hal_rate == 48000 || aml_out->hal_rate == 192000) {
            return false;
        } else {
            return true;
        }
    } else if (aml_out->hal_format == AUDIO_FORMAT_IEC61937) {
        return true;
    }
    return false;
}

float aml_audio_get_s_gain_by_src(struct aml_audio_device *adev, enum patch_src_assort type)
{
    switch(type) {
        case SRC_ATV:
            return adev->eq_data.s_gain.atv;
        case SRC_DTV:
            return adev->eq_data.s_gain.dtv;
        case SRC_HDMIIN:
            return adev->eq_data.s_gain.hdmi;
        case SRC_LINEIN:
            return adev->eq_data.s_gain.av;
        default:
            return adev->eq_data.s_gain.media;
    }
}

int android_dev_convert_to_hal_dev(audio_devices_t android_dev, int *hal_dev_port)
{

    uint32_t dev = android_dev;
    switch (dev) {
    /* audio hal output device port */
    case AUDIO_DEVICE_OUT_FM:
        *hal_dev_port = OUTPORT_FM;
        break;
    case AUDIO_DEVICE_OUT_HDMI_ARC:
    case AUDIO_DEVICE_OUT_HDMI_EARC:
        *hal_dev_port = OUTPORT_HDMI_ARC;
        break;
    case AUDIO_DEVICE_OUT_HDMI:
        *hal_dev_port = OUTPORT_HDMI;
        break;
    case AUDIO_DEVICE_OUT_SPDIF:
        *hal_dev_port = OUTPORT_SPDIF;
        break;
    case AUDIO_DEVICE_OUT_AUX_LINE:
        *hal_dev_port = OUTPORT_AUX_LINE;
        break;
    case AUDIO_DEVICE_OUT_SPEAKER:
        *hal_dev_port = OUTPORT_SPEAKER;
        break;
    case AUDIO_DEVICE_OUT_BUS:
        *hal_dev_port = OUTPORT_BUS;
        break;
    case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
    case AUDIO_DEVICE_OUT_WIRED_HEADSET:
        *hal_dev_port = OUTPORT_HEADPHONE;
        break;
    case AUDIO_DEVICE_OUT_REMOTE_SUBMIX:
        *hal_dev_port = OUTPORT_REMOTE_SUBMIX;
        break;
    case AUDIO_DEVICE_OUT_BLUETOOTH_SCO:
        *hal_dev_port = OUTPORT_BT_SCO;
        break;
    case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET:
        *hal_dev_port = OUTPORT_BT_SCO_HEADSET;
        break;
    case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP:
    case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES:
    case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER:
        *hal_dev_port = OUTPORT_A2DP;
        break;
    case AUDIO_DEVICE_OUT_BLE_HEADSET:
    case AUDIO_DEVICE_OUT_BLE_SPEAKER:
        *hal_dev_port = OUTPORT_BT_LE_UNICAST;
        break;
    case AUDIO_DEVICE_OUT_BLE_BROADCAST:
        *hal_dev_port = OUTPORT_BT_LE_BROADCAST;
        break;
    case AUDIO_DEVICE_OUT_ANLG_DOCK_HEADSET:
        *hal_dev_port = OUTPORT_ANLG_DOCK_HEADSET;
        break;
    case AUDIO_DEVICE_OUT_USB_HEADSET:
    case AUDIO_DEVICE_OUT_USB_ACCESSORY:
    case AUDIO_DEVICE_OUT_USB_DEVICE:
        *hal_dev_port = OUTPORT_USB_HEADSET;
        break;
    case AML_AUDIO_DEVICE_OUT_EXTERNAL_SPEAKER:
        *hal_dev_port = OUTPORT_NULL;
        break;
    /* audio hal input device port */
    case AUDIO_DEVICE_IN_HDMI:
        *hal_dev_port = INPORT_HDMIIN;
        break;
    case AUDIO_DEVICE_IN_HDMI_ARC:
        *hal_dev_port = INPORT_ARCIN;
        break;
    case AUDIO_DEVICE_IN_LINE:
        *hal_dev_port = INPORT_LINEIN;
        break;
    case AUDIO_DEVICE_IN_TV_TUNER_DTV:
    case AUDIO_DEVICE_IN_TV_TUNER:
        *hal_dev_port = INPORT_TUNER;
        break;
    case AUDIO_DEVICE_IN_SPDIF:
        *hal_dev_port = INPORT_SPDIF;
        break;
    case AUDIO_DEVICE_IN_REMOTE_SUBMIX:
        *hal_dev_port = INPORT_REMOTE_SUBMIXIN;
        break;
    case AUDIO_DEVICE_IN_WIRED_HEADSET:
        *hal_dev_port = INPORT_WIRED_HEADSETIN;
        break;
    case AUDIO_DEVICE_IN_BUS:
        *hal_dev_port = INPORT_LOOPBACK;
        break;

    case AUDIO_DEVICE_IN_BUILTIN_MIC:/* fallthrough */
    case AUDIO_DEVICE_IN_BACK_MIC:
        *hal_dev_port = INPORT_BUILTIN_MIC;
        break;
    case AUDIO_DEVICE_IN_ECHO_REFERENCE:
        *hal_dev_port = INPORT_ECHO_REFERENCE;
        break;
    case AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET:
        *hal_dev_port = INPORT_BT_SCO_HEADSET_MIC;
        break;
    case AUDIO_DEVICE_IN_USB_DEVICE:
    case AUDIO_DEVICE_IN_USB_HEADSET:
        *hal_dev_port = INPORT_USB;
        break;
    default:
        if (AUDIO_DEVICE_BIT_IN & android_dev) {
            *hal_dev_port = INPORT_HDMIIN;
            ALOGW("[%s:%d] unsupport input dev:%#x, return default HDMIIN.", __func__, __LINE__, android_dev);
        } else {
            *hal_dev_port = OUTPORT_SPEAKER;
            ALOGW("[%s:%d] unsupport output dev:%#x, return default SPEAKER.", __func__, __LINE__, android_dev);
        }
        return -1;
    }
    return 0;
}

#if ANDROID_PLATFORM_SDK_VERSION > 29
int android_fmt_convert_to_dmx_fmt(audio_format_t android_fmt) {

    if (android_fmt < AUDIO_FORMAT_DEFAULT ||
        android_fmt >= AUDIO_FORMAT_INVALID) {
        return ACODEC_FMT_NULL;
    }

    switch (android_fmt) {
        case AUDIO_FORMAT_AAC:
        case AUDIO_FORMAT_AAC_MAIN:
        case AUDIO_FORMAT_AAC_LC:
        case AUDIO_FORMAT_AAC_HE_V2:
            return ACODEC_FMT_AAC;
        case AUDIO_FORMAT_AAC_HE_V1:
            return ACODEC_FMT_AAC_LATM;
        case AUDIO_FORMAT_AC3:
            return ACODEC_FMT_AC3;
        case AUDIO_FORMAT_E_AC3:
            return ACODEC_FMT_EAC3;
        case AUDIO_FORMAT_MP3:
            return ACODEC_FMT_MPEG;
        case AUDIO_FORMAT_MPEGH:
            return ACODEC_FMT_MHAS;
        case AUDIO_FORMAT_PCM:
            return ACODEC_FMT_PCM_S16LE;
        case AUDIO_FORMAT_AC4:
            return ACODEC_FMT_AC4;
        case AUDIO_FORMAT_DRA:
            return ACODEC_FMT_DRA;
        case AUDIO_FORMAT_DTS_HD:
        case AUDIO_FORMAT_DTS:
            return ACODEC_FMT_DTS;
        default:
            return ACODEC_FMT_NULL;
    }
}

audio_format_t tunerhal_fmt_to_native_fmt(int audioFormat) {
    switch (audioFormat) {
    case TUNERHAL_PCM:
        return AUDIO_FORMAT_PCM_16_BIT;
    case TUNERHAL_AC3:
        return AUDIO_FORMAT_AC3;
    case TUNERHAL_EAC3:
        return AUDIO_FORMAT_E_AC3;
    case TUNERHAL_AC4:
        return AUDIO_FORMAT_AC4;
    case TUNERHAL_DTS:
        return AUDIO_FORMAT_DTS;
    case TUNERHAL_DTS_HD:
        return AUDIO_FORMAT_DTS_HD;
    case TUNERHAL_MP3:
        return AUDIO_FORMAT_MP3;
    case TUNERHAL_MPEG1:
        return AUDIO_FORMAT_MP3;
    case TUNERHAL_MPEG2:
        return AUDIO_FORMAT_MP3;
    case TUNERHAL_MPEGH:
        return AUDIO_FORMAT_MPEGH;
    case TUNERHAL_AAC:
    case TUNERHAL_AAC_ADTS:
    case TUNERHAL_AAC_HE_ADTS:
        return AUDIO_FORMAT_AAC_HE_V2;
    case TUNERHAL_AAC_LATM:
    case TUNERHAL_AAC_HE_LATM:
        return AUDIO_FORMAT_AAC_HE_V1;
    case TUNERHAL_WMA:
        return AUDIO_FORMAT_WMA;
    case TUNERHAL_OPUS:
        return AUDIO_FORMAT_OPUS;
    case TUNERHAL_VORBIS:
        return AUDIO_FORMAT_VORBIS;
    case TUNERHAL_DRA:
        return AUDIO_FORMAT_DRA;
    default:
        return AUDIO_FORMAT_INVALID;
    }
}
#endif

enum patch_src_assort android_input_dev_convert_to_hal_patch_src(audio_devices_t android_dev)
{
    enum patch_src_assort patch_src = SRC_INVAL;
    uint32_t dev = android_dev;
    switch (dev) {
    case AUDIO_DEVICE_IN_HDMI:
        patch_src = SRC_HDMIIN;
        break;
    case AUDIO_DEVICE_IN_HDMI_ARC:
        patch_src = SRC_ARCIN;
        break;
    case AUDIO_DEVICE_IN_LINE:
        patch_src = SRC_LINEIN;
        break;
    case AUDIO_DEVICE_IN_SPDIF:
        patch_src = SRC_SPDIFIN;
        break;
    case AUDIO_DEVICE_IN_TV_TUNER:
        patch_src = SRC_ATV;
        break;
    case AUDIO_DEVICE_IN_TV_TUNER_DTV:
        patch_src = SRC_DTV;
        break;
    case AUDIO_DEVICE_IN_REMOTE_SUBMIX:
        patch_src = SRC_REMOTE_SUBMIXIN;
        break;
    case AUDIO_DEVICE_IN_WIRED_HEADSET:
        patch_src = SRC_WIRED_HEADSETIN;
        break;
    case AUDIO_DEVICE_IN_BUILTIN_MIC: /* fallthrough */
    case AUDIO_DEVICE_IN_BACK_MIC:
        patch_src = SRC_BUILTIN_MIC;
        break;
    case AUDIO_DEVICE_IN_ECHO_REFERENCE:
        patch_src = SRC_ECHO_REFERENCE;
        break;
    case AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET:
        patch_src = SRC_BT_SCO_HEADSET_MIC;
        break;
    case AUDIO_DEVICE_IN_USB_DEVICE:
    case AUDIO_DEVICE_IN_USB_HEADSET:
        patch_src = SRC_USB;
        break;
    case AUDIO_DEVICE_IN_BUS:
        patch_src = SRC_LOOPBACK;
        break;

    default:
        ALOGW("[%s:%d] unsupport input dev:%#x, return SRC_INVAL.", __func__, __LINE__, android_dev);
    }
    return patch_src;
}

enum input_source android_input_dev_convert_to_hal_input_src(audio_devices_t android_dev)
{
    enum input_source input_src = SRC_NA;
    switch (android_dev) {
    case AUDIO_DEVICE_IN_HDMI:
        input_src = HDMIIN;
        break;
    case AUDIO_DEVICE_IN_HDMI_ARC:
        input_src = ARCIN;
        break;
    case AUDIO_DEVICE_IN_LINE:
        input_src = LINEIN;
        break;
    case AUDIO_DEVICE_IN_SPDIF:
        input_src = SPDIFIN;
        break;
    case AUDIO_DEVICE_IN_TV_TUNER:
        input_src = ATV;
        break;
    case AUDIO_DEVICE_IN_REMOTE_SUBMIX:
    case AUDIO_DEVICE_IN_WIRED_HEADSET:
    case AUDIO_DEVICE_IN_BUILTIN_MIC: /* fallthrough */
    case AUDIO_DEVICE_IN_BACK_MIC:
    case AUDIO_DEVICE_IN_ECHO_REFERENCE:
        input_src = SRC_NA;
        break;

    default:
        input_src = SRC_NA;
        break;
    }
    return input_src;
}

const char* patchSrc2Str(enum patch_src_assort type)
{
    ENUM_TYPE_TO_STR_START("SRC_");
    ENUM_TYPE_TO_STR(SRC_DTV)
    ENUM_TYPE_TO_STR(SRC_ATV)
    ENUM_TYPE_TO_STR(SRC_LINEIN)
    ENUM_TYPE_TO_STR(SRC_HDMIIN)
    ENUM_TYPE_TO_STR(SRC_SPDIFIN)
    ENUM_TYPE_TO_STR(SRC_REMOTE_SUBMIXIN)
    ENUM_TYPE_TO_STR(SRC_WIRED_HEADSETIN)
    ENUM_TYPE_TO_STR(SRC_BUILTIN_MIC)
    ENUM_TYPE_TO_STR(SRC_BT_SCO_HEADSET_MIC)
    ENUM_TYPE_TO_STR(SRC_ECHO_REFERENCE)
    ENUM_TYPE_TO_STR(SRC_ARCIN)
    ENUM_TYPE_TO_STR(SRC_USB)
    ENUM_TYPE_TO_STR(SRC_LOOPBACK)
    ENUM_TYPE_TO_STR(SRC_OTHER)
    ENUM_TYPE_TO_STR(SRC_INVAL)
    ENUM_TYPE_TO_STR_END
}

const char* streamType2Str(stream_type_t type)
{
    ENUM_TYPE_TO_STR_START("STREAM_");
    ENUM_TYPE_TO_STR(STREAM_PCM_NORMAL)
    ENUM_TYPE_TO_STR(STREAM_PCM_DIRECT)
    ENUM_TYPE_TO_STR(STREAM_PCM_HWSYNC)
    ENUM_TYPE_TO_STR(STREAM_RAW_DIRECT)
    ENUM_TYPE_TO_STR(STREAM_RAW_HWSYNC)
    ENUM_TYPE_TO_STR(STREAM_PCM_PATCH)
    ENUM_TYPE_TO_STR(STREAM_RAW_PATCH)
    ENUM_TYPE_TO_STR(STREAM_PCM_MMAP)
    ENUM_TYPE_TO_STR(STREAM_PCM_DEEP_BUF)
    ENUM_TYPE_TO_STR(STREAM_TYPE_MAX)
    ENUM_TYPE_TO_STR_END
}

const char* outputPort2Str(enum OUT_PORT type)
{
    ENUM_TYPE_TO_STR_START("OUTPORT_");
    ENUM_TYPE_TO_STR(OUTPORT_SPEAKER)
    ENUM_TYPE_TO_STR(OUTPORT_BUS)
    ENUM_TYPE_TO_STR(OUTPORT_HDMI_ARC)
    ENUM_TYPE_TO_STR(OUTPORT_HDMI)
    ENUM_TYPE_TO_STR(OUTPORT_SPDIF)
    ENUM_TYPE_TO_STR(OUTPORT_AUX_LINE)
    ENUM_TYPE_TO_STR(OUTPORT_HEADPHONE)
    ENUM_TYPE_TO_STR(OUTPORT_REMOTE_SUBMIX)
    ENUM_TYPE_TO_STR(OUTPORT_A2DP)
    ENUM_TYPE_TO_STR(OUTPORT_BT_SCO)
    ENUM_TYPE_TO_STR(OUTPORT_BT_SCO_HEADSET)
    ENUM_TYPE_TO_STR(OUTPORT_BT_LE_UNICAST)
    ENUM_TYPE_TO_STR(OUTPORT_BT_LE_BROADCAST)
    ENUM_TYPE_TO_STR(OUTPORT_USB_HEADSET)
    ENUM_TYPE_TO_STR(OUTPORT_FM)
    ENUM_TYPE_TO_STR(OUTPORT_ANLG_DOCK_HEADSET)
    ENUM_TYPE_TO_STR(OUTPORT_MAX)
    ENUM_TYPE_TO_STR_END
}

const char* inputPort2Str(enum IN_PORT type)
{
    ENUM_TYPE_TO_STR_START("INPORT_");
    ENUM_TYPE_TO_STR(INPORT_TUNER)
    ENUM_TYPE_TO_STR(INPORT_HDMIIN)
    ENUM_TYPE_TO_STR(INPORT_SPDIF)
    ENUM_TYPE_TO_STR(INPORT_LINEIN)
    ENUM_TYPE_TO_STR(INPORT_REMOTE_SUBMIXIN)
    ENUM_TYPE_TO_STR(INPORT_WIRED_HEADSETIN)
    ENUM_TYPE_TO_STR(INPORT_BUILTIN_MIC)
    ENUM_TYPE_TO_STR(INPORT_BUS)
    ENUM_TYPE_TO_STR(INPORT_BT_SCO_HEADSET_MIC)
    ENUM_TYPE_TO_STR(INPORT_ECHO_REFERENCE)
    ENUM_TYPE_TO_STR(INPORT_ARCIN)
    ENUM_TYPE_TO_STR(INPORT_USB)
    ENUM_TYPE_TO_STR(INPORT_LOOPBACK)
    ENUM_TYPE_TO_STR(INPORT_MAX)
    ENUM_TYPE_TO_STR_END
}

const char* mixerInputType2Str(aml_mixer_input_port_type_e type)
{
    ENUM_TYPE_TO_STR_START("AML_MIXER_INPUT_PORT_");
    ENUM_TYPE_TO_STR(AML_MIXER_INPUT_PORT_INVAL)
    ENUM_TYPE_TO_STR(AML_MIXER_INPUT_PORT_PCM_SYSTEM)
    ENUM_TYPE_TO_STR(AML_MIXER_INPUT_PORT_PCM_DIRECT)
    ENUM_TYPE_TO_STR(AML_MIXER_INPUT_PORT_PCM_MMAP)
    ENUM_TYPE_TO_STR(AML_MIXER_INPUT_PORT_UI_AUDIO)
    ENUM_TYPE_TO_STR(AML_MIXER_INPUT_PORT_BUTT)
    ENUM_TYPE_TO_STR_END
}

const char* mixerOutputType2Str(MIXER_OUTPUT_PORT type)
{
    ENUM_TYPE_TO_STR_START("MIXER_OUTPUT_PORT_");
    ENUM_TYPE_TO_STR(MIXER_OUTPUT_PORT_INVAL)
    ENUM_TYPE_TO_STR(MIXER_OUTPUT_PORT_STEREO_PCM)
    ENUM_TYPE_TO_STR(MIXER_OUTPUT_PORT_MULTI_PCM)
    ENUM_TYPE_TO_STR_END
}

const char* hdmiFormat2Str(AML_HDMI_FORMAT_E type)
{
    ENUM_TYPE_TO_STR_START("AML_HDMI_FORMAT_");
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_LPCM)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_AC3)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_MPEG1)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_MP3)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_MPEG2MC)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_AAC)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_DTS)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_ATRAC)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_OBA)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_DDP)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_DTSHD)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_MAT)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_DST)
    ENUM_TYPE_TO_STR(AML_HDMI_FORMAT_WMAPRO)
    ENUM_TYPE_TO_STR_END
}

const char* audioEncodingFormat2Str(AUDIO_ENCODING_FORMAT_E type)
{
    ENUM_TYPE_TO_STR_START("ENCODING_");
    ENUM_TYPE_TO_STR(ENCODING_INVALID)
    ENUM_TYPE_TO_STR(ENCODING_DEFAULT)
    ENUM_TYPE_TO_STR(ENCODING_PCM_16BIT)
    ENUM_TYPE_TO_STR(ENCODING_PCM_8BIT)
    ENUM_TYPE_TO_STR(ENCODING_PCM_FLOAT)
    ENUM_TYPE_TO_STR(ENCODING_AC3)
    ENUM_TYPE_TO_STR(ENCODING_E_AC3)
    ENUM_TYPE_TO_STR(ENCODING_DTS)
    ENUM_TYPE_TO_STR(ENCODING_DTS_HD)
    ENUM_TYPE_TO_STR(ENCODING_MP3)
    ENUM_TYPE_TO_STR(ENCODING_AAC_LC)
    ENUM_TYPE_TO_STR(ENCODING_AAC_HE_V1)
    ENUM_TYPE_TO_STR(ENCODING_AAC_HE_V2)
    ENUM_TYPE_TO_STR(ENCODING_IEC61937)
    ENUM_TYPE_TO_STR(ENCODING_DOLBY_TRUEHD)
    ENUM_TYPE_TO_STR(ENCODING_AAC_ELD)
    ENUM_TYPE_TO_STR(ENCODING_AAC_XHE)
    ENUM_TYPE_TO_STR(ENCODING_AC4)
    ENUM_TYPE_TO_STR(ENCODING_E_AC3_JOC)
    ENUM_TYPE_TO_STR(ENCODING_DOLBY_MAT)
    ENUM_TYPE_TO_STR(ENCODING_OPUS)
    ENUM_TYPE_TO_STR(ENCODING_PCM_24BIT_PACKED)
    ENUM_TYPE_TO_STR(ENCODING_PCM_32BIT)
    ENUM_TYPE_TO_STR(ENCODING_MPEGH_BL_L3)
    ENUM_TYPE_TO_STR(ENCODING_MPEGH_BL_L4)
    ENUM_TYPE_TO_STR(ENCODING_MPEGH_LC_L3)
    ENUM_TYPE_TO_STR(ENCODING_MPEGH_LC_L4)
    ENUM_TYPE_TO_STR(ENCODING_DTS_UHD_P1)
    ENUM_TYPE_TO_STR(ENCODING_DRA)
    ENUM_TYPE_TO_STR(ENCODING_DTS_HD_MA)
    ENUM_TYPE_TO_STR(ENCODING_DTS_UHD_P2)
    ENUM_TYPE_TO_STR(ENCODING_DSD)
    ENUM_TYPE_TO_STR_END
}

const char* audioPortRole2Str(audio_port_role_t type)
{
    ENUM_TYPE_TO_STR_START("AUDIO_PORT_ROLE_");
    ENUM_TYPE_TO_STR(AUDIO_PORT_ROLE_NONE)
    ENUM_TYPE_TO_STR(AUDIO_PORT_ROLE_SOURCE)
    ENUM_TYPE_TO_STR(AUDIO_PORT_ROLE_SINK)
    ENUM_TYPE_TO_STR_END
}

const char* audioPortType2Str(audio_port_type_t type)
{
    ENUM_TYPE_TO_STR_START("AUDIO_PORT_TYPE_");
    ENUM_TYPE_TO_STR(AUDIO_PORT_TYPE_NONE)
    ENUM_TYPE_TO_STR(AUDIO_PORT_TYPE_DEVICE)
    ENUM_TYPE_TO_STR(AUDIO_PORT_TYPE_MIX)
    ENUM_TYPE_TO_STR(AUDIO_PORT_TYPE_SESSION)
    ENUM_TYPE_TO_STR_END
}

const char* audioModeType2Str(audio_mode_t type)
{
    ENUM_TYPE_TO_STR_START("AUDIO_MODE_");
    ENUM_TYPE_TO_STR(AUDIO_MODE_NORMAL)
    ENUM_TYPE_TO_STR(AUDIO_MODE_RINGTONE)
    ENUM_TYPE_TO_STR(AUDIO_MODE_IN_CALL)
    ENUM_TYPE_TO_STR(AUDIO_MODE_IN_COMMUNICATION)
    ENUM_TYPE_TO_STR(AUDIO_MODE_CALL_SCREEN)
    ENUM_TYPE_TO_STR_END
}

const char* audioDevType2Str(audio_devices_t type)
{
    ENUM_TYPE_TO_STR_START("AUDIO_DEVICE_");
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_EARPIECE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_SPEAKER)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_WIRED_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_WIRED_HEADPHONE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLUETOOTH_SCO)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLUETOOTH_A2DP)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_HDMI)             // AUDIO_DEVICE_OUT_AUX_DIGITAL
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_ANLG_DOCK_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_DGTL_DOCK_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_USB_ACCESSORY)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_USB_DEVICE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_REMOTE_SUBMIX)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_TELEPHONY_TX)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_LINE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_HDMI_ARC)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_HDMI_EARC)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_SPDIF)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_FM)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_AUX_LINE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_SPEAKER_SAFE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_IP)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BUS)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_PROXY)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_USB_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_HEARING_AID)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_ECHO_CANCELLER)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLE_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLE_SPEAKER)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_BLE_BROADCAST)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_OUT_DEFAULT)

    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_COMMUNICATION)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_AMBIENT)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_BUILTIN_MIC)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_WIRED_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_HDMI)              // AUDIO_DEVICE_IN_AUX_DIGITAL
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_VOICE_CALL)        // AUDIO_DEVICE_IN_TELEPHONY_RX
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_BACK_MIC)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_REMOTE_SUBMIX)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_ANLG_DOCK_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_DGTL_DOCK_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_USB_ACCESSORY)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_USB_DEVICE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_FM_TUNER)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_TV_TUNER)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_LINE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_SPDIF)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_BLUETOOTH_A2DP)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_LOOPBACK)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_IP)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_BUS)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_PROXY)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_USB_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_BLUETOOTH_BLE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_HDMI_ARC)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_HDMI_EARC)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_ECHO_REFERENCE)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_BLE_HEADSET)
    ENUM_TYPE_TO_STR(AUDIO_DEVICE_IN_DEFAULT)
    ENUM_TYPE_TO_STR_END
}

const char* audioFormat2Str(audio_format_t type)
{
    ENUM_TYPE_TO_STR_START("AUDIO_FORMAT_");
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DEFAULT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_PCM_16_BIT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_PCM_8_BIT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_PCM_32_BIT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_PCM_8_24_BIT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_PCM_FLOAT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_PCM_24_BIT_PACKED)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MP3)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AMR_NB)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AMR_WB)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_MAIN)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_LC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_SSR)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_LTP)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_HE_V1)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_SCALABLE)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ERLC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_LD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_HE_V2)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ELD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_XHE)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_HE_AAC_V1)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_HE_AAC_V2)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_VORBIS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_OPUS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AC3)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_E_AC3)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_E_AC3_JOC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DTS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DTS_HD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IEC61937)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DOLBY_TRUEHD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_EVRC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_EVRCB)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_EVRCWB)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_EVRCNW)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADIF)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_WMA)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_WMA_PRO)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AMR_WB_PLUS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MP2)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_QCELP)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DSD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_FLAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_ALAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_APE)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_MAIN)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_LC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_SSR)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_LTP)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_HE_V1)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_SCALABLE)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_ERLC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_LD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_HE_V2)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_ELD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_ADTS_XHE)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_SBC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_APTX)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_APTX_HD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AC4)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_LDAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MAT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MAT_1_0)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MAT_2_0)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MAT_2_1)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_LATM)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_LATM_LC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_LATM_HE_V1)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_AAC_LATM_HE_V2)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_CELT)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_APTX_ADAPTIVE)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_LHDC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_LHDC_LL)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_APTX_TWSP)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_LC3)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MPEGH)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MPEGH_BL_L3)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MPEGH_BL_L4)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MPEGH_LC_L3)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_MPEGH_LC_L4)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IEC60958)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DTS_UHD)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DTS_UHD_P2)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_DRA)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_SIMPLE_OPUS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_SIMPLE_AAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_SIMPLE_PCM)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_SIMPLE_FLAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_OPUS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_AAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_PCM)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_FLAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_ENHANCED_OPUS)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_ENHANCED_AAC)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_ENHANCED_PCM)
    ENUM_TYPE_TO_STR(AUDIO_FORMAT_IAMF_BASE_ENHANCED_FLAC)
    ENUM_TYPE_TO_STR_END
}
const char* audioSourceType2Str(audio_source_t type)
{
    ENUM_TYPE_TO_STR_START("AUDIO_SOURCE_");
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_DEFAULT)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_MIC)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_VOICE_UPLINK)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_VOICE_DOWNLINK)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_VOICE_CALL)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_CAMCORDER)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_VOICE_RECOGNITION)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_VOICE_COMMUNICATION)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_REMOTE_SUBMIX)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_UNPROCESSED)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_VOICE_PERFORMANCE)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_ECHO_REFERENCE)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_FM_TUNER)
    ENUM_TYPE_TO_STR(AUDIO_SOURCE_HOTWORD)
    ENUM_TYPE_TO_STR_END
}

const char* digitalAudioModeType2Str(AML_DIGITAL_AUDIO_MODE_E type)
{
    ENUM_TYPE_TO_STR_START("AML_AUDIO_DIGITAL_MODE_");
    ENUM_TYPE_TO_STR(AML_DIGITAL_AUDIO_MODE_PCM)
    ENUM_TYPE_TO_STR(AML_DIGITAL_AUDIO_MODE_DD)
    ENUM_TYPE_TO_STR(AML_DIGITAL_AUDIO_MODE_AUTO)
    ENUM_TYPE_TO_STR(AML_DIGITAL_AUDIO_MODE_BYPASS)
    ENUM_TYPE_TO_STR(AML_DIGITAL_AUDIO_MODE_MANUAL)
    ENUM_TYPE_TO_STR_END
}


/* Returns the position of each bit, counting from right to left.
 * Can be called repeatedly to iterate over.
 */
uint8_t get_bit_position_in_mask(uint8_t max_position, uint32_t *p_mask)
{
    uint32_t right_zeros = __builtin_ctz(*p_mask);
    R_CHECK_PARAM_LEGAL(0, right_zeros, 0, max_position, "max_position:%d, mask:%#x", max_position, *p_mask);
    *p_mask &= ~(1 << right_zeros);
    return right_zeros;
}

int convert_audio_format_2_period_mul(audio_format_t format)
{
    int period_mul = 1;

    switch (format) {
    case AUDIO_FORMAT_E_AC3:
        period_mul = EAC3_MULTIPLIER;
        break;
    case AUDIO_FORMAT_DTS_HD:
        // 192Khz
    case AUDIO_FORMAT_MAT:
        period_mul = HBR_MULTIPLIER;
        break;
    case AUDIO_FORMAT_PCM_32_BIT:
        period_mul = 2;
        break;
    default:
        period_mul = 1;
        break;
    }

    return period_mul;
}

/*****************************************************************************
*   Function Name:  aml_audio_trace_debug_level
*   Description:    detect audio trace debug level.
*   Parameters:     void.
*   Return value:   0: debug is closed, or else debug is valid.
******************************************************************************/
int aml_audio_trace_debug_level(void)
{
    return get_debug_value(AML_DEBUG_AUDIOHAL_TRACE);
}

/*****************************************************************************
*   Function Name:  aml_audio_trace_int
*   Description:    trace's feature implement in audio hal.
*   Parameters:     char *: trace name.
*                   int: trace value.
*   Return value:   0: just a return value, no real meaning.
******************************************************************************/
int aml_audio_trace_int(char *name, int value)
{
    int debug_level = get_debug_value(AML_DEBUG_AUDIOHAL_TRACE);

    if (debug_level > 0) {
        if (CC_UNLIKELY(atrace_is_tag_enabled(ATRACE_TAG))) {
            // Atrace Tag
            ATRACE_INT(name, value);
        } else {
            // Ftrace Tag
            // When atrace is not enabled, audio tag still can show up.
            void atrace_int_body(const char*, int32_t);
            atrace_int_body(name, value);
        }
    } else {
        // do nothing.
    }

    return 0;
}

void check_audio_level(const char *name, const void *buffer, size_t bytes) {
    int num_frame = bytes/4;
    int i = 0;
    short *p = (short *)buffer;
    int silence = 0;
    int silence_cnt = 0;
    int max = 0;
    int min = 0;
    int max_pos = 0;

    min = max = *p;
    for (int i=0; i<num_frame;i++) {
        if (max < *(p+2*i)) {
            max = *(p+2*i);
            max_pos = i;
        }
        if (min > *(p+2*i)) {
            min = *(p+2*i);
        }
        if (*(p+2*i) == 0) {
             silence_cnt ++;
        }
    }
    if (max < 10) {
        silence = 1;
    }
    ALOGI("%-24s data detect min=%8d max=%8d silence=%d silence_cnt=%5d frames=%5d", name, min, max, silence, silence_cnt, num_frame);
}

/*****************************************************************************
*   Function Name:  get_media_video_delay
*   Description:    get the currently video delay
*   Parameters:     aml_mixer_handle *mixer_handle
*   Return value:   return the current video delay with ms
******************************************************************************/
int get_media_video_delay(struct aml_mixer_handle *mixer_handle)
{
    int delay = 0;
    struct aml_audio_device *adev = aml_adev_get_handle();

    // reduce cpu loading
    if (is_STB(adev)) {
        ALOGV("%s : is_STB without video delay", __func__);
        return 0;
    }
    delay = aml_mixer_ctrl_get_int(mixer_handle, AML_MIXER_ID_MEDIA_VIDEO_DELAY);
#define VIDEO_DELAY_MAX_VALUE (200) //ms
        if (delay >= VIDEO_DELAY_MAX_VALUE) {
            ALOGI("%s line %d delay %d(ms) already exceed video delay max value(%d ms)\n",
                __func__, __LINE__, delay, VIDEO_DELAY_MAX_VALUE);
        }

    return (delay > 0) ? delay : 0;
}

/*****************************************************************************
*   Function Name:  aml_get_stream_dump_file_name
*   Description:    get the stream dump file name
*   Parameters:
            audio_format_t audio_format[IN]: output stream format
            char *file_name[out]: stream dump file name
*   Return value:   return 0
******************************************************************************/

int aml_get_stream_dump_file_name(audio_format_t audio_format, char *file_name)
{
    char audio_type[32] = { 0 };

    if (audio_format == AUDIO_FORMAT_AC3) {
        snprintf(audio_type, 32, "%s", "dd");
    }
    else if ((audio_format == AUDIO_FORMAT_E_AC3) || (audio_format == AUDIO_FORMAT_E_AC3_JOC)) {
        snprintf(audio_type, 32, "%s", "ddp");
    }
    else if (audio_format == AUDIO_FORMAT_AC4) {
        snprintf(audio_type, 32, "%s", "ac4");
    }
    else if (audio_format == AUDIO_FORMAT_DOLBY_TRUEHD) {
        snprintf(audio_type, 32, "%s", "mlp");
    }
    else if ((audio_format == AUDIO_FORMAT_AAC) ||
        (audio_format == AUDIO_FORMAT_AAC_LATM) ||
        (audio_format == AUDIO_FORMAT_HE_AAC_V1) ||
        (audio_format == AUDIO_FORMAT_HE_AAC_V2)) {
        snprintf(audio_type, 32, "%s", "aac");
    }
    else if (audio_format == AUDIO_FORMAT_MAT) {
        snprintf(audio_type, 32, "%s", "mat");
    }
    else if (is_dts_format(audio_format)) {
        snprintf(audio_type, 32, "%s", "dts");
    } else if ((audio_format & AUDIO_FORMAT_IAMF) == AUDIO_FORMAT_IAMF ) {
        snprintf(audio_type, 32, "%s", "iamf");
    } else {
        snprintf(audio_type, 32, "%s", "pcm");
    }

    if (file_name)
        snprintf(file_name, 128, "%soutput_stream_in.%s", AUDIO_HAL_DUMP_DEFAULT_PATH, audio_type);

    ALOGI("%s line %d file_name %s\n", __func__, __LINE__, file_name);
    return 0;
}

uint32_t aml_audio_read_audio_data_by_file(const char *file, const char *prop,
    char *buffer, uint32_t bytes, long int *cur_pos) {
// The frame header of a wav file is 44 bytes
#define WAV_FREAME_HEADER_SIZE_BYTE                 (44)

    R_CHECK_POINTER_LEGAL(-1, file, "file is null");
    R_CHECK_POINTER_LEGAL(-1, prop, "file:%s, prop is null", file);
    R_CHECK_POINTER_LEGAL(-1, prop, "file:%s, cur_pos is null", file);

    if (0 == getprop_bool(prop)) {
        return 0;
    }
    int ret = 0;
    FILE *file_fd = fopen(file, "r");
    R_CHECK_POINTER_LEGAL(-1, file_fd, "open file:%s failed, %s", file, strerror(errno));

    struct stat file_stat;
    ret = stat(file, &file_stat);
    if (ret != 0)
        fclose(file_fd);
    R_CHECK_RET(ret, "get file size fail. file:%s, err:%s", file, strerror(errno));

    if (*cur_pos > file_stat.st_size || *cur_pos < 0) {
        AM_LOGW("file:%s, cur_pos:%ld is invalid, file_size:%lld, restart read file",
            file, *cur_pos, (long long)file_stat.st_size);
        *cur_pos = WAV_FREAME_HEADER_SIZE_BYTE;
    } else if (*cur_pos == 0) {
        *cur_pos = WAV_FREAME_HEADER_SIZE_BYTE;
    }

    ret = fseek(file_fd, *cur_pos, SEEK_SET);
    NO_R_CHECK_RET(ret, "file:%s, fseek failed, ret:%#x, %s", file, ret, strerror(errno));

    size_t read_size = fread(buffer, 1, bytes, file_fd);
    if (read_size != bytes) {
        ALOGI("file:%s, restart read file", file);
        *cur_pos = WAV_FREAME_HEADER_SIZE_BYTE;
        int fseek_ret = fseek(file_fd, *cur_pos, SEEK_SET);
        NO_R_CHECK_RET(fseek_ret, "file:%s, fseek failed, ret:%#x, %s", file, ret, strerror(errno));
        read_size = fread((char *)buffer + read_size, 1, bytes - read_size, file_fd);
    }
    *cur_pos += read_size;
    ALOGV("file:%s, cur_pos:%ld, read_size:%zu", file, *cur_pos, read_size);
    fclose(file_fd);
    return 0;
}

//add local + dtv-patch for OTT/STB
bool is_AC4_stream_with_pcm_sink_on_stb(struct aml_stream_out *aml_out)
{
    struct aml_audio_device *adev = aml_out->dev;

    bool is_dtv_patch = (is_dev_patch_exist(adev) && is_same_patch_src(adev, SRC_DTV));
    bool is_local_offload =
        (!is_dtv_patch &&
        (aml_out->flags & (AUDIO_OUTPUT_FLAG_DIRECT|AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD)));
    if (adev->debug_flag > 1) {
        ALOGI("%s line %d flags %d\n", __func__, __LINE__, aml_out->flags);
    }
    bool is_ac4 = (aml_out->hal_internal_format == AUDIO_FORMAT_AC4);
    bool is_pcm_sink_format = (adev->sink_format == AUDIO_FORMAT_PCM_16_BIT);
    if (adev->debug_flag > 1) {
        ALOGI("%s line %d is_STB %d is_dtv_patch %d is_local_offload %d is_ac4 %d is_pcm_sink_format %d ret %d\n",
            __func__, __LINE__, is_STB(adev), is_dtv_patch, is_local_offload, is_ac4, is_pcm_sink_format,
            (is_STB(adev) && (is_dtv_patch || is_local_offload) && is_ac4 && is_pcm_sink_format));
    }

    /*  on STB the volume is control by out_volume not adev_set_audio_port_config()--which TV device use. */
    /*  is_STB = true  <==> is_TV = false; */
    /*  is_STB = true contains is_SBR = true/false both */
    /*  is_STB = false <==> is_TV = true; */
    /*  is_TV = true contains is_SBR = true/false both */
    return (is_STB(adev) && (is_dtv_patch || is_local_offload) && is_ac4 && is_pcm_sink_format);
}

float get_ac4_stream_volume(struct aml_stream_out *aml_out)
{
    struct aml_audio_device *adev = aml_out->dev;
    float ret = 1.0f;

    bool is_dtv_stream = is_dtv_stream_out(&aml_out->stream) ;
    bool is_local_offload =
        (!is_tv_stream_out(aml_out) &&
        (aml_out->flags & (AUDIO_OUTPUT_FLAG_DIRECT|AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD)));

    if (is_dtv_stream) {
        if (!adev->dev2mix_patch) {
            ret = adev->sink_gain[aml_audio_device_get_single_device(adev->cur_out_devices)];
        }
        if (aml_out->offload_mute) {
            ret = 0.0f;
        }
        ret *= aml_out->volume_l;
        if (adev->debug_flag > 1) {
            ALOGI("%s line %d target AC4 volume %f\n", __func__, __LINE__, ret);
        }
    }
    else if (is_local_offload) {
        ret = aml_out->volume_l;
        if (adev->debug_flag > 1) {
            ALOGI("%s line %d target AC4 volume %f\n", __func__, __LINE__, ret);
        }
    }

    return ret;
}

/*****************************************************************************
*   Function Name:  check_write_time
*   Description:    Check the written time and print a log if it is abnormal
*                   This will print the last time written and the current time written,
*                   along with other relevant information, to determine if the writing speed is normal.
*   Parameters:     struct audio_stream_out: audio output stream pointer.
*                   bytes: The current amount of data written in bytes.
*   Return value:   return void
******************************************************************************/
void check_write_time(struct audio_stream_out *stream, size_t bytes)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;

    uint32_t cur_write_start_time_in_ms = aml_audio_get_systime() / 1000; //us --> ms
    uint32_t cur_write_data_in_byte = bytes;
    int32_t write_time_gap_in_ms = cur_write_start_time_in_ms - aml_out->last_write_start_time_in_ms;

    if (adev->debug_flag > 1) {
        ALOGW("%s: out_stream:%p, write count:%d, last write time:%d ms, last write data:%d byte,"
            "cur write time:%d ms, cur write data:%d byte, write time gap:%d ms (thr:%d ms)",
            __func__, stream, aml_out->write_count, aml_out->last_write_start_time_in_ms, aml_out->last_write_data_in_byte,
            cur_write_start_time_in_ms, cur_write_data_in_byte, write_time_gap_in_ms, WRITE_TIME_PRINT_THRESHOLD);
    }

    aml_out->last_write_start_time_in_ms = cur_write_start_time_in_ms;
    aml_out->last_write_data_in_byte = cur_write_data_in_byte;
}

/* tinyalsa_new miss this macro */
#ifndef    PCM_STATE_PAUSED
#define    PCM_STATE_PAUSED	 (6)
#endif

void aml_alsa_pcm_info_dump(struct pcm* pcm, int fd)
{
    const struct pcm_config *alsa_config = NULL;
    struct snd_pcm_info info;
    struct snd_pcm_status status;
    int ret = 0;

    struct pcm_state_to_str {
        int state;
        const char *str;
    } state_map[] = {
        {PCM_STATE_OPEN, "OPEN"},
        {PCM_STATE_SETUP, "SETUP"},
        {PCM_STATE_PREPARED, "PREPARE"},
        {PCM_STATE_RUNNING, "RUNNING"},
        {PCM_STATE_XRUN, "XRUN"},
        {PCM_STATE_DRAINING, "DRAINING"},
        {PCM_STATE_PAUSED, "PAUSED"},
        {PCM_STATE_SUSPENDED, "SUSPENDED"},
        {PCM_STATE_DISCONNECTED, "DISCONNECTED"},
    };

    if (!pcm) {
        return;
    }

    alsa_config = pcm_get_config(pcm);
    if (alsa_config == NULL)
        return;

    ret = pcm_ioctl(pcm, SNDRV_PCM_IOCTL_INFO, &info);
    if (ret < 0) {
        return;
    }

    ret = pcm_ioctl(pcm, SNDRV_PCM_IOCTL_STATUS, &status);
    if (ret < 0) {
        return;
    }

    dprintf(fd, "    Card_Num:%d PCM_Num:%d Direction:%s\n", info.card, info.device, (info.stream==0 ? "PLAYBACK" : "CAPTURE"));
    dprintf(fd, "\tinfo:\n");
    dprintf(fd, "\t\tid:%s\n", info.id);
    dprintf(fd, "\t\tname:%s\n", info.name);
    dprintf(fd, "\t\tsubname:%s\n", info.subname);
    dprintf(fd, "\t\tdevice:%d\n", info.device);
    dprintf(fd, "\t\tsubdevice:%d\n", info.subdevice);
    dprintf(fd, "\t\tsubdevice_count:%d\n", info.subdevices_count);
    dprintf(fd, "\t\tsubdevices_avail:%d\n", info.subdevices_avail);

    dprintf(fd, "\thw_params:\n");
    dprintf(fd, "\t\tbit_depth:%d\n", pcm_format_to_bits(alsa_config->format));
    dprintf(fd, "\t\tchannels:%d\n", alsa_config->channels);
    dprintf(fd, "\t\trate:%d\n", alsa_config->rate);
    dprintf(fd, "\t\tperiod_size:%d\n", alsa_config->period_size);
    dprintf(fd, "\t\tperiod_count:%d\n", alsa_config->period_count);
    dprintf(fd, "\t\tbuffer_size:%d\n", pcm_get_buffer_size(pcm));

    dprintf(fd, "\tsw_params:\n");
    dprintf(fd, "\t\tstart_threshold:%lu\n", alsa_config->start_threshold);
    dprintf(fd, "\t\tstop_threshold:%lu\n", alsa_config->stop_threshold);
    dprintf(fd, "\t\tsilence_threshold:%lu\n", alsa_config->silence_threshold);
    dprintf(fd, "\t\tsilence_size:%lu\n", alsa_config->silence_size);

    dprintf(fd, "\tstatus:\n");
    dprintf(fd, "\t\tstate:%s\n", (status.state < ARRAY_SIZE(state_map) ? state_map[status.state].str : "UNKNOWN"));
    dprintf(fd, "\t\ttrigger_time:%ld.%ld\n", status.trigger_tstamp.tv_sec, status.trigger_tstamp.tv_nsec);
    dprintf(fd, "\t\ttstamp:%ld.%ld\n", status.tstamp.tv_sec, status.tstamp.tv_nsec);
    dprintf(fd, "\t\tavail:%lu\n", status.avail);
    dprintf(fd, "\t\tavail_max:%lu\n", status.avail_max);
    dprintf(fd, "\t\t-----\n");
    dprintf(fd, "\t\thw_ptr:%lu\n", status.hw_ptr);
    dprintf(fd, "\t\tappl_ptr:%lu\n", status.appl_ptr);
}

void aml_enter_aaudio_low_latency(struct aml_audio_device *adev)
{
    adev->aaudio_low_latency_count++;
    adev->aaudio_low_latency = true;
    ALOGI("%s : aaudio_low_latency_count %d", __func__, adev->aaudio_low_latency_count);
}

void aml_leave_aaudio_low_latency(struct aml_audio_device *adev)
{
    adev->aaudio_low_latency_count--;
    if (adev->aaudio_low_latency_count <= 0) {
        adev->aaudio_low_latency = false;
        adev->aaudio_low_latency_count = 0;
    }
    ALOGI("%s : aaudio_low_latency_count %d", __func__, adev->aaudio_low_latency_count);
}

bool is_aaudio_low_latency_mode()
{
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    if (adev) {
        return adev->aaudio_low_latency;
    }
    return false;
}

enum AudioMMapPolicy {
    MMAP_POLICY_UNSPECIFIED = 0,
    MMAP_POLICY_NEVER = 1,
    MMAP_POLICY_AUTO = 2,
    MMAP_POLICY_ALWAYS = 3,
};

bool get_media_aaudio_enable_status()
{
    const char *mmapPolicyProperty = "aaudio.mmap_policy";
    int mmapPolicy = aml_getprop_int(mmapPolicyProperty);

    if (mmapPolicy == MMAP_POLICY_AUTO || mmapPolicy == MMAP_POLICY_ALWAYS) {
        AM_LOGI("return true");
        return true;
    }
    AM_LOGI("return false");
    return false;
}

/** this macro, passing mask's name and value
 * If X with masking, then format name to output string(S)
 *
 * Using variable:
 * x: for check masking, s: output string
 * len:output string's capcity, c: cursor offset for output string
 *
 * Using macro's param:
 * name: masking's name
 * m: masking
 */
#define MASK_STR(name, m)                          \
    if ((x&m) && c + 1 < len) {                    \
        c += snprintf(s + c, len - c, # name ","); \
        x &= ~m;                                   \
    }

// Definition come from /system/media/audio/include/system/audio-base.h
#define AUDIO_OUTPUT_FLAG_LIST_DEF(V) \
    V(NONE,             0x0)          \
    V(DIRECT,           0x1)          \
    V(PRIMARY,          0x2)          \
    V(FAST,             0x4)          \
    V(DEEP_BUFFER,      0x8)          \
    V(COMPRESS_OFFLOAD, 0x10)         \
    V(NON_BLOCKING,     0x20)         \
    V(HW_AV_SYNC,       0x40)         \
    V(TTS,              0x80)         \
    V(RAW,              0x100)        \
    V(SYNC,             0x200)        \
    V(IEC958_NONAUDIO,  0x400)        \
    V(DIRECT_PCM,       0x2000)       \
    V(MMAP_NOIRQ,       0x4000)       \
    V(VOIP_RX,          0x8000)       \
    V(INCALL_MUSIC,     0x10000)      \
    V(GAPLESS_OFFLOAD,  0x20000)      \
    V(SPATIALIZER,      0x40000)      \
    V(ULTRASOUND,       0x80000)

char *show_audio_output_flags(audio_output_flags_t x, char *s, size_t len)
{
    size_t c = 0;
    AUDIO_OUTPUT_FLAG_LIST_DEF(MASK_STR);
    if (x != 0 && c + 1 < len) {
        c += snprintf(s + c, len - c, "unknown_mask=%x", x);
    }
    return s;
}

#define AUDIO_DEVICE_OUT_LIST_DEF(V)    \
    V(EARPIECE,             0x1)        \
    V(SPEAKER,              0x2)        \
    V(WIRED_HEADSET,        0x4)        \
    V(WIRED_HEADPHONE,      0x8)        \
    V(BT_SCO,               0x10)       \
    V(BT_SCO_HEADSET,       0x20)       \
    V(BT_SCO_CARKIT,        0x40)       \
    V(BT_A2DP,              0x80)       \
    V(BT_A2DP_HEADPHONES,   0x100)      \
    V(BT_A2DP_SPEAKER,      0x200)      \
    V(HDMI,                 0x400)      \
    V(ANLG_DOCK_HEADSET,    0x800)      \
    V(DGTL_DOCK_HEADSET,    0x1000)     \
    V(USB_ACCESSORY,        0x2000)     \
    V(USB_DEVICE,           0x4000)     \
    V(REMOTE_SUBMIX,        0x8000)     \
    V(TELEPHONY_TX,         0x10000)    \
    V(LINE,                 0x20000)    \
    V(HDMI_ARC,             0x40000)    \
    V(HDMI_EARC,            0x40001)    \
    V(SPDIF,                0x80000)    \
    V(FM,                   0x100000)   \
    V(AUX_LINE,             0x200000)   \
    V(SPEAKER_SAFE,         0x400000)   \
    V(IP,                   0x800000)   \
    V(BUS,                  0x1000000)  \
    V(PROXY,                0x2000000)  \
    V(USB_HEADSET,          0x4000000)  \
    V(HEARING_AID,          0x8000000)  \
    V(ECHO_CANCELLER,       0x10000000) \
    V(DEFAULT,              0x40000000)

char *show_audio_device_out(audio_devices_t x, char *s, size_t len)
{
    size_t c = 0;
    AUDIO_DEVICE_OUT_LIST_DEF(MASK_STR);
    if (x != 0 && c + 1 < len) {
        c += snprintf(s + c, len - c, "unknown_mask=%x", x);
    }
    return s;
}

char *show_int_array(const int *a, size_t n, char delim, char *s, size_t len)
{
    if (n == 0) {
        *s = '\0';
        return s;
    }
    size_t i, c = 0;
    for (i = 0; i != n && c < len; i++) {
        if (a[i] == 0) {
            break;
        }
        if (i != 0) {
            c += snprintf(s + c, len - c, "%c%d", delim, a[i]);
        } else {
            c += snprintf(s + c, len - c, "%d", a[i]);
        }
    }
    return s;
}

#define CASE_STR(x) case x: return # x;
const char *show_alsa_device(alsa_device_t d)
{
    switch (d) {
        CASE_STR(I2S_DEVICE);
        CASE_STR(DIGITAL_DEVICE);
        CASE_STR(TDM_DEVICE);
        CASE_STR(EARC_DEVICE);
        CASE_STR(DIGITAL_DEVICE2);
    default: return "UNKNOWN_DEV";
    }
}

// from alsa_device_parser.h
const char *show_alsa_port(int p)
{
    switch (p) {
        CASE_STR(PORT_I2S);
        CASE_STR(PORT_SPDIF);
        CASE_STR(PORT_PCM);
        CASE_STR(PORT_TDM);
        CASE_STR(PORT_PDM);
        CASE_STR(PORT_SPDIFB);
        CASE_STR(PORT_I2S2HDMI);
        CASE_STR(PORT_TV);
        CASE_STR(PORT_I2S1);
        CASE_STR(PORT_I2S2);
        CASE_STR(PORT_LOOPBACK);
        CASE_STR(PORT_BUILTINMIC);
        CASE_STR(PORT_EARC);
        CASE_STR(PORT_ECHO_REFERENCE);
        CASE_STR(PORT_I2S4HDMIRX);
        CASE_STR(PORT_I2S4PARSER);
    default: return "PORT_UNKNOWN";
    }
}

#undef CASE_STR
#define CASE_STR(x) case AUDIO_FORMAT_ ## x: return # x;
const char *show_format(audio_format_t fmt)
{
    switch (fmt) {
        CASE_STR(INVALID);
        CASE_STR(PCM);
        CASE_STR(MP3);
        CASE_STR(AMR_NB);
        CASE_STR(AMR_WB);
        CASE_STR(AAC);
        CASE_STR(HE_AAC_V1);
        CASE_STR(HE_AAC_V2);
        CASE_STR(VORBIS);
        CASE_STR(OPUS);
        CASE_STR(AC3);
        CASE_STR(E_AC3);
        CASE_STR(DTS);
        CASE_STR(DTS_HD);
        CASE_STR(IEC61937);
        CASE_STR(DOLBY_TRUEHD);
        CASE_STR(EVRC);
        CASE_STR(EVRCB);
        CASE_STR(EVRCWB);
        CASE_STR(EVRCNW);
        CASE_STR(AAC_ADIF);
        CASE_STR(WMA);
        CASE_STR(WMA_PRO);
        CASE_STR(AMR_WB_PLUS);
        CASE_STR(MP2);
        CASE_STR(QCELP);
        CASE_STR(DSD);
        CASE_STR(FLAC);
        CASE_STR(ALAC);
        CASE_STR(APE);
        CASE_STR(AAC_ADTS);
        CASE_STR(SBC);
        CASE_STR(APTX);
        CASE_STR(APTX_HD);
        CASE_STR(AC4);
        CASE_STR(LDAC);
        CASE_STR(MAT);
        CASE_STR(AAC_LATM);
        CASE_STR(CELT);
        CASE_STR(APTX_ADAPTIVE);
        CASE_STR(LHDC);
        CASE_STR(LHDC_LL);
        CASE_STR(APTX_TWSP);
        /* Aliases */
        CASE_STR(PCM_16_BIT);
        CASE_STR(PCM_8_BIT);
        CASE_STR(PCM_32_BIT);
        CASE_STR(PCM_8_24_BIT);
        CASE_STR(PCM_FLOAT);
        CASE_STR(PCM_24_BIT_PACKED);

        CASE_STR(AAC_MAIN);
        CASE_STR(AAC_LC);
        CASE_STR(AAC_SSR);
        CASE_STR(AAC_LTP);
        CASE_STR(AAC_HE_V1);
        CASE_STR(AAC_SCALABLE);
        CASE_STR(AAC_ERLC);
        CASE_STR(AAC_LD);
        CASE_STR(AAC_HE_V2);
        CASE_STR(AAC_ELD);
        CASE_STR(AAC_XHE);
        CASE_STR(AAC_ADTS_MAIN);
        CASE_STR(AAC_ADTS_LC);
        CASE_STR(AAC_ADTS_SSR);
        CASE_STR(AAC_ADTS_LTP);
        CASE_STR(AAC_ADTS_HE_V1);
        CASE_STR(AAC_ADTS_SCALABLE);
        CASE_STR(AAC_ADTS_ERLC);
        CASE_STR(AAC_ADTS_LD);
        CASE_STR(AAC_ADTS_HE_V2);
        CASE_STR(AAC_ADTS_ELD);
        CASE_STR(AAC_ADTS_XHE);
        CASE_STR(AAC_LATM_LC);
        CASE_STR(AAC_LATM_HE_V1);
        CASE_STR(AAC_LATM_HE_V2);

        CASE_STR(E_AC3_JOC);

        CASE_STR(MAT_1_0);
        CASE_STR(MAT_2_0);
        CASE_STR(MAT_2_1);
    default:
        return "unknown audio_format";
    }
}


/********************************************
 * System debug level control APIs
*********************************************/
unsigned int gSys_log_level = 1;

typedef int (*DResman_init)(const char *appname, int type);
typedef int (*DResman_close)(int handle);
typedef int (*DResman_add_handler_and_resreports)(int fd, void (* handler)(void *), void (* resreport)(void *), void *opaque);
typedef int (*DResman_add_debug_callback)(int fd, void (*debug)(void *, const char *,int), void *opaque);
typedef const char *(*DResman_get_debug_info)(int fd);

typedef struct sys_resource_manager_handler {
    void *resMgrLibHandle;
    DResman_init   Resman_init;
    DResman_close  Resman_close;
    DResman_add_handler_and_resreports Resman_add_handler_and_resreports;
    DResman_add_debug_callback  Resman_add_debug_callback;
    DResman_get_debug_info Resman_get_debug_info;
    int fd;
} ResManagerHandler;

enum RESMAN_APP {
    RESMAN_APP_SYSTEM_RESERVED = 100,
    RESMAN_APP_DIAGNOSTICS = 101,
};

static void on_dump_audio_hal_callback(void *instance __unused)
{
    //struct aml_audio_device *adev = (struct aml_audio_device *)instance;
    ALOGI("%s() ResMan callback", __func__);
}

static void set_sys_log_level(struct aml_audio_device *adev __unused, int level)
{
    gSys_log_level = level;
}

static void on_sys_log_level(void *instance, const char *debug, int len)
{
    int level = 5;
    struct aml_audio_device *adev = (struct aml_audio_device *)instance;
    ALOGI("%s() debug is %s len is %d",__func__, debug, len);
    set_sys_log_level(adev, level);
}

int adev_open_sys_resource_mgr(struct aml_audio_device *adev)
{
    ResManagerHandler *sysMgr;
    sysMgr = aml_audio_calloc(1, sizeof(ResManagerHandler));
    if (sysMgr == NULL) {
        ALOGE("malloc ResManagerHandler failed\n");
        return -ENOMEM;
    }

    sysMgr->fd = -1;
    sysMgr->resMgrLibHandle = dlopen("libmediahal_resman.so", RTLD_NOW);
    if (sysMgr->resMgrLibHandle == NULL) {
        aml_audio_free(sysMgr);
        ALOGE("dlopen libmediahal_resman.so failed\n");
        return -ENOSYS;
    }

    adev->sys_res_mgr = sysMgr;

    sysMgr->Resman_init = (DResman_init) dlsym(sysMgr->resMgrLibHandle, "resman_init");;
    sysMgr->Resman_close = (DResman_close) dlsym(sysMgr->resMgrLibHandle, "resman_close");
    sysMgr->Resman_add_handler_and_resreports =
            (DResman_add_handler_and_resreports)dlsym(sysMgr->resMgrLibHandle, "resman_add_handler_and_resreports");
    sysMgr->Resman_add_debug_callback =
            (DResman_add_debug_callback) dlsym(sysMgr->resMgrLibHandle, "resman_add_debug_callback");
    sysMgr->Resman_get_debug_info = (DResman_get_debug_info) dlsym(sysMgr->resMgrLibHandle, "resman_get_debug_info");
    if (!sysMgr->Resman_init || !sysMgr->Resman_close || !sysMgr->Resman_add_handler_and_resreports) {
        ALOGE("dlsym error:%s", dlerror());
        dlclose(sysMgr->resMgrLibHandle);
        sysMgr->resMgrLibHandle = NULL;
        aml_audio_free(sysMgr);
        sysMgr = NULL;
        return -ENOSYS;
    }

    //call Resman to register audio callback handler
    if (sysMgr && sysMgr->resMgrLibHandle) {
        sysMgr->fd = sysMgr->Resman_init("DumpState", RESMAN_APP_DIAGNOSTICS);
        if (sysMgr->fd < 0) {
            ALOGE("%s() Resman_init failed, fd:%d", __func__, sysMgr->fd);
            return sysMgr->fd;
        } else {
            ALOGI("%s() fd:%d", __func__, sysMgr->fd);
        }
        int ret = sysMgr->Resman_add_handler_and_resreports(sysMgr->fd,
                                                            on_dump_audio_hal_callback,
                                                            on_dump_audio_hal_callback,
                                                            (void *)adev);
        if (ret == 0) {
            if (sysMgr->Resman_add_debug_callback) {
                sysMgr->Resman_add_debug_callback(sysMgr->fd, on_sys_log_level, (void *)adev);
            }
            ALOGI("%s() OK!", __func__);
        }
    }

    return 0;
}

int adev_close_sys_resource_mgr(struct aml_audio_device *adev)
{
    if (adev->sys_res_mgr) {
        if (adev->sys_res_mgr->fd >= 0) {
            adev->sys_res_mgr->Resman_close(adev->sys_res_mgr->fd);
        }
        ALOGI("%s() fd:%d done", __func__, adev->sys_res_mgr->fd);
        if (adev->sys_res_mgr->resMgrLibHandle) {
            dlclose(adev->sys_res_mgr->resMgrLibHandle);
            adev->sys_res_mgr->resMgrLibHandle = NULL;
        }
        free(adev->sys_res_mgr);
        adev->sys_res_mgr = NULL;
        ALOGI("%s() close done", __func__);
    }
    return 0;
}

bool netflix_request_dd_output()
{
    bool ret = false;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    if ((eDolbyMS12Lib == adev->dolby_lib_type) && adev->dual_spdif_support && adev->is_netflix) {
        if (adev->sink_format == AUDIO_FORMAT_E_AC3) {
            if (adev->digital_audio_mode == AML_DIGITAL_AUDIO_MODE_BYPASS) {
                // Request ms12 output dd bitstream for SPDIF.
                ret = true;
            }
        }
    }

    ALOGI("%s : ret %d, dolby_lib %d, dual_spdif %d, netflix %d, sink_format 0x%x, digital_audio_mode %d", __func__, ret,
        adev->dolby_lib_type, adev->dual_spdif_support, adev->is_netflix, adev->sink_format, adev->digital_audio_mode);
    return ret;
}


const char *tv_standards[] = {
    "dvb",
    "atsc",
    "dtmb",
    "isdb",
    "sbtvd",
};

int get_digital_terresteral_tv_standards(void)
{
    tv_standards_t active_tv_standards = DVB;//set dvb as default
    char prop_value[PROPERTY_VALUE_MAX];
    int i = 0;
    int ntv_standards = sizeof(tv_standards) / sizeof(*tv_standards);

    if (property_get("ro.vendor.platform.digitaltv.standards", prop_value, "0")) {
        ALOGI("%s line %d value %s\n", __func__, __LINE__, prop_value);
        for (i = 0; i < ntv_standards; i++) {
            if (strcmp(prop_value, tv_standards[i]) == 0) {
                active_tv_standards = i;
                ALOGI("%s line %d current standards %s\n", __func__, __LINE__, tv_standards[i]);
            }
        }
    }

    return active_tv_standards;
}

int get_loudness_level(void)//LUFS or LKFS
{
    tv_standards_t current_tv_standards = get_digital_terresteral_tv_standards();
    int loudness_level = -23;

    switch (current_tv_standards)
    {
        case DTMB:
        case ATSC:
            loudness_level = -24;
            break;
        case DVB:
            loudness_level = -23;
            break;
        case ISDB:
            //fixme
            loudness_level = -24;
            break;
        case SBTVD:
        default:
            //fixme
            loudness_level = -23;
            break;
    }

    ALOGI("%s line %d current_tv_standards %d Loudness Level is %d (LUFS/LKFS)\n", __func__, __LINE__, current_tv_standards, loudness_level);
    return loudness_level;
}

typedef enum dtv_tuner_type {
    TUNER_DVB_S       = 1,
    TUNER_DVB_T       = 2,
    TUNER_DVB_C       = 4,
    TUNER_ISDB        = 5,
    TUNER_DTMB        = 6,
    TUNER_ANALOG      = 8,
    TUNER_ATSC_T      = 16,
    TUNER_ATSC_C      = 64,
} dtv_tuner_type_t;

int dtv_tuner_type_2_loudness_level(int dtv_tuner_type)//LUFS or LKFS
{
    int loudness_level = -23;

    switch (dtv_tuner_type)
    {
        case TUNER_DTMB:
        case TUNER_ATSC_T:
        case TUNER_ATSC_C:
            loudness_level = -24;
            break;
        case TUNER_DVB_S:
        case TUNER_DVB_T:
        case TUNER_DVB_C:
            loudness_level = -23;
            break;
        case TUNER_ISDB:
            //fixme
            loudness_level = -24;
            break;
        //case SBTVD:
        default:
            //fixme
            loudness_level = -23;
            break;
    }

    ALOGI("%s line %d Loudness Level is %d (LUFS/LKFS)\n", __func__, __LINE__, loudness_level);
    return loudness_level;
}


char *aml_strlower(char *str)
{
    int i = 0;
    char *new = str;
    while (*str != 0) {
        *str = tolower(*str);
        str++;
    }
    return new;
}

bool is_aml_chip_support_feature(const char *path)
{
    char buf[4096] = {0};
    int is_support = false;
    sysfs_get_sysfs_str(path, buf, sizeof(buf));

    is_support = strtol (buf, NULL, 0);
    ALOGI("read %s states=%s is_support_feature %d\n",path, buf, is_support);

    return is_support;
}

enum pcm_format aml_pcm_format_from_audio_format(audio_format_t format)
{
    switch (format) {
    case AUDIO_FORMAT_PCM_16_BIT:
    case AUDIO_FORMAT_PCM_32_BIT:
    case AUDIO_FORMAT_PCM_8_24_BIT:
    case AUDIO_FORMAT_PCM_24_BIT_PACKED:
        return pcm_format_from_audio_format(format);
    case AUDIO_FORMAT_PCM_8_BIT:
        return PCM_FORMAT_S8;
    default:
        ALOGW("invalid format:%#x, return 16bit format.", format);
        return PCM_FORMAT_S16_LE;
    }
}

audio_format_t aml_audio_format_from_pcm_format(enum pcm_format format)
{
    switch (format) {
    case PCM_FORMAT_S16_LE:
    case PCM_FORMAT_S24_3LE:
    case PCM_FORMAT_S24_LE:
    case PCM_FORMAT_S32_LE:
        return audio_format_from_pcm_format(format);
    case PCM_FORMAT_S8:
        return AUDIO_FORMAT_PCM_8_BIT;
    default:
        ALOGW("invalid pcm format %#x", format);
        return AUDIO_FORMAT_DEFAULT;
    }
}

/* get output volume according to output_port_post_process & audio_hal_data_processing */
float aml_get_output_volume_by_dev_type(aml_audio_out_dev_type_e device) {
    struct aml_audio_device *adev = aml_adev_get_handle();
    if (!adev)
        return -1.0;

    float volume = 1.0;
    switch (device) {
        case AML_AUDIO_OUT_DEV_TYPE_SPEAKER:
            volume *= adev->eq_data.p_gain.speaker * adev->sink_gain[OUTPORT_SPEAKER];
            break;
        case AML_AUDIO_OUT_DEV_TYPE_SPDIF:
            volume *= adev->eq_data.p_gain.spdif_arc;
            break;
        case AML_AUDIO_OUT_DEV_TYPE_HEADPHONE:
            volume *= adev->eq_data.p_gain.headphone * adev->sink_gain[OUTPORT_HEADPHONE];
            break;
        case AML_AUDIO_OUT_DEV_TYPE_OTHER:
            volume *= adev->sink_gain[OUTPORT_SPEAKER];
            break;
        default:
            volume *= adev->sink_gain[OUTPORT_SPEAKER];
            break;
    }

    return volume;
}

bool is_locale_at_United_Kingdom_device()
{
    char locale[PROPERTY_VALUE_MAX];
    property_get("persist.sys.locale", locale, "unknown"); // default as "unknown"
    ALOGI("persist.sys.locale: %s\n", locale);
    char *result = strcasestr(locale, "GB");

    if (result != NULL) {
        ALOGI("'GB' found in the string (case-insensitive).\n");
        return true;
    } else {
        ALOGI("'GB' not found in the string.\n");
        return false;
    }
}

typedef struct _aml_zero_detect_item {
    struct listnode list_node;
    char name[64];
    int64_t last_write_time_us;
    int64_t curr_write_frames;
    int64_t last_nonzero_frames;
} aml_zero_detect_item;

typedef struct _aml_zero_detect_list {
    struct listnode  list_head;
    pthread_mutex_t  lock;
    int item_number;

    int max_zero_ms;
    int zero_percent;
    int max_interval_ms;
    int64_t check_prop_time_us;
} aml_zero_detect_list;


void aml_init_zero_detect_list(void **pp_list)
{
    aml_zero_detect_list *p_new_list = NULL;
    if (pp_list == NULL) {
        return;
    }

    p_new_list = (aml_zero_detect_list *)aml_audio_calloc(1, sizeof(aml_zero_detect_list));
    if (p_new_list == NULL) {
        ALOGE("%s  calloc a new buffer item failed !", __FUNCTION__);
        return;
    }

    list_init(&p_new_list->list_head);
    if (pthread_mutex_init (&p_new_list->lock, NULL) != 0) {
        ALOGE("%s  pthread_mutex_init fail, errno:%s", __func__, strerror(errno));
        aml_audio_free(p_new_list);
        return;
    }
    p_new_list->max_zero_ms = -1;
    p_new_list->zero_percent = -1;
    p_new_list->max_interval_ms = -1;
    *pp_list = p_new_list;
}

void aml_deinit_zero_detect_list(void **pp_list)
{
    aml_zero_detect_list *p_list = NULL;
    struct listnode *node = NULL, *tmp_node = NULL;
    if (pp_list == NULL || *pp_list == NULL) {
        return;
    }
    p_list = *pp_list;

    pthread_mutex_lock(&p_list->lock);
    list_for_each_safe(node, tmp_node, &p_list->list_head) {
        list_remove(node);
        aml_audio_free(node);
    }
    pthread_mutex_unlock(&p_list->lock);
    aml_audio_free(p_list);
    *pp_list = NULL;
}

aml_zero_detect_item* aml_find_zero_detect_item(aml_zero_detect_list *p_list, const char *name)
{
    struct listnode *node = NULL, *tmp_node = NULL;
    if (p_list == NULL) {
        return NULL;
    }

    pthread_mutex_lock(&p_list->lock);
    list_for_each_safe(node, tmp_node, &p_list->list_head) {
        aml_zero_detect_item *detect_item = (aml_zero_detect_item *)node;
        if (strcmp(detect_item->name, name) == 0) {
            pthread_mutex_unlock(&p_list->lock);
            return detect_item;
        }
    }
    if (p_list->item_number > 600) {
        AM_LOGE("Too many zero detect item(%d), alloc new item fail !", p_list->item_number);
        return NULL;
    }
    pthread_mutex_unlock(&p_list->lock);

    // insert a buffer item and initialized it
    int max_len = 0;
    aml_zero_detect_item *new_item = (aml_zero_detect_item *)aml_audio_calloc(1, sizeof(aml_zero_detect_item));
    if (new_item == NULL) {
        ALOGE("%s  calloc a new buffer item failed !", __FUNCTION__);
        return NULL;
    }
    max_len = sizeof(new_item->name) - 1;
    memcpy(new_item->name, name, strlen(name) > max_len ? max_len : strlen(name));

    list_init(&new_item->list_node);
    pthread_mutex_lock(&p_list->lock);
    list_add_tail(&p_list->list_head, &new_item->list_node);
    p_list->item_number++;
    pthread_mutex_unlock(&p_list->lock);
    return new_item;
}

void aml_check_buffer_zero_data(const char *name, const void *buffer, size_t bytes, int data_ch, audio_format_t format)
{
    int i = 0;
    int buf_data = 0;
    int num_frame = 0;
    const uint8_t *p_u8_data = NULL;
    int silence = 0;
    int silence_cnt = 0;
    int max = 0;
    int min = 0;
    int max_pos = 0;
    int64_t curr_write_us = 0;
    char ch_buf[128];
    int frames_bytes = audio_bytes_per_frame(data_ch, format);
    aml_zero_detect_item *p_item = NULL;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    aml_zero_detect_list *p_list = adev->zero_data_detect_list;

    // currently only check channel 0
    const int channel_select = 0;

    if (!audio_is_linear_pcm(format)) {
        ALOGE("%s : not support format %d", __func__, format);
        return;
    }
    if (name == NULL || buffer == NULL || bytes <= 0 || data_ch <= 0 || frames_bytes <= 0) {
        ALOGE("%s : invalid parameters !", __func__);
        return;
    }
    num_frame = bytes/frames_bytes;

    for (i = 0; i < num_frame; i++) {
        p_u8_data = (const uint8_t *)buffer + (frames_bytes * i + channel_select);

        switch (format) {
            case AUDIO_FORMAT_PCM_16_BIT :
                buf_data = *((const int16_t *)p_u8_data);
                break;
            case AUDIO_FORMAT_PCM_32_BIT :
                buf_data = ((*((const int *)p_u8_data)) >> 16);
                break;
            case AUDIO_FORMAT_PCM_FLOAT :
                buf_data = clamp16_from_float(*((const float *)p_u8_data));
                break;
            case AUDIO_FORMAT_PCM_8_BIT :
                // (int16_t)(*--src - 0x80) << 8;
                buf_data = (int16_t)(*p_u8_data - 0x80) << 8;
                break;

            case AUDIO_FORMAT_PCM_24_BIT_PACKED :
                #if HAVE_BIG_ENDIAN
                    buf_data = p_u8_data[1] | (p_u8_data[0] << 8);
                #else
                    buf_data = p_u8_data[1] | (p_u8_data[2] << 8);
                #endif
                break;
            case AUDIO_FORMAT_PCM_8_24_BIT :
                // *dst++ = clamp16(*src++ >> 8);
                buf_data = clamp16((*((const int *)p_u8_data)) >> 8);
                break;
            default:
                break;
        }

        if (max < buf_data) {
            max = buf_data;
            max_pos = i;
        }
        if (min > buf_data) {
            min = buf_data;
        }
        if (buf_data == 0) {
             silence_cnt ++;
        }
    }
    if (max < 10) {
        silence = 1;
    }
    //ALOGI("%-10s data detect min=%4d max=%4d silence=%d silence_cnt=%4d frames=%4d", name, min, max, silence, silence_cnt, num_frame);

    p_item = aml_find_zero_detect_item(p_list, name);
    if (p_item == NULL) {
        return;
    }
    curr_write_us = aml_gettime();

    if (llabs(curr_write_us - p_list->check_prop_time_us) >= 1000) {
        p_list->max_zero_ms = aml_getprop_int(AML_DETECT_MAX_ZERO_MS_PROP);
        p_list->zero_percent = aml_getprop_int(AML_DETECT_ZERO_PERCENT_PROP);
        p_list->max_interval_ms = aml_getprop_int(AML_DETECT_MAX_INTERVAL_MS_PROP);
        p_list->check_prop_time_us = curr_write_us;
    }

    int max_zero_ms = 500;
    int zero_percent = 99;
    int max_interval_ms = 500;
    if (p_list->max_zero_ms > 0) {
        max_zero_ms = p_list->max_zero_ms;
    }
    if (p_list->zero_percent > 0 && p_list->zero_percent <= 100) {
        zero_percent = p_list->zero_percent;
    }
    if (p_list->max_interval_ms > 0) {
        max_interval_ms = p_list->max_interval_ms;
    }

    if (curr_write_us - p_item->last_write_time_us < max_interval_ms * 1000) {  // is writing

        if (silence_cnt < num_frame * zero_percent / 100) {
            int64_t diff_frames = p_item->curr_write_frames - p_item->last_nonzero_frames;

            if (diff_frames && p_item->last_nonzero_frames && (diff_frames <= 48 * max_zero_ms)) {
                memset(ch_buf, 0, sizeof(ch_buf));
                snprintf(ch_buf, sizeof(ch_buf)-1, "%s_stream_zero", name);
                ALOGI("%s Stream_zero_detected %" PRId64 " ms", ch_buf, diff_frames/48);
                aml_audio_trace_int(ch_buf, diff_frames/48);

                // For systrace shell script debug, should clear it manually.
                memset(ch_buf, 0, sizeof(ch_buf));
                sprintf(ch_buf, "%" PRId64 "", diff_frames/48);
                property_set(AML_TRACE_STREAM_ZERO_PROP, ch_buf);
            }
            p_item->last_nonzero_frames = p_item->curr_write_frames + num_frame;
        }
        p_item->curr_write_frames += num_frame;
    } else {
        if (p_item->curr_write_frames != 0) {
            memset(ch_buf, 0, sizeof(ch_buf));
            snprintf(ch_buf, sizeof(ch_buf)-1, "%s_stream_zero", name);
            aml_audio_trace_int(ch_buf, 0);
        }
        p_item->last_nonzero_frames = 0;
        p_item->curr_write_frames = 0;
    }
    p_item->last_write_time_us = curr_write_us;
}

void aml_audio_lock_so_memory(void)
{
    bool is_stb = false;
    bool is_ms12 = false;
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();

    if (adev && adev->mlock_library_done == false) {
        is_ms12 = (eDolbyMS12Lib == adev->dolby_lib_type);
        is_stb = !(is_TV(adev) || is_SBR(adev));
        aml_load_lock_lib_address(is_ms12, is_stb);
        aml_lock_lib_address();
        adev->mlock_library_done = true;
    }
}

bool is_bootvideo_running() {
    struct aml_audio_device *adev = (struct aml_audio_device *)adev_get_handle();
    if (adev->bootvideo_running) {
        if (property_get_int32(BOOT_VIDEO_FIXED_EXIT_PROPERTY, 1) == 0) {
            if (adev->debug_flag) {
                AM_LOGD("waiting for bootvideo exit...");
            }
            return adev->bootvideo_running;
        }
        AM_LOGD("vendor.bootvideo.exit is true,boot video exit succeed");
        adev->bootvideo_running = false;
    }
    return adev->bootvideo_running;
}

float aml_get_bootvideo_volume() {
    float bootVideoVolumeGain = 0.0f;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    float volumeDb = 0;
    int ret = property_get(BOOT_VIDEO_FIXED_VOLUME_PROPERTY, buf, NULL);
    if (ret <= 0) {
        bootVideoVolumeGain = 0.1205f; // -18.36 Db
        return bootVideoVolumeGain;
    }
    sscanf(buf, "%f", &volumeDb);
    if (volumeDb > 0) {
        bootVideoVolumeGain =  1.0f;
    } else if (volumeDb <= VOLUME_MIN_DB) {
        bootVideoVolumeGain = 0.0f;
    } else {
        bootVideoVolumeGain = exp( volumeDb * 0.115129f); // exp( dB * ln(10) / 20 )
    }
    return bootVideoVolumeGain;
}

#define AML_ALSA_BUF_CALCULATE_COUNT     100
#define AML_ALSA_BUF_CALCULATE_FACTOR    0.95f

#define AML_ALSA_MAT_BUF_DEFAULT_MS       24
#define AML_ALSA_MAT_MAX_OFFSET_MS        10


typedef struct _aml_alsa_buf_level_ms {
    float buffer_ms;
    int64_t calculate_count;
    pthread_mutex_t lock;
} aml_alsa_buf_level_ms;

static aml_alsa_buf_level_ms g_mat_alsa_level = { \
    AML_ALSA_MAT_BUF_DEFAULT_MS, \
    0, \
    PTHREAD_MUTEX_INITIALIZER \
};


void aml_alsa_add_mat_buf_calcu_ms(int buffer_ms)
{
    float new_buffer_ms = g_mat_alsa_level.buffer_ms;
    const float factor = AML_ALSA_BUF_CALCULATE_FACTOR;

    new_buffer_ms = new_buffer_ms * factor + buffer_ms * (1 - factor);
    pthread_mutex_lock(&g_mat_alsa_level.lock);
    g_mat_alsa_level.buffer_ms = new_buffer_ms;
    g_mat_alsa_level.calculate_count += 1;
    pthread_mutex_unlock(&g_mat_alsa_level.lock);

    if (g_mat_alsa_level.calculate_count % 300 == 0) {
        AM_LOGI("calculate buffer_ms %f, add buffer_ms %d", new_buffer_ms, buffer_ms);
    }
}

int aml_alsa_get_mat_buf_offset_ms()
{
    float cur_buffer_ms = 0.0f;
    int offset_ms = 0;

    if (g_mat_alsa_level.calculate_count < AML_ALSA_BUF_CALCULATE_COUNT) {
        return 0;
    }

    cur_buffer_ms = g_mat_alsa_level.buffer_ms;
    offset_ms = (cur_buffer_ms - AML_ALSA_MAT_BUF_DEFAULT_MS);
    if (offset_ms > AML_ALSA_MAT_MAX_OFFSET_MS) {
        offset_ms = AML_ALSA_MAT_MAX_OFFSET_MS;
    }
    if (offset_ms < -AML_ALSA_MAT_MAX_OFFSET_MS) {
        offset_ms = -AML_ALSA_MAT_MAX_OFFSET_MS;
    }

    return offset_ms;
}

void aml_alsa_clear_mat_buf_calcu_ms()
{
    pthread_mutex_lock(&g_mat_alsa_level.lock);
    g_mat_alsa_level.buffer_ms = AML_ALSA_MAT_BUF_DEFAULT_MS;
    g_mat_alsa_level.calculate_count = 0;
    pthread_mutex_unlock(&g_mat_alsa_level.lock);
}

void aml_enter_hdmi_game_mode(struct aml_audio_device *adev)
{
    ALOGI("%s enter", __func__);
    set_ms12_alsa_limit_frame(&adev->ms12, MS12_HDMI_IN_ALSA_LOW_LIMIT_FRAME);
    set_ms12_full_dap_disable(&adev->ms12, MS12_FULL_DAP_MUTE);
    audiohal_send_msg_2_ms12(&adev->ms12, MS12_MESG_TYPE_RESET_MS12_ENCODER);
    ALOGI("%s leave", __func__);
}

void aml_exit_hdmi_game_mode(struct aml_audio_device *adev)
{
    ALOGI("%s enter", __func__);
    if (adev->aaudio_low_latency) {
        ALOGI("%s : aaudio_low_latency mode, leave", __func__);
        return;
    }

    if (adev->ms12.dolby_ms12_enable)
        update_ms12_dap_route_by_effect(adev);
    audiohal_send_msg_2_ms12(&adev->ms12, MS12_MESG_TYPE_RESET_MS12_ENCODER);
    set_ms12_alsa_limit_frame(&adev->ms12, MS12_ALSA_DEFAULT_LIMIT_FRAME);
    ALOGI("%s leave", __func__);
}

int parse_real_spk_layout(const char* real_spk_layout_str, int *mask)
{
    int ret = -1;

    if (mask == NULL) {
        ALOGE("mask is empty");
        return ret;
    }
    if (real_spk_layout_str == NULL || *real_spk_layout_str == '\0') {
        ALOGE("real_spk_layout_str is empty");
        return ret;
    }

    if (strcasestr(real_spk_layout_str, "200") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_STEREO;
    } else if (strcasestr(real_spk_layout_str, "202") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_2POINT0POINT2;
    } else if (strcasestr(real_spk_layout_str, "210") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_2POINT1;
    } else if (strcasestr(real_spk_layout_str, "400") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_QUAD;
    } else if (strcasestr(real_spk_layout_str, "212") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_2POINT1POINT2;
    } else if (strcasestr(real_spk_layout_str, "302") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_3POINT0POINT2;
    } else if (strcasestr(real_spk_layout_str, "312") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_3POINT1POINT2;
    } else if (strcasestr(real_spk_layout_str, "510") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_5POINT1;
    } else if (strcasestr(real_spk_layout_str, "512") != NULL) {
        *mask = AUDIO_CHANNEL_OUT_5POINT1POINT2;
    } else {
        *mask = AUDIO_CHANNEL_INVALID;
        ALOGW("real_spk_layout_str:%s, config->real_spk_layout_mask: %d", real_spk_layout_str, *mask);
        return ret;
    }

    return 0;
}

bool netflix_audio_data_detect_is_zero(const void *in_data, int samples, audio_format_t format)
{
    /* value 100 for filter noise data,
    ** this value can be adjusted according logs.
    */
    const int MS12_DATA_DETECT_THRESHOLD = 100;

    int ret = 0;
    size_t i = 0;
    int32_t buf_value = 0, buf_max = 0;

    if (in_data == NULL || samples <= 0) {
        AM_LOGE("%s in_data %p, samples %d", __func__, in_data, samples);
        return true;
    }

    if (format == AUDIO_FORMAT_PCM_FLOAT) {
        const float *pFloat = (const float *)in_data;
        for (i = 0; i < samples; i++) {
            buf_value = clamp32_from_float(pFloat[i]);
            if (buf_value > buf_max) {
                //ALOGD("%s  i:%u, buf_value:%lu, buf_max:%lu", __func__, i, buf_value, buf_max);
                buf_max = buf_value;
            }
        }
    } else if (format == AUDIO_FORMAT_PCM_32_BIT) {
        const int32_t *pInt32 = (const int32_t *)in_data;
        for (i = 0; i < samples; i++) {
            buf_value = pInt32[i];
            if (buf_value > buf_max) {
                buf_max = buf_value;
            }
        }
    } else if (format == AUDIO_FORMAT_PCM_16_BIT) {
        const int16_t *pInt16 = (const int16_t *)in_data;
        for (i = 0; i < samples; i++) {
            buf_value = pInt16[i];
            if (buf_value > buf_max) {
                buf_max = buf_value;
            }
        }
    } else {
        AM_LOGE("not support format %d", format);
        return false;
    }

    if (buf_max <= MS12_DATA_DETECT_THRESHOLD) {
        ret = true; //audio data is zero, return true
    } else {
        ret = false;
    }
    ALOGD("%s ret:%d, samples:%d buf_value:%d", __func__, ret, samples, buf_max);
    return ret;
}

int aml_get_nrdp_validation_version(void)
{
    char prop_val[PROPERTY_VALUE_MAX] = {0};
    int validation_version = 8;

    if (property_get("ro.vendor.nrdp.validation", prop_val, NULL) > 0) {
        // `%*[^_]` skips all non-underscore characters, and `_%d` matches the integer following the underscore.
        if (sscanf(prop_val, "%*[^_]_%d", &validation_version) != 1) {
            ALOGE("Failed to parse int from property: %s", prop_val);
        }
    }
    ALOGI("%s %d", __func__, validation_version);
    return validation_version;
}
