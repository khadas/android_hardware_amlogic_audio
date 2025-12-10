/*
 * Copyright (C) 2024 Amlogic Corporation.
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

#define LOG_TAG "audio_truehd_parser"
#include <stdlib.h>
#include <string.h>
#include <cutils/log.h>
#include "aml_audio_truehdparser.h"
#include "aml_malloc_debug.h"
#include "aml_dump_debug.h"

/* * MLP/TrueHD Access Unit specification:
 * Max AU size is 0xFFF words = 8190 bytes.
 * We use a larger buffer to hold multiple frames and handle sync searching.
 */
#define MAX_AU_SIZE          (8190)
#define INTERNAL_BUF_SIZE    (MAX_AU_SIZE * 8)

enum PARSER_STATE {
    PARSER_SYNCING = 0,
    PARSER_SYNCED  = 1,
};

struct aml_truehd_parser {
    uint8_t *buf;          /* Internal linear buffer */
    int32_t buf_remain;    /* Total valid data bytes currently in buffer */
    uint32_t status;       /* Sync status: 0 for SYNCING, 1 for SYNCED */
};

/**
 * Open the TrueHD parser.
 * Allocates handle and internal buffer.
 */
int aml_truehd_parser_open(void **pparser_handle) {
    struct aml_truehd_parser *handle = (struct aml_truehd_parser *)aml_audio_calloc(1, sizeof(struct aml_truehd_parser));
    if (!handle) return -1;

    handle->buf = (uint8_t *)aml_audio_calloc(1, INTERNAL_BUF_SIZE);
    if (!handle->buf) {
        free(handle);
        return -1;
    }

    handle->buf_remain = 0;
    handle->status = PARSER_SYNCING;
    *pparser_handle = handle;
    return 0;
}


/**
 * Internal helper to consume data from the beginning of the buffer.
 * Shifts the remaining data to the front using memmove.
 */
static void consume_buffer(struct aml_truehd_parser *handle, int32_t size) {
    if (size <= 0) return;
    if (size >= handle->buf_remain) {
        handle->buf_remain = 0;
    } else {
        memmove(handle->buf, handle->buf + size, handle->buf_remain - size);
        handle->buf_remain -= size;
    }
}

/**
 * API: Add raw bytes to parser's internal buffer.
 * Caller should push all received data here.
 * Returns the number of bytes actually accepted.
 */
int aml_truehd_parser_add_data(void *parser_handle, const void *in_buffer, int32_t numBytes) {
    struct aml_truehd_parser *handle = (struct aml_truehd_parser *)parser_handle;
    if (!in_buffer || numBytes <= 0) return 0;

    int32_t free_space = INTERNAL_BUF_SIZE - handle->buf_remain;
    int32_t copy_now = (numBytes < free_space) ? numBytes : free_space;

    if (copy_now < numBytes) {
        ALOGE("Parser buffer overflow! Discarding %d bytes", numBytes - copy_now);
    }

    memcpy(handle->buf + handle->buf_remain, in_buffer, copy_now);
    handle->buf_remain += copy_now;
    return copy_now;
}

/**
 * API: Pull a complete frame from the buffer.
 * Returns 0 if a frame is found, -1 otherwise.
 * output_buf points to the internal buffer; do not free it.
 */
int aml_truehd_parser_process(
    void *parser_handle,
    void **output_buf,
    int32_t *out_size)
{
    struct aml_truehd_parser *handle = (struct aml_truehd_parser *)parser_handle;
    *output_buf = NULL;
    *out_size = 0;

    /* Need at least 8 bytes to check AU header and Major Sync */
    while (handle->buf_remain >= 8) {
        if (handle->status == PARSER_SYNCING) {
            int32_t sync_offset = -1;
            /* * Search for Major Sync word (0xF8 72 6F BA/BB).
             * According to MLP spec, sync word starts at the 5th byte (index 4) of an AU.
             */
            for (int32_t i = 4; i <= (handle->buf_remain - 4); i++) {
                if (handle->buf[i] == 0xF8 && handle->buf[i+1] == 0x72 &&
                    handle->buf[i+2] == 0x6F && (handle->buf[i+3] & 0xFE) == 0xBA) {
                    sync_offset = i;
                    break;
                }
            }

            if (sync_offset >= 4) {
                /* Found Major Sync. Backtrack 4 bytes to find AU Header. */
                consume_buffer(handle, sync_offset - 4);
                handle->status = PARSER_SYNCED;
            } else {
                /* * Sync not found. Keep last 7 bytes to avoid splitting a sync word across calls.
                 * Discard the rest.
                 */
                consume_buffer(handle, handle->buf_remain - 7);
                return -1;
            }
        }

        if (handle->status == PARSER_SYNCED) {
            /* * Read 12-bit AU length.
             * Length is in words (16-bit), so multiply by 2 for bytes.
             */
            int32_t frame_size = (((handle->buf[0] << 8) | handle->buf[1]) & 0xFFF) * 2;

            if (frame_size < 8 || frame_size > MAX_AU_SIZE) {
                /* Invalid frame size. Drop header and re-sync. */
                consume_buffer(handle, 2);
                handle->status = PARSER_SYNCING;
                continue;
            }

            if (handle->buf_remain >= frame_size) {
                /* Success: found a complete Access Unit */
                *output_buf = handle->buf;
                *out_size = frame_size;
                return 0;
            } else {
                /* Not enough data for a full frame. Wait for more add_data calls. */
                return -1;
            }
        }
    }

    return -1;
}

/**
 * API: Acknowledge the consumption of the last frame.
 * Caller MUST call this after processing the frame provided by aml_truehd_parser_process.
 */
void aml_truehd_parser_acknowledge(void *parser_handle, int32_t size) {
    struct aml_truehd_parser *handle = (struct aml_truehd_parser *)parser_handle;
    /* After processing, move the internal pointer to the next frame */
    consume_buffer(handle, size);
    /* Option: we can keep status as SYNCED to check next AU header directly */
}


/* --- API: Reset --- */
/**
 * Resets the parser state and clears all cached data in the internal buffer.
 * Should be called during Seek, Stream Switch, or Flush.
 */
void aml_truehd_parser_reset(void *parser_handle) {
    struct aml_truehd_parser *handle = (struct aml_truehd_parser *)parser_handle;
    if (handle) {
        handle->buf_remain = 0;
        handle->status = PARSER_SYNCING;
        /* Optional: Zero out the buffer for safety */
        // memset(handle->buf, 0, INTERNAL_BUF_SIZE);
        ALOGI("TrueHD parser reset");
    }
}


/**
 * Close and free the parser resources.
 */
int aml_truehd_parser_close(void *parser_handle) {
    struct aml_truehd_parser *handle = (struct aml_truehd_parser *)parser_handle;
    if (handle) {
        if (handle->buf) aml_audio_free(handle->buf);
        aml_audio_free(handle);
    }
    return 0;
}

