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

#ifndef PLC_INTERFACE_H
#define PLC_INTERFACE_H
#include <stdint.h>
/**
 * @brief Perform packet loss recovery using bidirectional LPC prediction and equal power cross-fading
 * @param full_signal Complete audio signal buffer (including historical data before packet loss and future data after packet loss)
 * @param total_samples Total signal length
 * @param loss_start_idx Sample index where packet loss starts
 * @param loss_len Packet loss length (number of samples)
 * @param lpc_order LPC order (10-20 recommended)
 * @param analysis_len Analysis window length (128-160 recommended)
 */
void plc_recover_lpc_bidirectional(int16_t *full_signal, int total_samples,
                                   int loss_start_idx, int loss_len,
                                   int lpc_order, int analysis_len);
// ================= Configuration Parameters =================
//#define SAMPLE_RATE       8000
//#define LOSS_LEN          60    // Loss length
#define LPC_ORDER         20    // LPC order
#define ANALYSIS_LEN      128   // Analysis window
#define PI                3.14159265358979323846
//#define LOSS_THRESHOLD 3000      // Mutation threshold, adjustable based on actual debugging
//#define MIN_CONSECUTIVE 3        // Threshold of consecutive abnormal sample count to avoid misjudgment
// Threshold for abnormal value detection (near INT16_MAX)
#define ABNORMAL_THRESHOLD 30000
// RMS statistics window (number of historical frames)
#define HIST_WINDOW_FRAMES   5
// RMS threshold scaling factor
// 8~12 is reasonable, 10 recommended for speech scenarios
#define RMS_SCALE            10.0
// Number of consecutive abnormal samples, packet loss is judged only when exceeded
#define MIN_CONSECUTIVE_BAD  50
// Maximum allowed recovery length (prevent misjudgment)
#define MAX_LOSS_LEN         160   // 20ms@8kHz
// Silence judgment threshold (absolute amplitude)
#define SILENCE_THRESHOLD    1
// HPF (200Hz)
// alpha = 1 / (1 + 2*pi*fc*dt)
// fc = 200, dt = 1/8000
// alpha = 1 / (1 + 2 * 3.14159 * 200 / 8000)
// alpha = 1 / (1 + 0.15708)
// alpha = 0.864
#define HPF_ALPHA 0.864f
// LPF (2000Hz) - Same as before
// alpha = 0.611
#define LPF_ALPHA 0.611f
// #define FRAME_HISTORY        16      // Number of historical frames for RMS averaging
#define SILENCE_ABS_MEAN_TH   20     // Absolute mean threshold
#define SILENCE_PEAK_TH      30     // Peak amplitude threshold
#define SILENCE_RATIO_TH     0.60   // Ratio of samples close to 0
#define NEAR_ZERO_TH         8
typedef struct {
    double rms_hist[HIST_WINDOW_FRAMES];
    int rms_idx;
    int rms_filled;
    int16_t last_sample;   // Last sample of the previous frame
    int in_loss;           // Whether in packet loss state
    // Filter states (Stage 1)
    float hpf1_prev_in;
    float hpf1_prev_out;
    float lpf1_prev_out;
    // Filter states (Stage 2) - For steeper attenuation
    float hpf2_prev_in;
    float hpf2_prev_out;
    float lpf2_prev_out;
} adaptive_state_t;

void cubic_spline_interpolation_fixed(int16_t* signal, int start_point,
                                      int length) ;
int get_loss_offset_in_frame_adaptive_dynamic(
        const int16_t *frame_buf,
        int frame_size,
        int16_t prev_sample,
        int *out_loss_len,
        adaptive_state_t *st);
/**
 * @brief Apply a Band Pass Filter (BPF) to the audio signal.
 * Range: 200Hz - 2000Hz (at 8000Hz sampling rate)
 * Implemented as cascaded HPF (200Hz) + LPF (2000Hz).
 *
 * @param buffer Full audio buffer
 * @param start_idx Start index of the current frame in the buffer
 * @param length Length of the current frame
 * @param st Pointer to adaptive state containing filter history
 */
void plc_apply_bandpass_filter(int16_t *buffer, int start_idx, int length, adaptive_state_t *st);
#endif // PLC_INTERFACE_H

