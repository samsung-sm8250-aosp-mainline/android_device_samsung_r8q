/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/keymaster/HardwareAuthToken.h>

#include <cstdint>

namespace aidl {
namespace android {
namespace hardware {
namespace biometrics {
namespace fingerprint {

class TokenSigner {
  public:
    static bool accept(int32_t userId, const keymaster::HardwareAuthToken& token);
    static bool sign(int32_t userId, keymaster::HardwareAuthToken* token);
};

}  // namespace fingerprint
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
}  // namespace aidl
