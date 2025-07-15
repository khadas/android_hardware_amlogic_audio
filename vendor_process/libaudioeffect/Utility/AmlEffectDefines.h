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

#pragma once

#include <utils/String8.h>

using android::String8;

enum aml_effect_type_e {
    AML_EFFECT_BALANCE = 0,
    AML_EFFECT_HPEQ,
    AML_EFFECT_TREBLE_BASS,
    AML_EFFECT_VIRTUAL_SURROUND,
    AML_EFFECT_DPE,
    AML_EFFECT_DAP,
    AML_EFFECT_VIRTUALX,
    AML_EFFECT_DBX,
    AML_EFFECT_NUM_MIN = AML_EFFECT_BALANCE,
    AML_EFFECT_NUM_MAX = AML_EFFECT_DBX,
};

enum effect_stat_e {
    INVALID = -1,
    LOADED_OK =0,
    CREATED = 1,
    CONFIGURED,
    ENABLED,
    DISABLED,
    RELEASED,
};

static const String8 effect_type_name[] = {
    String8("effect_balance"),
    String8("effect_hpeq"),
    String8("effect_treble_bass"),
    String8("effect_virtual_surround"),
    String8("effect_dpe"),
    String8("effect_dap"),
    String8("effect_virtualx"),
    String8("effect_dbx"),
};
