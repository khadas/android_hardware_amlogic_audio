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

/**
 * @brief Bluetooth PLC(Packet Loss Concealment) structure
 */
struct aml_bt_plc {
    int16_t* window_buffer;      /* PLC window buffer: [History | Current | Future1] */
    int plc_extra_read_times;    // Count of extra read operations for packet loss detection (read one more time to analyze packet loss)
    long global_sample_count;    /* Global audio sample count */
    int valid_his;               /* Valid length of History frame */
    int valid_cur;               /* Valid length of Current frame */
    int valid_f1;                /* Valid length of Future1 frame */
    int fraction_ch;                /* Valid length of Future1 frame */
    adaptive_state_t plc_state;  /* PLC adaptive state machine */
};

/**
 * @brief  PLC main processing function
 * @param  bt_plc      Pointer to bt_plc context
 * @param  buffer  Audio data buffer
 * @param  bytes   Data length in bytes
 */
void plc_process(struct aml_bt_plc *bt_plc, void* buffer, size_t bytes, size_t frame_size);

/**
 * @brief  Deinitialize PLC module
 * @param  bt_plc      Pointer to bt_plc context
 */
void plc_bt_deinit(struct aml_bt_plc *bt_plc);

/**
 * @brief  Initialize Bluetooth-specific Recording PLC
 * @param  bt_plc      Pointer to bt_plc context
 * @param  bytes       Frame size in bytes
 * @param  fraction_ch Channel fraction for Bluetooth
 */
void plc_bt_init(struct aml_bt_plc *bt_plc, size_t bytes, int fraction_ch);

