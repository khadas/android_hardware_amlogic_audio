/*
 * Copyright (C) 2021 Amlogic Corporation.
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


#ifndef _AUDIO_MEDIASYNC_MANAGER_H_
#define _AUDIO_MEDIASYNC_MANAGER_H_

void aml_add_mediasync_info( void *pItem, int32_t id);
int aml_remove_mediasync_info(void *pItem);
void *aml_lookup_mediasync_handle( int32_t id);
void aml_add_mediasync_ref_count( int32_t id);

#endif