/*
 * hardware/amlogic/audio/utils/aml_volume_utils.c
 *
 * Copyright (C) 2017 Amlogic, Inc. All rights reserved.
 *
 * This source code is subject to the terms and conditions defined in the
 * file 'LICENSE' which is part of this source code package.
 *
 */

#define LOG_TAG "audio_hw_utils_volutils"
//#define LOG_NDEBUG 0

#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <cutils/log.h>

#include "aml_volume_utils.h"
#include "aml_android_utils.h"

/* default volume cruve in dB. 101 index.
   0 is mute, 100 is the max volume.
   normally, 0dB is the max volume*/
#define AUDIO_VOLUME_INDEX 101
static float volume_cruve_in_dB[AUDIO_VOLUME_INDEX] = {
    VOLUME_MIN_DB, /*mute*/
    -60,   -53,   -47.5, -43.5, -39,   -36,   -34,   -32,   -30,   -28,    /*1-10*/
    -27,   -26,   -25,   -24,   -23,   -22.2, -21.5, -21,   -20.6, -20.3,  /*11-20*/
    -19.9, -19.5, -19,   -18.7, -18.4, -18.2, -18,   -17.8, -17.5, -17.3,  /*21-30*/
    -17,   -16.8, -16.5, -16.2, -15.9, -15.6, -15.4, -15.2, -14.9, -14.7,  /*31-40*/
    -14.4, -14.1, -13.9, -13.7, -13.5, -13.3, -13.1, -12.9, -12.7, -12.4,  /*41-50*/
    -12.1, -11.8, -11.6, -11.4, -11.2, -11,   -10.8, -10.6, -10.3, -10,    /*51-60*/
    -9.8,  -9.6,  -9.4,  -9.2,  -9,    -8.7,  -8.4,  -8.1,  -7.8,  -7.5,   /*61-70*/
    -7.2,  -6.9,  -6.7,  -6.4,  -6.1,  -5.8,  -5.5,  -5.2,  -5,    -4.8,   /*71-80*/
    -4.7,  -4.5,  -4.3,  -4.1,  -3.8,  -3.6,  -3.3,  -3,    -2.7,  -2.5,   /*81-90*/
    -2.2,  -2,    -1.8,  -1.5,  -1.3,  -1,    -0.8,  -0.5,  -0.3,  0,      /*91-100*/
};

static inline int16_t clamp16(int32_t sample)
{
    if ((sample >> 15) ^ (sample >> 31)) {
        sample = 0x7FFF ^ (sample >> 31);
    }
    return sample;
}

static inline int32_t clamp32(int64_t sample)
{
    if ((sample >> 31) ^ (sample >> 63)) {
        sample = 0x7FFFFFFF ^ (sample >> 63);
    }
    return sample;
}

static inline float clamp(double sample)
{
    if (sample > 1.0)
        sample = 1.0;
    else if (sample < -1.0)
        sample = -1.0;

    return sample;
}

void apply_volume_float(float volume, float *buf, int samples)
{
    float *input = buf;

    for (int i = 0; i < samples; i++) {
        buf[i] = clamp((double)volume * buf[i]);
    }

    return;
}

void apply_volume(float volume, void *buf, int sample_size, int bytes)
{
    int16_t *input16 = (int16_t *)buf;
    int32_t *input32 = (int32_t *)buf;
    unsigned int i = 0;

    if (sample_size == 2) {
        for (i = 0; i < bytes / sizeof(int16_t); i++) {
            int32_t samp = (int32_t)(input16[i]);
            input16[i] = clamp16((int32_t)(volume * samp));
        }
    } else if (sample_size == 4) {
        for (i = 0; i < bytes / sizeof(int32_t); i++) {
            int64_t samp = (int64_t)(input32[i]);
            input32[i] = clamp32((int64_t)(volume * samp));
        }
    } else {
        ALOGE("%s, unsupported audio format: %d!\n", __FUNCTION__, sample_size);
    }
    return;
}

void apply_volume_16to32(float volume, int16_t *in_buf, int32_t *out_buf, int bytes)
{
    int16_t *input16 = (int16_t *)in_buf;
    int32_t *output32 = (int32_t *)out_buf;
    int i = 0, sample_cnt = bytes / sizeof(int16_t);

    for (i = sample_cnt - 1; i >= 0; i--) {
        int32_t samp = ((int32_t)input16[i]) << 16;
        output32[i] = clamp32((int64_t)(samp * (double)(volume)));
    }

    return;
}

void apply_volume_fade(float *last_volume, float *volume, void *buf, int sample_size, int channels, int bytes)
{
    int16_t *input16 = (int16_t *)buf;
    int32_t *input32 = (int32_t *)buf;
    unsigned int i = 0, j= 0;
    float gain_step[channels], new_volume[channels];
    for (int i = 0; i < channels; i++) {
        gain_step[i] = 0.0;
        new_volume[i] = 1.0;
    }

    if (channels == 0 || sample_size == 0) {
        return;
    }
    int32_t out_frames = bytes/(channels * sample_size);
    for (j = 0; j < channels; j ++) {
        if (last_volume[j] != volume[j]) {
            gain_step[j] = (volume[j] - last_volume[j])/out_frames;
        }
    }
    if (sample_size == 2) {
        for (i = 0; i < out_frames; i++) {
            for (j = 0; j < channels; j ++) {
                new_volume[j] = last_volume[j] + i * gain_step[j];
                input16[i * channels + j] = clamp16((int32_t)(new_volume[j] * input16[i * channels + j]));
            }
        }
    } else if (sample_size == 4) {
        for (i = 0; i < out_frames; i++) {
            for (j = 0; j < channels; j ++) {
                new_volume[j] = last_volume[j] + i * gain_step[j];
                input32[i * channels + j] = clamp32((int64_t)(new_volume[j] * input32[i * channels + j]));
            }
        }
    } else {
        ALOGE("%s, unsupported audio format: %d!\n", __FUNCTION__, sample_size);
    }
    return;
}

/**
 * Applies smooth volume fade to non-interleaved single-channel float PCM audio.
 * Volume fades linearly from last_volume to target volume across all samples.
 *
 * @param last_volume: Start volume gain for the fade
 * @param volume: Target volume gain at the end of the buffer
 * @param buf: Single-channel float audio sample buffer (non-interleaved)
 * @param samples: Total number of float samples in the buffer
 * @param unlimited_float: true then no clamp, false then call clamp to [-1.0f,1.0f]
 */
void apply_volume_fade_float(float last_volume, float volume, float *buf, int samples, bool unlimited_float)
{
    // Parameter validation
    if (buf == NULL || samples <= 0) {
        ALOGE("%s: invalid buffer or sample count\n", __FUNCTION__);
        return;
    }

    // Calculate linear volume step per sample for smooth fade
    float gain_step = 0.0f;
    float current_gain = last_volume;
    if (!is_float_equal(last_volume, volume)) {
        gain_step = (volume - last_volume) / samples;
    }

    if (unlimited_float) {
        for (int i = 0; i < samples; i++) {
            // Compute current volume for this sample
            current_gain = last_volume + (float)i * gain_step;

            buf[i] = (float)((double)current_gain * buf[i]);
        }
    }
    else {
        for (int i = 0; i < samples; i++) {
            // Compute current volume for this sample
            current_gain = last_volume + (float)i * gain_step;

            // Apply volume and clamp to valid float PCM range [-1.0f, 1.0f]
            buf[i] = clamp((double)current_gain * buf[i]);
        }
    }


}


float get_volume_by_index(int volume_index)
{
    float volume = 1.0;
    if (volume_index >= AUDIO_VOLUME_INDEX) {
        ALOGE("%s, invalid index!\n", __FUNCTION__);
        return volume;
    }
    if (volume_index >= 0) {
        volume *= DbToAmpl(volume_cruve_in_dB[volume_index]);
    }

    return volume;
}


float get_db_by_index(int volume_index)
{
    float db = 0.0;
    if (volume_index >= AUDIO_VOLUME_INDEX) {
        ALOGE("%s, invalid index!\n", __FUNCTION__);
        return VOLUME_MIN_DB;
    }
    if (volume_index >= 0) {
        db = volume_cruve_in_dB[volume_index];
    }

    return db;
}

// inVol range [0.0---1.0]
int volume2Ms12DBGain(float inVol)
{
    float fTargetDB;
    // MS12 parameter is INT: -96 is mute
    int iMS12DB = -96;

    if (inVol > 1 || inVol < 0) {
        ALOGE("%s, invalid volume %f\n", __FUNCTION__, inVol);
        inVol = 1;
    }

    // As compared by human ear, AmplToDb() is better than get_db_by_index() here.
    fTargetDB = AmplToDb(inVol);

    // backup method here
    //int iVolIdx;
    //fTargetDB = get_db_by_index(iVolIdx);

    if (VOLUME_MIN_DB >= fTargetDB) {
        fTargetDB = -96;
    }

    iMS12DB = (int)(fTargetDB - 0.5);
    return iMS12DB;
}

/*
 * -dap_gains       * <1 int>
 *                    - postgain (-2080...480, def: 0)
 * Settings From -130 to +30 dB, in 0.0625 dB steps
 */
int volume2Ms12DapPostgain(float inVol)
{
    float fTargetDB;
    // MS12 parameter is INT: -96 is mute
    int dap_postgain = 0;

    if (inVol > 1.0 || inVol < 0) {
        ALOGE("%s, invalid volume %f\n", __FUNCTION__, inVol);
        inVol = 1.0;
    }

    if (fabsf(inVol) <= 1e-6) {
        fTargetDB = -130;
    }
    else {
        fTargetDB = 20 * log10(inVol);
    }

    if (-130 >= fTargetDB) {
        fTargetDB = -130;
    }
    else if (fTargetDB >30) {
        fTargetDB = 30;
    }

    dap_postgain = (int)(fTargetDB / 0.0625);
    return dap_postgain;
}

static const unsigned int s_ulADPanTbl[22] = {
    0x7fffffff, 0x73d72312, 0x68c9a15a, 0x5eb68c8c, 0x557d2ba6, 0x4d0324a4, 0x45377009, 0x3e027edf, 0x3757b810, 0x3128e7a0, 0x2b683272,
    0x260ceb46, 0x210e863f, 0x1c62e99d, 0x18043a41, 0x13eb2cd9, 0x1012cfb7, 0x0c761164, 0x090fcbf6, 0x05dc8c52, 0x02d87346, 0x00000000};

void get_left_right_volume(unsigned char panByte,float* left_volume,float* right_volume) {

    int pan_index = panByte;
    if (pan_index > 127) {
           pan_index = pan_index - 256;
    }
    float base = 0x7fffffff;
    if (pan_index > 0) {
       if (pan_index > 21) {
           *left_volume = s_ulADPanTbl[21] / base;
           *right_volume = s_ulADPanTbl[0] / base;
       } else {
           *left_volume = s_ulADPanTbl[pan_index] / base;
           *right_volume = s_ulADPanTbl[0] / base;
       }
    } else {
       if (pan_index < -21) {
           *left_volume = s_ulADPanTbl[0] / base;
           *right_volume = s_ulADPanTbl[21] / base;
       } else {
           *left_volume = s_ulADPanTbl[0] / base;
           *right_volume = s_ulADPanTbl[-pan_index] / base;
       }
    }
}


void apply_volume_pan(unsigned char panByte, void *buf, int sample_size, int bytes)
{
    int16_t *input16 = (int16_t *)buf;
    int32_t *input32 = (int32_t *)buf;
    unsigned int i = 0;
    float left_volume;
    float right_volume;
    if ((panByte <= 0)|| (panByte > 0xFF))
    {
        return ;
    }
    get_left_right_volume(panByte,&left_volume,&right_volume);
    ALOGV("left_volume %f right_volume %f", left_volume, right_volume);
    if (sample_size == 2) {
        for (i = 0; i < bytes / sizeof(int16_t); i++) {
            int32_t samp = (int32_t)(input16[i]);
            if (0 == i%2)
            {
                input16[i] = clamp16((int32_t)(left_volume * samp));
            }
            else
            {
                input16[i] = clamp16((int32_t)(right_volume * samp));
            }
        }
    } else if (sample_size == 4) {
        for (i = 0; i < bytes / sizeof(int32_t); i++) {
            int64_t samp = (int64_t)(input32[i]);
            if (0 == i%2)
            {
                input32[i] = clamp32((int64_t)(left_volume * samp));
            }
            else
            {
                input32[i] = clamp32((int64_t)(right_volume * samp));
            }
        }
    } else {
        ALOGE("%s, unsupported audio format: %d!\n", __FUNCTION__, sample_size);
    }
    return;
}

void apply_volume_2ch_by_format(float volume, void *buffer, int samples, audio_format_t in_format, audio_format_t out_format)
{
    if (out_format == AUDIO_FORMAT_PCM_32_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *input16 = (int16_t *)buffer;
            int32_t *output32 = (int32_t *)buffer;
            for (int i = samples - 1; i >= 0; i--) {
                int32_t samp = ((int32_t)input16[i]) << 16;
                output32[i] = clamp32((int64_t)(samp * (double)(volume)));
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *input32 = (int32_t*)buffer;
            for (int i = 0; i < samples; i++) {
                int64_t samp = (int64_t)(input32[i]);
                input32[i] = clamp32((int64_t)(volume * samp));
            }
        }
    } else if (out_format == AUDIO_FORMAT_PCM_16_BIT) {
        if (in_format == AUDIO_FORMAT_PCM_16_BIT) {
            int16_t *input16 = (int16_t*)buffer;
            for (int i = 0; i < samples; i++) {
                int32_t samp = (int32_t)(input16[i]);
                input16[i] = clamp16((int32_t)(volume * samp));
            }
        } else if (in_format == AUDIO_FORMAT_PCM_32_BIT) {
            int32_t *input32 = (int32_t *)buffer;
            int16_t *output16 = (int16_t *)buffer;
            for (int i = samples - 1; i >= 0; i--) {
                int32_t samp = ((int32_t)input32[i]);
                output16[i] = clamp16((int32_t)(volume * samp));
            }
        }
    } else {
        ALOGE("do_mixing_2ch invalid in_format:%#x out_format:%#x invalid", in_format, out_format);
    }
}
