#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

case "$1" in
    bt_addr)
        if [ -s /mnt/vendor/efs/bluetooth/bt_addr ]; then
            cat /mnt/vendor/efs/bluetooth/bt_addr > /mnt/vendor/bt_addr
            chmod 0444 /mnt/vendor/bt_addr
        fi
        ;;
    sim_slots)
        if grep -q 'multisim.config=dsds' /mnt/vendor/efs/factory.prop 2>/dev/null ||
           grep -q 'simslotcount=2' /mnt/vendor/efs/factory.prop 2>/dev/null; then
            setprop vendor.r8q.modem.simslotcount 2
        else
            setprop vendor.r8q.modem.simslotcount 1
        fi
        ;;
esac
