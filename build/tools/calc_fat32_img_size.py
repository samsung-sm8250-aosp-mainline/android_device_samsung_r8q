#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

import argparse
import math
import os


def calculate_fat32_image_size(file_paths, debug=False):
    total_data_size = 0
    num_files = 0
    num_dirs = 0

    for path in file_paths:
        if os.path.isfile(path):
            total_data_size += os.path.getsize(path)
            num_files += 1
        elif os.path.isdir(path):
            num_dirs += 1
            for root, dirs, files in os.walk(path):
                num_dirs += len(dirs)
                num_files += len(files)
                for file in files:
                    total_data_size += os.path.getsize(os.path.join(root, file))

    cluster_size = 32 * 1024
    num_data_clusters = math.ceil(total_data_size / cluster_size)
    directory_metadata_size = (num_files + num_dirs) * 32 + num_dirs * 64
    fat_metadata_size = num_data_clusters * 8
    file_name_metadata_size = num_files * 16

    total_size = total_data_size + directory_metadata_size + fat_metadata_size + file_name_metadata_size
    image_size = math.ceil(total_size / cluster_size) * cluster_size

    if debug:
        print(f"Total size: {total_size} bytes ({image_size / (1024 * 1024):.2f} MB)")

    return image_size / (1024 * 1024)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("paths", nargs="+")
    parser.add_argument("-d", "--debug", action="store_true")
    parser.add_argument("-l", "--label", type=str, default="")
    args = parser.parse_args()

    image_size_mib = calculate_fat32_image_size(args.paths, args.debug) + 8
    if args.label == "boot" and image_size_mib < 34:
        image_size_mib = 34

    print(f"{image_size_mib:.0f}")


if __name__ == "__main__":
    main()
