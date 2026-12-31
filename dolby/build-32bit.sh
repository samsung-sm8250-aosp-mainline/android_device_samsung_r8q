#!/bin/bash
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
# The ROM is 64-bit only, so its build can not make the 32-bit service. This
# makes it with the NDK, for vendor/samsung/r8q-firmware/dolby.
#
# usage: build-32bit.sh <NDK> <Android source> <r8q-firmware>/dolby

set -eu

cc=$1/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi30-clang
android=$2
out=$3
here=$(dirname "$(readlink -f "$0")")
flags=(-O2 -Wall -Wextra -Werror -s)

for name in libcgrouprc liblog libvndksupport; do
    "$cc" "${flags[@]}" -shared -fPIC -Wl,-soname,$name.so \
        -o "$out/lib/$name.so" "$here/runtime/$name.c"
done

# The linker of Android does not pass the search path of the program on to its
# libraries, so the program itself has to name all of them.
libraries=()
for file in "$out"/lib/lib*.so; do
    case $(basename "$file") in
        libc.so | libdl.so | libm.so) ;;
        *) libraries+=("$file") ;;
    esac
done
"$cc" "${flags[@]}" -fPIE -pie -rdynamic \
    -I"$android/hardware/libhardware/include" \
    -I"$android/system/core/libcutils/include" \
    -I"$android/system/core/libsystem/include" \
    -I"$android/system/media/audio/include" \
    -Wl,--dynamic-linker=/vendor/bin/dolby/linker \
    -Wl,-rpath,/vendor/lib/dolby \
    -Wl,--no-as-needed,--allow-shlib-undefined \
    -o "$out/bin/dolbyd" "$here/bridge/service.c" "${libraries[@]}" -lm -ldl
