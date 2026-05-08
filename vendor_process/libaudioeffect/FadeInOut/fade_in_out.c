/*
 * Copyright (C) 2018 The Android Open Source Project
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
#define LOG_TAG "[FADE_OUT_IN]"

#include "aml_effect_fade_in_out.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <errno.h>
#include <system/audio-hal-enums.h>
#include <cutils/log.h>
#include "../../utils/include/aml_dump_debug.h"

// Include audio command worker header for command worker integration
#include "../../../audio_hal/aml_audio_command_worker.h"
#include "../../../audio_hal/audio_hw.h"

// Define bytes per sample for different audio formats
#define AUDIO_FORMAT_BYTES(fmt) \
    ((fmt) == AUDIO_FORMAT_PCM_16_BIT ? 2 : \
     (fmt) == AUDIO_FORMAT_PCM_32_BIT ? 4 : \
     (fmt) == AUDIO_FORMAT_PCM_FLOAT ? 4 : 0)

// Fade state enumeration
typedef enum {
    FADE_STATE_IDLE,        // Idle state (no fade processing)
    FADE_STATE_OUT,         // Fade-out phase (gain 1.0 -> 0.0)
    FADE_STATE_SILENCE,     // Silence phase (gain 0.0)
    FADE_STATE_IN           // Fade-in phase (gain 0.0 -> 1.0)
} fade_state_t;

// Forward declarations
static void apply_gain_to_sample(void* sample, audio_format_t format, float gain);

// Simple lock/unlock helpers
static inline void lock_mutex(pthread_mutex_t* mutex) {
    pthread_mutex_lock(mutex);
}

static inline void unlock_mutex(pthread_mutex_t* mutex) {
    pthread_mutex_unlock(mutex);
}

// Fade effect instance structure (NO message queue support)
struct aml_fade_handle {
    // Basic fade configuration
    aml_audio_fade_io_config_t config;

    // Fade state and parameters
    fade_state_t state;               // Current fade state
    int fade_out_ms;                  // Fade-out duration in milliseconds
    int fade_in_ms;                   // Fade-in duration in milliseconds
    int silence_ms;                   // Silence duration in milliseconds

    // Runtime parameters
    int64_t total_samples_processed;  // Total processed samples since trigger
    int64_t fade_out_total_samples;   // Total samples for fade-out phase
    int64_t silence_total_samples;    // Total samples for silence phase
    int64_t fade_in_total_samples;    // Total samples for fade-in phase
    float current_gain;               // Current gain value (0.0 to 1.0)
    pthread_mutex_t mutex;            // Mutex for protecting shared data access

    // Callback for fade state changes
    void (*callback)(void* user_data, audio_msg_type_t type, int value);
    void* callback_user_data;

    // Effect state update function (for updating effect enable/disable states)
    aml_fade_effect_update_func effect_update_func;
    void* effect_update_context;

    // User context for external effects (for compatibility with audio_post_process.cpp)
    void* user_context;
};

/**
 * @brief Convert milliseconds to audio frame count based on sample rate
 * @param sample_rate Audio sample rate (Hz)
 * @param ms Duration in milliseconds
 * @return Corresponding frame count
 */
static int64_t ms_to_frames(uint32_t sample_rate, int ms) {
    if (ms <= 0 || sample_rate == 0) return 0;
    int64_t frames = (int64_t)sample_rate * ms / 1000;
    ALOGD("%s: sample_rate=%u, ms=%d, frames=%" PRId64 "", __func__, sample_rate, ms, frames);
    return frames;
}

/**
 * @brief Send fade completion message via command worker
 */
static int send_fade_completion_via_cmd_worker(aml_fade_handle_t* handle,
                                              aml_cmd_type_t cmd_type) {
    if (!handle) {
        return -EINVAL;
    }

    // Get audio device from handle's user context (if available)
    void *adev = handle->user_context;
    if (!adev) {
        // No audio device context, can't send command
        return -ENODEV;
    }

    struct aml_audio_device *audio_dev = (struct aml_audio_device *)adev;
    if (!audio_dev->aml_command_worker) {
        // Command worker not available
        return -ENODEV;
    }

    aml_cmd_fade_data_t *cmd_data = (aml_cmd_fade_data_t *)aml_audio_calloc(1, sizeof(aml_cmd_fade_data_t));
    if (!cmd_data) {
        return -ENOMEM;
    }

    cmd_data->fade_handle = handle;
    cmd_data->callback_user_data = handle->callback_user_data;

    return aml_audio_handle_command(audio_dev->aml_command_worker, cmd_type, (void *)cmd_data);
}

/**
 * @brief Send fade-out done message
 */
static void send_fade_out_done_message(aml_fade_handle_t* handle) {
    if (!handle) return;

    // Always try to send via command worker
    int ret = send_fade_completion_via_cmd_worker(handle, AML_CMD_TYPE_FADE_OUT_DONE);

    // If command worker is not available, we cannot safely call the effect update function
    // because it would be called from audio processing context while holding the lock.
    // We must rely on command worker being available for fade effect to work correctly.
    if (ret != 0) {
        ALOGW("%s: Command worker not available, cannot safely update effect states", __func__);
        // Note: We cannot call handle->effect_update_func here because it would cause deadlock
        // as we're in audio processing context holding native_postprocess->lock
    }
}

/**
 * @brief Send fade-in done message
 */
static void send_fade_in_done_message(aml_fade_handle_t* handle) {
    if (!handle) return;

    // Try to send via command worker first
    int ret = send_fade_completion_via_cmd_worker(handle, AML_CMD_TYPE_FADE_IN_DONE);
    if (ret != 0) {
        // Fallback: directly notify callback
        if (handle->callback) {
            handle->callback(handle->callback_user_data, MSG_TYPE_FADE_IN_DONE, 0);
        }
    }
}

/**
 * @brief Set callback for fade state changes
 */
void aml_audio_fade_set_callback(aml_fade_handle_t* handle,
                                 void (*callback)(void* user_data, audio_msg_type_t type, int value),
                                 void* user_data) {
    if (!handle) {
        return;
    }

    lock_mutex(&handle->mutex);
    handle->callback = callback;
    handle->callback_user_data = user_data;
    unlock_mutex(&handle->mutex);
}

/**
 * @brief Set effect state update function
 */
void aml_audio_fade_set_effect_update_func(aml_fade_handle_t* handle,
                                          aml_fade_effect_update_func update_func,
                                          void* context) {
    if (!handle) {
        return;
    }

    lock_mutex(&handle->mutex);
    handle->effect_update_func = update_func;
    handle->effect_update_context = context;
    ALOGD("%s: effect update function set to %p with context %p",
          __func__, update_func, context);
    unlock_mutex(&handle->mutex);
}

/**
 * @brief Initialize fade effect instance
 */
aml_fade_handle_t* aml_audio_fade_in_out_open(aml_audio_fade_io_config_t config) {
    // Parameter validation
    if (config.sample_rate == 0 || AUDIO_FORMAT_BYTES(config.format) == 0) {
        return NULL;
    }
    // Force channel to 2 if input channel is 0 during initialization
    if (config.channels == 0) {
        config.channels = 2;
    }

    aml_fade_handle_t* handle = (aml_fade_handle_t*)malloc(sizeof(aml_fade_handle_t));
    if (!handle) return NULL;

    // Initialize all fields to zero
    memset(handle, 0, sizeof(aml_fade_handle_t));

    // Set basic configuration
    handle->config = config;
    handle->state = FADE_STATE_IDLE;
    handle->fade_out_ms = 20;
    handle->fade_in_ms = 20;
    handle->silence_ms = 0;
    handle->current_gain = 1.0f;  // Initialize gain to 1.0
    handle->callback = NULL;
    handle->callback_user_data = NULL;
    handle->effect_update_func = NULL;
    handle->effect_update_context = NULL;
    handle->user_context = NULL;

    // Initialize main mutex
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_NORMAL);
    int ret = pthread_mutex_init(&handle->mutex, &attr);
    pthread_mutexattr_destroy(&attr);
    if (ret != 0) {
        free(handle);
        return NULL;
    }

    ALOGD("%s: fade effect initialized with sample_rate=%u, channels=%u, format=0x%x",
          __func__, config.sample_rate, config.channels, config.format);
    return handle;
}

/**
 * @brief Get current configuration from fade handle
 */
int aml_audio_fade_in_out_get_config(aml_fade_handle_t* handle, aml_audio_fade_io_config_t* config) {
    if (!handle || !config) return -1;

    int ret = -1;
    lock_mutex(&handle->mutex);
    *config = handle->config;
    ret = 0;
    unlock_mutex(&handle->mutex);

    return ret;
}

/**
 * @brief Trigger fade effect with default 20ms fade-out/fade-in
 */
int aml_audio_fade_in_out_trigger(aml_fade_handle_t* handle, int fade_duration_ms) {
    if (!handle || fade_duration_ms < 0) return -1;
    // Reuse extended interface with 20ms fade-out/fade-in
    return aml_audio_fade_in_out_trigger_ex(handle, fade_duration_ms, 50, 50);
}

/**
 * @brief Trigger fade effect with custom durations (support re-trigger)
 */
int aml_audio_fade_in_out_trigger_ex(aml_fade_handle_t* handle, int silence_duration_ms,
                                     int fade_out_duration_ms, int fade_in_duration_ms) {
    if (!handle || silence_duration_ms < 0 || fade_out_duration_ms < 0 || fade_in_duration_ms < 0)
        return -1;

    int ret = -1;
    lock_mutex(&handle->mutex);

    // Record current state (core modification: handle by state type)
    fade_state_t current_state = handle->state;

    // Update new parameters (keep original logic)
    handle->silence_ms = silence_duration_ms;
    handle->fade_out_ms = fade_out_duration_ms;
    handle->fade_in_ms = fade_in_duration_ms;

    // Recalculate total samples for each phase
    // Note: ms_to_frames returns frame count, need to convert to sample count based on channels
    int64_t fade_out_frames = ms_to_frames(handle->config.sample_rate, fade_out_duration_ms);
    int64_t silence_frames = ms_to_frames(handle->config.sample_rate, silence_duration_ms);
    int64_t fade_in_frames = ms_to_frames(handle->config.sample_rate, fade_in_duration_ms);

    handle->fade_out_total_samples = fade_out_frames * handle->config.channels;
    handle->silence_total_samples = silence_frames * handle->config.channels;
    handle->fade_in_total_samples = fade_in_frames * handle->config.channels;

    ALOGD("%s: fade_out: %dms -> %" PRId64 " frames -> %" PRId64 " samples (channels=%u)",
          __func__, fade_out_duration_ms, fade_out_frames, handle->fade_out_total_samples, handle->config.channels);

    // Core modification: reset counter and state by current phase
    // If already in fade-out phase, ignore new trigger to maintain timing accuracy
    bool ignore_trigger = false;

    switch (current_state) {
        case FADE_STATE_SILENCE:
            // Re-trigger in silence phase: jump to silence start directly, keep silence state
            handle->total_samples_processed = handle->fade_out_total_samples;
            handle->state = FADE_STATE_SILENCE;
            ALOGD("%s: Re-triggered during silence phase, reset to silence start", __func__);
            break;
        case FADE_STATE_IN:
            // Re-trigger in fade-in phase: switch back to silence, execute with new parameters
            handle->total_samples_processed = handle->fade_out_total_samples;
            handle->state = FADE_STATE_SILENCE;
            ALOGD("%s: Re-triggered during fade-in phase, switching back to silence", __func__);
            break;
        case FADE_STATE_OUT:
            // Re-trigger in fade-out phase: IGNORE new trigger to maintain timing accuracy
            ALOGD("%s: Ignoring new trigger during fade-out phase (already processing)", __func__);
            // Keep current state and progress unchanged
            ignore_trigger = true;
            ret = 0;  // Return success but don't change anything
            break;
        default: // FADE_STATE_IDLE
            // Trigger in idle state: start fade-out from beginning
            handle->total_samples_processed = 0;
            handle->state = FADE_STATE_OUT;
            ALOGD("%s: Starting new fade-out from idle state", __func__);
            break;
    }

    ret = 0;
    unlock_mutex(&handle->mutex);

    // Only log fade triggered if we actually triggered a new fade (not ignored)
    if (!ignore_trigger) {
        ALOGD("%s: fade triggered: silence=%dms, fade_out=%dms, fade_in=%dms",
              __func__, silence_duration_ms, fade_out_duration_ms, fade_in_duration_ms);
    }

    return ret;
}

/**
 * @brief Apply gain to single audio sample (support different formats)
 */
static void apply_gain_to_sample(void* sample, audio_format_t format, float gain) {
    switch (format) {
        case AUDIO_FORMAT_PCM_16_BIT: {
            int16_t* s = (int16_t*)sample;
            *s = (int16_t)(*s * gain);
            break;
        }
        case AUDIO_FORMAT_PCM_32_BIT: {
            int32_t* s = (int32_t*)sample;
            *s = (int32_t)(*s * gain);
            break;
        }
        case AUDIO_FORMAT_PCM_FLOAT: {
            float* s = (float*)sample;
            *s *= gain;
            break;
        }
        default:
            break;
    }
}

/**
 * @brief Process audio data with fade effect
 */
int aml_audio_fade_in_out_process(aml_fade_handle_t* handle, void* data,
                                  int channels, int format, int frames) {
    // Critical fix: Force channel to 2 if input channel is 0
    if (channels <= 0) {
        channels = 2;
    }
    // Basic parameter validation
    if (!handle || !data || frames <= 0 || AUDIO_FORMAT_BYTES(format) == 0) {
        return -1;
    }

    int bytes_per_sample = AUDIO_FORMAT_BYTES(format);
    int bytes_per_frame = bytes_per_sample * channels;
    int total_samples = frames * channels;  // Total samples to process in this call
    uint8_t* buf = (uint8_t*)data;

    float gain = 1.0f;
    int64_t processed_in_loop = 0;  // Processed samples in current loop

    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
        int dump_size = frames * bytes_per_frame;
        char filename[256];
        snprintf(filename, sizeof(filename), "/data/vendor/audiohal/before_fade_processed_%dch.raw", channels);
        aml_dump_audio_bitstreams(filename, data, dump_size);
    }

    // Debug: Log current state before processing
    fade_state_t initial_state;
    lock_mutex(&handle->mutex);
    initial_state = handle->state;
    unlock_mutex(&handle->mutex);

    // ALOGD("%s: starting processing with state=%d, total_samples_processed=%" PRId64 ", frames=%d",
    //       __func__, initial_state, handle->total_samples_processed, frames);

    // Process sample by sample (read latest state each time to support re-trigger)
    while (processed_in_loop < total_samples) {
        // Read latest state with mutex (ensure re-trigger takes effect immediately)
        fade_state_t current_state;
        int64_t total_processed;
        int64_t fade_out_total;
        int64_t silence_total;
        int64_t fade_in_total;

        lock_mutex(&handle->mutex);
        current_state = handle->state;
        total_processed = handle->total_samples_processed;
        fade_out_total = handle->fade_out_total_samples;
        silence_total = handle->silence_total_samples;
        fade_in_total = handle->fade_in_total_samples;
        unlock_mutex(&handle->mutex);

        if (current_state == FADE_STATE_IDLE) {
            // Idle state: pass remaining samples through without processing
            gain = 1.0f;
            break;
        }

        // Calculate current sample position in fade process
        int64_t current_sample = total_processed + processed_in_loop;
        switch (current_state) {
            case FADE_STATE_OUT: {
                // Fade-out: gain 1.0 -> 0.0
                if (current_sample < fade_out_total) {
                    gain = 1.0f - (float)current_sample / fade_out_total;
                    // Log key milestones during fade-out
                    // if (current_sample == 0) {
                    //     ALOGD("%s: FADE_OUT started: processing %dms fade-out (%" PRId64 " samples)",
                    //           __func__, handle->fade_out_ms, fade_out_total);
                    // } else if (current_sample == fade_out_total / 4) {
                    //     ALOGD("%s: FADE_OUT 25%% complete: %" PRId64 "/%" PRId64 " samples, gain=%.3f",
                    //           __func__, current_sample, fade_out_total, gain);
                    // } else if (current_sample == fade_out_total / 2) {
                    //     ALOGD("%s: FADE_OUT 50%% complete: %" PRId64 "/%" PRId64 " samples, gain=%.3f",
                    //           __func__, current_sample, fade_out_total, gain);
                    // } else if (current_sample == (fade_out_total * 3) / 4) {
                    //     ALOGD("%s: FADE_OUT 75%% complete: %" PRId64 "/%" PRId64 " samples, gain=%.3f",
                    //           __func__, current_sample, fade_out_total, gain);
                    // } else if (current_sample >= fade_out_total - 1) {
                    //     ALOGD("%s: FADE_OUT nearing completion: %" PRId64 "/%" PRId64 " samples, gain=%.3f",
                    //           __func__, current_sample, fade_out_total, gain);
                    // }
                } else {
                    gain = 0.0f;

                    // Check if we need to transition to silence state
                    bool should_transition = false;
                    lock_mutex(&handle->mutex);
                    if (handle->state == FADE_STATE_OUT) {
                        ALOGD("%s: FADE_OUT completed: %" PRId64 " samples processed in %dms phase",
                              __func__, current_sample, handle->fade_out_ms);
                        // ALOGD("%s: Transitioning to SILENCE phase for %dms",
                        //       __func__, handle->silence_ms);
                        handle->state = FADE_STATE_SILENCE;
                        should_transition = true;
                    }
                    unlock_mutex(&handle->mutex);

                    // Send fade-out done message if we transitioned to silence
                    if (should_transition) {
                        ALOGD("%s: Sending fade-out done message via command worker",
                              __func__);
                        send_fade_out_done_message(handle);
                    }
                }
                break;
            }
            case FADE_STATE_SILENCE: {
                // Silence phase: keep gain 0.0
                gain = 0.0f;
                int64_t silence_start = fade_out_total;
                if (current_sample >= silence_start + silence_total) {
                    // Update state to fade-in with mutex protection
                    lock_mutex(&handle->mutex);
                    ALOGD("%s: SILENCE phase completed after %dms, transitioning to FADE_IN",
                          __func__, handle->silence_ms);
                    handle->state = FADE_STATE_IN;
                    unlock_mutex(&handle->mutex);
                } else {
                    // Log silence phase progress
                    int64_t silence_progress = current_sample - silence_start;
                    int64_t silence_progress_ms = (silence_progress * 1000) / (handle->config.channels * handle->config.sample_rate);
                    // if (silence_progress % (silence_total / 4) == 0) {
                    //     ALOGD("%s: SILENCE phase: %" PRId64 "ms/%dms (sample %" PRId64 "/%" PRId64 ")",
                    //           __func__, silence_progress_ms, handle->silence_ms,
                    //           silence_progress, silence_total);
                    // }
                }
                break;
            }
            case FADE_STATE_IN: {
                // Fade-in: gain 0.0 -> 1.0
                int64_t fade_in_start = fade_out_total + silence_total;
                if (current_sample < fade_in_start) {
                    gain = 0.0f;
                } else if (current_sample < fade_in_start + fade_in_total) {
                    gain = (float)(current_sample - fade_in_start) / fade_in_total;
                    // Log key milestones during fade-in
                    // int64_t fade_in_progress = current_sample - fade_in_start;
                    // if (fade_in_progress == 0) {
                    //     ALOGD("%s: FADE_IN started: processing %dms fade-in (%" PRId64 " samples)",
                    //           __func__, handle->fade_in_ms, fade_in_total);
                    // } else if (fade_in_progress == fade_in_total / 4) {
                    //     ALOGD("%s: FADE_IN 25%% complete: %" PRId64 "/%" PRId64 " samples, gain=%.3f",
                    //           __func__, fade_in_progress, fade_in_total, gain);
                    // } else if (fade_in_progress == fade_in_total / 2) {
                    //     ALOGD("%s: FADE_IN 50%% complete: %" PRId64 "/%" PRId64 " samples, gain=%.3f",
                    //           __func__, fade_in_progress, fade_in_total, gain);
                    // } else if (fade_in_progress == (fade_in_total * 3) / 4) {
                    //     ALOGD("%s: FADE_IN 75%% complete: %" PRId64 "/%" PRId64 " samples, gain=%.3f",
                    //           __func__, fade_in_progress, fade_in_total, gain);
                    // }
                } else {
                    gain = 1.0f;
                    // Update state to idle with mutex protection
                    lock_mutex(&handle->mutex);
                    ALOGD("%s: FADE_IN completed: %dms fade-in finished, returning to IDLE state",
                          __func__, handle->fade_in_ms);
                    handle->state = FADE_STATE_IDLE;
                    unlock_mutex(&handle->mutex);
                    // Send fade-in done message
                    ALOGD("%s: Sending fade-in done message",
                          __func__);
                    send_fade_in_done_message(handle);
                }
                break;
            }
            default:
                gain = 1.0f;
                break;
        }

        // Optional: Sync current gain to instance for debugging/state tracking
        lock_mutex(&handle->mutex);
        handle->current_gain = gain;
        unlock_mutex(&handle->mutex);

        // Apply gain to current sample
        apply_gain_to_sample((void*)&buf[processed_in_loop * bytes_per_sample], (audio_format_t)format, gain);
        processed_in_loop++;
    }

    // Add debug dump for processed audio data (only when debug switch is enabled)
    if (get_debug_value(AML_DUMP_AUDIOHAL_TV)) {
        int dump_size = frames * bytes_per_frame;
        char filename[256];
        snprintf(filename, sizeof(filename), "/data/vendor/audiohal/after_fade_processed_%dch.raw", channels);
        aml_dump_audio_bitstreams(filename, data, dump_size);
    }

    // Update total processed samples with mutex protection
    lock_mutex(&handle->mutex);
    handle->total_samples_processed += processed_in_loop;
    unlock_mutex(&handle->mutex);

    return 0;
}

/**
 * @brief Handle fade-out completion via command worker
 * This is a helper function for aml_audio_command_worker
 */
void aml_audio_fade_handle_out_done(aml_fade_handle_t* handle) {
    if (!handle) return;

    // Call effect state update function if set
    if (handle->effect_update_func) {
        handle->effect_update_func(handle->effect_update_context);
    }

    // Also notify general callback if set
    if (handle->callback) {
        handle->callback(handle->callback_user_data, MSG_TYPE_FADE_OUT_DONE, 0);
    }
}

/**
 * @brief Handle fade-in completion via command worker
 * This is a helper function for aml_audio_command_worker
 */
void aml_audio_fade_handle_in_done(aml_fade_handle_t* handle) {
    if (!handle) return;

    // Notify callback if set
    if (handle->callback) {
        handle->callback(handle->callback_user_data, MSG_TYPE_FADE_IN_DONE, 0);
    }
}

/**
 * @brief Internal function to schedule fade-out completion callback
 * This function is called from process() to schedule callback without holding mutex
 */
static void schedule_fade_out_done_callback(aml_fade_handle_t* handle) {
    if (!handle) return;

    // Try to send via command worker first
    int ret = send_fade_completion_via_cmd_worker(handle, AML_CMD_TYPE_FADE_OUT_DONE);
    if (ret != 0) {
        // If command worker not available, directly call update function
        // Note: This could cause deadlock if called while holding audio processing lock
        // The caller must ensure it's safe to call this
        if (handle->effect_update_func) {
            // We're already in audio processing context, calling this directly
            // could cause deadlock. Instead, we should schedule it.
            // For now, we'll still call it but this needs to be fixed
            handle->effect_update_func(handle->effect_update_context);
        }

        // Also notify general callback if set
        if (handle->callback) {
            handle->callback(handle->callback_user_data, MSG_TYPE_FADE_OUT_DONE, 0);
        }
    }
}

/**
 * @brief Internal function to schedule fade-in completion callback
 * This function is called from process() to schedule callback without holding mutex
 */
static void schedule_fade_in_done_callback(aml_fade_handle_t* handle) {
    if (!handle) return;

    // Try to send via command worker first
    int ret = send_fade_completion_via_cmd_worker(handle, AML_CMD_TYPE_FADE_IN_DONE);
    if (ret != 0) {
        // If command worker not available, directly notify callback
        if (handle->callback) {
            handle->callback(handle->callback_user_data, MSG_TYPE_FADE_IN_DONE, 0);
        }
    }
}

/**
 * @brief Close and release fade effect instance
 */
void aml_audio_fade_in_out_close(aml_fade_handle_t* handle) {
    if (handle) {
        // Destroy main mutex
        pthread_mutex_destroy(&handle->mutex);

        // Free handle
        free(handle);
    }
}

/**
 * @brief Set user context for external access
 */
void aml_audio_fade_set_user_context(aml_fade_handle_t* handle, void* context) {
    if (handle) {
        lock_mutex(&handle->mutex);
        handle->user_context = context;
        unlock_mutex(&handle->mutex);
    }
}

/**
 * @brief Get user context for external access
 */
void* aml_audio_fade_get_user_context(aml_fade_handle_t* handle) {
    if (!handle) return NULL;

    void* context = NULL;
    lock_mutex(&handle->mutex);
    context = handle->user_context;
    unlock_mutex(&handle->mutex);

    return context;
}
