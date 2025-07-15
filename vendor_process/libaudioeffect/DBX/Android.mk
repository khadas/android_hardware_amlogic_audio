ifeq ($(shell test $(PLATFORM_SDK_VERSION) -gt 33 && echo OK),OK)
LOCAL_CFLAGS += -DANDROID_PLATFORM_SDK_VERSION=$(PLATFORM_SDK_VERSION)
include $(call all-subdir-makefiles)
endif