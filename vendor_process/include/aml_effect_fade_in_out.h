/*
 * Copyright (C) 2017 Amlogic Corporation.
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

#ifndef __AML_EFFECT_FADE_IN_OUT_H__
#define __AML_EFFECT_FADE_IN_OUT_H__

#include <system/audio.h>
#include "aml_audio_types_def.h"
#include <sys/queue.h>
#include <pthread.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct  {
    uint32_t sample_rate;
    uint32_t channels;
    audio_format_t format;
}aml_audio_fade_io_config_t;

/* message types */
typedef enum {
    MSG_TYPE_FADE_OUT_IN = 0,
    MSG_TYPE_FADE_OUT_DONE,
    MSG_TYPE_FADE_IN_DONE,
    MSG_TYPE_CUSTOM,  /* for future extension */
} audio_msg_type_t;

/* message structure */
struct audio_msg {
    TAILQ_ENTRY(audio_msg) entries;
    audio_msg_type_t type;
    union {
        int value;                           // used when type is MSG_TYPE_FADE_IN/OUT (duration_ms)
        uint32_t custom_data[4];             // used when type is MSG_TYPE_CUSTOM
    } u;
};

typedef TAILQ_HEAD(audio_msg_queue, audio_msg) audio_msg_queue_t;

/* Fade effect handle with message queue support */
typedef struct aml_fade_handle aml_fade_handle_t;

/**
 * @brief Initialize a fade effect module with message queue
 *
 * Allocates and initializes a new fade effect instance with message queue support.
 *
 * @param config Configuration structure containing sample_rate, channels and format
 * @return Pointer to fade effect handle, or NULL on failure
 */
aml_fade_handle_t* aml_audio_fade_in_out_open(aml_audio_fade_io_config_t config);

/**
 * @brief Get the configuration from a fade effect handle
 *
 * Retrieves the current configuration (sample_rate, channels, format) from a fade effect instance.
 *
 * @param handle Fade effect handle returned by fade_in_out_open()
 * @param config Pointer to configuration structure to be filled
 * @return 0 on success, -1 on failure
 */
int aml_audio_fade_in_out_get_config(aml_fade_handle_t* handle, aml_audio_fade_io_config_t* config);

/**
 * @brief Trigger a fade-in/fade-out effect with the same duration for both fade-out and fade-in
 *
 * Schedules a fade effect to begin when the next audio data arrives.
 * The actual fade starts from the first call to fade_in_out_process() after this.
 *
 * @param handle Fade effect handle returned by fade_in_out_open()
 * @param fade_duration_ms Duration of both fade-out and fade-in effects in milliseconds
 * @return 0 on success, -1 on failure
 */
int aml_audio_fade_in_out_trigger(aml_fade_handle_t* handle, int fade_duration_ms);

/**
 * @brief Trigger a fade-in/fade-out effect with separate durations for silence, fade-out and fade-in
 *
 * Schedules a fade effect to begin when the next audio data arrives.
 * This allows different silence, fade-out and fade-in durations.
 *
 * @param handle Fade effect handle returned by fade_in_out_open()
 * @param silence_duration_ms Duration of silence phase in milliseconds
 * @param fade_out_duration_ms Duration of fade-out effect in milliseconds
 * @param fade_in_duration_ms Duration of fade-in effect in milliseconds
 * @return 0 on success, -1 on failure
 */
int aml_audio_fade_in_out_trigger_ex(aml_fade_handle_t* handle, int silence_duration_ms, int fade_out_duration_ms, int fade_in_duration_ms);

/**
 * @brief Process audio data with fade effect
 *
 * Applies fade effect to the provided audio data based on current state
 * and elapsed time. This is the main processing function.
 *
 * @param handle Fade effect handle returned by fade_in_out_open()
 * @param data Pointer to audio data buffer
 * @param channels Number of audio channels in data (can change from open time)
 * @param format Audio data format (can change from open time)
 * @param frames Number of audio frames to process
 * @return 0 on success, -1 on failure
 */
int aml_audio_fade_in_out_process(aml_fade_handle_t* handle, void* data, int channels, int format, int frames);

/**
 * @brief Close and free fade effect module
 *
 * Releases all resources associated with a fade effect instance.
 *
 * @param handle Fade effect handle returned by fade_in_out_open()
 */
void aml_audio_fade_in_out_close(aml_fade_handle_t* handle);


/**
 * @brief Set callback for fade state changes
 *
 * Sets a callback function to be notified when fade state changes occur.
 * This can be used to trigger actions when fade-out or fade-in completes.
 *
 * @param handle Fade effect handle
 * @param callback Callback function (can be NULL to remove callback)
 * @param user_data User data passed to callback function
 */
void aml_audio_fade_set_callback(aml_fade_handle_t* handle,
                                 void (*callback)(void* user_data, audio_msg_type_t type, int value),
                                 void* user_data);

/**
 * @brief Type for effect state update function
 *
 * Function pointer type for updating effect states when fade state changes.
 * This allows the fade module to update effect states without directly
 * depending on the effect implementation details.
 */
typedef void (*aml_fade_effect_update_func)(void* context);

/**
 * @brief Set effect state update function
 *
 * Sets a function to be called when fade state changes require
 * effect state updates (e.g., enabling/disabling effects after fade-out).
 *
 * @param handle Fade effect handle
 * @param update_func Function to call for effect state updates (can be NULL)
 * @param context Context passed to the update function
 */
void aml_audio_fade_set_effect_update_func(aml_fade_handle_t* handle,
                                          aml_fade_effect_update_func update_func,
                                          void* context);

/**
 * @brief Handle fade-out completion via command worker
 *
 * This function is called by aml_audio_command_worker when processing
 * fade-out done messages. It triggers effect state updates and callbacks.
 *
 * @param handle Fade effect handle
 */
void aml_audio_fade_handle_out_done(aml_fade_handle_t* handle);

/**
 * @brief Handle fade-in completion via command worker
 *
 * This function is called by aml_audio_command_worker when processing
 * fade-in done messages. It triggers callbacks.
 *
 * @param handle Fade effect handle
 */
void aml_audio_fade_handle_in_done(aml_fade_handle_t* handle);

/**
 * @brief Set user context for external access
 *
 * Sets a user context that can be used by the fade effect to access
 * external resources (e.g., audio device for command worker integration).
 *
 * @param handle Fade effect handle
 * @param context User context (can be NULL)
 */
void aml_audio_fade_set_user_context(aml_fade_handle_t* handle, void* context);

/**
 * @brief Get user context for external access
 *
 * Retrieves the user context previously set with aml_audio_fade_set_user_context.
 *
 * @param handle Fade effect handle
 * @return User context or NULL if not set
 */
void* aml_audio_fade_get_user_context(aml_fade_handle_t* handle);

#ifdef __cplusplus
}
#endif

#endif /* __AML_EFFECT_FADE_IN_OUT_H__ */
