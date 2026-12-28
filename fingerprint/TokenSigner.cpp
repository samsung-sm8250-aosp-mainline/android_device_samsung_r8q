/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "TokenSigner.h"
#include "Legacy2Aidl.h"

#include <aidl/android/hardware/security/sharedsecret/ISharedSecret.h>
#include <android-base/chrono_utils.h>
#include <android-base/logging.h>
#include <android/binder_manager.h>

#include <openssl/cmac.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/mem.h>

#include <endian.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

using ::aidl::android::hardware::security::sharedsecret::ISharedSecret;
using ::aidl::android::hardware::security::sharedsecret::SharedSecretParameters;

namespace aidl {
namespace android {
namespace hardware {
namespace biometrics {
namespace fingerprint {

namespace {

using Key = std::array<uint8_t, 32>;

std::mutex sLock;
std::map<int32_t, int64_t> sSecureUserIds;

std::optional<std::vector<SharedSecretParameters>> readParameters() {
    std::vector<std::string> instances;
    AServiceManager_forEachDeclaredInstance(
            ISharedSecret::descriptor, &instances, [](const char* instance, void* context) {
                static_cast<std::vector<std::string>*>(context)->emplace_back(instance);
            });

    std::vector<SharedSecretParameters> parameters;
    for (const auto& instance : instances) {
        const std::string name = std::string(ISharedSecret::descriptor) + "/" + instance;
        auto service = ISharedSecret::fromBinder(
                ndk::SpAIBinder(AServiceManager_checkService(name.c_str())));
        if (!service || !service->getSharedSecretParameters(&parameters.emplace_back()).isOk()) {
            LOG(ERROR) << "Cannot read the parameters of " << name;
            return std::nullopt;
        }
    }
    if (parameters.empty()) {
        LOG(ERROR) << "No shared secret participants";
        return std::nullopt;
    }
    std::sort(parameters.begin(), parameters.end(), [](const auto& a, const auto& b) {
        return std::tie(a.seed, a.nonce) < std::tie(b.seed, b.nonce);
    });
    return parameters;
}

std::optional<Key> deriveKey() {
    const auto parameters = readParameters();
    if (!parameters) {
        return std::nullopt;
    }

    std::vector<uint8_t> input(sizeof(uint32_t));
    const std::string label = ISharedSecret::KEY_AGREEMENT_LABEL;
    input.insert(input.end(), label.begin(), label.end());
    input.push_back(0);
    for (const auto& parameter : *parameters) {
        input.insert(input.end(), parameter.seed.begin(), parameter.seed.end());
        input.insert(input.end(), parameter.nonce.begin(), parameter.nonce.end());
    }
    Key key;
    const uint32_t bits = htobe32(key.size() * 8);
    const auto* bitsBytes = reinterpret_cast<const uint8_t*>(&bits);
    input.insert(input.end(), bitsBytes, bitsBytes + sizeof(bits));

    constexpr Key kAgreementKey{};
    constexpr size_t kBlockSize = 16;
    for (uint32_t block = 0; block < key.size() / kBlockSize; block++) {
        const uint32_t counter = htobe32(block + 1);
        memcpy(input.data(), &counter, sizeof(counter));
        if (!AES_CMAC(key.data() + block * kBlockSize, kAgreementKey.data(), kAgreementKey.size(),
                      input.data(), input.size())) {
            return std::nullopt;
        }
    }
    return key;
}

std::optional<Key> computeMac(const HardwareAuthToken& token) {
    static std::optional<Key> key;
    if (!key) {
        key = deriveKey();
    }
    if (!key) {
        return std::nullopt;
    }

    HardwareAuthToken unsignedToken = token;
    unsignedToken.mac.clear();
    hw_auth_token_t raw{};
    translate(unsignedToken, raw);

    Key mac;
    unsigned int size = 0;
    if (!HMAC(EVP_sha256(), key->data(), key->size(), reinterpret_cast<const uint8_t*>(&raw),
              offsetof(hw_auth_token_t, hmac), mac.data(), &size) ||
        size != mac.size()) {
        return std::nullopt;
    }
    return mac;
}

}  // namespace

bool TokenSigner::accept(int32_t userId, const HardwareAuthToken& token) {
    std::lock_guard<std::mutex> guard(sLock);

    const auto mac = computeMac(token);
    if (!mac || token.mac.size() != mac->size() ||
        CRYPTO_memcmp(mac->data(), token.mac.data(), mac->size()) != 0) {
        return false;
    }
    if (token.userId != 0) {
        sSecureUserIds[userId] = token.userId;
    }
    return true;
}

bool TokenSigner::sign(int32_t userId, HardwareAuthToken* token) {
    std::lock_guard<std::mutex> guard(sLock);

    HardwareAuthToken signedToken = *token;
    const auto secureUserId = sSecureUserIds.find(userId);
    if (secureUserId != sSecureUserIds.end()) {
        signedToken.userId = secureUserId->second;
    }
    signedToken.timestamp.milliSeconds =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                    ::android::base::boot_clock::now().time_since_epoch())
                    .count();
    const auto mac = computeMac(signedToken);
    if (!mac) {
        return false;
    }
    signedToken.mac.assign(mac->begin(), mac->end());
    *token = std::move(signedToken);
    return true;
}

}  // namespace fingerprint
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
}  // namespace aidl
