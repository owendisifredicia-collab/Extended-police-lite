LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := ExtendedPoliceLite
LOCAL_CPP_EXTENSION := .cpp .cc
LOCAL_SRC_FILES := main.cpp \
    third_party/aml-template/template_of_mod/mod/logger.cpp \
    third_party/aml-template/template_of_mod/mod/config.cpp

LOCAL_CPPFLAGS += -std=c++17 -O2 -DNDEBUG
LOCAL_C_INCLUDES += $(LOCAL_PATH)/third_party/aml-template/template_of_mod
LOCAL_C_INCLUDES += $(LOCAL_PATH)/third_party/aml-template/include
LOCAL_C_INCLUDES += $(LOCAL_PATH)/third_party/aml-psdk
LOCAL_LDLIBS += -llog

include $(BUILD_SHARED_LIBRARY)
