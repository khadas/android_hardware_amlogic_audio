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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include <unistd.h> // Provides usleep to simulate function delay

// ============================================================================
// 1. Core Profiler Module Definition (Usually goes into profiler.h)
// ============================================================================

#define MAX_PROFILED_FUNCTIONS 64  // Maximum supported functions/modules to profile
#define MAX_NAME_LENGTH 48         // Maximum length of function/module name

// Profile node for tracking a single function's metrics
typedef struct {
    char name[MAX_NAME_LENGTH]; // Function/Module name
    uint64_t total_ns;          // Accumulated runtime in nanoseconds
    uint64_t call_count;        // Number of times called
    uint64_t start_time_ns;     // Temporary start timestamp for current call
    int active_depth;           // Recursion depth counter to prevent duplicate nested accumulation
    bool is_registered;         // Flag indicating whether this node is active/registered
} ProfileNode;

// Profiler Manager state container
typedef struct {
    ProfileNode nodes[MAX_PROFILED_FUNCTIONS];
    int node_count;
    uint64_t global_start_ns;   // Start time of the entire monitoring session
    bool is_initialized;        // Initialization status flag
} ProfilerManager;

// ============================================================================
// 2. Convenience Macro Interface (Self-registering instrumentation)
// ============================================================================

// Macro expansion: Defines a static local variable to cache the registered unique ID handle.
// Registration happens transparently during the first execution pass of the target function.
#ifdef ENABLE_AML_AUDIO_PROFILE
#define AML_AUDIO_PROFILE_START(func) \
    static int __prof_id_##func = -1; \
    if (__prof_id_##func == -1) { \
        __prof_id_##func = aml_audio_profile_register(#func); \
    } \
    aml_audio_profile_start(__prof_id_##func);

#define AML_AUDIO_PROFILE_STOP(func) \
    aml_audio_profile_stop(__prof_id_##func);
#else
#define AML_AUDIO_PROFILE_START(func) do { (void)func; } while (0)
#define AML_AUDIO_PROFILE_STOP(func) do { (void)func; } while (0)
#endif

int aml_audio_profile_register(const char* name);
void aml_audio_profile_init(void);
void aml_audio_profile_start(int id);
void aml_audio_profile_stop(int id);
void aml_audio_profile_reset(void);
void aml_audio_profile_report(void);