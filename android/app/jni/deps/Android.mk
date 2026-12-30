# libcurl and mbedTLS, built for each ABI by android/build-deps.sh
LOCAL_PATH := $(call my-dir)
D := $(LOCAL_PATH)/$(TARGET_ARCH_ABI)

include $(CLEAR_VARS)
LOCAL_MODULE := curl
LOCAL_SRC_FILES := $(TARGET_ARCH_ABI)/lib/libcurl.a
LOCAL_EXPORT_C_INCLUDES := $(D)/include
LOCAL_EXPORT_CFLAGS := -DCURL_STATICLIB
include $(PREBUILT_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := mbedtls
LOCAL_SRC_FILES := $(TARGET_ARCH_ABI)/lib/libmbedtls.a
include $(PREBUILT_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := mbedx509
LOCAL_SRC_FILES := $(TARGET_ARCH_ABI)/lib/libmbedx509.a
include $(PREBUILT_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := mbedcrypto
LOCAL_SRC_FILES := $(TARGET_ARCH_ABI)/lib/libmbedcrypto.a
include $(PREBUILT_STATIC_LIBRARY)
