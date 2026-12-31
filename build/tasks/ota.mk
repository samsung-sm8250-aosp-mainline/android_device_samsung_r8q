# SPDX-License-Identifier: Apache-2.0

ifeq ($(USES_DEVICE_SAMSUNG_R8Q),true)

$(INSTALLED_R8Q_HELPER_TARGET): $(DEVICE_PATH)/misc/r8q-install.sh
	$(hide) mkdir -p $(dir $@)
	$(hide) cp -f $< $@

# The OTA tools need the size of the cache partition, but the build only tells
# them when it also builds an image of it. The installer formats it instead.
PROP_DICTIONARY_IMAGES += cache

endif
