LOCAL_PATH:= $(call my-dir)

# build libamladecs so
include $(CLEAR_VARS)
LOCAL_SRC_FILES := \
    aml_dtshd_dec_api.c    \
    aml_dtsx_dec_api.c    \
    aml_ddp_dec_api.c    \
    aml_dec_api.c        \
    aml_aac_dec_api.c   \
    aml_mpeg_dec_api.c    \
    aml_pcm_dec_api.c \
    aml_dra_dec_api.c \
    aml_iec_passthrough_api.c \
    aml_mpegh_dec_api.c \
    aml_iamf_dec_api.c

LOCAL_SHARED_LIBRARIES := \
    libcutils \
    liblog \
    libutils \
    libamaudioutils \
    libamlparser \
    libalsautils \
    libamlresampler \
    libaudioutils \
    libamaudioutils_boot \
    libamltinyalsa \
    libamlmpeghiec

LOCAL_C_INCLUDES := \
   hardware/amlogic/audio/utils/tinyalsa/include \
   system/media/audio_utils/include \
   system/media/audio/include \
   $(LOCAL_PATH)/../utils/include \
   system/core/libion/include \
   system/core/include \
   hardware/libhardware/include \
   $(LOCAL_PATH)/include \
   $(LOCAL_PATH)/../utils/resampler/include \
   $(LOCAL_PATH)/../utils/speed/include \
   $(LOCAL_PATH)/../audio_hal \
   hardware/amlogic/audio//utils/mpegh_iec \
   hardware/amlogic/audio/utils/mpegh_iec/include \
   $(LOCAL_PATH)/../utils/parser/include \
   $(LOCAL_PATH)/../utils/cJSON \
   $(LOCAL_PATH)/../utils/pid_controller/include \
   $(LOCAL_PATH)/../utils/channel_map/include \
   hardware/amlogic/audio/vendor_process/libaudioeffect/Utility \

# add dolby ms12support
    LOCAL_CFLAGS += -DDOLBY_MS12_ENABLE
    LOCAL_CFLAGS += -DREPLACE_OUTPUT_BUFFER_WITH_CALLBACK
#by default, we compile V2,V1 is not used now. TBD
ifneq ($(TARGET_BUILD_DOLBY_MS12_V1), true)
    LOCAL_CFLAGS += -DMS12_V24_ENABLE
    LOCAL_C_INCLUDES += $(LOCAL_PATH)/libms12_v24/include \
    LOCAL_SHARED_LIBRARIES += libms12api_v24
else
    LOCAL_C_INCLUDES += $(LOCAL_PATH)/libms12/include \
    LOCAL_SHARED_LIBRARIES += libms12api
endif

LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_VERSION=$(PLATFORM_SDK_VERSION)
LOCAL_CFLAGS += -Werror -Wno-unused-label -Wno-unused-parameter
LOCAL_MODULE := libamladecs
LOCAL_MODULE_TAGS := optional
ifeq ($(shell test $(PLATFORM_SDK_VERSION) -ge 26 && echo OK),OK)
    LOCAL_PROPRIETARY_MODULE := true
endif
LOCAL_LICENSE_KINDS := SPDX-license-identifier-Apache-2.0
LOCAL_LICENSE_CONDITIONS := notice
include $(BUILD_SHARED_LIBRARY)
