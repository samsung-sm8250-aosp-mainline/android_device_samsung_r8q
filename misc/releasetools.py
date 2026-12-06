# Copyright (C) 2009 The Android Open Source Project
# Copyright (c) 2011, The Linux Foundation. All rights reserved.
# Copyright (C) 2017-2018 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0

import common


def FullOTA_InstallEnd(info):
    OTA_InstallEnd(info)


def IncrementalOTA_InstallEnd(info):
    OTA_InstallEnd(info)


def AddImage(info, basename, dest, images_dir="IMAGES"):
    path = images_dir + "/" + basename
    if path not in info.input_zip.namelist():
        return

    data = info.input_zip.read(path)
    common.ZipWriteStr(info.output_zip, basename, data)
    info.script.Print("Patching {} image unconditionally...".format(dest.split("/")[-1]))
    info.script.AppendExtra('package_extract_file("%s", "%s");' % (basename, dest))


def OTA_InstallEnd(info):
    AddImage(info, "cache.img", "/dev/block/by-name/cache", images_dir="RADIO")
