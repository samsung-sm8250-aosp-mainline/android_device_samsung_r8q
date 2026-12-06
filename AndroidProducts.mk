#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

PRODUCT_MAKEFILES := \
    $(LOCAL_DIR)/aosp_r8q_mainline.mk \
    $(LOCAL_DIR)/lineage_r8q_mainline.mk

$(foreach build_type, user userdebug eng, \
    $(eval COMMON_LUNCH_CHOICES += aosp_r8q_mainline-$(build_type)) \
    $(eval COMMON_LUNCH_CHOICES += lineage_r8q_mainline-$(build_type)))
