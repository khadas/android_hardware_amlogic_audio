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

package amlaudiohaltest

import (
    "android/soong/android"
    "android/soong/cc"
)

func init() {
    android.RegisterModuleType("amlaudiohaltest_go_defaults", amlaudiohaltest_go_DefaultsFactory)
}

func amlaudiohaltest_go_Defaults(ctx android.LoadHookContext) {
    type props struct {
        Cflags []string
    }
    p := &props{}

    vconfig := ctx.Config().VendorConfig("amlogic_vendorconfig")
    board_compile_ver := vconfig.String("board_compile_version")
    if board_compile_ver == "aosp" {
        p.Cflags = append(p.Cflags, "-DAML_BOARD_COMPILE_AOSP_TYPE")
    }
    ctx.AppendProperties(p)
}

func amlaudiohaltest_go_DefaultsFactory() android.Module {
    module := cc.DefaultsFactory()
    android.AddLoadHook(module, amlaudiohaltest_go_Defaults)
    return module
}
