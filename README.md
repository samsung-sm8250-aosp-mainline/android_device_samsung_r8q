# Android device tree for Samsung Galaxy S20 FE (Snapdragon) running mainline kernel

This tree covers the Galaxy S20 FE models with a Snapdragon 865 (`r8q`). The Exynos model (`r8s`) is not supported.

Last updated: 30/12/2026 | Kernel: `7.4.0`

## Status

| Feature | Works | Notes |
|---------|-------|-------|
| Boot | yes | SELinux is enforcing |
| Display | yes | 60 Hz and 120 Hz |
| Touch | yes | |
| GPU | yes | Freedreno and Turnip |
| Audio | yes | |
| Video decoding | yes | H.264, HEVC and VP9 |
| Video encoding | yes | H.264 |
| Main camera | yes | HDR photos, video up to 4K at 120 fps |
| Ultrawide camera | yes | Video up to 4K at 30 fps |
| Telephoto camera | yes | Video up to 4K at 30 fps |
| Front camera | yes | Video up to 6K at 30 fps |
| Flashlight | yes | |
| Wi-Fi / Hotspot / Bluetooth | yes | |
| NFC | yes | NXP and Samsung controllers |
| Modem | yes | |
| GNSS | yes | |
| Fingerprint | partial | See known issues |
| Accelerometer, gyroscope, magnetometer, light | yes | |
| Proximity | yes | Detected by the touchscreen |
| USB / ADB | yes | |
| DisplayPort over USB-C | untested | |
| Charging | yes | Bypass charging is supported |
| Wireless charging | untested | |
| SD card | yes | |
| Suspend | yes | |

## Before flashing the Android build

1. Unlock the bootloader. This erases all data.
2. Back up the `efs` and `sec_efs` partitions. They hold the IMEI and calibration data of your device.
3. Install a custom recovery, such as OrangeFox, to the `recovery` partition.

## Additional repositories required to build

They are all in the [local manifest](https://github.com/samsung-sm8250-aosp-mainline/local_manifests). The ones for this device are:

| Path | Source |
|------|--------|
| device/mainline/qcom-common | https://github.com/samsung-sm8250-aosp-mainline/android_device_mainline_qcom-common (branch: `lineage-24.0`) |
| hardware/mainline/samsung-common | https://github.com/samsung-sm8250-aosp-mainline/android_hardware_mainline_samsung-common (branch: `lineage-24.0`) |
| kernel/mainline/sm8250 | https://github.com/doubledashdot/kernel_qcom_sm8250 (branch: `vanadium/mainline`) |
| vendor/samsung/r8q-firmware | https://github.com/samsung-sm8250-aosp-mainline/android_vendor_samsung_r8q-firmware (branch: `lineage-24.0`) |

## Android platform patches

The local manifest replaces these LineageOS repositories with [forks](https://github.com/samsung-sm8250-aosp-mainline) that include the patches.

| Path | Purpose |
|------|---------|
| external/v4l2_codec2 | Fixes video decoding and encoding, adds H.264 beyond 4K |
| frameworks/base | Fixes the lock screen coming back after unlocking |
| frameworks/native | Fixes the EGL shader cache |
| hardware/interfaces | Fixes Bluetooth recovery and wake alarms |
| packages/apps/Aperture | Adds HDR photos, open gate and 6K video |
| packages/modules/Connectivity | Fixes booting on v7.2+ kernels |
| packages/modules/ImsMedia | Buffers the call audio |
| packages/modules/ImsStack | Respects the VoLTE override of the carrier config |
| packages/services/Telecomm | Fixes the audio focus of the ringtone |
| system/core | Fixes switching USB functions |

## Kernel

The branch above already includes the patches it needs from `device/mainline/common/docs/KERNEL_PATCHES.md`.

It also includes KernelSU ([@sKernelSU](https://t.me/sKernelSU) v3.3.2+19).

## Build

    repo init -u https://github.com/LineageOS/android.git -b lineage-24.0 --git-lfs
    git clone https://github.com/samsung-sm8250-aosp-mainline/local_manifests.git -b lineage-24.0 .repo/local_manifests
    repo sync -c
    source build/envsetup.sh
    breakfast r8q
    mka bacon

## Install

1. Flash `lineage-24.0-*-UNOFFICIAL-r8q.zip` in the custom recovery. It installs the kernel to the `boot` partition and an empty overlay to the `dtbo` partition, and formats the `cache` partition.
2. Format data if you are coming from another ROM.
3. Reboot.

The build does not replace your custom recovery. To use the recovery of the build, flash its `recovery.img` to the `recovery` partition.

To go back to a ROM with a downstream kernel, restore the `dtbo` partition of the stock firmware too.

## How it boots

The Samsung bootloader starts the kernel directly, without U-Boot or GRUB. It sets these limits:

- There is no `vendor_boot` partition, so the images use the boot image header version 2. The first stage modules are in the ramdisk.
- It only passes on the first 512 characters of the kernel command line. Module parameters are in `configs/modprobe/modules.options` instead.
- It requires a matching overlay in the `dtbo` partition, and a device tree with symbols to apply it to. `prebuilts/dtbo.img` holds an empty overlay for all board revisions. Its source is `misc/dtbo/r8q-empty.dtso`.
- It passes on a KASLR seed of zeros, so KASLR is off.

To build `prebuilts/dtbo.img`:

    dtc -@ -I dts -O dtb -o r8q-empty.dtbo misc/dtbo/r8q-empty.dtso
    mkdtboimg create prebuilts/dtbo.img --page_size=4096 r8q-empty.dtbo
    truncate -s 4096 prebuilts/dtbo.img

## Known issues

- The fingerprint service may crash in a Samsung library.
