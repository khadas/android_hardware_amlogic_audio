LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE_TAGS := optional

LOCAL_ARM_MODE := arm

LOCAL_MODULE := libvirtualx

LOCAL_SHARED_LIBRARIES := \
    libcutils \
    libdl \
    libutils \
    libamaudioutils \
    libamaudioutils_boot \
    libsystemcontrolservice \
    vendor.amlogic.hardware.systemcontrol-V1-ndk \

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH) \
    vendor/amlogic/frameworks/av/libaudioeffect/Utility \
    hardware/amlogic/audio/utils/ini/include \
    hardware/amlogic/audio/utils/include \
    hardware/amlogic/audio/decoder/include \
    hardware/libhardware/include/hardware \
    hardware/libhardware/include \
    hardware/amlogic/audio/vendor_process/include \
    system/media/audio/include \
    system/core/libutils/include \
    hardware/amlogic/audio/vendor_process/libaudioeffect/Utility \

ifeq ($(BOARD_AUDIO_EFFECT_DTS_VX_VERSION), v2)
    LOCAL_SRC_FILES := Virtualx.cpp \

    LOCAL_SRC_FILES += ../Utility/AudioFade.c
else
    LOCAL_SRC_FILES := Virtualx_v4.cpp
endif

LOCAL_STATIC_LIBRARIES := \
    libamleffectiniutils \

LOCAL_CFLAGS += -O2
LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_VERSION=$(PLATFORM_SDK_VERSION)

LOCAL_LDLIBS   +=  -llog
ifeq ($(shell test $(PLATFORM_SDK_VERSION) -ge 26 && echo OK),OK)
LOCAL_PROPRIETARY_MODULE := true
endif

LOCAL_MODULE_RELATIVE_PATH := soundfx
LOCAL_LICENSE_KINDS := SPDX-license-identifier-Apache-2.0 legacy_proprietary
LOCAL_LICENSE_CONDITIONS := notice proprietary by_exception_only
include $(BUILD_SHARED_LIBRARY)

