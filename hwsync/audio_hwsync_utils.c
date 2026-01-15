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



#define LOG_TAG "audio_hwsync_utils"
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
#include "aml_audio_spdifout.h"
#include "audio_hw_ms12.h"
#include "aml_audio_stream.h"
#include "aml_audio_output.h"
#include "audio_hwsync_wrap.h"
#include "aml_audio_ms12_sync.h"
#include "audio_mediasync_manager.h"

#define DD_MUTE_FRAME_SIZE 1536
#define EAC3_IEC61937_FRAME_SIZE 24576
#define MS12_MAT_RAW_LENGTH                 (0x0f7e)
#define MS12_MUTE_TIME_AFTER_INSERT  80

static const unsigned int muted_frame_dd[DD_MUTE_FRAME_SIZE] = {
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

const unsigned int m_mute_dd_frame[] = {
    0x5d9c770b, 0xf0432014, 0xf3010713, 0x2020dc62, 0x4842020, 0x57100404, 0xf97c3e1f, 0x9fcfe7f3, 0xf3f97c3e, 0x3e9fcfe7, 0xe7f3f97c, 0x7c3e9fcf, 0xcfe7f3f9, 0xfb7c3e9f, 0xf97c75fe, 0x9fcfe7f3,
    0xf3f97c3e, 0x3e9fcfe7, 0xe7f3f97c, 0x7c3e9fcf, 0xcfe7f3f9, 0xfb7c3e9f, 0x3e5f9dff, 0xe7f3f97c, 0x7c3e9fcf, 0xcfe7f3f9, 0xf97c3e9f, 0x9fcfe7f3, 0xf3f97c3e, 0x3e9fcfe7, 0x48149ff2, 0x2091,
    0x361e0000, 0x78bc6ddb, 0xbbbbe3f1, 0xb8, 0x0, 0x0, 0x0, 0x77770700, 0x361e8f77, 0x359f6fdb, 0xd65a6bad, 0x5a6badb5, 0x6badb5d6, 0xa0b5d65a, 0x1e000000, 0xbc6ddb36,
    0xbbe3f178, 0xb8bb, 0x0, 0x0, 0x0, 0x77070000, 0x1e8f7777, 0x9f6fdb36, 0x5a6bad35, 0xa6b5d6, 0x0, 0xb66de301, 0x1e8fc7db, 0x80bbbb3b, 0x0, 0x0,
    0x0, 0x0, 0x78777777, 0xb66de3f1, 0xd65af3f9, 0x5a6badb5, 0x6badb5d6, 0xadb5d65a, 0x5a6b, 0x6de30100, 0x8fc7dbb6, 0xbbbb3b1e, 0x80, 0x0, 0x0, 0x0,
    0x77777700, 0x6de3f178, 0x5af3f9b6, 0x6badb5d6, 0x605a, 0x1e000000, 0xbc6ddb36, 0xbbe3f178, 0xb8bb, 0x0, 0x0, 0x0, 0x77070000, 0x1e8f7777, 0x9f6fdb36, 0x5a6bad35,
    0x6badb5d6, 0xadb5d65a, 0xb5d65a6b, 0xa0, 0x6ddb361e, 0xe3f178bc, 0xb8bbbb, 0x0, 0x0, 0x0, 0x7000000, 0x8f777777, 0x6fdb361e, 0x6bad359f, 0xa6b5d65a, 0x0,
    0x6de30100, 0x8fc7dbb6, 0xbbbb3b1e, 0x80, 0x0, 0x0, 0x0, 0x77777700, 0x6de3f178, 0x5af3f9b6, 0x6badb5d6, 0xadb5d65a, 0xb5d65a6b, 0x5a6bad, 0xe3010000, 0xc7dbb66d,
    0xbb3b1e8f, 0x80bb, 0x0, 0x0, 0x0, 0x77770000, 0xe3f17877, 0xf3f9b66d, 0xadb5d65a, 0x605a6b, 0x0, 0x6ddb361e, 0xe3f178bc, 0xb8bbbb, 0x0, 0x0,
    0x0, 0x7000000, 0x8f777777, 0x6fdb361e, 0x6bad359f, 0xadb5d65a, 0xb5d65a6b, 0xd65a6bad, 0xa0b5, 0xdb361e00, 0xf178bc6d, 0xb8bbbbe3, 0x0, 0x0, 0x0, 0x0,
    0x77777707, 0xdb361e8f, 0xad359f6f, 0xb5d65a6b, 0x10200a6, 0x0, 0xdbb6f100, 0x8fc7e36d, 0xc0dddd1d, 0x0, 0x0, 0x0, 0x0, 0xbcbbbb3b, 0xdbb6f178, 0x6badf97c,
    0xadb5d65a, 0xb5d65a6b, 0xd65a6bad, 0xadb5, 0xb6f10000, 0xc7e36ddb, 0xdddd1d8f, 0xc0, 0x0, 0x0, 0x0, 0xbbbb3b00, 0xb6f178bc, 0xadf97cdb, 0xb5d65a6b, 0x4deb00ad
};

const unsigned int m_mute_ddp_frame[] = {
    0x7f01770b, 0x20e06734, 0x2004, 0x8084500, 0x404046c, 0x1010104, 0xe7630001, 0x7c3e9fcf, 0xcfe7f3f9, 0xf97c3e9f, 0x9fcfe7f3, 0xf3f97c3e, 0x3e9fcfe7, 0xe7f3f97c, 0xce7f9fcf, 0x7c3e9faf,
    0xcfe7f3f9, 0xf97c3e9f, 0x9fcfe7f3, 0xf3f97c3e, 0x3e9fcfe7, 0xe7f3f97c, 0xf37f9fcf, 0x9fcfe7ab, 0xf3f97c3e, 0x3e9fcfe7, 0xe7f3f97c, 0x7c3e9fcf, 0xcfe7f3f9, 0xf97c3e9f, 0x53dee7f3, 0xf0e9,
    0x6d3c0000, 0xf178dbb6, 0x7777c7e3, 0x70, 0x0, 0x0, 0x0, 0xeeee0e00, 0x6d3c1eef, 0x6b3edfb6, 0xadb5d65a, 0xb5d65a6b, 0xd65a6bad, 0x406badb5, 0x3c000000, 0x78dbb66d,
    0x77c7e3f1, 0x7077, 0x0, 0x0, 0x0, 0xee0e0000, 0x3c1eefee, 0x3edfb66d, 0xb5d65a6b, 0x20606bad, 0x0, 0xdbb66d3c, 0xc7e3f178, 0x707777, 0x0, 0x0,
    0x0, 0xe000000, 0x1eefeeee, 0xdfb66d3c, 0xd65a6b3e, 0x5a6badb5, 0x6badb5d6, 0xadb5d65a, 0x406b, 0xb66d3c00, 0xe3f178db, 0x707777c7, 0x0, 0x0, 0x0, 0x0,
    0xefeeee0e, 0xb66d3c1e, 0x5a6b3edf, 0x6badb5d6, 0x2060, 0x6d3c0000, 0xf178dbb6, 0x7777c7e3, 0x70, 0x0, 0x0, 0x0, 0xeeee0e00, 0x6d3c1eef, 0x6b3edfb6, 0xadb5d65a,
    0xb5d65a6b, 0xd65a6bad, 0x406badb5, 0x3c000000, 0x78dbb66d, 0x77c7e3f1, 0x7077, 0x0, 0x0, 0x0, 0xee0e0000, 0x3c1eefee, 0x3edfb66d, 0xb5d65a6b, 0x20606bad, 0x0,
    0xdbb66d3c, 0xc7e3f178, 0x707777, 0x0, 0x0, 0x0, 0xe000000, 0x1eefeeee, 0xdfb66d3c, 0xd65a6b3e, 0x5a6badb5, 0x6badb5d6, 0xadb5d65a, 0x406b, 0xb66d3c00, 0xe3f178db,
    0x707777c7, 0x0, 0x0, 0x0, 0x0, 0xefeeee0e, 0xb66d3c1e, 0x5a6b3edf, 0x6badb5d6, 0x2060, 0x6d3c0000, 0xf178dbb6, 0x7777c7e3, 0x70, 0x0, 0x0,
    0x0, 0xeeee0e00, 0x6d3c1eef, 0x6b3edfb6, 0xadb5d65a, 0xb5d65a6b, 0xd65a6bad, 0x406badb5, 0x3c000000, 0x78dbb66d, 0x77c7e3f1, 0x7077, 0x0, 0x0, 0x0, 0xee0e0000,
    0x3c1eefee, 0x3edfb66d, 0xb5d65a6b, 0x20606bad, 0x0, 0xdbb66d3c, 0xc7e3f178, 0x707777, 0x0, 0x0, 0x0, 0xe000000, 0x1eefeeee, 0xdfb66d3c, 0xd65a6b3e, 0x5a6badb5,
    0x6badb5d6, 0xadb5d65a, 0x406b, 0xb66d3c00, 0xe3f178db, 0x707777c7, 0x0, 0x0, 0x0, 0x0, 0xefeeee0e, 0xb66d3c1e, 0x5a6b3edf, 0x6badb5d6, 0x40, 0x7f227c55,
};

const char* mediasyncAudiopolicyType2Str(audio_policy type)
{
    ENUM_TYPE_TO_STR_START("MEDIASYNC_AUDIO_");
    ENUM_TYPE_TO_STR(MEDIASYNC_AUDIO_NORMAL_OUTPUT)
    ENUM_TYPE_TO_STR(MEDIASYNC_AUDIO_DROP_PCM)
    ENUM_TYPE_TO_STR(MEDIASYNC_AUDIO_INSERT)
    ENUM_TYPE_TO_STR(MEDIASYNC_AUDIO_HOLD)
    ENUM_TYPE_TO_STR(MEDIASYNC_AUDIO_MUTE)
    ENUM_TYPE_TO_STR(MEDIASYNC_AUDIO_RESAMPLE)
    ENUM_TYPE_TO_STR(MEDIASYNC_AUDIO_ADJUST_CLOCK)
    ENUM_TYPE_TO_STR_END
}

static int aml_audio_get_hwsync_flag()
{
    int debug_flag = 0;
    debug_flag = get_debug_value(AML_DEBUG_AUDIOHAL_HW_SYNC);
    return debug_flag;
}

bool audio_hwsync_audioprocess(audio_hwsync_t *p_dtvsync, int64_t apts, int64_t cur_apts,
                                                mediasync_time_unit tunit,
                                                struct mediasync_audio_policy* asyncPolicy)
{
    bool ret = false;
    if (p_dtvsync) {
        pthread_mutex_lock(&p_dtvsync->lock);
        if (p_dtvsync->sync_blocked) {
            ALOGW("CACHE_MODE should not output");
            pthread_mutex_unlock(&p_dtvsync->lock);
            return false;
        }
        ret = mediasync_wrap_AudioProcess(p_dtvsync->mediasync, apts, cur_apts, tunit, asyncPolicy);
#if 0
     if (property_get_bool("vendor.dtv.audio.debug.audiopolicy", false)) {
         asyncPolicy->audiopolicy = MEDIASYNC_AUDIO_INSERT;
         asyncPolicy->param1  = property_get_int32("vendor.dtv.audio.debug.insert", 200 * 1000);
     }
#endif
        pthread_mutex_unlock(&p_dtvsync->lock);
    }
    return ret;
}

bool audio_hwsync_insertpcm(struct audio_stream_out *stream, audio_format_t format, int time_ms)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    int insert_size = 0, ret = 0;
    void *output_buf;
    int channel_count = 2;
    int sample_rate = 48;
    int sample_bytes = audio_bytes_per_sample(format);
    insert_size =  sample_bytes * sample_rate * channel_count * time_ms;

    output_buf = aml_audio_calloc(1, insert_size);
    if (!output_buf) {
       ALOGI("[%s:%d] malloc failed" ,__FUNCTION__,__LINE__);
       return false;
    }
    if (adev->useAudioMixer) {
        ret = out_write_pcm_to_AudioMixer(stream, output_buf, insert_size, NULL);
    } else {
        audio_data_info_t data_info = { 0 };
        data_info.audio_format = get_primary_out_format(adev);
        data_info.channel_mask = audio_channel_out_mask_from_count(channel_count);
        ret = aml_audio_pcm_output((struct audio_stream_out *)aml_out, output_buf, insert_size, &data_info);
    }

    if (ret < 0) {
        ALOGI(" %s written to audioMixer error:%d", __FUNCTION__, ret);
    }

    aml_audio_free(output_buf);
    output_buf = NULL;
    return true;
}

bool audio_hwsync_spdif_insertraw(struct audio_stream_out *stream,  void **spdifout_handle, int time_ms, int is_packed) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    unsigned char *buffer = aml_audio_calloc(1,EAC3_IEC61937_FRAME_SIZE);
    if (!buffer) {
        ALOGE("aml_audio_malloc is fail");
        return false;
    }
    int t1 = 0;
    int size = 0;
    t1 = time_ms / 32;

    if (is_packed) {
        memcpy(buffer, muted_frame_dd, sizeof(muted_frame_dd));
        size = sizeof(muted_frame_dd);
        ALOGI("packet dd size = %d\n",  size);
    } else {
        memcpy(buffer, m_mute_ddp_frame, sizeof(m_mute_ddp_frame));
        size =  sizeof(m_mute_ddp_frame);
        ALOGI("non-packet ddp size = %d\n", size);
    }
    for (int i = 0; i < t1; i++)
        aml_audio_spdifout_process(*spdifout_handle, buffer, size);
    aml_audio_free(buffer);
    return  true;
}

bool audio_hwsync_spdif_insertpcm(struct audio_stream_out *stream,  void **spdifout_handle, int time_ms)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    int insert_size = 0;
    int channel_count = 2;
    int sample_rate = 48;
    audio_format_t output_format = get_primary_out_format(aml_out->dev);
    int sample_bytes = audio_bytes_per_sample(output_format);
    insert_size =  sample_bytes * sample_rate * channel_count * time_ms;
    void *frame_buffer = aml_audio_calloc(1,insert_size);
    if (!frame_buffer) {
        ALOGE("one_frame_buffer _malloc fail");
        return false;
    }

    aml_audio_spdifout_process(*spdifout_handle, frame_buffer, insert_size);

    aml_audio_free(frame_buffer);
    return true;
}

int audio_hwsync_nonms12_process_insert(struct audio_stream_out *stream,
                                    struct mediasync_audio_policy *p_policy)
{
    int insert_time_ms = 0, once_ms = 32;
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    aml_dec_t *aml_dec = aml_out->aml_dec;
    dec_data_info_t * raw_in_data = NULL;
    if (aml_dec) {
        raw_in_data  = &aml_dec->raw_in_data;
    } else {
        ALOGI("aml_dec is null, return -1\n");
        return -1;
    }
    insert_time_ms = p_policy->param1/1000;
    ALOGI("before insert :%d\n", insert_time_ms);
    do {

        if (aml_out->is_eos) {
            ALOGI("input exit, break now\n");
            break;
        }
        if (insert_time_ms < once_ms) {
           once_ms = insert_time_ms;
        }
        insert_time_ms -= once_ms;
        audio_format_t output_format = get_primary_out_format(adev);
        audio_hwsync_insertpcm(stream, output_format, once_ms);

        if (audio_is_linear_pcm(aml_dec->format) && raw_in_data->data_ch > 2) {
            audio_hwsync_spdif_insertpcm(stream, &aml_out->spdifout_handle, once_ms);
        }

        if (aml_out->optical_format != AUDIO_FORMAT_PCM_16_BIT &&
            aml_out->optical_format != AUDIO_FORMAT_PCM_32_BIT) {

            if (aml_dec->format == AUDIO_FORMAT_E_AC3 || aml_dec->format == AUDIO_FORMAT_AC3) {
                if (adev->dual_spdif_support) {
                    /*output raw ddp to hdmi*/
                    if (aml_dec->format == AUDIO_FORMAT_E_AC3 &&
                        aml_out->sink_format == AUDIO_FORMAT_E_AC3) {

                        audio_hwsync_spdif_insertraw(stream,  &aml_out->spdifout_handle,
                                                once_ms, 0);//insert non-IEC packet
                    }

                    /*output dd data to spdif*/
                    audio_hwsync_spdif_insertraw(stream,  &aml_out->spdifout2_handle,
                                            once_ms, 1);
                } else {
                    if (aml_dec->format == AUDIO_FORMAT_E_AC3 &&
                        aml_out->sink_format == AUDIO_FORMAT_E_AC3) {

                        audio_hwsync_spdif_insertraw(stream,  &aml_out->spdifout_handle,
                                                once_ms, 0);//insert non-IEC packet
                    } else {
                        audio_hwsync_spdif_insertraw(stream,  &aml_out->spdifout_handle,
                                                once_ms, 1);
                    }
                }
            }
        }
    } while (insert_time_ms > 0);

    ALOGI("after insert time\n");
    return 0;
}

int audio_hwsync_process_resample(struct audio_stream_out *stream)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct hwsync_audio_policy *p_policy = &aml_out->hwsync->apolicy;

    if (!audio_is_linear_pcm(adev->sink_format) &&
        !audio_is_linear_pcm(adev->optical_format) &&
        is_dolby_ddp_support_compression_format(aml_out->hal_internal_format)) {
        ALOGW("sink_format %0x optical_format %0x  non ms12 raw output do not support raw speed output !!!",adev->sink_format,adev->optical_format);
        return 0;
    }

    float speed = 0.0f;
    int ret = -1;
    if (p_policy->param2 != 0)
        speed = ((float)(p_policy->param1)) / p_policy->param2;
    else
        ALOGI("Warning speed error\n");

    ALOGI("new speed=%f,  output_speed=%f\n", speed, aml_out->output_speed);

    if (speed != 1.0f) {

        if (speed != aml_out->output_speed) {
            ALOGE("aml_audio_set_output_speed set speed :%f --> %f.\n",
                aml_out->output_speed, speed);
        }
    }

    aml_out->output_speed = speed;

    return 0;
}

int  audio_hwsync_nonms12_get_policy(struct audio_stream_out *stream, int duration)
{
    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    audio_hwsync_t *dtvsync = aml_out->hwsync;
    aml_audio_buffer_info_t *pBuffer = aml_out->audio_buffer;
    aml_audio_buffer_t *outPcmBuffer = pBuffer->outBuffer[AUDIO_BUFFER_OUT_PCM];
    dec_data_info_t * dec_pcm_data;
    float speed = 0.0f;
    bool ret = true;
    struct mediasync_audio_policy m_audiopolicy;
    memset(&m_audiopolicy, 0, sizeof(m_audiopolicy));

    if (dtvsync->duration == 0 ||
        (duration > 0 && duration < dtvsync->duration)) {

        ALOGI("set duration from: %d to:%d \n", dtvsync->duration, duration);
        dtvsync->duration = duration;
    }
    do {
        //m_audiopolicy.param1 = patch->dtv_default_i2s_clock;
        //m_audiopolicy.param2 = dtv_get_i2s_output_clock(patch);
        ret = audio_hwsync_audioprocess(dtvsync, outPcmBuffer->apts,
                                dtvsync->cur_outapts,
                                MEDIASYNC_UNIT_PTS, &m_audiopolicy);
        if (!ret) {
            ALOGE("audio_hwsync_audioprocess fail.");
            return ret;;
        }

        if (m_audiopolicy.audiopolicy != MEDIASYNC_AUDIO_NORMAL_OUTPUT)
            ALOGI("do get m_audiopolicy=%d=%s, param1=%u, param2=%u, out_pts=0x%" PRIx64 ",cur=0x%" PRIx64 ",exit=%d\n",
                m_audiopolicy.audiopolicy, mediasyncAudiopolicyType2Str(m_audiopolicy.audiopolicy),
                m_audiopolicy.param1, m_audiopolicy.param2,
                outPcmBuffer->apts, dtvsync->cur_outapts,
                aml_out->is_eos);

        if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_HOLD) {
            if (m_audiopolicy.param1 != -1) {
                int32_t  usleepTime = m_audiopolicy.param1;
                while (!aml_out->is_eos) {
                    if (usleepTime > 15000) {
                        usleep(15000);
                        usleepTime = usleepTime - 15000;
                    } else {
                        usleep(usleepTime);
                        break;
                    }
                }
            } else {
                usleep(15000);
            }
        }

        if (aml_out->is_eos) {
            m_audiopolicy.audiopolicy = MEDIASYNC_AUDIO_DROP_PCM;
            ALOGI("output exit, break now\n");
            break;
        }

    } while (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_HOLD);

    dtvsync->apolicy.audiopolicy= (hwsync_policy)m_audiopolicy.audiopolicy;
    dtvsync->apolicy.param1 = m_audiopolicy.param1;
    dtvsync->apolicy.param2 = m_audiopolicy.param2;
    if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_DROP_PCM) {
        dtvsync->cur_outapts = outPcmBuffer->apts;
        return 0;
    } else if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_INSERT) {
        audio_hwsync_nonms12_process_insert(stream,  &m_audiopolicy);
    } else if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_ADJUST_CLOCK) {
        ALOGD("there no longer respond to CLK adjust strategy");
        //aml_dtvsync_adjustclock(stream, &m_audiopolicy);
        //enable_dtv_underrun_mute(adev, false);
    } else if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_RESAMPLE) {
        audio_hwsync_process_resample(stream);
    } else if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_MUTE) {
        //enable_dtv_underrun_mute(adev, true);
    } else if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_NORMAL_OUTPUT) {
        //enable_dtv_underrun_mute(adev, false);
    }

    return 0;
}

int audio_hwsync_set_first_pts(audio_hwsync_t *p_hwsync, uint64_t pts)
{
    ALOGI("%s", __func__);
    char tempbuf[128];
    int vframe_ready_cnt = 0;
    int delay_count = 0;

    if (p_hwsync == NULL) {
        return -1;
    }

    p_hwsync->first_apts_flag = true;
    p_hwsync->first_apts = pts;

    if (aml_hwsync_wrap_set_start_pts64(p_hwsync, pts) < 0)
        return -EINVAL;
    p_hwsync->sync_status = SYNC_STATUS_RUNNING;
    return 0;
}

int aml_do_hwsync_action(void *stream, const void *abuffer)
{
    aml_audio_buffer_t *audioBuffer = (aml_audio_buffer_t *)abuffer;
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    struct amlAudioMixer *audio_mixer = adev->mixerData;
    audio_hwsync_t *hw_sync = aml_out->hwsync;
    uint64_t  cur_pts = ULLONG_MAX;
    bool amaster_mode = true;
    uint64_t apts64 = 0, apts = 0;
    int debug_enable = get_debug_value(AML_DEBUG_AUDIOHAL_HW_SYNC);
    int inport_latency_ms = 0, alsa_latency_ms = 0;
    int tuning_latency_ms = 0;
    int video_delay_ms = 0;
    int speed_latency_ms = 0;
    int total_latency_pts = 0;
    bool is_valid_pts = true;
    bool alsa_running_status = true;
    bool is_dts = is_dts_stream(aml_out);
    uint64_t cur_real_pts = 0; // just for speed avsync
    struct timespec current_timestamp;
    aml_stream_speed_info_t *speed_info = &aml_out->speed_info;
    aml_audio_speed_post_delay_t *p_post_delay = &speed_info->post_delay;
    int post_delay_ms = 0;
    int mixer_delay_ms = 0;

    if (audioBuffer) {
        cur_pts = audioBuffer->apts;
    }

    //inport + alsa + tuning + video  latency
    if (eDolbyMS12Lib == adev->dolby_lib_type_last) {
        alsa_latency_ms = out_get_alsa_latency_frames(stream)* 1000 / aml_out->config.rate;
    } else {
        inport_latency_ms = mixer_get_inport_latency_frames(audio_mixer, aml_out->inputPortID) * 1000 / aml_out->config.rate;
        alsa_latency_ms = mixer_get_outport_latency_frames(audio_mixer) * 1000 / aml_out->config.rate;
        mixer_delay_ms = pcm_mixer_get_delay(&audio_mixer->stereo_mixer)/48;
    }
    tuning_latency_ms = aml_audio_get_nonms12_tunnel_latency(stream, adev->sink_format)/48;
    video_delay_ms = get_media_video_delay(&adev->alsa_mixer);
    post_delay_ms = inport_latency_ms + alsa_latency_ms + mixer_delay_ms;

    if (speed_info->speed_handle) {
        int post_delay_frame = post_delay_ms * 48;
        speed_latency_ms = speed_info->last_latency_frame / 48;
        if (speed_latency_ms < 0) {
            speed_latency_ms = 0;
        }
        aml_audio_speed_update_post_delay(&speed_info->post_delay, speed_info->speed, post_delay_frame);
        post_delay_frame = aml_audio_speed_calculate_post_delay(&speed_info->post_delay, post_delay_frame);
        post_delay_ms = post_delay_frame / 48;
    }
    total_latency_pts = (speed_latency_ms + post_delay_ms + tuning_latency_ms - video_delay_ms) * 90;
    if (cur_pts >= abs(total_latency_pts)) {
        apts = cur_pts - total_latency_pts;
        is_valid_pts = true;
    } else {
        apts = 0;
        is_valid_pts = false;
    }
    apts64 = apts & ULLONG_MAX;
    /*if the pts is zero, to avoid video pcr not set issue, we just set it as 1ms*/
    if (apts64 == 0) {
        apts64 = 1 * 90;
    }
    if (debug_enable) {
        AM_LOGI("total latency:%d ms  inport_latency_ms:%d alsa_latency_ms:%d post_delay_ms %d video delay:%d speed_latency_ms:%d tuning latency_ms:%d; input apts 0x%"
            PRIx64 "(%" PRIu64 "ms); adjusted apts64 0x%" PRIx64 "(%" PRIu64 "ms)\n",
            total_latency_pts / 90, inport_latency_ms, alsa_latency_ms, post_delay_ms, video_delay_ms, speed_latency_ms, tuning_latency_ms, cur_pts, cur_pts/90, apts64, apts64/90);
    }

    aml_audio_hwsync_update_threshold(hw_sync);
    if (hw_sync->wait_video_done == false) {
        aml_out->is_waiting_video = true;
        aml_hwsync_wait_video_start(hw_sync);
        aml_hwsync_wait_video_drop(hw_sync, apts64);
        aml_out->is_waiting_video = false;
        hw_sync->wait_video_done = true;
        aml_out->trace_last_write_time_ms = 0;
    } else {
        aml_hwsync_wrap_is_amaster(hw_sync, &amaster_mode);
        if (!amaster_mode) {
            aml_out->restore_vmaster = true;
            aml_hwsync_wrap_set_amaster(hw_sync, true);
        }
    }

    if (hw_sync->first_apts_flag == false) {
        if (audio_is_linear_pcm(adev->sink_format)) {
            alsa_running_status = aml_out->alsa_running_status;
        } else if (aml_out->spdifout_handle){
            alsa_running_status = aml_audio_spdifout_get_status(aml_out->spdifout_handle);
        }
        if (alsa_running_status == false) {
            AM_LOGI("alsa is not stable, skip this packet !");
            return 0;
        }
        if (p_post_delay->transitioning || !is_float_equal(p_post_delay->next_speed, speed_info->speed)) {
            AM_LOGI("speed is transitioning, skip this packet !");
            return 0;
        }
    }

    if (is_valid_pts) {
        uint64_t pcr = 0;
        int pcr_pts_gap = 0;
        if (hw_sync->first_apts_flag == false) {
            audio_hwsync_set_first_pts(aml_out->hwsync, apts64);
            aml_hwsync_wrap_reset_pcrscr_speed(aml_out->hwsync, apts64, speed_info->speed, true);
        }

        aml_hwsync_wrap_get_pts(aml_out->hwsync, &pcr);
        pcr_pts_gap = ((int)(apts64 - pcr)) / 90;
        if (speed_info->speed_handle) {
            aml_audio_speed_add_apts_gap(&speed_info->sync_apts_gap, pcr_pts_gap);
        }

        if (aml_out->streamType == STREAM_PCM_HWSYNC &&
            abs(pcr_pts_gap) > (APTS_DISCONTINUE_THRESHOLD_MIN_70MS) &&
            abs(pcr_pts_gap) < APTS_DISCONTINUE_THRESHOLD_MIN_3S &&
            apts64 > pcr &&
            pcr != 0) {
            // this code is for CTS cases about pcm tunnel mode stream.
            aml_out->is_insert_zero_data = true;
            aml_out->insert_zero_data_ms = pcr_pts_gap;
        } else {
            float speed_select = speed_info->speed;
            bool force_update = false;

            if (p_post_delay->transitioning || !is_float_equal(p_post_delay->next_speed, speed_info->speed)) {
                speed_select = p_post_delay->last_speed;
            } else if (speed_info->hwsync_force_update) {
                if (hw_sync->last_output_pts && hw_sync->last_output_pts != ULLONG_MAX) {
                    // Make sure : different speed has different apts value.
                    uint64_t mini_apts64 = hw_sync->last_output_pts + 90;
                    if (apts64 < mini_apts64) {
                        AM_LOGI("apts64 change %" PRIu64 " to %" PRIu64 "", apts64, mini_apts64);
                        apts64 = mini_apts64;
                    }
                }
                force_update = true;
                speed_info->hwsync_force_update = false;
            }
            aml_hwsync_wrap_reset_pcrscr_speed(aml_out->hwsync, apts64, speed_select, force_update);
            aml_out->is_insert_zero_data = false;
        }
        clock_gettime(CLOCK_MONOTONIC, &current_timestamp);
        hw_sync->last_output_pts = apts64;
        hw_sync->last_timestamp  = current_timestamp;

        {
            int64_t time_diff = calc_time_interval_us(&aml_out->last_avsync_timestamp, &current_timestamp);
            if (debug_enable || time_diff >= (TIME_DIFF_THRESHOLD * USEC_PER_SEC)) {
                AM_LOGI("[stream_id:%p, %s]tunnel status:%d hwsync:%p mediasync:%p hwsync_id:%d 0x%x"
                    " start_pts[%"PRIu64"]ms, current_pts[%"PRIu64"]ms current_pcr[%"PRIu64"]ms diff[%d]ms",
                    aml_out,
                    aml_out->nickname,
                    aml_out->stream_status,
                    aml_out->hwsync,
                    aml_out->hwsync->mediasync,
                    aml_out->hwsync->hwsync_id,aml_out->hwsync->hwsync_id,
                    aml_out->hwsync->first_apts / 90,
                    apts64 / 90,
                    pcr / 90,
                    pcr_pts_gap);
                aml_out->last_avsync_timestamp = current_timestamp;
            }
        }
    } else {
        AM_LOGI("%s aml_out:%p  write_count:%d,  drop this pts (is_valid_pts:%d), input apts 0x%" PRIx64 "(%" PRIu64 "ms) ", __func__,
            aml_out, aml_out->write_count, is_valid_pts, cur_pts, cur_pts/90);
    }

    return 0;
}

int audio_hwsync_non_ms12_process(struct audio_stream_out *stream,const void *abuffer) {
    struct aml_stream_out *aml_out = (struct aml_stream_out *)stream;
    struct aml_audio_device *adev = aml_out->dev;
    int process_result = 0;
    audio_hwsync_t *hwsync = aml_out->hwsync;
    aml_audio_buffer_t *outPcmBuffer = (aml_audio_buffer_t *)abuffer;
    int duration = 0;
    bool is_show_tuning_info = aml_out->audio_dbg_trigger & TUNE_AVSYNC_FILTER;

    if (!is_dtv_stream_out(stream)) {
        return aml_do_hwsync_action(stream, abuffer);
    }

    if (outPcmBuffer->bufFormat.channelCount != 0)
        duration =  outPcmBuffer->data_offset / (outPcmBuffer->bufFormat.channelCount * outPcmBuffer->bufFormat.sampleRate / 1000);

    if (get_debug_value(AML_DEBUG_AUDIOHAL_AUT)) {
       ALOGI("pes_pts: %" PRIx64 ", frame_pts: %" PRIx64 ", pcm[len:%d, pcm_dur:%dms, total_dur:%dms].",\
           outPcmBuffer->apts + 90 * duration, outPcmBuffer->apts, outPcmBuffer->size,\
           duration,\
           outPcmBuffer->data_offset /(outPcmBuffer->bufFormat.channelCount * outPcmBuffer->bufFormat.sampleRate / 1000));
    }

    if (hwsync) {
        int alsa_latency = 90 *(out_get_alsa_latency_frames(stream)  * 1000) / aml_out->config.rate;
        int ddp_tuning_latency = 90 * aml_audio_dtv_get_nonms12_latency(stream, is_show_tuning_info) / 48;
        hwsync->cur_outapts = outPcmBuffer->apts + 90 * duration - alsa_latency + ddp_tuning_latency;
        outPcmBuffer->data_offset += outPcmBuffer->size;
        if (get_debug_value(AML_DEBUG_AUDIOHAL_AUT)) {
            ALOGI("frame_pts:%" PRIx64 ", output_pts:%" PRIx64 ", latency:%" PRId64 " ms.",\
                outPcmBuffer->apts, hwsync->cur_outapts,\
                (outPcmBuffer->apts - hwsync->cur_outapts) / 90);
        }
    }

    //sync process here
    if (aml_out->dtvsync_enable) {
        process_result = audio_hwsync_nonms12_get_policy(stream, duration);
    }
    return process_result;
}

void audio_hwsync_ms12_get_policy(struct audio_stream_out *stream)
{

    struct aml_stream_out *aml_out = (struct aml_stream_out *) stream;
    struct aml_audio_device *adev = aml_out->dev;
    audio_hwsync_t *dtvsync = aml_out->hwsync;
    aml_audio_buffer_info_t *pBuffer = (aml_audio_buffer_info_t *)aml_out->audio_buffer;
    aml_audio_buffer_t *audioBuffer = pBuffer->inBuffer;
    struct mediasync_audio_policy m_audiopolicy;
    bool ret = true;

    if (dtvsync == NULL) {
        return;
    }
    memset(&m_audiopolicy, 0, sizeof(m_audiopolicy));
    do {
        //m_audiopolicy.param1 = patch->dtv_default_i2s_clock;
        //m_audiopolicy.param2 = dtv_get_i2s_output_clock(patch);
        if ((int64_t)audioBuffer->apts >= 0) {
            ret = audio_hwsync_audioprocess(dtvsync, audioBuffer->apts,
                                    dtvsync->cur_outapts,
                                    MEDIASYNC_UNIT_PTS, &m_audiopolicy);
        } else {

            ret = audio_hwsync_audioprocess(dtvsync, dtvsync->last_package_pts,
                                    dtvsync->cur_outapts,
                                    MEDIASYNC_UNIT_PTS, &m_audiopolicy);
        }

        if (!ret) {
            ALOGE("audio_hwsync_audioprocess fail.");
            return;
        }

        if (m_audiopolicy.audiopolicy != MEDIASYNC_AUDIO_NORMAL_OUTPUT)
            ALOGI("do get m_audiopolicy=%d=%s, param1=%u, param2=%u, out_pts=0x%" PRIx64 ",cur=0x%" PRIx64 "\n",
                m_audiopolicy.audiopolicy, mediasyncAudiopolicyType2Str(m_audiopolicy.audiopolicy),
                m_audiopolicy.param1, m_audiopolicy.param2, audioBuffer->apts, dtvsync->cur_outapts);

        if (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_HOLD) {
            if (m_audiopolicy.param1 != -1) {
                int32_t  usleepTime = m_audiopolicy.param1;
                while (!aml_out->is_eos) {
                    if (usleepTime > 15000) {
                        usleep(15000);
                        usleepTime = usleepTime - 15000;
                    } else {
                        usleep(usleepTime);
                        break;
                    }
                }
            } else {
                usleep(15000);
            }
        }

        if (aml_out->is_eos || adev->ms12_to_be_cleanup) {
            ALOGI("output exit, break now\n");
            m_audiopolicy.audiopolicy = MEDIASYNC_AUDIO_DROP_PCM;
            break;
        }

    } while (m_audiopolicy.audiopolicy == MEDIASYNC_AUDIO_HOLD);
    dtvsync->apolicy.audiopolicy= (hwsync_policy)m_audiopolicy.audiopolicy;
    dtvsync->apolicy.param1 = m_audiopolicy.param1;
    dtvsync->apolicy.param2 = m_audiopolicy.param2;

}

void *aml_mediasync_prepare(int hw_sync_id, bool *binder_return)
{
    void *mediasync_handle = NULL;
    int ret = 0;
     mediasync_handle = aml_lookup_mediasync_handle(hw_sync_id);
     if (!mediasync_handle) {
        mediasync_handle = aml_hwsync_wrap_mediasync_create();
        if (mediasync_handle) {
            aml_add_mediasync_info(mediasync_handle, hw_sync_id);
        } else {
            AM_LOGE(" mediasync_handle is NULL, hw_sync_id:%d", hw_sync_id);
        }
    }
    aml_add_mediasync_ref_count(hw_sync_id);
    *binder_return = aml_hwsync_wrap_set_id(mediasync_handle, (uint32_t)hw_sync_id);
    return mediasync_handle;
}

void aml_mediasync_cleanup(void *mediasync)
{
    int ref_count = aml_remove_mediasync_info(mediasync);
    if (ref_count <= 0) {
        aml_hwsync_wrap_mediasync_destroy(mediasync);//this interface is also release mediasync
    }
}

int output_stream_hwsync_prepare(struct aml_stream_out *out, int hw_sync_id)
{
    struct aml_audio_device *adev = out->dev;
    int ret_val = 0;
    audio_hwsync_t *hw_sync = NULL;

    if (hw_sync_id < 0) {
        AM_LOGE("hw_sync_id:%d is a illegal value, so exit directly.", hw_sync_id);
        ret_val = -1;
        goto err;
    }

    //prepare hwsync resource.
    if (out->flags & AUDIO_OUTPUT_FLAG_HW_AV_SYNC && out->hw_sync_mode == false) {
        bool ret_set_id = false;
        pthread_mutex_lock(&out->lock);
        if (!out->hwsync) {
            hw_sync = aml_audio_hwsync_create();
            if (!hw_sync) {
                pthread_mutex_unlock(&out->lock);
                ALOGE("%s,malloc hwsync failed", __func__);
                ret_val = -ENOMEM;
                goto err;
            }
            hw_sync->aout = out;
            hw_sync->use_mediasync = true;
            hw_sync->hwsync_id = hw_sync_id;
            pthread_mutex_unlock(&out->lock);

            ALOGI("[%s] hw_sync_id:%d\n", __FUNCTION__, hw_sync_id);
            hw_sync->mediasync = aml_mediasync_prepare(hw_sync_id, &ret_set_id);
            if (!hw_sync->mediasync) {
                AM_LOGE(" pMediaSyncHandle is NULL, hw_sync_id:%d", hw_sync_id);
                ret_val = -1;
                goto err;
            }
			out->hwsync = hw_sync;
        } else {
           ret_set_id = true;
           ALOGI("%s out->hwsync %p",__FUNCTION__,out->hwsync);
        }

        bool sync_enable = ret_set_id ? true : false;
        ALOGI("stream:(%p) set hw_sync_id:%d (0x%x), %s hw_sync and the mode is %s\n",
               out, hw_sync_id, hw_sync_id, sync_enable ? "enable" : "disable", "mediasync");
        out->hw_sync_mode = sync_enable;

        if (adev->ms12_out != NULL && adev->ms12_out->hwsync) {
            adev->ms12_out->hw_sync_mode = out->hw_sync_mode;
            ALOGI("set ms12_out:%p hw_sync_mode %d",adev->ms12_out, adev->ms12_out->hw_sync_mode);
        }

        if (out->is_netflix_src_stream && audio_is_linear_pcm(out->hal_internal_format)) {
            int align_bytes = 256 * out->hal_frame_size;   // align 256 frames
            aml_audio_hwsync_set_partial_output(out->hwsync, true, align_bytes);
            out->hwsync_parser_partial_enable = true;
            out->hwsync_parser_partial_align_bytes = align_bytes;
        }
        pthread_mutex_lock (&out->lock);
        out->frame_write_sum = 0;
        out->last_frames_position = 0;
        pthread_mutex_unlock (&out->lock);
        ALOGI ("[%s]  hwsync done\n", __FUNCTION__);
    } else {
        AM_LOGW("out->hw_sync_mode:%d, hw_sync_id:%d", out->hw_sync_mode, hw_sync_id);
    }

err:
    return ret_val;
}

/*
@offset :ms12 real costed offset
@p_adjust_ms: a/v adjust ms.if return a minus,means
 audio slow,need skip,need slow.return a plus value,means audio quick,need insert zero.
*/
int audio_hwsync_audio_process(audio_hwsync_t *p_hwsync, uint64_t apts, int *p_adjust_ms, struct aml_stream_out *src_stream)
{
    int ret = 0;
    *p_adjust_ms = 0;
    uint64_t pcr = 0;
    uint gap = 0;
    int gap_ms = 0;
    int debug_enable = 0;
    char tempbuf[32] = {0};
    struct aml_audio_device *adev = NULL;
    int latency_frames = 0;
    struct audio_stream_out *stream = NULL;
    struct dolby_ms12_dec_desc *ms12_dec = NULL;
    int latency_pts = 0;

    // add protection to avoid NULL pointer.
    if (p_hwsync == NULL) {
        ALOGE("%s,p_hwsync == NULL", __func__);
        return 0;
    }
    struct aml_stream_out  *out = p_hwsync->aout;
    struct timespec ts;
    int pcr_pts_gap = 0;
    bool amaster_mode = true;
    aml_stream_speed_info_t *speed_info = NULL;
    aml_audio_speed_post_delay_t *p_post_delay = NULL;

    ALOGV("%s,================", __func__);

    if (p_hwsync->aout == NULL) {
        ALOGE("%s,p_hwsync->aout == NULL", __func__);
        return 0;
    } else {
        adev = p_hwsync->aout->dev;
        ms12_dec = out->ms12_dec_handle;
        if (adev == NULL) {
            ALOGE("%s,adev == NULL", __func__);
            return 0;
        } else {
            debug_enable = aml_audio_get_hwsync_flag();
            mediasync_wrap_set_debug(debug_enable);
        }
    }

    aml_audio_hwsync_update_threshold(p_hwsync);

    if (ret) {
        ALOGE("%s lookup failed", __func__);
        return 0;
    }

    /*get MS12 pipe line delay + alsa delay*/
    stream = (struct audio_stream_out *)p_hwsync->aout;
    if (!stream) {
        ALOGE("%s,stream == NULL", __func__);
        return 0;
    }
    if (adev && (eDolbyMS12Lib == adev->dolby_lib_type)) {
        latency_frames = aml_audio_get_ms12_tunnel_latency(stream);
    } else {
        latency_frames = (int32_t)out_get_latency_frames(stream);
    }
    latency_pts = latency_frames / 48 * 90;
    speed_info = &out->speed_info;
    p_post_delay = &speed_info->post_delay;

    if (p_hwsync->use_mediasync) {
        uint64_t apts64 = 0;
        bool speed_transitioning = false;
        if (p_post_delay->transitioning || !is_float_equal(p_post_delay->next_speed, speed_info->speed)) {
            speed_transitioning = true;
        }
        if (p_hwsync->first_apts_flag == false && (apts >= abs(latency_pts) || latency_pts <= 0) && !speed_transitioning) {
            ALOGI("%s apts =%" PRIx64 "", __func__, apts);
            ALOGI("%s apts = 0x%" PRIx64 " (%" PRIu64 " ms) latency=0x%x (%d ms)", __func__, apts, apts / 90, latency_pts, latency_pts/90);
            ALOGI("%s aml_audio_hwsync_set_first_pts = 0x%" PRIx64 " (%" PRIu64 " ms)", __func__, apts - latency_pts, (apts - latency_pts)/90);
            apts64 = apts - latency_pts;
            /*if the pts is zero, to avoid video pcr not set issue, we just set it as 1ms*/
            if ((apts64 / 90) == 0) {
                apts64 = 1 * 90;
            }
            audio_hwsync_set_first_pts(out->hwsync, apts64);
            /*the wait function sometime causes too much time which causes audio break*/
            //aml_hwsync_wait_video_drop(out->hwsync, apts32);
            aml_hwsync_wrap_reset_pcrscr_speed(out->hwsync, apts64, speed_info->speed, true);
        } else  if (p_hwsync->first_apts_flag) {
            if (apts >= abs(latency_pts) || latency_pts <= 0) {
                //apts -= latency_pts;
                apts64 = apts - latency_pts;
            } else {
                ALOGE("wrong PTS =0x%" PRIx64 " delay pts=%d",apts, latency_pts);
                return 0;
            }
            /*if the pts is zero, to avoid video pcr not set issue, we just set it as 1ms*/
            if (apts64 == 0) {
                apts64 = 1 * 90;
            }

            clock_gettime(CLOCK_REALTIME, &ts);
            ret = aml_hwsync_wrap_get_pts(out->hwsync, &pcr);
            pcr_pts_gap = ((int)(apts64 - pcr)) / 90;
            gap = pcr_pts_gap * 90;
            /*resume from pause status, we can sync it exactly*/
            if (ms12_dec && ms12_dec->need_resync) {
                ms12_dec->need_resync = false;
                audio_hwsync_set_first_pts(out->hwsync, apts64);
                ALOGI("%s resync pcr_pts_gap %d ms\n", __func__, pcr_pts_gap);
            }

            if (adev && adev->continuous_audio_mode && (out->write_status == false)) {
                // ms12 continuous mode, stream just resume and not ready for write
                //ALOGI("%s : continuous mode, waiting stream[%p] write_status to be true", __func__, out);
            } else {
                float speed_select = speed_info->speed;
                bool force_update = false;

                if (p_post_delay->transitioning || !is_float_equal(p_post_delay->next_speed, speed_info->speed)) {
                    speed_select = p_post_delay->last_speed;
                } else if (speed_info->hwsync_force_update) {
                    if (out->hwsync->last_output_pts && out->hwsync->last_output_pts != ULLONG_MAX) {
                        // Make sure : different speed has different apts value.
                        uint64_t mini_apts64 = out->hwsync->last_output_pts + 90;
                        if (apts64 < mini_apts64) {
                            AM_LOGI("apts64 change %" PRIu64 " to %" PRIu64 "", apts64, mini_apts64);
                            apts64 = mini_apts64;
                        }
                    }
                    force_update = true;
                    speed_info->hwsync_force_update = false;
                    pcr = apts64;
                    pcr_pts_gap = gap = 0;
                }
                aml_hwsync_wrap_reset_pcrscr_speed(out->hwsync, apts64, speed_select, force_update);
            }

            {
                int pts_gap = ((int)apts64 - (int)out->hwsync->last_output_pts)/ 90;
                int time_gap = (int)calc_time_interval_us(&out->hwsync->last_timestamp, &ts) / 1000;

                if (debug_enable || abs(pcr_pts_gap) > 20) {
                    ALOGI("%s apts =%#" PRIx64 " %" PRIu64 " ms", __func__, apts, apts/90);
                    ALOGI("%s pcr =%" PRIu64 " ms pts =0x%" PRIx64 " %" PRIu64 " ms gap =%d ms", __func__, pcr / 90, apts64, apts64/90, pcr_pts_gap);
                    ALOGI("latency_frames =%d ms=%d", latency_frames, latency_frames / 48);
                    ALOGI("pts last =0x%" PRIx64 " now =0x%" PRIx64 " diff =%d ms time diff =%d ms jitter =%d ms",
                        out->hwsync->last_output_pts, apts64, pts_gap, time_gap, pts_gap - time_gap);
                }
            }
            out->hwsync->last_output_pts = apts64;
            out->hwsync->last_timestamp  = ts;

            aml_hwsync_wrap_is_amaster(out->hwsync, &amaster_mode);
            if (!amaster_mode) {
                ALOGE("%s not amaster mode", __func__);
                out->hwsync->first_apts_flag = false;
                return 0;
            }

            if (!adev->is_netflix &&
                abs(pcr_pts_gap) > (APTS_DISCONTINUE_THRESHOLD_MIN_70MS) &&
                abs(pcr_pts_gap) < APTS_DISCONTINUE_THRESHOLD_MIN_3S &&
                apts64 > pcr &&
                pcr != 0) {
                int insert_size = 0;
                insert_size = pcr_pts_gap * 48 * 4;
                ALOGI("%s(), pcrscr %" PRIu64 " ms adjusted_apts %" PRIu64 " ms", __func__, pcr/90, apts64/90);
                ALOGI("audio gap: pcr < apts %d ms, need insert data %d\n", pcr_pts_gap, insert_size);
                *p_adjust_ms = pcr_pts_gap;
                out->is_insert_zero_data = true;
            } else {
                if (out->is_insert_zero_data) {
                    struct timespec current_timestamp;
                    clock_gettime(CLOCK_MONOTONIC, &current_timestamp);
                    int64_t diffms = calc_time_interval_us(&out->pre_insert_zero_timestamp, &current_timestamp);
                    if (diffms > out->insert_zero_data_ms * 1000LL) {
                        out->is_insert_zero_data = false;
                        AM_LOGD("out->is_insert_zero_data,out->insert_zero_data_ms %d diffms :%" PRId64 ",",out->insert_zero_data_ms,diffms);
                    }
                }
            }
        } else {
            ALOGI("%s not ready  apts =%" PRIx64 ", latency_frames =%d, speed_transitioning =%d", __func__,
                  apts, latency_frames, speed_transitioning);
        }

        // ALOGI("%s : apts 0x%llx, apts64 0x%llx, pcr 0x%llx, latency_pts 0x%x", __func__, apts, apts64, pcr, latency_pts);
        aml_avsync_sampler_out_set_tunel(src_stream, apts, apts64, pcr, &ts);
    } else {
        //do nothing
        //it don't have tsync mode after u-amlogic branch.
    }
    return ret;
}

int output_stream_hwsync_cleanup(struct aml_stream_out *out)
{
    struct aml_audio_device *adev = out->dev;
    if (out->hwsync) {
        if (out->hwsync->mediasync) {
            aml_mediasync_cleanup(out->hwsync->mediasync);
        }
        aml_audio_hwsync_destroy(out->hwsync);
        out->hwsync = NULL;
    }
    return 0;
}


