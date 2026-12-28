#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/samsung/r8q

# Audio
TARGET_AUDIO_HAL := mainline
TARGET_AUDIO_MAINLINE_UCM_PROFILES := base

# Radio
TARGET_RADIO_HAL := mm-radio

# Sensors
TARGET_SENSORS_HAL := mainline
TARGET_THERMAL_HAL := linaro-libpm

# SoC
TARGET_QCOM_SOC := sm8250

# Inherit from mainline/qcom-common
$(call inherit-product, device/mainline/qcom-common/mainline_qcom-common.mk)

# Inherit from mainline/samsung-common
$(call inherit-product, hardware/mainline/samsung-common/samsung-common.mk)

# AAPT
PRODUCT_AAPT_PREF_CONFIG := xxhdpi

# Audio
PRODUCT_PACKAGES += \
    alsa-ucm-conf-files-conf.d_sm8250-r8q \
    alsa-ucm-conf-files-Samsung_r8q \
    alsa-ucm-conf-link-conf.d_sm8250_samsung-SamsungGalaxyS20FE \
    alsa-ucm-conf-link-conf.d_sm8250_samsung-SamsungGalaxyS20FE-

# Bluetooth
TARGET_BLUETOOTH_HAL := default-aidl

PRODUCT_PACKAGES += \
    bdaddr

PRODUCT_VENDOR_PROPERTIES += \
    ro.vendor.bt.bdaddr_path=/mnt/vendor/bt_addr

# Bootanimation
TARGET_BOOTANIMATION_HALF_RES := true
TARGET_SCREEN_HEIGHT := 2400
TARGET_SCREEN_WIDTH := 1080

# Camera
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/configs/camera/hi847.conf:$(TARGET_COPY_OUT_VENDOR)/etc/camera/hi847.conf \
    $(DEVICE_PATH)/configs/camera/imx555.conf:$(TARGET_COPY_OUT_VENDOR)/etc/camera/imx555.conf \
    $(DEVICE_PATH)/configs/camera/imx616.conf:$(TARGET_COPY_OUT_VENDOR)/etc/camera/imx616.conf \
    $(DEVICE_PATH)/configs/camera/s5k3l6.conf:$(TARGET_COPY_OUT_VENDOR)/etc/camera/s5k3l6.conf

# Dalvik heap
$(call inherit-product, frameworks/native/build/phone-xhdpi-6144-dalvik-heap.mk)

# Debugging
TARGET_CONSOLE_AS_ROOT := true
TARGET_ENABLE_EARLY_ADBD := true
TARGET_ENABLE_SELOGGER := true

# Display
TARGET_LIGHT_HAL_SCAN_FOR_BACKLIGHT_DEVICES := true

# Dynamic partitions
PRODUCT_USE_DYNAMIC_PARTITIONS := true

# Firmware
PRODUCT_PACKAGES += \
    r8q_firmware_a650 \
    r8q_firmware_qca6390 \
    r8q_firmware_qca6390_bt \
    r8q_firmware_sdx55m_symlink \
    r8q_firmware_sdx55_symlink \
    r8q_firmware_modem_pr_symlink \
    r8q_firmware_venus_symlink

ifneq ($(wildcard vendor/samsung/r8q-firmware),)
PRODUCT_COPY_FILES += \
    vendor/samsung/r8q-firmware/adreno/a650_zap.mbn:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/a650_zap.mbn \
    vendor/samsung/r8q-firmware/adreno/a650_zap.b00:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/a650_zap.b00 \
    vendor/samsung/r8q-firmware/adreno/a650_zap.b01:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/a650_zap.b01 \
    vendor/samsung/r8q-firmware/adreno/a650_zap.b02:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/a650_zap.b02 \
    vendor/samsung/r8q-firmware/qsee/cmnlib64.mdt:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/samsung/r8q/cmnlib64.mdt \
    vendor/samsung/r8q-firmware/qsee/cmnlib64.b00:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/samsung/r8q/cmnlib64.b00 \
    vendor/samsung/r8q-firmware/qsee/cmnlib64.b01:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/samsung/r8q/cmnlib64.b01 \
    vendor/samsung/r8q-firmware/qsee/cmnlib64.b02:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/samsung/r8q/cmnlib64.b02 \
    vendor/samsung/r8q-firmware/qsee/cmnlib64.b03:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/samsung/r8q/cmnlib64.b03 \
    vendor/samsung/r8q-firmware/qsee/cmnlib64.b04:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/samsung/r8q/cmnlib64.b04 \
    vendor/samsung/r8q-firmware/qsee/cmnlib64.b05:$(TARGET_COPY_OUT_VENDOR)/firmware/qcom/sm8250/samsung/r8q/cmnlib64.b05
else
$(warning vendor/samsung/r8q-firmware not found; Adreno 650 zap shader will be missing)
endif

# GNSS
PRODUCT_PACKAGES += \
    android.hardware.gnss-service.qmi

# HIDL
PRODUCT_PACKAGES += \
    vndservicemanager

# Images
PRODUCT_BUILD_BOOT_IMAGE := true
PRODUCT_BUILD_RAMDISK_IMAGE := true
PRODUCT_BUILD_RECOVERY_IMAGE := true
PRODUCT_BUILD_VENDOR_BOOT_IMAGE := true

# Init
PRODUCT_PACKAGES += \
    e2fsck_ramdisk \
    fstab.r8q \
    fstab.r8q.vendor_ramdisk \
    init.r8q.rc \
    init.r8q.dp_reprobe.sh \
    init.r8q.efs.sh \
    init.r8q.power.rc \
    init.r8q.sensors.sh \
    init.r8q.system.rc \
    init.recovery.r8q.rc \
    ueventd.r8q.rc

$(call soong_config_set,libinit,vendor_init_lib,//$(DEVICE_PATH):init_r8q)
$(call soong_config_set,mainline_common_libinit,set_properties_from,devicetree)

# Kernel
PRODUCT_OTA_ENFORCE_VINTF_KERNEL_REQUIREMENTS := false

PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/configs/modprobe/modules.blocklist:$(TARGET_COPY_OUT_VENDOR_DLKM)/lib/modules/modules.blocklist

PRODUCT_PACKAGES += \
    modules.load.normal

PRODUCT_PACKAGES += \
    android.hardware.biometrics.fingerprint-service.samsung \
    libbauthserver

PRODUCT_CHECK_PREBUILT_MAX_PAGE_SIZE := false

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.fingerprint.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.fingerprint.xml

# Media
TARGET_MEDIA_C2_HAL := v4l2_codec2
TARGET_QCOM_USE_IRIS := true

# NFC
PRODUCT_PACKAGES += \
    android.hardware.nfc-service.s3fwrn5

PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/configs/nfc/libnfc-nci.conf:$(TARGET_COPY_OUT_VENDOR)/etc/libnfc-nci.conf \
    frameworks/native/data/etc/android.hardware.nfc.hce.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.nfc.hce.xml \
    frameworks/native/data/etc/android.hardware.nfc.hcef.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.nfc.hcef.xml \
    frameworks/native/data/etc/android.hardware.nfc.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.nfc.xml

# Overlays
PRODUCT_PACKAGES += R8qWifiOverlay

ifneq ($(wildcard hardware/lineage/generic-ims/ims.mk),)
PRODUCT_PACKAGES += CarrierSettingsOverlayCommon
endif

DEVICE_PACKAGE_OVERLAYS += \
    $(DEVICE_PATH)/overlays/overlay

ifneq ($(LINEAGE_BUILD),)
DEVICE_PACKAGE_OVERLAYS += \
    $(DEVICE_PATH)/overlays/overlay-lineage
endif

# Permissions
PRODUCT_PACKAGES += \
    android.hardware.bluetooth_le.prebuilt.xml \
    android.hardware.location.gps.prebuilt.xml \
    android.hardware.sensor.accelerometer.prebuilt.xml \
    android.hardware.sensor.compass.prebuilt.xml \
    android.hardware.sensor.gyroscope.prebuilt.xml \
    android.hardware.sensor.light.prebuilt.xml

PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/configs/permissions/android.hardware.camera.flash.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.flash.xml \
    frameworks/native/data/etc/android.hardware.camera.front.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.front.xml \
    frameworks/native/data/etc/android.hardware.camera.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.xml \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.jazzhand.xml:$(TARGET_COPY_OUT_ODM)/etc/permissions/android.hardware.touchscreen.multitouch.jazzhand.xml \
    frameworks/native/data/etc/android.hardware.usb.accessory.xml:$(TARGET_COPY_OUT_ODM)/etc/permissions/android.hardware.usb.accessory.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:$(TARGET_COPY_OUT_ODM)/etc/permissions/android.hardware.wifi.direct.xml

# Power
TARGET_SUPPORTS_SUSPEND := true

ifneq ($(LINEAGE_BUILD),)
PRODUCT_PACKAGES += \
    vendor.lineage.health-service.default

$(call soong_config_set,lineage_health,charging_control_charging_path,/sys/class/power_supply/max77705-charger/device/bypass_charging)
$(call soong_config_set,lineage_health,charging_control_charging_enabled,0)
$(call soong_config_set,lineage_health,charging_control_charging_disabled,1)
$(call soong_config_set_bool,lineage_health,charging_control_supports_bypass,true)
endif

# Radio
PRODUCT_PACKAGES += \
    sdx55_sahara

PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/configs/modem/78-mm-r8q-sdx55m.rules:$(TARGET_COPY_OUT_VENDOR)/etc/ModemManager/udev-rules.d/78-mm-r8q-sdx55m.rules

ifeq ($(wildcard device/mainline/common/optional/radio-hal_mm-radio/product.mk),)
PRODUCT_PACKAGES += \
    ModemManager \
    android.hardware.mm-radio-service \
    dbus-daemon \
    dbus_system.conf \
    mm_udev_rules_candidate \
    mmcli \
    modem_manager.rc

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.telephony.calling.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.calling.xml \
    frameworks/native/data/etc/android.hardware.telephony.data.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.data.xml \
    frameworks/native/data/etc/android.hardware.telephony.gsm.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.gsm.xml \
    frameworks/native/data/etc/android.hardware.telephony.messaging.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.messaging.xml \
    frameworks/native/data/etc/android.hardware.telephony.radio.access.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.radio.access.xml \
    frameworks/native/data/etc/android.hardware.telephony.subscription.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.subscription.xml
endif

PRODUCT_VENDOR_PROPERTIES += \
    ro.telephony.default_network=9

# Recovery
PRODUCT_COPY_FILES += \
    system/extras/ext4_utils/mke2fs.conf:$(TARGET_COPY_OUT_RECOVERY)/root/system/etc/mke2fs.conf

# Scoped storage
$(call inherit-product, $(SRC_TARGET_DIR)/product/emulated_storage.mk)

# Sensors
# Use the parsed registry from persist. Passing vendor JSON to the SLPI
# would trigger a registry rebuild on the read-only HexagonFS.
PRODUCT_PACKAGES += \
    hexagonrpcd_sdsp_phony \
    r8q_hexagonrpcd_sensors_config \
    vendor_etc_hexagonrpcd-root_sensors_sns_reg_conf \
    vendor_etc_hexagonrpcd-root_sensors_sns_reg_version_symlink \
    vendor_etc_hexagonrpcd-root_sensors_ssc_hw_rev \
    vendor_etc_hexagonrpcd-root_socinfo_symlink

# Shipping API level
TARGET_FOLLOWS_LATEST_SHIPPING_API_LEVEL := true

# Soong namespaces
PRODUCT_SOONG_NAMESPACES += \
    $(DEVICE_PATH) \
    kernel/mainline/configs

# VINTF
TARGET_FOLLOWS_LATEST_VINTF_TARGET_LEVEL := true
