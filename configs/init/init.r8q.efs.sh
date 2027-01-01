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
    speaker_cal)
        efs=/mnt/vendor/sec_efs/cirrus
        # <file> <value without a calibration>
        cal() {
            value=
            read -r value < "$efs/$1"
            [ "${value:-0}" -gt 0 ] || value=$2
            echo "$value"
        }
        # <amplifier> <suffix of its files>
        apply() {
            node=/sys/devices/platform/soc@0/ac0000.geniqup/a8c000.i2c/i2c-11/$1/calibration
            cal rdc_cal$2 8580 > $node/r0
            cal temp_cal 23 > $node/ambient
            cal vsc_cal$2 0 > $node/vsc
            cal isc_cal$2 0 > $node/isc
        }
        apply 11-0041 ""
        apply 11-0040 _r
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
    model)
        # The kernel cuts /proc/cmdline off before the model
        case " $(tr '\0' ' ' < /sys/firmware/devicetree/base/chosen/bootargs) " in
            *" androidboot.em.model=SM-G780G "*) nr=0 ;;
            *) nr=1 ;;
        esac
        setprop vendor.r8q.modem.nr "$nr"
        ;;
esac
