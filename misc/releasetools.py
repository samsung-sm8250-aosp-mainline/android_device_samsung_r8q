# SPDX-License-Identifier: Apache-2.0

import hashlib
import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

PAGE_SIZE = 4096
HELPER = "/tmp/r8q-install.sh"
def DefaultUBoot():
    local_uboot = Path(__file__).resolve().parent.parent / "prebuilts" / "u-boot-sm8250-samsung-r8q.img"
    if local_uboot.is_file():
        return local_uboot
    return Path("device/samsung/r8q/prebuilts/u-boot-sm8250-samsung-r8q.img")


def ReadHelper(info):
    if "RADIO/r8q-install.sh" in info.input_zip.namelist():
        return info.input_zip.read("RADIO/r8q-install.sh")
    local_helper = Path(__file__).with_name("r8q-install.sh")
    if local_helper.is_file():
        return local_helper.read_bytes()
    return Path("device/samsung/r8q/misc/r8q-install.sh").read_bytes()


def FindFdtget(common_module):
    search_path = getattr(getattr(common_module, "OPTIONS", None), "search_path", None)
    if search_path:
        candidate = Path(search_path) / "bin" / "fdtget"
        if os.access(candidate, os.X_OK):
            return str(candidate)
    host_out = os.environ.get("ANDROID_HOST_OUT")
    if host_out:
        candidate = Path(host_out) / "bin" / "fdtget"
        if os.access(candidate, os.X_OK):
            return str(candidate)
    return shutil.which("fdtget") or "fdtget"


def CheckDeviceTree(kernel, fdtget):
    offset = 0
    found = False
    while True:
        start = kernel.find(b"\xd0\x0d\xfe\xed", offset)
        if start < 0:
            break
        offset = start + 4
        size = int.from_bytes(kernel[offset:offset + 4], "big")
        if size < 40 or start + size > len(kernel):
            continue
        with tempfile.NamedTemporaryFile(suffix=".dtb") as dtb:
            dtb.write(kernel[start:start + size])
            dtb.flush()
            result = subprocess.run(
                [fdtget, "-t", "s", dtb.name, "/", "compatible"],
                stdout=subprocess.PIPE, check=True)
        compatible = result.stdout.split()
        if compatible[:1] != [b"samsung,r8q"] or b"qcom,sm8250" not in compatible:
            raise ValueError("U-Boot contains a device tree for another board")
        found = True
        offset = start + size
    if not found:
        raise ValueError("Missing r8q device tree in U-Boot")


def ReadUBoot(info, boot_size, fdtget):
    env_path = os.environ.get("R8Q_UBOOT")
    if env_path:
        with open(env_path, "rb") as image:
            data = image.read(boot_size + 1)
    elif "RADIO/u-boot.img" in info.input_zip.namelist():
        data = info.input_zip.read("RADIO/u-boot.img")
    else:
        with open(DefaultUBoot(), "rb") as image:
            data = image.read(boot_size + 1)

    if len(data) > boot_size or len(data) < PAGE_SIZE or len(data) % PAGE_SIZE:
        raise ValueError("Invalid U-Boot image size for the boot partition")
    if (data[:8] != b"ANDROID!" or struct.unpack_from("<II", data, 36) != (PAGE_SIZE, 2)
            or struct.unpack_from("<I", data, 1644)[0] != 1660):
        raise ValueError("Expected an Android v2 boot image with 4096-byte pages")

    digest = hashlib.sha1()
    offset = PAGE_SIZE
    for field in (8, 16, 24, 1632, 1648):
        size = struct.unpack_from("<I", data, field)[0]
        if offset + size > len(data):
            raise ValueError("Truncated Android boot image")
        digest.update(data[offset:offset + size])
        digest.update(data[field:field + 4])
        offset += (size + PAGE_SIZE - 1) // PAGE_SIZE * PAGE_SIZE
    if offset != len(data) or digest.digest() != data[576:596]:
        raise ValueError("Invalid Android boot image layout or checksum")

    kernel_size = struct.unpack_from("<I", data, 8)[0]
    kernel = data[PAGE_SIZE:PAGE_SIZE + kernel_size]
    if kernel[56:60] != b"ARMd" or b"U-Boot 20" not in kernel:
        raise ValueError("Expected an arm64 U-Boot payload")
    CheckDeviceTree(kernel, fdtget)
    return data


def Run(info, args):
    command = '"{}", {}'.format(HELPER, args)
    info.script.AppendExtra(
        'assert(ifelse(run_program("/system/bin/sh", "-c", "exit 0") == "0", '
        'run_program("/system/bin/sh", %s), run_program("/sbin/sh", %s)) == "0");'
        % (command, command))


def FullOTA_Assertions(info):
    import common

    if info.info_dict["fstab"]["/boot"].device != "/dev/null":
        raise ValueError("Expected the r8q ESP boot layout")
    uboot = ReadUBoot(info, int(info.info_dict["boot_size"]), FindFdtget(common))

    esp = info.input_zip.read("RADIO/cache.img")
    if (esp[71:82].rstrip() != b"R8QESP" or esp[82:90] != b"FAT32   " or
            len(esp) % 4096 or len(esp) > 629145600):
        raise ValueError("Invalid r8q ESP image")

    helper = ReadHelper(info)
    common.ZipWriteStr(info.output_zip, "r8q-install.sh", helper)
    common.ZipWriteStr(info.output_zip, "u-boot.img", uboot)
    common.ZipWriteStr(info.output_zip, "cache.img", esp)
    info.script.AppendExtra('assert(package_extract_file("r8q-install.sh", "%s"));' % HELPER)
    info.script.Print("r8q: checking partitions before formatting cache as ext4...")
    Run(info, '"prepare", "%d", "%d"' % (len(esp), len(uboot)))


def FullOTA_InstallEnd(info):
    Run(info, '"unmount"')
    for image, partition in (("u-boot.img", "boot"), ("cache.img", "cache")):
        data = info.output_zip.read(image)
        info.script.Print("r8q: installing %s..." % image)
        Run(info, '"ready", "%s", "%d"' % (partition, len(data)))
        info.script.AppendExtra(
            'assert(package_extract_file("%s", "/dev/block/by-name/%s"));' %
            (image, partition))
        Run(info, '"verify", "%s", "%d", "%s"' %
            (partition, len(data) // 4096, hashlib.sha256(data).hexdigest()))


def IncrementalOTA_Assertions(info):
    raise ValueError("OrangeFox installation requires a full r8q OTA")
