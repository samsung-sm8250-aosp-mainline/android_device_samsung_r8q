# SPDX-License-Identifier: Apache-2.0

ifeq ($(USES_DEVICE_SAMSUNG_R8Q),true)

R8Q_UBOOT ?= $(DEVICE_PATH)/prebuilts/u-boot-sm8250-samsung-r8q.img

$(INSTALLED_R8Q_UBOOT_TARGET): $(R8Q_UBOOT)
	$(hide) mkdir -p $(dir $@)
	$(hide) cp -f $< $@

$(INSTALLED_R8Q_HELPER_TARGET): $(DEVICE_PATH)/misc/r8q-install.sh
	$(hide) mkdir -p $(dir $@)
	$(hide) cp -f $< $@

ifneq ($(strip $(INTERNAL_OTA_PACKAGE_TARGET)),)
$(INTERNAL_OTA_PACKAGE_TARGET): $(HOST_OUT_EXECUTABLES)/fdtget
endif

endif
