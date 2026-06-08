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

#define LOG_TAG "audio_hw_profile"
//#define LOG_NDEBUG 0

#include "aml_audio_profile.h"
#include <log/log.h>

// Global singleton instance for the profiler
static ProfilerManager g_profiler;

// Helper to retrieve high-resolution monotonic clock (Linux / macOS / Android compatible)
static inline uint64_t get_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

// Initializes the global profiler manager
void aml_audio_profile_init(void) {
    memset(&g_profiler, 0, sizeof(ProfilerManager));
    g_profiler.global_start_ns = get_time_ns();
    g_profiler.is_initialized = true;
}

// Registers a function for tracking (checks for duplicates automatically)
int aml_audio_profile_register(const char* name) {
    if (!g_profiler.is_initialized) {
        aml_audio_profile_init();
    }

    // Duplicate check: if already registered, return its assigned index ID
    for (int i = 0; i < g_profiler.node_count; i++) {
        if (strcmp(g_profiler.nodes[i].name, name) == 0) {
            return i;
        }
    }

    // Register a new profile node
    if (g_profiler.node_count >= MAX_PROFILED_FUNCTIONS) {
        ALOGE("[Profiler] Error: Number of registered functions exceeded maximum limit %d\n", MAX_PROFILED_FUNCTIONS);
        return -1;
    }

    int id = g_profiler.node_count++;
    ProfileNode* node = &g_profiler.nodes[id];
    strncpy(node->name, name, MAX_NAME_LENGTH - 1);
    node->name[MAX_NAME_LENGTH - 1] = '\0';
    node->total_ns = 0;
    node->call_count = 0;
    node->active_depth = 0;
    node->is_registered = true;

    return id;
}

// Starts timing for a specific profiling handle ID
void aml_audio_profile_start(int id) {
    if (id < 0 || id >= g_profiler.node_count) return;
    ProfileNode* node = &g_profiler.nodes[id];

    // Record start time only at the outermost level of recursive execution
    if (node->active_depth == 0) {
        node->start_time_ns = get_time_ns();
        ALOGV("start_time_ns %llu", node->start_time_ns);
    }
    node->active_depth++;
    ALOGV("%s() line%d active_depth %d",__FUNCTION__, __LINE__, node->active_depth);
}

// Stops timing and accumulates time duration for a specific profiling handle ID
void aml_audio_profile_stop(int id) {
    if (id < 0 || id >= g_profiler.node_count) return;
    ProfileNode* node = &g_profiler.nodes[id];

    if (node->active_depth > 0) {
        node->active_depth--;
        ALOGV("%s() line%d active_depth %d",__FUNCTION__, __LINE__, node->active_depth);
        // Calculate and accumulate elapsed time only when returning from the outermost call
        if (node->active_depth == 0) {
            ALOGV("%s() line%d", __FUNCTION__, __LINE__);
            uint64_t end_ns = get_time_ns();
            if (end_ns >= node->start_time_ns) {
                double duration_ms = (end_ns - node->start_time_ns) / 1000000.0 ;
                ALOGV("duration_ms %14.3f", duration_ms);
                node->total_ns += (end_ns - node->start_time_ns);
                node->call_count++;
            }
        }
    }
}

// Resets metrics for all registered functions, keeping their configurations
void aml_audio_profile_reset(void) {
    uint64_t now = get_time_ns();
    g_profiler.global_start_ns = now;
    for (int i = 0; i < g_profiler.node_count; i++) {
        g_profiler.nodes[i].total_ns = 0;
        g_profiler.nodes[i].call_count = 0;
        g_profiler.nodes[i].active_depth = 0;
        g_profiler.nodes[i].start_time_ns = 0;
    }
}

void aml_audio_profile_report(void) {
    if (!g_profiler.is_initialized || g_profiler.node_count == 0) {
        ALOGE("%s() No performance data collected.\n", __FUNCTION__);
        return;
    }

    uint64_t total_runtime_ns = get_time_ns() - g_profiler.global_start_ns;
    if (total_runtime_ns == 0) total_runtime_ns = 1;

    for (int i = 0; i < g_profiler.node_count; i++) {
        ProfileNode* node = &g_profiler.nodes[i];
        double total_ms = (double)node->total_ns / 1000000.0;
        double avg_ms = (node->call_count > 0) ? (total_ms / node->call_count) : 0.0;
        double pct = ((double)node->total_ns / total_runtime_ns) * 100.0;
        ALOGI("%s() Name: %-24s | call_count: %12llu | Total_time: %14.3f | Avg/Call: %12.4f | pct: %6.2f%%\n",
            __FUNCTION__, node->name, node->call_count, total_ms, avg_ms, pct);
    }
}