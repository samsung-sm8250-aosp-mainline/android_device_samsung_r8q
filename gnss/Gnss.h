/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/gnss/BnGnss.h>
#include <aidl/android/hardware/gnss/BnGnssConfiguration.h>
#include <aidl/android/hardware/gnss/BnGnssMeasurementInterface.h>
#include <aidl/android/hardware/gnss/BnGnssPowerIndication.h>

#include <glib.h>
#include <libqmi-glib.h>
#include <libqrtr-glib.h>

#include "GnssPsds.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace aidl::android::hardware::gnss {

class GnssConfiguration : public BnGnssConfiguration {
  public:
    ndk::ScopedAStatus setSuplVersion(int32_t) override { return ndk::ScopedAStatus::ok(); }
    ndk::ScopedAStatus setSuplMode(int32_t) override { return ndk::ScopedAStatus::ok(); }
    ndk::ScopedAStatus setLppProfile(int32_t) override { return ndk::ScopedAStatus::ok(); }
    ndk::ScopedAStatus setGlonassPositioningProtocol(int32_t) override {
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setEmergencySuplPdn(bool) override { return ndk::ScopedAStatus::ok(); }
    ndk::ScopedAStatus setEsExtensionSec(int32_t) override { return ndk::ScopedAStatus::ok(); }
    ndk::ScopedAStatus setBlocklist(const std::vector<BlocklistedSource>&) override {
        return ndk::ScopedAStatus::ok();
    }
};

class GnssMeasurementInterface : public BnGnssMeasurementInterface {
  public:
    ndk::ScopedAStatus setCallback(const std::shared_ptr<IGnssMeasurementCallback>&, bool,
                                   bool) override {
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus close() override { return ndk::ScopedAStatus::ok(); }
    ndk::ScopedAStatus setCallbackWithOptions(const std::shared_ptr<IGnssMeasurementCallback>&,
                                              const Options&) override {
        return ndk::ScopedAStatus::ok();
    }
};

class GnssPowerIndication : public BnGnssPowerIndication {
  public:
    ndk::ScopedAStatus setCallback(
            const std::shared_ptr<IGnssPowerIndicationCallback>& callback) override;
    ndk::ScopedAStatus requestGnssPowerStats() override;

  private:
    std::mutex mutex_;
    std::shared_ptr<IGnssPowerIndicationCallback> callback_;
};

class Gnss : public BnGnss {
  public:
    Gnss();
    ~Gnss() override;

    ndk::ScopedAStatus setCallback(const std::shared_ptr<IGnssCallback>& callback) override;
    ndk::ScopedAStatus start() override;
    ndk::ScopedAStatus stop() override;
    ndk::ScopedAStatus close() override;

    ndk::ScopedAStatus injectTime(int64_t timeMs, int64_t timeReferenceMs,
                                  int32_t uncertaintyMs) override;
    ndk::ScopedAStatus injectLocation(const GnssLocation& location) override;
    ndk::ScopedAStatus injectBestLocation(const GnssLocation& location) override;
    ndk::ScopedAStatus deleteAidingData(GnssAidingData aidingDataFlags) override;
    ndk::ScopedAStatus setPositionMode(const PositionModeOptions& options) override;
    ndk::ScopedAStatus startSvStatus() override;
    ndk::ScopedAStatus stopSvStatus() override;
    ndk::ScopedAStatus startNmea() override;
    ndk::ScopedAStatus stopNmea() override;

    ndk::ScopedAStatus getExtensionPsds(std::shared_ptr<IGnssPsds>* out) override;
    ndk::ScopedAStatus getExtensionGnssConfiguration(
            std::shared_ptr<IGnssConfiguration>* out) override;
    ndk::ScopedAStatus getExtensionGnssPowerIndication(
            std::shared_ptr<IGnssPowerIndication>* out) override;
    ndk::ScopedAStatus getExtensionGnssMeasurement(
            std::shared_ptr<IGnssMeasurementInterface>* out) override;
    ndk::ScopedAStatus getExtensionGnssBatching(std::shared_ptr<IGnssBatching>* out) override;
    ndk::ScopedAStatus getExtensionGnssGeofence(std::shared_ptr<IGnssGeofence>* out) override;
    ndk::ScopedAStatus getExtensionGnssNavigationMessage(
            std::shared_ptr<IGnssNavigationMessageInterface>* out) override;
    ndk::ScopedAStatus getExtensionAGnss(std::shared_ptr<IAGnss>* out) override;
    ndk::ScopedAStatus getExtensionAGnssRil(std::shared_ptr<IAGnssRil>* out) override;
    ndk::ScopedAStatus getExtensionGnssDebug(std::shared_ptr<IGnssDebug>* out) override;
    ndk::ScopedAStatus getExtensionGnssVisibilityControl(
            std::shared_ptr<visibility_control::IGnssVisibilityControl>* out) override;
    ndk::ScopedAStatus getExtensionGnssAntennaInfo(
            std::shared_ptr<IGnssAntennaInfo>* out) override;
    ndk::ScopedAStatus getExtensionMeasurementCorrections(
            std::shared_ptr<measurement_corrections::IMeasurementCorrectionsInterface>* out)
            override;
    ndk::ScopedAStatus getExtensionGnssAssistanceInterface(
            std::shared_ptr<gnss_assistance::IGnssAssistanceInterface>* out) override;

  private:
    void workerMain();
    void postToWorker(GSourceFunc func, gpointer data, GDestroyNotify destroy = nullptr);

    void connectModem();
    void tryOpenWwanDevice();
    void openQmiDevice(QmiDevice* device, QmiDeviceOpenFlags flags);
    void disconnectModem();
    void scheduleReconnect();
    void configureLocClient();
    void startLocSession();
    void startLocSessionWith(bool intermediateReports);
    void reportSessionStarted();
    void stopLocSession();
    void sendInjectUtcTime(int64_t timeMs, uint32_t uncertaintyMs);
    void sendInjectPosition(double lat, double lon, float accuracyMeters, int64_t timestampMs);
    void sendDeleteAssistanceData();
    void sendSetEngineLockNone();
    void sendSetOperationMode();

    void handlePositionReport(QmiIndicationLocPositionReportOutput* output);
    void handleGnssSvInfo(QmiMessage* message);
    void handleNmea(QmiIndicationLocNmeaOutput* output);
    void handleGetEngineLock(QmiIndicationLocGetEngineLockOutput* output);

    std::shared_ptr<IGnssCallback> getCallback();
    void reportStatus(IGnssCallback::GnssStatusValue status);

    static void onQrtrBusReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onQmiDeviceFromNodeReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onQmiDeviceFromFileReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onQmiDeviceOpenReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onLocClientAllocated(GObject* source, GAsyncResult* res, gpointer userData);
    static void onRegisterEventsReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onHighAccuracyStartReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onStartReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onStopReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onGetEngineLockReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onSetEngineLockReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onInjectUtcTimeReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onInjectPositionReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onSetOperationModeReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void onDeleteAssistanceDataReady(GObject* source, GAsyncResult* res, gpointer userData);

    static void onPositionReportSignal(QmiClientLoc* client,
                                       QmiIndicationLocPositionReportOutput* output,
                                       gpointer userData);
    static void onIndication(QmiDevice* device, QmiMessage* message, gpointer userData);
    static void onNmeaSignal(QmiClientLoc* client, QmiIndicationLocNmeaOutput* output,
                             gpointer userData);
    static void onGetEngineLockSignal(QmiClientLoc* client,
                                      QmiIndicationLocGetEngineLockOutput* output,
                                      gpointer userData);
    static void onDeviceRemoved(QmiDevice* device, gpointer userData);
    static gboolean onReconnectTimer(gpointer userData);

    std::mutex callbackMutex_;
    std::shared_ptr<IGnssCallback> callback_;

    std::shared_ptr<GnssConfiguration> configuration_;
    std::shared_ptr<GnssMeasurementInterface> measurement_;
    std::shared_ptr<GnssPowerIndication> powerIndication_;
    std::shared_ptr<GnssPsds> psds_;

    std::atomic<bool> sessionWanted_{false};
    std::atomic<bool> svStatusActive_{false};
    std::atomic<bool> nmeaActive_{false};
    std::atomic<bool> lowPowerMode_{false};
    std::atomic<uint32_t> minIntervalMs_{1000};
    std::atomic<int32_t> positionMode_{static_cast<int32_t>(GnssPositionMode::STANDALONE)};
    std::atomic<int32_t> recurrence_{
            static_cast<int32_t>(GnssPositionRecurrence::RECURRENCE_PERIODIC)};

    // Owned and touched exclusively on workerThread_ once started.
    GMainContext* mainContext_ = nullptr;
    GMainLoop* mainLoop_ = nullptr;
    QrtrBus* qrtrBus_ = nullptr;
    QmiDevice* qmiDevice_ = nullptr;
    QmiClientLoc* locClient_ = nullptr;
    bool connecting_ = false;
    bool eventsRegistered_ = false;
    bool sessionRunning_ = false;
    bool startFallbackTried_ = false;
    guint reconnectSourceId_ = 0;
    gulong posSignalId_ = 0;
    gulong xtraSignalId_ = 0;
    gulong svSignalId_ = 0;
    std::vector<guint16> usedSvs_;
    int64_t usedSvsUntilNs_ = 0;
    gulong nmeaSignalId_ = 0;
    gulong lockSignalId_ = 0;
    gulong removedSignalId_ = 0;

    std::thread workerThread_;
};

}  // namespace aidl::android::hardware::gnss
