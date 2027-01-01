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
    if data[:8] != b"ANDROID!" or struct.unpack_from("<I", data, 40)[0] != 3:
        raise ValueError("Expected an Android v3 boot image")


def CheckVendorBoot(data):
    if data[:8] != b"VNDRBOOT" or struct.unpack_from("<II", data, 8) != (3, PAGE_SIZE):
        raise ValueError("Expected an Android v3 vendor_boot image with 4096-byte pages")
    if struct.unpack_from("<I", data, 2100)[0] == 0:
        raise ValueError("Missing device tree in the vendor_boot image")


def CheckDtbo(data):
    if data[:4] != b"\xd7\xb7\xab\x1e" or len(data) % PAGE_SIZE:
        raise ValueError("Invalid dtbo image")


def Command(args):
    command = '"{}", {}'.format(HELPER, args)
    return ('ifelse(run_program("/system/bin/sh", "-c", "exit 0") == "0", '
            'run_program("/system/bin/sh", %s), run_program("/sbin/sh", %s)) == "0"'
            % (command, command))


def Run(info, args):
    info.script.AppendExtra('assert(%s);' % Command(args))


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
    vendor_boot = info.input_zip.read("IMAGES/vendor_boot.img")
    CheckVendorBoot(vendor_boot)

    common.ZipWriteStr(info.output_zip, "r8q-install.sh", ReadHelper(info))
    common.ZipWriteStr(info.output_zip, "dtbo.img", dtbo)
    common.ZipWriteStr(info.output_zip, "vendor_boot.img", vendor_boot)
    info.script.AppendExtra('assert(package_extract_file("r8q-install.sh", "%s"));' % HELPER)
    info.script.AppendExtra(
        '%s || abort("Verification is enabled in vbmeta, so this ROM would not start. '
        'Nothing was changed. Flash a vbmeta image with disabled verification first.");' %
        Command('"check_vbmeta"'))
    info.script.Print("r8q: checking partitions before formatting cache as ext4...")
    Run(info, '"prepare", "%d", "%d", "%d"' %
        (int(info.info_dict["boot_size"]), len(dtbo), len(vendor_boot)))
    info.script.Print("r8q: checking the vendor_boot partition...")
    info.script.AppendExtra(
        '%s || abort("Could not create the vendor_boot partition. '
        'The installed system was not changed.");' %
        Command('"vendor_boot", "%d"' % len(vendor_boot)))


def FullOTA_PostValidate(info):
    # Write it before the boot image. The previous boot image works with this
    # overlay, but the new one does not work with that of the stock firmware.
    dtbo = info.output_zip.read("dtbo.img")
    info.script.Print("r8q: installing dtbo.img...")
    Run(info, '"ready", "dtbo", "%d"' % len(dtbo))
    info.script.AppendExtra(
        'assert(package_extract_file("dtbo.img", "/dev/block/by-name/dtbo"));')
    Verify(info, "dtbo", dtbo)
    # A boot image with header version 2 ignores this partition, so the previous
    # one still starts if the installation stops here.
    vendor_boot = info.output_zip.read("vendor_boot.img")
    info.script.Print("r8q: installing vendor_boot.img...")
    Run(info, '"ready", "vendor_boot", "%d"' % len(vendor_boot))
    info.script.AppendExtra(
        'assert(package_extract_file("vendor_boot.img", "/dev/block/by-name/vendor_boot"));')
    Verify(info, "vendor_boot", vendor_boot)


def FullOTA_InstallEnd(info):
    boot = info.output_zip.read("boot.img")
    CheckBoot(boot)
    Verify(info, "boot", boot)
    Run(info, '"unmount"')


def IncrementalOTA_Assertions(info):
    raise ValueError("OrangeFox installation requires a full r8q OTA")
