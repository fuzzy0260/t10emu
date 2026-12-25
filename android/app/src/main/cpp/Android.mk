# The portable core from ../../../../../core plus the JNI layer. No other libraries.
LOCAL_PATH := $(call my-dir)
CORE := $(LOCAL_PATH)/../../../../../core
include $(CLEAR_VARS)
LOCAL_MODULE := t10emu
LOCAL_ARM_MODE := arm
LOCAL_C_INCLUDES := $(CORE)
LOCAL_SRC_FILES := t10jni.c $(addprefix $(CORE)/,u5cpu.c t10mach.c u5folder.c t10bt.c t10m4v.c t10vc1.c t10track.c u5plat.c t10zip.c t10fw.c t10session.c)
LOCAL_CFLAGS := -O3 -std=c11 -Wall -Wno-unused-function -Wno-misleading-indentation -fvisibility=hidden
LOCAL_LDLIBS := -llog -laaudio -ldl -lm
include $(BUILD_SHARED_LIBRARY)
