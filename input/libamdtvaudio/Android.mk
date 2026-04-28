# Copyright (C) 2011 The Android Open Source Project
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.



LOCAL_PATH := $(call my-dir)

# dtv audio related code

include $(CLEAR_VARS)
ifneq ($(BOARD_DISABLE_DVB_AUDIO), true)
    LOCAL_MODULE := libamdtvaudio
    LOCAL_MULTILIB := both
    ifeq ($(shell test $(PLATFORM_SDK_VERSION) -ge 26 && echo OK),OK)
        LOCAL_PROPRIETARY_MODULE := true
    endif
    ifeq ($(BOARD_ENABLE_DSP_FFV), true)
        LOCAL_CFLAGS += -DLOWPOWER_DSP_FFV
    endif
    #For android v aidl enable
    ifeq ($(AUDIOHAL_ENABLE_AIDL), true)
        LOCAL_CFLAGS += -DAUDIOHAL_ENABLE_AIDL
    endif
    ifeq ($(TARGET_BUILD_TYPE_SOUNDBAR), true)
        $(info "--- build product type soundbar ---")
        LOCAL_CFLAGS += -DPRODUCT_SOUNDBAR
    endif  #end TARGET_BUILD_TYPE_SOUNDBAR
    #For audio content recognize
    LOCAL_CFLAGS += -DENABLE_AML_ACR
    #For DTS VX version selected
    ifeq ($(BOARD_AUDIO_EFFECT_DTS_VX_VERSION), v2)
    else
    LOCAL_CFLAGS += -DDTS_VX_V4_ENABLE
    endif

    ### Automotive audio hal impl ###
    ifeq ($(PRODUCT_TYPE), car)
    LOCAL_CFLAGS += -DENABLE_AUTOMOTIVE_AUDIO_FUNCTION
    endif

    LOCAL_CFLAGS += -DENABLE_DVB_PATCH
    LOCAL_CFLAGS += -DDOLBY_MS12_ENABLE
    LOCAL_SRC_FILES += dtv_patch.c \
                       dtv_patch_utils.c \
                       dtv_patch_dtvsync.c \
                       dtv_patch_hal_avsync.c \

    LOCAL_C_INCLUDES += \
            vendor/amlogic/common/mediahal_sdk/include \
            hardware/amlogic/audio/utils/tinyalsa/include \
            system/media/audio_utils/include \
            system/media/alsa_utils/include \
            system/media/audio/include \
            system/core/libion/include \
            system/core/include \
            hardware/libhardware/include \
            hardware/amlogic/audio/input/libamdtvaudio/include \
            hardware/amlogic/audio/input/libamdtvaudio/dtv_audio_utils/sync \
            hardware/amlogic/audio/decoder/include \
            hardware/amlogic/audio/utils/include \
            hardware/amlogic/audio/utils/speed/include \
            hardware/amlogic/audio/utils/parser/include \
            hardware/amlogic/audio/utils/cJSON \
            hardware/amlogic/audio/utils/resampler/include \
            hardware/amlogic/audio/audio_hal \
            hardware/amlogic/audio/input/include \
            hardware/amlogic/audio/utils/pid_controller/include \
            hardware/amlogic/audio/input/libamdtvaudio/dtv_audio_utils/audio_read_api \
            hardware/amlogic/audio/utils/channel_map/include \
            hardware/amlogic/audio/vendor_process/libaudioeffect/Utility \
            hardware/amlogic/audio/utils/mixer/include

    LOCAL_SHARED_LIBRARIES := \
        libcutils liblog libutils\
        libaudioutils   \
        libamaudioutils \
        libamladecs \
        libamlparser \
        libdvbaudioutils \
        libamltinyalsa \
        audio.primary.amlogic

    ifneq ($(TARGET_BUILD_DOLBY_MS12_V1), true)
        LOCAL_CFLAGS += -DMS12_V24_ENABLE
        LOCAL_C_INCLUDES += $(LOCAL_PATH)/../../decoder/libms12_v24/include
        ifeq ($(PRODUCT_DISABLE_MS12), true)
            LOCAL_CFLAGS += -DAUDIO_HAL_DISABLE_MS12
        else
            LOCAL_SHARED_LIBRARIES += libms12api_v24
        endif
    else
        LOCAL_C_INCLUDES += $(LOCAL_PATH)/../../decoder/libms12_v1/include
        LOCAL_SHARED_LIBRARIES += libms12api
    endif

    LOCAL_MODULE_TAGS := optional
    LOCAL_CFLAGS += -Werror
    #LOCAL_CFLAGS += -Wall -Wunknown-pragmas
    LOCAL_LDLIBS  +=  -llog
    LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_VERSION=$(PLATFORM_SDK_VERSION)
    ifdef PLATFORM_SDK_EXTENSION_VERSION
        LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_EXTENSION_VERSION=$(PLATFORM_SDK_EXTENSION_VERSION)
    else
        LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_EXTENSION_VERSION=1
    endif

    ifneq ($(TARGET_BUILD_VARIANT),user)
        LOCAL_CFLAGS += -DDEBUG_VOLUME_CONTROL
    endif

    ifeq ($(strip $(TARGET_WITH_TV_AUDIO_MODE)),true)
        LOCAL_CFLAGS += -DTV_AUDIO_OUTPUT
    else
        $(info "---------ott audio mode, compiler configure 2 channels output by default--------")
    endif

    LOCAL_CFLAGS += -DSUPPORT_KARAOKE
    LOCAL_LICENSE_KINDS := SPDX-license-identifier-Apache-2.0 SPDX-license-identifier-BSD
    LOCAL_LICENSE_CONDITIONS := notice
    include $(BUILD_SHARED_LIBRARY)
endif
include $(call all-makefiles-under,$(LOCAL_PATH))

