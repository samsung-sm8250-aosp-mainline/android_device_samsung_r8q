/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "PowerR8q"

#include "Power.h"

#include <android-base/file.h>
#include <android-base/logging.h>

#include <unistd.h>

namespace aidl::android::hardware::power::impl::r8q {

namespace {

// Zinitix ZT7650 and STM FTS5CU56A. A phone has one of them.
const char* const kDoubleTapNodes[] = {
        "/sys/devices/platform/soc@0/9c0000.geniqup/994000.i2c/i2c-5/5-0020/double_tap_wakeup",
        "/sys/devices/platform/soc@0/9c0000.geniqup/994000.i2c/i2c-5/5-0049/double_tap_wakeup",
};

ndk::ScopedAStatus Unsupported() {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

}  // namespace

ndk::ScopedAStatus Power::setMode(Mode type, bool enabled) {
    if (type != Mode::DOUBLE_TAP_TO_WAKE) {
        return ndk::ScopedAStatus::ok();
    }

    for (const char* node : kDoubleTapNodes) {
        if (access(node, F_OK) != 0) {
            continue;
        }
        if (::android::base::WriteStringToFile(enabled ? "1" : "0", node)) {
            LOG(INFO) << "Double tap to wake " << (enabled ? "on" : "off");
        } else {
            PLOG(ERROR) << "Cannot write " << node;
        }
        return ndk::ScopedAStatus::ok();
    }

    LOG(ERROR) << "No touch controller with double tap to wake";
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Power::isModeSupported(Mode type, bool* _aidl_return) {
    *_aidl_return = type == Mode::DOUBLE_TAP_TO_WAKE;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Power::setBoost(Boost, int32_t) {
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Power::isBoostSupported(Boost, bool* _aidl_return) {
    *_aidl_return = false;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Power::createHintSession(int32_t, int32_t, const std::vector<int32_t>&, int64_t,
                                            std::shared_ptr<IPowerHintSession>*) {
    return Unsupported();
}

ndk::ScopedAStatus Power::createHintSessionWithConfig(int32_t, int32_t, const std::vector<int32_t>&,
                                                      int64_t, SessionTag, SessionConfig*,
                                                      std::shared_ptr<IPowerHintSession>*) {
    return Unsupported();
}

ndk::ScopedAStatus Power::getHintSessionPreferredRate(int64_t*) {
    return Unsupported();
}

ndk::ScopedAStatus Power::getSessionChannel(int32_t, int32_t, ChannelConfig*) {
    return Unsupported();
}

ndk::ScopedAStatus Power::closeSessionChannel(int32_t, int32_t) {
    return Unsupported();
}

ndk::ScopedAStatus Power::getSupportInfo(SupportInfo* _aidl_return) {
    *_aidl_return = SupportInfo();
    _aidl_return->modes = 1LL << static_cast<int32_t>(Mode::DOUBLE_TAP_TO_WAKE);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Power::getCpuHeadroom(const CpuHeadroomParams&, CpuHeadroomResult*) {
    return Unsupported();
}

ndk::ScopedAStatus Power::getGpuHeadroom(const GpuHeadroomParams&, GpuHeadroomResult*) {
    return Unsupported();
}

ndk::ScopedAStatus Power::sendCompositionData(const std::vector<CompositionData>&) {
    return Unsupported();
}

ndk::ScopedAStatus Power::sendCompositionUpdate(const CompositionUpdate&) {
    return Unsupported();
}

}  // namespace aidl::android::hardware::power::impl::r8q
