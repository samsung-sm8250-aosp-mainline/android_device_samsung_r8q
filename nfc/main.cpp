/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.nfc-service.s3fwrn5"

#include "Nfc.h"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <string>

using ::aidl::android::hardware::nfc::Nfc;

int main() {
    LOG(INFO) << "Samsung S3FWRN5 NFC AIDL HAL service starting";

    if (!ABinderProcess_setThreadPoolMaxThreadCount(1)) {
        LOG(ERROR) << "Failed to set binder thread pool max count";
        return 1;
    }

    std::shared_ptr<Nfc> service = ndk::SharedRefBase::make<Nfc>();
    const std::string instance = std::string(Nfc::descriptor) + "/default";
    binder_status_t status = AServiceManager_addService(
            service->asBinder().get(), instance.c_str());
    CHECK(status == STATUS_OK)
            << "Failed to register " << instance << ": " << status;

    ABinderProcess_joinThreadPool();
    return 0;
}
