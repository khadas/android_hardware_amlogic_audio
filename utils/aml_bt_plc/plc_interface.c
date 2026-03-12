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

#include "plc_interface.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#ifndef PI
#define PI 3.14159265358979323846
#endif
static int16_t clip_int16(double val)
{
    if (val > 32767.0) return 32767;
    if (val < -32768.0) return -32768;
    return (int16_t)val;
}
static void apply_window(const double *in, double *out, int len)
{
    for (int i = 0; i < len; i++) {
        double w = 0.54 - 0.46 * cos(2 * PI * i / (len - 1));
        out[i] = in[i] * w;
    }
}
static void compute_autocorr(const double *x, double *R, int len, int order)
{
    for (int k = 0; k <= order; k++) {
        double sum = 0.0;
        for (int i = 0; i < len - k; i++) {
            sum += x[i] * x[i + k];
        }
        R[k] = sum;
    }
    R[0] *= 1.001;
}
static void apply_bandwidth_expansion(double *a, int order, double gamma)
{
    double factor = gamma;
    for (int i = 1; i <= order; i++) {
        a[i] *= factor;
        factor *= gamma;
    }
}
static int levinson_durbin(const double *R, double *a, int order)
{
    double E = R[0];
    a[0] = 1.0;
    for (int i = 1; i <= order; i++) a[i] = 0.0;
    if (E < 1.0) return 0;
    double k_ref;
    double a_prev[order + 1];
    for (int i = 1; i <= order; i++) {
        double sum = 0.0;
        for (int j = 1; j < i; j++) {
            sum += a[j] * R[i - j];
        }
        k_ref = -(R[i] + sum) / E;
        if (k_ref > 1.0) k_ref = 1.0;
        if (k_ref < -1.0) k_ref = -1.0;
        E = E * (1.0 - k_ref * k_ref);
        for (int j = 0; j <= order; j++) a_prev[j] = a[j];
        a[i] = k_ref;
        for (int j = 1; j < i; j++) {
            a[j] = a_prev[j] + k_ref * a_prev[i - j];
        }
    }
    return 1;
}
// One-way LPC prediction
// input_ref: History reference data (len: analysis_len)
// out_buf: Output prediction (len: predict_len)
static void lpc_predict_one_way(const double *input_ref, double *out_buf, int analysis_len, int lpc_order, int predict_len)
{
    // 1. Prepare data
    double *windowed = (double *)malloc(analysis_len * sizeof(double));
    apply_window(input_ref, windowed, analysis_len);
    // 2. Calculate coefficients
    double *R = (double *)malloc((lpc_order + 1) * sizeof(double));
    double *a = (double *)malloc((lpc_order + 1) * sizeof(double));
    compute_autocorr(windowed, R, analysis_len, lpc_order);
    if (!levinson_durbin(R, a, lpc_order)) {
        for (int i = 0; i < predict_len; i++) out_buf[i] = 0.0;
        free(windowed); free(R); free(a);
        return;
    }
    // Apply bandwidth extension (0.994 is a common value for 8kHz speech)
    apply_bandwidth_expansion(a, lpc_order, 0.994);
    // 3. Prepare initial state of synthesis filter (take last lpc_order points of reference data)
    // The state array must be long enough to hold historical states and future predicted values
    // Use a rolling array or a large array for this purpose
    double *state = (double *)malloc((lpc_order + predict_len) * sizeof(double));
    // Initialize state: state[0..order-1] = history[last_order..end]
    for (int k = 0; k < lpc_order; k++) {
        state[k] = input_ref[analysis_len - lpc_order + k];
    }
    // 4. Synthesis
    for (int n = 0; n < predict_len; n++) {
        double prediction = 0.0;
        int current_idx = lpc_order + n;
        for (int k = 1; k <= lpc_order; k++) {
            prediction -= a[k] * state[current_idx - k];
        }
        state[current_idx] = prediction;
        out_buf[n] = prediction;
    }
    free(windowed);
    free(R);
    free(a);
    free(state);
}
// ================= Public Interface Implementation =================
void plc_recover_lpc_bidirectional(int16_t *full_signal, int total_samples,
                                   int loss_start_idx, int loss_len,
                                   int lpc_order, int analysis_len)
{
    // Check for sufficient space for forward/backward prediction
    if (loss_start_idx < analysis_len || loss_start_idx + loss_len + analysis_len > total_samples) {
        // Edge case: Incomplete bidirectional prediction
        // Add fallback strategy (e.g., unidirectional or silence) here; currently skip or fill zero simply
        // printf("Warning: Boundary issue at %d\n", loss_start_idx);
        return;
    }
    // --- 1. Forward Prediction (use left data) ---
    double *hist_fwd = (double *)malloc(analysis_len * sizeof(double));
    double *pred_fwd = (double *)malloc(loss_len * sizeof(double));
    for (int j = 0; j < analysis_len; j++)
        hist_fwd[j] = (double)full_signal[loss_start_idx - analysis_len + j];
    lpc_predict_one_way(hist_fwd, pred_fwd, analysis_len, lpc_order, loss_len);
    // --- 2. Backward Prediction (use right data) ---
    // Principle: Read right data in reverse as "history", predict in reverse, then reverse back
    double *hist_bwd = (double *)malloc(analysis_len * sizeof(double));
    double *pred_bwd_raw = (double *)malloc(loss_len * sizeof(double));
    double *pred_bwd_final = (double *)malloc(loss_len * sizeof(double));
    int right_side_start = loss_start_idx + loss_len;
    // Extract and reverse right-side data (Reverse)
    for (int j = 0; j < analysis_len; j++) {
        hist_bwd[j] = (double)full_signal[right_side_start + analysis_len - 1 - j];
    }
    lpc_predict_one_way(hist_bwd, pred_bwd_raw, analysis_len, lpc_order, loss_len);
    // Reverse prediction results to correct time order
    for (int j = 0; j < loss_len; j++) {
        pred_bwd_final[j] = pred_bwd_raw[loss_len - 1 - j];
    }
    // --- 3. Cross-fading (Equal Power Cross-fading) ---
    for (int n = 0; n < loss_len; n++) {
        // Use Equal Power weighting to avoid mid-point energy collapse
        // w_fwd = cos(theta), w_bwd = sin(theta)
        // theta 从 0 到 PI/2
        double theta = (PI / 2.0) * (double)n / (double)(loss_len - 1);
        double weight_bwd = sin(theta);
        double weight_fwd = cos(theta);
        double mixed_val = pred_fwd[n] * weight_fwd + pred_bwd_final[n] * weight_bwd;
        full_signal[loss_start_idx + n] = clip_int16(mixed_val);
    }
    // Clean up memory
    free(hist_fwd);
    free(pred_fwd);
    free(hist_bwd);
    free(pred_bwd_raw);
    free(pred_bwd_final);
}
static int is_frame_silence(const int16_t *buf, int n)
{
    if (!buf || n <= 0)
        return 1;
    int64_t abs_sum = 0;
    int near_zero_cnt = 0;
    for (int i = 0; i < n; i++) {
        int v = abs(buf[i]);
        abs_sum += v;
        if (v < NEAR_ZERO_TH)
            near_zero_cnt++;
    }
    double abs_mean = (double)abs_sum / n;
    double near_zero_ratio = (double)near_zero_cnt / n;
    /*
     * Silence criteria:
     * 1) Overall energy is extremely low
     * 2) No obvious peak values
     * 3) Most points are close to 0
     */
    if (abs_mean < SILENCE_ABS_MEAN_TH &&
        near_zero_ratio > SILENCE_RATIO_TH) {
        return 1;   // silence
    }
    return 0;       // not silence
}
/**
 * Estimate the overall energy level of the current audio frame,
 * provide an adaptive threshold baseline for packet loss and anomaly detection,
 * thereby avoiding misjudgment or missed judgment in different volume scenarios.
 * Normal speech: Moderate and stable RMS
 * Silence: Extremely low RMS
 * Sudden anomalies (jitter/noise): Abnormal changes in RMS
 */

static double compute_frame_rms(const int16_t *buf, int n, int16_t prev)
{
    double acc = 0.0;
    if (n <= 0)
        return 0.0;
    // Include previous samples in the calculation to avoid boundary distortion
    int32_t d = buf[0] - prev;
    acc += (double)d * d;
    for (int i = 1; i < n; i++) {
        d = buf[i] - buf[i - 1];
        acc += (double)d * d;
    }
    return sqrt(acc / n);
}

/**
 * get_loss_offset_in_frame_adaptive_dynamic()
 *
 * Function:
 *   Detect start offset of "suspected packet loss/abnormal segment" in real-time PCM frames,
 *   and return packet loss length for PLC.
 *
 * Detects two issues:
 *   1) Abnormally large jumps between samples (packet loss/data corruption)
 *   2) Unnatural sudden silence (mass 0/near-0 samples)
 *
 * Features:
 *   - Adaptive thresholds (based on recent frames' RMS)
 *   - Stateful (adaptive_state_t) to avoid repeated PLC for same loss segment
 *   - Designed for real-time streaming PCM / BlueALSA
 *
 * Return:
 *   >= 0 : Relative start offset of packet loss in current frame (trigger PLC)
 *   -1   : No new packet loss in this frame
 * Params:
 *   frame_buf: Current frame PCM buffer
 *   frame_size: Frame length (sample count)
 *   prev_sample: Last sample of prev frame (for first sample diff)
 *   out_loss_len: Output packet loss length
 *   st: Adaptive state struct ptr:
 *       1. Recent frames' RMS
 *       2. Packet loss state flag
 *       3. Prevent repeated PLC for same loss segment
 */
int get_loss_offset_in_frame_adaptive_dynamic(
        const int16_t *frame_buf,
        int frame_size,
        int16_t prev_sample,
        int *out_loss_len,
        adaptive_state_t *st)
{
    *out_loss_len = 0; // Default: no packet loss
    if (!frame_buf || frame_size <= 0 || !st)
        return -1;
    if (is_frame_silence(frame_buf, frame_size)) {
        // Skip PLC and jump detection for silent frame
        st->in_loss = 0;   // Do not retain packet loss state during silence
        return -1;
    }
    /* -------- 2. Consecutive anomaly detection -------- */
    int consecutive_bad = 0;  // Count of consecutive abnormal samples
    int start_idx = -1;  // Start offset of packet loss segment in current frame
    /* Scan current frame sample by sample */
    for (int i = 0; i < frame_size; i++) {
        int16_t cur = frame_buf[i];
        int16_t last = (i == 0) ? prev_sample : frame_buf[i - 1]; // Use prev_sample for 0th sample to ensure frame boundary continuity
        // Calculate sample jump: packet loss/corrupted data leads to extremely large diff
        //int diff = abs(cur - last);
        // Packet loss anomaly detection: a large number of consecutive samples close to 0
        int silent = (abs(cur) < SILENCE_THRESHOLD &&
                      abs(last) < SILENCE_THRESHOLD);
        // Judge if it's a "bad sample": consider as bad sample if jump is too large or sudden silence occurs
        if (silent) {
            consecutive_bad++;
            // Count consecutive bad samples: only consider real packet loss when consecutive bad samples ≥ MIN_CONSECUTIVE_BAD, record loss position
            if (consecutive_bad == MIN_CONSECUTIVE_BAD)
                start_idx = i - MIN_CONSECUTIVE_BAD + 1;
        } else { // Handle normal sample: stop scanning if already in "suspected packet loss segment", otherwise reset count and continue scanning
            if (start_idx >= 0)
                break;
            consecutive_bad = 0;// Reset count and continue scanning
        }
    }
    /* -------- Final judgment on PLC triggering -------- */
    if (start_idx >= 0 && !st->in_loss) { // New packet loss segment detected and not in loss state currently, prevent repeated PLC triggering for the same loss segment
        int loss_len = consecutive_bad;
        if (loss_len > MAX_LOSS_LEN)
            loss_len = MAX_LOSS_LEN;
        // Limit packet loss length: directly cap ultra-long packet loss
        *out_loss_len = loss_len;
        st->in_loss = 1;
        // Output & mark state
        return start_idx;
    }
    // Packet loss end detection: no new loss samples in current frame and was in loss state before, indicating loss segment ends
    if (consecutive_bad == 0)
        st->in_loss = 0;
    return -1;
}

void cubic_spline_interpolation_fixed(int16_t* signal, int start_point,
                                      int length)
{
    // Need to take some points before and after to interpolate the calculation
    const int context_points = 3;  // Take 3 points before and after as context
    // Fixed-point precision setting - use 24-bit fractional parts for sufficient
    // precision
    const int FIXED_POINT_BITS = 16;
    const int64_t FIXED_POINT_SCALE = 1LL << FIXED_POINT_BITS;
    // Make sure there are enough context points
    if (start_point < context_points || length <= 0) {
        return;  // Insufficient front points or invalid length
    }
    // Calculate the total number of points required for interpolation
    int total_points = 2 * context_points + length;
    int x_start = start_point - context_points;
    // Save known points needed for interpolation - use int64_t instead of float
    int64_t* x = (int64_t*)malloc(2 * context_points * sizeof(int64_t));
    int64_t* y = (int64_t*)malloc(2 * context_points * sizeof(int64_t));
    // Fill x and y values of known points - convert to fixed point numbers
    for (int i = 0; i < context_points; i++) {
        // Previously known points
        x[i] = (int64_t)i << FIXED_POINT_BITS;
        y[i] = (int64_t)signal[start_point - context_points + i]
               << FIXED_POINT_BITS;
        // Known points behind
        x[context_points + i] = (int64_t)(context_points + length + i)
                                << FIXED_POINT_BITS;
        y[context_points + i] = (int64_t)signal[start_point + length + i]
                                << FIXED_POINT_BITS;
    }
    // Calculate coefficients for cubic spline interpolation - all using int64_t
    int64_t* h = (int64_t*)malloc((2 * context_points - 1) * sizeof(int64_t));
    int64_t* alpha = (int64_t*)malloc((2 * context_points - 1) * sizeof(int64_t));
    int64_t* l = (int64_t*)malloc(2 * context_points * sizeof(int64_t));
    int64_t* mu = (int64_t*)malloc(2 * context_points * sizeof(int64_t));
    int64_t* z = (int64_t*)malloc(2 * context_points * sizeof(int64_t));
    int64_t* c = (int64_t*)malloc(2 * context_points * sizeof(int64_t));
    int64_t* b = (int64_t*)malloc((2 * context_points - 1) * sizeof(int64_t));
    int64_t* d = (int64_t*)malloc((2 * context_points - 1) * sizeof(int64_t));
    // Compute the h array
    for (int i = 0; i < 2 * context_points - 1; i++) {
        h[i] = x[i + 1] - x[i];
    }
    // Calculating alpha arrays - using fixed-point division
    for (int i = 1; i < 2 * context_points - 1; i++) {
        int64_t term1 = ((y[i + 1] - y[i]) << FIXED_POINT_BITS) / h[i];
        int64_t term2 = ((y[i] - y[i - 1]) << FIXED_POINT_BITS) / h[i - 1];
        alpha[i] = 3 * (term1 - term2);
    }
    // init l, mu, z
    l[0] = FIXED_POINT_SCALE;  // 1.0 in fixed point
    mu[0] = 0;
    z[0] = 0;
    // Forward Scan - Using Fixed-Point Arithmetic
    for (int i = 1; i < 2 * context_points - 1; i++) {
        l[i] = 2 * (x[i + 1] - x[i - 1]) -
               ((h[i - 1] * mu[i - 1]) >> FIXED_POINT_BITS);
        mu[i] = (h[i] << FIXED_POINT_BITS) / l[i];
        z[i] = ((alpha[i] - ((h[i - 1] * z[i - 1]) >> FIXED_POINT_BITS))
                << FIXED_POINT_BITS) /
               l[i];
    }
    // Setting Boundary Conditions
    l[2 * context_points - 1] = FIXED_POINT_SCALE;  // 1.0 in fixed point
    z[2 * context_points - 1] = 0;
    c[2 * context_points - 1] = 0;
    // Reverse scanning, calculating coefficients - using fixed-point arithmetic
    for (int j = 2 * context_points - 2; j >= 0; j--) {
        c[j] = z[j] - ((mu[j] * c[j + 1]) >> FIXED_POINT_BITS);
        int64_t term1 = ((y[j + 1] - y[j]) << FIXED_POINT_BITS) / h[j];
        int64_t term2 = ((h[j] * (c[j + 1] + 2 * c[j])) / 3) >> FIXED_POINT_BITS;
        b[j] = term1 - term2;
        d[j] = ((c[j + 1] - c[j]) << FIXED_POINT_BITS) / (3 * h[j]);
    }
    // Calculate missing data points using interpolating polynomials - Use
    // fixed-point arithmetic
    for (int i = 0; i < length; i++) {
        int64_t x_val = (int64_t)(context_points + i) << FIXED_POINT_BITS;
        // Find the interval where x_val is located
        int j = 0;
        while (j < 2 * context_points - 1 && x[j + 1] < x_val) {
            j++;
        }
        // Calculating Interpolation - Improving Accuracy with the Horner Method
        int64_t dx = x_val - x[j];
        int64_t dx2 = (dx * dx) >> FIXED_POINT_BITS;
        int64_t dx3 = (dx2 * dx) >> FIXED_POINT_BITS;
        int64_t y_val = y[j];
        y_val += (b[j] * dx) >> FIXED_POINT_BITS;
        y_val += (c[j] * dx2) >> FIXED_POINT_BITS;
        y_val += (d[j] * dx3) >> FIXED_POINT_BITS;
        // Fill interpolation results into the original signal - rounded up
        int64_t tmp =
            ((y_val + (FIXED_POINT_SCALE >> 1)) >> FIXED_POINT_BITS) & 0x0000;
        if (tmp > 0)
            printf("over load\n");
        signal[start_point + i] =
            (int16_t)((y_val + (FIXED_POINT_SCALE >> 1)) >> FIXED_POINT_BITS);
    }
    free(x);
    free(y);
    free(h);
    free(alpha);
    free(l);
    free(mu);
    free(z);
    free(c);
    free(b);
    free(d);
}
// ================== Band Pass Filter ==================
// Range: 200Hz - 2000Hz @ 8000Hz fs
// Implemented as cascade: HPF (200Hz) -> LPF (2000Hz)
void plc_apply_bandpass_filter(int16_t *buffer, int start_idx, int length, adaptive_state_t *st)
{
    if (length <= 0 || !st) return;
    // Load states
    float h1_in_prev = st->hpf1_prev_in;
    float h1_out_prev = st->hpf1_prev_out;
    float l1_out_prev = st->lpf1_prev_out;
    float h2_in_prev = st->hpf2_prev_in;
    float h2_out_prev = st->hpf2_prev_out;
    float l2_out_prev = st->lpf2_prev_out;
    for (int i = 0; i < length; i++) {
        int idx = start_idx + i;
        float input = (float)buffer[idx];
        // --- STAGE 1 ---
        // HPF 1
        float h1_out = HPF_ALPHA * (h1_out_prev + input - h1_in_prev);
        h1_in_prev = input;
        h1_out_prev = h1_out;
        // LPF 1
        float l1_out = LPF_ALPHA * h1_out + (1.0f - LPF_ALPHA) * l1_out_prev;
        l1_out_prev = l1_out;
        // --- STAGE 2 (Cascade) ---
        // Input to Stage 2 is output of Stage 1 (l1_out)
        // HPF 2
        float h2_out = HPF_ALPHA * (h2_out_prev + l1_out - h2_in_prev);
        h2_in_prev = l1_out;
        h2_out_prev = h2_out;
        // LPF 2
        float l2_out = LPF_ALPHA * h2_out + (1.0f - LPF_ALPHA) * l2_out_prev;
        l2_out_prev = l2_out;
        // Store final result
        buffer[idx] = (int16_t)l2_out;
    }
    // Save states
    st->hpf1_prev_in = h1_in_prev;
    st->hpf1_prev_out = h1_out_prev;
    st->lpf1_prev_out = l1_out_prev;
    st->hpf2_prev_in = h2_in_prev;
    st->hpf2_prev_out = h2_out_prev;
    st->lpf2_prev_out = l2_out_prev;
}

