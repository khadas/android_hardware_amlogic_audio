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
 * test_surround_decoder.c
 *
 * Self-test for layout-only surround decoder (v3.1).
 *
 * Build: make test
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "surround_decoder.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define BLOCK       256
#define SAMPLE_RATE 48000
#define PASS_EPS    0.02f

static int g_failures = 0;

static void check_near(const char *name, float actual, float expected, float eps);
static void check(int cond, const char *name);

static void print_rms(const char *label, const float *buf,
                      int frames, int channels)
{
    int c, f;

    printf("%s  ", label);
    for (c = 0; c < channels; c++) {
        float sum = 0.f;
        for (f = 0; f < frames; f++) {
            float s = buf[f * channels + c];
            sum += s * s;
        }
        float rms_db = (sum > 0.f)
            ? 20.f * log10f(sqrtf(sum / frames)) : -96.f;
        printf("ch%d:%+5.1f dBFS  ", c, rms_db);
    }
    printf("\n");
}

static void print_matrix(SDEC_Context *ctx)
{
    int rows, cols;
    int o, i;
    const float (*m)[SDEC_MAX_CHANNELS] =
        surround_decoder_get_matrix(ctx, &rows, &cols);

    printf("  Mix matrix [out=%d][in=%d]:\n", rows, cols);
    for (o = 0; o < rows; o++) {
        printf("    out%-2d:", o);
        for (i = 0; i < cols; i++)
            printf(" %6.3f", m[o][i]);
        printf("\n");
    }
}

static void gen_tone_on_ch(float *buf, int frames, int total_ch,
                           int active_ch, float freq, float amp, int clear_buf);

static void gen_tone(float *buf, int frames, int total_ch,
                     int active_ch, float freq, float amp)
{
    gen_tone_on_ch(buf, frames, total_ch, active_ch, freq, amp, 1);
}

static void gen_tone_on_ch(float *buf, int frames, int total_ch,
                           int active_ch, float freq, float amp, int clear_buf)
{
    int f;

    if (clear_buf)
        memset(buf, 0, sizeof(float) * (size_t)frames * (size_t)total_ch);

    for (f = 0; f < frames; f++) {
        /* Phase +pi/2 so peak lands near frame 0 (sin(0)=0 would false-fail). */
        float s = amp * sinf(2.f * (float)M_PI * freq * f / SAMPLE_RATE
                             + (float)M_PI * 0.5f);
        buf[f * total_ch + active_ch] = s;
    }
}

static float peak_ch(const float *buf, int frames, int channels, int ch)
{
    int f;
    float peak = 0.f;

    for (f = 0; f < frames; f++) {
        float v = fabsf(buf[f * channels + ch]);
        if (v > peak)
            peak = v;
    }
    return peak;
}

static void check_peak_vs_matrix(const char *name, SDEC_Context *ctx,
                                 const float *out_buf, int frames, int out_channels,
                                 int out_ch, int in_ch, float input_amp)
{
    int rows, cols;
    const float (*m)[SDEC_MAX_CHANNELS] =
        surround_decoder_get_matrix(ctx, &rows, &cols);

    (void)rows;
    check_near(name, peak_ch(out_buf, frames, out_channels, out_ch),
               m[out_ch][in_ch] * input_amp, PASS_EPS);
}

static int role_index(const SDEC_LayoutDesc *layout, SDEC_ChannelRole role)
{
    int i;

    for (i = 0; i < layout->count; i++) {
        if (layout->roles[i] == role)
            return i;
    }
    return -1;
}

static void check_near(const char *name, float actual, float expected, float eps)
{
    if (fabsf(actual - expected) > eps) {
        printf("  FAIL %s: got %.4f expected %.4f\n", name, actual, expected);
        g_failures++;
    } else {
        printf("  PASS %s: %.4f\n", name, actual);
    }
}

static void check(int cond, const char *name)
{
    if (!cond) {
        printf("  FAIL %s\n", name);
        g_failures++;
    } else {
        printf("  PASS %s\n", name);
    }
}

static void test_51_to_stereo(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    SDEC_Error err;
    float *in_buf;
    float *out_buf;
    int rows, cols, fc_idx;
    const float (*m)[SDEC_MAX_CHANNELS];

    printf("=== Test 1: 5.1 -> Stereo ===\n");

    check(surround_decoder_config_from_presets(SDEC_LAYOUT_51, SDEC_LAYOUT_STEREO,
                                             BLOCK, &cfg) == SDEC_OK,
          "config_from_presets");

    err = surround_decoder_create(&cfg, &ctx);
    check(err == SDEC_OK, "create");
    print_matrix(ctx);

    in_buf  = (float *)calloc(BLOCK * 6, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 2, sizeof(float));
    gen_tone(in_buf, BLOCK, 6, SDEC_CH_C, 1000.f, 1.f);

    err = surround_decoder_process(ctx, in_buf, out_buf, BLOCK);
    check(err == SDEC_OK, "process");

    m = surround_decoder_get_matrix(ctx, &rows, &cols);
    fc_idx = role_index(&cfg.in_layout, SDEC_ROLE_FC);
    check_near("centre->L", peak_ch(out_buf, BLOCK, 2, 0), m[0][fc_idx], PASS_EPS);
    check_near("centre->R", peak_ch(out_buf, BLOCK, 2, 1), m[1][fc_idx], PASS_EPS);

    print_rms("  Output:", out_buf, BLOCK, 2);

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_712_to_51(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    SDEC_LayoutDesc in_layout;
    SDEC_LayoutDesc out_layout;
    float *in_buf;
    float *out_buf;
    int tfl_idx, sl_idx;

    printf("=== Test 2: 7.1.2 -> 5.1 ===\n");

    surround_decoder_layout_from_preset(SDEC_LAYOUT_712, &in_layout);
    surround_decoder_layout_from_preset(SDEC_LAYOUT_51, &out_layout);
    cfg.in_layout = in_layout;
    cfg.out_layout = out_layout;
    cfg.block_size = BLOCK;
    cfg.lfe_downmix_gain = 0.f;
    cfg.custom_matrix = NULL;

    surround_decoder_create(&cfg, &ctx);
    print_matrix(ctx);

    in_buf  = (float *)calloc(BLOCK * 10, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 6, sizeof(float));

    tfl_idx = role_index(&in_layout, SDEC_ROLE_TFL);
    sl_idx  = role_index(&out_layout, SDEC_ROLE_SL);
    gen_tone(in_buf, BLOCK, 10, tfl_idx, 880.f, 1.f);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check_peak_vs_matrix("TFL energy reaches SL", ctx, out_buf, BLOCK, 6,
                         sl_idx, tfl_idx, 1.f);
    check_peak_vs_matrix("TFL energy reaches FL", ctx, out_buf, BLOCK, 6,
                         0, tfl_idx, 1.f);
    check(peak_ch(out_buf, BLOCK, 6, 0) > peak_ch(out_buf, BLOCK, 6, sl_idx),
          "TFL more energy in FL than SL");

    print_rms("  Output (6ch):", out_buf, BLOCK, 6);

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_512_to_stereo(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    float *in_buf;
    float *out_buf;
    int tfr_idx;

    printf("=== Test 3: 5.1.2 -> Stereo ===\n");

    surround_decoder_config_from_presets(SDEC_LAYOUT_512, SDEC_LAYOUT_STEREO,
                                         BLOCK, &cfg);
    surround_decoder_create(&cfg, &ctx);
    print_matrix(ctx);

    in_buf  = (float *)calloc(BLOCK * 8, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 2, sizeof(float));

    tfr_idx = role_index(&cfg.in_layout, SDEC_ROLE_TFR);
    gen_tone(in_buf, BLOCK, 8, tfr_idx, 660.f, 1.f);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check_peak_vs_matrix("TFR energy reaches FR", ctx, out_buf, BLOCK, 2,
                         1, tfr_idx, 1.f);
    check(peak_ch(out_buf, BLOCK, 2, 0) < 0.05f, "TFR does not leak much to FL");
    check(peak_ch(out_buf, BLOCK, 2, 1) > peak_ch(out_buf, BLOCK, 2, 0) * 4.f,
          "TFR mainly to FR not FL");

    print_rms("  Output:", out_buf, BLOCK, 2);

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_714_to_51(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    float *in_buf;
    float *out_buf;
    int trl_idx, sl_idx;

    printf("=== Test 4: 7.1.4 -> 5.1 ===\n");

    surround_decoder_config_from_presets(SDEC_LAYOUT_714, SDEC_LAYOUT_51,
                                         BLOCK, &cfg);
    surround_decoder_create(&cfg, &ctx);
    print_matrix(ctx);

    in_buf  = (float *)calloc(BLOCK * 12, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 6, sizeof(float));

    trl_idx = role_index(&cfg.in_layout, SDEC_ROLE_TRL);
    sl_idx  = role_index(&cfg.out_layout, SDEC_ROLE_SL);
    gen_tone(in_buf, BLOCK, 12, trl_idx, 550.f, 1.f);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check_peak_vs_matrix("TRL folds into SL bed", ctx, out_buf, BLOCK, 6,
                         sl_idx, trl_idx, 1.f);

    print_rms("  Output:", out_buf, BLOCK, 6);

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_hotswap_layout(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    SDEC_LayoutDesc in_512;
    SDEC_LayoutDesc in_712;
    SDEC_LayoutDesc out_stereo;
    float *in8;
    float *in10;
    float *out2;

    printf("=== Test 5: Hot-swap 5.1.2 -> 7.1.2 input (stereo out) ===\n");

    surround_decoder_layout_from_preset(SDEC_LAYOUT_512, &in_512);
    surround_decoder_layout_from_preset(SDEC_LAYOUT_712, &in_712);
    surround_decoder_layout_from_preset(SDEC_LAYOUT_STEREO, &out_stereo);

    cfg.in_layout = in_512;
    cfg.out_layout = out_stereo;
    cfg.block_size = BLOCK;
    cfg.lfe_downmix_gain = 0.f;
    cfg.custom_matrix = NULL;
    surround_decoder_create(&cfg, &ctx);

    in8  = (float *)calloc(BLOCK * 8, sizeof(float));
    in10 = (float *)calloc(BLOCK * 10, sizeof(float));
    out2 = (float *)calloc(BLOCK * 2, sizeof(float));

    gen_tone(in8, BLOCK, 8, role_index(&in_512, SDEC_ROLE_TFL), 440.f, 0.8f);
    surround_decoder_process(ctx, in8, out2, BLOCK);
    print_rms("  [5.1.2 in]:", out2, BLOCK, 2);

    check(surround_decoder_reconfigure(ctx, &in_712, &out_stereo, NULL)
          == SDEC_OK, "reconfigure");

    gen_tone(in10, BLOCK, 10, role_index(&in_712, SDEC_ROLE_RR), 440.f, 0.8f);
    surround_decoder_process(ctx, in10, out2, BLOCK);
    print_rms("  [7.1.2 in]:", out2, BLOCK, 2);

    check(surround_decoder_get_in_layout(ctx)->count == 10, "input count=10");

    free(in8);
    free(in10);
    free(out2);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_512_vs_71_distinction(void)
{
    SDEC_LayoutDesc desc512;
    SDEC_LayoutDesc desc71;
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;

    printf("=== Test 6: 8ch layout distinction (5.1.2 vs 7.1) ===\n");

    check(surround_decoder_layout_from_preset(SDEC_LAYOUT_512, &desc512)
          == SDEC_OK, "5.1.2 preset");
    check(surround_decoder_layout_from_preset(SDEC_LAYOUT_71, &desc71)
          == SDEC_OK, "7.1 preset");
    check(desc512.count == 8 && desc71.count == 8, "both 8 channels");
    check(desc512.roles[6] == SDEC_ROLE_TFL, "5.1.2 ch6 is TFL");
    check(desc71.roles[6] == SDEC_ROLE_RL, "7.1 ch6 is RL");

    surround_decoder_config_from_presets(SDEC_LAYOUT_512, SDEC_LAYOUT_STEREO,
                                         BLOCK, &cfg);
    check(surround_decoder_create(&cfg, &ctx) == SDEC_OK, "create 5.1.2->2.0");
    check(surround_decoder_get_in_layout(ctx)->layout_id == SDEC_LAYOUT_512,
          "input layout is 5.1.2");

    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_stereo_upmix_51(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    float *in_buf;
    float *out_buf;
    int fc_idx, ls_idx;

    printf("=== Test 7: Stereo -> 5.1 upmix ===\n");

    surround_decoder_config_from_presets(SDEC_LAYOUT_STEREO, SDEC_LAYOUT_51,
                                         BLOCK, &cfg);
    surround_decoder_create(&cfg, &ctx);
    print_matrix(ctx);

    in_buf  = (float *)calloc(BLOCK * 2, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 6, sizeof(float));

    gen_tone_on_ch(in_buf, BLOCK, 2, SDEC_CH_L, 1000.f, 1.f, 1);
    gen_tone_on_ch(in_buf, BLOCK, 2, SDEC_CH_R, 1000.f, 1.f, 0);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    fc_idx = role_index(&cfg.out_layout, SDEC_ROLE_FC);
    ls_idx = role_index(&cfg.out_layout, SDEC_ROLE_SL);
    check(peak_ch(out_buf, BLOCK, 6, fc_idx) > 0.3f, "stereo sum -> centre");
    check(peak_ch(out_buf, BLOCK, 6, ls_idx) < 0.05f, "in-phase stereo -> low side");

    print_rms("  Output:", out_buf, BLOCK, 6);

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_lfe_downmix(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    float *in_buf;
    float *out_buf;
    int lfe_idx;

    printf("=== Test 8: LFE downmix to stereo ===\n");

    surround_decoder_config_from_presets(SDEC_LAYOUT_51, SDEC_LAYOUT_STEREO,
                                         BLOCK, &cfg);
    cfg.lfe_downmix_gain = SDEC_LFE_DOWNMIX_DEFAULT;
    surround_decoder_create(&cfg, &ctx);

    in_buf  = (float *)calloc(BLOCK * 6, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 2, sizeof(float));
    lfe_idx = role_index(&cfg.in_layout, SDEC_ROLE_LFE);
    gen_tone(in_buf, BLOCK, 6, lfe_idx, 1000.f, 1.f);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check_peak_vs_matrix("LFE reaches L", ctx, out_buf, BLOCK, 2,
                         0, lfe_idx, 1.f);
    check_peak_vs_matrix("LFE reaches R", ctx, out_buf, BLOCK, 2,
                         1, lfe_idx, 1.f);
    check_near("LFE L=R",
               peak_ch(out_buf, BLOCK, 2, 0),
               peak_ch(out_buf, BLOCK, 2, 1), PASS_EPS);

    print_rms("  Output:", out_buf, BLOCK, 2);

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_new_layouts(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    SDEC_LayoutDesc desc;

    printf("=== Test 9: Extended layout presets ===\n");

    check(surround_decoder_layout_from_preset(SDEC_LAYOUT_514, &desc) == SDEC_OK,
          "5.1.4 preset");
    check(desc.count == 10, "5.1.4 is 10ch");
    check(desc.roles[8] == SDEC_ROLE_TRL, "5.1.4 has rear height");

    check(surround_decoder_layout_from_preset(SDEC_LAYOUT_61, &desc) == SDEC_OK,
          "6.1 preset");
    check(desc.roles[6] == SDEC_ROLE_BC, "6.1 back centre");

    surround_decoder_config_from_presets(SDEC_LAYOUT_514, SDEC_LAYOUT_51,
                                         BLOCK, &cfg);
    check(surround_decoder_create(&cfg, &ctx) == SDEC_OK, "5.1.4 -> 5.1");
    check(surround_decoder_get_in_layout(ctx)->count == 10, "input 10ch");
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_custom_matrix(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    float custom[SDEC_MAX_CHANNELS][SDEC_MAX_CHANNELS];
    float *in_buf;
    float *out_buf;
    int fc_idx;

    printf("=== Test 10: Custom matrix ===\n");

    memset(custom, 0, sizeof(custom));
    surround_decoder_config_from_presets(SDEC_LAYOUT_51, SDEC_LAYOUT_STEREO,
                                         BLOCK, &cfg);
    surround_decoder_create(&cfg, &ctx);

    fc_idx = role_index(&cfg.in_layout, SDEC_ROLE_FC);
    custom[0][fc_idx] = 1.f;
    custom[1][fc_idx] = 0.f;

    check(surround_decoder_set_matrix(ctx, custom) == SDEC_OK, "set_matrix");
    check(surround_decoder_is_custom_matrix(ctx) == 1, "custom flag");

    in_buf  = (float *)calloc(BLOCK * 6, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 2, sizeof(float));
    gen_tone(in_buf, BLOCK, 6, fc_idx, 1000.f, 1.f);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check(peak_ch(out_buf, BLOCK, 2, 0) > 0.9f, "custom FC->L only");
    check(peak_ch(out_buf, BLOCK, 2, 1) < 0.05f, "custom blocks FR");

    check(surround_decoder_reset_matrix(ctx) == SDEC_OK, "reset_matrix");
    check(surround_decoder_is_custom_matrix(ctx) == 0, "auto flag");

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static int16_t peak_ch_s16(const int16_t *buf, int frames, int channels, int ch)
{
    int f;
    int32_t peak = 0;

    for (f = 0; f < frames; f++) {
        int32_t v = buf[f * channels + ch];
        if (v < 0)
            v = -v;
        if (v > peak)
            peak = v;
    }
    return (int16_t)peak;
}

static void gen_tone_s16(int16_t *buf, int frames, int total_ch,
                         int active_ch, float freq, float amp)
{
    int f;

    memset(buf, 0, (size_t)frames * (size_t)total_ch * sizeof(int16_t));
    for (f = 0; f < frames; f++) {
        float s = amp * sinf(2.f * (float)M_PI * freq * f / SAMPLE_RATE
                             + (float)M_PI * 0.5f);
        int32_t sample = (int32_t)(s * 32767.f);
        if (sample > 32767)
            sample = 32767;
        if (sample < -32768)
            sample = -32768;
        buf[f * total_ch + active_ch] = (int16_t)sample;
    }
}

static void test_process_s16(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    int16_t *in_buf;
    int16_t *out_buf;
    int fc_idx;

    printf("=== Test 11: s16 process ===\n");

    surround_decoder_config_from_presets(SDEC_LAYOUT_51, SDEC_LAYOUT_STEREO,
                                         BLOCK, &cfg);
    surround_decoder_create(&cfg, &ctx);

    in_buf  = (int16_t *)calloc(BLOCK * 6, sizeof(int16_t));
    out_buf = (int16_t *)calloc(BLOCK * 2, sizeof(int16_t));
    fc_idx = role_index(&cfg.in_layout, SDEC_ROLE_FC);

    gen_tone_s16(in_buf, BLOCK, 6, fc_idx, 1000.f, 0.9f);
    check(surround_decoder_process_s16(ctx, in_buf, out_buf, BLOCK) == SDEC_OK,
          "process_s16");

    check(peak_ch_s16(out_buf, BLOCK, 2, 0) > 4000, "s16 L has energy");
    check(peak_ch_s16(out_buf, BLOCK, 2, 1) > 4000, "s16 R has energy");

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static SDEC_LayoutDesc layout_custom_bed_tsl_tsr(void)
{
    SDEC_LayoutDesc layout;

    layout.layout_id = SDEC_LAYOUT_CUSTOM;
    layout.count = 8;
    layout.roles[0] = SDEC_ROLE_FL;
    layout.roles[1] = SDEC_ROLE_FR;
    layout.roles[2] = SDEC_ROLE_FC;
    layout.roles[3] = SDEC_ROLE_LFE;
    layout.roles[4] = SDEC_ROLE_SL;
    layout.roles[5] = SDEC_ROLE_SR;
    layout.roles[6] = SDEC_ROLE_TSL;
    layout.roles[7] = SDEC_ROLE_TSR;
    return layout;
}

static void test_51_passthrough(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    float *in_buf;
    float *out_buf;
    int fc_idx;
    int sl_idx;

    printf("=== Test 12: 5.1 -> 5.1 passthrough ===\n");

    surround_decoder_config_from_presets(SDEC_LAYOUT_51, SDEC_LAYOUT_51,
                                         BLOCK, &cfg);
    check(surround_decoder_create(&cfg, &ctx) == SDEC_OK, "create");

    fc_idx = role_index(&cfg.in_layout, SDEC_ROLE_FC);
    sl_idx = role_index(&cfg.out_layout, SDEC_ROLE_SL);

    in_buf  = (float *)calloc(BLOCK * 6, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 6, sizeof(float));
    gen_tone(in_buf, BLOCK, 6, fc_idx, 1000.f, 1.f);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check_peak_vs_matrix("FC passthrough", ctx, out_buf, BLOCK, 6,
                         fc_idx, fc_idx, 1.f);
    check(peak_ch(out_buf, BLOCK, 6, sl_idx) < 0.05f, "FC does not leak to SL");

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_tsl_tsr_to_stereo(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    SDEC_LayoutDesc out_stereo;
    float *in_buf;
    float *out_buf;
    int tsl_idx;

    printf("=== Test 13: CUSTOM bed+TSL/TSR -> Stereo ===\n");

    surround_decoder_layout_from_preset(SDEC_LAYOUT_STEREO, &out_stereo);
    cfg.in_layout = layout_custom_bed_tsl_tsr();
    cfg.out_layout = out_stereo;
    cfg.block_size = BLOCK;
    cfg.lfe_downmix_gain = 0.f;
    cfg.custom_matrix = NULL;
    check(surround_decoder_create(&cfg, &ctx) == SDEC_OK, "create");

    tsl_idx = role_index(&cfg.in_layout, SDEC_ROLE_TSL);
    check(tsl_idx == 6, "TSL at index 6");

    in_buf  = (float *)calloc(BLOCK * 8, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 2, sizeof(float));
    gen_tone(in_buf, BLOCK, 8, tsl_idx, 880.f, 1.f);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check(peak_ch(out_buf, BLOCK, 2, 0) > 0.1f, "TSL folds to L");
    check(peak_ch(out_buf, BLOCK, 2, 1) < 0.05f, "TSL low on R");

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

static void test_71_to_stereo(void)
{
    SDEC_Config cfg;
    SDEC_Context *ctx = NULL;
    float *in_buf;
    float *out_buf;

    printf("=== Test 14: 7.1 -> Stereo downmix ===\n");

    surround_decoder_config_from_presets(SDEC_LAYOUT_71, SDEC_LAYOUT_STEREO,
                                         BLOCK, &cfg);
    surround_decoder_create(&cfg, &ctx);

    in_buf  = (float *)calloc(BLOCK * 8, sizeof(float));
    out_buf = (float *)calloc(BLOCK * 2, sizeof(float));
    gen_tone_on_ch(in_buf, BLOCK, 8, 0, 1000.f, 1.f, 1);
    gen_tone_on_ch(in_buf, BLOCK, 8, 1, 1000.f, 1.f, 0);
    surround_decoder_process(ctx, in_buf, out_buf, BLOCK);

    check(peak_ch(out_buf, BLOCK, 2, 0) > 0.1f, "FL -> L");
    check(peak_ch(out_buf, BLOCK, 2, 1) > 0.1f, "FR -> R");

    free(in_buf);
    free(out_buf);
    surround_decoder_destroy(ctx);
    printf("\n");
}

int main(void)
{
    printf("Surround Decoder v%d.%d — layout-only self-test\n\n",
           SDEC_VERSION_MAJOR, SDEC_VERSION_MINOR);

    test_51_to_stereo();
    test_712_to_51();
    test_512_to_stereo();
    test_714_to_51();
    test_hotswap_layout();
    test_512_vs_71_distinction();
    test_stereo_upmix_51();
    test_lfe_downmix();
    test_new_layouts();
    test_custom_matrix();
    test_process_s16();
    test_51_passthrough();
    test_tsl_tsr_to_stereo();
    test_71_to_stereo();

    if (g_failures == 0) {
        printf("All tests PASSED.\n");
        return 0;
    }

    printf("%d test(s) FAILED.\n", g_failures);
    return 1;
}
