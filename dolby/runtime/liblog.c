/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * The part of liblog that the 32-bit libraries import. Its only output is the
 * reason for an abort; the library logs every parameter it sets.
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#pragma clang diagnostic ignored "-Wunused-parameter"

typedef void (*logger_t)(const void* message);
typedef void (*aborter_t)(const char* message);

int __android_log_print(int priority, const char* tag, const char* format, ...) {
    return 0;
}
int __android_log_buf_print(int buffer, int priority, const char* tag, const char* format, ...) {
    return 0;
}
int __android_log_write(int priority, const char* tag, const char* text) {
    return 0;
}
int __android_log_error_write(int tag, const char* sub_tag, int uid, const char* data,
                              unsigned int length) {
    return 0;
}
int __android_log_is_loggable(int priority, const char* tag, int default_priority) {
    return 0;
}
int __android_log_is_loggable_len(int priority, const char* tag, size_t length,
                                  int default_priority) {
    return 0;
}
int __android_log_get_minimum_priority(void) {
    return 7; /* fatal */
}
int __android_log_set_minimum_priority(int priority) {
    return 7;
}
void __android_log_assert(const char* condition, const char* tag, const char* format, ...) {
    va_list args;
    va_start(args, format);
    if (format != NULL) {
        vfprintf(stderr, format, args);
    } else {
        fputs(condition != NULL ? condition : "assertion failed", stderr);
    }
    va_end(args);
    abort();
}
void __android_log_call_aborter(const char* message) {
    fputs(message, stderr);
    abort();
}
void __android_log_default_aborter(const char* message) {
    abort();
}
void __android_log_logd_logger(const void* message) {}
void __android_log_stderr_logger(const void* message) {}
void __android_log_set_aborter(aborter_t aborter) {}
void __android_log_set_logger(logger_t logger) {}
void __android_log_set_default_tag(const char* tag) {}
void __android_log_write_log_message(void* message) {}
