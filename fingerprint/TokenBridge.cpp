/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "TokenBridge.h"

#include <android-base/logging.h>

#include <dlfcn.h>
#include <stdlib.h>

#include <cerrno>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

namespace aidl {
namespace android {
namespace hardware {
namespace biometrics {
namespace fingerprint {

namespace {

constexpr char kModulePath[] = "/vendor/lib64/hw/gatekeeper.mdfpp.so";
constexpr uint32_t kUidBase = 0x46500000;
constexpr size_t kSecretSize = 32;
constexpr size_t kMaxHandleSize = 512;

gatekeeper_device_t* openDevice() {
    static gatekeeper_device_t* device = [] {
        gatekeeper_device_t* opened = nullptr;
        void* library = dlopen(kModulePath, RTLD_NOW);
        if (!library) {
            LOG(ERROR) << "Cannot load the Samsung gatekeeper: " << dlerror();
            return opened;
        }
        auto module = static_cast<hw_module_t*>(dlsym(library, HAL_MODULE_INFO_SYM_AS_STR));
        if (!module || gatekeeper_open(module, &opened) != 0) {
            LOG(ERROR) << "Cannot open the Samsung gatekeeper";
            opened = nullptr;
        }
        return opened;
    }();
    return device;
}

}  // namespace

bool TokenBridge::enroll(gatekeeper_device_t* device, int32_t userId, Credential* credential) {
    credential->secret.resize(kSecretSize);
    arc4random_buf(credential->secret.data(), credential->secret.size());

    uint8_t* handle = nullptr;
    uint32_t handleSize = 0;
    int ret = device->enroll(device, kUidBase + userId, nullptr, 0, nullptr, 0,
                             credential->secret.data(), credential->secret.size(), &handle,
                             &handleSize);
    std::unique_ptr<uint8_t, decltype(&free)> owner(handle, free);
    if (ret != 0 || !handle || handleSize == 0 || handleSize > kMaxHandleSize) {
        LOG(ERROR) << "Cannot create the enrollment credential: " << ret;
        return false;
    }
    credential->handle.assign(handle, handle + handleSize);
    return true;
}

int TokenBridge::verify(gatekeeper_device_t* device, int32_t userId, uint64_t challenge,
                        const Credential& credential, hw_auth_token_t* token) {
    uint8_t* data = nullptr;
    uint32_t size = 0;
    bool reenroll = false;
    int ret = device->verify(device, kUidBase + userId, challenge, credential.handle.data(),
                             credential.handle.size(), credential.secret.data(),
                             credential.secret.size(), &data, &size, &reenroll);
    std::unique_ptr<uint8_t, decltype(&free)> owner(data, free);
    if (ret != 0) {
        return ret;
    }
    if (!data || size != sizeof(*token)) {
        return -EINVAL;
    }
    memcpy(token, data, sizeof(*token));
    return token->challenge == challenge ? 0 : -EINVAL;
}

bool TokenBridge::mint(int32_t userId, uint64_t challenge, hw_auth_token_t* token) {
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);

    gatekeeper_device_t* device = openDevice();
    if (!device) {
        return false;
    }

    static std::map<int32_t, Credential> credentials;
    int ret = -ENOENT;
    auto known = credentials.find(userId);
    if (known != credentials.end()) {
        ret = verify(device, userId, challenge, known->second, token);
    }
    if (ret < 0) {
        Credential credential;
        if (!enroll(device, userId, &credential)) {
            return false;
        }
        ret = verify(device, userId, challenge, credential, token);
        credentials[userId] = std::move(credential);
    }
    if (ret != 0) {
        LOG(ERROR) << "Cannot sign the enrollment token: " << ret;
    }
    return ret == 0;
}

}  // namespace fingerprint
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
}  // namespace aidl
