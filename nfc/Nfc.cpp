/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.nfc-service.s3fwrn5"

#include "Nfc.h"

#include <android-base/logging.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace aidl::android::hardware::nfc {

namespace {

constexpr const char* kNfcDevicePaths[] = {
    "/dev/nxp-nci",
    "/dev/s3fwrn5-nci",
};
constexpr int kIocPowerCycle = static_cast<int>(_IO('N', 1));
constexpr size_t kMaxNciFrameSize = 512;

::ndk::ScopedAStatus statusError(NfcStatus status) {
    return ::ndk::ScopedAStatus::fromServiceSpecificError(
            static_cast<int32_t>(status));
}

}  // namespace

Nfc::Nfc() {
    death_recipient_ = AIBinder_DeathRecipient_new(Nfc::onClientDied);
}

Nfc::~Nfc() {
    closeInternal(false);
    if (death_recipient_ != nullptr) {
        AIBinder_DeathRecipient_delete(death_recipient_);
        death_recipient_ = nullptr;
    }
}

void Nfc::onClientDied(void* cookie) {
    auto* self = static_cast<Nfc*>(cookie);
    if (self != nullptr) {
        LOG(WARNING) << "NFC client process died, closing controller";
        self->closeInternal(false);
    }
}

void Nfc::readerLoop(int nfc_fd, int stop_efd,
                     std::shared_ptr<INfcClientCallback> callback) {
    auto ev_ret = callback->sendEvent(NfcEvent::OPEN_CPLT, NfcStatus::OK);
    if (!ev_ret.isOk()) {
        LOG(ERROR) << "Failed to send OPEN_CPLT: " << ev_ret.getDescription();
        return;
    }

    uint8_t buf[kMaxNciFrameSize];
    struct pollfd fds[2];
    fds[0].fd = nfc_fd;
    fds[0].events = POLLIN;
    fds[1].fd = stop_efd;
    fds[1].events = POLLIN;

    while (true) {
        fds[0].revents = 0;
        fds[1].revents = 0;

        int ret = ::poll(fds, 2, -1);
        if (ret < 0) {
            if (errno == EINTR) continue;
            LOG(ERROR) << "poll() failed: " << std::strerror(errno);
            callback->sendEvent(NfcEvent::ERROR, NfcStatus::ERR_TRANSPORT);
            break;
        }

        if (fds[1].revents & POLLIN) {
            break;
        }

        if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            LOG(ERROR) << "NFC device poll hangup/error: revents="
                       << fds[0].revents;
            callback->sendEvent(NfcEvent::ERROR, NfcStatus::ERR_TRANSPORT);
            break;
        }

        if (fds[0].revents & POLLIN) {
            ssize_t n = ::read(nfc_fd, buf, sizeof(buf));
            if (n > 0) {
                if (verbose_logging_.load()) {
                    LOG(DEBUG) << "RX NCI frame (" << n << " bytes)";
                }
                std::vector<uint8_t> packet(buf, buf + n);
                auto data_ret = callback->sendData(packet);
                if (!data_ret.isOk()) {
                    LOG(ERROR) << "Failed to deliver NCI packet: "
                               << data_ret.getDescription();
                }
            } else if (n == 0) {
                break;
            } else if (errno != EAGAIN && errno != EINTR) {
                LOG(ERROR) << "read() failed: " << std::strerror(errno);
                callback->sendEvent(NfcEvent::ERROR, NfcStatus::ERR_TRANSPORT);
                break;
            }
        }
    }
}

void Nfc::closeInternal(bool send_close_event) {
    int nfc_fd = -1;
    int stop_efd = -1;
    std::shared_ptr<INfcClientCallback> cb;
    std::thread reader;

    {
        std::lock_guard<std::mutex> guard(lock_);
        nfc_fd = fd_;
        stop_efd = stop_efd_;
        cb = std::move(callback_);
        reader = std::move(reader_thread_);
        fd_ = -1;
        stop_efd_ = -1;
    }

    if (cb != nullptr && death_recipient_ != nullptr) {
        AIBinder_unlinkToDeath(cb->asBinder().get(), death_recipient_, this);
    }

    if (stop_efd >= 0) {
        uint64_t one = 1;
        (void)::write(stop_efd, &one, sizeof(one));
    }

    if (reader.joinable()) {
        reader.join();
    }

    if (stop_efd >= 0) {
        ::close(stop_efd);
    }

    {
        std::lock_guard<std::mutex> write_guard(write_lock_);
        if (nfc_fd >= 0) {
            ::close(nfc_fd);
        }
    }

    if (send_close_event && cb != nullptr) {
        auto ret = cb->sendEvent(NfcEvent::CLOSE_CPLT, NfcStatus::OK);
        if (!ret.isOk()) {
            LOG(ERROR) << "Failed to send CLOSE_CPLT: " << ret.getDescription();
        }
    }
}

::ndk::ScopedAStatus Nfc::open(
        const std::shared_ptr<INfcClientCallback>& clientCallback) {
    LOG(INFO) << "open";
    if (clientCallback == nullptr) {
        LOG(ERROR) << "open called with null clientCallback";
        return statusError(NfcStatus::FAILED);
    }

    closeInternal(false);

    int nfc_fd = -1;
    int last_errno = ENOENT;
    for (const char* path : kNfcDevicePaths) {
        nfc_fd = ::open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (nfc_fd >= 0) {
            LOG(INFO) << "Opened NFC device: " << path;
            break;
        }
        last_errno = errno;
    }
    if (nfc_fd < 0) {
        LOG(ERROR) << "Failed to open NFC device (/dev/nxp-nci or /dev/s3fwrn5-nci): "
                   << std::strerror(last_errno);
        return clientCallback->sendEvent(NfcEvent::OPEN_CPLT, NfcStatus::ERR_TRANSPORT);
    }

    int stop_efd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (stop_efd < 0) {
        LOG(ERROR) << "Failed to create eventfd: " << std::strerror(errno);
        ::close(nfc_fd);
        return clientCallback->sendEvent(NfcEvent::OPEN_CPLT, NfcStatus::FAILED);
    }

    {
        std::lock_guard<std::mutex> guard(lock_);
        fd_ = nfc_fd;
        stop_efd_ = stop_efd;
        callback_ = clientCallback;
        if (death_recipient_ != nullptr) {
            auto link_ret = AIBinder_linkToDeath(
                    clientCallback->asBinder().get(), death_recipient_, this);
            if (link_ret != STATUS_OK) {
                LOG(WARNING) << "linkToDeath failed: " << link_ret;
            }
        }
        reader_thread_ = std::thread(&Nfc::readerLoop, this, nfc_fd, stop_efd,
                                     clientCallback);
    }

    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::close(NfcCloseType type) {
    LOG(INFO) << "close (type=" << static_cast<int32_t>(type) << ")";
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (callback_ == nullptr) {
            return statusError(NfcStatus::FAILED);
        }
    }
    closeInternal(true);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::coreInitialized() {
    std::shared_ptr<INfcClientCallback> cb;
    {
        std::lock_guard<std::mutex> guard(lock_);
        cb = callback_;
    }
    if (cb == nullptr) {
        return statusError(NfcStatus::FAILED);
    }
    auto ret = cb->sendEvent(NfcEvent::POST_INIT_CPLT, NfcStatus::OK);
    if (!ret.isOk()) {
        LOG(ERROR) << "Failed to send POST_INIT_CPLT: "
                   << ret.getDescription();
        return statusError(NfcStatus::FAILED);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::factoryReset() {
    LOG(INFO) << "factoryReset";
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::getConfig(NfcConfig* _aidl_return) {
    if (_aidl_return == nullptr) {
        return statusError(NfcStatus::FAILED);
    }

    NfcConfig cfg{};
    cfg.nfaPollBailOutMode = false;
    cfg.presenceCheckAlgorithm = PresenceCheckAlgorithm::DEFAULT;
    cfg.nfaProprietaryCfg.protocol18092Active = static_cast<int8_t>(0xFF);
    cfg.nfaProprietaryCfg.protocolBPrime = static_cast<int8_t>(0xFF);
    cfg.nfaProprietaryCfg.protocolDual = static_cast<int8_t>(0xFF);
    cfg.nfaProprietaryCfg.protocol15693 = static_cast<int8_t>(0x06);
    cfg.nfaProprietaryCfg.protocolKovio = static_cast<int8_t>(0xFF);
    cfg.nfaProprietaryCfg.protocolMifare = static_cast<int8_t>(0x80);
    cfg.nfaProprietaryCfg.discoveryPollKovio = static_cast<int8_t>(0xFF);
    cfg.nfaProprietaryCfg.discoveryPollBPrime = static_cast<int8_t>(0xFF);
    cfg.nfaProprietaryCfg.discoveryListenBPrime = static_cast<int8_t>(0xFF);
    cfg.nfaProprietaryCfg.protocolChineseId = static_cast<int8_t>(0xFF);
    cfg.defaultOffHostRoute = 0;
    cfg.defaultOffHostRouteFelica = 0;
    cfg.defaultSystemCodeRoute = 0;
    cfg.defaultSystemCodePowerState = 0;
    cfg.defaultRoute = 0;
    cfg.offHostESEPipeId = 0;
    cfg.offHostSIMPipeId = 0;
    cfg.maxIsoDepTransceiveLength = 0xFEFF;
    cfg.hostAllowlist = {};
    cfg.offHostRouteUicc = {};
    cfg.offHostRouteEse = {};
    cfg.defaultIsoDepRoute = 0;
    cfg.offHostSimPipeIds = {};
    cfg.t4tNfceeEnable = false;

    *_aidl_return = std::move(cfg);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::powerCycle() {
    LOG(INFO) << "powerCycle";
    std::shared_ptr<INfcClientCallback> cb;
    int nfc_fd = -1;
    {
        std::lock_guard<std::mutex> guard(lock_);
        cb = callback_;
        nfc_fd = fd_;
    }
    if (cb == nullptr || nfc_fd < 0) {
        return statusError(NfcStatus::FAILED);
    }

    int ret = -1;
    {
        std::lock_guard<std::mutex> write_guard(write_lock_);
        std::lock_guard<std::mutex> guard(lock_);
        if (fd_ >= 0) {
            ret = ::ioctl(fd_, kIocPowerCycle);
        }
    }

    if (ret < 0) {
        LOG(ERROR) << "powerCycle ioctl failed: " << std::strerror(errno);
        cb->sendEvent(NfcEvent::OPEN_CPLT, NfcStatus::FAILED);
        return statusError(NfcStatus::FAILED);
    }

    cb->sendEvent(NfcEvent::OPEN_CPLT, NfcStatus::OK);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::preDiscover() {
    std::shared_ptr<INfcClientCallback> cb;
    {
        std::lock_guard<std::mutex> guard(lock_);
        cb = callback_;
    }
    if (cb == nullptr) {
        return statusError(NfcStatus::FAILED);
    }
    auto ret = cb->sendEvent(NfcEvent::PRE_DISCOVER_CPLT, NfcStatus::OK);
    if (!ret.isOk()) {
        LOG(ERROR) << "Failed to send PRE_DISCOVER_CPLT: "
                   << ret.getDescription();
        return statusError(NfcStatus::FAILED);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::write(const std::vector<uint8_t>& data,
                                int32_t* _aidl_return) {
    if (_aidl_return == nullptr) {
        return statusError(NfcStatus::FAILED);
    }
    *_aidl_return = 0;

    if (data.empty() || data.size() > kMaxNciFrameSize) {
        return statusError(NfcStatus::FAILED);
    }

    std::unique_lock<std::mutex> write_guard(write_lock_);
    std::shared_ptr<INfcClientCallback> cb;
    int nfc_fd = -1;
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (callback_ == nullptr || fd_ < 0) {
            return statusError(NfcStatus::FAILED);
        }
        cb = callback_;
        nfc_fd = fd_;
    }

    if (verbose_logging_.load()) {
        LOG(DEBUG) << "TX NCI frame (" << data.size() << " bytes)";
    }

    ssize_t n = TEMP_FAILURE_RETRY(::write(nfc_fd, data.data(), data.size()));
    if (n < 0) {
        LOG(ERROR) << "write() failed: " << std::strerror(errno);
        write_guard.unlock();
        cb->sendEvent(NfcEvent::ERROR, NfcStatus::ERR_TRANSPORT);
        return ::ndk::ScopedAStatus::ok();
    }

    *_aidl_return = static_cast<int32_t>(n);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::setEnableVerboseLogging(bool enable) {
    verbose_logging_.store(enable);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::isVerboseLoggingEnabled(bool* _aidl_return) {
    if (_aidl_return == nullptr) {
        return statusError(NfcStatus::FAILED);
    }
    *_aidl_return = verbose_logging_.load();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Nfc::controlGranted(NfcStatus* _aidl_return) {
    if (_aidl_return == nullptr) {
        return statusError(NfcStatus::FAILED);
    }
    *_aidl_return = NfcStatus::OK;
    return ::ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::nfc
