# SPDX-License-Identifier: Apache-2.0

ifeq ($(USES_DEVICE_SAMSUNG_R8Q),true)

$(INSTALLED_R8Q_HELPER_TARGET): $(DEVICE_PATH)/misc/r8q-install.sh
	$(hide) mkdir -p $(dir $@)
	$(hide) cp -f $< $@

endif
