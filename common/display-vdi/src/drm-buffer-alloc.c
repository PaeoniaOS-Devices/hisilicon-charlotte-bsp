// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#include "drm-buffer-alloc.h"

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int xioctl(int fd, unsigned long request, void *arg)
{
    int rc;
    do {
        rc = ioctl(fd, request, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

int drm_buffer_alloc(int drm_fd, uint32_t width, uint32_t height,
                     int32_t format, uint64_t usage, BufferHandle **out)
{
    if (out == NULL || drm_fd < 0 || width == 0 || height == 0) {
        errno = EINVAL;
        return -1;
    }
    *out = NULL;
    if (format != OH_PIXEL_FMT_BGRX_8888) {
        errno = ENOTSUP;
        return -1;
    }
    if (width > INT32_MAX || height > INT32_MAX) {
        errno = EOVERFLOW;
        return -1;
    }

    BufferHandle *handle = calloc(1, sizeof(*handle));
    if (handle == NULL) return -1;
    handle->fd = -1;

    struct drm_mode_create_dumb dumb;
    memset(&dumb, 0, sizeof(dumb));
    dumb.width = width;
    dumb.height = height;
    dumb.bpp = 32;
    if (xioctl(drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb) < 0) goto fail;
    if (dumb.pitch > INT32_MAX || dumb.size > INT32_MAX || dumb.size == 0) {
        errno = EOVERFLOW;
        goto fail;
    }

    struct drm_mode_map_dumb map;
    memset(&map, 0, sizeof(map));
    map.handle = dumb.handle;
    if (xioctl(drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) goto fail;
    void *memory = mmap(NULL, dumb.size, PROT_READ | PROT_WRITE, MAP_SHARED,
                        drm_fd, (off_t)map.offset);
    if (memory == MAP_FAILED) goto fail;

    struct drm_prime_handle request = {
        .handle = dumb.handle,
        .flags = DRM_CLOEXEC | DRM_RDWR,
        .fd = -1,
    };
    if (xioctl(drm_fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &request) < 0) {
        munmap(memory, dumb.size);
        goto fail;
    }
    struct drm_mode_destroy_dumb release = { .handle = dumb.handle };
    dumb.handle = 0; /* Ensure fail path never repeats DESTROY_DUMB. */
    if (xioctl(drm_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &release) < 0) {
        int saved_errno = errno;
        close(request.fd);
        munmap(memory, dumb.size);
        errno = saved_errno;
        goto fail;
    }

    handle->fd = request.fd;
    handle->width = (int32_t)width;
    handle->stride = (int32_t)dumb.pitch;
    handle->height = (int32_t)height;
    handle->size = (int32_t)dumb.size;
    handle->format = format;
    handle->usage = usage;
    handle->virAddr = memory;
    handle->phyAddr = 0;
    handle->reserveFds = 0;
    handle->reserveInts = 0;
    *out = handle;
    return 0;

fail:
    {
        int saved_errno = errno;
        if (dumb.handle) {
            struct drm_mode_destroy_dumb cleanup = { .handle = dumb.handle };
            (void)xioctl(drm_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &cleanup);
        }
        free(handle);
        errno = saved_errno;
    }
    return -1;
}

void drm_buffer_free(BufferHandle *handle)
{
    if (handle == NULL) return;
    if (handle->virAddr != NULL && handle->size > 0) munmap(handle->virAddr, (size_t)handle->size);
    if (handle->fd >= 0) close(handle->fd);
    free(handle);
}
