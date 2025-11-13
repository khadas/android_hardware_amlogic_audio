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

ifeq ($(strip $(BOARD_ALSA_AUDIO)),tiny)

    LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := libnano
LOCAL_LICENSE_KINDS := SPDX-license-identifier-Apache-2.0 SPDX-license-identifier-BSD
LOCAL_LICENSE_CONDITIONS := notice
ifeq ($(shell test $(PLATFORM_SDK_VERSION) -ge 35 && echo OK),OK)
LOCAL_SRC_FILES_arm := ../bt_voice/nano/32_16k/libnano.so
LOCAL_SRC_FILES_arm64 := ../bt_voice/nano/64_16k/libnano.so
else
LOCAL_SRC_FILES_arm := ../bt_voice/nano/32/libnano.so
LOCAL_SRC_FILES_arm64 := ../bt_voice/nano/64/libnano.so
endif
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_OWNER := nanosic
LOCAL_MODULE_SUFFIX := .so
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_PROPRIETARY_MODULE := true
LOCAL_MODULE_TARGET_ARCH:= arm arm64
LOCAL_MULTILIB := both
LOCAL_SHARED_LIBRARIES := libcutils liblog libutils

include $(BUILD_PREBUILT)

# The default audio HAL module, which is a stub, that is loaded if no other
# device specific modules are present. The exact load order can be seen in
# libhardware/hardware.c
#
# The format of the name is audio.<type>.<hardware/etc>.so where the only
# required type is 'primary'. Other possibilities are 'a2dp', 'usb', etc.
	include $(CLEAR_VARS)

    LOCAL_MODULE := audio.primary.amlogic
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

    LOCAL_MODULE_RELATIVE_PATH := hw

    LOCAL_SRC_FILES := \
        audio_hw.c \
        audio_hw_resource_mgr.c \
        aml_audio_command_worker.c \
        aml_audio_command_worker_handler.c \
        ../input/tv_patch.c \
        ../input/tv_patch_avsync.c \
        ../input/tv_patch_ctrl.c \
        ../input/tv_patch_format_parser.c \
        ../input/hdmirx_utils.c  \
        ../input/component_picture_mode.c \
        ../input/component_noise_gate.c \
        ../input/device_patch.c \
        ../input/tv_private_object.c \
        ../input/dtv_private_object.c \
        ../input/device_patch_mgr.c \
        ../input/audio_locker.c \
        ../input/audio_clk_synchronizer.c \
        aml_hfp.c \
        audio_hw_utils.c \
        audio_hwsync.c \
        audio_mpegh.cpp \
        audio_hw_profile.c \
        alsa_manager.c \
        audio_bt_hw.cpp \
        audio_bt_hal.cpp \
        aml_audio_stream.c \
        alsa_config_parameters.c \
        spdif_encoder_api.c \
        dolby_lib_api.c \
        amlAudioMixer.c \
        audio_port.c \
        aml_audio_timer.c \
        audio_virtual_buf.c \
        aml_mmap_audio.c \
        aml_audio_ms12_bypass.c \
        aml_audio_delay.c \
        aml_audio_spdifout.c \
        aml_audio_ms12_sync.c \
        ../vendor_process/audio_post_process.cpp \
        ../vendor_process/AmlEffectInfo.cpp \
        ../vendor_process/aml_audio_peq.c \
        ../vendor_process/aml_volume_ease.c \
        ../aml_aq_hw/audio_eq_drc_compensation.c \
        ../aml_aq_hw/audio_eq_drc_parser.c \
        ../aml_aq_hw/ini/dictionary.c \
        ../aml_aq_hw/ini/iniparser.c \
        earc_utils.c \
        aml_audio_ms12_render.c \
        aml_audio_nonms12_render.c \
        karaoke_manager.c \
        audio_usb_hal.c \
        aml_config_data.c \
        aml_audio_scaletempo.c \
        aml_audio_output.c \
        audio_dummy_streamout.c \
        aml_stream_manager.c \
        aml_parser_manager.c \
        aml_audio_device_manager.cpp \
        audio_ms12_continuous_standby.c \
        aml_volume_shaper.c \
        aml_hwmixer_manager.c \
        aml_effect.cpp \
        ../vendor_process/libaudioeffect/Utility/AmlLegacyEffect.cpp \
        ../vendor_process/libaudioeffect/FadeInOut/fade_in_out.c \
        ../input/atv_tuner_hal_audio_wrapper.c \
        aml_avsync_sampler.c \
        device_proxy/alsa_proxy_manager.c \
        device_proxy/channel_layout.c

    LOCAL_C_INCLUDES += \
        system/media/audio_utils/include \
        system/media/audio_effects/include \
        system/media/audio_route/include \
        system/memory/libion/kernel-headers/linux \
        system/core/libion/include \
        system/core/include \
        system/libfmq/include \
        system/media/alsa_utils/include \
        hardware/libhardware/include \
        hardware/libhardware/include_vendor \
        $(LOCAL_PATH)/../utils \
        $(LOCAL_PATH)/../utils/include \
        $(LOCAL_PATH)/../utils/ini/include \
        $(LOCAL_PATH)/../rcaudio \
        $(LOCAL_PATH)/../aml_aq_hw \
        $(LOCAL_PATH)/../aml_aq_hw/ini \
        $(LOCAL_PATH)/../utils/cJSON \
        $(LOCAL_PATH)/../utils/pid_controller/include \
        hardware/amlogic/audio/aml_adecs/include \
        hardware/amlogic/audio/utils/speed/include \
        hardware/amlogic/audio/utils/resampler/include \
        hardware/amlogic/audio/utils/parser/include \
        hardware/amlogic/audio/vendor_process/libaudioeffect/VirtualX \
        hardware/amlogic/audio/vendor_process/include \
        hardware/amlogic/audio/input/include \
        hardware/amlogic/audio/decoder/include \
        hardware/amlogic/audio/utils/mixer/include \
        hardware/amlogic/audio/utils/surround_decoder \
        external/tinyalsa_new/include \
        $(LOCAL_PATH)/../utils/channel_map/include \
        hardware/amlogic/audio/vendor_process/libaudioeffect/Utility \
        $(LOCAL_PATH)/../hwsync/include

    LOCAL_SRC_FILES += \
        ../vendor_process/libaudioeffect/AI/ai_core/src/ai_audio_core.cpp \
        ../vendor_process/libaudioeffect/AI/ai_core/src/ai_audio_aiaq.cpp \
        ../vendor_process/libaudioeffect/AI/ai_core/src/ai_audio_aloop_record.cpp \
        ../vendor_process/libaudioeffect/AI/ai_core/src/ai_audio_enhancement.cpp \
        ../vendor_process/libaudioeffect/AI/ai_core/src/ai_audio_vocal_isolate.cpp \
        ../vendor_process/libaudioeffect/AI/ai_core/src/ai_audio_loudness.cpp \
        ../vendor_process/libaudioeffect/AI/wrappers/audio_aiaq/aml_audio_aiaq.c \
        ../vendor_process/libaudioeffect/AI/wrappers/audio_aloop_record/aml_audio_aloop_record.c \
        ../vendor_process/libaudioeffect/AI/wrappers/audio_enhancement/aml_audio_enhancement.c \
        ../vendor_process/libaudioeffect/AI/wrappers/audio_loudness/aml_audio_loudness.c \
        ../vendor_process/libaudioeffect/AI/wrappers/audio_vocal_isolate/aml_audio_vocal_isolate.c

    LOCAL_C_INCLUDES += \
        hardware/amlogic/audio/vendor_process/libaudioeffect/AI/iva_alg_interface \
        hardware/amlogic/audio/vendor_process/include \
        hardware/amlogic/audio/vendor_process/libaudioeffect/AI/ai_core/include \
        hardware/amlogic/audio/vendor_process/libaudioeffect/AI/wrappers/audio_aiaq \
        hardware/amlogic/audio/vendor_process/libaudioeffect/AI/wrappers/audio_aloop_record \
        hardware/amlogic/audio/vendor_process/libaudioeffect/AI/wrappers/audio_enhancement \
        hardware/amlogic/audio/vendor_process/libaudioeffect/AI/wrappers/audio_loudness \
        hardware/amlogic/audio/vendor_process/libaudioeffect/AI/wrappers/audio_vocal_isolate

    LOCAL_LDFLAGS_arm += $(LOCAL_PATH)/../aml_aq_hw/lib_aml_ng.a
    LOCAL_LDFLAGS_arm += $(LOCAL_PATH)/../aml_aq_hw/Amlogic_EQ_Param_Generator.a
    LOCAL_LDFLAGS_arm += $(LOCAL_PATH)/../aml_aq_hw/Amlogic_DRC_Param_Generator.a
    LOCAL_LDFLAGS_arm64 += $(LOCAL_PATH)/../aml_aq_hw/Amlogic_EQ_Param_Generator64.a
    LOCAL_LDFLAGS_arm64 += $(LOCAL_PATH)/../aml_aq_hw/Amlogic_DRC_Param_Generator64.a
    LOCAL_LDFLAGS_arm64 += $(LOCAL_PATH)/../aml_aq_hw/lib_aml_ng64.a

    LOCAL_SHARED_LIBRARIES := \
        liblog libcutils libtinyalsav2 \
        libaudioutils libdl libaudioroutev2 libutils \
        libdroidaudiospdif libamaudioutils libamaudioutils_boot \
        libnano \
        libion \
        libamladecs \
        libamlresampler \
        libamlparser \
        libamlspeed \
        libalsautilsv2 \
        libdmabufheap \
        android.hardware.bluetooth.audio-V4-ndk \
        libbluetooth_audio_session_aidl \
        libbinder_ndk \
        libbase \
        libfmq \
        libamlaudiomixer \
        libaudiofoundation \
        libprocessgroup \
        libamlchannelmap \
        libsystemcontrolservice \
        vendor.amlogic.hardware.systemcontrol-V1-ndk

AML_BOARD_COMPILE_AOSP_TYPE := false
ifeq ($(BOARD_COMPILE_ATV),false)
    AML_BOARD_COMPILE_AOSP_TYPE := true
else ifeq ($(BOARD_COMPILE_VERSION),aosp)
    AML_BOARD_COMPILE_AOSP_TYPE := true
else ifeq ($(wildcard vendor/google_gtvs),)
    AML_BOARD_COMPILE_AOSP_TYPE := true
endif

ifeq ($(AML_BOARD_COMPILE_AOSP_TYPE),true)
    LOCAL_CFLAGS += -DAML_BOARD_COMPILE_AOSP_TYPE
    LOCAL_SHARED_LIBRARIES += android.media.audio-aconfig-cc
endif

    LOCAL_STATIC_LIBRARIES += \
        libAudioSignalProcess \
        libamleffectiniutils \

    LOCAL_SRC_FILES += \
        ../hwsync/audio_hwsync_wrap.c \
        ../hwsync/audio_mediasync_wrap.c \
        ../hwsync/audio_mediasync_manager.c \
        ../hwsync/audio_hwsync_utils.c

    ifneq ($(BOARD_DISABLE_DVB_AUDIO), true)
        LOCAL_CFLAGS += -DENABLE_DVB_PATCH
        LOCAL_C_INCLUDES += \
            hardware/amlogic/audio/input/libamdtvaudio/include
        LOCAL_SRC_FILES += \
           ../input/dtv_audio_wrapper.c
    endif

    LOCAL_C_INCLUDES += \
        vendor/amlogic/common/mediahal_sdk/include \

    ifeq ($(BOARD_ENABLE_DSP_FFV), true)
        LOCAL_C_INCLUDES += vendor/amlogic/common/dsp/dsp_util/include
        LOCAL_SHARED_LIBRARIES += sound_trigger.primary.amlogic
        LOCAL_SRC_FILES += \
            audio_hw_ffv.c
    endif

#For audio content recognize
LOCAL_CFLAGS += -DENABLE_AML_ACR

#For DTS VX version selected
ifeq ($(BOARD_AUDIO_EFFECT_DTS_VX_VERSION), v2)
else
    LOCAL_CFLAGS += -DDTS_VX_V4_ENABLE
endif

AML_AUDIO_PROFILE := false
ifeq ($(AML_AUDIO_PROFILE), true)
    LOCAL_CFLAGS += -DENABLE_AML_AUDIO_PROFILE
endif

### Automotive audio hal impl ###
ifeq ($(PRODUCT_TYPE), car)
        LOCAL_CFLAGS += -DENABLE_AUTOMOTIVE_AUDIO_FUNCTION

        LOCAL_SRC_FILES += ../automotive/bus_stream_out.c \
                           ../automotive/bus_mix_playback_handler.c \
                           ../automotive/playback_handler_base.c \
                           ../automotive/bus_submix_core.c \

        LOCAL_C_INCLUDES += \
                hardware/amlogic/audio/automotive \

endif
### end ###

LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_VERSION=$(PLATFORM_SDK_VERSION)
ifdef PLATFORM_SDK_EXTENSION_VERSION
    LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_EXTENSION_VERSION=$(PLATFORM_SDK_EXTENSION_VERSION)
else
    LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_EXTENSION_VERSION=1
endif

    LOCAL_MODULE_TAGS := optional
    LOCAL_CFLAGS += -Werror
ifneq ($(TARGET_BUILD_VARIANT),user)
    LOCAL_CFLAGS += -DDEBUG_VOLUME_CONTROL
endif

ifeq ($(strip $(TARGET_WITH_TV_AUDIO_MODE)),true)
LOCAL_CFLAGS += -DTV_AUDIO_OUTPUT
else
$(info "---------ott audio mode, compiler configure 2 channels output by default--------")

endif
    #LOCAL_CFLAGS += -Wall -Wunknown-pragmas

LOCAL_CFLAGS += -DSUPPORT_KARAOKE

#add dolby ms12support
    LOCAL_CFLAGS += -DDOLBY_MS12_ENABLE
    LOCAL_CFLAGS += -DREPLACE_OUTPUT_BUFFER_WITH_CALLBACK

#by default, we compile V2,V1 is not used now. TBD
    LOCAL_SRC_FILES += audio_hw_ms12_common.c
ifneq ($(TARGET_BUILD_DOLBY_MS12_V1), true)
    LOCAL_CFLAGS += -DMS12_V24_ENABLE
    LOCAL_C_INCLUDES += hardware/amlogic/audio/decoder/libms12_v24/include
ifeq ($(PRODUCT_DISABLE_MS12), true)
    LOCAL_SRC_FILES += audio_hw_ms12_dummy.c
    LOCAL_CFLAGS += -DAUDIO_HAL_DISABLE_MS12
else
    LOCAL_SRC_FILES += audio_hw_ms12_v2.c \
                       audio_hw_ms12_expand.c \
                       audio_hw_ms12_expand_app.c \
                       aml_audio_ms12_sdec.c
    LOCAL_SHARED_LIBRARIES += libms12api_v24
endif
endif

#For atom project
ifeq ($(strip $(TARGET_BOOTLOADER_BOARD_NAME)), atom)
    LOCAL_CFLAGS += -DIS_ATOM_PROJECT
    LOCAL_SRC_FILES += \
        ../vendor_process/audio_aec_process.cpp
    LOCAL_C_INCLUDES += \
        $(TOPDIR)vendor/harman/atom/google_aec \
        $(TOPDIR)vendor/harman/atom/harman_api
    LOCAL_SHARED_LIBRARIES += \
        libgoogle_aec libharman_api
endif

#For ATV Far Field AEC
ifeq ($(BOARD_ENABLE_FAR_FIELD_AEC), true)
    LOCAL_CFLAGS += -DENABLE_AEC_APP
    LOCAL_SRC_FILES += \
        ../vendor_process/audio_aec.c \
        ../vendor_process/fifo_wrapper.cpp
endif

# AML_ASYNC_WRITE_COMPRESS_ENABLE = true
ifeq ($(AML_ASYNC_WRITE_COMPRESS_ENABLE), true)
    LOCAL_CFLAGS += -DAML_ASYNC_WRITE_COMPRESS_ENABLE
    LOCAL_C_INCLUDES += external/zlib
    LOCAL_SHARED_LIBRARIES += libz
endif

    LOCAL_LICENSE_KINDS := SPDX-license-identifier-Apache-2.0 SPDX-license-identifier-BSD
    LOCAL_LICENSE_CONDITIONS := notice
    include $(BUILD_SHARED_LIBRARY)

endif # BOARD_ALSA_AUDIO

include $(call all-makefiles-under,$(LOCAL_PATH))
