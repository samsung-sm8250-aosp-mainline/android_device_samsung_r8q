// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aidl::android::hardware::gnss::loc {

// QMI LOC v02 EVENT_GNSS_SV_INFO, little endian on the SDX55 and r8q.
// The extended list appends the GLONASS frequency number to each record.
struct __attribute__((packed)) Satellite {
    uint32_t valid;
    uint32_t system;
    uint16_t id;
    uint8_t health;
    uint32_t status;
    uint8_t navigation;
    float elevation;
    float azimuth;
    float cn0;
};
static_assert(sizeof(Satellite) == 28);

struct List {
    const uint8_t* data;
    size_t size;

    bool valid(size_t stride) const {
        return data && size && matches(data[0], stride);
    }

    bool matches(size_t count, size_t stride) const {
        return data && size == 1 + count * stride && data[0] == count;
    }
};

inline int64_t carrierHz(const Satellite& sv, uint64_t signal, int channel) {
    // Only report an unambiguous signal. GLONASS numbers 1..14 encode k+8.
    if ((sv.system == 1 && signal == 0x01) || (sv.system == 2 && signal == 0x40))
        return 1575420000;  // GPS L1 C/A or Galileo E1
    if (sv.system == 5 && signal == 0x10 && channel >= 1 && channel <= 14)
        return 1602000000 + (channel - 8) * 562500;
    return 0;
}

template <typename Report>
bool decode(List legacy, List extended, List signals, Report report) {
    const bool useExtended = extended.valid(sizeof(Satellite) + 1);
    const List list = useExtended ? extended : legacy;
    if (!useExtended && !legacy.valid(sizeof(Satellite)))
        return false;

    const size_t stride = sizeof(Satellite) + (useExtended ? 1 : 0);
    const size_t count = list.data[0];
    const bool haveSignals = signals.matches(count, sizeof(uint64_t));
    for (size_t i = 0; i < count; ++i) {
        const auto* p = list.data + 1 + i * stride;
        Satellite sv;
        std::memcpy(&sv, p, sizeof(sv));
        constexpr uint32_t kSystemAndId = 0x03;
        if ((sv.valid & kSystemAndId) != kSystemAndId || !sv.id)
            continue;
        uint64_t signal = 0;
        if (haveSignals)
            std::memcpy(&signal, signals.data + 1 + i * sizeof(signal), sizeof(signal));
        report(sv, carrierHz(sv, signal, useExtended ? p[sizeof(sv)] : 0));
    }
    return true;
}

}  // namespace aidl::android::hardware::gnss::loc
