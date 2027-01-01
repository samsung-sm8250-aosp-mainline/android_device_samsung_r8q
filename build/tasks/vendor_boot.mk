# SPDX-License-Identifier: Apache-2.0

ifeq ($(USES_DEVICE_SAMSUNG_R8Q),true)

# With header version 3 the bootloader always adds androidboot.force_normal_boot=1.
# init then uses /first_stage_ramdisk as its root before it checks and mounts the
# partitions. Soong only installs there without a recovery partition.
R8Q_FIRST_STAGE_OUT := $(TARGET_VENDOR_RAMDISK_OUT)/first_stage_ramdisk

$(R8Q_FIRST_STAGE_OUT)/system/bin/e2fsck: $(TARGET_RAMDISK_OUT)/system/bin/e2fsck
	$(copy-file-to-target)

$(R8Q_FIRST_STAGE_OUT)/system/etc/fstab.r8q: $(DEVICE_PATH)/configs/fstab/fstab.r8q
	$(copy-file-to-target)

$(INTERNAL_VENDOR_RAMDISK_TARGET): \
    $(R8Q_FIRST_STAGE_OUT)/system/bin/e2fsck \
    $(R8Q_FIRST_STAGE_OUT)/system/etc/fstab.r8q

endif
