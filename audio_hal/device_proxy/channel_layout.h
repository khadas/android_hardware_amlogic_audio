/*
 * Copyright (C) 2025 Amlogic Corporation.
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

#ifndef _CHANNEL_LAYOUT_H_
#define _CHANNEL_LAYOUT_H_

/**
 * @brief init default remap info
 * @param info to init default
 * @return 0:success, < 0: fail
 */
int init_default_remap_info(struct ch_remap_info *info);

/**
 * @brief update remap info if src_ch or sink_ch change
 * @param 0 remap info to update
 * @param 1 source channel number
 * @param 2 sink channel number
 * @return 0:success, < 0: fail
 */
int check_update_remap_info(struct ch_remap_info *info, int src_ch, int sink_ch);

/**
 * @brief dump remap info
 * @param 0 info to dump
 * @param 1 fd to dump into
 * @return 0:success, < 0: fail
 */
int dump_remap_info(struct ch_remap_info *info, int fd);

/**
 * @brief update speaker channel layout by KV pair
 * @param 0 info to update
 * @param 1 KV pair to update
 * @return 0:success, < 0: fail
 */
int set_speakers_channel_layout(struct ch_remap_info *info, struct str_parms *parms);

/**
 * @brief update speaker data copy method by KV pair
 * @param 0 info to update
 * @param 1 KV pair to update copy method
 * @return 0:success, < 0: fail
 */
int set_speakers_data_copy(struct ch_remap_info *info, struct str_parms *parms);

/**
 * @brief update speaker each channel layout by KV pair
 * @param 0 info to update
 * @param 1 KV pair to update
 * @return 0:success, < 0: fail
 */
int set_speakers_each_channel_layout(struct ch_remap_info *info, struct str_parms *parms);

#endif //_CHANNEL_LAYOUT_H_
