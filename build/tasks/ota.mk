# SPDX-License-Identifier: Apache-2.0

ifeq ($(USES_DEVICE_SAMSUNG_R8Q),true)

$(INSTALLED_R8Q_HELPER_TARGET): $(DEVICE_PATH)/misc/r8q-install.sh
	$(hide) mkdir -p $(dir $@)
	$(hide) cp -f $< $@

# The OTA tools need the size of the cache partition, but the build only tells
# them when it also builds an image of it. The installer formats it instead.
PROP_DICTIONARY_IMAGES += cache

# The build puts a full copy of the recovery image in the vendor partition to
# install it from there, but this device keeps its custom recovery. The OTA tools
# only check that one of the files exists, so give them an empty patch.
MAKE_RECOVERY_PATCH := sh -c ': > "$$0/VENDOR/recovery-from-boot.p"'

endif
