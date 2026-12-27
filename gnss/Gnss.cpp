/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.gnss-service.qmi"

#include "Gnss.h"
#include "LocSv.h"

#include <android-base/logging.h>
#include <utils/SystemClock.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sys/stat.h>

namespace aidl::android::hardware::gnss {

namespace {

constexpr uint8_t kLocSessionId = 1;
constexpr guint kQmiTimeoutSec = 10;
constexpr guint kQrtrLookupTimeoutMs = 2000;
constexpr guint kReconnectDelaySec = 5;
constexpr int64_t kMinValidEpochMs = 1577836800000LL;  // 2020-01-01T00:00:00Z
constexpr const char* kWwanQmiDevicePath = "/dev/wwan0qmi0";

struct InjectTimeReq {
    Gnss* self;
    int64_t timeMs;
    int64_t referenceMs;
    uint32_t uncertaintyMs;
};

struct InjectPositionReq {
    Gnss* self;
    double latitude;
    double longitude;
    float accuracyMeters;
    int64_t timestampMs;
};

GnssConstellationType mapQmiConstellation(uint32_t system, uint16_t rawSvid, int32_t* outSvid) {
    switch (system) {
        case QMI_LOC_SYSTEM_GPS:
            if (rawSvid >= 193 && rawSvid <= 202) {
                *outSvid = rawSvid;
                return GnssConstellationType::QZSS;
            }
            *outSvid = rawSvid;
            return GnssConstellationType::GPS;
        case QMI_LOC_SYSTEM_GLONASS:
            // QMI LOC reports GLONASS slot IDs as 65..96 (OSN 1..32).
            *outSvid = (rawSvid >= 65 && rawSvid <= 96) ? (rawSvid - 64) : rawSvid;
            return GnssConstellationType::GLONASS;
        case QMI_LOC_SYSTEM_SBAS:
            *outSvid = rawSvid;
            return GnssConstellationType::SBAS;
        case QMI_LOC_SYSTEM_GALILEO:
            *outSvid = (rawSvid >= 301 && rawSvid <= 336) ? (rawSvid - 300) : rawSvid;
            return GnssConstellationType::GALILEO;
        case QMI_LOC_SYSTEM_COMPASS:
            *outSvid = (rawSvid >= 201 && rawSvid <= 263) ? (rawSvid - 200) : rawSvid;
            return GnssConstellationType::BEIDOU;
        default:
            *outSvid = rawSvid;
            return GnssConstellationType::UNKNOWN;
    }
}

QmiLocOperationMode mapOperationMode(int32_t mode) {
    switch (static_cast<IGnss::GnssPositionMode>(mode)) {
        case IGnss::GnssPositionMode::MS_BASED:
            return QMI_LOC_OPERATION_MODE_MSB;
        case IGnss::GnssPositionMode::MS_ASSISTED:
            return QMI_LOC_OPERATION_MODE_MSA;
        case IGnss::GnssPositionMode::STANDALONE:
        default:
            return QMI_LOC_OPERATION_MODE_STANDALONE;
    }
}

bool pathExists(const char* path) {
    struct stat st {};
    return stat(path, &st) == 0;
}

}  // namespace

ndk::ScopedAStatus GnssPowerIndication::setCallback(
        const std::shared_ptr<IGnssPowerIndicationCallback>& callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    callback_ = callback;
    if (callback_ != nullptr) {
        callback_->setCapabilitiesCb(0);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus GnssPowerIndication::requestGnssPowerStats() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (callback_ != nullptr) {
        GnssPowerStats stats{};
        stats.elapsedRealtime.flags = ElapsedRealtime::HAS_TIMESTAMP_NS;
        stats.elapsedRealtime.timestampNs = ::android::elapsedRealtimeNano();
        callback_->gnssPowerStatsCb(stats);
    }
    return ndk::ScopedAStatus::ok();
}

Gnss::Gnss()
    : configuration_(ndk::SharedRefBase::make<GnssConfiguration>()),
      measurement_(ndk::SharedRefBase::make<GnssMeasurementInterface>()),
      powerIndication_(ndk::SharedRefBase::make<GnssPowerIndication>()) {
    mainContext_ = g_main_context_new();
    mainLoop_ = g_main_loop_new(mainContext_, FALSE);
    psds_ = ndk::SharedRefBase::make<GnssPsds>(mainContext_);
    workerThread_ = std::thread(&Gnss::workerMain, this);
}

Gnss::~Gnss() {
    sessionWanted_.store(false);
    if (mainLoop_ != nullptr) {
        g_main_loop_quit(mainLoop_);
    }
    if (workerThread_.joinable()) {
        workerThread_.join();
    }
    if (mainLoop_ != nullptr) {
        g_main_loop_unref(mainLoop_);
        mainLoop_ = nullptr;
    }
    if (mainContext_ != nullptr) {
        g_main_context_unref(mainContext_);
        mainContext_ = nullptr;
    }
}

void Gnss::workerMain() {
    g_main_context_push_thread_default(mainContext_);
    connectModem();
    g_main_loop_run(mainLoop_);
    disconnectModem();
    if (reconnectSourceId_ != 0) {
        g_source_remove(reconnectSourceId_);
        reconnectSourceId_ = 0;
    }
    g_main_context_pop_thread_default(mainContext_);
}

void Gnss::postToWorker(GSourceFunc func, gpointer data, GDestroyNotify destroy) {
    if (mainContext_ == nullptr) {
        if (destroy != nullptr) destroy(data);
        return;
    }
    GSource* source = g_idle_source_new();
    g_source_set_callback(source, func, data, destroy);
    g_source_attach(source, mainContext_);
    g_source_unref(source);
}

std::shared_ptr<IGnssCallback> Gnss::getCallback() {
    std::lock_guard<std::mutex> lock(callbackMutex_);
    return callback_;
}

void Gnss::reportStatus(IGnssCallback::GnssStatusValue status) {
    auto cb = getCallback();
    if (cb != nullptr) {
        auto ret = cb->gnssStatusCb(status);
        if (!ret.isOk()) {
            LOG(WARNING) << "gnssStatusCb failed: " << ret.getDescription();
        }
    }
}

void Gnss::connectModem() {
    if (connecting_ || locClient_ != nullptr) {
        return;
    }
    connecting_ = true;
    if (reconnectSourceId_ != 0) {
        g_source_remove(reconnectSourceId_);
        reconnectSourceId_ = 0;
    }
    if (qrtrBus_ != nullptr) {
        g_clear_object(&qrtrBus_);
    }

    LOG(INFO) << "Probing QRTR bus for QMI LOC service";
    qrtr_bus_new(kQrtrLookupTimeoutMs, nullptr, onQrtrBusReady, this);
}

void Gnss::scheduleReconnect() {
    connecting_ = false;
    if (reconnectSourceId_ != 0 || mainContext_ == nullptr) {
        return;
    }
    GSource* source = g_timeout_source_new_seconds(kReconnectDelaySec);
    g_source_set_callback(source, onReconnectTimer, this, nullptr);
    reconnectSourceId_ = g_source_attach(source, mainContext_);
    g_source_unref(source);
}

gboolean Gnss::onReconnectTimer(gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    self->reconnectSourceId_ = 0;
    self->connectModem();
    return G_SOURCE_REMOVE;
}

void Gnss::onQrtrBusReady(GObject* /*source*/, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;

    self->qrtrBus_ = qrtr_bus_new_finish(res, &error);
    if (self->qrtrBus_ != nullptr) {
        GList* nodes = qrtr_bus_peek_nodes(self->qrtrBus_);
        for (GList* l = nodes; l != nullptr; l = g_list_next(l)) {
            auto* node = QRTR_NODE(l->data);
            gint32 port = qrtr_node_lookup_port(node, QMI_SERVICE_LOC);
            if (port >= 0) {
                LOG(INFO) << "Found QMI LOC service on QRTR node " << qrtr_node_get_id(node)
                          << " port " << port;
                qmi_device_new_from_node(node, nullptr, onQmiDeviceFromNodeReady, self);
                return;
            }
        }
        LOG(INFO) << "QMI LOC not advertised on QRTR bus; falling back to " << kWwanQmiDevicePath;
    } else {
        LOG(WARNING) << "QRTR bus unavailable (" << (error ? error->message : "unknown")
                     << "); falling back to " << kWwanQmiDevicePath;
    }

    self->tryOpenWwanDevice();
}

void Gnss::tryOpenWwanDevice() {
    if (!pathExists(kWwanQmiDevicePath)) {
        LOG(INFO) << kWwanQmiDevicePath << " not present yet; retrying in " << kReconnectDelaySec
                  << "s";
        scheduleReconnect();
        return;
    }
    g_autoptr(GFile) file = g_file_new_for_path(kWwanQmiDevicePath);
    qmi_device_new(file, nullptr, onQmiDeviceFromFileReady, this);
}

void Gnss::onQmiDeviceFromNodeReady(GObject* /*source*/, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;

    QmiDevice* device = qmi_device_new_from_node_finish(res, &error);
    if (device == nullptr) {
        LOG(WARNING) << "qmi_device_new_from_node failed: " << (error ? error->message : "unknown");
        self->tryOpenWwanDevice();
        return;
    }
    self->openQmiDevice(device, QMI_DEVICE_OPEN_FLAGS_NONE);
}

void Gnss::onQmiDeviceFromFileReady(GObject* /*source*/, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;

    QmiDevice* device = qmi_device_new_finish(res, &error);
    if (device == nullptr) {
        LOG(WARNING) << "qmi_device_new(" << kWwanQmiDevicePath
                     << ") failed: " << (error ? error->message : "unknown");
        self->scheduleReconnect();
        return;
    }

    self->openQmiDevice(device, QMI_DEVICE_OPEN_FLAGS_NONE);
}

void Gnss::openQmiDevice(QmiDevice* device, QmiDeviceOpenFlags flags) {
    if (qmiDevice_ != nullptr) {
        if (removedSignalId_ != 0) {
            g_signal_handler_disconnect(qmiDevice_, removedSignalId_);
            removedSignalId_ = 0;
        }
        g_clear_object(&qmiDevice_);
    }
    qmiDevice_ = device;
    removedSignalId_ =
            g_signal_connect(qmiDevice_, QMI_DEVICE_SIGNAL_REMOVED, G_CALLBACK(onDeviceRemoved),
                             this);

    qmi_device_open(qmiDevice_, flags, kQmiTimeoutSec, nullptr, onQmiDeviceOpenReady, this);
}

void Gnss::onQmiDeviceOpenReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    auto* device = QMI_DEVICE(source);
    g_autoptr(GError) error = nullptr;

    if (!qmi_device_open_finish(device, res, &error)) {
        LOG(WARNING) << "qmi_device_open failed: " << (error ? error->message : "unknown");
        self->disconnectModem();
        self->scheduleReconnect();
        return;
    }

    qmi_device_allocate_client(device, QMI_SERVICE_LOC, QMI_CID_NONE, kQmiTimeoutSec, nullptr,
                               onLocClientAllocated, self);
}

void Gnss::onLocClientAllocated(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    auto* device = QMI_DEVICE(source);
    g_autoptr(GError) error = nullptr;

    QmiClient* client = qmi_device_allocate_client_finish(device, res, &error);
    if (client == nullptr) {
        LOG(ERROR) << "Failed to allocate QMI LOC client: " << (error ? error->message : "unknown");
        self->disconnectModem();
        self->scheduleReconnect();
        return;
    }

    self->locClient_ = QMI_CLIENT_LOC(client);
    self->connecting_ = false;
    LOG(INFO) << "Allocated QMI LOC client on " << qmi_device_get_path_display(device);
    self->configureLocClient();
}

void Gnss::configureLocClient() {
    if (locClient_ == nullptr) {
        return;
    }

    posSignalId_ =
            g_signal_connect(locClient_, "position-report", G_CALLBACK(onPositionReportSignal),
                             this);
    // The generated libqmi SV indication omits the signal and channel arrays.
    svSignalId_ = g_signal_connect(qmiDevice_, QMI_DEVICE_SIGNAL_INDICATION,
                                   G_CALLBACK(onIndication), this);
    xtraSignalId_ = g_signal_connect(
            locClient_, "inject-xtra-data",
            G_CALLBACK(+[](QmiClientLoc*, QmiIndicationLocInjectXtraDataOutput* output,
                           gpointer data) { static_cast<GnssPsds*>(data)->acknowledge(output); }),
            psds_.get());
    nmeaSignalId_ = g_signal_connect(locClient_, "nmea", G_CALLBACK(onNmeaSignal), this);
    lockSignalId_ =
            g_signal_connect(locClient_, "get-engine-lock", G_CALLBACK(onGetEngineLockSignal),
                             this);

    // Clear any SDX55M engine lock directly and query current lock state.
    sendSetEngineLockNone();
    qmi_client_loc_get_engine_lock(locClient_, nullptr, kQmiTimeoutSec, nullptr,
                                   onGetEngineLockReady, this);

    // Register position, SV info, and NMEA indications.
    g_autoptr(QmiMessageLocRegisterEventsInput) reInput =
            qmi_message_loc_register_events_input_new();
    QmiLocEventRegistrationFlag mask = static_cast<QmiLocEventRegistrationFlag>(
            QMI_LOC_EVENT_REGISTRATION_FLAG_POSITION_REPORT |
            QMI_LOC_EVENT_REGISTRATION_FLAG_GNSS_SATELLITE_INFO |
            QMI_LOC_EVENT_REGISTRATION_FLAG_INJECT_PREDICTED_ORBITS_REQUEST |
            QMI_LOC_EVENT_REGISTRATION_FLAG_NMEA);
    qmi_message_loc_register_events_input_set_event_registration_mask(reInput, mask, nullptr);
    qmi_client_loc_register_events(locClient_, reInput, kQmiTimeoutSec, nullptr,
                                   onRegisterEventsReady, this);
}

void Gnss::onGetEngineLockReady(GObject* source, GAsyncResult* res, gpointer /*userData*/) {
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocGetEngineLockOutput) output =
            qmi_client_loc_get_engine_lock_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr || !qmi_message_loc_get_engine_lock_output_get_result(output, &error)) {
        LOG(WARNING) << "QMI LOC get-engine-lock failed: " << (error ? error->message : "unknown");
    }
}

void Gnss::onGetEngineLockSignal(QmiClientLoc* /*client*/,
                                 QmiIndicationLocGetEngineLockOutput* output, gpointer userData) {
    static_cast<Gnss*>(userData)->handleGetEngineLock(output);
}

void Gnss::handleGetEngineLock(QmiIndicationLocGetEngineLockOutput* output) {
    if (locClient_ == nullptr || output == nullptr) {
        return;
    }
    QmiLocIndicationStatus status;
    if (!qmi_indication_loc_get_engine_lock_output_get_indication_status(output, &status,
                                                                         nullptr) ||
        status != QMI_LOC_INDICATION_STATUS_SUCCESS) {
        return;
    }
    QmiLocLockType lockType = QMI_LOC_LOCK_TYPE_NONE;
    if (!qmi_indication_loc_get_engine_lock_output_get_lock_type(output, &lockType, nullptr)) {
        return;
    }
    if (lockType != QMI_LOC_LOCK_TYPE_NONE) {
        LOG(INFO) << "Unlocking QMI LOC engine lock (was " << qmi_loc_lock_type_get_string(lockType)
                  << ")";
        sendSetEngineLockNone();
    } else {
        LOG(INFO) << "QMI LOC engine lock is already none";
    }
}

void Gnss::onSetEngineLockReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocSetEngineLockOutput) output =
            qmi_client_loc_set_engine_lock_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr || !qmi_message_loc_set_engine_lock_output_get_result(output, &error)) {
        LOG(WARNING) << "QMI LOC set-engine-lock failed: " << (error ? error->message : "unknown");
        return;
    }
    LOG(INFO) << "QMI LOC engine lock cleared";
    if (self->sessionWanted_.load() && !self->sessionRunning_ && self->eventsRegistered_ &&
        !self->startFallbackTried_) {
        self->startLocSession();
    }
}

void Gnss::onRegisterEventsReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocRegisterEventsOutput) output =
            qmi_client_loc_register_events_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr || !qmi_message_loc_register_events_output_get_result(output, &error)) {
        LOG(ERROR) << "QMI LOC register-events failed: " << (error ? error->message : "unknown");
        return;
    }

    self->eventsRegistered_ = true;
    self->psds_->setClient(self->locClient_);
    LOG(INFO) << "QMI LOC events registered";
    self->sendSetOperationMode();
    if (self->sessionWanted_.load()) {
        self->startLocSession();
    }
}

void Gnss::sendSetEngineLockNone() {
    if (locClient_ == nullptr) {
        return;
    }
    g_autoptr(QmiMessageLocSetEngineLockInput) input = qmi_message_loc_set_engine_lock_input_new();
    qmi_message_loc_set_engine_lock_input_set_lock_type(input, QMI_LOC_LOCK_TYPE_NONE, nullptr);
    qmi_client_loc_set_engine_lock(locClient_, input, kQmiTimeoutSec, nullptr, onSetEngineLockReady,
                                   this);
}

void Gnss::sendSetOperationMode() {
    if (locClient_ == nullptr) {
        return;
    }
    g_autoptr(QmiMessageLocSetOperationModeInput) input =
            qmi_message_loc_set_operation_mode_input_new();
    qmi_message_loc_set_operation_mode_input_set_operation_mode(
            input, mapOperationMode(positionMode_.load()), nullptr);
    qmi_client_loc_set_operation_mode(locClient_, input, kQmiTimeoutSec, nullptr,
                                      onSetOperationModeReady, this);
}

void Gnss::onSetOperationModeReady(GObject* source, GAsyncResult* res, gpointer /*userData*/) {
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocSetOperationModeOutput) output =
            qmi_client_loc_set_operation_mode_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr ||
        !qmi_message_loc_set_operation_mode_output_get_result(output, &error)) {
        LOG(WARNING) << "QMI LOC set-operation-mode failed: "
                     << (error ? error->message : "unknown");
    }
}

void Gnss::startLocSession() {
    startLocSessionWith(true);
}

void Gnss::startLocSessionWith(bool intermediateReports) {
    usedSvs_.clear();
    if (locClient_ == nullptr) {
        connectModem();
        return;
    }
    if (!eventsRegistered_) {
        return;
    }

    int64_t nowMs = g_get_real_time() / 1000;
    if (nowMs >= kMinValidEpochMs) {
        sendInjectUtcTime(nowMs, 1000);
    }

    const auto intervalMs = std::max<uint32_t>(minIntervalMs_.load(), 1000);
    const auto recurrenceType =
            (static_cast<GnssPositionRecurrence>(recurrence_.load()) ==
             GnssPositionRecurrence::RECURRENCE_SINGLE)
                    ? QMI_LOC_FIX_RECURRENCE_TYPE_REQUEST_SINGLE_FIX
                    : QMI_LOC_FIX_RECURRENCE_TYPE_REQUEST_PERIODIC_FIXES;

    // The generated libqmi START request omits horizontal accuracy (default LOW).
    // Keep that path for low-power requests and the standalone retry.
    if (intermediateReports && !lowPowerMode_.load() && !startFallbackTried_) {
        QmiClient* client = QMI_CLIENT(locClient_);
        g_autoptr(QmiMessage) request = qmi_message_new(
                QMI_SERVICE_LOC, qmi_client_get_cid(client),
                qmi_client_get_next_transaction_id(client), 0x0022);
        auto add32 = [&](guint8 type, guint32 value) {
            const guint32 le = GUINT32_TO_LE(value);
            return qmi_message_add_raw_tlv(request, type, reinterpret_cast<const guint8*>(&le),
                                           sizeof(le), nullptr);
        };
        constexpr guint32 kAccuracyHigh = 3;
        if (request && qmi_message_add_raw_tlv(request, 0x01, &kLocSessionId, 1, nullptr) &&
            add32(0x10, recurrenceType) && add32(0x11, kAccuracyHigh) &&
            add32(0x12, QMI_LOC_INTERMEDIATE_REPORT_STATE_ENABLE) && add32(0x13, intervalMs)) {
            qmi_device_command_full(qmiDevice_, request, nullptr, kQmiTimeoutSec, nullptr,
                                    onHighAccuracyStartReady, this);
            return;
        }
    }

    g_autoptr(QmiMessageLocStartInput) input = qmi_message_loc_start_input_new();
    qmi_message_loc_start_input_set_session_id(input, kLocSessionId, nullptr);
    qmi_message_loc_start_input_set_intermediate_report_state(
            input,
            intermediateReports ? QMI_LOC_INTERMEDIATE_REPORT_STATE_ENABLE
                                : QMI_LOC_INTERMEDIATE_REPORT_STATE_DISABLE,
            nullptr);
    qmi_message_loc_start_input_set_minimum_interval_between_position_reports(input, intervalMs,
                                                                              nullptr);
    qmi_message_loc_start_input_set_fix_recurrence_type(input, recurrenceType, nullptr);

    qmi_client_loc_start(locClient_, input, kQmiTimeoutSec, nullptr, onStartReady, this);
}

void Gnss::onHighAccuracyStartReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessage) response =
            qmi_device_command_full_finish(QMI_DEVICE(source), res, &error);
    if (QMI_DEVICE(source) != self->qmiDevice_ || !self->locClient_)
        return;
    guint16 size = 0;
    const auto* result = response ? qmi_message_get_raw_tlv(response, 0x02, &size) : nullptr;
    if (!result || size != 4) {
        LOG(ERROR) << "LOC START failed: " << (error ? error->message : "invalid response");
        return;
    }
    if (result[0] || result[1]) {
        // Retry only after an explicit rejection. A timeout may leave a live session.
        LOG(WARNING) << "LOC rejected high accuracy: " << (result[2] | (result[3] << 8));
        if (self->sessionWanted_.load() && !self->startFallbackTried_) {
            self->startFallbackTried_ = true;
            self->positionMode_.store(static_cast<int32_t>(GnssPositionMode::STANDALONE));
            self->sendSetEngineLockNone();
            self->sendSetOperationMode();
            self->startLocSessionWith(false);
        }
        return;
    }
    self->reportSessionStarted();
}

void Gnss::onStartReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocStartOutput) output =
            qmi_client_loc_start_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr || !qmi_message_loc_start_output_get_result(output, &error)) {
        if (self->sessionWanted_.load() && !self->startFallbackTried_ && self->locClient_ != nullptr &&
            error != nullptr &&
            g_error_matches(error, QMI_PROTOCOL_ERROR, QMI_PROTOCOL_ERROR_GENERAL_ERROR)) {
            self->startFallbackTried_ = true;
            LOG(WARNING) << "QMI LOC start returned GeneralError; retrying in standalone mode";
            self->sendSetEngineLockNone();
            self->positionMode_.store(static_cast<int32_t>(GnssPositionMode::STANDALONE));
            self->sendSetOperationMode();
            self->startLocSessionWith(false);
            return;
        }
        LOG(ERROR) << "QMI LOC start failed: " << (error ? error->message : "unknown");
        return;
    }
    self->reportSessionStarted();
}

void Gnss::reportSessionStarted() {
    const bool wasRunning = sessionRunning_;
    sessionRunning_ = true;
    if (!sessionWanted_.load()) {
        stopLocSession();
        return;
    }
    LOG(INFO) << "QMI LOC session started";
    if (!wasRunning) {
        reportStatus(IGnssCallback::GnssStatusValue::SESSION_BEGIN);
    }
}

void Gnss::stopLocSession() {
    usedSvs_.clear();
    if (locClient_ == nullptr || !sessionRunning_) {
        sessionRunning_ = false;
        return;
    }
    g_autoptr(QmiMessageLocStopInput) input = qmi_message_loc_stop_input_new();
    qmi_message_loc_stop_input_set_session_id(input, kLocSessionId, nullptr);
    qmi_client_loc_stop(locClient_, input, kQmiTimeoutSec, nullptr, onStopReady, this);
}

void Gnss::onStopReady(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocStopOutput) output =
            qmi_client_loc_stop_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr || !qmi_message_loc_stop_output_get_result(output, &error)) {
        LOG(WARNING) << "QMI LOC stop failed: " << (error ? error->message : "unknown");
    }
    self->sessionRunning_ = false;
    LOG(INFO) << "QMI LOC session stopped";
    self->reportStatus(IGnssCallback::GnssStatusValue::SESSION_END);
}

void Gnss::sendInjectUtcTime(int64_t timeMs, uint32_t uncertaintyMs) {
    if (locClient_ == nullptr || timeMs <= 0) {
        return;
    }
    g_autoptr(QmiMessageLocInjectUtcTimeInput) input = qmi_message_loc_inject_utc_time_input_new();
    qmi_message_loc_inject_utc_time_input_set_utc_time(input, static_cast<guint64>(timeMs),
                                                       nullptr);
    qmi_message_loc_inject_utc_time_input_set_time_uncertainty(input, uncertaintyMs, nullptr);
    qmi_client_loc_inject_utc_time(locClient_, input, kQmiTimeoutSec, nullptr,
                                   onInjectUtcTimeReady, this);
}

void Gnss::onInjectUtcTimeReady(GObject* source, GAsyncResult* res, gpointer /*userData*/) {
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocInjectUtcTimeOutput) output =
            qmi_client_loc_inject_utc_time_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr || !qmi_message_loc_inject_utc_time_output_get_result(output, &error)) {
        LOG(WARNING) << "QMI LOC inject-utc-time failed: " << (error ? error->message : "unknown");
    }
}

void Gnss::sendInjectPosition(double lat, double lon, float accuracyMeters, int64_t timestampMs) {
    if (locClient_ == nullptr) {
        return;
    }
    g_autoptr(QmiMessageLocInjectPositionInput) input = qmi_message_loc_inject_position_input_new();
    qmi_message_loc_inject_position_input_set_latitude(input, lat, nullptr);
    qmi_message_loc_inject_position_input_set_longitude(input, lon, nullptr);
    qmi_message_loc_inject_position_input_set_position_source(input, QMI_LOC_POSITION_SOURCE_OTHER,
                                                              nullptr);
    float unc = std::max(accuracyMeters, 1000.0f);
    qmi_message_loc_inject_position_input_set_horizontal_uncertainty_circular(input, unc, nullptr);
    qmi_message_loc_inject_position_input_set_horizontal_confidence(input, 68, nullptr);
    int64_t utcMs = (timestampMs >= kMinValidEpochMs) ? timestampMs : (g_get_real_time() / 1000);
    if (utcMs > 0) {
        qmi_message_loc_inject_position_input_set_utc_timestamp(input, static_cast<guint64>(utcMs),
                                                                nullptr);
    }
    qmi_client_loc_inject_position(locClient_, input, kQmiTimeoutSec, nullptr,
                                   onInjectPositionReady, this);
}

void Gnss::onInjectPositionReady(GObject* source, GAsyncResult* res, gpointer /*userData*/) {
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocInjectPositionOutput) output =
            qmi_client_loc_inject_position_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr || !qmi_message_loc_inject_position_output_get_result(output, &error)) {
        LOG(WARNING) << "QMI LOC inject-position failed: " << (error ? error->message : "unknown");
    }
}

void Gnss::sendDeleteAssistanceData() {
    if (locClient_ == nullptr) {
        return;
    }
    g_autoptr(QmiMessageLocDeleteAssistanceDataInput) input =
            qmi_message_loc_delete_assistance_data_input_new();
    qmi_message_loc_delete_assistance_data_input_set_delete_all(input, TRUE, nullptr);
    qmi_client_loc_delete_assistance_data(locClient_, input, kQmiTimeoutSec, nullptr,
                                           onDeleteAssistanceDataReady, this);
}

void Gnss::onDeleteAssistanceDataReady(GObject* source, GAsyncResult* res, gpointer /*userData*/) {
    g_autoptr(GError) error = nullptr;
    g_autoptr(QmiMessageLocDeleteAssistanceDataOutput) output =
            qmi_client_loc_delete_assistance_data_finish(QMI_CLIENT_LOC(source), res, &error);
    if (output == nullptr ||
        !qmi_message_loc_delete_assistance_data_output_get_result(output, &error)) {
        LOG(WARNING) << "QMI LOC delete-assistance-data failed: "
                     << (error ? error->message : "unknown");
    }
}

void Gnss::disconnectModem() {
    usedSvs_.clear();
    sessionRunning_ = false;
    eventsRegistered_ = false;
    startFallbackTried_ = false;
    connecting_ = false;

    psds_->setClient(nullptr);
    if (locClient_ != nullptr) {
        if (xtraSignalId_ != 0) g_signal_handler_disconnect(locClient_, xtraSignalId_);
        xtraSignalId_ = 0;
        if (posSignalId_ != 0) g_signal_handler_disconnect(locClient_, posSignalId_);
        if (svSignalId_ != 0) g_signal_handler_disconnect(qmiDevice_, svSignalId_);
        if (nmeaSignalId_ != 0) g_signal_handler_disconnect(locClient_, nmeaSignalId_);
        if (lockSignalId_ != 0) g_signal_handler_disconnect(locClient_, lockSignalId_);
        posSignalId_ = 0;
        svSignalId_ = 0;
        nmeaSignalId_ = 0;
        lockSignalId_ = 0;

        if (qmiDevice_ != nullptr) {
            qmi_device_release_client(qmiDevice_, QMI_CLIENT(locClient_),
                                      QMI_DEVICE_RELEASE_CLIENT_FLAGS_RELEASE_CID, 2, nullptr,
                                      nullptr, nullptr);
        }
        g_clear_object(&locClient_);
    }

    if (qmiDevice_ != nullptr) {
        if (removedSignalId_ != 0) {
            g_signal_handler_disconnect(qmiDevice_, removedSignalId_);
            removedSignalId_ = 0;
        }
        qmi_device_close_async(qmiDevice_, 2, nullptr, nullptr, nullptr);
        g_clear_object(&qmiDevice_);
    }

    if (qrtrBus_ != nullptr) {
        g_clear_object(&qrtrBus_);
    }
}

void Gnss::onDeviceRemoved(QmiDevice* /*device*/, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    LOG(WARNING) << "QMI device removed; scheduling reconnect";
    self->disconnectModem();
    self->scheduleReconnect();
}

void Gnss::onPositionReportSignal(QmiClientLoc* /*client*/,
                                  QmiIndicationLocPositionReportOutput* output, gpointer userData) {
    static_cast<Gnss*>(userData)->handlePositionReport(output);
}

void Gnss::handlePositionReport(QmiIndicationLocPositionReportOutput* output) {
    if (output == nullptr || !sessionWanted_.load()) {
        return;
    }

    usedSvs_.clear();
    QmiLocSessionStatus status = QMI_LOC_SESSION_STATUS_GENERAL_FAILURE;
    if (!qmi_indication_loc_position_report_output_get_session_status(output, &status, nullptr)) {
        return;
    }
    if (status == QMI_LOC_SESSION_STATUS_ENGINE_LOCKED) {
        LOG(WARNING) << "QMI LOC reported ENGINE_LOCKED; clearing engine lock";
        sessionRunning_ = false;
        sendSetEngineLockNone();
        return;
    }
    if (status != QMI_LOC_SESSION_STATUS_SUCCESS && status != QMI_LOC_SESSION_STATUS_IN_PROGRESS) {
        return;
    }

    gdouble lat = 0.0;
    gdouble lon = 0.0;
    if (!qmi_indication_loc_position_report_output_get_latitude(output, &lat, nullptr) ||
        !qmi_indication_loc_position_report_output_get_longitude(output, &lon, nullptr)) {
        return;
    }
    if (!std::isfinite(lat) || !std::isfinite(lon)) {
        return;
    }

    GnssLocation loc{};
    loc.gnssLocationFlags = GnssLocation::HAS_LAT_LONG;
    loc.latitudeDegrees = lat;
    loc.longitudeDegrees = lon;

    gfloat auxf = 0.0f;
    if (qmi_indication_loc_position_report_output_get_altitude_from_ellipsoid(output, &auxf,
                                                                              nullptr) &&
        std::isfinite(auxf)) {
        loc.altitudeMeters = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_ALTITUDE;
    } else if (qmi_indication_loc_position_report_output_get_altitude_from_sealevel(output, &auxf,
                                                                                    nullptr) &&
               std::isfinite(auxf)) {
        loc.altitudeMeters = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_ALTITUDE;
    }

    if (qmi_indication_loc_position_report_output_get_horizontal_speed(output, &auxf, nullptr) &&
        std::isfinite(auxf)) {
        loc.speedMetersPerSec = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_SPEED;
    }

    if (qmi_indication_loc_position_report_output_get_heading(output, &auxf, nullptr) &&
        std::isfinite(auxf)) {
        loc.bearingDegrees = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_BEARING;
    }

    if (qmi_indication_loc_position_report_output_get_horizontal_uncertainty_circular(output, &auxf,
                                                                                      nullptr) &&
        std::isfinite(auxf) && auxf > 0.0f) {
        loc.horizontalAccuracyMeters = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_HORIZONTAL_ACCURACY;
    }

    if (qmi_indication_loc_position_report_output_get_vertical_uncertainty(output, &auxf,
                                                                           nullptr) &&
        std::isfinite(auxf) && auxf > 0.0f) {
        loc.verticalAccuracyMeters = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_VERTICAL_ACCURACY;
    }

    if (qmi_indication_loc_position_report_output_get_speed_uncertainty(output, &auxf, nullptr) &&
        std::isfinite(auxf) && auxf > 0.0f) {
        loc.speedAccuracyMetersPerSecond = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_SPEED_ACCURACY;
    }

    if (qmi_indication_loc_position_report_output_get_heading_uncertainty(output, &auxf, nullptr) &&
        std::isfinite(auxf) && auxf > 0.0f) {
        loc.bearingAccuracyDegrees = auxf;
        loc.gnssLocationFlags |= GnssLocation::HAS_BEARING_ACCURACY;
    }

    guint64 utcMs = 0;
    if (qmi_indication_loc_position_report_output_get_utc_timestamp(output, &utcMs, nullptr) &&
        utcMs > 0) {
        loc.timestampMillis = static_cast<int64_t>(utcMs);
    } else {
        loc.timestampMillis = g_get_real_time() / 1000;
    }

    loc.elapsedRealtime.flags = static_cast<int32_t>(ElapsedRealtime::HAS_TIMESTAMP_NS) |
                                static_cast<int32_t>(ElapsedRealtime::HAS_TIME_UNCERTAINTY_NS);
    loc.elapsedRealtime.timestampNs = ::android::elapsedRealtimeNano();
    loc.elapsedRealtime.timeUncertaintyNs = 1000000.0;  // 1 ms

    // Searching or tracking a satellite does not mean it contributed to the fix.
    GArray* used = nullptr;
    if (qmi_indication_loc_position_report_output_get_satellites_used(output, &used, nullptr) &&
        used && used->len) {
        const auto* ids = reinterpret_cast<const guint16*>(used->data);
        usedSvs_.assign(ids, ids + used->len);
        usedSvsUntilNs_ = loc.elapsedRealtime.timestampNs + 2LL * minIntervalMs_.load() * 1000000;
    }

    auto cb = getCallback();
    if (cb != nullptr) {
        auto ret = cb->gnssLocationCb(loc);
        if (!ret.isOk()) {
            LOG(WARNING) << "gnssLocationCb failed: " << ret.getDescription();
        }
    }
}

void Gnss::onIndication(QmiDevice*, QmiMessage* message, gpointer userData) {
    auto* self = static_cast<Gnss*>(userData);
    if (qmi_message_get_service(message) != QMI_SERVICE_LOC || !self->locClient_)
        return;
    const auto cid = qmi_message_get_client_id(message);
    if (cid != QMI_CID_BROADCAST && cid != qmi_client_get_cid(QMI_CLIENT(self->locClient_)))
        return;
    const auto id = qmi_message_get_message_id(message);
    if (id == 0x0025)
        self->handleGnssSvInfo(message);
    else if (id == 0x0029)
        self->psds_->requestDownload();
}

void Gnss::handleGnssSvInfo(QmiMessage* message) {
    if (!svStatusActive_.load() || !sessionWanted_.load())
        return;
    auto cb = getCallback();
    if (!cb)
        return;

    auto tlv = [message](guint8 type) {
        guint16 size = 0;
        const auto* data = qmi_message_get_raw_tlv(message, type, &size);
        return loc::List{data, size};
    };
    if (::android::elapsedRealtimeNano() >= usedSvsUntilNs_)
        usedSvs_.clear();

    using Flags = IGnssCallback::GnssSvFlags;
    std::vector<IGnssCallback::GnssSvInfo> svList;
    auto append = [&](const loc::Satellite& elem, int64_t hz) {
        IGnssCallback::GnssSvInfo sv{};
        const auto constellation = mapQmiConstellation(elem.system, elem.id, &sv.svid);
        if (constellation == GnssConstellationType::UNKNOWN)
            return;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        sv.constellation = constellation;
        sv.carrierFrequencyHz = hz;
#pragma clang diagnostic pop
        GnssSignalType signalType{};
        signalType.constellation = constellation;
        signalType.carrierFrequencyHz = hz;
        signalType.codeType = GnssSignalType::CODE_TYPE_UNKNOWN;
        sv.signalType = std::move(signalType);
        if (hz)
            sv.svFlag |= static_cast<int32_t>(Flags::HAS_CARRIER_FREQUENCY);
        if ((elem.valid & QMI_LOC_SATELLITE_VALID_INFORMATION_SIGNAL_TO_NOISE_RATIO) &&
            std::isfinite(elem.cn0) && elem.cn0 > 0) {
            sv.cN0Dbhz = elem.cn0;
            sv.basebandCN0DbHz = elem.cn0;
        }
        if ((elem.valid & QMI_LOC_SATELLITE_VALID_INFORMATION_ELEVATION) &&
            std::isfinite(elem.elevation))
            sv.elevationDegrees = elem.elevation;
        if ((elem.valid & QMI_LOC_SATELLITE_VALID_INFORMATION_AZIMUTH) &&
            std::isfinite(elem.azimuth))
            sv.azimuthDegrees = elem.azimuth;

        // LOC v02 svInfoMask is a bit mask, not an ordinal.
        if (elem.valid & QMI_LOC_SATELLITE_VALID_INFORMATION_SATELLITE_INFO_MASK) {
            if (elem.navigation & 1)
                sv.svFlag |= static_cast<int32_t>(Flags::HAS_EPHEMERIS_DATA);
            if (elem.navigation & 2)
                sv.svFlag |= static_cast<int32_t>(Flags::HAS_ALMANAC_DATA);
        }
        // The position report uses one global ID space. SV_INFO can use
        // constellation-local IDs, e.g. GPS 1 and GLONASS 1 in one report.
        int32_t globalId = sv.svid;
        if (constellation == GnssConstellationType::GLONASS)
            globalId += 64;
        else if (constellation == GnssConstellationType::BEIDOU)
            globalId += 200;
        else if (constellation == GnssConstellationType::GALILEO)
            globalId += 300;
        if (std::find(usedSvs_.begin(), usedSvs_.end(), globalId) != usedSvs_.end())
            sv.svFlag |= static_cast<int32_t>(Flags::USED_IN_FIX);
        svList.push_back(std::move(sv));
    };
    if (!loc::decode(tlv(0x10), tlv(0x11), tlv(0x12), append))
        return;

    auto ret = cb->gnssSvStatusCb(svList);
    if (!ret.isOk()) {
        LOG(WARNING) << "gnssSvStatusCb failed: " << ret.getDescription();
    }
}

void Gnss::onNmeaSignal(QmiClientLoc* /*client*/, QmiIndicationLocNmeaOutput* output,
                        gpointer userData) {
    static_cast<Gnss*>(userData)->handleNmea(output);
}

void Gnss::handleNmea(QmiIndicationLocNmeaOutput* output) {
    if (output == nullptr || !nmeaActive_.load()) {
        return;
    }
    const gchar* nmea = nullptr;
    if (!qmi_indication_loc_nmea_output_get_nmea_string(output, &nmea, nullptr) ||
        nmea == nullptr || nmea[0] == '\0') {
        return;
    }

    auto cb = getCallback();
    if (cb != nullptr) {
        int64_t tsMs = g_get_real_time() / 1000;
        auto ret = cb->gnssNmeaCb(tsMs, std::string(nmea));
        if (!ret.isOk()) {
            LOG(WARNING) << "gnssNmeaCb failed: " << ret.getDescription();
        }
    }
}

ndk::ScopedAStatus Gnss::setCallback(const std::shared_ptr<IGnssCallback>& callback) {
    if (callback == nullptr) {
        return ndk::ScopedAStatus::fromServiceSpecificError(ERROR_INVALID_ARGUMENT);
    }
    {
        std::lock_guard<std::mutex> lock(callbackMutex_);
        callback_ = callback;
    }

    int32_t capabilities = static_cast<int32_t>(IGnssCallback::CAPABILITY_SCHEDULING) |
                           static_cast<int32_t>(IGnssCallback::CAPABILITY_SINGLE_SHOT);
    auto ret = callback->gnssSetCapabilitiesCb(capabilities);
    if (!ret.isOk()) {
        LOG(WARNING) << "gnssSetCapabilitiesCb failed: " << ret.getDescription();
    }

    IGnssCallback::GnssSystemInfo sysInfo{};
    sysInfo.yearOfHw = 2020;
    sysInfo.name = "Qualcomm SDX55M QMI LOC";
    ret = callback->gnssSetSystemInfoCb(sysInfo);
    if (!ret.isOk()) {
        LOG(WARNING) << "gnssSetSystemInfoCb failed: " << ret.getDescription();
    }

    reportStatus(IGnssCallback::GnssStatusValue::ENGINE_ON);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::start() {
    sessionWanted_.store(true);
    postToWorker(
            [](gpointer data) -> gboolean {
                auto* self = static_cast<Gnss*>(data);
                self->startFallbackTried_ = false;
                self->startLocSession();
                return G_SOURCE_REMOVE;
            },
            this);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::stop() {
    sessionWanted_.store(false);
    postToWorker(
            [](gpointer data) -> gboolean {
                static_cast<Gnss*>(data)->stopLocSession();
                return G_SOURCE_REMOVE;
            },
            this);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::close() {
    stop();
    reportStatus(IGnssCallback::GnssStatusValue::ENGINE_OFF);
    std::lock_guard<std::mutex> lock(callbackMutex_);
    callback_ = nullptr;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::injectTime(int64_t timeMs, int64_t timeReferenceMs,
                                    int32_t uncertaintyMs) {
    auto* req = new InjectTimeReq{
            this, timeMs, timeReferenceMs, static_cast<uint32_t>(std::max<int32_t>(uncertaintyMs, 1))};
    postToWorker(
            [](gpointer data) -> gboolean {
                auto* r = static_cast<InjectTimeReq*>(data);
                // Android UTC is valid at the supplied elapsed realtime, not at dispatch.
                const int64_t nowMs = ::android::elapsedRealtimeNano() / 1000000;
                if (r->referenceMs < 0 || r->referenceMs > nowMs || r->timeMs < kMinValidEpochMs)
                    return G_SOURCE_REMOVE;

                const int64_t ageMs = nowMs - r->referenceMs;
                if (r->timeMs <= INT64_MAX - ageMs)
                    r->self->sendInjectUtcTime(r->timeMs + ageMs, r->uncertaintyMs);
                return G_SOURCE_REMOVE;
            },
            req, [](gpointer data) { delete static_cast<InjectTimeReq*>(data); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::injectLocation(const GnssLocation& location) {
    if ((location.gnssLocationFlags & GnssLocation::HAS_LAT_LONG) == 0) {
        return ndk::ScopedAStatus::ok();
    }
    float acc = (location.gnssLocationFlags & GnssLocation::HAS_HORIZONTAL_ACCURACY)
                        ? static_cast<float>(location.horizontalAccuracyMeters)
                        : 1000.0f;
    auto* req = new InjectPositionReq{this, location.latitudeDegrees, location.longitudeDegrees,
                                      acc, location.timestampMillis};
    postToWorker(
            [](gpointer data) -> gboolean {
                auto* r = static_cast<InjectPositionReq*>(data);
                r->self->sendInjectPosition(r->latitude, r->longitude, r->accuracyMeters,
                                            r->timestampMs);
                return G_SOURCE_REMOVE;
            },
            req, [](gpointer data) { delete static_cast<InjectPositionReq*>(data); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::injectBestLocation(const GnssLocation& location) {
    return injectLocation(location);
}

ndk::ScopedAStatus Gnss::deleteAidingData(GnssAidingData /*aidingDataFlags*/) {
    postToWorker(
            [](gpointer data) -> gboolean {
                static_cast<Gnss*>(data)->sendDeleteAssistanceData();
                return G_SOURCE_REMOVE;
            },
            this);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::setPositionMode(const PositionModeOptions& options) {
    lowPowerMode_.store(options.lowPowerMode);
    positionMode_.store(static_cast<int32_t>(options.mode));
    recurrence_.store(static_cast<int32_t>(options.recurrence));
    minIntervalMs_.store(static_cast<uint32_t>(std::max<int32_t>(options.minIntervalMs, 1000)));
    postToWorker(
            [](gpointer data) -> gboolean {
                auto* self = static_cast<Gnss*>(data);
                self->sendSetOperationMode();
                if (self->sessionWanted_.load() && self->sessionRunning_) {
                    self->startLocSession();
                }
                return G_SOURCE_REMOVE;
            },
            this);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::startSvStatus() {
    svStatusActive_.store(true);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::stopSvStatus() {
    svStatusActive_.store(false);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::startNmea() {
    nmeaActive_.store(true);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::stopNmea() {
    nmeaActive_.store(false);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::getExtensionPsds(std::shared_ptr<IGnssPsds>* out) {
    *out = psds_;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::getExtensionGnssConfiguration(std::shared_ptr<IGnssConfiguration>* out) {
    *out = configuration_;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::getExtensionGnssPowerIndication(
        std::shared_ptr<IGnssPowerIndication>* out) {
    *out = powerIndication_;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::getExtensionGnssMeasurement(
        std::shared_ptr<IGnssMeasurementInterface>* out) {
    *out = measurement_;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Gnss::getExtensionGnssBatching(std::shared_ptr<IGnssBatching>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionGnssGeofence(std::shared_ptr<IGnssGeofence>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionGnssNavigationMessage(
        std::shared_ptr<IGnssNavigationMessageInterface>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionAGnss(std::shared_ptr<IAGnss>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionAGnssRil(std::shared_ptr<IAGnssRil>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionGnssDebug(std::shared_ptr<IGnssDebug>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionGnssVisibilityControl(
        std::shared_ptr<visibility_control::IGnssVisibilityControl>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionGnssAntennaInfo(std::shared_ptr<IGnssAntennaInfo>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionMeasurementCorrections(
        std::shared_ptr<measurement_corrections::IMeasurementCorrectionsInterface>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Gnss::getExtensionGnssAssistanceInterface(
        std::shared_ptr<gnss_assistance::IGnssAssistanceInterface>* out) {
    *out = nullptr;
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

}  // namespace aidl::android::hardware::gnss
