/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * The Dolby effect for the 64-bit audio HAL. The work is done by the 32-bit
 * service; when that is late or gone, the sound passes unchanged.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define LOG_TAG "DolbyBridge"

#include <errno.h>
#include <hardware/audio_effect.h>
#include <log/log.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "bridge.h"

#ifndef BRIDGE_PATH
#define BRIDGE_PATH "/dev/socket/" BRIDGE_SOCKET
#endif

/* A burst is 20 ms or more on the mixer thread that music uses. */
#define PROCESS_TIMEOUT_NS 10000000L
#define COMMAND_TIMEOUT_S 2
#define MAX_PARAMS 8

/*
 * Android lowers the music before it gets here. Dolby would take that for a
 * quiet recording and turn it up again, against the volume keys. So it gets the
 * sound as it was, and the volume is applied to what it returns.
 *
 * This parameter tells the volume of the music, as a float. It is not one of
 * the library.
 */
#define PARAM_VOLUME 0x766f6c75
#define MIN_VOLUME 0.001f
/* Samples between the input and the output of the library. */
#define DELAY 768
/* How fast to forget a sound that was louder than the music, per sample. */
#define RELEASE 0.99995f

static const effect_descriptor_t kDescriptor = {
        .type = {0x46d279d9, 0x9be7, 0x453d, 0x9d7c, {0xef, 0x93, 0x7f, 0x67, 0x55, 0x87}},
        .uuid = {0x6ab06da4, 0xc516, 0x4611, 0x8166, {0x45, 0x27, 0x99, 0x21, 0x85, 0x39}},
        .apiVersion = EFFECT_CONTROL_API_VERSION,
        .flags = EFFECT_FLAG_TYPE_INSERT | EFFECT_FLAG_INSERT_FIRST | EFFECT_FLAG_VOLUME_IND |
                 EFFECT_FLAG_DEVICE_IND | EFFECT_FLAG_AUDIO_MODE_IND,
        .name = "Dolby Atmos",
        .implementor = "Dolby Laboratories",
};

/* A command to repeat when the service had to start again. */
struct saved {
    uint32_t command;
    uint32_t size;
    char data[64];
};

struct effect {
    const struct effect_interface_s* interface;
    pthread_mutex_t lock; /* for everything but process() */
    pthread_t watcher;
    int fd;
    int quit[2];
    effect_config_t config;
    bool enabled;
    struct saved config_wire, device, volume, mode;
    struct saved params[MAX_PARAMS];

    pthread_mutex_t audio_lock; /* for the mapping */
    struct bridge_audio* audio;
    _Atomic bool active;
    bool late;

    _Atomic float volume_level;
    _Atomic bool fresh; /* the library starts without samples inside */
    /* For process() only. */
    float last_volume;
    float level;
    float levels[DELAY]; /* those of the samples inside the library */
    size_t position;
    float scratch[BRIDGE_MAX_FRAMES]; /* those of the samples that leave it now */
};

static bool read_all(int fd, void* data, size_t size) {
    return size == 0 || recv(fd, data, size, MSG_WAITALL) == (ssize_t)size;
}

static void disconnect(struct effect* self) {
    pthread_mutex_lock(&self->audio_lock);
    if (self->audio != NULL) munmap(self->audio, sizeof(*self->audio));
    self->audio = NULL;
    pthread_mutex_unlock(&self->audio_lock);
    if (self->fd >= 0) close(self->fd);
    self->fd = -1;
}

static int connect_service(struct effect* self) {
    const struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = BRIDGE_PATH};
    const struct timeval timeout = {.tv_sec = COMMAND_TIMEOUT_S};
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -errno;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    if (connect(fd, (const struct sockaddr*)&address, sizeof(address))) {
        const int error = -errno;
        close(fd);
        return error;
    }

    struct bridge_reply reply = {.status = -EPIPE};
    struct iovec iov = {&reply, sizeof(reply)};
    union {
        struct cmsghdr header;
        char space[CMSG_SPACE(sizeof(int))];
    } control;
    struct msghdr message = {.msg_iov = &iov,
                             .msg_iovlen = 1,
                             .msg_control = &control,
                             .msg_controllen = sizeof(control.space)};
    int memory = -1;
    if (recvmsg(fd, &message, MSG_CMSG_CLOEXEC | MSG_WAITALL) == sizeof(reply)) {
        const struct cmsghdr* header = CMSG_FIRSTHDR(&message);
        if (header != NULL && header->cmsg_type == SCM_RIGHTS) {
            memcpy(&memory, CMSG_DATA(header), sizeof(int));
        }
    }
    struct bridge_audio* audio = MAP_FAILED;
    if (memory >= 0) {
        audio = mmap(NULL, sizeof(*audio), PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0);
        close(memory);
    }
    if (audio == MAP_FAILED) {
        close(fd);
        return reply.status ? reply.status : -EPIPE;
    }
    self->fd = fd;
    pthread_mutex_lock(&self->audio_lock);
    self->audio = audio;
    self->late = false;
    atomic_store(&self->fresh, true);
    pthread_mutex_unlock(&self->audio_lock);
    return 0;
}

static int send_command(struct effect* self, uint32_t command, uint32_t size, const void* data,
                        uint32_t* reply_size, void* reply_data) {
    if (self->fd < 0) return -EPIPE;
    const struct bridge_request request = {
            .command = command,
            .size = size,
            .reply_size = reply_size != NULL && reply_data != NULL ? *reply_size : 0};
    if (size > BRIDGE_MAX_DATA || request.reply_size > BRIDGE_MAX_DATA) return -EINVAL;
    struct iovec iov[2] = {{(void*)&request, sizeof(request)}, {(void*)data, size}};
    const struct msghdr message = {.msg_iov = iov, .msg_iovlen = size ? 2 : 1};
    struct bridge_reply reply;
    if (sendmsg(self->fd, &message, MSG_NOSIGNAL) != (ssize_t)(sizeof(request) + size) ||
        !read_all(self->fd, &reply, sizeof(reply)) || reply.size > request.reply_size ||
        !read_all(self->fd, reply_data, reply.size)) {
        ALOGE("no answer to command %u", command);
        /* A late answer would be taken for the next one. The watcher reconnects. */
        shutdown(self->fd, SHUT_RDWR);
        return -EPIPE;
    }
    if (reply_size != NULL) *reply_size = reply.size;
    return reply.status;
}

static int send_with_status(struct effect* self, uint32_t command, uint32_t size,
                            const void* data) {
    int32_t status = 0;
    uint32_t reply_size = sizeof(status);
    const int result = send_command(self, command, size, data, &reply_size, &status);
    return result ? result : status;
}

static void save(struct saved* saved, uint32_t command, uint32_t size, const void* data) {
    if (size > sizeof(saved->data)) return;
    saved->command = command;
    saved->size = size;
    memcpy(saved->data, data, size);
}

static void save_param(struct effect* self, uint32_t size, const void* data) {
    const effect_param_t* param = data;
    if (size < sizeof(*param) || param->psize > size - sizeof(*param)) return;
    for (int i = 0; i < MAX_PARAMS; i++) {
        struct saved* saved = &self->params[i];
        const effect_param_t* other = (const effect_param_t*)saved->data;
        if (saved->size == 0 ||
            (other->psize == param->psize && !memcmp(other->data, param->data, param->psize))) {
            save(saved, EFFECT_CMD_SET_PARAM, size, data);
            return;
        }
    }
}

static void repeat(struct effect* self, const struct saved* saved, bool status) {
    if (saved->size == 0) return;
    if (status) {
        send_with_status(self, saved->command, saved->size, saved->data);
    } else {
        uint32_t none = 0;
        send_command(self, saved->command, saved->size, saved->data, &none, NULL);
    }
}

/* Connects again when the service went away, and brings it to the same state. */
static void* watch(void* arg) {
    struct effect* self = arg;
    for (;;) {
        pthread_mutex_lock(&self->lock);
        const int fd = self->fd;
        pthread_mutex_unlock(&self->lock);
        struct pollfd fds[2] = {{.fd = self->quit[0], .events = POLLIN}, {.fd = fd}};
        poll(fds, 2, fd < 0 ? 500 : -1);
        if (fds[0].revents) return NULL;
        if (fd >= 0 && !fds[1].revents) continue;

        pthread_mutex_lock(&self->lock);
        disconnect(self);
        if (connect_service(self) == 0) {
            ALOGW("connected to the service again");
            send_with_status(self, EFFECT_CMD_INIT, 0, NULL);
            repeat(self, &self->config_wire, true);
            repeat(self, &self->device, false);
            repeat(self, &self->volume, false);
            repeat(self, &self->mode, false);
            if (self->enabled) send_with_status(self, EFFECT_CMD_ENABLE, 0, NULL);
            for (int i = 0; i < MAX_PARAMS; i++) repeat(self, &self->params[i], true);
        }
        pthread_mutex_unlock(&self->lock);
    }
}

static int set_config(struct effect* self, uint32_t size, const void* data) {
    const effect_config_t* config = data;
    if (size != sizeof(*config)) return -EINVAL;
    const buffer_config_t* in = &config->inputCfg;
    const buffer_config_t* out = &config->outputCfg;
    if (in->format != AUDIO_FORMAT_PCM_FLOAT || out->format != AUDIO_FORMAT_PCM_FLOAT ||
        in->channels != AUDIO_CHANNEL_OUT_STEREO || out->channels != AUDIO_CHANNEL_OUT_STEREO ||
        in->samplingRate != out->samplingRate) {
        return -EINVAL;
    }
    const size_t frames = in->buffer.frameCount;
    const struct bridge_config wire = {
            .frames = frames < BRIDGE_MAX_FRAMES ? (uint32_t)frames : BRIDGE_MAX_FRAMES,
            .rate = in->samplingRate,
            .channels = in->channels,
            .format = in->format};
    const int status = send_with_status(self, EFFECT_CMD_SET_CONFIG, sizeof(wire), &wire);
    if (status == 0) {
        self->config = *config;
        save(&self->config_wire, EFFECT_CMD_SET_CONFIG, sizeof(wire), &wire);
    }
    return status;
}

static bool set_volume(struct effect* self, uint32_t size, const void* data) {
    const effect_param_t* param = data;
    int32_t id;
    float volume;
    if (size != sizeof(*param) + sizeof(id) + sizeof(volume) || param->psize != sizeof(id)) {
        return false;
    }
    memcpy(&id, param->data, sizeof(id));
    memcpy(&volume, param->data + sizeof(id), sizeof(volume));
    if (id != PARAM_VOLUME) return false;
    if (!(volume >= MIN_VOLUME)) volume = MIN_VOLUME;
    atomic_store(&self->volume_level, fminf(volume, 1.0f));
    return true;
}

static int32_t command(effect_handle_t handle, uint32_t code, uint32_t size, void* data,
                       uint32_t* reply_size, void* reply_data) {
    struct effect* self = (struct effect*)handle;
    int32_t result = 0;
    pthread_mutex_lock(&self->lock);
    switch (code) {
        case EFFECT_CMD_SET_CONFIG:
        case EFFECT_CMD_INIT:
        case EFFECT_CMD_ENABLE:
        case EFFECT_CMD_DISABLE: {
            if (reply_size == NULL || reply_data == NULL || *reply_size != sizeof(int32_t)) {
                result = -EINVAL;
                break;
            }
            const int32_t status = code == EFFECT_CMD_SET_CONFIG
                                           ? set_config(self, size, data)
                                           : send_with_status(self, code, 0, NULL);
            if (status == 0 && (code == EFFECT_CMD_ENABLE || code == EFFECT_CMD_DISABLE)) {
                self->enabled = code == EFFECT_CMD_ENABLE;
                if (self->enabled) atomic_store(&self->fresh, true);
                atomic_store(&self->active, self->enabled);
            }
            *(int32_t*)reply_data = status;
            break;
        }
        case EFFECT_CMD_GET_CONFIG:
            if (reply_size == NULL || reply_data == NULL || *reply_size != sizeof(self->config)) {
                result = -EINVAL;
                break;
            }
            memcpy(reply_data, &self->config, sizeof(self->config));
            break;
        case EFFECT_CMD_SET_CONFIG_REVERSE:
        case EFFECT_CMD_GET_CONFIG_REVERSE:
            result = -EINVAL;
            break;
        default:
            if (code == EFFECT_CMD_SET_PARAM && set_volume(self, size, data)) {
                if (reply_size != NULL && reply_data != NULL && *reply_size == sizeof(int32_t)) {
                    *(int32_t*)reply_data = 0;
                }
                break;
            }
            result = send_command(self, code, size, data, reply_size, reply_data);
            if (code == EFFECT_CMD_SET_DEVICE) save(&self->device, code, size, data);
            if (code == EFFECT_CMD_SET_VOLUME) save(&self->volume, code, size, data);
            if (code == EFFECT_CMD_SET_AUDIO_MODE) save(&self->mode, code, size, data);
            if (code == EFFECT_CMD_SET_PARAM && result == 0) save_param(self, size, data);
            break;
    }
    pthread_mutex_unlock(&self->lock);
    return result;
}

/* Undoes the volume. Another sound may be louder than the music; then its peak
 * counts, so that the library never gets more than full scale. */
static void remove_volume(struct effect* self, const float* in, float* out, size_t frames) {
    const float volume = atomic_load(&self->volume_level);
    float target = volume;
    for (size_t i = 0; i < frames * BRIDGE_CHANNELS; i++) target = fmaxf(target, fabsf(in[i]));
    target = fminf(target, 1.0f);
    if (target > self->level || volume != self->last_volume) self->level = target;
    self->last_volume = volume;
    if (atomic_exchange(&self->fresh, false)) {
        self->level = target;
        for (int i = 0; i < DELAY; i++) self->levels[i] = target;
    }

    for (size_t i = 0; i < frames; i++) {
        self->level = target + (self->level - target) * RELEASE;
        for (int c = 0; c < BRIDGE_CHANNELS; c++) {
            out[i * BRIDGE_CHANNELS + c] = in[i * BRIDGE_CHANNELS + c] / self->level;
        }
        /* Keep the level for when this sample leaves the library. */
        self->scratch[i] = self->levels[self->position];
        self->levels[self->position] = self->level;
        self->position = (self->position + 1) % DELAY;
    }
}

/* Returns whether the service processed the chunk in time. */
static bool process_chunk(struct effect* self, const float* in, float* out, size_t frames) {
    static const struct timespec timeout = {.tv_nsec = PROCESS_TIMEOUT_NS};
    struct bridge_audio* audio = self->audio;
    const size_t size = frames * BRIDGE_CHANNELS * sizeof(float);
    const uint32_t last = atomic_load(&audio->request);
    if (atomic_load(&audio->done) != last) return false; /* still busy with a late one */

    remove_volume(self, in, audio->in, frames);
    audio->frames = (uint32_t)frames;
    atomic_store(&audio->request, last + 1);
    bridge_wake(&audio->request);
    if (atomic_load(&audio->done) == last) bridge_wait(&audio->done, last, &timeout);
    if (atomic_load(&audio->done) != last + 1) return false;
    /* The library reports an error while Dolby is switched off. */
    if (audio->status == 0) {
        for (size_t i = 0; i < frames * BRIDGE_CHANNELS; i++) {
            out[i] = audio->out[i] * self->scratch[i / BRIDGE_CHANNELS];
        }
    } else if (out != in) {
        memmove(out, in, size);
    }
    return true;
}

static int32_t process(effect_handle_t handle, audio_buffer_t* in, audio_buffer_t* out) {
    struct effect* self = (struct effect*)handle;
    if (in == NULL || out == NULL || in->raw == NULL || out->raw == NULL) return -EINVAL;
    const size_t frames = in->frameCount < out->frameCount ? in->frameCount : out->frameCount;
    const bool active = atomic_load(&self->active);
    const bool locked = pthread_mutex_trylock(&self->audio_lock) == 0;

    for (size_t done = 0; done < frames;) {
        const size_t left = frames - done;
        const size_t chunk = left < BRIDGE_MAX_FRAMES ? left : BRIDGE_MAX_FRAMES;
        const float* src = in->f32 + done * BRIDGE_CHANNELS;
        float* dst = out->f32 + done * BRIDGE_CHANNELS;
        const bool ok = active && locked && self->audio != NULL &&
                        process_chunk(self, src, dst, chunk);
        if (!ok && dst != src) memmove(dst, src, chunk * BRIDGE_CHANNELS * sizeof(float));
        if (active && locked && ok == self->late) {
            self->late = !ok;
            ALOGW("the service is %s", ok ? "back in time" : "late");
        }
        done += chunk;
    }
    if (locked) pthread_mutex_unlock(&self->audio_lock);
    return active ? 0 : -ENODATA;
}

static int32_t get_effect_descriptor(effect_handle_t handle __unused,
                                     effect_descriptor_t* descriptor) {
    if (descriptor == NULL) return -EINVAL;
    *descriptor = kDescriptor;
    return 0;
}

static const struct effect_interface_s kInterface = {
        .process = process,
        .command = command,
        .get_descriptor = get_effect_descriptor,
};

static int32_t create_effect(const effect_uuid_t* uuid, int32_t session __unused,
                             int32_t io __unused, effect_handle_t* handle) {
    if (uuid == NULL || handle == NULL) return -EINVAL;
    if (memcmp(uuid, &kDescriptor.uuid, sizeof(*uuid))) return -ENOENT;
    struct effect* self = calloc(1, sizeof(*self));
    if (self == NULL) return -ENOMEM;
    self->interface = &kInterface;
    self->fd = -1;
    atomic_init(&self->volume_level, 1.0f);
    pthread_mutex_init(&self->lock, NULL);
    pthread_mutex_init(&self->audio_lock, NULL);

    /* The service may still be starting. */
    int status = connect_service(self);
    for (int i = 0; status && i < 10; i++) {
        usleep(100000);
        status = connect_service(self);
    }
    if (status == 0 && pipe2(self->quit, O_CLOEXEC)) status = -errno;
    if (status == 0) {
        status = -pthread_create(&self->watcher, NULL, watch, self);
        if (status) {
            close(self->quit[0]);
            close(self->quit[1]);
        }
    }
    if (status) {
        ALOGE("can not reach the service: %s", strerror(-status));
        disconnect(self);
        free(self);
        return status;
    }
    *handle = (effect_handle_t)self;
    return 0;
}

static int32_t release_effect(effect_handle_t handle) {
    struct effect* self = (struct effect*)handle;
    if (self == NULL) return -EINVAL;
    close(self->quit[1]);
    pthread_join(self->watcher, NULL);
    close(self->quit[0]);
    disconnect(self);
    free(self);
    return 0;
}

static int32_t get_descriptor(const effect_uuid_t* uuid, effect_descriptor_t* descriptor) {
    if (uuid == NULL || descriptor == NULL) return -EINVAL;
    if (memcmp(uuid, &kDescriptor.uuid, sizeof(*uuid))) return -ENOENT;
    *descriptor = kDescriptor;
    return 0;
}

__attribute__((visibility("default"))) audio_effect_library_t AUDIO_EFFECT_LIBRARY_INFO_SYM = {
        .tag = AUDIO_EFFECT_LIBRARY_TAG,
        .version = EFFECT_LIBRARY_API_VERSION,
        .name = "Dolby Atmos",
        .implementor = "Dolby Laboratories",
        .create_effect = create_effect,
        .release_effect = release_effect,
        .get_descriptor = get_descriptor,
};
