LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE    := colormod3d
LOCAL_SRC_FILES := src/main.cpp src/gl_post.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH)/src
LOCAL_CPPFLAGS  := -std=c++17 -O3 -fvisibility=hidden -Wall -Wextra -fno-rtti
LOCAL_LDLIBS    := -llog -lEGL -lGLESv2 -landroid -ldl
include $(BUILD_SHARED_LIBRARY)
