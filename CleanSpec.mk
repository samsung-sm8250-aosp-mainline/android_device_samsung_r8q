# SPDX-License-Identifier: Apache-2.0

# The kernel build does not remove modules that are no longer in the config
$(call add-clean-step, rm -rf $(OUT_DIR)/target/product/r8q/vendor_dlkm)
$(call add-clean-step, rm -rf $(OUT_DIR)/target/product/r8q/obj/PACKAGING/vendor_dlkm_intermediates)
