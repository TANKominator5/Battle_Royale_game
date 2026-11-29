/* Survive Royale - logcat macros (tag from config.h). */
#ifndef SR_LOG_H
#define SR_LOG_H

#include <android/log.h>
#include "config.h"

#define LOGI(...) ((void)__android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__))
#define LOGW(...) ((void)__android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__))
#define LOGE(...) ((void)__android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__))

#endif /* SR_LOG_H */
