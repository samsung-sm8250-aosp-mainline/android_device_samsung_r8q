# scx_lavd

LAVD (Latency-criticality Aware Virtual Deadline) is a CPU scheduler for games. Changwoo Min of Igalia wrote it for Valve and the Steam Deck. It is a BPF program that the kernel loads through `sched_ext`.

- Source: https://github.com/sched-ext/scx, tag `v1.1.5` (`9e28779f6560`), `scheds/rust/scx_lavd`, with the changes in `patches`
- License: GPL-2.0-only, see `LICENSE`
- Copyright (c) 2024 Valve Corporation

It is off by default. The SGSR app can run it only in games, or always. In the first case, it starts when a game opens and stops 10 seconds after the game is left. Starting takes about 4 seconds. Apps that do not say that they are games can be chosen by hand.

The same with adb, with `0` for off, `1` for only in games and `2` for always:

    adb shell settings put global game_scheduler 1

If the program stops, the kernel goes back to its own scheduler.

## Why it is off

Measured on the phone at 120 Hz and a battery temperature of about 41 °C, as the mean of four runs:

| | Kernel (EAS) | LAVD |
|---|---|---|
| Power, scrolling in Settings | 294 mW | 556 mW |
| Janky frames, scrolling | 0.8% | 0.1% |
| Janky frames, scrolling with busy background tasks | 0.0% | 4.3% |
| schbench, wakeup latency p99 | 1461 us | 499 us |
| schbench, requests per second | 868 | 1044 |

No game has been measured yet.

## Build

The program is static, as Android has no glibc. It needs Rust, clang, and static arm64 versions of glibc, libelf 0.197, zlib 1.3.2 and zstd 1.6.0. Rust 1.101 was used.

    git clone -b v1.1.5 https://github.com/sched-ext/scx
    cd scx
    git am /path/to/scx_lavd/patches/*.patch
    export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=aarch64-linux-gnu-gcc
    export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS="-C target-feature=+crt-static -C target-cpu=cortex-a55 -C link-arg=-Wl,-Bstatic -C link-arg=-lzstd -C link-arg=-lpthread -C link-arg=-lc"
    cargo build --locked --profile release-tiny --target aarch64-unknown-linux-gnu -p scx_lavd

If the linker complains about a duplicate `crc32`, rename the one of libelf with `objcopy --redefine-sym`.
