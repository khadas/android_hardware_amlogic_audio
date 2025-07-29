
// Copyright (C) 2025 Amlogic Corporation.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
package soundtriggeraidl

import (
    "android/soong/android"
    "android/soong/cc"
)

func init() {
    android.RegisterModuleType("soundtriggeraidl_go_defaults", soundtriggeraidl_go_DefaultsFactory)
}

func soundtriggeraidl_go_DefaultsFactory() (android.Module) {
    module := cc.DefaultsFactory()
    android.AddLoadHook(module, func(ctx android.LoadHookContext) {
        type props struct {
            Srcs []string
            Shared_libs []string
            Init_rc []string
            Vintf_fragments []string
        }

        p := &props{}
        vconfig := ctx.Config().VendorConfig("amlogic_vendorconfig")
        if (vconfig.Bool("enable_lowpower_hotword") == true) {
            p.Vintf_fragments = append(p.Vintf_fragments, "android.hardware.audio.service-aidl-soundtrigger.xml")
        }
        ctx.AppendProperties(p)
    })
    return module
}

