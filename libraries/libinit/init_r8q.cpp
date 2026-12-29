/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vendor_init.h"

#include <libinit_mainline_common.h>
#include <libinit_misc.h>
#include <libinit_utils.h>

#include <unistd.h>

void vendor_process_bootenv() {
    vendor_process_bootenv_mainline_common();
    enable_insecure_debugging();
}

void vendor_load_properties() {
    vendor_load_properties_mainline_common();

    // init.r8q.rc sets the serial number of the device, but not in recovery
    if (access("/system/bin/recovery", F_OK) == 0) {
        set_prop_from_file("ro.serialno", "/sys/devices/virtual/dmi/id/product_serial");
    }
}
