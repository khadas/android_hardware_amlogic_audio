/*
 * Copyright (C) 2026 Amlogic Corporation.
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

/**
 * bench_surround_decoder.c
 *
 * Adaptive micro-benchmark for surround decoder hot paths.
 * Style aligned with 0722_Grok_surround_decoder/bench_surround_decoder.c,
 * adapted to the current public API.
 *
 * Scenarios:
 *   passthrough   5.1 → 5.1     (float interleaved)
 *   bs775_downmix 7.1.4 → stereo
 *   plii_upmix    stereo → 5.1
 *   max_folddown  7.1.4 → mono
 *   s16           5.1 → stereo  (PCM16 interleaved)
 *   s32           5.1 → stereo  (PCM32 interleaved, HAL path)
 *   planar        7.1.4 → 5.1   (float planar)
 *   planar_s32    7.1.4 → 5.1   (PCM32 planar)
 *
 * Output: ns/frame and realtime× at 48 kHz.
 *
 * Build: make bench && ./bench_surround_decoder
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#  define _POSIX_C_SOURCE 200112L
#endif

#include "surround_decoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#else
#  include <time.h>
#endif

#define SAMPLE_RATE_HZ  48000.0
#define BLOCK_FRAMES    256
#define TARGET_SECONDS  0.40
#define MIN_ITERS       64
#define MAX_ITERS       (1 << 24)
#define WARMUP_ITERS    8

typedef enum {
    BENCH_PACK_INTERLEAVED = 0,
    BENCH_PACK_PLANAR
} BenchPacking;

typedef struct BenchCase {
    const char       *name;
    SDEC_Layout       in_layout;
    SDEC_Layout       out_layout;
    SDEC_SampleFormat fmt;
    BenchPacking      packing;
} BenchCase;

static double now_sec(void)
{
#if defined(_WIN32)
    static LARGE_INTEGER freq;
    static int init;
    LARGE_INTEGER counter;

    if (!init) {
        QueryPerformanceFrequency(&freq);
        init = 1;
    }
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

static const char *layout_name(SDEC_Layout layout)
{
    switch (layout) {
    case SDEC_LAYOUT_MONO:   return "mono";
    case SDEC_LAYOUT_STEREO: return "stereo";
    case SDEC_LAYOUT_51:     return "5.1";
    case SDEC_LAYOUT_71:     return "7.1";
    case SDEC_LAYOUT_512:    return "5.1.2";
    case SDEC_LAYOUT_514:    return "5.1.4";
    case SDEC_LAYOUT_712:    return "7.1.2";
    case SDEC_LAYOUT_714:    return "7.1.4";
    default:                 return "?";
    }
}

static const char *fmt_name(SDEC_SampleFormat fmt)
{
    switch (fmt) {
    case SDEC_FORMAT_PCM_S16: return "s16";
    case SDEC_FORMAT_PCM_S32: return "s32";
    case SDEC_FORMAT_PCM_F32: return "f32";
    default:                  return "?";
    }
}

static size_t sample_bytes(SDEC_SampleFormat fmt)
{
    switch (fmt) {
    case SDEC_FORMAT_PCM_S16: return sizeof(int16_t);
    case SDEC_FORMAT_PCM_S32: return sizeof(int32_t);
    case SDEC_FORMAT_PCM_F32:
    default:                  return sizeof(float);
    }
}

static void fill_f32(float *buf, size_t n, float seed)
{
    size_t i;
    float x = seed;

    for (i = 0; i < n; ++i) {
        x = x * 1.000013f + 0.001f;
        if (x > 0.9f)
            x -= 1.7f;
        buf[i] = x * 0.1f;
    }
}

static void fill_s16(int16_t *buf, size_t n, int seed)
{
    size_t i;
    int x = seed;

    for (i = 0; i < n; ++i) {
        x = (x * 1103515245 + 12345) & 0x7fffffff;
        buf[i] = (int16_t)((x % 20001) - 10000);
    }
}

static void fill_s32(int32_t *buf, size_t n, int seed)
{
    size_t i;
    int x = seed;

    for (i = 0; i < n; ++i) {
        x = (x * 1103515245 + 12345) & 0x7fffffff;
        buf[i] = (int32_t)(((x % 20001) - 10000) * 65536);
    }
}

static void fill_input(void *buf, size_t samples, SDEC_SampleFormat fmt, int seed)
{
    switch (fmt) {
    case SDEC_FORMAT_PCM_S16:
        fill_s16((int16_t *)buf, samples, seed);
        break;
    case SDEC_FORMAT_PCM_S32:
        fill_s32((int32_t *)buf, samples, seed);
        break;
    case SDEC_FORMAT_PCM_F32:
    default:
        fill_f32((float *)buf, samples, 0.05f * (float)(seed + 1));
        break;
    }
}

typedef struct BenchBuffers {
    void  *in_interleaved;
    void  *out_interleaved;
    void  *in_plane_store[SDEC_MAX_CHANNELS];
    void  *out_plane_store[SDEC_MAX_CHANNELS];
    const void *in_planes[SDEC_MAX_CHANNELS];
    void       *out_planes[SDEC_MAX_CHANNELS];
    size_t in_bytes;
    size_t out_bytes;
    int    in_ch;
    int    out_ch;
    BenchPacking packing;
    SDEC_SampleFormat fmt;
} BenchBuffers;

static int alloc_buffers(BenchBuffers *b, int in_ch, int out_ch,
                         SDEC_SampleFormat fmt, BenchPacking packing)
{
    size_t sb = sample_bytes(fmt);
    int i;

    memset(b, 0, sizeof(*b));
    b->in_ch = in_ch;
    b->out_ch = out_ch;
    b->fmt = fmt;
    b->packing = packing;
    b->in_bytes = (size_t)in_ch * BLOCK_FRAMES * sb;
    b->out_bytes = (size_t)out_ch * BLOCK_FRAMES * sb;

    if (packing == BENCH_PACK_INTERLEAVED) {
        b->in_interleaved = malloc(b->in_bytes);
        b->out_interleaved = malloc(b->out_bytes);
        if (!b->in_interleaved || !b->out_interleaved)
            return -1;
        fill_input(b->in_interleaved, (size_t)in_ch * BLOCK_FRAMES, fmt, 1);
        memset(b->out_interleaved, 0, b->out_bytes);
        return 0;
    }

    for (i = 0; i < in_ch; ++i) {
        b->in_plane_store[i] = malloc(BLOCK_FRAMES * sb);
        if (!b->in_plane_store[i])
            return -1;
        fill_input(b->in_plane_store[i], BLOCK_FRAMES, fmt, 2 + i);
        b->in_planes[i] = b->in_plane_store[i];
    }
    for (i = 0; i < out_ch; ++i) {
        b->out_plane_store[i] = malloc(BLOCK_FRAMES * sb);
        if (!b->out_plane_store[i])
            return -1;
        memset(b->out_plane_store[i], 0, BLOCK_FRAMES * sb);
        b->out_planes[i] = b->out_plane_store[i];
    }
    return 0;
}

static void free_buffers(BenchBuffers *b)
{
    int i;

    free(b->in_interleaved);
    free(b->out_interleaved);
    for (i = 0; i < SDEC_MAX_CHANNELS; ++i) {
        free(b->in_plane_store[i]);
        free(b->out_plane_store[i]);
    }
}

static SDEC_Error run_once(SDEC_Context *ctx, BenchBuffers *b)
{
    if (b->packing == BENCH_PACK_INTERLEAVED) {
        switch (b->fmt) {
        case SDEC_FORMAT_PCM_F32:
            return surround_decoder_process(ctx,
                                            (const float *)b->in_interleaved,
                                            (float *)b->out_interleaved,
                                            BLOCK_FRAMES);
        case SDEC_FORMAT_PCM_S16:
            return surround_decoder_process_s16(ctx,
                                                (const int16_t *)b->in_interleaved,
                                                (int16_t *)b->out_interleaved,
                                                BLOCK_FRAMES);
        case SDEC_FORMAT_PCM_S32:
            return surround_decoder_process_s32(ctx,
                                                (const int32_t *)b->in_interleaved,
                                                (int32_t *)b->out_interleaved,
                                                BLOCK_FRAMES);
        }
    } else {
        switch (b->fmt) {
        case SDEC_FORMAT_PCM_F32:
            return surround_decoder_process_planar(ctx,
                                                   (const float **)b->in_planes,
                                                   (float **)b->out_planes,
                                                   BLOCK_FRAMES);
        case SDEC_FORMAT_PCM_S16:
            return surround_decoder_process_planar_s16(ctx,
                                                       (const int16_t **)b->in_planes,
                                                       (int16_t **)b->out_planes,
                                                       BLOCK_FRAMES);
        case SDEC_FORMAT_PCM_S32:
            return surround_decoder_process_planar_s32(ctx,
                                                       (const int32_t **)b->in_planes,
                                                       (int32_t **)b->out_planes,
                                                       BLOCK_FRAMES);
        }
    }
    return SDEC_ERR_PARAM;
}

static double measure(SDEC_Context *ctx, BenchBuffers *b, int *out_iters)
{
    int iters = MIN_ITERS;
    int w;
    double t0, t1, elapsed;

    for (w = 0; w < WARMUP_ITERS; ++w)
        run_once(ctx, b);

    for (;;) {
        int i;

        t0 = now_sec();
        for (i = 0; i < iters; ++i)
            run_once(ctx, b);
        t1 = now_sec();
        elapsed = t1 - t0;

        if (elapsed >= TARGET_SECONDS || iters >= MAX_ITERS)
            break;
        if (elapsed < 1e-6)
            iters = (iters < MAX_ITERS / 16) ? iters * 16 : MAX_ITERS;
        else {
            int next = (int)((double)iters * (TARGET_SECONDS * 1.15 / elapsed));

            if (next <= iters)
                next = iters * 2;
            if (next > MAX_ITERS)
                next = MAX_ITERS;
            iters = next;
        }
    }

    *out_iters = iters;
    return elapsed;
}

static float touch_output(const BenchBuffers *b)
{
    if (b->packing == BENCH_PACK_INTERLEAVED) {
        switch (b->fmt) {
        case SDEC_FORMAT_PCM_S16:
            return (float)((const int16_t *)b->out_interleaved)[0];
        case SDEC_FORMAT_PCM_S32:
            return (float)((const int32_t *)b->out_interleaved)[0];
        case SDEC_FORMAT_PCM_F32:
        default:
            return ((const float *)b->out_interleaved)[0];
        }
    }

    switch (b->fmt) {
    case SDEC_FORMAT_PCM_S16:
        return (float)((const int16_t *)b->out_planes[0])[0];
    case SDEC_FORMAT_PCM_S32:
        return (float)((const int32_t *)b->out_planes[0])[0];
    case SDEC_FORMAT_PCM_F32:
    default:
        return ((const float *)b->out_planes[0])[0];
    }
}

static int run_case(const BenchCase *bc)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    BenchBuffers buf;
    int in_ch;
    int out_ch;
    int iters = 0;
    double elapsed;
    double total_frames;
    double ns_per_frame;
    double realtime_x;
    volatile float sink = 0.0f;

    in_ch = surround_decoder_layout_channel_count(bc->in_layout);
    out_ch = surround_decoder_layout_channel_count(bc->out_layout);
    if (in_ch <= 0 || out_ch <= 0) {
        fprintf(stderr, "bad layout for %s\n", bc->name);
        return -1;
    }

    if (surround_decoder_config_from_presets(bc->in_layout, bc->out_layout,
                                             BLOCK_FRAMES, &cfg) != SDEC_OK) {
        fprintf(stderr, "config_from_presets failed: %s\n", bc->name);
        return -1;
    }
    if (surround_decoder_create(&cfg, &ctx) != SDEC_OK || !ctx) {
        fprintf(stderr, "create failed: %s\n", bc->name);
        return -1;
    }

    if (alloc_buffers(&buf, in_ch, out_ch, bc->fmt, bc->packing) != 0) {
        fprintf(stderr, "alloc failed: %s\n", bc->name);
        surround_decoder_destroy(ctx);
        return -1;
    }

    {
        SDEC_Error err = run_once(ctx, &buf);

        if (err != SDEC_OK) {
            fprintf(stderr, "process failed: %s (%s)\n",
                    bc->name, surround_decoder_strerror(err));
            free_buffers(&buf);
            surround_decoder_destroy(ctx);
            return -1;
        }
    }

    elapsed = measure(ctx, &buf, &iters);
    sink += touch_output(&buf);

    total_frames = (double)iters * (double)BLOCK_FRAMES;
    ns_per_frame = (elapsed * 1e9) / total_frames;
    realtime_x = (total_frames / SAMPLE_RATE_HZ) / elapsed;

    printf("%-14s  %6s→%-6s  %-5s %-10s  %8d  %8.1f  %8.1fx\n",
           bc->name,
           layout_name(bc->in_layout), layout_name(bc->out_layout),
           fmt_name(bc->fmt),
           bc->packing == BENCH_PACK_PLANAR ? "planar" : "interleaved",
           iters,
           ns_per_frame,
           realtime_x);

    (void)sink;
    free_buffers(&buf);
    surround_decoder_destroy(ctx);
    return 0;
}

int main(void)
{
    static const BenchCase cases[] = {
        { "passthrough",   SDEC_LAYOUT_51,  SDEC_LAYOUT_51,
          SDEC_FORMAT_PCM_F32, BENCH_PACK_INTERLEAVED },
        { "bs775_downmix", SDEC_LAYOUT_714, SDEC_LAYOUT_STEREO,
          SDEC_FORMAT_PCM_F32, BENCH_PACK_INTERLEAVED },
        { "plii_upmix",    SDEC_LAYOUT_STEREO, SDEC_LAYOUT_51,
          SDEC_FORMAT_PCM_F32, BENCH_PACK_INTERLEAVED },
        { "max_folddown",  SDEC_LAYOUT_714, SDEC_LAYOUT_MONO,
          SDEC_FORMAT_PCM_F32, BENCH_PACK_INTERLEAVED },
        { "s16",           SDEC_LAYOUT_51,  SDEC_LAYOUT_STEREO,
          SDEC_FORMAT_PCM_S16, BENCH_PACK_INTERLEAVED },
        { "s32",           SDEC_LAYOUT_51,  SDEC_LAYOUT_STEREO,
          SDEC_FORMAT_PCM_S32, BENCH_PACK_INTERLEAVED },
        { "planar",        SDEC_LAYOUT_714, SDEC_LAYOUT_51,
          SDEC_FORMAT_PCM_F32, BENCH_PACK_PLANAR },
        { "planar_s32",    SDEC_LAYOUT_714, SDEC_LAYOUT_51,
          SDEC_FORMAT_PCM_S32, BENCH_PACK_PLANAR },
    };
    size_t i;
    int rc = 0;

    printf("surround_decoder bench (v%d.%d)\n",
           SDEC_VERSION_MAJOR, SDEC_VERSION_MINOR);
    printf("block=%d frames, target≈%.2fs wall, sample_rate=%.0f Hz\n\n",
           BLOCK_FRAMES, TARGET_SECONDS, SAMPLE_RATE_HZ);
    printf("%-14s  %-13s  %-5s %-10s  %8s  %8s  %8s\n",
           "case", "layout", "fmt", "packing", "iters", "ns/frm", "RT@48k");
    printf("--------------------------------------------------------------------------------\n");

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (run_case(&cases[i]) != 0)
            rc = 1;
    }

    printf("--------------------------------------------------------------------------------\n");
    printf("ns/frm = wall_ns / (iters * block_frames);  "
           "RT@48k = audio_seconds / wall_seconds\n");
    printf("Note: 's32' mirrors the HAL path (aml_ms12_dap_sdec_process_s32).\n");
    return rc;
}
