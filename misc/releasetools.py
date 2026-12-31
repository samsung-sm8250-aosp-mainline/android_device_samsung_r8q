# SPDX-License-Identifier: Apache-2.0

import hashlib
import struct
from pathlib import Path

PAGE_SIZE = 4096
HELPER = "/tmp/r8q-install.sh"


def ReadHelper(info):
    if "RADIO/r8q-install.sh" in info.input_zip.namelist():
        return info.input_zip.read("RADIO/r8q-install.sh")
    local_helper = Path(__file__).with_name("r8q-install.sh")
    if local_helper.is_file():
        return local_helper.read_bytes()
    return Path("device/samsung/r8q/misc/r8q-install.sh").read_bytes()


def CheckBoot(data):
    if (data[:8] != b"ANDROID!" or
            struct.unpack_from("<II", data, 36) != (PAGE_SIZE, 2)):
        raise ValueError("Expected an Android v2 boot image with 4096-byte pages")
    if struct.unpack_from("<I", data, 1648)[0] == 0:
        raise ValueError("Missing device tree in the boot image")
    if any(data[608:1632]):
        raise ValueError("The bootloader ignores everything after 512 "
                         "characters of the kernel command line")


def CheckDtbo(data):
    if data[:4] != b"\xd7\xb7\xab\x1e" or len(data) % PAGE_SIZE:
        raise ValueError("Invalid dtbo image")


def Run(info, args):
    command = '"{}", {}'.format(HELPER, args)
    info.script.AppendExtra(
        'assert(ifelse(run_program("/system/bin/sh", "-c", "exit 0") == "0", '
        'run_program("/system/bin/sh", %s), run_program("/sbin/sh", %s)) == "0");'
        % (command, command))


def Verify(info, partition, data):
    # The images are padded to whole pages
    if len(data) % PAGE_SIZE:
        raise ValueError("Invalid %s image size" % partition)
    Run(info, '"verify", "%s", "%d", "%s"' %
        (partition, len(data) // PAGE_SIZE, hashlib.sha256(data).hexdigest()))


def FullOTA_Assertions(info):
    import common

    dtbo = info.input_zip.read("IMAGES/dtbo.img")
    CheckDtbo(dtbo)

    common.ZipWriteStr(info.output_zip, "r8q-install.sh", ReadHelper(info))
    common.ZipWriteStr(info.output_zip, "dtbo.img", dtbo)
    info.script.AppendExtra('assert(package_extract_file("r8q-install.sh", "%s"));' % HELPER)
    info.script.Print("r8q: checking partitions before formatting cache as ext4...")
    Run(info, '"prepare", "%d", "%d"' %
        (int(info.info_dict["boot_size"]), len(dtbo)))


def FullOTA_PostValidate(info):
    # Write it before the boot image. The previous boot image works with this
    # overlay, but the new one does not work with that of the stock firmware.
    dtbo = info.output_zip.read("dtbo.img")
    info.script.Print("r8q: installing dtbo.img...")
    Run(info, '"ready", "dtbo", "%d"' % len(dtbo))
    info.script.AppendExtra(
        'assert(package_extract_file("dtbo.img", "/dev/block/by-name/dtbo"));')
    Verify(info, "dtbo", dtbo)


def FullOTA_InstallEnd(info):
    boot = info.output_zip.read("boot.img")
    CheckBoot(boot)
    Verify(info, "boot", boot)
    Run(info, '"unmount"')


def IncrementalOTA_Assertions(info):
    raise ValueError("OrangeFox installation requires a full r8q OTA")
