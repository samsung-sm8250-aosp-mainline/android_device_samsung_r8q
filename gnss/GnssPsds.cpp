// SPDX-License-Identifier: Apache-2.0
#define LOG_TAG "android.hardware.gnss-service.qmi"

#include "GnssPsds.h"

#include <android-base/logging.h>
#include <utils/SystemClock.h>

#include <algorithm>

namespace aidl::android::hardware::gnss {

namespace {
constexpr size_t kPartSize = 1024;
constexpr size_t kMaxBytes = 1000000;
constexpr int64_t kRetryMs = 60 * 60 * 1000;
}  // namespace

ndk::ScopedAStatus GnssPsds::setCallback(const std::shared_ptr<IGnssPsdsCallback>& callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    callback_ = callback;
    return ndk::ScopedAStatus::ok();
}

void GnssPsds::requestDownload() {
    std::shared_ptr<IGnssPsdsCallback> callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        callback = callback_;
    }
    const auto now = ::android::elapsedRealtime();
    if (callback && !part_ && (!lastRequest_ || now - lastRequest_ >= kRetryMs)) {
        lastRequest_ = now;
        if (!callback->downloadRequestCb(PsdsType::LONG_TERM).isOk())
            LOG(WARNING) << "Could not request long-term PSDS";
    }
}

ndk::ScopedAStatus GnssPsds::injectPsdsData(PsdsType type, const std::vector<uint8_t>& data) {
    if (type != PsdsType::LONG_TERM || data.empty() || data.size() > kMaxBytes)
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_ = data;
    }
    // Queue the download even if Android beats LOC discovery during boot.
    GSource* source = g_idle_source_new();
    g_source_set_callback(source, [](gpointer data) -> gboolean {
        static_cast<GnssPsds*>(data)->sendPart();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
    g_source_attach(source, context_);
    g_source_unref(source);
    return ndk::ScopedAStatus::ok();
}

void GnssPsds::setClient(QmiClientLoc* client) {
    // If the modem reconnects mid-transfer, restart at part one on the new client.
    if (part_) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pending_.empty()) pending_.swap(data_);
    }
    cancel();
    client_ = client;
    if (client_) sendPart();
}

void GnssPsds::cancel() {
    if (timeout_) {
        g_source_destroy(timeout_);
        g_source_unref(timeout_);
        timeout_ = nullptr;
    }
    data_.clear();
    part_ = 0;
}

void GnssPsds::sendPart() {
    if (!client_ || timeout_) return;
    if (!part_) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pending_.empty()) return;
        data_.swap(pending_);
        part_ = 1;
    }
    const size_t offset = (part_ - 1) * kPartSize;
    const size_t count = std::min(kPartSize, data_.size() - offset);
    g_autoptr(GArray) bytes = g_array_sized_new(FALSE, FALSE, 1, count);
    g_array_append_vals(bytes, data_.data() + offset, count);
    g_autoptr(QmiMessageLocInjectXtraDataInput) input = qmi_message_loc_inject_xtra_data_input_new();
    qmi_message_loc_inject_xtra_data_input_set_total_size(input, data_.size(), nullptr);
    qmi_message_loc_inject_xtra_data_input_set_total_parts(
            input, (data_.size() + kPartSize - 1) / kPartSize, nullptr);
    qmi_message_loc_inject_xtra_data_input_set_part_number(input, part_, nullptr);
    qmi_message_loc_inject_xtra_data_input_set_part_data(input, bytes, nullptr);

    // LOC acknowledges the command and separately confirms processing the part.
    timeout_ = g_timeout_source_new_seconds(10);
    g_source_set_callback(timeout_, [](gpointer data) -> gboolean {
        auto* self = static_cast<GnssPsds*>(data);
        LOG(WARNING) << "XTRA acknowledgement timeout at part " << self->part_;
        self->cancel();
        self->sendPart();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
    g_source_attach(timeout_, context_);
    qmi_client_loc_inject_xtra_data(client_, input, 5, nullptr, onResponse, nullptr);
}

void GnssPsds::onResponse(GObject* source, GAsyncResult* result, gpointer) {
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocInjectXtraDataOutput) output =
            qmi_client_loc_inject_xtra_data_finish(QMI_CLIENT_LOC(source), result, &error);
    if (!output || !qmi_message_loc_inject_xtra_data_output_get_result(output, &error))
        LOG(WARNING) << "XTRA command failed: " << (error ? error->message : "unknown");
}

void GnssPsds::acknowledge(QmiIndicationLocInjectXtraDataOutput* output) {
    if (!part_ || !timeout_) return;
    QmiLocIndicationStatus status;
    guint16 part;
    if (!qmi_indication_loc_inject_xtra_data_output_get_indication_status(output, &status, nullptr) ||
        status != QMI_LOC_INDICATION_STATUS_SUCCESS ||
        !qmi_indication_loc_inject_xtra_data_output_get_part_number(output, &part, nullptr) ||
        part != part_) {
        LOG(WARNING) << "Unexpected XTRA acknowledgement at part " << part_;
        cancel();
    } else if (part_ * kPartSize >= data_.size()) {
        LOG(INFO) << "SDX55 accepted " << part_ << " XTRA parts";
        lastRequest_ = ::android::elapsedRealtime();
        cancel();
    } else {
        g_source_destroy(timeout_);
        g_source_unref(timeout_);
        timeout_ = nullptr;
        ++part_;
    }
    sendPart();
}

}  // namespace aidl::android::hardware::gnss
