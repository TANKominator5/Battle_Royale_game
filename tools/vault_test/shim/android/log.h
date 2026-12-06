/* Host shim (tools/vault_test only): logcat -> stdout. */
#ifndef SHIM_ANDROID_LOG_H
#define SHIM_ANDROID_LOG_H
enum { ANDROID_LOG_DEBUG = 3, ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5, ANDROID_LOG_ERROR = 6 };
int __android_log_print(int prio, const char *tag, const char *fmt, ...);
#endif
