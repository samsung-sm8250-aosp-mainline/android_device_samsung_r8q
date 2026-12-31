/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Runs the Dolby library of the stock ROM, which only exists for 32-bit, for
 * the effect library in the 64-bit audio HAL.
 */

#define _GNU_SOURCE

#include <dlfcn.h>
#include <errno.h>
#include <hardware/audio_effect.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/system_properties.h>
#include <sys/un.h>

#include "bridge.h"

#define LIBRARY "libswdap.so"

static const effect_uuid_t kUuid = {
        0x6ab06da4, 0xc516, 0x4611, 0x8166, {0x45, 0x27, 0x99, 0x21, 0x85, 0x39}};

static const audio_effect_library_t* sLibrary;

struct instance {
    int fd;
    effect_handle_t effect;
    struct bridge_audio* audio;
    _Atomic bool stop;
};

/*
 * The library only works on the phones it was made for. It looks at the brand,
 * which this ROM takes from the kernel and spells differently. Give it the one
 * that the phone has from the factory. This replaces the function of libcutils
 * in this process only.
 */
__attribute__((visibility("default"))) int property_get(const char* key, char* value,
                                                        const char* default_value) {
    if (!strcmp(key, "ro.product.brand")) return (int)strlcpy(value, "samsung", PROP_VALUE_MAX);
    int length = __system_property_get(key, value);
    if (length <= 0 && default_value != NULL) {
        length = (int)strlcpy(value, default_value, PROP_VALUE_MAX);
    }
    return length;
}

static bool read_all(int fd, void* data, size_t size) {
    return size == 0 || recv(fd, data, size, MSG_WAITALL) == (ssize_t)size;
}

static bool send_reply(int fd, int32_t status, const void* data, uint32_t size, int pass_fd) {
    struct bridge_reply reply = {.status = status, .size = size};
    struct iovec iov[2] = {{&reply, sizeof(reply)}, {(void*)data, size}};
    struct msghdr message = {.msg_iov = iov, .msg_iovlen = size ? 2 : 1};
    union {
        struct cmsghdr header;
        char space[CMSG_SPACE(sizeof(int))];
    } control = {0};
    if (pass_fd >= 0) {
        message.msg_control = &control;
        message.msg_controllen = sizeof(control.space);
        struct cmsghdr* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(header), &pass_fd, sizeof(int));
    }
    return sendmsg(fd, &message, MSG_NOSIGNAL) == (ssize_t)(sizeof(reply) + size);
}

static void* process_audio(void* arg) {
    struct instance* self = arg;
    struct bridge_audio* audio = self->audio;
    const struct sched_param param = {.sched_priority = 3};
    if (sched_setscheduler(0, SCHED_FIFO, &param)) perror("sched_setscheduler");

    uint32_t last = atomic_load(&audio->done);
    while (!atomic_load(&self->stop)) {
        const uint32_t request = atomic_load(&audio->request);
        if (request == last) {
            bridge_wait(&audio->request, last, NULL);
            continue;
        }
        const uint32_t frames = audio->frames;
        if (frames > 0 && frames <= BRIDGE_MAX_FRAMES) {
            audio_buffer_t in = {.frameCount = frames, .f32 = audio->in};
            audio_buffer_t out = {.frameCount = frames, .f32 = audio->out};
            audio->status = (*self->effect)->process(self->effect, &in, &out);
        } else {
            audio->status = -EINVAL;
        }
        last = request;
        atomic_store(&audio->done, request);
        bridge_wake(&audio->done);
    }
    return NULL;
}

static int32_t run_command(struct instance* self, const struct bridge_request* request, void* data,
                           void* reply, uint32_t* reply_size) {
    effect_config_t config = {0};
    uint32_t size = request->size;
    if (request->command == EFFECT_CMD_SET_CONFIG) {
        const struct bridge_config* wire = data;
        if (size != sizeof(*wire)) return -EINVAL;
        config.inputCfg.buffer.frameCount = wire->frames;
        config.inputCfg.samplingRate = wire->rate;
        config.inputCfg.channels = wire->channels;
        config.inputCfg.format = (uint8_t)wire->format;
        config.inputCfg.mask = EFFECT_CONFIG_ALL;
        config.outputCfg = config.inputCfg;
        config.inputCfg.accessMode = EFFECT_BUFFER_ACCESS_READ;
        config.outputCfg.accessMode = EFFECT_BUFFER_ACCESS_WRITE;
        data = &config;
        size = sizeof(config);
    }
    return (*self->effect)
            ->command(self->effect, request->command, size, size ? data : NULL, reply_size,
                      *reply_size ? reply : NULL);
}

static void* serve(void* arg) {
    struct instance self = {.fd = (int)(intptr_t)arg};
    _Alignas(8) char data[BRIDGE_MAX_DATA];
    _Alignas(8) char reply[BRIDGE_MAX_DATA];
    pthread_t thread;

    const int memory = memfd_create("dolby", MFD_CLOEXEC);
    if (memory < 0 || ftruncate(memory, sizeof(*self.audio))) goto close_fds;
    self.audio = mmap(NULL, sizeof(*self.audio), PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0);
    if (self.audio == MAP_FAILED) goto close_fds;

    const int32_t status = sLibrary->create_effect(&kUuid, 0, 0, &self.effect);
    if (status) {
        send_reply(self.fd, status, NULL, 0, -1);
        goto unmap;
    }
    if (pthread_create(&thread, NULL, process_audio, &self)) goto release;
    if (send_reply(self.fd, 0, NULL, 0, memory)) {
        struct bridge_request request;
        while (read_all(self.fd, &request, sizeof(request))) {
            if (request.size > sizeof(data) || request.reply_size > sizeof(reply)) break;
            if (!read_all(self.fd, data, request.size)) break;
            uint32_t reply_size = request.reply_size;
            memset(reply, 0, reply_size);
            const int32_t result = run_command(&self, &request, data, reply, &reply_size);
            if (reply_size > request.reply_size) reply_size = request.reply_size;
            if (!send_reply(self.fd, result, reply, reply_size, -1)) break;
        }
    }
    atomic_store(&self.stop, true);
    atomic_fetch_add(&self.audio->request, 1);
    bridge_wake(&self.audio->request);
    pthread_join(thread, NULL);
release:
    sLibrary->release_effect(self.effect);
unmap:
    munmap(self.audio, sizeof(*self.audio));
close_fds:
    if (memory >= 0) close(memory);
    close(self.fd);
    return NULL;
}

/* Uses the socket that init made, or makes one at the given path for a test. */
static int get_socket(const char* path) {
    const char* inherited = getenv("ANDROID_SOCKET_" BRIDGE_SOCKET);
    if (inherited != NULL) return atoi(inherited);
    if (path == NULL) return -1;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    strlcpy(address.sun_path, path, sizeof(address.sun_path));
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    unlink(path);
    return bind(fd, (struct sockaddr*)&address, sizeof(address)) ? -1 : fd;
}

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);
    void* library = dlopen(LIBRARY, RTLD_NOW);
    if (library != NULL) sLibrary = dlsym(library, AUDIO_EFFECT_LIBRARY_INFO_SYM_AS_STR);
    if (sLibrary == NULL) {
        fprintf(stderr, "can not load " LIBRARY ": %s\n", dlerror());
        return 1;
    }
    const int server = get_socket(argc > 1 ? argv[1] : NULL);
    if (server < 0 || listen(server, 8)) {
        perror("socket");
        return 1;
    }
    for (;;) {
        const int fd = accept4(server, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) continue;
        pthread_t thread;
        pthread_attr_t detached;
        pthread_attr_init(&detached);
        pthread_attr_setdetachstate(&detached, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&thread, &detached, serve, (void*)(intptr_t)fd)) close(fd);
        pthread_attr_destroy(&detached);
    }
}
