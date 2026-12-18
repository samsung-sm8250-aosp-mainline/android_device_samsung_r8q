#!/system/bin/sh
# SPDX-License-Identifier: Apache-2.0

set -eu
export PATH=/sbin:/system/bin:/system/xbin:${PATH:-}

check_partition() {
    node=$(readlink -f "/dev/block/by-name/$1")
    [ -b "$node" ]
    base=/sys/class/block/${node##*/}
    grep -qx "PARTNAME=$1" "$base/uevent"
    [ "$(cat "$base/ro")" = 0 ]
    [ "$(cat "$base/size")" -ge "$(($2 / 512))" ]
}

unmount_cache() {
    if grep -q ' /cache ' /proc/mounts; then
        umount /cache
    fi
}

check_unmounted() {
    dev=$(cat "$base/dev")
    if grep -q "^[0-9]* [0-9]* $dev " /proc/self/mountinfo; then
        echo "$node is still mounted" >&2
        exit 1
    fi
}

case "$1" in
    prepare)
        for tool in mke2fs mount umount dd sha256sum readlink grep cat mkdir; do
            command -v "$tool" >/dev/null
        done
        check_partition super 10292822016
        check_partition boot "$3"
        check_unmounted
        check_partition cache "$2"
        unmount_cache
        check_unmounted
        mkdir -p /cache
        mke2fs -F -t ext4 -b 4096 "$node"
        mount -t ext4 "$node" /cache
        mkdir -p /cache/recovery
        ;;
    unmount)
        check_partition cache 4096
        unmount_cache
        check_unmounted
        ;;
    ready)
        check_partition "$2" "$3"
        if [ "$2" = cache ]; then
            unmount_cache
        fi
        check_unmounted
        ;;
    verify)
        sum=$(dd if="/dev/block/by-name/$2" bs=4096 count="$3" | sha256sum)
        [ "${sum%% *}" = "$4" ]
        ;;
    *) exit 1 ;;
esac
