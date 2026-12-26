// SPDX-License-Identifier: Apache-2.0

#include <errno.h>
#include <fcntl.h>
#include <linux/dma-heap.h>
#include <sys/ioctl.h>
#include <unistd.h>

int ion_open(void) {
    int fd = open("/dev/dma_heap/default_cma_region", O_RDONLY | O_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

int ion_close(int fd) {
    return close(fd) < 0 ? -errno : 0;
}

int ion_alloc_fd(int fd, size_t len, size_t align, unsigned int heap_mask,
                 unsigned int flags, int* out) {
    (void)heap_mask;
    (void)flags;
    if (!out || !len || align > (size_t)getpagesize()) return -EINVAL;

    struct dma_heap_allocation_data data = {
        .len = len,
        .fd_flags = O_RDWR | O_CLOEXEC,
    };
    if (ioctl(fd, DMA_HEAP_IOCTL_ALLOC, &data) < 0) return -errno;
    *out = data.fd;
    return 0;
}
