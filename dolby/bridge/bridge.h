/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * What the 64-bit effect library and the 32-bit service say to each other.
 * Every type has the same size on both sides.
 */

#pragma once

#include <linux/futex.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define BRIDGE_SOCKET "dolby"
#define BRIDGE_MAX_DATA 4096
#define BRIDGE_MAX_FRAMES 2048
#define BRIDGE_CHANNELS 2

/* One connection is one instance of the effect. The service starts it with a
 * bridge_reply that carries the file descriptor of the bridge_audio. */
struct bridge_request {
    uint32_t command;
    uint32_t size;
    uint32_t reply_size;
};

struct bridge_reply {
    int32_t status;
    uint32_t size;
};

/* Replaces effect_config_t, which holds pointers. */
struct bridge_config {
    uint32_t frames;
    uint32_t rate;
    uint32_t channels;
    uint32_t format;
};

struct bridge_audio {
    _Atomic uint32_t request; /* raised by the library after filling in */
    _Atomic uint32_t done;    /* set to request by the service after filling out */
    uint32_t frames;
    int32_t status;
    float in[BRIDGE_MAX_FRAMES * BRIDGE_CHANNELS];
    float out[BRIDGE_MAX_FRAMES * BRIDGE_CHANNELS];
};

static inline void bridge_wake(_Atomic uint32_t* word) {
    syscall(SYS_futex, word, FUTEX_WAKE, 1, NULL, NULL, 0);
}

/* Waits until the word is no longer value, at most for the timeout. */
static inline void bridge_wait(_Atomic uint32_t* word, uint32_t value,
                               const struct timespec* timeout) {
    syscall(SYS_futex, word, FUTEX_WAIT, value, timeout, NULL, 0);
}
