#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

import struct
import sys

MAGIC = b"#BOOTCONFIG\n"


def main():
    output, bootconfig, *ramdisks = sys.argv[1:]
    data = bytearray()
    for path in ramdisks:
        with open(path, "rb") as f:
            data += f.read()
    with open(bootconfig, "rb") as f:
        params = f.read() + b"\0"
    end = len(data) + len(params) + 8 + len(MAGIC)
    params += b"\0" * (-end % 4)
    data += params
    data += struct.pack("<II", len(params), sum(params) & 0xFFFFFFFF)
    data += MAGIC
    with open(output, "wb") as f:
        f.write(data)


if __name__ == "__main__":
    main()
