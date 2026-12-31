#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

ifeq ($(USES_DEVICE_SAMSUNG_R8Q),true)

INSTALLED_R8Q_HELPER_TARGET := $(PRODUCT_OUT)/r8q-install.sh
INSTALLED_RADIOIMAGE_TARGET += $(INSTALLED_R8Q_HELPER_TARGET)

endif
