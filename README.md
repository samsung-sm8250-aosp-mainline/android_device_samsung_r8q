# Android device tree for Samsung Galaxy S20 FE (Snapdragon) running mainline kernel

This tree covers the Galaxy S20 FE models with a Snapdragon 865 (`r8q`). The Exynos model (`r8s`) is not supported.

Last updated: 29/12/2026 | Kernel: `7.4.0`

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
| Proximity | no | |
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

1. Flash `lineage-24.0-*-UNOFFICIAL-r8q.zip` in the custom recovery. It installs U-Boot to the `boot` partition, and formats the `cache` partition to store GRUB, the kernel and the ramdisks.
2. Format data if you are coming from another ROM.
3. Reboot. The GRUB menu can also start the recovery of the build.

## Known issues

- The fingerprint service may crash in a Samsung library.
- The proximity sensor is not available.
