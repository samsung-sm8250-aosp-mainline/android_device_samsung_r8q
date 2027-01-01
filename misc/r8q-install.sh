#!/system/bin/sh
# SPDX-License-Identifier: Apache-2.0

set -eu
export PATH=/sbin:/system/bin:/system/xbin:${PATH:-}

# The shell ignores "set -e" in functions that are part of a condition, so return
# the errors here and below.
check_partition() {
    node=$(readlink -f "/dev/block/by-name/$1")
    [ -b "$node" ] || return 1
    base=/sys/class/block/${node##*/}
    # The kernel keeps the old name until the next start
    grep -qx "PARTNAME=$1" "$base/uevent" ||
        { [ "$1" = vendor_boot ] && grep -qx PARTNAME=logdump "$base/uevent"; } ||
        return 1
    [ "$(cat "$base/ro")" = 0 ] && [ "$(cat "$base/size")" -ge "$(($2 / 512))" ]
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

# The bootloader only starts boot images with header version 3 on phones with a
# partition named vendor_boot. Rename the unused logdump partition for that. Both
# copies of the partition table of sda change, but no partition moves.
DISK=/dev/block/sda
BLOCK=4096
WORK=/tmp/r8q-gpt

# FILE OFFSET: print the little-endian number of 32 bits
number() {
    dd if="$1" bs=1 skip="$2" count=4 2>/dev/null | od -An -tu4 | tr -d ' '
}

# FILE OFFSET: replace the bytes there with those from stdin
patch() {
    dd of="$1" bs=1 seek="$2" conv=notrunc 2>/dev/null
}

# LENGTH < DATA: write the CRC32 in the byte order of the table. It is the same
# one that gzip puts at the end of a file.
crc() {
    head -c "$1" | gzip -c | tail -c 8 | head -c 4
}

# NAME COPY: the CRC32 of the header, which counts its own field as zero
header_crc() {
    cp "$1" "$WORK/sum" && head -c 4 /dev/zero | patch "$WORK/sum" 16 &&
        crc "$(number "$1" 12)" < "$WORK/sum"
}

# COPY LBA: read a copy of the partition table and check it
read_table() {
    t="$WORK/$1"
    dd if="$DISK" of="$t.header" bs=$BLOCK skip="$2" count=1 2>/dev/null || return 1
    [ "$(head -c 8 "$t.header")" = "EFI PART" ] || return 1
    [ "$(number "$t.header" 24)" = "$2" ] && [ "$(number "$t.header" 28)" = 0 ] || return 1
    [ "$(number "$t.header" 12)" = 92 ] && [ "$(number "$t.header" 84)" = 128 ] || return 1
    entries=$(number "$t.header" 80)
    [ "$entries" -ge "$index" ] && [ "$entries" -le 128 ] || return 1
    dd if="$DISK" of="$t.entries" bs=$BLOCK skip="$(number "$t.header" 72)" \
        count=$(((entries * 128 + BLOCK - 1) / BLOCK)) 2>/dev/null || return 1
    header_crc "$t.header" > "$WORK/crc" || return 1
    dd if="$t.header" bs=1 skip=16 count=4 2>/dev/null | cmp -s - "$WORK/crc" || return 1
    crc $((entries * 128)) < "$t.entries" > "$WORK/crc" || return 1
    dd if="$t.header" bs=1 skip=88 count=4 2>/dev/null | cmp -s - "$WORK/crc" || return 1

    # Only accept the name from before or after the change
    dd if="$t.entries" bs=1 skip=$((index * 128 - 72)) count=72 2>/dev/null |
        tr -d '\000' > "$WORK/name"
    case "$(cat "$WORK/name")" in
        logdump|vendor_boot) ;;
        *) return 1 ;;
    esac
}

# COPY: make the table with the new name
rename_table() {
    t="$WORK/$1"
    cp "$t.header" "$t.header.new" && cp "$t.entries" "$t.entries.new" || return 1
    head -c 72 /dev/zero | patch "$t.entries.new" $((index * 128 - 72)) || return 1
    printf 'v\000e\000n\000d\000o\000r\000_\000b\000o\000o\000t\000' |
        patch "$t.entries.new" $((index * 128 - 72)) || return 1
    crc $(($(number "$t.header" 80) * 128)) < "$t.entries.new" |
        patch "$t.header.new" 88 || return 1
    header_crc "$t.header.new" > "$WORK/crc" && patch "$t.header.new" 16 < "$WORK/crc"
}

# FILE LBA: write whole blocks and compare them with the disk
write_blocks() {
    dd if="$1" of="$DISK" bs=$BLOCK seek="$2" conv=notrunc,fsync 2>/dev/null
    sync
    echo 3 > /proc/sys/vm/drop_caches
    dd if="$DISK" bs=$BLOCK skip="$2" count=$(($(stat -c %s "$1") / BLOCK)) 2>/dev/null |
        cmp -s - "$1"
}

# COPY [.new]
write_table() {
    write_blocks "$WORK/$1.entries$2" "$(number "$WORK/$1.header" 72)" &&
        write_blocks "$WORK/$1.header$2" "$(number "$WORK/$1.header" 24)"
}

# SIZE
create_vendor_boot() {
    check_partition logdump "$1" || return 1
    check_unmounted
    index=$(cat "$base/partition")
    [ "$node" = "$DISK$index" ] || return 1
    rm -rf "$WORK"
    mkdir -p "$WORK" || return 1
    read_table main 1 || return 1
    read_table backup "$(number "$WORK/main.header" 32)" || return 1
    [ "$(number "$WORK/backup.header" 32)" = 1 ] || return 1
    rename_table main && rename_table backup || return 1
    cmp -s "$WORK/main.entries.new" "$WORK/backup.entries.new" || return 1

    # Keep the old table, and the old contents if there are any
    mkdir -p /cache/recovery/r8q-logdump || return 1
    cp "$WORK"/*.header "$WORK"/*.entries /cache/recovery/r8q-logdump/ || return 1
    if [ "$(tr -d '\000' < "$node" | head -c 1 | wc -c)" != 0 ]; then
        gzip -c "$node" > /cache/recovery/r8q-logdump/logdump.img.gz || return 1
    fi
    sync

    # The backup copy first, so that one valid copy exists at any time
    if ! { write_table backup .new && write_table main .new; }; then
        write_table backup ""
        write_table main ""
        return 1
    fi
    ln -sf "$node" /dev/block/by-name/vendor_boot
}

case "$1" in
    check_vbmeta)
        # Without this flag the bootloader only loads the partitions that vbmeta
        # lists, and vendor_boot is not one of them.
        check_partition vbmeta 65536
        [ "$(head -c 4 "$node")" = AVB0 ]
        flags=$(dd if="$node" bs=1 skip=123 count=1 2>/dev/null | od -An -tu1 | tr -d ' ')
        [ $((flags & 2)) != 0 ]
        ;;
    vendor_boot)
        if [ ! -e /dev/block/by-name/vendor_boot ]; then
            create_vendor_boot "$2" || exit 1
        fi
        check_partition vendor_boot "$2"
        check_unmounted
        ;;
    prepare)
        for tool in mke2fs mount umount dd sha256sum readlink grep cat mkdir \
            cmp cp gzip head ln od rm stat sync tail tr wc; do
            command -v "$tool" >/dev/null
        done
        check_partition super 10292822016
        check_partition boot "$2"
        check_unmounted
        check_partition dtbo "$3"
        check_unmounted
        if [ -e /dev/block/by-name/vendor_boot ]; then
            check_partition vendor_boot "$4"
        else
            check_partition logdump "$4"
        fi
        check_unmounted
        check_partition cache 4096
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
        check_unmounted
        ;;
    verify)
        sum=$(dd if="/dev/block/by-name/$2" bs=4096 count="$3" | sha256sum)
        [ "${sum%% *}" = "$4" ]
        ;;
    *) exit 1 ;;
esac
