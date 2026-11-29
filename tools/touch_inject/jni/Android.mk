# Survive Royale - touch_inject: host test tool (adb shell executable), not in the APK.
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE    := touch_inject
LOCAL_SRC_FILES := ../touch_inject.c
LOCAL_CFLAGS    := -std=gnu11 -Wall -Wextra -O2
include $(BUILD_EXECUTABLE)
