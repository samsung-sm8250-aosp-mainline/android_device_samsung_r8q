/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * libprocessgroup comes with libutils, but nothing here uses control groups.
 */

#include <stddef.h>
#include <stdint.h>

#pragma clang diagnostic ignored "-Wunused-parameter"

uint32_t ACgroupController_getFlags(const void* controller) {
    return 0;
}
const char* ACgroupController_getName(const void* controller) {
    return NULL;
}
const char* ACgroupController_getPath(const void* controller) {
    return NULL;
}
uint32_t ACgroupController_getVersion(const void* controller) {
    return 0;
}
const void* ACgroupFile_getController(uint32_t index) {
    return NULL;
}
uint32_t ACgroupFile_getControllerCount(void) {
    return 0;
}
uint32_t ACgroupFile_getVersion(void) {
    return 0;
}
