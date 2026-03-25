LOCAL_PATH:= $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE_TAGS := optional

LOCAL_MODULE:= libvirtualsurround

LOCAL_SHARED_LIBRARIES := \
    libcutils \
    libdl \
    libutils \
    libaudioutils \
    libamaudioutils \
    libamaudioutils_boot \
    libsystemcontrolservice \
    vendor.amlogic.hardware.systemcontrol-V1-ndk \

LOCAL_STATIC_LIBRARIES := \
    libmusicbundle \
    libamleffectiniutils \

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH) \
    frameworks/av/media/libeffects/lvm/lib/Common/lib \
    frameworks/av/media/libeffects/lvm/lib/Common/src \
    frameworks/av/media/libeffects/lvm/lib/StereoWidening/lib \
    frameworks/av/media/libeffects/lvm/lib/StereoWidening/src \
    hardware/amlogic/audio/utils/ini/include \
    hardware/libhardware/include/hardware \
    hardware/libhardware/include \
    hardware/amlogic/audio/vendor_process/include \
    system/media/audio/include \
    system/media/audio_utils/include \
    hardware/amlogic/audio/vendor_process/libaudioeffect/Utility \

LOCAL_SRC_FILES += Virtualsurround.cpp

LOCAL_LDLIBS   +=  -llog
ifeq ($(shell test $(PLATFORM_SDK_VERSION) -ge 26 && echo OK),OK)
LOCAL_PROPRIETARY_MODULE := true
endif

LOCAL_MODULE_RELATIVE_PATH := soundfx
LOCAL_LICENSE_KINDS := SPDX-license-identifier-Apache-2.0 legacy_proprietary
LOCAL_LICENSE_CONDITIONS := notice proprietary by_exception_only

include $(BUILD_SHARED_LIBRARY)
