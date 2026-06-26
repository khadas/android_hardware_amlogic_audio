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

/**
 * surround_layout.h
 *
 * Layout preset tables and layout helper utilities.
 */

#ifndef SURROUND_LAYOUT_H
#define SURROUND_LAYOUT_H

#include "surround_decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

int sdec_layout_validate(const SDEC_LayoutDesc *layout);

int sdec_layout_has_role(const SDEC_LayoutDesc *layout, SDEC_ChannelRole role);

#ifdef __cplusplus
}
#endif

#endif /* SURROUND_LAYOUT_H */
