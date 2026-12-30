# AmiWave: the desktop program (desktop/), the shared Amiga code (src/)
# and libmad, copied in next to this file by the CI (aw/)
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := main
LOCAL_C_INCLUDES := $(LOCAL_PATH)/../SDL/include $(LOCAL_PATH)/aw/desktop $(LOCAL_PATH)/aw/src $(LOCAL_PATH)/aw/libmad
LOCAL_CFLAGS := -O2 -Wno-pointer-sign -DHAVE_CONFIG_H -DFPM_64BIT -DOPT_ACCURACY
LOCAL_SRC_FILES := \
    aw/desktop/dmain.c aw/desktop/dplayer.c aw/desktop/dsource.c aw/desktop/dradio.c \
    aw/desktop/dtext.c aw/desktop/dfiles.c aw/desktop/dandroid.c \
    aw/src/hqrender.c aw/src/rgbgfx.c aw/src/viz.c aw/src/vis.c aw/src/skin.c \
    aw/src/skinwin.c aw/src/inflate.c aw/src/fontdata.c aw/src/mp3info.c \
    aw/libmad/bit.c aw/libmad/fixed.c aw/libmad/frame.c aw/libmad/huffman.c \
    aw/libmad/layer12.c aw/libmad/layer3.c aw/libmad/stream.c aw/libmad/synth.c \
    aw/libmad/timer.c aw/libmad/version.c
LOCAL_SHARED_LIBRARIES := SDL2
LOCAL_STATIC_LIBRARIES := curl mbedtls mbedx509 mbedcrypto
LOCAL_LDLIBS := -lGLESv1_CM -lGLESv2 -lOpenSLES -llog -landroid -lz
include $(BUILD_SHARED_LIBRARY)
