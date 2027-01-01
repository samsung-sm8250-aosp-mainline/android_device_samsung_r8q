#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

USES_DEVICE_SAMSUNG_R8Q := true

# Inherit from mainline/qcom-common
include device/mainline/qcom-common/BoardConfigMainlineQcomCommon.mk

# A/B
AB_OTA_UPDATER := false

# Boot parameters
# The bootloader appends its own parameters, such as another boot_devices.
# The first one counts, so keep the androidboot parameters here.
BOARD_KERNEL_CMDLINE := \
    $(MAINLINE_COMMON_ANDROIDBOOT_PARAMS) \
    $(MAINLINE_QCOM_SOC_ANDROIDBOOT_PARAMS) \
    androidboot.hardware=r8q \
    $(MAINLINE_COMMON_KERNEL_PARAMS) \
    arm-smmu.disable_bypass=0 \
    fw_devlink.sync_state=timeout \
    irqchip.gicv3_pseudo_nmi=1 \
    panic=30 \
    cpuidle.governor=teo \
    pcie_aspm=powersave

# The recovery image has header version 2, and the bootloader ignores the
# extra_cmdline field of it. The kernel keeps 2047 characters, of which the
# bootloader needs the rest. Put module
# parameters in configs/modprobe/modules.options instead.
ifneq ($(shell [ $$(printf '%s' '$(strip $(BOARD_KERNEL_CMDLINE))' | wc -c) -lt 512 ] && echo true),true)
$(error BOARD_KERNEL_CMDLINE must be shorter than 512 characters)
endif

# Bootloader
# The installer renames the logdump partition to vendor_boot, see README.md. The bootloader has
# no support for bootconfig, which the version 4 requires.
BOARD_BOOT_HEADER_VERSION := 3
BOARD_INCLUDE_DTB_IN_BOOTIMG := true
BOARD_KERNEL_BASE := 0x00000000
BOARD_KERNEL_PAGESIZE := 4096
BOARD_MKBOOTIMG_ARGS += \
    --dtb_offset 0x01f00000 \
    --header_version $(BOARD_BOOT_HEADER_VERSION)
# The recovery has to start without vendor_boot
BOARD_RECOVERY_MKBOOTIMG_ARGS := \
    --dtb_offset 0x01f00000 \
    --header_version 2
BOARD_PREBUILT_DTBOIMAGE := $(DEVICE_PATH)/prebuilts/dtbo.img

# Display
TARGET_SCREEN_DENSITY := 420

# Fastboot
TARGET_BOARD_FASTBOOT_INFO_FILE := $(DEVICE_PATH)/misc/fastboot-info.txt

# Filesystem
TARGET_USERIMAGES_USE_EXT4 := true
TARGET_USERIMAGES_USE_F2FS := true
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := f2fs

# Graphics (Mesa)
BOARD_MESA3D_MESON_ARGS += --wrap-mode=nofallback

# Kernel
BOARD_KERNEL_IMAGE_NAME := Image
TARGET_DTB_LIST_WILDCARD := qcom/sm8250-samsung-r8q
TARGET_KERNEL_DTB := qcom/sm8250-samsung-r8q.dtb
TARGET_KERNEL_SOURCE := kernel/mainline/sm8250
TARGET_KERNEL_CONFIG := defconfig
TARGET_KERNEL_CONFIG_EXT := \
    $(DEVICE_PATH)/configs/kernel/r8q.config \
    kernel/mainline/configs/fragments/android-base-pre/common.config \
    kernel/mainline/configs/fragments/android-base-pre/arm64.config \
    kernel/configs/b/android-6.12/android-base.config \
    kernel/mainline/configs/fragments/android-base-conditional/CONFIG_ARM64-y.config \
    kernel/mainline/configs/fragments/common.config \
    kernel/mainline/configs/fragments/n/disable-clang-hardening-features.config \
    kernel/mainline/configs/fragments/n/faster-build-time.config \
    $(DEVICE_PATH)/configs/kernel/trim.config \
    $(DEVICE_PATH)/configs/kernel/fixups.config

# Kernel modules
BOARD_VENDOR_KERNEL_MODULES_LOAD := \
    $(strip $(shell cat $(DEVICE_PATH)/configs/modprobe/modules.load.basic)) \
    $(strip $(shell cat $(DEVICE_PATH)/configs/modprobe/modules.load.drm)) \
    $(strip $(shell cat $(DEVICE_PATH)/configs/modprobe/modules.load.touchscreen)) \
    qcom-wdt.ko

BOARD_RECOVERY_RAMDISK_KERNEL_MODULES_LOAD := \
    $(BOARD_VENDOR_KERNEL_MODULES_LOAD)
BOARD_VENDOR_RAMDISK_KERNEL_MODULES_LOAD := \
    $(BOARD_VENDOR_KERNEL_MODULES_LOAD)
RECOVERY_KERNEL_MODULES := \
    $(BOARD_RECOVERY_RAMDISK_KERNEL_MODULES_LOAD)
BOOT_KERNEL_MODULES := \
    $(BOARD_VENDOR_KERNEL_MODULES_LOAD)

BOARD_RECOVERY_KERNEL_MODULES_OPTIONS_FILE := $(DEVICE_PATH)/configs/modprobe/modules.options
BOARD_VENDOR_RAMDISK_KERNEL_MODULES_OPTIONS_FILE := $(DEVICE_PATH)/configs/modprobe/modules.options

TARGET_AUTO_COLLECT_KERNEL_MODULE_DEPS := true

# OTA
TARGET_OTA_ASSERT_DEVICE := r8q

# Partitions
BOARD_USES_METADATA_PARTITION := true

BOARD_BOOTIMAGE_PARTITION_SIZE := 67108864
BOARD_CACHEIMAGE_PARTITION_SIZE := 629145600
BOARD_DTBOIMG_PARTITION_SIZE := 10485760
BOARD_RECOVERYIMAGE_PARTITION_SIZE := 82694144
BOARD_VENDOR_BOOTIMAGE_PARTITION_SIZE := 16777216

DLKM_PARTITIONS := system_dlkm vendor_dlkm
SSI_PARTITIONS := product system system_ext
TREBLE_PARTITIONS := odm vendor
ALL_PARTITIONS := $(DLKM_PARTITIONS) $(SSI_PARTITIONS) $(TREBLE_PARTITIONS)

BOARD_SUPER_PARTITION_SIZE := 10292822016
BOARD_SUPER_PARTITION_GROUPS := qti_dynamic_partitions
BOARD_QTI_DYNAMIC_PARTITIONS_PARTITION_LIST := $(ALL_PARTITIONS)
BOARD_QTI_DYNAMIC_PARTITIONS_SIZE := 10288627712

$(foreach p, $(DLKM_PARTITIONS), \
    $(eval BOARD_USES_$(call to-upper, $(p))IMAGE := true))

BOARD_PRODUCTIMAGE_PARTITION_RESERVED_SIZE := 2147483648
BOARD_SYSTEMIMAGE_PARTITION_RESERVED_SIZE := 1073741824
BOARD_SYSTEM_EXTIMAGE_PARTITION_RESERVED_SIZE := 536870912
-include vendor/lineage/config/BoardConfigReservedSize.mk

$(foreach p, $(call to-upper, $(ALL_PARTITIONS)), \
    $(eval TARGET_COPY_OUT_$(p) := $(call to-lower, $(p))))

# GApps install files to these partitions, so they must be writable
$(foreach p, $(call to-upper, $(SSI_PARTITIONS)), \
    $(eval BOARD_$(p)IMAGE_EXTFS_INODE_COUNT := -1) \
    $(eval BOARD_$(p)IMAGE_FILE_SYSTEM_TYPE := ext4))

# Do not enable dedupe, recoveries with a downstream kernel cannot mount it
BOARD_EROFS_PCLUSTER_SIZE := 65536
$(foreach p, $(call to-upper, $(DLKM_PARTITIONS) $(TREBLE_PARTITIONS)), \
    $(eval BOARD_$(p)IMAGE_FILE_SYSTEM_TYPE := erofs))

BOARD_ROOT_EXTRA_SYMLINKS += /mnt/vendor/sec_efs:/efs

# Properties
TARGET_ODM_PROP += $(DEVICE_PATH)/configs/properties/odm.prop
TARGET_VENDOR_PROP += $(DEVICE_PATH)/configs/properties/vendor.prop

# Ramdisk
BOARD_RAMDISK_USE_LZ4 := true

# Recovery
TARGET_RECOVERY_DENSITY := xxhdpi
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/configs/fstab/fstab.r8q

# Releasetools
TARGET_RELEASETOOLS_EXTENSIONS := $(DEVICE_PATH)/misc

# SELinux
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor
SYSTEM_EXT_PRIVATE_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/system_ext/private

ifneq ($(LINEAGE_BUILD),)
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor/lineage
endif

# Wi-Fi
# The driver runs these together on up to two channels, see `iw phy`
WIFI_HAL_INTERFACE_COMBINATIONS := {{{STA}, 1}, {{AP, P2P}, 1}}
