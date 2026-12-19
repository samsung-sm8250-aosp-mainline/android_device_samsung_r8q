// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <aidl/android/hardware/gnss/BnGnssPsds.h>
#include <libqmi-glib.h>

#include <mutex>
#include <vector>

namespace aidl::android::hardware::gnss {

class GnssPsds final : public BnGnssPsds {
  public:
    explicit GnssPsds(GMainContext* context) : context_(g_main_context_ref(context)) {}
    ~GnssPsds() override { g_main_context_unref(context_); }
    ndk::ScopedAStatus setCallback(const std::shared_ptr<IGnssPsdsCallback>& callback) override;
    ndk::ScopedAStatus injectPsdsData(PsdsType type, const std::vector<uint8_t>& data) override;

    // Only called on the GNSS worker.
    void setClient(QmiClientLoc* client);
    void requestDownload();
    void acknowledge(QmiIndicationLocInjectXtraDataOutput* output);

  private:
    void sendPart();
    void cancel();
    static void onResponse(GObject* source, GAsyncResult* result, gpointer data);

    GMainContext* const context_;
    std::mutex mutex_;
    std::shared_ptr<IGnssPsdsCallback> callback_;
    std::vector<uint8_t> pending_;

    QmiClientLoc* client_ = nullptr;
    std::vector<uint8_t> data_;
    guint16 part_ = 0;
    GSource* timeout_ = nullptr;
    int64_t lastRequest_ = 0;
};

}  // namespace aidl::android::hardware::gnss
