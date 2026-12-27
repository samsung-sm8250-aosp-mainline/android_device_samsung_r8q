#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

ifeq ($(USES_DEVICE_SAMSUNG_R8Q),true)

ABL_RECOVERY_OUT_DIR := $(call intermediates-dir-for,PACKAGING,abl_recovery)
ABL_RECOVERY_RAMDISK := $(ABL_RECOVERY_OUT_DIR)/ramdisk.img
ABL_RECOVERY_DTB := $(TARGET_OUT_INTERMEDIATES)/KERNEL_OBJ/arch/arm64/boot/dts/qcom/sm8250-samsung-r8q.dtb
ABL_RECOVERY_AVB_KEY := external/avb/test/data/testkey_rsa4096.pem
ABL_RECOVERY_MAKE_RAMDISK := $(DEVICE_PATH)/build/tools/make_abl_ramdisk.py

INSTALLED_R8Q_ABL_RECOVERY_TARGET := $(PRODUCT_OUT)/recovery-abl.img

$(ABL_RECOVERY_RAMDISK): $(ABL_RECOVERY_MAKE_RAMDISK) $(recovery_ramdisk) \
        $(INTERNAL_VENDOR_RAMDISK_TARGET) $(INTERNAL_VENDOR_BOOTCONFIG_TARGET)
	$(hide) mkdir -p $(dir $@)
	$(hide) python3 $< $@ $(INTERNAL_VENDOR_BOOTCONFIG_TARGET) \
		$(recovery_ramdisk) $(INTERNAL_VENDOR_RAMDISK_TARGET)

$(ABL_RECOVERY_DTB): $(INSTALLED_KERNEL_TARGET)

$(INSTALLED_R8Q_ABL_RECOVERY_TARGET): $(MKBOOTIMG) $(AVBTOOL) $(INSTALLED_KERNEL_TARGET) \
        $(ABL_RECOVERY_DTB) $(ABL_RECOVERY_RAMDISK) $(ABL_RECOVERY_AVB_KEY)
	$(call pretty,"Target ABL recovery image: $@")
	$(hide) $(MKBOOTIMG) \
		--header_version 2 \
		--pagesize 4096 \
		--base 0x0 \
		--kernel_offset 0x00008000 \
		--ramdisk_offset 0x01000000 \
		--tags_offset 0x00000100 \
		--dtb_offset 0x01f00000 \
		--os_version $(PLATFORM_VERSION_LAST_STABLE) \
		--os_patch_level $(PLATFORM_SECURITY_PATCH) \
		--cmdline "$(filter-out bootconfig,$(INTERNAL_KERNEL_CMDLINE)) bootconfig" \
		--kernel $(INSTALLED_KERNEL_TARGET) \
		--ramdisk $(ABL_RECOVERY_RAMDISK) \
		--dtb $(ABL_RECOVERY_DTB) \
		--output $@
	$(hide) $(AVBTOOL) add_hash_footer \
		--image $@ \
		--partition_name recovery \
		--partition_size $(BOARD_RECOVERYIMAGE_PARTITION_SIZE) \
		--algorithm SHA256_RSA4096 \
		--rollback_index $(PLATFORM_SECURITY_PATCH_TIMESTAMP) \
		--key $(ABL_RECOVERY_AVB_KEY)

.PHONY: ablrecovery
ablrecovery: $(INSTALLED_R8Q_ABL_RECOVERY_TARGET)

.PHONY: bacon
bacon: $(INSTALLED_R8Q_ABL_RECOVERY_TARGET)

endif
