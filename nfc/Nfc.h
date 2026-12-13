/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/nfc/BnNfc.h>
#include <aidl/android/hardware/nfc/INfcClientCallback.h>
#include <aidl/android/hardware/nfc/NfcCloseType.h>
#include <aidl/android/hardware/nfc/NfcConfig.h>
#include <aidl/android/hardware/nfc/NfcEvent.h>
#include <aidl/android/hardware/nfc/NfcStatus.h>
#include <aidl/android/hardware/nfc/PresenceCheckAlgorithm.h>
#include <aidl/android/hardware/nfc/ProtocolDiscoveryConfig.h>
#include <android/binder_ibinder.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace aidl::android::hardware::nfc {

class Nfc : public BnNfc {
  public:
    Nfc();
    ~Nfc() override;

    ::ndk::ScopedAStatus open(
            const std::shared_ptr<INfcClientCallback>& clientCallback) override;
    ::ndk::ScopedAStatus close(NfcCloseType type) override;
    ::ndk::ScopedAStatus coreInitialized() override;
    ::ndk::ScopedAStatus factoryReset() override;
    ::ndk::ScopedAStatus getConfig(NfcConfig* _aidl_return) override;
    ::ndk::ScopedAStatus powerCycle() override;
    ::ndk::ScopedAStatus preDiscover() override;
    ::ndk::ScopedAStatus write(const std::vector<uint8_t>& data,
                               int32_t* _aidl_return) override;
    ::ndk::ScopedAStatus setEnableVerboseLogging(bool enable) override;
    ::ndk::ScopedAStatus isVerboseLoggingEnabled(bool* _aidl_return) override;
    ::ndk::ScopedAStatus controlGranted(NfcStatus* _aidl_return) override;

  private:
    static void onClientDied(void* cookie);
    void readerLoop(int nfc_fd, int stop_efd,
                    std::shared_ptr<INfcClientCallback> callback);
    void closeInternal(bool send_close_event);

    std::mutex lock_;
    std::mutex write_lock_;
    int fd_ = -1;
    int stop_efd_ = -1;
    std::shared_ptr<INfcClientCallback> callback_;
    std::thread reader_thread_;
    AIBinder_DeathRecipient* death_recipient_ = nullptr;
    std::atomic<bool> verbose_logging_{false};
};

}  // namespace aidl::android::hardware::nfc
