/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <hardware/gatekeeper.h>
#include <hardware/hw_auth_token.h>

#include <cstdint>
#include <vector>

namespace aidl {
namespace android {
namespace hardware {
namespace biometrics {
namespace fingerprint {

class TokenBridge {
  public:
    static bool mint(int32_t userId, uint64_t challenge, hw_auth_token_t* token);

  private:
    struct Credential {
        std::vector<uint8_t> secret;
        std::vector<uint8_t> handle;
    };

    static bool enroll(gatekeeper_device_t* device, int32_t userId, Credential* credential);
    static int verify(gatekeeper_device_t* device, int32_t userId, uint64_t challenge,
                      const Credential& credential, hw_auth_token_t* token);
};

}  // namespace fingerprint
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
}  // namespace aidl
