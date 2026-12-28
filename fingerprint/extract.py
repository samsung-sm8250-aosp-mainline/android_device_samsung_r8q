#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

import argparse
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = HERE.parents[3]
PATCHELF = TOP / "prebuilts/extract-tools/linux-x86/bin/patchelf-0_18"
SYSTEM = {"libc", "libdl", "libm"}
PLATFORM = SYSTEM | {"liblog", "libutils", "libcutils", "libbinder", "libcrypto", "libcrypto-v33", "libc++", "libxml2"}
LISTENERS = {"librpmb", "libssd", "libdrmtime", "libspl", "libqisl"}


def output(*args):
    return subprocess.check_output(args, text=True)


def needed(path):
    return {name.removesuffix(".so") for name in output(PATCHELF, "--print-needed", path).splitlines()}


def copy_binary(src, dest):
    path = dest / src.name
    shutil.copyfile(src, path)
    with path.open("rb") as lib:
        header = lib.read(20)
    if header[:6] != b"\x7fELF\x02\x01" or header[18:20] != b"\xb7\x00":
        raise ValueError(f"Expected an arm64 ELF: {src}")
    if src.name == "libbauthserver.so":
        code = (HERE / "LegacyHAL.cpp").read_text()
        required = set(re.findall(r'dlsym\(handle, "(\w+)"', code))
        exports = output("nm", "-D", "--defined-only", path)
        missing = required.difference(exports.split())
        if not required or missing:
            raise ValueError(f"Invalid Samsung entry points: {sorted(missing)}")
    if "libion" in needed(path):
        if src.name != "libQSEEComAPI.so":
            raise ValueError(f"Unexpected ION client: {src}")
        ion = set(re.findall(r"\bion_\w+", output("nm", "-D", "-u", path)))
        if ion != {"ion_open", "ion_close", "ion_alloc_fd"}:
            raise ValueError(f"Unsupported ION interface: {sorted(ion)}")
        subprocess.run([PATCHELF, "--replace-needed", "libion.so",
                        "libion_r8q_fingerprint.so", path], check=True)
    if src.name == "gatekeeper.mdfpp.so" and "libcrypto" in needed(path):
        subprocess.run([PATCHELF, "--replace-needed", "libcrypto.so",
                        "libcrypto-v33.so", path], check=True)
    return path


def module(name, path, deps):
    binary = name == "qseecomd"
    segments = output("readelf", "-lW", path).splitlines()
    alignments = [int(line.split()[-1], 0) for line in segments if line.lstrip().startswith("LOAD ")]
    if not alignments or min(alignments) < 4096:
        raise ValueError(f"Invalid ELF segment alignment: {path}")
    lines = [
        "cc_prebuilt_binary {" if binary else "cc_prebuilt_library_shared {",
        f'    name: "{name}",',
        f'    srcs: ["{path.name}"],',
        "    vendor: true,",
        '    compile_multilib: "64",',
        "    strip: { none: true },",
    ]
    if name == "gatekeeper.mdfpp":
        lines.append('    relative_install_path: "hw",')
    if min(alignments) < 16384:
        lines.append("    ignore_max_page_size: true,")
    for key, values in (("shared_libs", deps - SYSTEM), ("runtime_libs", LISTENERS if binary else set())):
        if values:
            lines.append(f"    {key}: [")
            lines.extend(f'        "{lib}",' for lib in sorted(values))
            lines.append("    ],")
    return "\n".join(lines + ["}", ""])


def extract(source, dest, with_qseecomd=False):
    vendor = source / "vendor"
    props = (vendor / "build.prop").read_text().splitlines()
    if "ro.product.vendor.device=r8q" not in props:
        raise ValueError("Expected an r8q vendor dump")

    pending = {"gatekeeper.mdfpp", "libbauthserver"}
    if with_qseecomd:
        pending.update(LISTENERS | {"qseecomd"})
    modules = {}
    while pending:
        name = min(pending)
        pending.remove(name)
        if name in modules:
            continue
        if name == "qseecomd":
            src = vendor / "bin/qseecomd"
        elif name == "gatekeeper.mdfpp":
            src = vendor / "lib64/hw/gatekeeper.mdfpp.so"
        elif re.fullmatch(r"lib[A-Za-z0-9_+.-]+", name):
            src = vendor / "lib64" / f"{name}.so"
        else:
            raise ValueError(f"Unexpected dependency {name}")
        path = copy_binary(src, dest)
        deps = needed(path)
        pending.update(deps - PLATFORM - {"libion_r8q_fingerprint"})
        modules[name] = module(name, path, deps)

    if not {"libbauthserver", "libbauthtzcommon", "libQSEEComAPI"} <= modules.keys():
        raise ValueError("Missing Samsung QSEE dependencies")
    (dest / "Android.bp").write_text("\n".join(modules[name] for name in sorted(modules)))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("dump", type=Path)
    parser.add_argument("--with-qseecomd", action="store_true")
    args = parser.parse_args()
    target = TOP / "vendor/samsung/r8q-firmware/fingerprint"
    if target.exists():
        parser.error(f"{target} already exists")
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        stage = Path(tmp) / "libs"
        stage.mkdir()
        extract(args.dump, stage, args.with_qseecomd)
        stage.rename(target)


if __name__ == "__main__":
    main()
