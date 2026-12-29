#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

case "$1" in
    bt_addr)
        if [ -s /mnt/vendor/efs/bluetooth/bt_addr ]; then
            cat /mnt/vendor/efs/bluetooth/bt_addr > /mnt/vendor/bt_addr
        else
            # A random static address that only this device has
            printf 'c0:00:%08x' "$(cat /sys/devices/soc0/serial_number)" |
                    sed 's/\(..\)\(..\)\(..\)\(..\)$/\1:\2:\3:\4/' > /mnt/vendor/bt_addr
        fi
        chmod 0444 /mnt/vendor/bt_addr
        ;;
    serialno)
        # The bootloader keeps the serial number of the device in its parameters,
        # 1 MiB before the end of a 10 MiB partition.
        serialno=$(dd if=/dev/block/by-name/param bs=4096 skip=2304 count=1 2>/dev/null |
                grep -ao 'SEC_SN=[0-9A-Z]*')
        serialno=${serialno#SEC_SN=}
        # Otherwise use that of the SoC, which is unique, too
        [ -n "$serialno" ] || serialno=$(cat /sys/devices/soc0/serial_number)
        setprop vendor.r8q.serialno "$serialno"
        ;;
    sim_slots)
        factory=/mnt/vendor/r8q-sim/factory.prop
        key='^[[:space:]]*([[:alnum:]_-]+\.)*'
        end='[[:space:]]*(#.*)?$'
        slots=1
        if grep -Eq "${key}simslotcount[[:space:]]*=[[:space:]]*2${end}" "$factory" 2>/dev/null; then
            slots=2
        elif grep -Eq "${key}simslotcount[[:space:]]*=[[:space:]]*1${end}" "$factory" 2>/dev/null; then
            slots=1
        elif grep -Eq "${key}multisim\.config[[:space:]]*=[[:space:]]*dsds${end}" "$factory" 2>/dev/null; then
            slots=2
        elif [ "$2" = dsds ] && ! grep -Eq "${key}multisim\.config[[:space:]]*=[[:space:]]*ssss${end}" "$factory" 2>/dev/null; then
            slots=2
        fi
        setprop vendor.r8q.modem.simslotcount "$slots"
        ;;
esac
